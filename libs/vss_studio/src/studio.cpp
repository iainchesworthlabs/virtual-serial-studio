//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/core/profile.hpp>

#include <vss/studio/responder.hpp>
#include <vss/studio/studio.hpp>

#include <vss/ports/listen_transport.hpp>
#include <vss/ports/rfc2217_client.hpp>
#include <vss/ports/serial_transport.hpp>
#include <vss/ports/vcom_driver.hpp>
#include <vss/ports/waiting_transport.hpp>
#include <vss/trace/recorder.hpp>

#include "reconnector.hpp"

#include <boost/asio/error.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ip/udp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/system/errc.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <future>
#include <map>
#include <optional>
#include <thread>
#include <utility>

namespace vss
{
namespace
{

/// How long a listener that was removed may take to let go of its address.
constexpr std::chrono::seconds listener_release_wait{2};

std::string label_for_uri(const std::string& uri)
{
    if (const auto kind = classify_uri(uri))
    {
        std::string base = to_string(*kind);
        const auto scheme = uri.find("://");
        if (scheme != std::string::npos)
        {
            std::string target = uri.substr(scheme + 3);
            const auto query = target.find('?');
            if (query != std::string::npos)
                target.erase(query);
            for (char& character : target)
            {
                if (character == ':' || character == '/' || character == '\\' ||
                    character == '.')
                    character = '-';
            }
            if (!target.empty())
                base += "-" + target;
        }
        return base;
    }
    return "port";
}

/// The transport a URI names: a listening endpoint for `tcp-listen://` and
/// `udp-listen://`, otherwise a serial port or a network client. `settings`
/// is null when the URI alone describes the port.
std::shared_ptr<transport>
open_transport(const transport::executor_type& executor, const std::string& uri,
               const serial_settings* settings, error_code& ec)
{
    if (is_listen_uri(uri))
    {
        const auto address = parse_listen_uri(uri);
        if (!address)
        {
            ec = address.error();
            return nullptr;
        }
        auto listening =
            settings != nullptr
                ? std::make_shared<listen_transport>(executor, *address,
                                                     *settings, ec)
                : std::make_shared<listen_transport>(executor, *address, ec);
        if (ec)
            return nullptr;
        return listening;
    }

    if (is_rfc2217_client_uri(uri))
    {
        auto client =
            settings != nullptr
                ? std::make_shared<rfc2217_client_transport>(executor, uri,
                                                             *settings, ec)
                : std::make_shared<rfc2217_client_transport>(executor, uri, ec);
        if (ec)
            return nullptr;
        return client;
    }

    auto serial =
        settings != nullptr
            ? std::make_shared<serial_transport>(executor, uri, *settings, ec)
            : std::make_shared<serial_transport>(executor, uri, ec);
    if (ec)
        return nullptr;
    return serial;
}

/// A port name as a link name: the characters a link may hold, at most 64.
std::string link_name(const std::string& name)
{
    std::string result;
    for (const char c : name)
    {
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        const bool digit = c >= '0' && c <= '9';
        result +=
            (letter || digit || c == '.' || c == '_' || c == '-') ? c : '-';
    }
    if (result.size() > 64)
        result.resize(64);
    if (result.empty() || result == "." || result == "..")
        result = "port";
    return result;
}

endpoint_kind kind_for_record(const std::string& kind)
{
    const auto mapped = config::to_endpoint_kind(kind);
    return mapped ? *mapped : endpoint_kind::physical;
}

config::port_entry record_to_entry(const std::string& name,
                                   const std::string& kind,
                                   const std::string& uri,
                                   const std::string& virtual_kind,
                                   const serial_settings& serial, bool capture)
{
    config::port_entry entry;
    entry.name = name;
    entry.kind = kind;
    entry.uri = uri;
    entry.virtual_kind = virtual_kind;
    entry.serial = serial;
    entry.capture = capture;
    return entry;
}

/// The entry `snapshot` writes for a link, or nothing for a link that cannot
/// be written: one with a port the studio does not know.  `names` says which
/// port each id is and `plugins` has the bindings of the links.
std::optional<config::link_entry> entry_of_link(
    const link_info& link,
    const std::unordered_map<endpoint_id, std::string>& names,
    const std::unordered_map<link_id, std::vector<config::plugin_binding>>&
        plugins)
{
    config::link_entry entry;
    switch (link.mode)
    {
    case link_mode::duplex:
        entry.mode = link.sources.size() == 1 && link.targets.size() == 1
                         ? "duplex"
                         : "split";
        break;
    case link_mode::one_way:
        // Many sources are a join whether or not it carries modem lines; a
        // tap on a bus is one without.
        if (link.sources.size() > 1)
            entry.mode = "join";
        else if (!link.options.emulate_modem_lines)
            entry.mode = "monitor";
        else
            entry.mode = "redirect";
        break;
    case link_mode::bus:
        entry.mode = "bus";
        break;
    }

    const bool bus = link.mode == link_mode::bus;
    for (const endpoint_id id : link.sources)
    {
        const auto it = names.find(id);
        if (it == names.end())
            continue;
        (bus ? entry.members : entry.sources).push_back(it->second);
    }
    for (const endpoint_id id : link.targets)
    {
        const auto it = names.find(id);
        if (it != names.end())
            entry.targets.push_back(it->second);
    }

    if (bus ? entry.members.size() < 2
            : entry.sources.empty() || entry.targets.empty())
        return std::nullopt;

    entry.emulate_modem_lines = link.options.emulate_modem_lines;
    entry.policy = link.options.policy;
    entry.delay_ms = link.options.delay_ms;
    entry.jitter_ms = link.options.jitter_ms;
    entry.half_duplex = link.options.half_duplex;
    entry.wire_timing = link.options.wire_timing;
    entry.direction = link.options.direction;
    if (link.options.emulate_modem_lines && !bus)
        entry.wiring = link.options.wiring;
    if (const auto kept = plugins.find(link.id); kept != plugins.end())
        entry.plugins = kept->second;
    return entry;
}

/// Raises `fault` at the program that has a driver port open.  A disconnect
/// takes the port back from the program, which is what an unplugged device
/// looks like to it.  A hang-up is not handled here: it drops lines of the
/// endpoint, which the studio owns.
result<void> raise_on_driver_port(transport& driver, fault_kind fault)
{
    driver_line_error error{};
    switch (fault)
    {
    case fault_kind::disconnect:
    {
        // The answer names the process that had the port, or 0 when none did;
        // like a line error, a disconnect with no program changes nothing.
        const auto taken = revoke_driver_port(driver);
        if (!taken)
            return taken.error();
        return {};
    }
    case fault_kind::hangup:
        return make_error_code(errc::unsupported);
    case fault_kind::parity:
        error = driver_line_error::parity;
        break;
    case fault_kind::framing:
        error = driver_line_error::framing;
        break;
    case fault_kind::overrun:
        error = driver_line_error::overrun;
        break;
    case fault_kind::break_condition:
        error = driver_line_error::break_condition;
        break;
    }
    return raise_driver_line_error(driver, error);
}

} // namespace

studio::studio(const studio_options& options)
    : options_(options), hub_(std::make_shared<vss::hub>(options_.hub))
{
    VSS_PROFILE_ZONE("studio.create");
    if (options_.start_hub)
        hub_->start();

    // Tries at reconnecting run on a thread of their own; what they publish
    // and what they open goes through the studio, which joins that thread
    // before anything else is torn down.
    reconnector_ = std::make_shared<reconnector>(
        [this](endpoint_id id) { return reconnect_attempt(id); },
        [this](endpoint_id id, std::string text)
        {
            const auto found = hub_->find_endpoint(id);
            if (!found)
                return;
            endpoint_event event;
            event.kind = event_kind::log_message;
            event.endpoint = id;
            event.name = found->name();
            event.message = std::move(text);
            event.when = clock_type::now();
            hub_->publish(std::move(event));
        },
        [this](endpoint_id id)
        {
            const auto found = hub_->find_endpoint(id);
            if (!found)
                return false;
            const auto state = found->state();
            return state == endpoint_state::failed ||
                   state == endpoint_state::closed;
        });
    reconnector_->set_policy(options_.reconnect);

    // A connection that is lost shows as the endpoint stopping.  The sink holds
    // the reconnector and the hub weakly, not the studio, so a delivery that is
    // already running when the studio goes is harmless.
    reconnect_subscription_ = hub_->subscribe(
        event_filter{std::nullopt, event_kind::stopped},
        [core = std::weak_ptr<reconnector>(reconnector_),
         weak_hub = std::weak_ptr<vss::hub>(hub_)](const endpoint_event& event)
        {
            const auto retry = core.lock();
            const auto engine = weak_hub.lock();
            if (!retry || !engine)
                return;
            const auto found = engine->find_endpoint(event.endpoint);
            if (!found)
                return;
            // Events for the states on the way (opening) are not a loss.
            const auto state = found->state();
            if (state == endpoint_state::failed ||
                state == endpoint_state::closed)
                retry->lost(event.endpoint);
        });

    // What the engine itself says (a port opening, stopping or failing, a log
    // line, a bus fault) goes to the call recorder too, so that the engine's
    // own account sits in time order beside the calls to Windows.  Traffic,
    // counters and line changes are not recorded: the recorder holds no bytes.
    trace_subscription_ = hub_->subscribe(
        event_filter{},
        [](const endpoint_event& event)
        {
            std::string_view call;
            switch (event.kind)
            {
            case event_kind::started:
                call = "engine.started";
                break;
            case event_kind::stopped:
                call = "engine.stopped";
                break;
            case event_kind::error:
                call = "engine.error";
                break;
            case event_kind::log_message:
                call = "engine.log";
                break;
            case event_kind::bus_fault:
                call = "engine.bus_fault";
                break;
            default:
                return;
            }
            trace::call_scope scope(call, event.endpoint, event.message);
            if (event.error)
                scope.fail(event.error);
            else if (event.kind == event_kind::error)
                scope.fail(0, "engine", event.message);
            else
                scope.ok();
        });
}

studio::~studio()
{
    VSS_PROFILE_ZONE("studio.destroy");
    if (hub_ && trace_subscription_ != 0)
        hub_->unsubscribe(trace_subscription_);
    if (hub_ && reconnect_subscription_ != 0)
        hub_->unsubscribe(reconnect_subscription_);
    // So does a script; a reply that is under way ends before the join below.
    for (const auto& [id, record] : records_)
    {
        if (record.scripted)
            record.scripted->stop();
    }
    // A rule set's actions call the studio, so every set is closed first.
    if (hub_)
        close_all_rules();
    // Ends the tries first: one may be in the middle of opening a transport.
    if (reconnector_)
    {
        reconnector_->set_policy({});
        reconnector_.reset();
    }

    if (hub_)
    {

        hub_->stop();
        hub_->join();
    }

    // The ports are closed, so no application can use the names any more.
    for (const auto& [id, record] : records_)
    {
        if (record.link)
            remove_stable_link(*record.link);
    }
}

void studio::start()
{
    VSS_PROFILE_ZONE("studio.start");
    hub_->start();
}

void studio::stop()
{
    VSS_PROFILE_ZONE("studio.stop");
    hub_->stop();
    hub_->join();
}

endpoint_options studio::default_options() const
{
    endpoint_options options;
    options.capture_traffic = options_.capture;
    return options;
}

std::string studio::unique_name(std::string_view base) const
{
    std::string candidate(base);
    int suffix = 2;
    while (hub_->find_endpoint(candidate))
    {
        candidate = std::string(base) + "-" + std::to_string(suffix);
        ++suffix;
    }
    return candidate;
}

bool studio::path_in_use(const std::string& path) const
{
    if (path.empty())
        return false;
    std::lock_guard lock(record_mutex_);
    return claimed_paths_.find(path) != claimed_paths_.end();
}

void studio::claim_paths(const std::string& target,
                         const std::string& advertised)
{
    std::lock_guard lock(record_mutex_);
    if (!target.empty())
        claimed_paths_.insert(target);
    if (!advertised.empty())
        claimed_paths_.insert(advertised);
}

result<void> studio::link_pty(port_record& record)
{
    VSS_PROFILE_ZONE("studio.link_pty");
    if (!options_.stable_links ||
        record.virtual_kind != to_string(virtual_port_kind::pty))
        return {};

    std::filesystem::path directory(options_.stable_dir);
    if (options_.stable_dir.empty())
    {
        const auto resolved = resolve_link_directory(process_environment());
        if (!resolved)
            return resolved.error();
        directory = *resolved;
    }

    const auto made =
        make_stable_link(directory, link_name(record.name), record.target);
    if (!made)
        return made.error();
    record.link = *made;
    record.advertised = made->path;
    return {};
}

result<std::shared_ptr<endpoint>>
studio::register_port(port_record record, std::shared_ptr<transport> transport,
                      const endpoint_options& options)
{
    VSS_PROFILE_ZONE("studio.register_port");
    if (!transport)
        return make_error_code(errc::invalid_argument);

    const auto linked = link_pty(record);
    if (!linked)
        return linked.error();

    auto created = hub_->add_endpoint(record.name, kind_for_record(record.kind),
                                      std::move(transport), options);
    if (!created)
    {
        if (record.link)
            remove_stable_link(*record.link);
        return created.error();
    }

    record.id = (*created)->id();
    if (record.advertised.empty())
        record.advertised = (*created)->public_path();
    claim_paths(record.target, record.advertised);
    {
        std::lock_guard lock(record_mutex_);
        record.order = next_order_++;
        records_.emplace(record.id, record);
    }
    if (reconnects(record) && reconnector_)
        reconnector_->allow(record.id);
    watch_device(record.id);
    return *created;
}

result<std::shared_ptr<endpoint>>
studio::create_virtual_port(const std::string& name, virtual_port_kind kind,
                            const endpoint_options& options,
                            unsigned com_number)
{
    return trace::traced("studio.create_virtual_port", 0,
                         [&]
                         {
                             return create_virtual_port_untraced(
                                 name, kind, options, com_number);
                         });
}

result<std::shared_ptr<endpoint>> studio::create_virtual_port_untraced(
    const std::string& name, virtual_port_kind kind,
    const endpoint_options& options, unsigned com_number)
{
    VSS_PROFILE_ZONE("studio.create_virtual_port");
    if (kind == virtual_port_kind::pty && !supports(virtual_port_kind::pty))
        return create_auto_virtual_port(name, options, com_number);

    const std::string final_name = unique_name(name);

    auto created = options_.make_virtual_port
                       ? options_.make_virtual_port(hub_->executor(), kind,
                                                    final_name, com_number)
                       : vss::create_virtual_port(hub_->executor(), kind,
                                                  final_name, com_number);
    if (!created)
        return created.error();

    port_record record;
    record.name = final_name;
    record.kind = "virtual";
    record.virtual_kind = to_string(kind);
    record.target = created->path;
    record.advertised = created->path;
    record.capture = options.capture_traffic;
    record.serial = options.serial;
    if (kind == virtual_port_kind::windows_driver)
    {
        record.com_number = com_number;
        record.driver = created->port;
    }

    return register_port(std::move(record), std::move(created->port), options);
}

result<std::shared_ptr<endpoint>>
studio::create_auto_virtual_port(const std::string& name,
                                 const endpoint_options& options,
                                 unsigned com_number)
{
    VSS_PROFILE_ZONE("studio.create_auto_virtual_port");
    const std::string final_name = unique_name(name);

    // A COM port from our own driver is the goal state: no third-party
    // emulator, and the port behaves like hardware.  Until the driver ships
    // driver_available() is false and this block is skipped.
    if (supports(virtual_port_kind::windows_driver))
    {
        auto created = vss::create_virtual_port(
            hub_->executor(), virtual_port_kind::windows_driver, final_name,
            com_number);
        if (created)
        {
            port_record record;
            record.name = final_name;
            record.kind = "virtual";
            record.virtual_kind = "windows-driver";
            record.target = created->path;
            record.advertised = created->path;
            record.capture = options.capture_traffic;
            record.serial = options.serial;
            record.com_number = com_number;
            record.driver = created->port;

            return register_port(std::move(record), std::move(created->port),
                                 options);
        }

        // A number was asked for and cannot be had: another port, or com0com,
        // or a pseudo terminal would not be what the topology says, and the
        // number is the point. Without a number any port will do.
        if (com_number != 0)
            return created.error();
    }

    // Where com0com does not exist the installation reports no pairs and the
    // loop below does nothing.
    const auto installation = detect_com0com();
    for (const auto& pair : installation.pairs)
    {
        // A null-modem pair can be claimed by at most one endpoint: wiring
        // both ends into the same hub is a physical loop.
        if (path_in_use(pair.a) || path_in_use(pair.b))
            continue;

        const std::pair<std::string, std::string> ends[] = {{pair.a, pair.b},
                                                            {pair.b, pair.a}};
        for (const auto& [attach, advertise] : ends)
        {
            auto opened = attach_serial(
                final_name, "serial://" + attach + "?baud=115200", options);
            if (!opened)
                continue;

            claim_paths(attach, advertise);
            std::lock_guard lock(record_mutex_);
            auto it = records_.find((*opened)->id());
            if (it != records_.end())
            {
                it->second.kind = "virtual";
                it->second.virtual_kind = "auto";
                it->second.advertised = advertise;
            }
            return opened;
        }
    }

    // Beyond Windows the best virtual port is a pseudo terminal, which is a
    // real tty an application can open; loopback is only the last resort.
    auto created = create_best_virtual_port(hub_->executor(), final_name);
    if (!created)
        return created.error();

    port_record record;
    record.name = final_name;
    record.kind = "virtual";
    record.virtual_kind = to_string(created->kind);
    record.target = created->path;
    record.advertised = created->path;
    record.capture = options.capture_traffic;
    record.serial = options.serial;

    return register_port(std::move(record), std::move(created->port), options);
}

bool listen_uris_overlap(const std::string& first, const std::string& second)
{
    const auto left = parse_listen_uri(first);
    const auto right = parse_listen_uri(second);
    if (!left || !right || left->port == 0 || left->port != right->port ||
        (left->protocol == listen_protocol::udp) !=
            (right->protocol == listen_protocol::udp))
        return false;
    const auto every = [](const listen_address& address)
    { return address.host.empty() || address.host == "0.0.0.0"; };
    return every(*left) || every(*right) || left->host == right->host;
}

result<void> studio::check_listen_free(const std::string& uri,
                                       endpoint_id ignore, bool probe) const
{
    VSS_PROFILE_ZONE("studio.check_listen_free");
    const auto wanted = parse_listen_uri(uri);
    if (!wanted)
        return {};
    const auto in_use = boost::system::errc::make_error_code(
        boost::system::errc::address_in_use);
    const auto datagram = [](const listen_address& address)
    { return address.protocol == listen_protocol::udp; };
    const auto every = [](const listen_address& address)
    { return address.host.empty() || address.host == "0.0.0.0"; };

    if (wanted->port != 0)
    {
        std::lock_guard lock(record_mutex_);
        for (const auto& [id, record] : records_)
        {
            if (id != ignore && listen_uris_overlap(record.uri, uri))
                return in_use;
        }
    }

    if (probe && wanted->port != 0)
    {
        // Another program may hold the port.  Bind it the way the port
        // would, with nothing listening, and let go at once.
        boost::asio::io_context io;
        boost::system::error_code ec;
        const auto ip =
            every(*wanted)
                ? boost::asio::ip::address(boost::asio::ip::address_v4::any())
                : boost::asio::ip::make_address(wanted->host, ec);
        if (!ec)
        {
            if (datagram(*wanted))
            {
                const boost::asio::ip::udp::endpoint where(ip, wanted->port);
                boost::asio::ip::udp::socket socket(io);
                socket.open(where.protocol(), ec);
                if (!ec)
                    socket.bind(where, ec);
            }
            else
            {
                const boost::asio::ip::tcp::endpoint where(ip, wanted->port);
                boost::asio::ip::tcp::acceptor acceptor(io);
                acceptor.open(where.protocol(), ec);
                if (!ec)
                    acceptor.bind(where, ec);
            }
            if (ec == boost::asio::error::address_in_use)
                return in_use;
        }
    }
    return {};
}

result<std::shared_ptr<endpoint>>
studio::attach_serial(const std::string& name, const std::string& uri,
                      const endpoint_options& options)
{
    return trace::traced(
        "studio.attach_serial", 0,
        [&] { return attach_serial_untraced(name, uri, options); });
}

result<std::shared_ptr<endpoint>>
studio::attach_serial_untraced(const std::string& name, const std::string& uri,
                               const endpoint_options& options)
{
    VSS_PROFILE_ZONE_NAMED(zone, "studio.attach_serial");
    if (zone.active())
        zone.text(uri);
    if (const auto taken = check_listen_free(uri); !taken)
        return taken.error();
    const std::string final_name = unique_name(name);

    boost::system::error_code ec;
    auto transport = open_new_address(uri, nullptr, ec);
    if (ec)
        return ec;

    port_record record;
    record.name = final_name;
    record.uri = uri;
    record.capture = options.capture_traffic;
    record.serial = options.serial;
    if (const auto kind = classify_uri(uri))
        record.kind = to_string(*kind);
    else
        record.kind = "physical";
    record.target = transport->public_path();
    record.advertised = transport->public_path();

    return register_port(std::move(record), std::move(transport), options);
}

result<std::shared_ptr<endpoint>>
studio::attach_serial(const std::string& name, const std::string& uri,
                      const serial_settings& settings, endpoint_options options)
{
    return trace::traced(
        "studio.attach_serial", 0,
        [&] { return attach_serial_untraced(name, uri, settings, options); });
}

result<std::shared_ptr<endpoint>>
studio::attach_serial_untraced(const std::string& name, const std::string& uri,
                               const serial_settings& settings,
                               endpoint_options options)
{
    VSS_PROFILE_ZONE_NAMED(zone, "studio.attach_serial");
    if (zone.active())
        zone.text(uri);
    if (const error_code invalid = validate(settings))
        return invalid;

    options.serial = settings;
    if (const auto taken = check_listen_free(uri); !taken)
        return taken.error();
    const std::string final_name = unique_name(name);

    boost::system::error_code ec;
    auto transport = open_new_address(uri, &settings, ec);
    if (ec)
        return ec;

    port_record record;
    record.name = final_name;
    record.uri = uri;
    record.capture = options.capture_traffic;
    record.serial = settings;
    record.settings_given = true;
    if (const auto kind = classify_uri(uri))
        record.kind = to_string(*kind);
    else
        record.kind = "physical";
    record.target = transport->public_path();
    record.advertised = transport->public_path();

    return register_port(std::move(record), std::move(transport), options);
}

result<std::shared_ptr<endpoint>>
studio::attach_waiting(const std::string& name, const std::string& uri,
                       const serial_settings& settings)
{
    VSS_PROFILE_ZONE("studio.attach_waiting");
    if (const error_code invalid = validate(settings))
        return invalid;
    const auto kind = classify_uri(uri);
    if (!kind ||
        (*kind != endpoint_kind::tcp && *kind != endpoint_kind::rfc2217) ||
        is_listen_uri(uri))
        return make_error_code(errc::invalid_uri);

    auto added = make_waiting(name, uri, settings);
    if (!added)
        return added;
    // The stop that the first read causes may come before the port is allowed
    // in `register_port`'s caller, so the loss is announced here as well.
    reconnector_->allow((*added)->id());
    reconnector_->lost((*added)->id());
    return added;
}

result<std::shared_ptr<endpoint>>
studio::make_waiting(const std::string& name, const std::string& uri,
                     const serial_settings& settings)
{
    endpoint_options options = default_options();
    options.serial = settings;
    port_record record;
    record.name = unique_name(name);
    record.uri = uri;
    record.capture = options.capture_traffic;
    record.serial = settings;
    record.settings_given = true;
    if (const auto kind = classify_uri(uri))
        record.kind = to_string(*kind);

    auto stand_in = std::make_shared<waiting_transport>(hub_->executor(), uri);
    auto added = register_port(std::move(record), std::move(stand_in), options);
    if (!added)
        return added;

    if (!reconnector_->policy().enabled)
    {
        reconnect_policy policy;
        policy.enabled = true;
        reconnector_->set_policy(policy);
    }
    return added;
}

result<std::shared_ptr<endpoint>>
studio::create_mock_port(const std::string& name,
                         const serial_settings& settings,
                         const std::string& target)
{
    VSS_PROFILE_ZONE("studio.create_mock_port");
    const std::string final_name = unique_name(name);

    boost::system::error_code ec;
    auto transport =
        serial_transport::make_mock(hub_->executor(), settings, target, ec);
    if (ec)
        return ec;
    if (!transport)
        return make_error_code(errc::internal);

    endpoint_options options = default_options();
    options.serial = settings;

    port_record record;
    record.name = final_name;
    record.kind = "mock";
    record.advertised = transport->public_path();
    record.serial = settings;
    record.capture = options.capture_traffic;
    record.fixture = transport;
    record.mock_target = target;

    return register_port(std::move(record), std::move(transport), options);
}

result<void> studio::inject_fault(endpoint_id id, fault_kind fault)
{
    VSS_PROFILE_ZONE("studio.inject_fault");
    std::shared_ptr<serial_transport> fixture;
    std::shared_ptr<transport> driver;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return make_error_code(errc::not_found);
        fixture = it->second.fixture.lock();
        driver = it->second.driver.lock();
    }
    if (!fixture && driver)
    {
        if (fault != fault_kind::hangup)
            return raise_on_driver_port(*driver, fault);
        // A modem that hangs up drops its carrier and its ready line.  They
        // go through the endpoint, so the studio's own view of the lines and
        // the ports linked to this one follow.
        const auto port = hub_->find_endpoint(id);
        if (!port)
            return make_error_code(errc::not_found);
        for (const control_line line : {control_line::dcd, control_line::dsr})
        {
            if (const auto failed = port->set_line(line, false))
                return failed;
        }
        return {};
    }
    if (!fixture || fixture->mock() == nullptr)
        return make_error_code(errc::unsupported);

    const auto target = hub_->find_endpoint(id);
    if (!target)
        return make_error_code(errc::not_found);

    if (fault == fault_kind::break_condition)
    {
        // A break at a fixture is an item of the stream, in order with the
        // bytes it has read, one character long as a real device's break is
        // at least: not a read error that stops the fixture.
        line_break item;
        item.phase = break_phase::complete;
        item.start = hub_->now();
        item.duration = target->options().serial.character_duration();
        item.measured = false;
        target->receive_break(item);
        return {};
    }

    // The fixture is not thread safe, and the endpoint reads from it on its
    // strand, so the injection runs there too.  The lambda holds the
    // transport, which keeps the fixture alive until it has run.
    boost::asio::post(target->get_executor(),
                      [fixture = std::move(fixture), fault]
                      {
                          auto* mock = fixture->mock();
                          switch (fault)
                          {
                          case fault_kind::parity:
                              mock->inject_parity_error();
                              break;
                          case fault_kind::framing:
                              mock->inject_framing_error();
                              break;
                          case fault_kind::overrun:
                              mock->inject_overrun();
                              break;
                          case fault_kind::break_condition:
                              mock->inject_break();
                              break;
                          case fault_kind::hangup:
                              mock->inject_hangup();
                              break;
                          case fault_kind::disconnect:
                              mock->inject_disconnect();
                              break;
                          }
                      });
    return {};
}

result<std::shared_ptr<serial_transport>>
studio::fixture_for(endpoint_id id) const
{
    std::shared_ptr<serial_transport> fixture;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return make_error_code(errc::not_found);
        fixture = it->second.fixture.lock();
    }
    if (!fixture || fixture->mock() == nullptr)
        return make_error_code(errc::unsupported);
    return fixture;
}

namespace
{

/// Puts bytes in a fixture's receive path.  The fixture is not thread safe and
/// the endpoint reads from it on its strand, so this runs there; the lambda
/// holds the transport, which keeps the fixture alive until it has run.
void post_inject(const std::shared_ptr<endpoint>& target,
                 std::shared_ptr<serial_transport> fixture, byte_buffer data)
{
    boost::asio::post(target->get_executor(),
                      [fixture = std::move(fixture), data = std::move(data)]
                      {
                          if (auto* mock = fixture->mock(); mock != nullptr)
                              mock->inject_read(data.data(), data.size());
                      });
}

} // namespace

result<void> studio::inject_data(endpoint_id id, bytes_view data)
{
    VSS_PROFILE_ZONE("studio.inject_data");
    const auto fixture = fixture_for(id);
    if (!fixture)
        return fixture.error();
    const auto target = hub_->find_endpoint(id);
    if (!target)
        return make_error_code(errc::not_found);
    post_inject(target, *fixture, byte_buffer(data.begin(), data.end()));
    return {};
}

result<void> studio::send_break(endpoint_id id,
                                std::chrono::microseconds length)
{
    VSS_PROFILE_ZONE("studio.send_break");
    using namespace std::chrono_literals;
    if (length < 1us || length > 10s)
        return make_error_code(errc::invalid_argument);
    const auto target = hub_->find_endpoint(id);
    if (!target)
        return make_error_code(errc::not_found);
    if (!target->is_open())
        return make_error_code(errc::not_open);

    const std::chrono::nanoseconds span = length;
    // A fixture is a pretend device: the break arrives on it, as bytes do.
    if (fixture_for(id))
    {
        line_break item;
        item.phase = break_phase::complete;
        item.start = hub_->now();
        item.duration = span;
        item.measured = true;
        target->receive_break(item);
        return {};
    }
    if (!target->info().can_show_break)
        return make_error_code(errc::unsupported);

    line_break begin;
    begin.phase = break_phase::begin;
    begin.start = hub_->now();
    begin.measured = true;
    target->write_break(begin);
    // The end is queued when the length has passed.  The timer holds the
    // endpoint, so a port that was removed meanwhile just refuses it.
    auto timer =
        std::make_shared<boost::asio::steady_timer>(hub_->executor(), span);
    timer->async_wait(
        [timer, target, start = begin.start, span](boost::system::error_code ec)
        {
            if (ec)
                return;
            line_break end;
            end.phase = break_phase::end;
            end.start = start;
            end.duration = span;
            end.measured = true;
            target->write_break(end);
        });
    return {};
}

result<void> studio::set_fixture_echo(endpoint_id id, bool on)
{
    VSS_PROFILE_ZONE("studio.set_fixture_echo");
    const auto fixture = fixture_for(id);
    if (!fixture)
        return fixture.error();
    const auto target = hub_->find_endpoint(id);
    if (!target)
        return make_error_code(errc::not_found);

    subscriber_id previous = 0;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return make_error_code(errc::not_found);
        if (on && it->second.scripted)
            return make_error_code(errc::unsupported);
        previous = it->second.echo;
        if (on == (previous != 0))
            return {};
        if (!on)
            it->second.echo = 0;
    }
    if (!on)
    {
        hub_->unsubscribe(previous);
        return {};
    }

    event_filter filter;
    filter.endpoint = id;
    filter.kind = event_kind::data;
    // What the hub writes to the fixture is a `tx` event on it.  The sink holds
    // the endpoint and the transport, never the studio.
    const auto subscription = hub_->subscribe(
        filter,
        [target, transport = *fixture](const endpoint_event& event)
        {
            if (!event.data || event.direction != data_direction::tx)
                return;
            post_inject(target, transport,
                        byte_buffer(event.data->begin(), event.data->end()));
        });
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it != records_.end())
        {
            it->second.echo = subscription;
            return {};
        }
    }
    hub_->unsubscribe(subscription);
    return make_error_code(errc::not_found);
}

bool studio::fixture_echo(endpoint_id id) const
{
    std::lock_guard lock(record_mutex_);
    const auto it = records_.find(id);
    return it != records_.end() && it->second.echo != 0;
}

std::optional<serial_settings> studio::port_settings(endpoint_id id) const
{
    std::lock_guard lock(record_mutex_);
    const auto it = records_.find(id);
    if (it == records_.end())
        return std::nullopt;
    return it->second.serial;
}

result<void> check_port_scripts(const config::document& value,
                                std::string& problem)
{
    problem.clear();
    for (std::size_t index = 0; index < value.ports.size(); ++index)
    {
        if (value.ports[index].script.empty())
            continue;
        std::string detail;
        if (const auto script =
                parse_responder_script(value.ports[index].script, &detail);
            !script)
        {
            problem = "ports[" + std::to_string(index) + "].script: " + detail;
            return script.error();
        }
    }
    return {};
}

result<void> studio::set_port_script(endpoint_id id, std::string_view script,
                                     std::string* detail)
{
    VSS_PROFILE_ZONE("studio.set_port_script");
    std::string text;
    responder_script parsed;
    if (!script.empty())
    {
        auto read = parse_responder_script(script, detail);
        if (!read)
            return read.error();
        parsed = std::move(*read);
        auto compact = config::format_port_script(script);
        if (!compact)
        {
            if (detail != nullptr)
                *detail = "the script is too long";
            return compact.error();
        }
        text = std::move(*compact);
    }
    const auto target = hub_->find_endpoint(id);
    if (!target)
        return make_error_code(errc::not_found);

    // The old script ends before the new one starts, so no request is
    // answered twice.
    std::shared_ptr<responder> previous;
    bool fixture = false;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return make_error_code(errc::not_found);
        if (!text.empty() && it->second.echo != 0)
            return make_error_code(errc::unsupported);
        fixture = it->second.kind == "mock";
        previous = std::exchange(it->second.scripted, nullptr);
        it->second.script.clear();
    }
    if (previous)
        previous->stop();
    if (text.empty())
        return {};

    // The destructor joins the hub's workers before anything of the studio
    // goes, so a reply that is under way still finds it.
    auto started = fixture
                       ? responder::start_as_device(
                             *hub_, target, parsed, [this, id](bytes_view data)
                             { static_cast<void>(inject_data(id, data)); })
                       : responder::start(*hub_, target, parsed);
    if (!started)
        return started.error();
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it != records_.end() && !it->second.scripted)
        {
            it->second.scripted = std::move(*started);
            it->second.script = std::move(text);
            return {};
        }
    }
    (*started)->stop();
    return make_error_code(errc::not_found);
}

std::string studio::port_script(endpoint_id id) const
{
    std::lock_guard lock(record_mutex_);
    const auto it = records_.find(id);
    return it == records_.end() ? std::string{} : it->second.script;
}

std::optional<port_script_counts>
studio::port_script_stats(endpoint_id id) const
{
    std::shared_ptr<responder> scripted;
    {
        std::lock_guard lock(record_mutex_);
        if (const auto it = records_.find(id); it != records_.end())
            scripted = it->second.scripted;
    }
    if (!scripted)
        return std::nullopt;
    return port_script_counts{scripted->matches(), scripted->replies_sent(),
                              scripted->polls_sent()};
}

result<void> studio::reconfigure_port(endpoint_id id,
                                      const serial_settings& settings)
{
    return trace::traced("studio.reconfigure_port", id, [&]
                         { return reconfigure_port_untraced(id, settings); });
}

result<void> studio::reconfigure_port_untraced(endpoint_id id,
                                               const serial_settings& settings)
{
    VSS_PROFILE_ZONE("studio.reconfigure_port");
    if (const auto invalid = validate(settings))
        return invalid;

    port_record record;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return make_error_code(errc::not_found);
        record = it->second;
    }
    const auto found = hub_->find_endpoint(id);
    if (!found)
        return make_error_code(errc::not_found);

    const auto store = [this, id, &settings](bool given)
    {
        std::lock_guard lock(record_mutex_);
        if (const auto it = records_.find(id); it != records_.end())
        {
            it->second.serial = settings;
            if (given)
                it->second.settings_given = true;
        }
    };

    if (record.kind == "mock")
    {
        boost::system::error_code ec;
        auto fresh = serial_transport::make_mock(hub_->executor(), settings,
                                                 record.mock_target, ec);
        if (ec)
            return ec;
        if (!fresh)
            return make_error_code(errc::internal);

        // The echo holds the old fixture; it is made again on the new one.
        const bool echo = record.echo != 0;
        if (echo)
            static_cast<void>(set_fixture_echo(id, false));
        const std::weak_ptr<serial_transport> fixture = fresh;
        if (const auto reopened = hand_over(id, found, std::move(fresh));
            !reopened)
        {
            if (echo)
                static_cast<void>(set_fixture_echo(id, true));
            return reopened.error();
        }
        {
            std::lock_guard lock(record_mutex_);
            if (const auto it = records_.find(id); it != records_.end())
                it->second.fixture = fixture;
        }
        store(false);
        if (echo)
            static_cast<void>(set_fixture_echo(id, true));
        return {};
    }

    if (record.uri.empty())
    {
        // A virtual port or a loopback: the program on the other side sets
        // the line itself, so only the saved values change.
        store(false);
        return {};
    }

    const std::string_view uri = record.uri;
    if (uri.starts_with("tcp://") || uri.starts_with("udp://"))
        return make_error_code(errc::unsupported);

    // An RFC 2217 listener has a speed and framing to give to the clients and
    // to the port linked to it.  TCP and UDP have none.
    std::string address = record.uri;
    const bool listener = is_listen_uri(record.uri);
    if (listener)
    {
        auto wanted = parse_listen_uri(record.uri);
        if (!wanted || wanted->protocol != listen_protocol::rfc2217)
            return make_error_code(errc::unsupported);
        // A listener asked to take any free port must come back on the one it
        // has, or the clients would not find it.
        if (wanted->port == 0)
        {
            if (const auto bound = parse_listen_uri(record.advertised))
            {
                wanted->port = bound->port;
                address = make_listen_uri(*wanted);
            }
        }
    }

    // A real serial device lets one handle have it open at a time (Windows
    // answers a second open with "Access is denied"), so the old handle is
    // closed, on the endpoint's strand and waited for, before the new one is
    // opened.  A listener holds its address, and the new one wants the same.
    // A network client has no such limit and keeps the order of opening first.
    const bool exclusive = record.kind == "physical" || listener;
    if (exclusive)
    {
        auto closed = std::make_shared<std::promise<void>>();
        auto done = closed->get_future();
        found->shutdown([closed] { closed->set_value(); });
        done.wait();
    }

    boost::system::error_code ec;
    auto fresh = open_address(address, &settings, ec);
    // The old listener gives up its socket on its own strand, a moment after
    // the endpoint says it is closed, so for that moment the address is
    // taken (in use, or access denied where a second bind is refused). It is
    // asked for again, for a short time at most.
    if (listener)
    {
        const auto give_up =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while ((ec == boost::asio::error::address_in_use ||
                ec == boost::asio::error::access_denied) &&
               std::chrono::steady_clock::now() < give_up)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            ec = {};
            fresh = open_address(address, &settings, ec);
        }
    }
    if (ec || !fresh)
    {
        const error_code why = ec ? ec : make_error_code(errc::internal);
        // The device was closed to make room: put it back as it was.
        if (exclusive)
        {
            boost::system::error_code ignored;
            if (auto back = open_address(
                    address, record.settings_given ? &record.serial : nullptr,
                    ignored))
                static_cast<void>(hand_over(id, found, std::move(back)));
        }
        return why;
    }
    if (const auto reopened = hand_over(id, found, std::move(fresh)); !reopened)
        return reopened.error();
    if (address != record.uri)
    {
        std::lock_guard lock(record_mutex_);
        if (const auto it = records_.find(id); it != records_.end())
            it->second.uri = address;
    }
    store(true);
    // The port linked to a listener runs at the listener's speed, so it learns
    // the new one now and not when a client next sets its own.
    if (listener)
        hub_->route_format(id);
    return {};
}

result<void> studio::remove_port(endpoint_id id)
{
    VSS_PROFILE_ZONE("studio.remove_port");
    subscriber_id echo = 0;
    {
        std::lock_guard lock(record_mutex_);
        auto it = records_.find(id);
        if (it != records_.end())
            echo = it->second.echo;
    }
    static_cast<void>(set_port_script(id, {}));

    if (echo != 0)
        hub_->unsubscribe(echo);
    // A port's rule set goes with it; a port with none is not an error.
    static_cast<void>(remove_rules(id));
    // The reconnector is told first, so that a loss that is reported while the
    // port goes does not start a sequence for it.  A try that is already
    // running is stopped by `hand_over`.
    if (reconnector_)
        reconnector_->disallow(id);
    // The hub removes a one-way link with any of its ends.  A join goes on with
    // the sources it has left, so the port is taken off it first.  The hub
    // refuses to take off the only source, and such a link goes with the port.
    for (const link_info& link : hub_->links())
    {
        if (link.mode == link_mode::one_way && link.sources.size() > 1 &&
            std::ranges::find(link.sources, id) != link.sources.end())
            static_cast<void>(hub_->remove_source(link.id, id));
    }
    const auto removed = hub_->remove_endpoint(id);
    if (!removed)
        return removed.error();

    std::lock_guard lock(record_mutex_);
    // The paths are read here and not before the port leaves the hub: a
    // `reopen` that was under way can still have changed them.
    std::string target;
    std::string advertised;
    if (const auto it = records_.find(id); it != records_.end())
    {
        target = it->second.target;
        advertised = it->second.advertised;
        if (is_listen_uri(it->second.uri))
        {
            // One that took any free port is known by the one it was given.
            const auto asked = parse_listen_uri(it->second.uri);
            forget_old_listeners_locked();
            removed_listeners_.push_back(
                {asked && asked->port != 0 ? it->second.uri : advertised,
                 std::chrono::steady_clock::now()});
        }
        window_notes_.forget_port(it->second.name);
        if (const auto& link = it->second.link; link.has_value())
            remove_stable_link(*link);
    }
    records_.erase(id);
    // With the last port gone the setup is a new one, and the name and
    // description of the one that was there go too.
    if (records_.empty())
    {
        setup_name_ = "untitled";
        setup_description_.clear();
    }
    if (!target.empty())
        claimed_paths_.erase(target);
    if (!advertised.empty() && advertised != target)
        claimed_paths_.erase(advertised);
    return {};
}

result<void> studio::remove_port(std::string_view name)
{
    VSS_PROFILE_ZONE("studio.remove_port_by_name");
    const auto endpoint = hub_->find_endpoint(name);
    if (!endpoint)
        return make_error_code(errc::not_found);
    return remove_port(endpoint->id());
}

result<void> studio::rename_port(endpoint_id id, const std::string& name)
{
    VSS_PROFILE_ZONE("studio.rename_port");
    if (name.empty())
        return make_error_code(errc::invalid_argument);

    std::optional<stable_link> old_link;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return make_error_code(errc::not_found);
        if (it->second.name == name)
            return {};
        old_link = it->second.link;
    }

    // A pseudo terminal is advertised by a link named after the port, so
    // the link moves with the name.  Make the new one first: if the hub
    // refuses the name, the old link is untouched.
    std::optional<stable_link> new_link;
    if (old_link)
    {
        const auto made = make_stable_link(
            std::filesystem::path(old_link->path).parent_path(),
            link_name(name), old_link->target);
        if (!made)
            return made.error();
        if (made->path != old_link->path)
            new_link = *made;
    }

    const auto renamed = hub_->rename_endpoint(id, name);
    if (!renamed)
    {
        if (new_link)
            remove_stable_link(*new_link);
        return renamed.error();
    }

    std::lock_guard lock(record_mutex_);
    const auto it = records_.find(id);
    if (it == records_.end())
    {
        // The port was removed while the name changed.
        if (new_link)
            remove_stable_link(*new_link);
        return {};
    }
    window_notes_.rename_port(it->second.name, name);
    it->second.name = name;
    if (new_link && old_link)
    {
        claimed_paths_.erase(it->second.advertised);
        it->second.link = *new_link;
        it->second.advertised = new_link->path;
        claimed_paths_.insert(new_link->path);
        remove_stable_link(*old_link);
    }
    return {};
}

result<std::string> studio::set_com_number(endpoint_id id, unsigned com_number)
{
    return trace::traced("studio.set_com_number", id, [&]
                         { return set_com_number_untraced(id, com_number); });
}

result<std::string> studio::set_com_number_untraced(endpoint_id id,
                                                    unsigned com_number)
{
    VSS_PROFILE_ZONE("studio.set_com_number");
    std::shared_ptr<transport> driver;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return make_error_code(errc::not_found);
        driver = it->second.driver.lock();
    }
    if (!driver)
        return make_error_code(errc::unsupported);

    // The port restarts, which takes a second or two: no lock is held.
    auto renumbered = set_driver_com_number(*driver, com_number);
    if (!renumbered)
        return renumbered.error();

    std::lock_guard lock(record_mutex_);
    if (const auto it = records_.find(id); it != records_.end())
    {
        auto& record = it->second;
        claimed_paths_.erase(record.target);
        if (record.advertised != record.target)
            claimed_paths_.erase(record.advertised);
        record.target = *renumbered;
        record.advertised = *renumbered;
        record.com_number = com_number;
        claimed_paths_.insert(*renumbered);
    }
    return renumbered;
}

std::unordered_map<endpoint_id, std::string> studio::driver_ports() const
{
    VSS_PROFILE_ZONE("studio.driver_ports");
    std::unordered_map<endpoint_id, std::string> out;
    std::lock_guard lock(record_mutex_);
    for (const auto& [id, record] : records_)
    {
        if (!record.driver.expired())
            out.emplace(id, record.target);
    }
    return out;
}

std::optional<driver_peer_info> studio::driver_holder(endpoint_id id) const
{
    VSS_PROFILE_ZONE("studio.driver_holder");
    std::string com_name;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return std::nullopt;
        if (!it->second.driver.expired())
            com_name = it->second.target;
    }
    // An empty name means there is no live driver port to ask about.
    if (com_name.empty())
        return std::nullopt;
    return driver_peer(com_name);
}

result<std::uint32_t> studio::revoke_port(endpoint_id id)
{
    VSS_PROFILE_ZONE("studio.revoke_port");
    std::shared_ptr<transport> driver;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return make_error_code(errc::not_found);
        driver = it->second.driver.lock();
    }
    if (!driver)
        return make_error_code(errc::unsupported);
    return revoke_driver_port(*driver);
}

std::unordered_map<endpoint_id, peer_open_state> studio::peer_states() const
{
    VSS_PROFILE_ZONE("studio.peer_states");
    std::vector<endpoint_id> ids;
    std::vector<std::string> paths;
    {
        std::lock_guard lock(record_mutex_);
        for (const auto& [id, record] : records_)
        {
            if (record.kind == "virtual" &&
                (record.virtual_kind == to_string(virtual_port_kind::pty) ||
                 record.virtual_kind ==
                     to_string(virtual_port_kind::windows_driver)) &&
                !record.target.empty())
            {
                ids.push_back(id);
                paths.push_back(record.target);
            }
        }
    }

    std::unordered_map<endpoint_id, peer_open_state> out;
    const std::vector<peer_open_state> states = peer_open(paths);
    for (std::size_t index = 0; index < ids.size() && index < states.size();
         ++index)
    {
        if (states[index] != peer_open_state::unknown)
            out.emplace(ids[index], states[index]);
    }
    return out;
}

bool studio::reconnects(const port_record& record)
{
    // A client that connects out.  A listener waits for others, a serial
    // device is waited for on its own terms (see `watch_device`), and an
    // in-process port has no connection to lose.
    return (record.kind == "tcp" || record.kind == "rfc2217") &&
           !record.uri.empty() && !is_listen_uri(record.uri);
}

namespace
{

/// The device a `serial://` address opens, without the settings after it.
std::string device_path_of(const std::string& uri)
{
    static constexpr std::string_view mark = "://";
    std::string_view path = uri;
    if (const auto scheme = path.find(mark); scheme != std::string_view::npos)
        path.remove_prefix(scheme + mark.size());
    return std::string(path.substr(0, path.find('?')));
}

/// The same address with the same settings, on another device path.
std::string with_device_path(const std::string& uri, const std::string& path)
{
    const auto settings = uri.find('?');
    return "serial://" + path +
           (settings == std::string::npos ? std::string()
                                          : uri.substr(settings));
}

} // namespace

void studio::watch_device(endpoint_id id)
{
    if (!device_reconnect_.load() || !reconnector_)
        return;
    std::string path;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end() || it->second.kind != "physical" ||
            it->second.run != port_record::run_state::running)
            return;
        path = device_path_of(it->second.uri);
    }
    VSS_PROFILE_ZONE("studio.watch_device");

    // A path that is not a listed device, such as a bare pseudo terminal, is
    // not waited for: its name can come back as something unrelated.
    const auto known = remember_device(list_devices(), path);
    if (!known)
        return;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return;
        it->second.device = known;
    }
    reconnector_->watch(id, options_.device_wait_step);

    // The device can have gone before it was watched.
    const auto found = hub_->find_endpoint(id);
    if (found && (found->state() == endpoint_state::failed ||
                  found->state() == endpoint_state::closed))
        reconnector_->lost(id);
}

void studio::set_device_reconnect(bool enabled)
{
    VSS_PROFILE_ZONE("studio.set_device_reconnect");
    device_reconnect_ = enabled;
    std::vector<endpoint_id> devices;
    {
        std::lock_guard lock(record_mutex_);
        for (auto& [id, record] : records_)
        {
            if (record.kind != "physical")
                continue;
            devices.push_back(id);
            if (!enabled)
                record.device.reset();
        }
    }
    for (const endpoint_id id : devices)
    {
        if (enabled)
            watch_device(id);
        else if (reconnector_)
            reconnector_->disallow(id);
    }
}

std::shared_ptr<transport> studio::open_address(const std::string& uri,
                                                const serial_settings* settings,
                                                error_code& ec) const
{
    if (options_.make_transport)
        return options_.make_transport(hub_->executor(), uri, settings, ec);
    return open_transport(hub_->executor(), uri, settings, ec);
}

void studio::forget_old_listeners_locked()
{
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(removed_listeners_, [now](const removed_listener& listener)
                  { return now - listener.at >= listener_release_wait; });
}

bool studio::listener_just_removed(const std::string& uri)
{
    std::lock_guard lock(record_mutex_);
    forget_old_listeners_locked();
    return std::ranges::any_of(
        removed_listeners_, [&uri](const removed_listener& listener)
        { return listen_uris_overlap(listener.address, uri); });
}

std::shared_ptr<transport>
studio::open_new_address(const std::string& uri,
                         const serial_settings* settings, error_code& ec)
{
    VSS_PROFILE_ZONE("studio.open_new_address");
    auto opened = open_address(uri, settings, ec);
    if (!is_listen_uri(uri))
        return opened;
    // `remove_port` returns before the old listener gives up its socket, which
    // it does on its own strand.  Until then the address is taken (in use, or
    // access denied where a second bind is refused).
    while ((ec == boost::asio::error::address_in_use ||
            ec == boost::asio::error::access_denied) &&
           listener_just_removed(uri))
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        ec = {};
        opened = open_address(uri, settings, ec);
    }
    return opened;
}

result<void> studio::hand_over(endpoint_id id,
                               const std::shared_ptr<endpoint>& found,
                               std::shared_ptr<transport> fresh)
{
    VSS_PROFILE_ZONE("studio.hand_over");
    // The new transport was made with no lock held, and that can take tens of
    // seconds, so the port can have been removed (by `remove_port`, or by
    // `replace` making room for a setup) in the meantime.  A port leaves the
    // hub before its record, so the hub is what is asked.  An endpoint that is
    // started again after its removal would hold the transport, a COM port or a
    // connection, with nothing that can reach it.
    if (hub_->find_endpoint(id) != found)
    {
        // Nothing has used it yet, so it is closed here.
        if (fresh)
            fresh->close();
        return make_error_code(errc::not_found);
    }
    if (const auto reopened = found->reopen(std::move(fresh)); !reopened)
        return reopened;
    // The port can still go between the look above and the start.  Removal
    // takes it out of the hub and then stops it.  Either that stop comes after
    // the start, and it closes the new transport, or it came before it and did
    // nothing, and then the port is already out of the hub here.  So when the
    // port is still in the hub now, a later removal is the one that stops it.
    if (hub_->find_endpoint(id) != found)
    {
        found->stop();
        return make_error_code(errc::not_found);
    }
    return {};
}

result<void> studio::reopen(endpoint_id id)
{
    return trace::traced("studio.reopen", id,
                         [&] { return reopen_untraced(id); });
}

result<void> studio::reopen_untraced(endpoint_id id)
{
    VSS_PROFILE_ZONE("studio.reopen");
    port_record record;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return make_error_code(errc::not_found);
        record = it->second;
    }
    const auto found = hub_->find_endpoint(id);
    if (!found)
        return make_error_code(errc::not_found);

    if (record.kind == "virtual" &&
        record.virtual_kind == to_string(virtual_port_kind::windows_driver))
    {
        if (!supports(virtual_port_kind::windows_driver))
            return make_error_code(errc::unsupported);

        // The dead port goes first, so its slot and its COM name are free for
        // the new one.
        if (const auto old = record.driver.lock())
            old->close();
        auto created = vss::create_virtual_port(
            hub_->executor(), virtual_port_kind::windows_driver, record.name,
            record.com_number);
        if (!created)
            return created.error();
        const std::string path = created->path;
        const std::weak_ptr<transport> driver = created->port;
        if (const auto reopened =
                hand_over(id, found, std::move(created->port));
            !reopened)
            return reopened.error();

        std::lock_guard lock(record_mutex_);
        if (const auto it = records_.find(id); it != records_.end())
        {
            claimed_paths_.erase(it->second.target);
            claimed_paths_.erase(it->second.advertised);
            it->second.target = path;
            it->second.advertised = path;
            it->second.driver = driver;
            claimed_paths_.insert(path);
        }
        return {};
    }

    if (record.kind == "mock" || record.uri.empty())
        return make_error_code(errc::unsupported);

    // A listener holds its address until it is closed, and the new one wants
    // the same address, so the old one goes first.
    if (is_listen_uri(record.uri))
    {
        // Closed on the endpoint's strand, and waited for, so the address is
        // free when the new one binds.
        auto closed = std::make_shared<std::promise<void>>();
        auto done = closed->get_future();
        found->shutdown([closed] { closed->set_value(); });
        done.wait();
    }

    // The system can give a device another name when it is plugged in again.
    std::string uri = record.uri;
    if (record.device)
    {
        const auto path = find_device_again(list_devices(), *record.device);
        if (!path)
            return boost::system::errc::make_error_code(
                boost::system::errc::no_such_device);
        if (*path != record.device->path)
            uri = with_device_path(uri, *path);
    }

    boost::system::error_code ec;
    auto fresh =
        open_address(uri, record.settings_given ? &record.serial : nullptr, ec);
    if (ec)
        return ec;
    const std::string opened = fresh ? fresh->public_path() : std::string();
    if (const auto handed = hand_over(id, found, std::move(fresh)); !handed)
        return handed;
    if (uri != record.uri)
    {
        note_device_moved(id, uri, opened);
    }
    else if (record.target.empty() && !opened.empty())
    {
        // A port that was made waiting has no path until it opens.
        std::lock_guard lock(record_mutex_);
        if (const auto it = records_.find(id); it != records_.end())
        {
            it->second.target = opened;
            if (it->second.advertised.empty())
                it->second.advertised = opened;
            claimed_paths_.insert(opened);
        }
    }
    return {};
}

void studio::note_device_moved(endpoint_id id, const std::string& uri,
                               const std::string& path)
{
    const std::string now = device_path_of(uri);
    endpoint_event event;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return;
        event.message = "the device came back as " + now + "; it was " +
                        device_path_of(it->second.uri);
        event.name = it->second.name;
        claimed_paths_.erase(it->second.target);
        claimed_paths_.erase(it->second.advertised);
        it->second.uri = uri;
        it->second.target = path;
        it->second.advertised = path;
        if (it->second.device)
            it->second.device->path = now;
        // Two devices can come back with each other's names, so what was let
        // go of above can be the name another port has taken.
        for (const auto& [other, record] : records_)
        {
            for (const std::string* held : {&record.target, &record.advertised})
            {
                if (!held->empty())
                    claimed_paths_.insert(*held);
            }
        }
    }
    event.kind = event_kind::log_message;
    event.endpoint = id;
    event.when = clock_type::now();
    hub_->publish(std::move(event));
}

result<void> studio::set_address(endpoint_id id, const std::string& uri,
                                 bool keep_trying)
{
    VSS_PROFILE_ZONE("studio.set_address");
    port_record record;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return make_error_code(errc::not_found);
        record = it->second;
    }
    const auto found = hub_->find_endpoint(id);
    if (!found)
        return make_error_code(errc::not_found);

    const auto is_network = [](const std::string& address)
    {
        const auto kind = classify_uri(address);
        return kind &&
               (*kind == endpoint_kind::tcp || *kind == endpoint_kind::udp ||
                *kind == endpoint_kind::rfc2217);
    };
    if (record.uri.empty() || !is_network(record.uri))
        return make_error_code(errc::unsupported);
    if (!is_network(uri))
        return make_error_code(errc::invalid_uri);
    const auto kind = classify_uri(uri);
    if (const auto taken = check_listen_free(uri, id); !taken)
        return taken.error();

    // A listener holds its address until it is closed, and the new one may
    // want the same address, so the old one goes first.
    const bool was_listening = is_listen_uri(record.uri);
    if (was_listening)
    {
        auto closed = std::make_shared<std::promise<void>>();
        auto done = closed->get_future();
        found->shutdown([closed] { closed->set_value(); });
        done.wait();
    }

    const serial_settings* settings =
        record.settings_given ? &record.serial : nullptr;
    boost::system::error_code ec;
    std::shared_ptr<transport> fresh = open_address(uri, settings, ec);
    // The shutdown above returns before the old listener has let go of its
    // address: a transport closes on its own strand, a moment later. When the
    // old one was listening, a first bind that finds its address held is
    // tried again for a short time, and only then is the address in use.
    if (was_listening)
    {
        const auto since = std::chrono::steady_clock::now();
        while (ec == boost::asio::error::address_in_use &&
               std::chrono::steady_clock::now() - since <
                   std::chrono::seconds(2))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            ec = {};
            fresh = open_address(uri, settings, ec);
        }
    }
    bool waiting = false;
    if (ec && keep_trying && !is_listen_uri(uri) &&
        (*kind == endpoint_kind::tcp || *kind == endpoint_kind::rfc2217))
    {
        fresh = std::make_shared<waiting_transport>(hub_->executor(), uri);
        waiting = true;
        ec = {};
    }
    if (ec || !fresh)
    {
        // Put back what was there, when it was closed to make room.
        if (was_listening)
        {
            boost::system::error_code ignored;
            if (auto back = open_address(record.uri, settings, ignored))
                static_cast<void>(hand_over(id, found, std::move(back)));
        }
        return ec ? ec : make_error_code(errc::internal);
    }
    const std::string path = fresh->public_path();
    // A port that waits stops at once, as the endpoint starts, and says so.
    if (const auto handed = hand_over(id, found, std::move(fresh));
        !handed && !waiting)
        return handed;

    port_record changed;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return {};
        claimed_paths_.erase(it->second.target);
        claimed_paths_.erase(it->second.advertised);
        it->second.uri = uri;
        it->second.kind = to_string(*kind);
        it->second.target = path;
        it->second.advertised = path;
        if (!path.empty())
            claimed_paths_.insert(path);
        changed = it->second;
    }
    if (reconnector_)
    {
        if (reconnects(changed))
            reconnector_->allow(id);
        else
            reconnector_->disallow(id);
        if (waiting)
        {
            if (!reconnector_->policy().enabled)
            {
                reconnect_policy policy;
                policy.enabled = true;
                reconnector_->set_policy(policy);
            }
            reconnector_->lost(id);
        }
    }
    return {};
}

namespace
{

/// A port that was made from an address can be closed and opened again.
bool stoppable_record(const std::string& kind, const std::string& uri)
{
    return !uri.empty() && kind != "mock" && kind != "virtual";
}

} // namespace

std::optional<bool> studio::port_stopped(endpoint_id id) const
{
    return held_as(id, port_record::run_state::stopped);
}

std::optional<bool> studio::port_paused(endpoint_id id) const
{
    return held_as(id, port_record::run_state::paused);
}

std::optional<bool> studio::held_as(endpoint_id id,
                                    port_record::run_state wanted) const
{
    bool known = false;
    bool flagged = false;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it != records_.end())
        {
            known = stoppable_record(it->second.kind, it->second.uri);
            flagged = it->second.run == wanted;
        }
    }
    // No return while the lock is held, and the lookup is an `if`, not a `&&`
    // chain that a later `if (known)` reads again: the analyser loses the
    // scoped lock on that shape and reports it as released while unheld.
    if (!known)
        return std::nullopt;
    const auto found = hub_->find_endpoint(id);
    return flagged && found && !found->is_open();
}

result<void> studio::stop_port(endpoint_id id)
{
    return trace::traced("studio.stop_port", id,
                         [&] { return stop_port_untraced(id); });
}

result<void> studio::stop_port_untraced(endpoint_id id)
{
    VSS_PROFILE_ZONE("studio.stop_port");
    return hold_port(id, port_record::run_state::stopped);
}

result<void> studio::pause_port(endpoint_id id)
{
    VSS_PROFILE_ZONE("studio.pause_port");
    return hold_port(id, port_record::run_state::paused);
}

result<void> studio::hold_port(endpoint_id id, port_record::run_state how)
{
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return make_error_code(errc::not_found);
        if (!stoppable_record(it->second.kind, it->second.uri))
            return make_error_code(errc::unsupported);
        it->second.run = how;
    }
    const auto found = hub_->find_endpoint(id);
    if (!found)
        return make_error_code(errc::not_found);
    // No retry, and none already waiting, before the port stops: its stop
    // would otherwise look like a lost connection.
    if (reconnector_)
    {
        reconnector_->disallow(id);
        reconnector_->forget(id);
    }
    auto closed = std::make_shared<std::promise<void>>();
    auto done = closed->get_future();
    found->shutdown([closed] { closed->set_value(); });
    done.wait();
    return {};
}

result<void> studio::start_port(endpoint_id id)
{
    return trace::traced("studio.start_port", id,
                         [&] { return start_port_untraced(id); });
}

result<void> studio::start_port_untraced(endpoint_id id)
{
    VSS_PROFILE_ZONE("studio.start_port");
    return release_port(id);
}

result<void> studio::resume_port(endpoint_id id)
{
    VSS_PROFILE_ZONE("studio.resume_port");
    return release_port(id);
}

result<void> studio::release_port(endpoint_id id)
{
    port_record record;
    auto before = port_record::run_state::running;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it == records_.end())
            return make_error_code(errc::not_found);
        if (!stoppable_record(it->second.kind, it->second.uri))
            return make_error_code(errc::unsupported);
        before = it->second.run;
        it->second.run = port_record::run_state::running;
        record = it->second;
    }
    const bool client = reconnects(record);
    if (client && reconnector_)
        reconnector_->allow(id);
    const auto opened = reopen(id);
    if (!client || !reconnector_ || opened)
    {
        if (!opened)
        {
            std::lock_guard lock(record_mutex_);
            if (const auto it = records_.find(id); it != records_.end())
                it->second.run = before;
        }
        else
        {
            watch_device(id);
        }
        return opened;
    }
    // The remote end refused: keep trying, as a client made to wait does.
    if (!reconnector_->policy().enabled)
    {
        reconnect_policy policy;
        policy.enabled = true;
        reconnector_->set_policy(policy);
    }
    reconnector_->lost(id);
    return {};
}

result<void> studio::reconnect_attempt(endpoint_id id)
{
    return trace::traced("studio.reconnect_attempt", id,
                         [&] { return reconnect_attempt_untraced(id); });
}

result<void> studio::reconnect_attempt_untraced(endpoint_id id)
{
    VSS_PROFILE_ZONE("studio.reconnect_attempt");
    if (!hub_->running())
        return make_error_code(errc::unsupported);
    const auto found = hub_->find_endpoint(id);
    if (!found)
        return make_error_code(errc::not_found);

    // Somebody opened it already, or it has not stopped after all.
    const auto state = found->state();
    if (state != endpoint_state::failed && state != endpoint_state::closed)
        return {};
    return reopen(id);
}

void studio::set_reconnect_policy(const reconnect_policy& policy)
{
    reconnector_->set_policy(policy);
}

std::optional<studio::connection_status>
studio::connection(endpoint_id id) const
{
    connection_status out;
    bool known = false;
    {
        std::lock_guard lock(record_mutex_);
        const auto it = records_.find(id);
        if (it != records_.end())
        {
            out.uri = it->second.uri;
            known = !out.uri.empty();
        }
    }
    // No return while the lock is held, as in `held_as`.
    if (!known)
        return std::nullopt;
    const auto progress = reconnector_->status(id);
    out.retrying = progress.retrying;
    out.attempts = progress.attempts;
    out.last_error = progress.last_error;
    out.last_error_code = progress.last_error_code;
    out.next_try_in = progress.next_in;
    return out;
}

reconnect_policy studio::current_reconnect_policy() const
{
    return reconnector_->policy();
}

std::vector<endpoint_id> studio::lost_ports() const
{
    VSS_PROFILE_ZONE("studio.lost_ports");
    std::vector<endpoint_id> candidates;
    {
        std::lock_guard lock(record_mutex_);
        for (const auto& [id, record] : records_)
        {
            if (record.kind == "virtual" &&
                record.virtual_kind ==
                    to_string(virtual_port_kind::windows_driver))
                candidates.push_back(id);
        }
    }

    std::vector<endpoint_id> out;
    for (const endpoint_id id : candidates)
    {
        const auto found = hub_->find_endpoint(id);
        if (!found)
            continue;
        const auto state = found->state();
        if (state == endpoint_state::failed || state == endpoint_state::closed)
            out.push_back(id);
    }
    std::sort(out.begin(), out.end());
    return out;
}

studio::recreate_report studio::recreate_lost_ports()
{
    VSS_PROFILE_ZONE("studio.recreate_lost_ports");
    recreate_report report;
    for (const endpoint_id id : lost_ports())
    {
        const auto reopened = reopen(id);
        if (reopened)
            report.recreated.push_back(id);
        else
            report.failed.emplace_back(id, reopened.error());
    }
    return report;
}

std::vector<format_mismatch> studio::format_mismatches() const
{
    VSS_PROFILE_ZONE("studio.format_mismatches");
    return find_format_mismatches(endpoint_infos(), link_infos());
}

std::string studio::advertised_path(endpoint_id id) const
{
    std::lock_guard lock(record_mutex_);
    auto it = records_.find(id);
    if (it == records_.end())
        return {};
    return it->second.advertised;
}

std::shared_ptr<endpoint> studio::find(std::string_view name) const
{
    return hub_->find_endpoint(name);
}

std::vector<endpoint_info> studio::endpoint_infos() const
{
    VSS_PROFILE_ZONE("studio.endpoint_infos");
    std::vector<endpoint_info> out;
    for (const auto& endpoint : hub_->endpoints())
    {
        endpoint_info info = endpoint->info();
        info.path = advertised_path(info.id);
        if (info.path.empty())
            info.path = endpoint->public_path();
        out.push_back(std::move(info));
    }
    return out;
}

std::vector<link_info> studio::link_infos() const
{
    VSS_PROFILE_ZONE("studio.link_infos");
    return hub_->links();
}

std::vector<endpoint_id>
studio::resolve_all(const std::vector<std::string>& names, error_code& ec) const
{
    VSS_PROFILE_ZONE("studio.resolve_all");
    std::vector<endpoint_id> ids;
    ids.reserve(names.size());
    for (const auto& name : names)
    {
        const auto endpoint = hub_->find_endpoint(name);
        if (!endpoint)
        {
            ec = make_error_code(errc::not_found);
            return {};
        }
        ids.push_back(endpoint->id());
    }
    return ids;
}

result<link_id> studio::connect(std::string_view a, std::string_view b)
{
    return trace::traced("studio.connect", 0,
                         [&] { return connect_untraced(a, b); });
}

result<link_id> studio::connect_untraced(std::string_view a, std::string_view b)
{
    VSS_PROFILE_ZONE("studio.connect");
    const auto first = hub_->find_endpoint(a);
    const auto second = hub_->find_endpoint(b);
    if (!first || !second)
        return make_error_code(errc::not_found);
    return hub_->connect(first->id(), second->id());
}

result<link_id> studio::split(std::string_view source,
                              const std::vector<std::string>& targets)
{
    VSS_PROFILE_ZONE("studio.split");
    const auto origin = hub_->find_endpoint(source);
    if (!origin)
        return make_error_code(errc::not_found);

    error_code ec;
    const auto ids = resolve_all(targets, ec);
    if (ec)
        return ec;
    return hub_->split(origin->id(), ids);
}

result<link_id> studio::join(const std::vector<std::string>& sources,
                             std::string_view target)
{
    VSS_PROFILE_ZONE("studio.join");
    const auto destination = hub_->find_endpoint(target);
    if (!destination)
        return make_error_code(errc::not_found);

    error_code ec;
    const auto ids = resolve_all(sources, ec);
    if (ec)
        return ec;
    return hub_->join(ids, destination->id());
}

result<link_id> studio::redirect(std::string_view from, std::string_view to)
{
    VSS_PROFILE_ZONE("studio.redirect");
    const auto first = hub_->find_endpoint(from);
    const auto second = hub_->find_endpoint(to);
    if (!first || !second)
        return make_error_code(errc::not_found);
    return hub_->redirect(first->id(), second->id());
}

result<link_id> studio::monitor(std::string_view from, std::string_view to)
{
    return trace::traced("studio.monitor", 0,
                         [&] { return monitor_untraced(from, to); });
}

result<link_id> studio::monitor_untraced(std::string_view from,
                                         std::string_view to)
{
    VSS_PROFILE_ZONE("studio.monitor");
    const auto first = hub_->find_endpoint(from);
    const auto second = hub_->find_endpoint(to);
    if (!first || !second)
        return make_error_code(errc::not_found);
    return hub_->monitor(first->id(), second->id());
}

result<link_id> studio::bus(const std::vector<std::string>& members,
                            const link_options& options)
{
    VSS_PROFILE_ZONE("studio.bus");
    error_code ec;
    const auto ids = resolve_all(members, ec);
    if (ec)
        return ec;
    return hub_->bus(ids, options);
}

result<void> studio::disconnect(link_id id)
{
    VSS_PROFILE_ZONE("studio.disconnect");
    const auto removed = hub_->disconnect(id);
    if (removed)
    {
        std::lock_guard lock(record_mutex_);
        link_plugins_.erase(id);
    }
    return removed;
}

void studio::forget_plugins_of_removed_links()
{
    // The hub is asked first and the lock taken second, as everywhere else:
    // no call into the hub is made while the records are locked.
    const auto links = hub_->links();
    std::lock_guard lock(record_mutex_);
    std::erase_if(link_plugins_,
                  [&links](const auto& kept)
                  {
                      return std::ranges::none_of(
                          links, [&kept](const link_info& link)
                          { return link.id == kept.first; });
                  });
}

result<void> studio::add_target(link_id id, std::string_view target)
{
    VSS_PROFILE_ZONE("studio.add_target");
    const auto port = hub_->find_endpoint(target);
    if (!port)
        return make_error_code(errc::not_found);
    return hub_->add_target(id, port->id());
}

result<void> studio::remove_target(link_id id, std::string_view target)
{
    VSS_PROFILE_ZONE("studio.remove_target");
    const auto port = hub_->find_endpoint(target);
    if (!port)
        return make_error_code(errc::not_found);
    return hub_->remove_target(id, port->id());
}

result<void> studio::set_link_options(link_id id, const link_options& options)
{
    VSS_PROFILE_ZONE("studio.set_link_options");
    return hub_->set_link_options(id, options);
}

result<void> studio::add_source(link_id id, std::string_view source)
{
    VSS_PROFILE_ZONE("studio.add_source");
    const auto port = hub_->find_endpoint(source);
    if (!port)
        return make_error_code(errc::not_found);
    return hub_->add_source(id, port->id());
}

result<void> studio::remove_source(link_id id, std::string_view source)
{
    VSS_PROFILE_ZONE("studio.remove_source");
    const auto port = hub_->find_endpoint(source);
    if (!port)
        return make_error_code(errc::not_found);
    return hub_->remove_source(id, port->id());
}

result<void> studio::add_member(link_id id, std::string_view member)
{
    VSS_PROFILE_ZONE("studio.add_member");
    const auto port = hub_->find_endpoint(member);
    if (!port)
        return make_error_code(errc::not_found);
    return hub_->add_member(id, port->id());
}

result<void> studio::remove_member(link_id id, std::string_view member)
{
    VSS_PROFILE_ZONE("studio.remove_member");
    const auto port = hub_->find_endpoint(member);
    if (!port)
        return make_error_code(errc::not_found);
    return hub_->remove_member(id, port->id());
}

result<studio::share_result> studio::share_serial(const std::string& uri,
                                                  int listeners)
{
    VSS_PROFILE_ZONE("studio.share_serial");
    if (listeners < 1 || listeners > 64)
        return make_error_code(errc::invalid_argument);

    auto source = attach_serial(label_for_uri(uri), uri);
    if (!source)
        return source.error();

    std::vector<endpoint_id> created;
    for (int index = 0; index < listeners; ++index)
    {
        auto listener = create_auto_virtual_port(
            "listener-" + std::to_string(index + 1), default_options());
        if (!listener)
        {
            for (const endpoint_id id : created)
                static_cast<void>(remove_port(id));
            static_cast<void>(remove_port((*source)->id()));
            return listener.error();
        }
        created.push_back((*listener)->id());
    }

    const auto link = hub_->split((*source)->id(), created);
    if (!link)
    {
        for (const endpoint_id id : created)
            static_cast<void>(remove_port(id));
        static_cast<void>(remove_port((*source)->id()));
        return link.error();
    }

    share_result out;
    out.source = (*source)->id();
    out.listeners = std::move(created);
    out.link = *link;
    return out;
}

result<link_id> studio::join_ports(const std::vector<std::string>& source_uris,
                                   const std::string& target_uri)
{
    VSS_PROFILE_ZONE("studio.join_ports");
    if (source_uris.empty())
        return make_error_code(errc::invalid_argument);

    std::vector<std::string> sources;
    for (std::size_t index = 0; index < source_uris.size(); ++index)
    {
        auto attached = attach_serial("publisher-" + std::to_string(index + 1),
                                      source_uris[index]);
        if (!attached)
            return attached.error();
        sources.push_back((*attached)->name());
    }

    auto target = attach_serial("merged", target_uri);
    if (!target)
        return target.error();

    return join(sources, (*target)->name());
}

result<studio::network_attachment>
studio::attach_network(endpoint_id existing, const std::string& name,
                       const std::string& uri, bool keep_trying)
{
    VSS_PROFILE_ZONE("studio.attach_network");
    network_attachment out;
    if (existing == 0)
    {
        auto made = create_auto_virtual_port(name, default_options());
        if (!made)
            return made.error();
        existing = (*made)->id();
        out.created = existing;
    }
    else if (!hub_->find_endpoint(existing))
    {
        return make_error_code(errc::not_found);
    }
    const auto undo = [this, &out]
    {
        if (out.created != 0)
            static_cast<void>(remove_port(out.created));
    };

    auto added = attach_serial(name, uri);
    if (!added && keep_trying && added.error() != errc::invalid_uri &&
        added.error() != boost::system::errc::address_in_use)
    {
        added = attach_waiting(name, uri);
        out.waiting = static_cast<bool>(added);
    }
    if (!added)
    {
        undo();
        return added.error();
    }
    out.port = (*added)->id();

    const auto link = hub_->connect(existing, out.port);
    if (!link)
    {
        static_cast<void>(remove_port(out.port));
        undo();
        return link.error();
    }
    out.link = *link;
    return out;
}

result<link_id> studio::bridge(const std::string& from_uri,
                               const std::string& to_uri, bool follow_program)
{
    VSS_PROFILE_ZONE("studio.bridge");
    const auto is_device = [](const std::string& uri)
    {
        const auto kind = classify_uri(uri);
        return kind && *kind == endpoint_kind::physical;
    };
    if (follow_program && !is_device(from_uri) && !is_device(to_uri))
        return make_error_code(errc::invalid_argument);
    // A device is opened with the settings its address names, and the port
    // keeps them, so a saved setup has them too.
    const auto attach =
        [&](const char* name,
            const std::string& uri) -> result<std::shared_ptr<endpoint>>
    {
        if (!is_device(uri))
            return attach_serial(name, uri);
        auto settings = settings_from_uri(uri);
        if (!settings)
            return settings.error();
        settings->follow_program = follow_program;
        return attach_serial(name, uri, *settings, default_options());
    };
    auto from = attach("bridge-a", from_uri);
    if (!from)
        return from.error();
    auto to = attach("bridge-b", to_uri);
    if (!to)
    {
        static_cast<void>(remove_port((*from)->id()));
        return to.error();
    }

    const auto link = hub_->connect((*from)->id(), (*to)->id());
    if (!link)
    {
        static_cast<void>(remove_port((*from)->id()));
        static_cast<void>(remove_port((*to)->id()));
        return link.error();
    }
    return *link;
}

result<std::shared_ptr<endpoint>>
studio::make_port(const config::port_entry& port)
{
    endpoint_options options = default_options();
    options.serial = port.serial;
    options.capture_traffic = port.capture;

    result<std::shared_ptr<endpoint>> added =
        make_error_code(errc::config_error);

    if (port.kind == "virtual")
    {
        if (port.virtual_kind == "auto")
            added =
                create_auto_virtual_port(port.name, options, port.com_number);
        else if (port.virtual_kind == "loopback")
            added = create_virtual_port(port.name, virtual_port_kind::loopback,
                                        options);
        else if (port.virtual_kind == "pty")
            added =
                create_virtual_port(port.name, virtual_port_kind::pty, options);
        else if (port.virtual_kind == "named-pipe")
            added = create_virtual_port(port.name,
                                        virtual_port_kind::named_pipe, options);
        else if (port.virtual_kind == "windows-driver")
            added = create_virtual_port(port.name,
                                        virtual_port_kind::windows_driver,
                                        options, port.com_number);
    }
    else if (port.kind == "mock")
    {
        added = create_mock_port(port.name, port.serial, port.mock_target);
    }
    else
    {
        added = attach_serial(port.name, port.uri, port.serial, options);
        // A server whose address another program has, or whose address this
        // computer does not have yet, waits for it.  An address that another
        // port of the setup has stays an error, as it would never be free.
        if (!added && is_listen_uri(port.uri) &&
            (added.error() == boost::system::errc::address_in_use ||
             added.error() == boost::system::errc::address_not_available) &&
            check_listen_free(port.uri))
        {
            auto waiting = make_waiting(port.name, port.uri, port.serial);
            if (waiting)
            {
                reconnector_->begin((*waiting)->id());
                added = std::move(waiting);
            }
        }
        // A client of a network address whose server is not there, or is
        // busy with another client, is still made, and keeps trying.  Without
        // that one refusal stops the whole setup from opening.
        if (!added && added.error() != errc::invalid_uri &&
            added.error() != boost::system::errc::address_in_use)
        {
            auto waiting = attach_waiting(port.name, port.uri, port.serial);
            if (waiting)
                added = std::move(waiting);
        }
    }

    if (!added)
        return added;

    // The plugin bindings are kept with the port, for snapshot().
    if (!port.plugins.empty())
    {
        std::lock_guard lock(record_mutex_);
        if (const auto record = records_.find((*added)->id());
            record != records_.end())
            record->second.plugins = port.plugins;
    }
    return added;
}

result<void> studio::start_scripts(
    const std::vector<std::pair<endpoint_id, std::string>>& scripts)
{
    // The ports that only answer come first, so that they hear the first
    // message of a port that polls.
    for (const bool polls : {false, true})
    {
        for (const auto& [id, script] : scripts)
        {
            const auto parsed = parse_responder_script(script);
            if (!parsed)
                return parsed.error();
            if (parsed->poll.has_value() != polls)
                continue;
            if (const auto started = set_port_script(id, script); !started)
                return started.error();
        }
    }
    return {};
}

result<void>
studio::make_links(const std::vector<config::link_entry>& links,
                   const std::unordered_map<std::string, endpoint_id>& ids,
                   std::vector<link_id>& made)
{
    // Turn the names into ids.  `apply` has validated the document, so a name
    // that is not in `ids` can only be a port that was left out by a caller
    // that puts a setup back; that is a config error.
    const auto resolve = [&ids](const std::vector<std::string>& names,
                                std::vector<endpoint_id>& out)
    {
        out.reserve(names.size());
        for (const auto& name : names)
        {
            const auto found = ids.find(name);
            if (found == ids.end())
                return false;
            out.push_back(found->second);
        }
        return true;
    };

    for (const auto& link : links)
    {
        std::vector<endpoint_id> sources;
        std::vector<endpoint_id> targets;
        std::vector<endpoint_id> members;
        if (!resolve(link.sources, sources) ||
            !resolve(link.targets, targets) || !resolve(link.members, members))
            return make_error_code(errc::config_error);

        // Create the link through the hub call for its mode.  The index
        // [0] is safe because validate() requires one port on that side.
        link_options options;
        options.emulate_modem_lines = link.emulate_modem_lines;
        options.policy = link.policy;
        options.delay_ms = link.delay_ms;
        options.jitter_ms = link.jitter_ms;
        options.half_duplex = link.half_duplex;
        options.wire_timing = link.wire_timing;
        options.direction = link.direction;
        options.wiring = link.wiring;

        result<link_id> added = make_error_code(errc::config_error);
        if (link.mode == "bus")
            added = hub_->bus(members, options);
        else if (link.mode == "duplex")
            added = hub_->connect(sources[0], targets[0], options);
        else if (link.mode == "split")
            added = hub_->split(sources[0], targets, options);
        else if (link.mode == "join")
            added = hub_->join(sources, targets[0], options);
        else if (link.mode == "redirect")
            added = hub_->redirect(sources[0], targets[0], options);
        else if (link.mode == "monitor")
        {
            // A monitor is a one-way link without modem lines; going through
            // redirect lets it carry a delay.
            options.emulate_modem_lines = false;
            added = hub_->redirect(sources[0], targets[0], options);
        }

        if (!added)
            return added.error();
        made.push_back(*added);
        if (!link.plugins.empty())
        {
            std::lock_guard lock(record_mutex_);
            link_plugins_[*added] = link.plugins;
        }
    }
    return {};
}

result<std::shared_ptr<endpoint>> retry_while_number_busy(
    const std::function<result<std::shared_ptr<endpoint>>()>& make,
    std::chrono::steady_clock::time_point since, std::chrono::milliseconds step,
    std::chrono::milliseconds limit)
{
    for (;;)
    {
        auto made = make();
        if (made || made.error() != errc::already_exists)
            return made;
        if (std::chrono::steady_clock::now() - since >= limit)
            return made;
        std::this_thread::sleep_for(step);
    }
}

result<void> studio::replace(const config::document& value)
{
    VSS_PROFILE_ZONE("studio.replace");
    if (const error_code invalid = config::validate(value))
        return invalid;
    std::string problem;
    if (const auto scripts = check_port_scripts(value, problem); !scripts)
        return scripts.error();
    // Two ports of the driver cannot have one COM number.  Say so at once,
    // before anything is removed, instead of waiting for a number that cannot
    // come free.
    {
        std::unordered_set<unsigned> numbers;
        for (const auto& port : value.ports)
        {
            if (port.kind == "virtual" &&
                port.virtual_kind == "windows-driver" && port.com_number != 0 &&
                !numbers.insert(port.com_number).second)
                return make_error_code(errc::already_exists);
        }
    }
    std::lock_guard change(change_mutex_);
    forget_plugins_of_removed_links();

    // What runs now, as `snapshot` writes it, with the id and the place of
    // each port, for the comparison and for putting it back.
    struct running_port
    {
        config::port_entry entry;
        endpoint_id id = 0;
        std::size_t order = 0;
    };
    std::vector<running_port> running;
    std::unordered_map<endpoint_id, std::string> names;
    std::unordered_map<link_id, std::vector<config::plugin_binding>>
        link_plugins;
    std::string old_name;
    std::string old_description;
    config::window_notes old_notes;
    {
        std::lock_guard lock(record_mutex_);
        old_name = setup_name_;
        old_description = setup_description_;
        old_notes = window_notes_;
        link_plugins = link_plugins_;
        running.reserve(records_.size());
        for (const auto& [id, record] : records_)
        {
            running.push_back({entry_of(record), id, record.order});
            names.emplace(id, record.name);
        }
    }
    std::ranges::sort(
        running, [](const running_port& a, const running_port& b)
        { return a.order != b.order ? a.order < b.order : a.id < b.id; });

    // A running port that is the same as a port of the document stays: its
    // endpoint, its id and, on Windows, its COM number (a number is not free
    // again for a while after its port is removed).  Any difference in a
    // field makes it a new port.
    std::unordered_map<std::string, endpoint_id> ids;
    std::unordered_set<endpoint_id> kept;
    std::vector<const config::port_entry*> missing;
    for (const auto& wanted : value.ports)
    {
        const auto same =
            std::ranges::find_if(running, [&wanted](const running_port& port)
                                 { return port.entry == wanted; });
        if (same != running.end())
        {
            ids.emplace(wanted.name, same->id);
            kept.insert(same->id);
        }
        else
        {
            missing.push_back(&wanted);
        }
    }

    // A link between kept ports that is the same as a link of the document
    // stays too, with its id, wiring, owner and counters, and what it carries
    // is not cut.  A document link is used for one running link only.
    struct running_link
    {
        link_id id = 0;
        config::link_entry entry;
    };
    std::vector<running_link> links;
    for (const auto& link : hub_->links())
    {
        if (auto entry = entry_of_link(link, names, link_plugins))
            links.push_back({link.id, std::move(*entry)});
    }
    const auto on_kept_ports = [&ids](const config::link_entry& entry)
    {
        const auto kept_name = [&ids](const std::string& name)
        { return ids.contains(name); };
        return std::ranges::all_of(entry.sources, kept_name) &&
               std::ranges::all_of(entry.targets, kept_name) &&
               std::ranges::all_of(entry.members, kept_name);
    };
    std::vector<bool> used(value.links.size(), false);
    std::unordered_set<link_id> kept_links;
    for (const auto& link : links)
    {
        if (!on_kept_ports(link.entry))
            continue;
        for (std::size_t index = 0; index < value.links.size(); ++index)
        {
            if (!used[index] && value.links[index] == link.entry)
            {
                used[index] = true;
                kept_links.insert(link.id);
                break;
            }
        }
    }
    std::vector<config::link_entry> to_make;
    for (std::size_t index = 0; index < value.links.size(); ++index)
    {
        if (!used[index])
            to_make.push_back(value.links[index]);
    }

    std::vector<link_id> made_links;
    std::vector<endpoint_id> made_ports;
    // The COM number of each port this call made, by id.
    std::unordered_map<endpoint_id, unsigned> made_numbers;
    std::vector<const running_port*> taken_away;
    std::vector<config::link_entry> taken_links;
    // The COM numbers that are not free yet, and since when: the ones this
    // call removed, and the ones of ports it made and then removed again.
    // The driver does not hand a number out again at once, so making a port
    // with such a number is tried again until Windows lets go, for up to the
    // wait counted from the last removal.  A number that was handed out is
    // not in the map: a refusal for it is real and ends the call.  When the
    // wait runs out before the number is free, the put-back gets one try.
    std::map<unsigned, std::chrono::steady_clock::time_point> freed;

    const auto make_after_removal = [&](const config::port_entry& entry)
    {
        const bool numbered = entry.kind == "virtual" && entry.com_number != 0;
        std::optional<std::chrono::steady_clock::time_point> removed_at;
        if (numbered)
        {
            if (const auto since = freed.find(entry.com_number);
                since != freed.end())
                removed_at = since->second;
        }
        auto made =
            removed_at.has_value()
                ? retry_while_number_busy([&] { return make_port(entry); },
                                          *removed_at, options_.com_number_step,
                                          options_.com_number_wait)
                : make_port(entry);
        if (made && numbered)
            freed.erase(entry.com_number);
        return made;
    };
    // Undoes this call as far as it can: what it made goes, and what it
    // removed is made again.  A port that comes back is a new endpoint with
    // the place it had, and a driver port waits for its COM number as above.
    // Rule sets, echo and the owner of links are not restored.
    const auto put_back = [&]()
    {
        for (const link_id id : made_links)
            static_cast<void>(disconnect(id));
        for (const endpoint_id id : made_ports)
        {
            static_cast<void>(remove_port(id));
            // Windows takes the number back again, and takes its time.
            if (const auto number = made_numbers.find(id);
                number != made_numbers.end())
                freed[number->second] = std::chrono::steady_clock::now();
        }
        std::vector<std::pair<endpoint_id, std::string>> scripts;
        for (const auto* port : taken_away)
        {
            const auto again = make_after_removal(port->entry);
            if (!again)
                continue;
            if (!port->entry.script.empty())
                scripts.emplace_back((*again)->id(), port->entry.script);
            if (port->entry.paused)
                static_cast<void>(pause_port((*again)->id()));
            std::lock_guard lock(record_mutex_);
            if (const auto it = records_.find((*again)->id());
                it != records_.end())
                it->second.order = port->order;
        }
        std::unordered_map<std::string, endpoint_id> now;
        for (const auto& port : running)
        {
            if (const auto found = find(port.entry.name))
                now.emplace(port.entry.name, found->id());
        }
        std::vector<link_id> restored;
        for (const auto& link : taken_links)
            static_cast<void>(make_links({link}, now, restored));
        static_cast<void>(start_scripts(scripts));
        std::lock_guard lock(record_mutex_);
        setup_name_ = old_name;
        setup_description_ = old_description;
        window_notes_ = old_notes;
    };

    // The links that are not kept go, then the ports that are not kept.
    for (const auto& link : hub_->links())
    {
        if (kept_links.contains(link.id))
            continue;
        if (const auto removed = disconnect(link.id); !removed)
        {
            put_back();
            return removed.error();
        }
        if (const auto known =
                std::ranges::find(links, link.id, &running_link::id);
            known != links.end())
            taken_links.push_back(known->entry);
    }
    for (const auto& port : running)
    {
        if (kept.contains(port.id))
            continue;
        if (const auto removed = remove_port(port.id); !removed)
        {
            put_back();
            return removed.error();
        }
        taken_away.push_back(&port);
        if (port.entry.kind == "virtual" && port.entry.com_number != 0)
            freed[port.entry.com_number] = std::chrono::steady_clock::now();
    }

    // The ports that are missing, then the links of the document that are not
    // running, by name, to a kept port or a new one.
    std::vector<std::pair<endpoint_id, std::string>> scripts;
    for (const auto* wanted : missing)
    {
        const auto added = make_after_removal(*wanted);
        if (!added)
        {
            put_back();
            return added.error();
        }
        made_ports.push_back((*added)->id());
        // As `apply` does with a port that was paused when it was saved.
        if (wanted->paused)
            static_cast<void>(pause_port((*added)->id()));
        if (wanted->kind == "virtual" && wanted->com_number != 0)
            made_numbers.emplace((*added)->id(), wanted->com_number);
        ids.emplace(wanted->name, (*added)->id());
        if (!wanted->script.empty())
            scripts.emplace_back((*added)->id(), wanted->script);
    }
    if (const auto linked = make_links(to_make, ids, made_links); !linked)
    {
        put_back();
        return linked.error();
    }
    // Only now, so that the links carry the first message of a script.
    if (const auto started = start_scripts(scripts); !started)
    {
        put_back();
        return started.error();
    }

    // The setup is the document's: its ports in its order, its name and its
    // description.
    std::vector<endpoint_id> in_order;
    in_order.reserve(value.ports.size());
    for (const auto& port : value.ports)
        in_order.push_back(ids.at(port.name));
    set_order(in_order);
    std::lock_guard lock(record_mutex_);
    setup_name_ = value.name;
    setup_description_ = value.description;
    window_notes_ = value.window;
    return {};
}

result<void> studio::apply(const config::document& value,
                           bool rollback_on_error)
{
    VSS_PROFILE_ZONE("studio.apply");
    VSS_PROFILE_MESSAGE("studio.apply_config");
    if (const error_code invalid = config::validate(value))
        return invalid;
    std::string problem;
    if (const auto scripts = check_port_scripts(value, problem); !scripts)
        return scripts.error();
    std::lock_guard change(change_mutex_);
    forget_plugins_of_removed_links();

    // Track the ports made so far, and the id each document name got, so
    // links can refer to ports by name and a failure can undo the ports.
    std::vector<endpoint_id> created;
    std::unordered_map<std::string, endpoint_id> ids;
    std::vector<std::pair<endpoint_id, std::string>> scripts;

    const auto rollback = [&]()
    {
        if (!rollback_on_error)
            return;
        for (const endpoint_id id : created)
            static_cast<void>(remove_port(id));
    };

    // Ports come first because links need their ids.  Stop at the first port
    // that cannot be made, removing the earlier ones when the caller asked
    // for a rollback.
    for (const auto& port : value.ports)
    {
        const auto added = make_port(port);
        if (!added)
        {
            rollback();
            return added.error();
        }
        created.push_back((*added)->id());
        ids.emplace(port.name, (*added)->id());
        if (!port.script.empty())
            scripts.emplace_back((*added)->id(), port.script);
        // A paused port is made, then held, as it was when the setup was
        // written.  A port that cannot be held (a pause is only for ports
        // made from an address) stays as made.
        if (port.paused)
            static_cast<void>(pause_port((*added)->id()));
    }

    std::vector<link_id> made;
    if (const auto linked = make_links(value.links, ids, made); !linked)
    {
        rollback();
        return linked.error();
    }
    // Only now, so that the links carry the first message of a script.
    if (const auto started = start_scripts(scripts); !started)
    {
        rollback();
        return started.error();
    }

    // The ports are in the order of the document, which is the order they
    // were made in.
    set_order(created);

    // A setup opened into an empty studio keeps its name and description, and
    // snapshot() writes them back.  A document added to ports that are
    // already there leaves them as they are.
    {
        std::lock_guard lock(record_mutex_);
        if (records_.size() == created.size())
        {
            setup_name_ = value.name;
            setup_description_ = value.description;
        }

        // The notes go with the ports, whose names can have got a number.
        config::window_notes notes = value.window;
        for (const auto& [name, id] : ids)
        {
            if (records_.contains(id))
                continue;
            notes.forget_port(name);
        }
        const auto name_now = [this, &ids](std::string& port)
        { port = records_.at(ids.at(port)).name; };
        for (auto& place : notes.diagram)
        {
            name_now(place.port);
            window_notes_.diagram.push_back(std::move(place));
        }
        for (auto& job : notes.jobs)
        {
            name_now(job.port);
            window_notes_.jobs.push_back(std::move(job));
        }
    }
    return {};
}

config::port_entry studio::entry_of(const port_record& record)
{
    // A virtual port and a mock are made by the studio, so the file gives no
    // uri for them.  A port made on a com0com pair has one in its record,
    // which only a reopen needs.
    const bool made_here = record.kind == "virtual" || record.kind == "mock";
    auto entry = record_to_entry(
        record.name, record.kind, made_here ? std::string{} : record.uri,
        record.virtual_kind, record.serial, record.capture);
    entry.com_number = record.com_number;
    entry.plugins = record.plugins;
    entry.script = record.script;
    entry.paused = record.run == port_record::run_state::paused;
    if (record.kind == "mock")
    {
        // A fixture made from an address has no target of its own: the
        // address says it, as in `mock://modem`.
        std::string target = record.mock_target;
        constexpr std::string_view scheme = "mock://";
        if (target.empty() && record.uri.starts_with(scheme))
            target = record.uri.substr(scheme.size(),
                                       record.uri.find('?', scheme.size()) -
                                           scheme.size());
        if (!target.empty())
            entry.mock_target = std::move(target);
    }
    return entry;
}

void studio::set_order(const std::vector<endpoint_id>& ids)
{
    std::lock_guard lock(record_mutex_);
    for (const endpoint_id id : ids)
    {
        if (const auto it = records_.find(id); it != records_.end())
            it->second.order = next_order_++;
    }
}

config::document studio::snapshot() const
{
    VSS_PROFILE_ZONE("studio.snapshot");
    config::document document;

    std::unordered_map<endpoint_id, std::string> names;
    std::unordered_map<link_id, std::vector<config::plugin_binding>>
        link_plugins;
    {
        std::lock_guard lock(record_mutex_);
        document.name = setup_name_;
        document.description = setup_description_;
        document.window = window_notes_;
        link_plugins = link_plugins_;

        // Ports are written in the order of the setup they came from, and
        // for ports made one by one in the order they were made, so that a
        // setup that is opened and saved again is the same text.  The table
        // they are kept in has no order.
        std::vector<const port_record*> ordered;
        ordered.reserve(records_.size());
        for (const auto& entry : records_)
            ordered.push_back(&entry.second);
        std::ranges::sort(ordered,
                          [](const port_record* a, const port_record* b)
                          {
                              return a->order != b->order ? a->order < b->order
                                                          : a->id < b->id;
                          });

        for (const port_record* kept : ordered)
        {
            document.ports.push_back(entry_of(*kept));
            names.emplace(kept->id, kept->name);
        }
    }

    for (const auto& link : hub_->links())
    {
        if (auto entry = entry_of_link(link, names, link_plugins))
            document.links.push_back(std::move(*entry));
    }

    return document;
}

config::window_notes studio::window_notes() const
{
    std::lock_guard lock(record_mutex_);
    return window_notes_;
}

result<void> studio::set_window_notes(config::window_notes notes)
{
    VSS_PROFILE_ZONE("studio.set_window_notes");
    std::lock_guard lock(record_mutex_);
    // Checked as the file's are, in a setup with the ports there are now.
    std::unordered_set<std::string> names;
    for (const auto& entry : records_)
        names.insert(entry.second.name);
    std::erase_if(notes.diagram, [&names](const config::diagram_place& place)
                  { return !names.contains(place.port); });
    std::erase_if(notes.jobs, [&names](const config::job_note& job)
                  { return !names.contains(job.port); });

    config::document check;
    for (const auto& name : names)
    {
        config::port_entry port;
        port.name = name;
        check.ports.push_back(std::move(port));
    }
    check.window = std::move(notes);
    if (const error_code invalid = config::validate(check))
        return invalid;
    window_notes_ = std::move(check.window);
    return {};
}

com0com_installation studio::detect_com0com() const
{
    VSS_PROFILE_ZONE("studio.detect_com0com");
    return vss::detect_com0com();
}

std::vector<serial_device_info> studio::serial_devices() const
{
    VSS_PROFILE_ZONE("studio.serial_devices");
    return enumerate_serial_devices();
}

std::vector<serial_device_info> studio::list_devices() const
{
    return options_.list_devices ? options_.list_devices() : serial_devices();
}

std::optional<std::vector<unsigned>> studio::reserved_com_numbers() const
{
    VSS_PROFILE_ZONE("studio.reserved_com_numbers");
    return vss::unavailable_com_numbers();
}

std::optional<std::vector<unsigned>> studio::kept_com_numbers() const
{
    VSS_PROFILE_ZONE("studio.kept_com_numbers");
    return vss::reserved_com_numbers();
}

std::optional<std::vector<com_number_holder>> studio::com_number_holders() const
{
    VSS_PROFILE_ZONE("studio.com_number_holders");
    return vss::com_number_holders();
}

} // namespace vss
