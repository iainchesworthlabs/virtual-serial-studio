//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The rig of the `pro:` journeys: a real studio, the engine backend over it
// and the real plugin host, as the program wires them, on plugins built from
// the Pro sources. Everything that says who may sign is a test key:
//
// - the official key list names the published RFC 8032 test key
//   (`vss_license_test_keys`) for the purpose `plugin`, through the plugin
//   host's `change_context_for_tests`;
// - each plugin is copied from `VSS_UI_PRO_PLUGINS` and signed here with that
//   key, so the host treats it as official;
// - the licence store trusts only that key, and the licences are signed here.
//
// The plugins must be built with VSSPRO_TRUST_TEST_KEYS=ON, so that their own
// licence gate accepts a licence signed with the test key. Nothing here is
// built into a program that ships: the option VSS_UI_PRO_JOURNEYS adds it to
// the UI test program only, and a packaging build refuses the option.
//

#pragma once

#include "backend/engine_studio_backend.hpp"
#include "backend/plugin_view.hpp"
#include "backend/service_plugin_backend.hpp"

#include <vss/studio/studio.hpp>
#include <vss/license/license.hpp>

#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vss::gui::ui::pro
{

/// The folder of Pro plugins the journeys run, from `VSS_UI_PRO_PLUGINS`, or
/// nothing when the variable is unset. Each subfolder is one packaged plugin
/// (`plugin.json` and the files it lists), as tools/package_plugin.py makes
/// it with --allow-test-keys.
std::optional<std::filesystem::path> plugins_folder();

/// Skips the journey, with the reason, when `VSS_UI_PRO_PLUGINS` is unset.
void skip_without_plugins();

/// The id of each plugin in the folder, from its `plugin.json`, sorted.
QStringList plugin_ids();

/// A licence for the Pro edition, signed with the test key, that started a
/// day ago and ends in a year. `features` defaults to every official plugin.
vss::license::licence full_licence(std::string id = "VSS-TEST-000001");
/// The same, for one plugin only.
vss::license::licence single_plugin_licence(const QString& plugin_id);

class Rig
{
public:
    Rig();
    ~Rig();
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    StudioBackend& backend() { return *backend_; }
    ServicePluginBackend& plugins() { return *plugins_; }

    /// Writes `value` as a signed licence file in the rig's inbox and returns
    /// its path, for an import. With `tamper`, one byte of the payload is
    /// changed after signing.
    QString licence_file(const vss::license::licence& value,
                         const std::string& name, bool tamper = false);

    /// The plugin with this id as the host shows it now, or nothing.
    std::optional<plugin_view> plugin(const QString& id) const;
    /// "<id>: <state> (<note>) <status text>" for each plugin, for a failure
    /// message.
    QString describe_plugins() const;

private:
    void install_signed_copies();

    QTemporaryDir root_;
    std::unique_ptr<vss::studio> studio_;
    std::unique_ptr<EngineStudioBackend> backend_;
    ServicePluginBackend* plugins_ = nullptr;
};

/// The words a state is shown with in a failure message.
QString state_name(plugin_state state);

} // namespace vss::gui::ui::pro
