//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "shell/accessibility.hpp"

#include "advanced/add_fixture_dialog.hpp"
#include "advanced/benchmark_dialog.hpp"
#include "advanced/export_command_dialog.hpp"
#include "advanced/wiring_dialog.hpp"
#include "backend/fake_plugin_backend.hpp"
#include "backend/fake_studio_backend.hpp"
#include "dialogs/connect_ports.hpp"
#include "dialogs/network_endpoint.hpp"
#include "dialogs/share_wizard.hpp"
#include "dialogs/templates_dialog.hpp"
#include "flows/add_port_dialog.hpp"
#include "flows/attach_dialog.hpp"
#include "flows/pair_dialog.hpp"
#include "flows/port_ready_dialog.hpp"
#include "flows/rename_dialog.hpp"
#include "flows/watch_dialog.hpp"
#include "shell/action_registry.hpp"
#include "topology/add_sheet.hpp"
#include "support/about_dialog.hpp"
#include "support/event_log.hpp"
#include "support/help_contents_dialog.hpp"
#include "support/licence_dialog.hpp"
#include "support/plugin_dialogs.hpp"
#include "support/plugin_panel.hpp"
#include "support/plugins_dialog.hpp"
#include "support/settings.hpp"
#include "support/settings_dialog.hpp"
#include "support/setup_check_dialog.hpp"
#include "support/setup_facts.hpp"
#include "support/shortcuts_dialog.hpp"
#include "support/support_bundle_dialog.hpp"
#include "support/support_dialog.hpp"
#include "support/troubleshoot_dialog.hpp"
#include "theme/theme.hpp"
#include "widgets/dialogs.hpp"

#include <vss/core/profile.hpp>
#include <vss/license/license.hpp>

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QAbstractSpinBox>
#include <QAccessible>
#include <QAccessibleInterface>
#include <QApplication>
#include <QComboBox>
#include <QDockWidget>
#include <QDialog>
#include <QDir>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QWidget>

#include <cstdio>
#include <memory>

namespace vss::gui
{
namespace
{

/// A tool button that shows only its icon does not draw its text, so the text
/// cannot be clipped.
bool shows_icon_only(const QAbstractButton* button)
{
    const auto* tool = qobject_cast<const QToolButton*>(button);
    return tool != nullptr && tool->toolButtonStyle() == Qt::ToolButtonIconOnly;
}

QString widget_name(QWidget* widget)
{
    if (!widget->accessibleName().isEmpty())
        return widget->accessibleName();
    if (QAccessibleInterface* interface =
            QAccessible::queryAccessibleInterface(widget))
    {
        const QString name = interface->text(QAccessible::Name);
        if (!name.isEmpty())
            return name;
    }
    if (auto* button = qobject_cast<QAbstractButton*>(widget))
        return button->text();
    // A buddy label is the explicit name for a field.
    for (QLabel* label : widget->findChildren<QLabel*>())
    {
        if (label->buddy() == widget && !label->text().isEmpty())
            return label->text();
    }
    return {};
}

bool focusable(QWidget* widget)
{
    if (!widget->isEnabled() || widget->focusPolicy() == Qt::NoFocus)
        return false;
    return (widget->focusPolicy() &
            (Qt::TabFocus | Qt::StrongFocus | Qt::WheelFocus)) != 0;
}

bool composite_container(QWidget* widget)
{
    return qobject_cast<QAbstractScrollArea*>(widget) != nullptr ||
           qobject_cast<QTabWidget*>(widget) != nullptr ||
           qobject_cast<QTabBar*>(widget) != nullptr;
}

bool inside_scroll_area(QWidget* widget)
{
    for (QWidget* parent = widget->parentWidget(); parent != nullptr;
         parent = parent->parentWidget())
    {
        if (qobject_cast<QScrollArea*>(parent) != nullptr)
            return true;
    }
    return false;
}

QString screenshot_directory()
{
    QString configured = qEnvironmentVariable("VSS_QA_SHOTS");
    if (!configured.isEmpty() && configured != QLatin1String("1"))
        return configured;
    return QDir(QCoreApplication::applicationDirPath())
        .filePath(QStringLiteral("../gui-shots"));
}

class Checker
{
public:
    explicit Checker(QStringList& failures) : failures_(failures) {}

    void use(theme_mode mode)
    {
        mode_ = mode;
        Theme::instance().set_mode(mode);
        QApplication::processEvents();
    }

    void run(QWidget& root, const QString& label)
    {
        root.show();
        // A dialog shown and closed before the check can leave no active
        // window, and then nothing can take focus.
        root.activateWindow();
        QApplication::processEvents();
        const bool dark = mode_ == theme_mode::dark;
        check_tree(root, dark ? label + QStringLiteral(" (dark)") : label);
        if (!qEnvironmentVariable("VSS_QA_SHOTS").isEmpty())
        {
            grab(root, label + (dark ? QStringLiteral("-dark")
                                     : QStringLiteral("-light")));
        }
    }

    void compact(QWidget& root, const QString& label)
    {
        if (qEnvironmentVariable("VSS_QA_SHOTS").isEmpty())
            return;
        const QSize original = root.size();
        root.resize(960, 640);
        QApplication::processEvents();
        grab(root, label + (mode_ == theme_mode::dark
                                ? QStringLiteral("-compact-dark")
                                : QStringLiteral("-compact-light")));
        root.resize(original);
        QApplication::processEvents();
    }

private:
    void fail(const QString& text)
    {
        failures_ << text;
        std::fprintf(stderr, "selftest: FAIL: %s\n", text.toUtf8().constData());
    }

    void grab(QWidget& widget, const QString& name)
    {
        const QString directory = screenshot_directory();
        if (!QDir().mkpath(directory))
        {
            fail(QStringLiteral("cannot create the screenshot directory %1")
                     .arg(directory));
            return;
        }
        const QPixmap image = widget.grab();
        if (!image.save(
                QDir(directory).filePath(name + QStringLiteral(".png"))))
        {
            fail(QStringLiteral("cannot write the screenshot %1").arg(name));
        }
    }

    static const QDockWidget* enclosing_dock(const QWidget* widget)
    {
        for (const QWidget* parent = widget->parentWidget(); parent != nullptr;
             parent = parent->parentWidget())
        {
            if (const auto* dock = qobject_cast<const QDockWidget*>(parent))
                return dock;
        }
        return nullptr;
    }

    void check_tree(QWidget& root, const QString& label)
    {
        QSet<QWidget*> seen;
        const bool can_measure_fonts = !QFontDatabase::families().isEmpty();
        int checked = 0;
        for (QWidget* widget : root.findChildren<QWidget*>())
        {
            if (!widget->isVisible() || !widget->isEnabled())
                continue;
            // A pane that is a tab behind another is not on screen, though Qt
            // calls it visible; it has no size worth measuring.
            if (const auto* dock = enclosing_dock(widget);
                dock != nullptr && dock->visibleRegion().isEmpty())
                continue;
            if (qobject_cast<QScrollBar*>(widget) != nullptr)
                continue;
            if (qobject_cast<QComboBox*>(widget->parentWidget()) != nullptr ||
                qobject_cast<QAbstractSpinBox*>(widget->parentWidget()) !=
                    nullptr)
                continue;
            if (composite_container(widget))
                continue;
            if (!focusable(widget))
                continue;

            const QString name = widget_name(widget);
            if (name.isEmpty())
            {
                fail(QStringLiteral("%1: focusable %2 has no accessible name")
                         .arg(label, widget->metaObject()->className()));
            }

            if (auto* button = qobject_cast<QAbstractButton*>(widget))
            {
                if (button->width() < 24 || button->height() < 24)
                {
                    fail(QStringLiteral(
                             "%1: button \"%2\" is %3x%4, below 24x24")
                             .arg(label, name)
                             .arg(button->width())
                             .arg(button->height()));
                }
            }

            if (inside_scroll_area(widget))
            {
                ++checked;
                continue;
            }

            if (auto* label_widget = qobject_cast<QLabel*>(widget);
                can_measure_fonts && label_widget != nullptr &&
                !label_widget->wordWrap() &&
                label_widget->textFormat() == Qt::PlainText &&
                !label_widget->text().isEmpty() &&
                label_widget->sizeHint().width() >
                    label_widget->contentsRect().width() + 2)
            {
                fail(QStringLiteral("%1: label \"%2\" is clipped (%3 > %4)")
                         .arg(label, label_widget->text())
                         .arg(label_widget->sizeHint().width())
                         .arg(label_widget->contentsRect().width()));
            }
            if (auto* button = qobject_cast<QAbstractButton*>(widget);
                can_measure_fonts && button != nullptr &&
                !button->text().isEmpty() &&
                !shows_icon_only(button) &&
                button->fontMetrics().horizontalAdvance(button->text()) >
                    button->contentsRect().width() - 4)
            {
                fail(QStringLiteral("%1: button text \"%2\" is clipped")
                         .arg(label, button->text()));
            }

            widget->setFocus(Qt::TabFocusReason);
            QApplication::processEvents();
            if (QApplication::focusWidget() != widget)
            {
                fail(QStringLiteral("%1: %2 cannot take keyboard focus")
                         .arg(label, widget->metaObject()->className()));
            }
            seen.insert(widget);
            ++checked;
        }
        if (checked == 0)
            fail(QStringLiteral("%1: no focusable controls were found")
                     .arg(label));
    }

    QStringList& failures_;
    theme_mode mode_ = theme_mode::light;
};

/// A running plugin that holds `bundle.section` and adds two sections to a
/// support bundle, one of them sensitive and with settings of each kind the
/// form draws.
plugin_view bundle_plugin()
{
    plugin_view plugin;
    plugin.id = QStringLiteral("com.virtualserialstudio.diagnostics");
    plugin.name = QStringLiteral("Diagnostics and replay");
    plugin.state = plugin_state::available;
    plugin.bundle_granted = true;
    plugin_bundle_section_view traffic;
    traffic.id = QStringLiteral("traffic");
    traffic.title = QStringLiteral("Recorded traffic");
    plugin_setting_view ports;
    ports.id = QStringLiteral("ports");
    ports.label = QStringLiteral("Ports and links to include");
    ports.type = plugin_setting_type::place;
    plugin_setting_view count;
    count.id = QStringLiteral("count");
    count.label = QStringLiteral("Most frames");
    count.type = plugin_setting_type::integer;
    count.default_number = 100;
    count.unit = QStringLiteral("frames");
    plugin_setting_view all;
    all.id = QStringLiteral("all");
    all.label = QStringLiteral("Include everything");
    all.type = plugin_setting_type::boolean;
    plugin_setting_view ranges;
    ranges.id = QStringLiteral("ranges");
    ranges.label = QStringLiteral("Time ranges to blank");
    ranges.help = QStringLiteral("Place, then @, then start and end.");
    ranges.type = plugin_setting_type::text;
    traffic.settings = {ports, count, all, ranges};
    plugin_bundle_section_view notes;
    notes.id = QStringLiteral("notes");
    notes.title = QStringLiteral("Your notes");
    notes.sensitive = false;
    plugin.bundle_sections = {traffic, notes};
    return plugin;
}

void configure_fake(FakeStudioBackend& backend)
{
    setup_facts facts;
    facts.platform = QStringLiteral("windows");
    facts.com0com_found = true;
    facts.com0com_pairs = 2;
    backend.set_facts(facts);
    backend.set_free_pairs(2);

    device_view device;
    device.path = QStringLiteral("COM3");
    device.description = QStringLiteral("Serial device");
    backend.set_devices({device});
}

/// A licence that ends in ten days, so the Licence page shows its note, its
/// features and the list of other licences.
licence_view sample_licence(const char* now = "2026-11-21T00:00:00Z")
{
    namespace lic = vss::license;
    lic::licence value;
    value.licence_id = "VSS-SAMPLE-000001";
    value.licensee_name = "Example Lab";
    value.starts_at = *lic::parse_time("2026-01-01T00:00:00Z");
    value.issued_at = value.starts_at;
    value.expires_at = *lic::parse_time("2026-12-01T00:00:00Z");
    value.seats = 3;
    value.features = {"plugins.official", "support"};
    value.machines = {"LAB-*"};
    lic::context where;
    where.now = *lic::parse_time(now);
    where.computer_name = "LAB-RIG-07";

    licence_view view;
    view.status = lic::evaluate(value, nullptr, where);
    view.computer_name = QStringLiteral("LAB-RIG-07");
    licence_file_view in_use;
    in_use.status = view.status;
    in_use.file_name = QStringLiteral("VSS-SAMPLE-000001.vsslic");
    in_use.in_use = true;
    view.files.push_back(in_use);
    licence_file_view other = in_use;
    other.file_name = QStringLiteral("VSS-SAMPLE-000002.vsslic");
    other.in_use = false;
    other.machine_wide = true;
    view.files.push_back(other);
    return view;
}

} // namespace

QStringList run_accessibility_checks(ActionRegistry& registry,
                                     QWidget* main_window)
{
    VSS_PROFILE_ZONE("gui.shell.accessibility.check");
    QStringList failures;
    // Every failure from every check is appended to one list for the caller.
    Checker checker(failures);

    // Every window is walked once in the light theme and once in the dark
    // one.  Switching the theme restyles every live widget, which is by far
    // the slowest step of the walk, so it happens twice in all and not twice
    // for each window.  Each pass builds its own fake backend because some
    // of the dialogs change it.
    for (const theme_mode mode : {theme_mode::light, theme_mode::dark})
    {
        checker.use(mode);
        // The real main window is checked when one was given; the dialogs below
        // are always built against a fake backend.
        if (main_window != nullptr)
        {
            checker.run(*main_window, QStringLiteral("main-window"));
            checker.compact(*main_window, QStringLiteral("main-window"));
        }

        // No real driver or hub is touched. The fake gets two virtual ports to
        // link and a mock port to act as a fixture.
        // Each fake backend is large, so they live on the heap and not all in
        // this function's stack frame.
        const auto backend_owner = std::make_unique<FakeStudioBackend>();
        FakeStudioBackend& backend = *backend_owner;
        configure_fake(backend);
        const auto alpha = backend.create_virtual_port(
            QStringLiteral("alpha"), vss::virtual_port_kind::pty, true);
        const auto beta = backend.create_virtual_port(
            QStringLiteral("beta"), vss::virtual_port_kind::pty, true);
        const auto fixture = backend.create_mock_port(
            QStringLiteral("fixture"), {}, QStringLiteral("scripted"));
        // Without these ports most dialogs cannot be built, so report it and
        // stop.
        if (!alpha || !beta || !fixture)
        {
            failures << QStringLiteral(
                "the accessibility fixture could not be built");
            return failures;
        }

        {
            // One dialog per block so each is destroyed before the next is
            // built. Each is only shown, never run modally, so this cannot
            // block.
            AddPortDialog dialog(backend, true);
            checker.run(dialog, QStringLiteral("add-port"));
        }
        {
            PortReadyDialog dialog(backend, *alpha, QStringLiteral("auto"),
                                   true);
            checker.run(dialog, QStringLiteral("port-ready"));
        }
        {
            PairDialog dialog(backend, true);
            checker.run(dialog, QStringLiteral("pair"));
        }
        {
            AttachDialog dialog(backend, true);
            checker.run(dialog, QStringLiteral("attach"));
        }
        {
            WatchDialog dialog(backend, *alpha);
            checker.run(dialog, QStringLiteral("watch"));
        }
        {
            RenameDialog dialog(backend, *alpha);
            checker.run(dialog, QStringLiteral("rename"));
        }
        {
            ConnectPortsDialog dialog(backend, *alpha, true);
            checker.run(dialog, QStringLiteral("connect-ports"));
        }
        {
            // Walk the wizard page by page, stopping if a step is refused.
            ShareWizard dialog(backend, true);
            checker.run(dialog, QStringLiteral("share-step1"));
            if (dialog.next())
            {
                checker.run(dialog, QStringLiteral("share-step2"));
                if (dialog.share())
                    checker.run(dialog, QStringLiteral("share-step3"));
            }
        }
        {
            NetworkEndpointDialog dialog(backend, true, *alpha);
            checker.run(dialog, QStringLiteral("network-endpoint"));
        }
        {
            TemplatesDialog dialog(backend);
            checker.run(dialog, QStringLiteral("templates"));
        }
        {
            AddFixtureDialog dialog(backend, *alpha);
            checker.run(dialog, QStringLiteral("add-fixture"));
        }
        {
            WiringDialog dialog(backend, *fixture);
            checker.run(dialog, QStringLiteral("wiring"));
        }
        {
            BenchmarkDialog dialog(backend);
            checker.run(dialog, QStringLiteral("benchmark"));
        }
        {
            ExportCommandDialog dialog(backend, QStringLiteral("setup.json"));
            checker.run(dialog, QStringLiteral("export-command"));
        }
        {
            // Dialogs from the support area follow: setup, troubleshooting, the
            // event log, settings, about, shortcuts and help.
            support::SetupCheckDialog dialog(backend);
            checker.run(dialog, QStringLiteral("setup-check"));
        }
        {
            support::TroubleshootDialog dialog(backend, *alpha);
            checker.run(dialog, QStringLiteral("troubleshoot"));
        }
        {
            // The support bundle, with no licence and with one that names
            // computers, so that every row of the checklist is walked.
            support::EventLog log;
            support::SupportBundleDialog dialog(backend, log);
            checker.run(dialog, QStringLiteral("support-bundle"));
        }
        {
            const auto licensed_owner = std::make_unique<FakeStudioBackend>();
            FakeStudioBackend& licensed = *licensed_owner;
            configure_fake(licensed);
            licensed.set_licence(sample_licence());
            support::EventLog log;
            support::SupportBundleDialog dialog(licensed, log);
            checker.run(dialog, QStringLiteral("support-bundle-licence"));
        }
        {
            // The support bundle with the sections of a plugin: one row waits
            // for its plugin, with its settings and Cancel, and one has
            // failed and says why.
            const auto owner = std::make_unique<FakeStudioBackend>();
            FakeStudioBackend& with_plugin = *owner;
            configure_fake(with_plugin);
            capabilities caps = with_plugin.caps();
            caps.plugins = true;
            with_plugin.set_capabilities(caps);
            with_plugin.fake_plugins().set_plugins({bundle_plugin()});
            with_plugin.fake_plugins().set_place_names(
                {QStringLiteral("COM3"), QStringLiteral("COM4")});
            with_plugin.fake_plugins().flush();
            support::EventLog log;
            support::SupportBundleDialog dialog(with_plugin, log);
            const QString plugin_id =
                QStringLiteral("com.virtualserialstudio.diagnostics");
            dialog.plugin_check(plugin_id, QStringLiteral("traffic"))
                ->setChecked(true);
            dialog.plugin_check(plugin_id, QStringLiteral("notes"))
                ->setChecked(true);
            with_plugin.fake_plugins().report_bundle_progress(
                with_plugin.fake_plugins().bundle_requests().front().number, 3,
                10);
            with_plugin.fake_plugins().fail_bundle(
                with_plugin.fake_plugins().bundle_requests().back().number,
                plugin_bundle_problem::no_answer);
            with_plugin.fake_plugins().flush();
            checker.run(dialog, QStringLiteral("support-bundle-plugin"));
        }
        {
            // A plugin's panel, with a control of every kind, two groups, a
            // list, a note and an action of each role; then the same panel
            // with its plugin stopped, and with no view yet.
            const auto owner = std::make_unique<FakeStudioBackend>();
            FakeStudioBackend& with_panel = *owner;
            configure_fake(with_panel);
            capabilities caps = with_panel.caps();
            caps.plugins = true;
            with_panel.set_capabilities(caps);
            FakePluginBackend& plugins = with_panel.fake_plugins();
            plugins.set_plugins({fake_recorder_plugin()});
            plugins.set_place_names({QStringLiteral("COM20"),
                                     QStringLiteral("COM21"),
                                     QStringLiteral("COM22")});
            const QString plugin_id =
                QStringLiteral("com.virtualserialstudio.recorder");
            const QString panel_id = QStringLiteral("recorder");
            plugins.flush();
            plugins.set_panel_view(plugin_id, panel_id, fake_recorder_view());
            plugins.flush();
            {
                support::PluginPanel panel(plugins, plugin_id, panel_id);
                panel.resize(560, 760);
                checker.run(panel, QStringLiteral("plugin-panel"));
            }
            {
                // Recording: a progress bar, a status and actions that are off.
                plugin_panel_view recording = fake_recorder_view();
                recording.activity = plugin_panel_activity::recording;
                recording.has_progress = true;
                recording.progress = 0.4;
                recording.status = QStringLiteral("Recording 00:12");
                recording.actions.front().enabled = false;
                plugins.set_panel_view(plugin_id, panel_id, recording);
                plugins.flush();
                support::PluginPanel panel(plugins, plugin_id, panel_id);
                panel.resize(560, 760);
                checker.run(panel, QStringLiteral("plugin-panel-recording"));
            }
            plugins.change(plugin_id, [](plugin_view& plugin)
                           { plugin.state = plugin_state::stopped; });
            plugins.flush();
            {
                support::PluginPanel panel(plugins, plugin_id, panel_id);
                panel.resize(560, 760);
                checker.run(panel, QStringLiteral("plugin-panel-off"));
            }
            // Its page in Plugins, with "Open Recorder" and the instances.
            plugins.change(plugin_id,
                           [](plugin_view& plugin)
                           { plugin.state = plugin_state::available; });
            plugins.add_panel_instance(plugin_id, QStringLiteral("recording"));
            plugins.flush();
            {
                support::PluginsDialog dialog(plugins);
                dialog.select(plugin_id);
                checker.run(dialog, QStringLiteral("plugins-with-panel"));
            }
            {
                // The question of an instance that asks for a file and for
                // several ports.
                plugin_view plugin = fake_recorder_plugin();
                plugin_addition point;
                point.type_name = QStringLiteral("Player");
                point.type_id = QStringLiteral("player");
                plugin_parameter_ask file;
                file.id = QStringLiteral("recording");
                file.label = QStringLiteral("Recording to play");
                file.has_typed = true;
                file.typed.id = file.id;
                file.typed.label = file.label;
                file.typed.type = plugin_setting_type::path;
                plugin_parameter_ask many;
                many.id = QStringLiteral("places");
                many.label = QStringLiteral("Play into");
                many.place_name = true;
                many.multiple = true;
                point.asks = {file, many};
                support::PluginInstanceDialog dialog(
                    plugin, point,
                    {QStringLiteral("COM20"), QStringLiteral("COM21")});
                checker.run(dialog, QStringLiteral("plugin-instance-path"));
            }
            {
                // The Add sheet of a fixture type that plays a recording:
                // the port is the slot's, and the sheet asks for the rest.
                plugin_fixture_choice choice;
                choice.plugin_id = plugin_id;
                choice.plugin_name = QStringLiteral("Diagnostics and replay");
                choice.type_id = QStringLiteral("replay");
                choice.type_name = QStringLiteral("Recorded device");
                choice.place_setting = QStringLiteral("port");
                choice.provided_by =
                    QStringLiteral("Provided by the plugin Diagnostics and "
                                   "replay (official).");
                plugin_fixture_setting file;
                file.required = true;
                file.setting.id = QStringLiteral("recording");
                file.setting.label = QStringLiteral("Recording to play");
                file.setting.type = plugin_setting_type::path;
                plugin_fixture_setting timing;
                timing.setting.id = QStringLiteral("timing");
                timing.setting.label = QStringLiteral("Timing");
                timing.setting.type = plugin_setting_type::choice;
                timing.setting.choices = {{QStringLiteral("recorded"),
                                         QStringLiteral("As recorded")},
                                        {QStringLiteral("fast"),
                                         QStringLiteral("As fast as possible")}};
                timing.setting.default_text = QStringLiteral("recorded");
                plugin_fixture_setting speed;
                speed.setting.id = QStringLiteral("speed");
                speed.setting.label = QStringLiteral("Speed");
                speed.setting.type = plugin_setting_type::number;
                speed.setting.default_number = 1;
                // A file the plugin can do without: marked "(optional)" and
                // empty, with its own Browse button.
                plugin_fixture_setting scenario;
                scenario.setting.id = QStringLiteral("scenario");
                scenario.setting.label = QStringLiteral("Scenario file");
                scenario.setting.type = plugin_setting_type::path;
                scenario.setting.optional = true;
                choice.settings = {file, timing, scenario, speed};
                topology::AddSheet sheet(canvas_item::fixture,
                                         with_panel.ports());
                sheet.set_plugin_fixture_choices({choice});
                sheet.set_plugin_fixture_placed(plugin_id,
                                                QStringLiteral("replay"));
                checker.run(sheet, QStringLiteral("add-sheet-plugin-fixture"));
            }
        }
        {
            // The Support page in its three variants.
            support::SupportDialog dialog(backend);
            checker.run(dialog, QStringLiteral("support-community"));
        }
        {
            const auto licensed_owner = std::make_unique<FakeStudioBackend>();
            FakeStudioBackend& licensed = *licensed_owner;
            licensed.set_licence(sample_licence());
            support::SupportDialog dialog(licensed);
            checker.run(dialog, QStringLiteral("support-included"));
        }
        {
            const auto ended_owner = std::make_unique<FakeStudioBackend>();
            FakeStudioBackend& ended = *ended_owner;
            ended.set_licence(sample_licence("2027-01-05T00:00:00Z"));
            support::SupportDialog dialog(ended);
            checker.run(dialog, QStringLiteral("support-ended"));
        }
        {
            support::SettingsDialog dialog(backend,
                                           support::load_ui_settings());
            checker.run(dialog, QStringLiteral("settings"));
        }
        {
            support::AboutDialog dialog(backend);
            checker.run(dialog, QStringLiteral("about"));
        }
        {
            support::ShortcutsDialog dialog(shortcut_entries(registry));
            checker.run(dialog, QStringLiteral("shortcuts"));
        }
        {
            support::HelpContentsDialog dialog;
            checker.run(dialog, QStringLiteral("help-contents"));
        }
        {
            // The Licence page, with a licence so that every part shows.
            const auto licensed_owner = std::make_unique<FakeStudioBackend>();
            FakeStudioBackend& licensed = *licensed_owner;
            capabilities caps;
            caps.licences = true;
            licensed.set_capabilities(caps);
            licensed.set_licence(sample_licence());
            support::LicenceDialog dialog(licensed);
            checker.run(dialog, QStringLiteral("licence"));
        }
        {
            support::RenewDialog dialog(QStringLiteral("VSS-SAMPLE-000001"));
            checker.run(dialog, QStringLiteral("licence-renew"));
        }
        {
            // The generic confirm and error dialogs are checked with sample
            // text.
            ConfirmDialog dialog(
                QStringLiteral("Remove port"), QStringLiteral("Remove alpha?"),
                QStringLiteral("Remove"), QStringLiteral("Cancel"), true);
            checker.run(dialog, QStringLiteral("confirm"));
        }
        {
            ErrorDialog dialog(QStringLiteral("Could not open COM3"),
                               QStringLiteral("The device is in use."),
                               QStringLiteral("access denied"));
            checker.run(dialog, QStringLiteral("error"));
        }
    }
    Theme::instance().set_mode(theme_mode::light);
    QApplication::processEvents();
    return failures;
}

} // namespace vss::gui
