//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/service_plugin_backend.hpp"

#include "backend/plugin_device_owner.hpp"
#include "backend/plugin_mapping.hpp"
#include "backend/plugin_places.hpp"
#include "backend/service_mapping.hpp"

#include <vss/machine/folders.hpp>
#include <vss/plugin/api_capture.hpp>
#include <vss/plugin/api_decoder.hpp>
#include <vss/plugin/api_device.hpp>
#include <vss/plugin/api_engine.hpp>
#include <vss/plugin/api_file.hpp>
#include <vss/plugin/api_licence.hpp>
#include <vss/plugin/hash.hpp>
#include <vss/plugin/host/bundle_point.hpp>
#include <vss/plugin/host/engine_point.hpp>
#include <vss/plugin/host/file_point.hpp>
#include <vss/plugin/host/fixture_point.hpp>
#include <vss/plugin/host/sandbox.hpp>
#include <vss/plugin/host/timeline_point.hpp>
#include <vss/plugin/host/traffic_tap.hpp>
#include <vss/plugin/host/trigger_point.hpp>
#include <vss/plugin/install.hpp>
#include <vss/plugin/locations.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/parameters.hpp>
#include <vss/plugin/trust_store.hpp>
#include <vss/studio/studio.hpp>

#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaMethod>
#include <QMetaObject>
#include <QSaveFile>

#include <algorithm>
#include <chrono>
#include <compare>
#include <cstdint>
#include <fstream>
#include <future>
#include <iterator>
#include <optional>
#include <random>
#include <set>
#include <string_view>
#include <vector>

namespace vss::gui
{
namespace
{

namespace plug = vss::plugin;
namespace host = vss::plugin::host;
namespace fs = std::filesystem;

fs::path to_path(const QString& text)
{
    const QByteArray bytes = text.toUtf8();
    const std::u8string wide(bytes.begin(), bytes.end());
    return fs::path(wide);
}

QString path_text(const fs::path& path)
{
    const std::u8string text = path.generic_u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()),
                             static_cast<qsizetype>(text.size()));
}

std::chrono::year_month_day today_date()
{
    return std::chrono::year_month_day(std::chrono::floor<std::chrono::days>(
        std::chrono::system_clock::now()));
}

/// The keys the service holds, as a store in memory. Studio never opens the
/// trust file itself: the service owns it.
plug::trust_store keys_of(const host::service_snapshot& snapshot)
{
    plug::trust_store store;
    for (const plug::approved_key& key : snapshot.approved_keys)
        static_cast<void>(store.approve_key(key));
    return store;
}

const host::service_plugin* find_plugin(const host::service_snapshot& snapshot,
                                        const QString& id, const QString& hash)
{
    for (const host::service_plugin& each : snapshot.plugins)
    {
        if (QString::fromStdString(each.id) == id &&
            hash_text(each.hash) == hash)
            return &each;
    }
    return nullptr;
}

/// The decision as the service holds it, or a new one for this copy.
plug::plugin_decision decision_of(const host::service_plugin& plugin)
{
    if (plugin.decision.has_value())
        return *plugin.decision;
    plug::plugin_decision decision;
    decision.plugin_id = plugin.id;
    decision.hash = plugin.hash;
    decision.key_id = plugin.key_id;
    decision.level = plugin.level.value_or(plug::trust_level::unsigned_plugin);
    decision.enabled = plugin.enabled;
    decision.granted = plugin.granted;
    decision.decided_on = today_date();
    return decision;
}

/// Another copy of the plugin is read first, so this one does not run.
bool is_shadowed(const host::service_plugin& plugin)
{
    return plugin.problem.failed() &&
           plugin.problem.category() == plug::plugin_category() &&
           plugin.problem.value() ==
               static_cast<int>(plug::plugin_errc::shadowed);
}

/// The copies of a plugin that are installed already, as far as adding it for
/// the user is concerned.
struct installed_copies
{
    /// The user's own copy, or null. It points into the snapshot the copies
    /// were read from, which the caller keeps.
    const host::service_plugin* own = nullptr;
    /// What stops a copy added for the user from running: a copy for
    /// everyone, or one that came with Studio, is read before the user's
    /// folder, so it is the one that runs. Nothing when there is none.
    std::optional<plugin_inspection_view::problem> other;
};

installed_copies installed_copies_of(const host::service_snapshot& snapshot,
                                     const std::string& id)
{
    using problem = plugin_inspection_view::problem;
    installed_copies found;
    for (const host::service_plugin& each : snapshot.plugins)
    {
        if (each.id != id)
            continue;
        if (each.scope == plug::plugin_scope::for_user)
            found.own = &each;
        else if (each.scope == plug::plugin_scope::with_studio)
            found.other = problem::came_with_studio;
        else if (!found.other.has_value())
            found.other = problem::installed_for_everyone;
    }
    return found;
}

/// What adding the folder with this manifest does to the user's own copy.
plugin_replacement replacement_for(const host::service_plugin& own,
                                   const plug::manifest& incoming)
{
    if (!own.declared.has_value())
        return plugin_replacement::replace;
    const std::strong_ordering order =
        plug::compare(incoming.version, own.declared->version);
    if (order > 0)
        return plugin_replacement::upgrade;
    if (order < 0)
        return plugin_replacement::downgrade;
    return plugin_replacement::replace;
}

/// The program of the plugin is running, or about to, or waiting to be
/// started again: its files may be in use.
bool is_running(const host::service_plugin& plugin)
{
    if (plugin.run == nullptr)
        return false;
    const plug::run_state state = plugin.run->state;
    return state != plug::run_state::stopped &&
           state != plug::run_state::quarantined;
}

/// What the host said when it did not prepare a section, as a problem. The
/// host's own words are matched, never the plugin's.
plugin_bundle_problem problem_of(const host::bundle_outcome& outcome)
{
    if (outcome.cancelled)
        return plugin_bundle_problem::cancelled;
    const std::string& reason = outcome.reason;
    if (reason == "the plugin has stopped" ||
        reason == "the plugin's host is closing")
        return plugin_bundle_problem::plugin_stopped;
    if (reason == "the plugin did not answer in time")
        return plugin_bundle_problem::no_answer;
    if (reason == "the plugin may not add a section to a bundle" ||
        reason == "the section is not one the plugin may offer")
        return plugin_bundle_problem::not_allowed;
    if (outcome.failure.has_value())
        return plugin_bundle_problem::files_not_accepted;
    return plugin_bundle_problem::not_prepared;
}

/// Reads the files of a section that the host measured, each once, and checks
/// them again against the size and hash it measured. What the page previews
/// and writes is what this returns. Slow thread.
plugin_bundle_result read_prepared(quint64 request,
                                   const host::bundle_prepared& prepared)
{
    plugin_bundle_result result;
    result.request = request;
    const std::string prefix = "bundles/" + prepared.verified.id + "/";
    for (const host::verified_file& file : prepared.verified.files)
    {
        if (!file.path.starts_with(prefix) || file.path.size() == prefix.size())
        {
            result.problem = plugin_bundle_problem::files_not_accepted;
            result.files.clear();
            return result;
        }
        std::error_code ignored;
        const fs::file_status status =
            fs::symlink_status(file.full_path, ignored);
        std::ifstream in(file.full_path, std::ios::binary);
        if (ignored || status.type() != fs::file_type::regular || !in ||
            file.size > host::max_section_bytes)
        {
            result.problem = plugin_bundle_problem::files_unreadable;
            result.files.clear();
            return result;
        }
        QByteArray bytes(static_cast<qsizetype>(file.size), Qt::Uninitialized);
        in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        char extra = 0;
        const bool whole =
            static_cast<std::uint64_t>(in.gcount()) == file.size &&
            !in.read(&extra, 1) && in.gcount() == 0;
        const std::string hash = plug::to_hex(plug::sha512_of(std::string_view(
            bytes.constData(), static_cast<std::size_t>(bytes.size()))));
        if (!whole || hash != file.sha512)
        {
            result.problem = plugin_bundle_problem::files_unreadable;
            result.files.clear();
            return result;
        }
        plugin_bundle_file kept;
        kept.name = QString::fromUtf8(
            file.path.data() + prefix.size(),
            static_cast<qsizetype>(file.path.size() - prefix.size()));
        kept.data = std::move(bytes);
        result.files.push_back(std::move(kept));
    }
    return result;
}

/// The names that the Add dialog gave for a setting that names several
/// places: the text of a JSON array of names. Text that is not an array is
/// one name, so a caller that has one name does not have to write an array,
/// and a name with a comma in it stays whole.
std::vector<std::string> names_of_value(const QString& text)
{
    std::vector<std::string> names;
    const QJsonDocument parsed = QJsonDocument::fromJson(text.toUtf8());
    if (parsed.isArray())
    {
        for (const QJsonValue item : parsed.array())
            names.push_back(item.toString().toStdString());
        return names;
    }
    const QString one = text.trimmed();
    if (!one.isEmpty())
        names.push_back(one.toStdString());
    return names;
}

} // namespace

/// The bundle handler of each running plugin, by plugin id. Touched on the
/// service's strand only.
struct plugin_bundle_points
{
    std::map<std::string, host::bundle_point*, std::less<>> points;
};

namespace
{

/// A bundle handler that is findable while it lives. It is made, called and
/// destroyed on the service's strand, as every handler is, so the table needs
/// no lock.
class tracked_bundle_point final : public host::bundle_point
{
public:
    using host::bundle_point::prepare;

    tracked_bundle_point(std::unique_ptr<host::bundle_point> inner,
                         std::shared_ptr<plugin_bundle_points> table,
                         std::string plugin_id)
        : inner_(std::move(inner)), table_(std::move(table)),
          plugin_id_(std::move(plugin_id))
    {
        table_->points[plugin_id_] = this;
    }

    ~tracked_bundle_point() override
    {
        // Ends what waits first, so that the answers are made while the
        // handler can still be found to be gone.
        inner_.reset();
        const auto found = table_->points.find(plugin_id_);
        if (found != table_->points.end() && found->second == this)
            table_->points.erase(found);
    }

    bool take(const vss::plugin::api_message& message) override
    {
        return inner_->take(message);
    }
    void plugin_ready() override { inner_->plugin_ready(); }
    void instances_changed() override { inner_->instances_changed(); }
    void plugin_gone() override { inner_->plugin_gone(); }
    void prepare(host::bundle_ask ask, host::bundle_done done,
                 host::bundle_progress progress) override
    {
        inner_->prepare(std::move(ask), std::move(done), std::move(progress));
    }
    bool cancel(std::string_view section) override
    {
        return inner_->cancel(section);
    }

private:
    std::unique_ptr<host::bundle_point> inner_;
    std::shared_ptr<plugin_bundle_points> table_;
    std::string plugin_id_;
};

} // namespace

std::optional<licence_file_ref> licence_file_in_use(const licence_view& view)
{
    for (const licence_file_view& each : view.files)
    {
        if (each.in_use)
        {
            licence_file_ref ref;
            ref.file_name = each.file_name.toStdString();
            ref.machine_wide = each.machine_wide;
            return ref;
        }
    }
    return std::nullopt;
}

service_plugin_options default_service_plugin_options()
{
    service_plugin_options options;
    const fs::path programs = to_path(QCoreApplication::applicationDirPath());
    options.program_directory = programs;
    const plug::plugin_locations places = plug::plugin_locations_for(programs);
    options.roots = places.roots;
    options.policy_file = places.policy_file;
    for (const plug::plugin_root& root : places.roots)
    {
        if (root.scope == plug::plugin_scope::for_everyone)
            options.machine_folder_text = path_text(root.directory);
        if (root.scope == plug::plugin_scope::for_user)
        {
            options.user_folder_text = path_text(root.directory);
            options.user_root = root.directory;
        }
    }
    // The same places as `vss_cli plugin run`, so that Studio and the command
    // agree: the trust store in the user's Studio folder, and the plugins'
    // data beside it, not in the folder the plugins are installed in (a file
    // there would change a plugin's hash).
    const fs::path own = vss::machine::user_folder();
    if (!own.empty())
    {
        options.trust_file = own / "trust.json";
        options.data_root = own / "plugin-data";
        options.instances_file = own / "plugin-instances.json";
    }
    options.studio_version =
        QCoreApplication::applicationVersion().toStdString();
    options.seed = std::random_device{}();
    return options;
}

namespace
{

/// An engine error as the plain code the handler turns into an answer.
template <class T> error_code error_of(const result<T>& outcome)
{
    return outcome.has_error() ? outcome.error() : error_code{};
}

vss::fault_kind fault_for(plug::line_fault fault)
{
    switch (fault)
    {
    case plug::line_fault::parity:
        return vss::fault_kind::parity;
    case plug::line_fault::framing:
        return vss::fault_kind::framing;
    case plug::line_fault::overrun:
        return vss::fault_kind::overrun;
    case plug::line_fault::break_signal:
        return vss::fault_kind::break_condition;
    case plug::line_fault::hang_up:
        return vss::fault_kind::hangup;
    case plug::line_fault::disconnect:
        return vss::fault_kind::disconnect;
    }
    return vss::fault_kind::parity;
}

/// Nanoseconds from `from` to `to`, never negative: what a plugin is told the
/// clock of, as the capture handler and the decoder handler say it.
std::uint64_t nanoseconds_since(vss::time_point from,
                                vss::time_point to) noexcept
{
    if (to <= from)
        return 0;
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(to - from)
            .count());
}

/// One `fixture.data` holds at most this many bytes, and at most this long a
/// run of arrivals.  The first of the two to be reached ends the message; the
/// bytes that do not fit begin the next one.  The length of a run is counted
/// in nanoseconds, without sign.
constexpr std::size_t kFixtureGatherBytes = std::size_t{8} * 1024;
constexpr std::uint64_t kFixtureGatherNs = 1000000;
/// What one pump takes from the tap: enough for a second of a fast line, and
/// no more, so that the rest of the strand's work is not kept waiting.
constexpr std::size_t kFixtureTakeItems = 512;
constexpr std::size_t kFixtureTakeBytes = std::size_t{512} * 1024;

/// A fixture handler with the traffic of its ports told to it.  The handler
/// of a fixture never touches a port: the program that owns the ports says
/// what arrived on them, and this is the saying.
///
/// What a fixture hears is what the ports on the far side of its links take
/// in, so the tap watches those other ports and keeps only what they read
/// (`rx`): the bytes a program wrote at such a port are read in there and
/// carried to the fixture, while what the fixture answered is written *out*
/// there (`tx`).  Watching the fixture's own port instead would hand the
/// plugin its own replies back.  The lines the plugin is told of are the
/// DTR and RTS of those same ports, which is what the program set.
///
/// One tap per plugin, drained on the service's strand, where the bytes of one
/// port are gathered into one message.  Made, called and destroyed on that
/// strand, as every handler is.
class fed_fixture_point final : public host::fixture_point
{
public:
    fed_fixture_point(
        std::unique_ptr<host::fixture_point> inner, vss::hub& source,
        host::extension_context context,
        std::function<std::shared_ptr<vss::endpoint>(std::string_view)>
            find_port,
        std::function<std::vector<vss::endpoint_id>(std::string_view)>
            find_peers)
        : inner_(std::move(inner)), source_(source),
          context_(std::move(context)), find_port_(std::move(find_port)),
          find_peers_(std::move(find_peers)),
          alive_(std::make_shared<bool>(true))
    {
    }

    ~fed_fixture_point() override
    {
        // The tap goes first: a delivery that is running finds it gone.
        tap_.reset();
        *alive_ = false;
    }

    fed_fixture_point(const fed_fixture_point&) = delete;
    fed_fixture_point& operator=(const fed_fixture_point&) = delete;

    bool take(const vss::plugin::api_message& message) override
    {
        return inner_->take(message);
    }
    void plugin_ready() override
    {
        inner_->plugin_ready();
        watch();
    }
    void instances_changed() override
    {
        inner_->instances_changed();
        watch();
    }
    void plugin_gone() override
    {
        inner_->plugin_gone();
        tap_.reset();
        places_.clear();
        groups_.clear();
    }
    void sync() override { inner_->sync(); }
    host::fixture_counts counts() const override { return inner_->counts(); }
    std::size_t installed_sets() const override
    {
        return inner_->installed_sets();
    }
    void data_arrived(std::uint64_t instance, std::uint64_t ts_ns,
                      vss::bytes_view data) override
    {
        inner_->data_arrived(instance, ts_ns, data);
    }
    void lines_arrived(std::uint64_t instance, std::uint64_t ts_ns, bool dtr,
                       bool rts) override
    {
        inner_->lines_arrived(instance, ts_ns, dtr, rts);
    }

private:
    /// The bytes of one port that wait to be sent as one message.
    struct group
    {
        vss::byte_buffer bytes;
        /// The hub's time of the first of them.
        vss::time_point first{};
    };

    /// Puts the tap over the ports on the far side of this plugin's fixture
    /// ports' links.  Called when the plugin is ready and when its instances
    /// changed, which is the only time those ports change.  Which ports are
    /// watched is a choice of what is worth taking, not the rule of who may
    /// act: the owner still decides that, for every byte and every line.
    void watch()
    {
        if (!context_.instances)
            return;
        std::vector<host::tap_place> watched;
        std::map<std::string, std::uint64_t> by_place;
        for (const host::instance_view& view : context_.instances->views())
        {
            if (view.spec.kind != plug::extension_kind::fixture ||
                !context_.instances->running(view.spec.instance))
                continue;
            const std::vector<std::string> names =
                place_names_of(view.spec.params);
            if (names.size() != 1)
                continue;
            const std::shared_ptr<vss::endpoint> port =
                find_port_(names.front());
            if (!port)
                continue;
            // The place the tap reports keeps the fixture's own name, so the
            // bytes of the ports around it come back under it; a fixture with
            // no links has nothing to hear.
            std::vector<vss::endpoint_id> peers = find_peers_(names.front());
            if (peers.empty())
                continue;
            by_place.emplace(names.front(), view.spec.instance);
            watched.push_back(
                host::tap_place{names.front(), std::move(peers), 0});
        }
        if (watched.empty())
        {
            tap_.reset();
            places_.clear();
            groups_.clear();
            return;
        }
        if (!tap_)
        {
            started_ = vss::clock_type::now();
            tap_ = std::make_unique<host::traffic_tap>(source_,
                                                       std::move(watched));
            tap_->set_notify(
                [alive = alive_, this]
                {
                    if (*alive)
                        pump_later();
                },
                context_.executor);
        }
        else
            tap_->set_places(std::move(watched));
        places_ = std::move(by_place);
    }

    void pump_later()
    {
        if (pumping_posted_)
            return;
        pumping_posted_ = true;
        boost::asio::post(context_.executor,
                          [alive = alive_, this]
                          {
                              if (!*alive)
                                  return;
                              pumping_posted_ = false;
                              pump();
                          });
    }

    void pump()
    {
        if (!tap_)
            return;
        const host::tap_batch batch =
            tap_->take(kFixtureTakeItems, kFixtureTakeBytes);
        for (const host::tap_item& item : batch.items)
        {
            const auto found = places_.find(item.place);
            if (found == places_.end())
                continue;
            if (item.kind == host::tap_item_kind::data)
            {
                // Only what the watched port read: what it wrote is the
                // fixture's own answer, on its way to the program.
                if (item.direction == vss::data_direction::rx)
                    gather(found->second, item);
            }
            else if (item.kind == host::tap_item_kind::lines)
            {
                inner_->lines_arrived(found->second,
                                      nanoseconds_since(started_, item.when),
                                      item.lines.dtr(), item.lines.rts());
            }
        }
        for (const auto& [number, what] : groups_)
            send_group(number, what);
        groups_.clear();
        // More is waiting: let the rest of the strand go first.
        if (tap_ && tap_->queued_items() != 0)
            pump_later();
    }

    void gather(std::uint64_t instance, const host::tap_item& item)
    {
        if (!item.bytes)
            return;
        const vss::byte_buffer& data = *item.bytes;
        group& into = groups_[instance];
        const bool over_bytes =
            into.bytes.size() + data.size() > kFixtureGatherBytes;
        const bool over_time =
            !into.bytes.empty() &&
            nanoseconds_since(into.first, item.when) > kFixtureGatherNs;
        if (over_bytes || over_time)
        {
            send_group(instance, into);
            into.bytes.clear();
        }
        if (into.bytes.empty())
            into.first = item.when;
        into.bytes.insert(into.bytes.end(), data.begin(), data.end());
    }

    void send_group(std::uint64_t instance, const group& what)
    {
        if (what.bytes.empty())
            return;
        inner_->data_arrived(instance, nanoseconds_since(started_, what.first),
                             vss::bytes_view(what.bytes));
    }

    std::unique_ptr<host::fixture_point> inner_;
    vss::hub& source_;
    host::extension_context context_;
    std::function<std::shared_ptr<vss::endpoint>(std::string_view)> find_port_;
    /// The ports on the far side of a place's links.
    std::function<std::vector<vss::endpoint_id>(std::string_view)> find_peers_;
    /// False once this handler has gone, for what the tap posts.  Read and
    /// written on the service's strand only.
    std::shared_ptr<bool> alive_;
    std::unique_ptr<host::traffic_tap> tap_;
    /// The port the bytes of this instance are taken from, and the instance
    /// each port belongs to.
    std::map<std::string, std::uint64_t> places_;
    std::map<std::uint64_t, group> groups_;
    /// When this plugin began to have its ports watched: the start of the
    /// clock the plugin is told.
    vss::time_point started_{};
    bool pumping_posted_ = false;
};

} // namespace

std::shared_ptr<vss::endpoint>
ServicePluginBackend::find_endpoint(std::string_view name) const
{
    std::shared_ptr<const plugin_endpoint_table> table;
    {
        const std::scoped_lock lock(mutex_);
        table = writable_;
    }
    if (!table)
        return nullptr;
    const auto found = table->find(name);
    return found == table->end() ? nullptr : found->second;
}

std::vector<vss::endpoint_id>
ServicePluginBackend::find_peers(std::string_view name) const
{
    std::vector<vss::endpoint_id> out;
    const std::shared_ptr<vss::endpoint> port = find_endpoint(name);
    if (!port)
        return out;
    std::shared_ptr<const plugin_place_table> table;
    {
        const std::scoped_lock lock(mutex_);
        table = places_;
    }
    if (!table)
        return out;
    // The links of the setup, as the window has them: a link place names its
    // member ports.  Every other member of a link the port belongs to is on
    // the far side of it.
    for (const auto& [place, what] : *table)
    {
        static_cast<void>(place);
        if (what.kind != host::place_kind::link)
            continue;
        const std::vector<vss::endpoint_id>& ends = what.tap.endpoints;
        if (std::find(ends.begin(), ends.end(), port->id()) == ends.end())
            continue;
        for (const vss::endpoint_id peer : ends)
        {
            if (peer == port->id() ||
                std::find(out.begin(), out.end(), peer) != out.end())
                continue;
            out.push_back(peer);
        }
    }
    return out;
}

bool ServicePluginBackend::may_act_on(
    const std::shared_ptr<const host::plugin_instances>& instances,
    std::uint64_t instance, std::string_view place) const
{
    if (!instances)
        return false;
    const auto view = instances->find(instance);
    if (!view.has_value())
        return false;
    const std::shared_ptr<vss::endpoint> target = find_endpoint(place);
    if (!target)
        return false;
    std::shared_ptr<const plugin_place_table> places;
    {
        const std::scoped_lock lock(mutex_);
        places = places_;
    }
    for (const std::string& name : place_names_of(view->spec.params))
    {
        if (name == place)
            return true;
        if (!places)
            continue;
        const auto found = places->find(name);
        if (found == places->end() ||
            found->second.kind != host::place_kind::link)
            continue;
        const auto& ends = found->second.tap.endpoints;
        if (std::find(ends.begin(), ends.end(), target->id()) != ends.end())
            return true;
    }
    return false;
}

host::engine_owner ServicePluginBackend::make_engine_owner(
    const std::shared_ptr<const host::plugin_instances>& instances) const
{
    host::engine_owner owner;
    vss::studio* const studio = options_.studio;
    // The engine operations are done on the studio, so a program with none
    // offers none.
    if (studio == nullptr)
        return owner;
    const auto port_of =
        [this](std::string_view name) -> std::shared_ptr<vss::endpoint>
    { return find_endpoint(name); };
    // An instance acts on the places the user set up for it, and on the
    // ports of a link that is one of them.
    owner.may_act =
        [this, instances](std::uint64_t instance, std::string_view place)
    { return may_act_on(instances, instance, place); };
    owner.fault = [studio, port_of](std::string_view place,
                                    plug::line_fault fault) -> error_code
    {
        const auto port = port_of(place);
        if (!port)
            return make_error_code(vss::errc::not_found);
        return error_of(studio->inject_fault(port->id(), fault_for(fault)));
    };
    owner.lines = [port_of](std::string_view place,
                            const plug::engine_lines_message& asked)
        -> error_code
    {
        const auto port = port_of(place);
        if (!port)
            return make_error_code(vss::errc::not_found);
        vss::control_lines lines = port->lines();
        if (asked.cts)
            lines.set(vss::control_line::cts, *asked.cts);
        if (asked.dsr)
            lines.set(vss::control_line::dsr, *asked.dsr);
        if (asked.dcd)
            lines.set(vss::control_line::dcd, *asked.dcd);
        if (asked.ri)
            lines.set(vss::control_line::ri, *asked.ri);
        port->set_peer_inputs(lines);
        return {};
    };
    owner.write = [port_of](std::string_view place,
                            const vss::byte_buffer& data) -> error_code
    {
        const auto port = port_of(place);
        if (!port)
            return make_error_code(vss::errc::not_found);
        port->write(vss::bytes_view(data));
        return {};
    };
    owner.slot = [studio, port_of](std::string_view place,
                                   std::string_view slot,
                                   vss::bytes_view value) -> error_code
    {
        const auto port = port_of(place);
        if (!port)
            return make_error_code(vss::errc::not_found);
        return error_of(studio->set_slot(port->id(), slot, value));
    };
    owner.rules_generation =
        [studio, port_of](std::string_view place) -> std::optional<std::uint64_t>
    {
        const auto port = port_of(place);
        if (!port)
            return std::nullopt;
        return studio->rules_generation(port->id());
    };
    owner.install_rules =
        [studio](std::shared_ptr<const vss::rules::compiled_rule_set> set,
                 bool replace, std::vector<vss::rules::problem>& problems)
        -> vss::result<std::uint64_t>
    {
        const auto installed =
            replace ? studio->replace_rules(std::move(set), {}, &problems)
                    : studio->install_rules(std::move(set), {}, &problems);
        if (installed.has_error())
            return installed.error();
        return installed.value().generation;
    };
    owner.remove_rules = [studio, port_of](std::string_view place,
                                           std::uint64_t generation)
    {
        const auto port = port_of(place);
        if (!port)
            return;
        // Only the set this plugin put there: a set of the user's that took
        // its place is not removed.
        if (studio->rules_generation(port->id()) == generation)
            static_cast<void>(studio->remove_rules(port->id()));
    };
    return owner;
}

host::fixture_owner ServicePluginBackend::make_fixture_owner(
    const std::shared_ptr<const host::plugin_instances>& instances) const
{
    host::fixture_owner owner;
    vss::studio* const studio = options_.studio;
    // A fixture stands at a port of this program's own hub.  Without a
    // studio, or without the hub those ports belong to, there is no port for
    // a plugin to stand at and no fixture is offered at all.
    if (studio == nullptr || options_.hub == nullptr)
        return owner;
    const auto port_of =
        [this](std::string_view name) -> std::shared_ptr<vss::endpoint>
    { return find_endpoint(name); };
    // The port of a fixture is what the user set up for the instance: the one
    // place its settings name, and only a port whose device end is Studio's
    // own.  A plugin never names the port of its fixture, and a port of
    // another program, or one that reaches another computer, has no device
    // for a plugin to stand in for.
    owner.place_of = [instances, port_of](
                         std::uint64_t instance) -> std::optional<std::string>
    {
        if (!instances)
            return std::nullopt;
        const auto view = instances->find(instance);
        if (!view.has_value() ||
            view->spec.kind != plug::extension_kind::fixture)
        {
            return std::nullopt;
        }
        const std::vector<std::string> names =
            place_names_of(view->spec.params);
        if (names.size() != 1)
            return std::nullopt;
        const std::shared_ptr<vss::endpoint> port = port_of(names.front());
        if (!port || port->kind() != vss::endpoint_kind::mock)
            return std::nullopt;
        return names.front();
    };
    owner.may_act =
        [this, instances](std::uint64_t instance, std::string_view place)
    { return may_act_on(instances, instance, place); };
    // The bytes a fixture sends arrive at the port as if the device had sent
    // them: `endpoint::write` would hand them to the device instead, which a
    // mock only records.
    owner.write = [studio, port_of](std::string_view place,
                                    const vss::byte_buffer& data) -> error_code
    {
        const auto port = port_of(place);
        if (!port)
            return make_error_code(vss::errc::not_found);
        return error_of(studio->inject_data(port->id(), vss::bytes_view(data)));
    };
    // DTR and RTS are the fixture's own outputs, so the fixture sets them.
    owner.lines =
        [port_of](std::string_view place,
                  const plug::fixture_line_set_message& asked) -> error_code
    {
        const auto port = port_of(place);
        if (!port)
            return make_error_code(vss::errc::not_found);
        if (asked.dtr.has_value())
        {
            if (const auto failed =
                    port->set_line(vss::control_line::dtr, *asked.dtr))
                return failed;
        }
        if (asked.rts.has_value())
        {
            if (const auto failed =
                    port->set_line(vss::control_line::rts, *asked.rts))
                return failed;
        }
        return {};
    };
    owner.fault = [studio, port_of](std::string_view place,
                                    plug::line_fault fault) -> error_code
    {
        const auto port = port_of(place);
        if (!port)
            return make_error_code(vss::errc::not_found);
        return error_of(studio->inject_fault(port->id(), fault_for(fault)));
    };
    owner.serial_break = [studio,
                          port_of](std::string_view place,
                                   std::uint64_t duration_us) -> error_code
    {
        const auto port = port_of(place);
        if (!port)
            return make_error_code(vss::errc::not_found);
        return error_of(studio->send_break(
            port->id(), std::chrono::microseconds(duration_us)));
    };
    owner.rules_generation =
        [studio,
         port_of](std::string_view place) -> std::optional<std::uint64_t>
    {
        const auto port = port_of(place);
        if (!port)
            return std::nullopt;
        return studio->rules_generation(port->id());
    };
    // The set of a fixture stands as the fixture.  This build's engine names
    // the sets it can put on a port; when it will not take this one it says
    // so here, in the problem it reports, and the plugin is answered that.
    owner.install_rules =
        [studio](std::shared_ptr<const vss::rules::compiled_rule_set> set,
                 bool replace, std::vector<vss::rules::problem>& problems)
        -> vss::result<std::uint64_t>
    {
        const auto installed =
            replace ? studio->replace_rules(std::move(set), {}, &problems)
                    : studio->install_rules(std::move(set), {}, &problems);
        if (installed.has_error())
            return installed.error();
        return installed.value().generation;
    };
    owner.remove_rules =
        [studio, port_of](std::string_view place, std::uint64_t generation)
    {
        const auto port = port_of(place);
        if (!port)
            return;
        if (studio->rules_generation(port->id()) == generation)
            static_cast<void>(studio->remove_rules(port->id()));
    };
    return owner;
}

ServicePluginBackend::ServicePluginBackend(service_plugin_options options,
                                           QObject* parent)
    : PluginBackend(parent), options_(std::move(options)),
      guard_(boost::asio::make_work_guard(io_)),
      bundle_points_(std::make_shared<plugin_bundle_points>())
{
    // The service writes the trust store and the plugins write their data
    // here; neither makes the folders above them.
    std::error_code ignored;
    if (!options_.trust_file.empty())
        fs::create_directories(options_.trust_file.parent_path(), ignored);
    if (!options_.data_root.empty())
        fs::create_directories(options_.data_root, ignored);
    io_thread_ = std::thread([this] { io_.run(); });

    host::service_options service;
    service.roots = options_.roots;
    service.computer.program_directory = options_.program_directory;
    service.computer.policy_file = options_.policy_file;
    service.computer.trust_file = options_.trust_file;
    service.plan.data_root = options_.data_root;
    service.plan.seed = options_.seed;
    service.change_context_for_tests = options_.change_context_for_tests;
    // This program hands a plugin the licence file it uses.
    service.plan.capabilities.push_back(
        std::string(plug::licence_file_capability));
    // The host plays a recording onto a port (`timeline.load`) when it has a
    // hub to find the ports in; the handler is made for that case only.
    if (options_.hub != nullptr)
    {
        service.plan.capabilities.push_back(
            std::string(plug::timeline_capability));
        // A decoder that needs it gets a serial break as an item of its
        // stream, with a start time and a length (API 1.2).
        service.plan.capabilities.push_back(
            std::string(plug::events_break_capability));
    }
    // Panels: what a plugin sends is kept as the page draws it, and the page
    // is told. The sink runs on the service's strand and takes no long.
    {
        host::panel_sink sink;
        sink.view = [this](const std::string& plugin_id,
                           const std::string& panel_id,
                           const plug::panel_view& view)
        {
            plugin_panel_view mapped = map_panel_view(view);
            {
                const std::scoped_lock lock(mutex_);
                panel_views_[plugin_id][panel_id] = std::move(mapped);
                panel_refused_[plugin_id].erase(panel_id);
                ++panel_version_;
            }
            notify_snapshot_changed();
        };
        sink.refused = [this](const std::string& plugin_id,
                              const std::string& panel_id,
                              const std::string& problem)
        {
            {
                const std::scoped_lock lock(mutex_);
                QString& known = panel_refused_[plugin_id][panel_id];
                const QString now = QString::fromStdString(problem);
                if (known == now)
                    return;
                known = now;
                ++panel_version_;
            }
            notify_snapshot_changed();
        };
        sink.gone = [this](const std::string& plugin_id)
        {
            {
                const std::scoped_lock lock(mutex_);
                const std::size_t views = panel_views_.erase(plugin_id);
                if (panel_refused_.erase(plugin_id) + views == 0)
                    return;
                ++panel_version_;
            }
            notify_snapshot_changed();
        };
        panels_ = host::panel_hub::create(std::move(sink));
    }
    // The host takes `remote.call` and `remote.event` for the Remote plugin.
    service.plan.capabilities.push_back(std::string(host::remote_capability));
    // The engine operations that this program can do for a plugin.
    for (std::string& name :
         host::engine_capabilities(make_engine_owner(nullptr)))
        service.plan.capabilities.push_back(std::move(name));
    // Standing in for a device at one of this program's ports.  The one name
    // is offered only when every function of it is there, so that what a
    // plugin is told it may use and what the handler answers cannot differ.
    // A plugin whose manifest needs it only starts on a Studio that offers it.
    const std::vector<std::string> fixture_names =
        host::fixture_capabilities(make_fixture_owner(nullptr));
    fixture_offered_ = !fixture_names.empty();
    for (std::string name : fixture_names)
        service.plan.capabilities.push_back(std::move(name));
    // Using a serial device by itself, and the files the user picked.
    if (options_.studio != nullptr && options_.hub != nullptr)
    {
        devices_ = host::device_hub::create(
            options_.serial_devices
                ? make_device_owner(*options_.studio, *options_.hub,
                                    options_.serial_devices)
                : make_device_owner(*options_.studio, *options_.hub));
        service.plan.capabilities.push_back(
            std::string(plug::device_session_capability));
    }
    service.plan.capabilities.push_back(
        std::string(plug::chosen_files_capability));
    // Studio's other engine capabilities are not offered to plugins yet.
    capabilities_ = service.plan.capabilities;
    service.licence = [this]
    {
        const std::scoped_lock lock(mutex_);
        return licence_;
    };
    // What a running plugin may ask beyond the common messages: record, show
    // a code, ask for a control session. The factory runs on the service's
    // strand; what it makes never touches a GUI object.
    service.extensions = [this](const host::extension_context& context)
    { return make_handlers(context); };
    service_ = host::plugin_service::create(
        io_.get_executor(), slow_.get_executor(), std::move(service));
    service_->on_change([this] { after_change(); });
    // What the user asked of each plugin last time. The service keeps the
    // list whether or not the plugin runs.
    load_instances();
    for (const auto& each : instances_)
        service_->set_instances(each.first, each.second.list);
    service_->rescan();
}

ServicePluginBackend::~ServicePluginBackend()
{
    try
    {
        shut_down();
    }
    catch (...)
    {
        // best effort: nothing more can be done at the end of the program.
    }
}

void ServicePluginBackend::shut_down()
{
    if (down_.exchange(true))
        return;
    // The hub outlives this object in a handler that is still running, so it
    // is told to say nothing more.
    if (panels_)
        panels_->set_sink({});
    // A dialog nobody has answered is answered no: nothing waits on one.
    answer_all_prompts_no();
    // Every plugin is asked to stop and then ended. The service bounds this
    // at five seconds; the wait here is a little longer, and nothing on the
    // GUI thread depends on a plugin answering.
    auto done = std::make_shared<std::promise<void>>();
    std::future<void> finished = done->get_future();
    service_->shut_down([done] { done->set_value(); });
    finished.wait_for(std::chrono::seconds(7));
    // Gives every device back, and starts the ports that gave one up.
    devices_.reset();
    guard_.reset();
    io_.stop();
    if (io_thread_.joinable())
        io_thread_.join();
    slow_.join();
}

namespace
{

/// Beside the plugins in the file of the instances. No plugin has this id. An
/// older Studio reads it as a plugin with no instances.
constexpr char kInstancesFormatKey[] = "$format";
/// 2: what was set up at a port goes when the port is deleted.
constexpr int kInstancesFormat = 2;

} // namespace

void ServicePluginBackend::load_instances()
{
    if (options_.instances_file.empty())
        return;
    QFile file(QString::fromStdWString(options_.instances_file.wstring()));
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        return;
    const QJsonObject all = document.object();
    old_places_gone_ = all.value(QLatin1String(kInstancesFormatKey)).toInt() >=
                       kInstancesFormat;
    for (auto plugin = all.begin(); plugin != all.end(); ++plugin)
    {
        if (plugin.key() == QLatin1String(kInstancesFormatKey))
            continue;
        const QJsonObject one = plugin.value().toObject();
        kept_instances kept;
        kept.next = static_cast<std::uint64_t>(
            std::max(1.0, one.value(QStringLiteral("next")).toDouble(1)));
        for (const QJsonValue value :
             one.value(QStringLiteral("list")).toArray())
        {
            const QJsonObject item = value.toObject();
            host::instance_spec spec;
            spec.instance = static_cast<std::uint64_t>(
                item.value(QStringLiteral("instance")).toDouble(0));
            const std::string kind_text =
                item.value(QStringLiteral("kind")).toString().toStdString();
            bool known = false;
            for (const plug::extension_kind each :
                 {plug::extension_kind::generator,
                  plug::extension_kind::fixture, plug::extension_kind::modifier,
                  plug::extension_kind::adapter, plug::extension_kind::decoder})
            {
                if (plug::to_string(each) == kind_text)
                {
                    spec.kind = each;
                    known = true;
                }
            }
            if (spec.instance == 0 || !known)
                continue;
            spec.type =
                item.value(QStringLiteral("type")).toString().toStdString();
            spec.params =
                item.value(QStringLiteral("params")).toString().toStdString();
            if (spec.params.empty())
                spec.params = "{}";
            kept.next = std::max(kept.next, spec.instance + 1);
            kept.list.push_back(std::move(spec));
        }
        instances_.emplace(plugin.key().toStdString(), std::move(kept));
    }
}

void ServicePluginBackend::upgrade_saved_instances()
{
    // A setting that names several places was kept as one text of the names
    // joined by commas, before the manifest could say `multiple`. Once the
    // manifest is known, the text is split into the list, which is what is
    // written from then on.
    const auto now = service_->snapshot();
    if (!now)
        return;
    for (const host::service_plugin& plugin : now->plugins)
    {
        if (!plugin.declared.has_value())
            continue;
        const plug::manifest& declared = *plugin.declared;
        const auto kept = instances_.find(plugin.id);
        if (kept == instances_.end())
            continue;
        bool changed = false;
        for (host::instance_spec& spec : kept->second.list)
        {
            std::string upgraded = plug::upgrade_parameters(
                declared_parameters(declared.extension_points, spec.kind,
                                    spec.type),
                spec.params);
            if (upgraded == spec.params)
                continue;
            spec.params = std::move(upgraded);
            changed = true;
        }
        if (!changed)
            continue;
        save_instances();
        service_->set_instances(plugin.id, kept->second.list);
    }
}

void ServicePluginBackend::save_instances() const
{
    if (options_.instances_file.empty())
        return;
    QJsonObject all;
    if (old_places_gone_)
        all.insert(QLatin1String(kInstancesFormatKey), kInstancesFormat);
    for (const auto& each : instances_)
    {
        QJsonArray list;
        for (const host::instance_spec& spec : each.second.list)
        {
            const std::string_view kind = plug::to_string(spec.kind);
            QJsonObject item;
            item.insert(QStringLiteral("instance"),
                        static_cast<double>(spec.instance));
            item.insert(QStringLiteral("kind"),
                        QString::fromUtf8(kind.data(),
                                          static_cast<qsizetype>(kind.size())));
            item.insert(QStringLiteral("type"),
                        QString::fromStdString(spec.type));
            item.insert(QStringLiteral("params"),
                        QString::fromStdString(spec.params));
            list.append(item);
        }
        QJsonObject one;
        one.insert(QStringLiteral("next"),
                   static_cast<double>(each.second.next));
        one.insert(QStringLiteral("list"), list);
        all.insert(QString::fromStdString(each.first), one);
    }
    QSaveFile file(QString::fromStdWString(options_.instances_file.wstring()));
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
    static_cast<void>(file.commit());
}

std::optional<host::capture_place>
ServicePluginBackend::find_place(std::string_view name) const
{
    std::shared_ptr<const plugin_place_table> table;
    {
        const std::scoped_lock lock(mutex_);
        table = places_;
    }
    if (!table)
        return std::nullopt;
    const auto found = table->find(name);
    if (found == table->end())
        return std::nullopt;
    return found->second;
}

std::shared_ptr<host::decode_store>
ServicePluginBackend::store_for(const std::string& plugin_id,
                                std::uint64_t instance, bool make)
{
    const std::scoped_lock lock(mutex_);
    const auto key = std::make_pair(plugin_id, instance);
    const auto found = stores_.find(key);
    if (found != stores_.end())
        return found->second;
    if (!make)
        return nullptr;
    auto store = std::make_shared<host::decode_store>();
    stores_.emplace(key, store);
    return store;
}

void ServicePluginBackend::forget_stores(const std::string& plugin_id,
                                         std::optional<std::uint64_t> instance)
{
    const std::scoped_lock lock(mutex_);
    for (auto each = stores_.begin(); each != stores_.end();)
    {
        if (each->first.first == plugin_id &&
            (!instance.has_value() || each->first.second == *instance))
            each = stores_.erase(each);
        else
            ++each;
    }
}

plugin_found_ptr ServicePluginBackend::found(const QString& plugin_id,
                                             quint64 instance) const
{
    std::shared_ptr<host::decode_store> store;
    {
        const std::scoped_lock lock(mutex_);
        const auto each =
            stores_.find(std::make_pair(plugin_id.toStdString(), instance));
        if (each == stores_.end())
            return nullptr;
        store = each->second;
    }
    // The store's own windows: nothing here waits on the plugin or its
    // strand.
    return map_decode_snapshot(*store->snapshot());
}

plugin_frames ServicePluginBackend::frames_after(const QString& plugin_id,
                                                 quint64 instance,
                                                 quint64 after) const
{
    std::shared_ptr<host::decode_store> store;
    {
        const std::scoped_lock lock(mutex_);
        const auto each =
            stores_.find(std::make_pair(plugin_id.toStdString(), instance));
        if (each == stores_.end())
            return {{}, after};
        store = each->second;
    }
    return map_decoded_frames(store->records_since(after));
}

QStringList ServicePluginBackend::place_names() const
{
    std::shared_ptr<const plugin_place_table> table;
    {
        const std::scoped_lock lock(mutex_);
        table = places_;
    }
    QStringList names;
    if (table)
    {
        for (const auto& each : *table)
            names << QString::fromStdString(each.first);
    }
    return names;
}

void ServicePluginBackend::add_instance(const QString& plugin_id,
                                        const QString& point_id,
                                        const QMap<QString, QString>& values)
{
    boost::asio::post(
        slow_,
        [this, plugin_id, point_id, values]
        {
            const auto now = service_->snapshot();
            const std::string id = plugin_id.toStdString();
            const host::service_plugin* plugin = nullptr;
            for (const host::service_plugin& each : now->plugins)
            {
                if (each.id == id && each.declared.has_value())
                {
                    plugin = &each;
                    break;
                }
            }
            if (plugin == nullptr)
                return;
            const plug::extension_point* point = nullptr;
            for (const plug::extension_point& each :
                 plugin->declared->extension_points)
            {
                if (QString::fromStdString(each.id) == point_id)
                    point = &each;
            }
            if (point == nullptr)
                return;
            kept_instances& kept = instances_[id];
            const auto have =
                std::count_if(kept.list.begin(), kept.list.end(),
                              [point](const host::instance_spec& spec)
                              { return spec.type == point->id; });
            if (static_cast<std::uint64_t>(have) >= point->max_instances)
                return;
            // The settings a plugin starts with are its defaults and what the
            // person gave, checked against the description. A point with a
            // setting that has no default and was not given cannot be made.
            // A decoder reads the place the user chose. When it declares no
            // setting called `place`, the place is not one of its settings:
            // it is added to the checked settings below, where the host
            // reads it from.
            const QString place_key = QStringLiteral("place");
            const bool declares_place = std::any_of(
                point->parameters.begin(), point->parameters.end(),
                [](const plug::parameter& each) { return each.id == "place"; });
            const bool implicit_place =
                point->kind == plug::extension_kind::decoder &&
                !declares_place && values.contains(place_key);
            std::vector<plug::raw_parameter> given;
            for (auto each = values.begin(); each != values.end(); ++each)
            {
                if (implicit_place && each.key() == place_key)
                    continue;
                plug::raw_parameter raw;
                raw.id = each.key().toStdString();
                raw.value = each.value().toStdString();
                // The dialog gives text. The description says what each
                // setting is; a value that does not read as that type is
                // left as text, and the check below turns it down.
                for (const plug::parameter& declared : point->parameters)
                {
                    if (declared.id != raw.id)
                        continue;
                    bool read = false;
                    switch (declared.type)
                    {
                    case plug::parameter_type::boolean:
                        if (each.value() == QLatin1String("true") ||
                            each.value() == QLatin1String("false"))
                            raw.value = each.value() == QLatin1String("true");
                        break;
                    case plug::parameter_type::integer:
                    {
                        const qlonglong whole = each.value().toLongLong(&read);
                        if (read)
                            raw.value = static_cast<std::int64_t>(whole);
                        break;
                    }
                    case plug::parameter_type::number:
                    {
                        const double real = each.value().toDouble(&read);
                        if (read)
                            raw.value = real;
                        break;
                    }
                    case plug::parameter_type::port:
                    case plug::parameter_type::link:
                    case plug::parameter_type::place:
                        // A setting that names several places is a list: the
                        // dialog gives the text of a JSON array of the names,
                        // and a text that is not one is one name.
                        if (declared.multiple)
                            raw.value = names_of_value(each.value());
                        break;
                    default:
                        break;
                    }
                    break;
                }
                given.push_back(std::move(raw));
            }
            const plug::validation checked =
                plug::validate(point->parameters, given);
            if (!checked.ok())
                return;
            host::instance_spec spec;
            spec.instance = kept.next++;
            spec.kind = point->kind;
            spec.type = point->id;
            spec.params =
                plug::to_json(checked.values, plug::value_source::user);
            if (implicit_place)
            {
                QJsonObject settings =
                    QJsonDocument::fromJson(
                        QByteArray::fromStdString(spec.params))
                        .object();
                settings.insert(place_key, values.value(place_key));
                spec.params =
                    QJsonDocument(settings).toJson(QJsonDocument::Compact)
                        .toStdString();
            }
            // A fixture stands in for the device at one port. A setup that
            // names a fixture asks for it each time it opens, and the
            // instance the last run kept is that fixture: asking again must
            // not make a second one that answers at the same port.
            if (spec.kind == plug::extension_kind::fixture)
            {
                const std::vector<std::string> wanted =
                    place_names_of(spec.params, point->parameters);
                if (!wanted.empty() &&
                    std::any_of(kept.list.begin(), kept.list.end(),
                                [&](const host::instance_spec& each)
                                {
                                    return each.kind == spec.kind &&
                                           each.type == spec.type &&
                                           place_names_of(each.params,
                                                          point->parameters) ==
                                               wanted;
                                }))
                {
                    --kept.next;
                    return;
                }
            }
            // A decoder with the same settings finds the same frames in the
            // same place: a second one only shows each of them twice.
            if (spec.kind == plug::extension_kind::decoder &&
                std::any_of(kept.list.begin(), kept.list.end(),
                            [&spec](const host::instance_spec& each)
                            {
                                return each.kind == spec.kind &&
                                       each.type == spec.type &&
                                       each.params == spec.params;
                            }))
            {
                --kept.next;
                return;
            }
            kept.list.push_back(std::move(spec));
            save_instances();
            service_->set_instances(id, kept.list);
        });
}

void ServicePluginBackend::remove_instance(const QString& plugin_id,
                                           quint64 number)
{
    // An instance that a panel made is the service's own, never in the list
    // that is saved: it is stopped there.
    if (number >= host::transient_instance_base)
    {
        service_->remove_transient_instance(plugin_id.toStdString(), number);
        return;
    }
    boost::asio::post(slow_,
                      [this, plugin_id, number]
                      {
                          const std::string id = plugin_id.toStdString();
                          const auto found = instances_.find(id);
                          if (found == instances_.end())
                              return;
                          std::erase_if(
                              found->second.list,
                              [number](const host::instance_spec& spec)
                              { return spec.instance == number; });
                          forget_stores(id, number);
                          save_instances();
                          service_->set_instances(id, found->second.list);
                      });
}

void ServicePluginBackend::drop_instance(const QString& plugin_id,
                                         const QString& type_id,
                                         const QString& place)
{
    boost::asio::post(
        slow_,
        [this, plugin_id, type_id, place]
        {
            const std::string id = plugin_id.toStdString();
            const std::string type = type_id.toStdString();
            const auto found = instances_.find(id);
            if (found == instances_.end())
                return;
            // The canvas knows the port it made, not the number this list
            // gave the instance.  The instance's settings name the port, so
            // the settings say which instance is meant.
            const auto mine =
                [&type, &place](const host::instance_spec& spec)
            {
                if (spec.type != type)
                    return false;
                const QJsonDocument given = QJsonDocument::fromJson(
                    QByteArray::fromStdString(spec.params));
                if (!given.isObject())
                    return false;
                const QJsonObject settings = given.object();
                for (auto each = settings.constBegin();
                     each != settings.constEnd(); ++each)
                {
                    if (each.value().isString() && each.value().toString()
                                                     == place)
                    {
                        return true;
                    }
                }
                return false;
            };
            std::vector<std::uint64_t> numbers;
            for (const host::instance_spec& spec : found->second.list)
            {
                if (mine(spec))
                    numbers.push_back(spec.instance);
            }
            if (numbers.empty())
                return;
            std::erase_if(
                found->second.list,
                [&numbers](const host::instance_spec& spec)
                {
                    return std::find(numbers.begin(), numbers.end(),
                                     spec.instance)
                           != numbers.end();
                });
            for (const std::uint64_t number : numbers)
                forget_stores(id, number);
            save_instances();
            service_->set_instances(id, found->second.list);
        });
}

void ServicePluginBackend::set_writable_ports(
    std::shared_ptr<const plugin_endpoint_table> ports)
{
    {
        const std::scoped_lock lock(mutex_);
        writable_ = std::move(ports);
    }
    // A fixture that was made before its port was (a setup is opening) asks
    // for the port again now that it may be there.
    if (service_)
        service_->places_changed();
}

void ServicePluginBackend::set_places(
    std::shared_ptr<const plugin_place_table> places)
{
    std::map<std::string, std::string> renamed;
    std::set<std::string> gone;
    {
        const std::scoped_lock lock(mutex_);
        if (places_ && places)
        {
            renamed = renamed_places(*places_, *places);
            if (deletions_held_ == 0)
                gone =
                    deleted_places(deleted_ports_, *places_, *places, renamed);
        }
        places_ = std::move(places);
    }
    if (!renamed.empty())
        boost::asio::post(slow_, [this, renamed = std::move(renamed)]
                          { follow_renamed_places(renamed); });
    if (!gone.empty())
        boost::asio::post(slow_,
                          [this, gone = std::move(gone)]
                          {
                              drop_instances_at([&gone](const std::string& name)
                                                { return gone.contains(name); },
                                                true);
                          });
}

void ServicePluginBackend::port_deleted(const QString& name,
                                        vss::endpoint_id id)
{
    const std::scoped_lock lock(mutex_);
    deleted_ports_[id] = name.toStdString();
}

void ServicePluginBackend::setup_closed()
{
    const std::scoped_lock lock(mutex_);
    deleted_ports_.clear();
}

void ServicePluginBackend::hold_deleted_ports(bool hold)
{
    const std::scoped_lock lock(mutex_);
    deletions_held_ += hold ? 1 : -1;
}

std::vector<plug::parameter>
ServicePluginBackend::declared_settings(const std::string& plugin_id,
                                        const host::instance_spec& spec) const
{
    const auto now = service_->snapshot();
    if (!now)
        return {};
    for (const host::service_plugin& plugin : now->plugins)
    {
        if (plugin.id != plugin_id || !plugin.declared.has_value())
            continue;
        const auto declared = declared_parameters(
            plugin.declared->extension_points, spec.kind, spec.type);
        return {declared.begin(), declared.end()};
    }
    return {};
}

void ServicePluginBackend::drop_instances_at(
    const std::function<bool(const std::string&)>& goes, bool keep)
{
    // Undo goes back over a limited number of steps, so no more than this is
    // of use to it.
    constexpr std::size_t kDroppedKept = 256;
    std::vector<std::string> changed;
    for (auto& [id, kept] : instances_)
    {
        const auto taken = std::erase_if(
            kept.list,
            [&](const host::instance_spec& spec)
            {
                std::vector<std::string> places =
                    place_names_of(spec.params, declared_settings(id, spec));
                if (std::ranges::none_of(places, goes))
                    return false;
                forget_stores(id, spec.instance);
                if (keep)
                    dropped_.push_back({id, spec, std::move(places)});
                return true;
            });
        if (taken != 0)
            changed.push_back(id);
    }
    if (dropped_.size() > kDroppedKept)
        dropped_.erase(dropped_.begin(),
                       dropped_.end() -
                           static_cast<std::ptrdiff_t>(kDroppedKept));
    if (changed.empty())
        return;
    // Saved before the service says that they went, so that what the window
    // shows as gone does not come back when Studio ends at that moment.
    save_instances();
    for (const std::string& id : changed)
        service_->set_instances(id, instances_[id].list);
}

void ServicePluginBackend::places_came_back(const QStringList& names)
{
    if (names.isEmpty())
        return;
    boost::asio::post(
        slow_,
        [this, names]
        {
            const auto back = [&names](const std::string& name)
            { return names.contains(QString::fromStdString(name)); };
            std::set<std::string> changed;
            for (auto each = dropped_.begin(); each != dropped_.end();)
            {
                if (std::ranges::none_of(each->places, back))
                {
                    ++each;
                    continue;
                }
                kept_instances& kept = instances_[each->plugin_id];
                // Redo of a placement asks the plugin for its fixture itself.
                const bool there = std::ranges::any_of(
                    kept.list,
                    [&](const host::instance_spec& other)
                    {
                        if (other.kind != each->spec.kind ||
                            other.type != each->spec.type)
                            return false;
                        return other.params == each->spec.params ||
                               (other.kind == plug::extension_kind::fixture &&
                                place_names_of(other.params,
                                               declared_settings(
                                                   each->plugin_id, other)) ==
                                    each->places);
                    });
                if (!there)
                {
                    each->spec.instance = kept.next++;
                    kept.list.push_back(std::move(each->spec));
                    changed.insert(each->plugin_id);
                }
                each = dropped_.erase(each);
            }
            if (changed.empty())
                return;
            save_instances();
            for (const std::string& id : changed)
                service_->set_instances(id, instances_[id].list);
        });
}

void ServicePluginBackend::forget_old_places(const QStringList& there)
{
    boost::asio::post(
        slow_,
        [this, there]
        {
            if (old_places_gone_)
                return;
            old_places_gone_ = true;
            drop_instances_at(
                [&there](const std::string& name)
                { return !there.contains(QString::fromStdString(name)); },
                false);
            save_instances();
        });
}

void ServicePluginBackend::follow_renamed_places(
    const std::map<std::string, std::string>& renamed)
{
    // The settings of an instance name its ports. A decoder keeps the settings
    // it was started with, so it starts again, as an instance of its own.
    const auto now = service_->snapshot();
    std::vector<std::string> changed;
    for (auto& [id, kept] : instances_)
    {
        std::vector<plug::extension_point> points;
        if (now)
        {
            for (const host::service_plugin& plugin : now->plugins)
            {
                if (plugin.id == id && plugin.declared.has_value())
                    points = plugin.declared->extension_points;
            }
        }
        bool mine = false;
        for (host::instance_spec& spec : kept.list)
        {
            if (spec.kind != plug::extension_kind::decoder)
                continue;
            std::string params = with_renamed_places(
                spec.params, renamed,
                declared_parameters(points, spec.kind, spec.type));
            if (params == spec.params)
                continue;
            forget_stores(id, spec.instance);
            spec.instance = kept.next++;
            spec.params = std::move(params);
            mine = true;
        }
        if (mine)
            changed.push_back(id);
    }
    if (changed.empty())
        return;
    // Saved first, as in drop_instances_at.
    save_instances();
    for (const std::string& id : changed)
        service_->set_instances(id, instances_[id].list);
}

std::vector<std::unique_ptr<host::extension_handler>>
ServicePluginBackend::make_handlers(const host::extension_context& context)
{
    std::vector<std::unique_ptr<host::extension_handler>> handlers;
    if (options_.hub != nullptr)
    {
        handlers.push_back(host::make_capture_point(
            context, *options_.hub,
            [this](std::string_view name) { return find_place(name); }));
        // Decoding: the places an instance reads come from its settings, and
        // what it finds goes to a store of its own that the page reads.
        handlers.push_back(host::make_decoder_point(
            context, *options_.hub,
            [this](std::string_view name) { return find_place(name); },
            [this, id = context.plugin_id, instances = context.instances,
             points = context.declared_points](
                std::uint64_t number) -> std::optional<host::decoder_target>
            {
                if (!instances)
                    return std::nullopt;
                const auto view = instances->find(number);
                if (!view.has_value())
                    return std::nullopt;
                host::decoder_target target;
                target.places = place_names_of(
                    view->spec.params,
                    declared_parameters(points, view->spec.kind,
                                        view->spec.type));
                if (target.places.empty() || target.places.size() > 64)
                    return std::nullopt;
                target.store = store_for(id, number, true);
                target.log = triggers_;
                return target;
            }));
    }
    if (options_.hub != nullptr)
    {
        // Replay into a port: the ports come from a table published from the
        // GUI thread, and the timing an instance declared from the manifest
        // of the plugin as the service holds it.
        host::generator_owner owner;
        owner.find_port =
            [this](std::string_view name) -> std::shared_ptr<vss::endpoint>
        {
            std::shared_ptr<const plugin_endpoint_table> table;
            {
                const std::scoped_lock lock(mutex_);
                table = writable_;
            }
            if (!table)
                return nullptr;
            const auto found = table->find(name);
            return found == table->end() ? nullptr : found->second;
        };
        owner.timing_of = [this, id = context.plugin_id](std::string_view point)
        {
            const auto now = service_->snapshot();
            for (const host::service_plugin& each : now->plugins)
            {
                if (each.id != id || !each.declared.has_value())
                    continue;
                for (const plug::extension_point& declared :
                     each.declared->extension_points)
                {
                    if (declared.id == point)
                        return declared.timing.type == plug::timing_class::rules
                                   ? host::feed_timing::rules
                                   : host::feed_timing::async;
                }
            }
            return host::feed_timing::async;
        };
        // Replay of a recording onto a port (`timeline.load`) writes to the
        // same ports a generator does.  An instance of a fixture plays
        // through the fixture's own write, so the bytes arrive at its mock
        // port as the device sent them.
        handlers.push_back(host::make_timeline_point(
            context, owner.find_port, slow_.get_executor(),
            make_fixture_owner(context.instances)));
        handlers.push_back(
            host::make_generator_point(context, std::move(owner)));
    }
    // The panels of the plugin: `panel.state` in, `panel.event` out, and the
    // instances a panel makes.
    // The paths the user picks there are the only files it can open.
    const auto chosen = std::make_shared<host::chosen_paths>();
    handlers.push_back(panels_->make_point(context, chosen));
    handlers.push_back(
        host::make_file_point(context, chosen, slow_.get_executor()));
    if (devices_)
        handlers.push_back(devices_->make_point(context));
    // A section of the support bundle: the support bundle dialog asks for one
    // through `prepare_bundle_section`, which finds this handler by plugin id.
    handlers.push_back(std::make_unique<tracked_bundle_point>(
        host::make_bundle_point(
            context, slow_.get_executor(),
            reserved_bundle_sections(context.plugin_id, context.official)),
        bundle_points_, context.plugin_id));
    // The licence file, as it was read on the slow thread: a copy of bytes
    // held here, never a read on the service's strand.
    handlers.push_back(host::make_licence_point(
        context,
        [this]() -> std::optional<vss::byte_buffer>
        {
            std::shared_ptr<const vss::byte_buffer> bytes;
            {
                const std::scoped_lock lock(mutex_);
                bytes = licence_bytes_;
            }
            if (!bytes)
                return std::nullopt;
            return *bytes;
        }));
    // A plugin that stands in for a device at one of Studio's own ports:
    // `fixture.create` for each running instance of a fixture type, what
    // arrives at that port told to the plugin, and what the plugin answers
    // done at the port.  This stands before the engine handler on purpose:
    // the rule set of a fixture's port is the fixture handler's message,
    // because a place holds one set and the delayed replies of the plugin go
    // onto it.
    //
    // `fixture_offered_` says the capability was published, which needs every
    // function of the fixture owner, and `make_fixture_owner` gives none
    // without a hub to stand the fixture at.  The hub is tested here as well,
    // as the two blocks above do, so this function settles for itself that
    // the hub it hands over is there.
    if (fixture_offered_ && options_.hub != nullptr)
    {
        handlers.push_back(std::make_unique<fed_fixture_point>(
            host::make_fixture_point(context,
                                     make_fixture_owner(context.instances)),
            *options_.hub, context,
            [this](std::string_view name) { return find_endpoint(name); },
            [this](std::string_view name) { return find_peers(name); }));
    }
    // Faults, lines, writes, rule sets and slots for what a plugin decided.
    handlers.push_back(
        host::make_engine_point(context, make_engine_owner(context.instances)));
    // What the decoders found, for a plugin that asks afterwards.
    handlers.push_back(host::make_trigger_point(context, triggers_));
    handlers.push_back(host::make_secret_point(
        context, [this](const host::secret_to_show& secret,
                        std::function<void(bool)> done)
        { ask_secret(secret, std::move(done)); }));
    handlers.push_back(host::make_control_point(
        context, [this](const host::control_approval_request& request,
                        std::function<void(bool)> done)
        { ask_control(request, std::move(done)); }));
    // What an adapter says it listens on, for the plugin's page.
    handlers.push_back(host::make_adapter_point(context));
    // The other computer of a seat: only the official Remote plugin may be
    // asked to send a request there, and only it may hand back what the
    // other computer sends.
    if (host::remote_point_allowed(context))
    {
        host::remote_hooks hooks;
        hooks.attached = [this](std::shared_ptr<host::remote_relay> relay)
        {
            {
                const std::scoped_lock lock(mutex_);
                remote_relay_ = std::move(relay);
            }
            notify_remote_state_changed();
        };
        hooks.event = [this](host::remote_event_in event)
        {
            plugin_remote_event out;
            out.event = QByteArray::fromStdString(event.event);
            out.data =
                QByteArray(reinterpret_cast<const char*>(event.data.data()),
                           static_cast<qsizetype>(event.data.size()));
            notify_remote_event(std::move(out));
        };
        handlers.push_back(host::make_remote_point(context, std::move(hooks)));
    }
    return handlers;
}

bool ServicePluginBackend::remote_ready() const
{
    std::shared_ptr<host::remote_relay> relay;
    {
        const std::scoped_lock lock(mutex_);
        relay = remote_relay_;
    }
    return relay != nullptr && relay->ready();
}

quint64 ServicePluginBackend::remote_call(const QString& call,
                                          const QByteArray& args,
                                          const QByteArray& data,
                                          int timeout_ms)
{
    if (down_.load())
        return 0;
    std::shared_ptr<host::remote_relay> relay;
    {
        const std::scoped_lock lock(mutex_);
        relay = remote_relay_;
    }
    const quint64 number = next_remote_call_.fetch_add(1);
    host::remote_ask ask;
    ask.call = call.toStdString();
    ask.args = args.isEmpty() ? std::string("{}") : args.toStdString();
    const auto* const first =
        reinterpret_cast<const std::uint8_t*>(data.constData());
    ask.data.assign(first, first + data.size());
    ask.timeout = std::chrono::milliseconds(timeout_ms);
    const auto finish = [this, number](host::remote_outcome outcome)
    {
        plugin_remote_answer answer;
        answer.request = number;
        answer.answered = outcome.answered;
        answer.error_value = QString::fromStdString(outcome.value);
        answer.message = QString::fromStdString(outcome.message);
        answer.result = QByteArray::fromStdString(outcome.result);
        answer.data =
            QByteArray(reinterpret_cast<const char*>(outcome.data.data()),
                       static_cast<qsizetype>(outcome.data.size()));
        notify_remote_answered(answer);
    };
    if (!relay)
    {
        host::remote_outcome none;
        none.value = "plugin_unavailable";
        none.message = "the Remote plugin is not running";
        finish(std::move(none));
        return number;
    }
    relay->call(std::move(ask), finish);
    return number;
}

void ServicePluginBackend::ask_secret(const host::secret_to_show& secret,
                                      std::function<void(bool)> done)
{
    const quint64 id = next_prompt_.fetch_add(1);
    {
        const std::scoped_lock lock(mutex_);
        if (!down_.load())
        {
            secret_done_.emplace(id, std::move(done));
            done = nullptr;
        }
    }
    if (done)
    {
        done(false);
        return;
    }
    plugin_secret_request request;
    request.id = id;
    request.plugin_id = QString::fromStdString(secret.plugin_id);
    request.plugin_name = QString::fromStdString(secret.plugin_name);
    request.label = QString::fromStdString(secret.label);
    request.text = QString::fromStdString(secret.text);
    request.seconds = static_cast<int>(secret.expires.count());
    // To the GUI thread. A program with nobody to show it to says no.
    QMetaObject::invokeMethod(
        this,
        [this, request = std::move(request)]
        {
            const bool listened = isSignalConnected(
                QMetaMethod::fromSignal(&PluginBackend::secret_requested));
            if (down_.load() || !listened)
            {
                answer_secret(request.id, false);
                return;
            }
            Q_EMIT secret_requested(request);
        },
        Qt::QueuedConnection);
}

void ServicePluginBackend::ask_control(
    const host::control_approval_request& asked, std::function<void(bool)> done)
{
    const quint64 id = next_prompt_.fetch_add(1);
    {
        const std::scoped_lock lock(mutex_);
        if (!down_.load())
        {
            control_done_.emplace(id, std::move(done));
            done = nullptr;
        }
    }
    if (done)
    {
        done(false);
        return;
    }
    plugin_control_request request;
    request.id = id;
    request.plugin_id = QString::fromStdString(asked.plugin_id);
    request.plugin_name = QString::fromStdString(asked.plugin_name);
    request.peer = QString::fromStdString(asked.peer);
    request.reason = QString::fromStdString(asked.reason);
    for (const std::string& scope : asked.scopes)
        request.scopes << QString::fromStdString(scope);
    request.life_seconds = static_cast<int>(asked.token_life.count());
    QMetaObject::invokeMethod(
        this,
        [this, request = std::move(request)]
        {
            const bool listened = isSignalConnected(
                QMetaMethod::fromSignal(&PluginBackend::control_requested));
            if (down_.load() || !listened)
            {
                answer_control(request.id, false);
                return;
            }
            Q_EMIT control_requested(request);
        },
        Qt::QueuedConnection);
}

void ServicePluginBackend::answer_secret(quint64 id, bool seen)
{
    std::function<void(bool)> done;
    {
        const std::scoped_lock lock(mutex_);
        const auto found = secret_done_.find(id);
        if (found == secret_done_.end())
            return;
        done = std::move(found->second);
        secret_done_.erase(found);
    }
    done(seen);
}

void ServicePluginBackend::answer_control(quint64 id, bool allowed)
{
    std::function<void(bool)> done;
    {
        const std::scoped_lock lock(mutex_);
        const auto found = control_done_.find(id);
        if (found == control_done_.end())
            return;
        done = std::move(found->second);
        control_done_.erase(found);
    }
    done(allowed);
}

quint64 ServicePluginBackend::prepare_bundle_section(
    const plugin_bundle_request& request)
{
    const quint64 number = next_bundle_.fetch_add(1);
    const auto fail = [this, number](plugin_bundle_problem problem)
    {
        plugin_bundle_result result;
        result.request = number;
        result.problem = problem;
        notify_bundle_prepared(result);
    };
    if (down_.load())
    {
        fail(plugin_bundle_problem::plugin_stopped);
        return number;
    }
    boost::asio::post(
        io_,
        [this, number, fail, plugin = request.plugin_id.toStdString(),
         section = request.section.toStdString(),
         settings = request.settings.toStdString()]
        {
            if (down_.load())
                return;
            const auto point = bundle_points_->points.find(plugin);
            if (point == bundle_points_->points.end())
            {
                fail(plugin_bundle_problem::plugin_stopped);
                return;
            }
            // The title and the sensitivity come from the manifest of the
            // copy that runs, never from the page.
            host::bundle_ask ask;
            ask.section = section;
            ask.settings = settings;
            bool declared = false;
            const auto now = service_->snapshot();
            for (const host::service_plugin& each : now->plugins)
            {
                if (each.id != plugin || !each.declared.has_value() ||
                    !each.run)
                    continue;
                const bool official = each.level == plug::trust_level::official;
                for (const plug::bundle_section& wanted :
                     each.declared->bundle_sections)
                {
                    if (bundle_section_id(plugin, official, wanted.id) !=
                        section)
                        continue;
                    const std::string_view title = wanted.title.best("");
                    ask.title = title.empty() ? wanted.id : std::string(title);
                    ask.sensitive = wanted.sensitive;
                    declared = true;
                }
            }
            if (!declared)
            {
                fail(plugin_bundle_problem::not_allowed);
                return;
            }
            bundle_waiting_.emplace(number, std::pair{plugin, section});
            point->second->prepare(
                std::move(ask),
                [this, number](host::bundle_outcome outcome)
                {
                    bundle_waiting_.erase(number);
                    if (!down_.load())
                        finish_bundle(number, std::move(outcome));
                },
                [this, number](std::uint64_t done, std::uint64_t total)
                {
                    if (!down_.load())
                        notify_bundle_progress(number, done, total);
                });
        });
    return number;
}

void ServicePluginBackend::cancel_bundle_section(quint64 request)
{
    if (down_.load())
        return;
    boost::asio::post(io_,
                      [this, request]
                      {
                          if (down_.load())
                              return;
                          const auto waiting = bundle_waiting_.find(request);
                          if (waiting == bundle_waiting_.end())
                              return;
                          const auto point = bundle_points_->points.find(
                              waiting->second.first);
                          if (point == bundle_points_->points.end())
                              return;
                          // The handler answers every request it holds for the
                          // section, this one among them, with `cancelled`.
                          const std::string section = waiting->second.second;
                          point->second->cancel(section);
                      });
}

void ServicePluginBackend::finish_bundle(quint64 request,
                                         host::bundle_outcome done)
{
    if (!done.prepared.has_value())
    {
        plugin_bundle_result result;
        result.request = request;
        result.problem = problem_of(done);
        notify_bundle_prepared(result);
        return;
    }
    // The files are read where nothing else waits for it.
    boost::asio::post(slow_,
                      [this, request, prepared = std::move(*done.prepared)]
                      {
                          if (down_.load())
                              return;
                          notify_bundle_prepared(
                              read_prepared(request, prepared));
                      });
}

void ServicePluginBackend::answer_all_prompts_no()
{
    std::map<quint64, std::function<void(bool)>> secrets;
    std::map<quint64, std::function<void(bool)>> controls;
    {
        const std::scoped_lock lock(mutex_);
        secrets.swap(secret_done_);
        controls.swap(control_done_);
    }
    for (auto& each : secrets)
        each.second(false);
    for (auto& each : controls)
        each.second(false);
}

void ServicePluginBackend::set_licence(
    const vss::license::status& status,
    const std::optional<licence_file_ref>& file)
{
    // What names the licence: its file, its judging and the licence's own id.
    // The days left change every day and are not part of it.
    std::string key = file
                          ? file->file_name + (file->machine_wide ? "|m" : "|u")
                          : std::string("|none");
    key += "|" + std::to_string(static_cast<int>(status.state)) + "|" +
           std::to_string(static_cast<int>(status.reason)) + "|" +
           status.key_id;
    if (status.value.has_value())
        key += "|" + status.value->licence_id;
    bool changed = false;
    {
        const std::scoped_lock lock(mutex_);
        licence_ = status;
        changed = licence_key_known_ && licence_key_ != key;
        licence_key_ = key;
        licence_key_known_ = true;
    }
    if (down_.load())
        return;
    // The file is read on the slow thread, never on the GUI thread or the
    // service's strand. None for the Community edition, and none for a file
    // larger than a licence may be.
    std::optional<std::filesystem::path> path;
    if (file && status.state != vss::license::state::none)
    {
        const std::filesystem::path& folder =
            file->machine_wide ? options_.licence_machine_directory
                               : options_.licence_user_directory;
        if (!folder.empty() && !file->file_name.empty())
            path = folder /
                   std::filesystem::path(std::u8string(file->file_name.begin(),
                                                       file->file_name.end()));
    }
    boost::asio::post(
        slow_,
        [this, path, changed]
        {
            std::shared_ptr<const vss::byte_buffer> bytes;
            if (path.has_value())
            {
                constexpr std::size_t kLargest = 65536;
                std::error_code ignored;
                const auto size = fs::file_size(*path, ignored);
                if (!ignored && size <= kLargest)
                {
                    std::ifstream stream(*path, std::ios::binary);
                    auto read = std::make_shared<vss::byte_buffer>(
                        static_cast<std::size_t>(size));
                    if (stream &&
                        stream.read(reinterpret_cast<char*>(read->data()),
                                    static_cast<std::streamsize>(size)))
                        bytes = std::move(read);
                }
            }
            {
                const std::scoped_lock lock(mutex_);
                licence_bytes_ = std::move(bytes);
            }
            if (down_.load())
                return;
            service_->rescan();
            if (!changed)
                return;
            // A plugin is not told that the licence changed, so the official
            // ones that run are stopped and started again; they ask for the
            // new file when they start. Once for each change.
            for (const host::service_plugin& plugin :
                 service_->snapshot()->plugins)
            {
                if (plugin.level != plug::trust_level::official ||
                    plugin.run == nullptr)
                    continue;
                const plug::run_state state = plugin.run->state;
                if (state == plug::run_state::stopped ||
                    state == plug::run_state::quarantined)
                    continue;
                {
                    const std::scoped_lock lock(mutex_);
                    restart_.insert(plugin.id);
                }
                boost::asio::post(io_,
                                  [this, id = plugin.id]
                                  {
                                      if (down_.load())
                                          return;
                                      if (const auto runner =
                                              service_->runner(id))
                                          runner->stop("The licence changed.");
                                  });
            }
            restart_waiting_plugins();
        });
}

void ServicePluginBackend::restart_waiting_plugins()
{
    std::vector<std::string> waiting;
    {
        const std::scoped_lock lock(mutex_);
        waiting.assign(restart_.begin(), restart_.end());
    }
    if (waiting.empty())
        return;
    // On the service's strand, where a runner may be asked for.
    boost::asio::post(io_,
                      [this, waiting]
                      {
                          if (down_.load())
                              return;
                          for (const std::string& id : waiting)
                          {
                              const auto runner = service_->runner(id);
                              if (!runner)
                              {
                                  const std::scoped_lock lock(mutex_);
                                  restart_.erase(id);
                                  continue;
                              }
                              // Started again once it has stopped; until then
                              // the change of state brings us back here.
                              if (runner->snapshot()->state ==
                                  plug::run_state::stopped)
                              {
                                  runner->start();
                                  const std::scoped_lock lock(mutex_);
                                  restart_.erase(id);
                              }
                          }
                      });
}

void ServicePluginBackend::after_change()
{
    if (down_.load())
        return;
    // Called on the service's strand: nothing here waits.
    boost::asio::post(
        slow_,
        [this]
        {
            refresh_extras();
            upgrade_saved_instances();
            process_removals();
            process_replacements();
            delete_data_of_gone_plugins();
            restart_waiting_plugins();
            if (rescan_asked_.load())
            {
                const auto now = service_->snapshot();
                if (now && !now->scanning && rescan_asked_.exchange(false))
                {
                    plugin_request_result result;
                    result.kind = plugin_request_kind::rescan;
                    result.count = static_cast<int>(now->plugins.size());
                    notify_request_finished(result);
                }
            }
            notify_snapshot_changed();
            // Whether the Remote plugin is ready follows the plugin's run.
            notify_remote_state_changed();
        });
}

plug::inspect_context ServicePluginBackend::context_now() const
{
    plug::computer_options computer;
    computer.program_directory = options_.program_directory;
    computer.policy_file = options_.policy_file;
    plug::inspect_context context = plug::context_for_this_computer(computer);
    if (options_.change_context_for_tests)
        options_.change_context_for_tests(context);
    // The keys come from the service, not from the file.
    if (const auto found = service_->snapshot())
        context.trust = keys_of(*found);
    context.sandbox = host::available_sandbox().level();
    context.capabilities = capabilities_;
    {
        const std::scoped_lock lock(mutex_);
        context.licence = licence_;
    }
    context.licence_known = true;
    return context;
}

void ServicePluginBackend::delete_data_of_gone_plugins()
{
    std::vector<std::string> waiting;
    {
        const std::scoped_lock lock(mutex_);
        if (data_to_delete_.empty())
            return;
        waiting = data_to_delete_;
    }
    const auto now = service_->snapshot();
    // Not while the folders are being read, and not while the plugin is still
    // listed: it may still be running.
    if (!now || now->scanning)
        return;
    std::vector<std::string> done;
    for (const std::string& id : waiting)
    {
        const bool listed =
            std::any_of(now->plugins.begin(), now->plugins.end(),
                        [&id](const host::service_plugin& each)
                        { return each.id == id; });
        if (listed)
            continue;
        std::error_code ignored;
        fs::remove_all(options_.data_root / fs::path(id), ignored);
        done.push_back(id);
    }
    const std::scoped_lock lock(mutex_);
    for (const std::string& id : done)
        data_to_delete_.erase(std::remove(data_to_delete_.begin(),
                                          data_to_delete_.end(), id),
                              data_to_delete_.end());
}

void ServicePluginBackend::refresh_extras()
{
    // What the service does not carry: the policy, the licence and what this
    // computer can apply. Read off the GUI thread.
    auto next = std::make_shared<service_mapping_inputs>();
    plug::computer_options computer;
    computer.program_directory = options_.program_directory;
    computer.policy_file = options_.policy_file;
    plug::inspect_context context = plug::context_for_this_computer(computer);
    if (options_.change_context_for_tests)
        options_.change_context_for_tests(context);
    next->rules = context.rules;
    next->install = context.install;
    next->available = host::available_sandbox();
    next->studio_version = options_.studio_version;
    next->user_folder = options_.user_folder_text;
    next->machine_folder = options_.machine_folder_text;

    const std::scoped_lock lock(mutex_);
    next->licence = licence_;
    extras_ = std::move(next);
    ++extras_version_;
}

plugin_snapshot_ptr ServicePluginBackend::snapshot() const
{
    const std::shared_ptr<const host::service_snapshot> found =
        service_->snapshot();
    const std::scoped_lock lock(mutex_);
    if (cached_ && found && cached_revision_ == found->revision &&
        cached_extras_ == extras_version_ && cached_panels_ == panel_version_)
        return cached_;
    service_mapping_inputs fallback;
    const service_mapping_inputs& inputs = extras_ ? *extras_ : fallback;
    plugin_snapshot mapped =
        found ? map_service_snapshot(*found, inputs) : plugin_snapshot{};
    // The latest view of each panel a plugin declares.
    for (plugin_view& plugin : mapped.plugins)
    {
        if (const auto refused = panel_refused_.find(plugin.id.toStdString());
            refused != panel_refused_.end())
        {
            for (plugin_panel_decl& panel : plugin.panels)
            {
                const auto why = refused->second.find(panel.id.toStdString());
                if (why != refused->second.end())
                    panel.refused = why->second;
            }
        }
        const auto views = panel_views_.find(plugin.id.toStdString());
        if (views == panel_views_.end())
            continue;
        for (plugin_panel_decl& panel : plugin.panels)
        {
            const auto view = views->second.find(panel.id.toStdString());
            if (view == views->second.end())
                continue;
            panel.view = view->second;
            panel.has_view = true;
        }
    }
    cached_ = std::make_shared<const plugin_snapshot>(std::move(mapped));
    cached_revision_ = found ? found->revision : 0;
    cached_extras_ = extras_version_;
    cached_panels_ = panel_version_;
    return cached_;
}

// -- requests -----------------------------------------------------------------

void ServicePluginBackend::open_panel(const QString& plugin_id,
                                      const QString& panel_id)
{
    if (panels_)
        panels_->open(plugin_id.toStdString(), panel_id.toStdString());
}

void ServicePluginBackend::close_panel(const QString& plugin_id,
                                       const QString& panel_id)
{
    if (panels_)
        panels_->close(plugin_id.toStdString(), panel_id.toStdString());
}

namespace
{

/// One JSON value as the compact text that `panel.event` carries: a boolean,
/// a number, a text or a list of text.
std::string event_value_text(const QJsonValue& value)
{
    if (value.isUndefined() || value.isNull())
        return {};
    if (value.isArray())
        return QJsonDocument(value.toArray())
            .toJson(QJsonDocument::Compact)
            .toStdString();
    if (value.isBool())
        return value.toBool() ? "true" : "false";
    if (value.isDouble())
        return QString::number(value.toDouble(), 'g', 17).toStdString();
    // A text: the array of one is `["..."]`, so what is inside is the text
    // quoted and escaped.
    const std::string wrapped =
        QJsonDocument(QJsonArray{value.toString()})
            .toJson(QJsonDocument::Compact)
            .toStdString();
    return wrapped.substr(1, wrapped.size() - 2);
}

} // namespace

void ServicePluginBackend::panel_event(const QString& plugin_id,
                                       const QString& panel_id,
                                       plugin_panel_event_kind kind,
                                       const QString& id,
                                       const QJsonValue& value,
                                       const QString& row)
{
    if (!panels_)
        return;
    plug::panel_event_message event;
    event.panel = panel_id.toStdString();
    switch (kind)
    {
    case plugin_panel_event_kind::change:
        event.kind = plug::panel_event_kind::change;
        break;
    case plugin_panel_event_kind::action:
        event.kind = plug::panel_event_kind::action;
        break;
    case plugin_panel_event_kind::select:
        event.kind = plug::panel_event_kind::select;
        break;
    case plugin_panel_event_kind::place:
        event.kind = plug::panel_event_kind::place;
        break;
    }
    event.item = id.toStdString();
    event.value = event_value_text(value);
    event.row = row.toStdString();
    panels_->send_event(plugin_id.toStdString(), std::move(event));
}

void ServicePluginBackend::decide(const plugin_decision_request& request)
{
    boost::asio::post(
        slow_,
        [this, request]
        {
            const auto now = service_->snapshot();
            const host::service_plugin* plugin =
                find_plugin(*now, request.plugin_id, request.hash);
            if (plugin == nullptr)
            {
                // The version the question was about is gone: nothing is
                // stored, and the page shows what is there now.
                service_->rescan();
                return;
            }
            // An earlier override for this copy stays: it is in the decision.
            plug::plugin_decision decision = decision_of(*plugin);
            decision.enabled = request.switch_on;
            decision.granted.clear();
            for (const QString& id : request.granted)
            {
                const auto parsed = plug::parse_permission(id.toStdString());
                if (parsed.has_value() &&
                    std::find(decision.granted.begin(), decision.granted.end(),
                              *parsed) == decision.granted.end())
                    decision.granted.push_back(*parsed);
            }
            service_->decide(std::move(decision));
            plugin_request_result result;
            result.kind = plugin_request_kind::decide;
            result.plugin_id = request.plugin_id;
            notify_request_finished(result);
        });
}

void ServicePluginBackend::set_enabled(const QString& plugin_id,
                                       const QString& /*hash*/, bool on)
{
    boost::asio::post(slow_, [this, plugin_id, on]
                      { service_->set_enabled(plugin_id.toStdString(), on); });
}

void ServicePluginBackend::set_no_isolation(const QString& plugin_id,
                                            const QString& hash, bool on)
{
    boost::asio::post(slow_,
                      [this, plugin_id, hash, on]
                      {
                          const auto now = service_->snapshot();
                          const host::service_plugin* plugin =
                              find_plugin(*now, plugin_id, hash);
                          if (plugin == nullptr)
                              return;
                          plug::plugin_decision decision = decision_of(*plugin);
                          decision.run_without_sandbox = on;
                          service_->decide(std::move(decision));
                      });
}

void ServicePluginBackend::start_again(const QString& plugin_id)
{
    // "Call it on the service's strand": the io_context carries it.
    boost::asio::post(io_,
                      [this, id = plugin_id.toStdString()]
                      {
                          if (down_.load())
                              return;
                          if (const auto runner = service_->runner(id))
                              runner->start();
                      });
}

void ServicePluginBackend::rescan()
{
    rescan_asked_.store(true);
    boost::asio::post(slow_, [this] { service_->rescan(); });
}

quint64 ServicePluginBackend::read_key_file(const QString& path)
{
    const quint64 number = next_request_.fetch_add(1);
    boost::asio::post(slow_,
                      [this, number, path]
                      {
                          const plug::inspect_context context = context_now();
                          key_check_context check;
                          check.official = context.official;
                          check.rules = context.rules;
                          for (const host::service_plugin& each :
                               service_->snapshot()->plugins)
                              check.plugin_folders.push_back(each.directory);
                          const plug::trust_store store =
                              keys_of(*service_->snapshot());
                          notify_key_file_read(
                              number, read_key_file_view(to_path(path), check,
                                                         store, nullptr));
                      });
    return number;
}

void ServicePluginBackend::approve_key(const QString& path,
                                       const QString& fingerprint)
{
    boost::asio::post(
        slow_,
        [this, path, fingerprint]
        {
            const plug::inspect_context context = context_now();
            key_check_context check;
            check.official = context.official;
            check.rules = context.rules;
            plug::trust_store store = keys_of(*service_->snapshot());
            plug::approved_key key;
            const plugin_key_file_view view =
                read_key_file_view(to_path(path), check, store, &key);
            plugin_request_result result;
            result.kind = plugin_request_kind::approve_key;
            if (view.failure != plugin_key_file_view::problem::none ||
                view.fingerprint != fingerprint)
            {
                // Not a key file any more, or not the one that was compared.
                result.error = plugin_request_error::fingerprint_changed;
            }
            else
            {
                // The service stores it and judges the plugins anew.
                key.approved_on = today_date();
                service_->approve_key(std::move(key));
                result.author = view.author;
            }
            service_->rescan();
            notify_request_finished(result);
        });
}

void ServicePluginBackend::remove_key(const QString& key_id)
{
    boost::asio::post(slow_,
                      [this, key_id]
                      {
                          service_->forget_key(key_id.toStdString());
                          plugin_request_result result;
                          result.kind = plugin_request_kind::remove_key;
                          notify_request_finished(result);
                      });
}

quint64 ServicePluginBackend::inspect_plugin(const QString& folder)
{
    // Reading and hashing a folder is slow, so it runs on the slow executor.
    // The request number lets the caller match the answer to its question.
    const quint64 number = next_request_.fetch_add(1);
    boost::asio::post(
        slow_,
        [this, number, folder]
        {
            // Look at the folder as if it were installed for this user.
            plugin_inspection_view out;
            out.folder = folder;
            const fs::path source = to_path(folder);
            const plug::inspect_context context = context_now();
            const plug::inspection found =
                plug::inspect_plugin(source, context);
            // Without a readable manifest there is nothing more to show.
            if (!found.declared.has_value())
            {
                out.failure = plugin_inspection_view::problem::not_a_plugin;
                notify_plugin_inspected(number, out);
                return;
            }
            // Fill the plugin view from the manifest, then from the signature
            // and file hash that the inspection found.
            plugin_view& view = out.plugin;
            fill_view_from_manifest(view, *found.declared);
            view.folder = path_text(source);
            view.installed_for = plugin_installed_for::you_only;
            view.key_id = QString::fromStdString(found.key_id);
            if (!found.files.empty())
            {
                view.hash = hash_text(found.hash);
                view.fingerprint =
                    QString::fromStdString(found.hash.short_text());
            }
            // Translate the trust level from the plugin library into the one
            // the interface uses. No level means the signature is bad.
            if (found.level.has_value())
            {
                switch (*found.level)
                {
                case plug::trust_level::official:
                    view.trust = plugin_trust::official;
                    break;
                case plug::trust_level::third_party_signed:
                    view.trust = plugin_trust::third_party;
                    break;
                case plug::trust_level::signed_unknown_key:
                    view.trust = plugin_trust::unknown_key;
                    break;
                case plug::trust_level::unsigned_plugin:
                    view.trust = plugin_trust::unsigned_plugin;
                    break;
                }
            }
            // How well this computer can keep the plugin apart; for a partial
            // level also record what is missing.
            view.isolation =
                context.sandbox == plug::sandbox_level::full
                    ? plugin_isolation::full
                    : (context.sandbox == plug::sandbox_level::partial
                           ? plugin_isolation::partial
                           : plugin_isolation::none);
            if (view.isolation == plugin_isolation::partial)
                view.isolation_missing =
                    sandbox_missing_text(host::available_sandbox());

            // What the plugin would be once it was installed for this user.
            if (found.problem.failed())
            {
                view.state = plugin_state::cannot_be_used;
                view.note = plugin_note::invalid_manifest;
                view.reason_code =
                    QString::fromStdString(found.problem.message());
                // A problem from the plugin library has its own state and
                // note; any other problem stays an invalid manifest.
                if (found.problem.category() == plug::plugin_category())
                {
                    const auto reason = state_for_reason(
                        static_cast<plug::plugin_errc>(found.problem.value()),
                        false);
                    view.state = reason.state;
                    view.note = reason.note;
                }
            }
            else if (!found.level.has_value())
            {
                view.state = plugin_state::cannot_be_used;
                view.note = plugin_note::invalid_signature;
            }
            else if (found.run.failed() &&
                     found.run.category() == plug::plugin_category())
            {
                // The files are fine but the plugin could not run here. The
                // administrator's rules decide whether isolation can be
                // overridden.
                const auto reason = state_for_reason(
                    static_cast<plug::plugin_errc>(found.run.value()),
                    plug::may_override_sandbox(context.rules ? &*context.rules
                                                             : nullptr,
                                               context.install));
                view.state = reason.state;
                view.note = reason.note;
            }
            else
            {
                // Nothing is wrong: it asks for its decision first.
                view.state = plugin_state::needs_decision;
                view.note = plugin_note::decision_first;
            }
            view.detail = QString::fromStdString(found.run_detail);

            // Now decide whether the folder can be installed for this user.
            // The rules and the copies already installed can still stop it.
            out.failure = plugin_inspection_view::problem::none;
            out.can_install = !plug::blocks_install(found);
            if (options_.user_root.empty() ||
                (context.rules.has_value() && !context.rules->user_plugins))
            {
                out.failure = plugin_inspection_view::problem::cannot_write;
                out.can_install = false;
            }
            const auto now = service_->snapshot();
            const installed_copies installed =
                installed_copies_of(*now, found.declared->id);
            if (installed.own != nullptr && installed.own->hash == found.hash)
            {
                // These very files are installed for the user already.
                out.failure = plugin_inspection_view::problem::already_installed;
                out.can_install = false;
            }
            else if (installed.other.has_value())
            {
                out.failure = *installed.other;
                out.can_install = false;
            }
            else if (installed.own != nullptr &&
                     out.failure == plugin_inspection_view::problem::none)
            {
                // Another version of a plugin the user has: adding it takes
                // the place of the user's copy.
                out.replaces = replacement_for(*installed.own, *found.declared);
                out.installed_version =
                    QString::fromStdString(installed.own->version);
                // When the user decided about the copy they have, what they
                // will be asked is a change of it.
                if (installed.own->decided &&
                    view.state == plugin_state::needs_decision &&
                    view.note == plugin_note::decision_first)
                    view.note = plugin_note::decision_changed;
            }
            // Report from this worker thread; the notification marshals the
            // result to the interface.
            notify_plugin_inspected(number, out);
        });
    return number;
}

void ServicePluginBackend::add_plugin(const QString& folder, bool replace)
{
    boost::asio::post(
        slow_,
        [this, folder, replace]
        {
            plugin_request_result result;
            result.kind = plugin_request_kind::add_plugin;
            // The name comes from the manifest of the folder being added, so
            // that a refusal can say which plugin it is about.
            const plug::inspection looked =
                plug::inspect_plugin(to_path(folder), context_now());
            pending_add what;
            what.folder = folder;
            if (looked.declared.has_value())
            {
                what.id = looked.declared->id;
                what.name = QString::fromStdString(looked.declared->name);
                result.plugin_name = what.name;
                result.plugin_id = QString::fromStdString(what.id);
            }
            if (!looked.declared.has_value())
            {
                // Not a plugin: the copy says so.
                static_cast<void>(finish_add(what));
                return;
            }
            const auto now = service_->snapshot();
            const installed_copies installed =
                installed_copies_of(*now, what.id);
            if (installed.own != nullptr && installed.own->hash == looked.hash)
            {
                result.error = plugin_request_error::already_installed;
                notify_request_finished(result);
                return;
            }
            if (installed.other.has_value())
            {
                result.error =
                    *installed.other ==
                            plugin_inspection_view::problem::came_with_studio
                        ? plugin_request_error::came_with_studio
                        : plugin_request_error::installed_for_everyone;
                notify_request_finished(result);
                return;
            }
            if (installed.own != nullptr)
            {
                // A copy with other files is replaced only when the person
                // was asked and said yes.
                if (!replace)
                {
                    result.error = plugin_request_error::already_installed;
                    notify_request_finished(result);
                    return;
                }
                what.how = replacement_for(*installed.own, *looked.declared);
                what.was_running = is_running(*installed.own);
            }
            if (!what.was_running)
            {
                static_cast<void>(finish_add(what));
                return;
            }
            // A running program cannot be replaced on every system: it is
            // switched off first, and the folder is replaced once it has
            // stopped. A second request for the same plugin takes the place
            // of the first.
            service_->set_enabled(what.id, false);
            {
                const std::scoped_lock lock(mutex_);
                std::erase_if(replacements_, [&what](const pending_add& each)
                              { return each.id == what.id; });
                replacements_.push_back(what);
            }
            process_replacements();
        });
}

bool ServicePluginBackend::finish_add(const pending_add& what)
{
    plugin_request_result result;
    result.kind = plugin_request_kind::add_plugin;
    result.plugin_name = what.name;
    result.plugin_id = QString::fromStdString(what.id);
    plug::install_options install;
    // The person saw the verdict, which says so for a plugin nobody signed.
    install.allow_unsigned = true;
    install.replace = what.how != plugin_replacement::none;
    install.context = context_now();
    std::string detail;
    const auto done = plug::install_plugin(to_path(what.folder),
                                           options_.user_root, install, &detail);
    if (done.has_value())
    {
        result.replaced = what.how;
    }
    else
    {
        const vss::error_code why = done.error();
        // The program may take a moment to let go of its files after it has
        // stopped, so the copy is tried again shortly, for fifteen seconds at
        // most. The library puts the old copy back when it cannot move the
        // new one in.
        if (why == vss::errc::io_error && what.was_running &&
            what.attempts < 60)
            return true;
        if (why == vss::errc::already_exists)
            result.error = plugin_request_error::already_installed;
        else if (why == vss::errc::permission_denied ||
                 why == vss::errc::io_error)
            result.error = plugin_request_error::cannot_write;
        else
            result.error = plugin_request_error::not_a_plugin;
    }
    service_->rescan();
    notify_request_finished(result);
    return false;
}

void ServicePluginBackend::process_replacements()
{
    std::vector<pending_add> waiting;
    {
        const std::scoped_lock lock(mutex_);
        if (replacements_.empty())
            return;
        waiting = replacements_;
    }
    const auto now = service_->snapshot();
    if (!now)
        return;
    bool retry = false;
    for (const pending_add& each : waiting)
    {
        const auto found =
            std::find_if(now->plugins.begin(), now->plugins.end(),
                         [&each](const host::service_plugin& plugin)
                         {
                             return plugin.id == each.id &&
                                    plugin.scope ==
                                        plug::plugin_scope::for_user;
                         });
        // Still running: the next change of its state looks again.
        if (found != now->plugins.end() && is_running(*found))
            continue;
        const bool again = finish_add(each);
        const std::scoped_lock lock(mutex_);
        const auto place =
            std::find_if(replacements_.begin(), replacements_.end(),
                         [&each](const pending_add& other)
                         { return other.id == each.id; });
        if (place == replacements_.end())
            continue;
        if (again)
        {
            ++place->attempts;
            retry = true;
        }
        else
        {
            replacements_.erase(place);
        }
    }
    if (retry)
        process_later();
}

void ServicePluginBackend::process_later()
{
    if (down_.load())
        return;
    auto timer = std::make_shared<boost::asio::steady_timer>(io_);
    timer->expires_after(std::chrono::milliseconds(250));
    timer->async_wait(
        [this, timer](const boost::system::error_code& failed)
        {
            if (failed || down_.load())
                return;
            boost::asio::post(slow_,
                              [this]
                              {
                                  process_removals();
                                  process_replacements();
                              });
        });
}

void ServicePluginBackend::remove_plugin(const QString& plugin_id,
                                         const QString& hash,
                                         bool delete_saved_data)
{
    boost::asio::post(
        slow_,
        [this, plugin_id, hash, delete_saved_data]
        {
            const auto now = service_->snapshot();
            // The same plugin may be installed for everyone as well, and the
            // two copies may be identical, so the user's own copy is the one
            // looked for.
            const host::service_plugin* plugin = nullptr;
            bool other_copy = false;
            for (const host::service_plugin& each : now->plugins)
            {
                if (QString::fromStdString(each.id) != plugin_id)
                    continue;
                if (each.scope == plug::plugin_scope::for_user &&
                    hash_text(each.hash) == hash)
                    plugin = &each;
                else
                    other_copy = true;
            }
            // Only a plugin the user installed is the user's to remove.
            if (plugin == nullptr)
            {
                service_->rescan();
                plugin_request_result result;
                result.kind = plugin_request_kind::remove_plugin;
                result.plugin_id = plugin_id;
                notify_request_finished(result);
                return;
            }
            // A running program cannot be deleted on every system: it is
            // switched off first, and the folder goes once it has stopped.
            // When another copy runs instead of this one, that copy is left
            // alone, and so are the settings and data it uses.
            const bool is_used = !is_shadowed(*plugin);
            if (is_used)
                service_->set_enabled(plugin->id, false);
            {
                const std::scoped_lock lock(mutex_);
                removals_.push_back(
                    {plugin->id, delete_saved_data && !other_copy, 0, is_used});
            }
            process_removals();
        });
}

void ServicePluginBackend::process_removals()
{
    std::vector<pending_removal> waiting;
    {
        const std::scoped_lock lock(mutex_);
        if (removals_.empty())
            return;
        waiting = removals_;
    }
    const auto now = service_->snapshot();
    if (!now)
        return;
    std::vector<std::string> finished;
    bool retry = false;
    for (const pending_removal& each : waiting)
    {
        const auto found =
            std::find_if(now->plugins.begin(), now->plugins.end(),
                         [&each](const host::service_plugin& plugin)
                         {
                             return plugin.id == each.id &&
                                    plugin.scope ==
                                        plug::plugin_scope::for_user;
                         });
        if (found != now->plugins.end() && found->run != nullptr)
        {
            const plug::run_state state = found->run->state;
            if (state != plug::run_state::stopped &&
                state != plug::run_state::quarantined)
                continue;
        }
        // The program may take a moment to let go of its files after it has
        // stopped, so a folder that is still there is tried again shortly,
        // for fifteen seconds at most.
        const fs::path folder = options_.user_root / fs::path(each.id);
        std::error_code ignored;
        if (fs::exists(folder, ignored))
        {
            // The library checks the folder first and takes its description
            // file first. A second try finds what is left of it, which is
            // the folder of a plugin that was checked a moment ago.
            if (each.attempts == 0)
                static_cast<void>(
                    plug::remove_plugin(options_.user_root, each.id));
            else
                fs::remove_all(folder, ignored);
            if (fs::exists(folder, ignored) && each.attempts < 60)
            {
                retry = true;
                const std::scoped_lock lock(mutex_);
                for (pending_removal& other : removals_)
                {
                    if (other.id == each.id)
                        ++other.attempts;
                }
                continue;
            }
        }
        // The copy that runs instead keeps what the stores hold.
        if (each.was_used)
            forget_stores(each.id, std::nullopt);
        // The plugin's data folder is named by its id. It goes once the
        // plugin has gone from the list.
        const bool plain_name =
            each.id.find_first_of("/\\") == std::string::npos &&
            each.id != ".." && each.id != ".";
        if (each.delete_data && plain_name && !options_.data_root.empty())
        {
            const std::scoped_lock lock(mutex_);
            data_to_delete_.push_back(each.id);
        }
        service_->rescan();
        plugin_request_result result;
        result.kind = plugin_request_kind::remove_plugin;
        result.plugin_id = QString::fromStdString(each.id);
        notify_request_finished(result);
        finished.push_back(each.id);
    }
    const std::scoped_lock lock(mutex_);
    for (const std::string& id : finished)
        removals_.erase(
            std::remove_if(removals_.begin(), removals_.end(),
                           [&id](const pending_removal& each)
                           { return each.id == id; }),
            removals_.end());
    if (retry)
        process_later();
}

} // namespace vss::gui
