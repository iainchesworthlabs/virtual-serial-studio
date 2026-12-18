//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The rig of the `pro:` journeys. See pro_rig.hpp.
//

#include "pro_rig.hpp"

#include "backend/licence_store.hpp"
#include "backend/plugin_places.hpp"
#include "test_framework.hpp"

#include <vss/license/sign.hpp>
#include <vss/license/signed_file.hpp>
#include <vss/license/store.hpp>
#include <vss/license/test_keys.hpp>
#include <vss/plugin/hash.hpp>
#include <vss/plugin/signature.hpp>

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace vss::gui::ui::pro
{

namespace fs = std::filesystem;
namespace lic = vss::license;
namespace plug = vss::plugin;

namespace
{

/// The key the plugin copies are signed with: the published test key, for
/// the purpose `plugin`. Its id starts with `test-`, so no program that ships
/// trusts it.
constexpr std::string_view plugin_key_id = lic::test_keys::key_id;

std::string read_bytes(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open())
        throw vss_test::failure("cannot read " + path.string());
    return {std::istreambuf_iterator<char>(file),
            std::istreambuf_iterator<char>()};
}

void write_bytes(const fs::path& path, std::string_view bytes)
{
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.is_open())
        throw vss_test::failure("cannot write " + path.string());
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (file.fail())
        throw vss_test::failure("cannot write " + path.string());
}

std::string hex_of(const lic::signed_file::public_key& key)
{
    constexpr std::string_view digits = "0123456789abcdef";
    std::string out;
    for (const std::uint8_t byte : key)
    {
        out += digits[static_cast<std::size_t>(byte >> 4U)];
        out += digits[static_cast<std::size_t>(byte & 0x0fU)];
    }
    return out;
}

std::string signed_text(std::string_view purpose, std::string_view payload)
{
    const std::vector<std::uint8_t> bytes(payload.begin(), payload.end());
    return lic::signed_file::write(lic::signing::sign(
        purpose, plugin_key_id, bytes, lic::test_keys::private_key()));
}

/// The official key list of the journeys: the test key, for plugins.
plug::key_list test_official_keys()
{
    std::string text = R"({ "key_list_version": 1, "serial": 1,
        "issued": "2026-01-01", "keys": [ { "key_id": ")";
    text += plugin_key_id;
    text += R"(", "public_key": ")";
    text += hex_of(lic::signing::public_key_of(lic::test_keys::private_key()));
    text += R"json(", "purpose": "plugin", "name": "Virtual Serial Studio (test key)",
        "valid_from": "2026-01-01", "valid_to": "2099-12-31" } ],
        "revoked": [] })json";
    std::string detail;
    auto parsed = plug::parse_key_list(text, &detail);
    if (!parsed.has_value())
        throw vss_test::failure("the test key list is refused: " + detail);
    return std::move(parsed).value();
}

QJsonObject manifest_of(const fs::path& folder)
{
    const std::string bytes = read_bytes(folder / plug::manifest_file_name);
    const QJsonDocument document = QJsonDocument::fromJson(
        QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())));
    if (!document.isObject())
        throw vss_test::failure("no readable plugin.json in " +
                                folder.string());
    return document.object();
}

/// Each subfolder of the plugins folder that holds a plugin.json.
std::vector<fs::path> plugin_folders()
{
    std::vector<fs::path> out;
    const auto folder = plugins_folder();
    if (!folder)
        return out;
    for (const auto& entry : fs::directory_iterator(*folder))
    {
        if (entry.is_directory() &&
            fs::exists(entry.path() / plug::manifest_file_name))
            out.push_back(entry.path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

lic::time_point now()
{
    return std::chrono::floor<std::chrono::seconds>(
        std::chrono::system_clock::now());
}

} // namespace

std::optional<fs::path> plugins_folder()
{
    const QByteArray value = qgetenv("VSS_UI_PRO_PLUGINS");
    if (value.isEmpty())
        return std::nullopt;
    return fs::path(QString::fromLocal8Bit(value).toStdWString());
}

void skip_without_plugins()
{
    if (!plugins_folder())
        VSS_SKIP("VSS_UI_PRO_PLUGINS names no folder of Pro plugins");
    if (plugin_folders().empty())
        throw vss_test::failure(
            "VSS_UI_PRO_PLUGINS names a folder with no plugin in it");
}

QStringList plugin_ids()
{
    QStringList out;
    for (const fs::path& folder : plugin_folders())
        out << manifest_of(folder).value(QStringLiteral("id")).toString();
    out.sort();
    return out;
}

lic::licence full_licence(std::string id)
{
    lic::licence value;
    value.licence_id = std::move(id);
    value.kind = lic::licence_kind::annual;
    value.edition = lic::edition::pro;
    value.licensee_name = "UI journeys";
    const lic::time_point today = now();
    value.issued_at = today - std::chrono::hours(24);
    value.starts_at = today - std::chrono::hours(24);
    value.expires_at = today + std::chrono::hours(24 * 365);
    value.grace_days = 28;
    value.seats = 1;
    value.features = {"plugins.official", "driver.signed", "support"};
    return value;
}

lic::licence single_plugin_licence(const QString& plugin_id)
{
    lic::licence value = full_licence("VSS-TEST-000002");
    value.features = {"plugins." + plugin_id.toStdString()};
    return value;
}

Rig::Rig()
{
    if (!root_.isValid())
        throw vss_test::failure("no scratch folder for the rig");
    const fs::path root(root_.path().toStdWString());

    studio_ = std::make_unique<vss::studio>(vss::studio_options{});
    backend_ = std::make_unique<EngineStudioBackend>(*studio_);

    lic::store_options licences;
    licences.user_directory = root / "user" / "licences";
    licences.machine_directory = root / "machine" / "licences";
    licences.clock_file = root / "user" / "clock.json";
    const auto keys = lic::test_keys::trusted();
    licences.keys.assign(keys.begin(), keys.end());
    licences.computer_name = "VSS-UI-JOURNEYS";
    backend_->set_licence_store(
        std::make_unique<licence_store>(licences));

    install_signed_copies();

    service_plugin_options options;
    plug::plugin_root user;
    user.directory = root / "plugins";
    user.scope = plug::plugin_scope::for_user;
    options.roots.push_back(user);
    options.trust_file = root / "settings" / "trust.json";
    options.data_root = root / "data";
    options.user_root = user.directory;
    options.instances_file = root / "settings" / "instances.json";
    options.licence_user_directory = licences.user_directory;
    options.licence_machine_directory = licences.machine_directory;
    options.studio_version = "1.0.0";
    options.seed = 1;
    options.hub = &studio_->engine();
    options.studio = studio_.get();
    options.change_context_for_tests =
        [keys = test_official_keys()](plug::inspect_context& context)
    { context.official = keys; };

    auto host = std::make_unique<ServicePluginBackend>(std::move(options));
    plugins_ = host.get();

    // As the program does: the places a plugin may record follow the setup,
    // and the licence in use follows the store.
    EngineStudioBackend* backend = backend_.get();
    ServicePluginBackend* plugins = plugins_;
    vss::hub* const hub = &studio_->engine();
    auto* places_timer = new QTimer(plugins);
    places_timer->setSingleShot(true);
    places_timer->setInterval(100);
    const auto publish_places = [backend, plugins, hub]
    {
        plugins->set_places(make_plugin_place_table(*backend));
        plugins->set_writable_ports(make_plugin_endpoint_table(*backend, *hub));
    };
    QObject::connect(places_timer, &QTimer::timeout, plugins, publish_places);
    for (auto signal : {&StudioBackend::ports_changed,
                        &StudioBackend::links_changed})
    {
        QObject::connect(backend, signal, places_timer,
                         qOverload<>(&QTimer::start));
    }
    QObject::connect(backend, &StudioBackend::lines_changed, places_timer,
                     qOverload<>(&QTimer::start));
    publish_places();
    const auto tell_plugins_of_licence = [backend, plugins]
    {
        const licence_view in_use = backend->licence();
        plugins->set_licence(in_use.status, licence_file_in_use(in_use));
    };
    tell_plugins_of_licence();
    QObject::connect(backend, &StudioBackend::licence_changed, plugins,
                     tell_plugins_of_licence);
    backend_->set_plugin_backend(std::move(host));
}

Rig::~Rig()
{
    if (plugins_ != nullptr)
        plugins_->shut_down();
}

void Rig::install_signed_copies()
{
    const fs::path target = fs::path(root_.path().toStdWString()) / "plugins";
    for (const fs::path& folder : plugin_folders())
    {
        const QJsonObject manifest = manifest_of(folder);
        const std::string id =
            manifest.value(QStringLiteral("id")).toString().toStdString();
        const std::string version =
            manifest.value(QStringLiteral("version")).toString().toStdString();
        const fs::path copy = target / folder.filename();
        fs::create_directories(copy);
        fs::copy(folder, copy,
                 fs::copy_options::recursive |
                     fs::copy_options::overwrite_existing);
        fs::remove(copy / plug::signature_file_name);

        // What the owner's signing step signs: the id, the version and the
        // SHA-512 of the exact bytes of plugin.json.
        const std::string manifest_bytes =
            read_bytes(copy / plug::manifest_file_name);
        std::string claim = R"({ "plugin_id": ")";
        claim += id;
        claim += R"(", "version": ")";
        claim += version;
        claim += R"(", "manifest_sha512": ")";
        claim += plug::to_hex(plug::sha512_of(manifest_bytes));
        claim += R"(" })";
        write_bytes(copy / plug::signature_file_name,
                    signed_text(plug::plugin_purpose, claim));
    }
}

QString Rig::licence_file(const lic::licence& value, const std::string& name,
                          bool tamper)
{
    const auto payload = lic::write_payload(value);
    if (!payload.has_value())
        throw vss_test::failure("the test licence cannot be written");
    std::string text = signed_text(lic::licence_purpose, payload.value());
    if (tamper)
    {
        // A letter of the licensee's name, inside the signed payload.
        const std::size_t at = text.find("UI journeys");
        if (at == std::string::npos)
        {
            // The payload travels encoded: change a character in its middle.
            text[text.size() / 2] = text[text.size() / 2] == 'A' ? 'B' : 'A';
        }
        else
        {
            text[at] = 'X';
        }
    }
    const fs::path path =
        fs::path(root_.path().toStdWString()) / "inbox" / name;
    write_bytes(path, text);
    return QString::fromStdWString(path.wstring());
}

std::optional<plugin_view> Rig::plugin(const QString& id) const
{
    const plugin_snapshot_ptr now = plugins_->snapshot();
    if (!now)
        return std::nullopt;
    for (const plugin_view& each : now->plugins)
    {
        if (each.id == id)
            return each;
    }
    return std::nullopt;
}

QString Rig::describe_plugins() const
{
    QStringList lines;
    const plugin_snapshot_ptr now = plugins_->snapshot();
    if (!now)
        return QStringLiteral("(no snapshot yet)");
    for (const plugin_view& each : now->plugins)
    {
        lines << QStringLiteral("%1: %2 (note %3) %4 %5")
                     .arg(each.id, state_name(each.state))
                     .arg(static_cast<int>(each.note))
                     .arg(each.status_text, each.detail);
    }
    return lines.join(QStringLiteral("; "));
}

QString state_name(plugin_state state)
{
    switch (state)
    {
    case plugin_state::available:
        return QStringLiteral("available");
    case plugin_state::starting:
        return QStringLiteral("starting");
    case plugin_state::off:
        return QStringLiteral("off");
    case plugin_state::needs_decision:
        return QStringLiteral("needs a decision");
    case plugin_state::blocked:
        return QStringLiteral("blocked");
    case plugin_state::needs_isolation:
        return QStringLiteral("needs isolation");
    case plugin_state::not_used:
        return QStringLiteral("not used");
    case plugin_state::needs_licence:
        return QStringLiteral("needs a licence");
    case plugin_state::stopped:
        return QStringLiteral("stopped");
    case plugin_state::needs_newer_studio:
        return QStringLiteral("needs a newer Studio");
    case plugin_state::cannot_be_used:
        return QStringLiteral("cannot be used");
    case plugin_state::not_installed:
        return QStringLiteral("not installed");
    }
    return QStringLiteral("unknown");
}

} // namespace vss::gui::ui::pro
