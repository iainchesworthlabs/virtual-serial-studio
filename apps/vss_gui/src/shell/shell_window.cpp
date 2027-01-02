//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "shell/shell_window.hpp"
#include "shell/accessibility.hpp"

#include "advanced/add_fixture_dialog.hpp"
#include "advanced/benchmark_dialog.hpp"
#include "advanced/event_log.hpp"
#include "advanced/export_command_dialog.hpp"
#include "advanced/json_editor.hpp"
#include "advanced/owner_bar.hpp"
#include "advanced/plot_panel.hpp"
#include "advanced/wiring_dialog.hpp"
#include "backend/place_name.hpp"
#include "backend/plugin_backend.hpp"
#include "backend/plugin_places.hpp"
#include "backend/share_edit.hpp"
#include "dialogs/common.hpp"
#include "dialogs/connect_ports.hpp"
#include "dialogs/network_endpoint.hpp"
#include "dialogs/recent_files.hpp"
#include "dialogs/share_wizard.hpp"
#include "dialogs/templates_dialog.hpp"
#include "flows/add_port_dialog.hpp"
#include "flows/attach_dialog.hpp"
#include "flows/com_number_dialog.hpp"
#include "flows/common.hpp"
#include "flows/decode_dialog.hpp"
#include "flows/pair_dialog.hpp"
#include "flows/port_ready_dialog.hpp"
#include "flows/release_port_dialog.hpp"
#include "flows/rename_dialog.hpp"
#include "flows/script_dialog.hpp"
#include "flows/watch_dialog.hpp"
#include "panes/capture_window.hpp"
#include "panes/fixture_behaviour.hpp"
#include "panes/inspector_panel.hpp"
#include "panes/monitor_model.hpp"
#include "panes/monitor_panel.hpp"
#include "panes/ports_panel.hpp"
#include "panes/send_panel.hpp"
#include "rendering/render_state.hpp"
#include "shell/canvas_controller.hpp"
#include "shell/command_palette.hpp"
#include "shell/dock_panes.hpp"
#include "shell/format.hpp"
#include "shell/launcher.hpp"
#include "shell/licence_notice.hpp"
#include "shell/plugin_notice.hpp"
#include "shell/port_warnings.hpp"
#include "shell/setup_group.hpp"
#include "shell/status_bar.hpp"
#include "shell/studio_tray.hpp"
#include "shell/tab_row_button.hpp"
#include "shell/undo_steps.hpp"
#include "shell/update_notice.hpp"
#include "simple/job_grid.hpp"
#include "simple/simple_page.hpp"
#include "support/about_dialog.hpp"
#include "support/build_info.hpp"
#include "support/debug_access.hpp"
#include "support/debug_access_panel.hpp"
#include "support/decoded_dialog.hpp"
#include "support/driver_setup_dialog.hpp"
#include "support/help_contents_dialog.hpp"
#include "support/licence_dialog.hpp"
#include "support/plugin_panel.hpp"
#include "support/plugin_parts.hpp"
#include "support/plugin_prompts.hpp"
#include "support/plugin_text.hpp"
#include "support/plugins_dialog.hpp"
#include "support/remote_dialog.hpp"
#include "support/running_setup.hpp"
#include "support/settings.hpp"
#include "support/settings_dialog.hpp"
#include "support/setup_check_dialog.hpp"
#include "support/setup_facts.hpp"
#include "support/shortcuts_dialog.hpp"
#include "support/sign_in_start.hpp"
#include "support/support_bundle_dialog.hpp"
#include "support/support_dialog.hpp"
#include "support/troubleshoot_dialog.hpp"
#include "support/update_dialog.hpp"
#include "support/update_text.hpp"
#include "theme/icon_provider.hpp"
#include "theme/theme.hpp"
#include "topology/links_list.hpp"
#include "topology/toolbox.hpp"
#include "topology/topology_text.hpp"
#include "topology/topology_view.hpp"
#include "updates/update_service.hpp"
#include "widgets/chips.hpp"
#include "widgets/controls.hpp"
#include "widgets/dialogs.hpp"
#include "widgets/notes.hpp"
#include "widgets/surfaces.hpp"

#include <memory>
#include <vss/config/document.hpp>
#include <vss/studio/studio.hpp>

#include <vss/core/profile.hpp>

#include <QJsonArray>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QIcon>
#include <QImage>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStringList>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <optional>
#include <utility>

namespace vss::gui
{

// The Monitor model's own defaults and the Settings defaults are one number.
static_assert(MonitorModel::kDefaultMaxRows == support::kMonitorRowsDefault);
static_assert(MonitorModel::kDefaultMaxRetainedBytes ==
              qint64{support::kMonitorPayloadMbDefault} * 1024 * 1024);
using namespace support;

namespace
{

constexpr const char* kRecentFiles = "ui/recentFiles";
/// The decoders that "Decode as..." started, the last one first, and how many
/// of them are kept.
constexpr const char* kDecodersUsed = "ui/decodersUsed";
constexpr qsizetype kDecodersKept = 4;

/// Whether two setups are the same: the same name, description and ports in
/// the same order, and the same links in any order.  The engine writes links
/// in the order of their ids, and a link that was put back has a new one.
bool same_setup(const vss::config::document& left,
                const vss::config::document& right)
{
    if (left.name != right.name || left.description != right.description ||
        left.ports != right.ports || left.links.size() != right.links.size())
        return false;
    std::vector<bool> used(right.links.size(), false);
    for (const auto& link : left.links)
    {
        bool found = false;
        for (std::size_t index = 0; index < right.links.size() && !found;
             ++index)
        {
            if (!used[index] && right.links[index] == link)
            {
                used[index] = true;
                found = true;
            }
        }
        if (!found)
            return false;
    }
    return true;
}

/// The ids of ports or links, in order.
template <typename Views>
std::vector<std::uint64_t> sorted_ids(const Views& views)
{
    std::vector<std::uint64_t> ids;
    ids.reserve(views.size());
    for (const auto& view : views)
        ids.push_back(static_cast<std::uint64_t>(view.id));
    std::sort(ids.begin(), ids.end());
    return ids;
}

/// The theme saved by the View menu or the Settings dialog.
theme_mode saved_theme_mode()
{
    const QString theme =
        QSettings()
            .value(QStringLiteral("ui/theme"), QStringLiteral("system"))
            .toString();
    if (theme == QLatin1String("light"))
        return theme_mode::light;
    if (theme == QLatin1String("dark"))
        return theme_mode::dark;
    return theme_mode::system;
}

/// The density saved by the View menu or the Settings dialog.
density_mode saved_density_mode()
{
    const QString density =
        QSettings()
            .value(QStringLiteral("ui/density"), QStringLiteral("comfortable"))
            .toString();
    return density == QLatin1String("compact") ? density_mode::compact
                                               : density_mode::comfortable;
}

QString document_name(const QString& path)
{
    return path.isEmpty() ? QObject::tr("untitled")
                          : QFileInfo(path).fileName();
}

} // namespace

ShellWindow::ShellWindow(StudioBackend& backend, QWidget* parent)
    : QMainWindow(parent), backend_(backend)
{
    Theme::instance().initialise();
    // The saved look is applied before any widget of the window exists. Applied
    // afterwards, the theme and then the density would each restyle every
    // widget of the finished window, the costliest part of a start.
    Theme::instance().set_appearance(saved_theme_mode(), saved_density_mode());
    setObjectName(QStringLiteral("ShellWindow"));
    setMinimumSize(Theme::instance().size(QStringLiteral("layout.windowMin")));
    resize(Theme::instance().size(QStringLiteral("layout.windowDefault")));
    setDockOptions(QMainWindow::AllowTabbedDocks | QMainWindow::AnimatedDocks);
    setTabPosition(Qt::RightDockWidgetArea, QTabWidget::North);
    backend_.set_refresh_interval(load_ui_settings().refresh_ms);

    build_actions();
    build_menus();
    build_toolbar();
    build_central();
    build_docks();
    build_status();
    // The bar and the pages redraw on the same changes: one readiness answer
    // between them, so the system is probed once and not once for each.
    launcher_->share_setup(status_->setup_cache());
    simple_page_->jobs()->share_setup(status_->setup_cache());
    connect_backend();
    connect_plugins();

    apply_theme_setting();
    apply_density_setting();
    // The density can change from the Settings dialog too; keep the menu ticks
    // in step with the theme, whoever changed it.
    connect(&Theme::instance(), &Theme::theme_changed, this,
            [this] { sync_density_actions(); });
    apply_menu_palette();

    registry_.set_level(level_.level());
    {
        const QSignalBlocker blocker(advanced_action_);
        advanced_action_->setChecked(level_.advanced());
    }
    status_->set_advanced(level_.advanced());

    restore_layout();
    apply_compact();
    update_content();
    update_actions();
    update_owner_bar();
    update_title();
    last_signature_ = document_signature();

    connect(&level_, &LevelService::changed, this,
            &ShellWindow::on_level_changed);
    connect(&selection_, &SelectionService::port_changed, this,
            [this](vss::endpoint_id)
            {
                sync_selection();
                update_actions();
                update_owner_bar();
            });
    connect(&selection_, &SelectionService::link_changed, this,
            [this](vss::link_id)
            {
                sync_selection();
                update_actions();
                update_owner_bar();
            });
    connect(&Theme::instance(), &Theme::theme_changed, this,
            [this]
            {
                launcher_->refresh();
                apply_menu_palette();
                update();
            });
}

ShellWindow::~ShellWindow()
{
    // Child docks emit visibilityChanged while QObject tears the window down.
    // Their lambdas use members that C++ destroys before the QObject base, so
    // sever every child-to-this connection first.
    const auto children = findChildren<QObject*>();
    for (QObject* child : children)
        QObject::disconnect(child, nullptr, this, nullptr);
    QObject::disconnect(&Theme::instance(), nullptr, this, nullptr);
    if (recreate_thread_ != nullptr)
    {
        recreate_thread_->wait();
        recreate_thread_ = nullptr;
    }
    monitor_action_ = nullptr;
    advanced_action_ = nullptr;
}

void ShellWindow::build_actions()
{
    const auto add =
        [this](const QString& id, const QString& text, const QString& keywords,
               const QString& icon, const QKeySequence& shortcut,
               action_level level, std::function<void()> handler,
               bool checkable = false, std::function<bool()> enabled = {},
               bool palette = true)
    {
        registry_.add({id, text, keywords, icon, shortcut, level, checkable,
                       std::move(handler), std::move(enabled), palette});
    };
    // File
    add(QStringLiteral("file.new"), tr("New"), tr("new document setup"),
        QStringLiteral("new-file"), QKeySequence::New, action_level::simple,
        [this] { new_document(); });
    add(QStringLiteral("file.open"), tr("Open"), tr("open file setup"),
        QStringLiteral("open"), QKeySequence::Open, action_level::simple,
        [this] { open_document(); });
    add(QStringLiteral("file.recent"), tr("Open recent"), tr("recent file"), {},
        {}, action_level::simple,
        [this]
        {
            const QStringList recent =
                QSettings().value(QLatin1String(kRecentFiles)).toStringList();
            if (!recent.isEmpty())
                open_path(recent.first());
        });
    add(QStringLiteral("file.openCapture"), tr("Open capture..."),
        tr("open capture recording traffic log monitor"), {}, {},
        action_level::advanced, [this] { open_capture(); });
    add(QStringLiteral("file.templates"), tr("Setups and templates"),
        tr("template setup"), {}, {}, action_level::simple,
        [this] { open_templates(); });
    add(QStringLiteral("file.save"), tr("Save"), tr("save file setup"),
        QStringLiteral("save"), QKeySequence::Save, action_level::simple,
        [this] { save_document(); });
    add(QStringLiteral("file.saveAs"), tr("Save as"), tr("save as file"), {},
        QKeySequence::SaveAs, action_level::simple,
        [this] { save_document_as(); });
    add(QStringLiteral("file.exportCommand"), tr("Export as command"),
        tr("cli command"), {}, {}, action_level::advanced,
        [this] { open_export_command(); });
    add(QStringLiteral("file.bundle"), tr("Support bundle"), tr("support zip"),
        QStringLiteral("export"), {}, action_level::simple,
        [this] { open_bundle(); });
    add(QStringLiteral("file.quit"), tr("Quit"), tr("exit"), {},
        QKeySequence::Quit, action_level::simple,
        [this]
        {
            if (background_)
                quit_studio();
            else
                close();
        });

    // Edit
    // The engine cannot restore a snapshot exactly: a restored port gets a new
    // identity and, for a pseudo terminal, a new path.  Undo and Redo therefore
    // reverse only changes that have an exact inverse (connecting and removing
    // a link, changing an owner); see design-deviations.md.
    add(
        QStringLiteral("edit.undo"), tr("Undo"), tr("undo stack restore"), {},
        QKeySequence::Undo, action_level::simple, [this] { undo_last(); },
        false, [this] { return backend_.caps().undo && undo_.can_undo(); });
    add(
        QStringLiteral("edit.redo"), tr("Redo"), tr("redo stack restore"), {},
        QKeySequence::Redo, action_level::simple, [this] { redo_last(); },
        false, [this] { return backend_.caps().undo && undo_.can_redo(); });
    add(
        QStringLiteral("edit.remove"), tr("Remove selected"),
        tr("delete remove"), QStringLiteral("remove"),
        QKeySequence(Qt::Key_Delete), action_level::simple,
        [this] { remove_selection(); }, false,
        [this] { return selection_.port() != 0 || selection_.link() != 0; });

    // Ports
    add(QStringLiteral("ports.add"), tr("Add port"), tr("new virtual create"),
        QStringLiteral("add"), QKeySequence(QStringLiteral("Ctrl+Shift+N")),
        action_level::simple, [this] { show_add_port(); });
    add(QStringLiteral("ports.virtual"), tr("Virtual port"),
        tr("new virtual create"), {}, {}, action_level::simple,
        [this] { show_add_port(); });
    add(QStringLiteral("ports.pair"), tr("Linked pair"),
        tr("pair two null modem"), QStringLiteral("connect"), {},
        action_level::simple, [this] { show_pair(); });
    add(QStringLiteral("ports.attach"), tr("Attach real device"),
        tr("serial device"), QStringLiteral("device"), {}, action_level::simple,
        [this] { show_attach_device(); });
    add(
        QStringLiteral("ports.network"), tr("Network endpoint"),
        tr("tcp udp rfc2217"), {}, {}, action_level::advanced,
        [this] { open_network_endpoint(); }, false,
        [this] { return backend_.caps().bridge; });
    add(QStringLiteral("ports.mock"), tr("Mock fixture"),
        tr("fixture mock script"), QStringLiteral("fixture"), {},
        action_level::advanced, [this] { open_add_fixture(); });
    add(
        QStringLiteral("ports.copyName"), tr("Copy port name"),
        tr("clipboard path"), QStringLiteral("copy"),
        QKeySequence(QStringLiteral("Ctrl+Shift+C")), action_level::simple,
        [this] { copy_selected_port(); }, false,
        [this] { return selection_.port() != 0; });
    add(
        QStringLiteral("ports.rename"), tr("Rename port"),
        tr("name change relabel"), {}, QKeySequence(Qt::Key_F2),
        action_level::simple, [this] { show_rename(selection_.port()); }, false,
        [this]
        { return backend_.caps().rename_port && selection_.port() != 0; });
    add(
        QStringLiteral("ports.remove"), tr("Remove port"), tr("delete remove"),
        QStringLiteral("remove-port"), {}, action_level::simple,
        [this] { remove_selected_port(); }, false,
        [this] { return selection_.port() != 0; });
    add(
        QStringLiteral("topology.removeSetup"), tr("Remove setup"),
        tr("delete remove teardown close pair share attach everything"),
        QStringLiteral("remove-setup"), {}, action_level::simple,
        [this] { remove_selected_setup(); }, false,
        [this] { return selection_.port() != 0 || selection_.link() != 0; });

    // Topology
    add(
        QStringLiteral("topology.connect"), tr("Connect ports"),
        tr("link split join redirect monitor"), QStringLiteral("connect"),
        QKeySequence(QStringLiteral("Ctrl+L")), action_level::simple,
        [this] { open_connect_ports(); }, false,
        [this] { return backend_.ports().size() >= 2; });
    add(
        QStringLiteral("topology.share"), tr("Share a device"),
        tr("split listeners"), QStringLiteral("share"), {},
        action_level::simple, [this] { open_share_wizard(); }, false,
        [this] { return backend_.caps().share; });
    // The design's Advanced toolbar adds Share.  It is a placement-only
    // duplicate of the Simple Topology action, so it stays out of the palette.
    add(
        QStringLiteral("topology.shareToolbar"), tr("Share a device"),
        tr("split listeners"), QStringLiteral("share"), {},
        action_level::advanced, [this] { open_share_wizard(); }, false, {},
        false);
    add(QStringLiteral("topology.watch"), tr("Watch traffic"),
        tr("monitor copy"), QStringLiteral("watch"), {}, action_level::simple,
        [this] { show_watch(); });
    add(
        QStringLiteral("topology.addProgram"), tr("Add a program port"),
        tr("share attach more listener another"), {}, {}, action_level::simple,
        [this] { add_program_port(); }, false,
        [this] { return share_link_of_selection() != 0; });
    add(
        QStringLiteral("topology.removeLink"), tr("Remove link"),
        tr("delete disconnect"), QStringLiteral("remove"), {},
        action_level::simple, [this] { remove_selected_link(); }, false,
        [this] { return selection_.link() != 0; });
    add(QStringLiteral("topology.wiring"), tr("Link wiring"),
        tr("line matrix faults"), {}, {}, action_level::advanced,
        [this] { open_wiring(); });
    add(QStringLiteral("topology.owner"), tr("Owner"), tr("policy arbitration"),
        {}, {}, action_level::advanced, [this] { show_owner_controls(); });
    add(QStringLiteral("topology.fit"), tr("Fit"), tr("zoom"),
        QStringLiteral("fit"), QKeySequence(QStringLiteral("Ctrl+0")),
        action_level::advanced,
        [this]
        {
            if (topology_ != nullptr)
                topology_->fit_content();
        });
    add(QStringLiteral("topology.addPort"), tr("Add port"),
        tr("canvas new port"), QStringLiteral("port"), {},
        action_level::advanced,
        [this]
        {
            if (canvas_ != nullptr)
                canvas_->add_item(canvas_item::port);
        });
    add(QStringLiteral("topology.addFixture"), tr("Add fixture"),
        tr("canvas new mock fixture"), QStringLiteral("fixture"), {},
        action_level::advanced,
        [this]
        {
            if (canvas_ != nullptr)
                canvas_->add_item(canvas_item::fixture);
        });
    add(QStringLiteral("topology.addPair"), tr("Add pair"),
        tr("canvas bundle two ports null modem"), QStringLiteral("pair"), {},
        action_level::advanced,
        [this]
        {
            if (canvas_ != nullptr)
                canvas_->add_item(canvas_item::pair);
        });
    add(
        QStringLiteral("edit.duplicate"), tr("Duplicate"),
        tr("copy ports canvas"), {}, QKeySequence(QStringLiteral("Ctrl+D")),
        action_level::advanced,
        [this]
        {
            if (canvas_ != nullptr && topology_ != nullptr)
                canvas_->duplicate(topology_->selected_ports());
        },
        false,
        [this]
        {
            return topology_ != nullptr &&
                   !topology_->selected_ports().isEmpty();
        });
    add(
        QStringLiteral("view.toolbox"), tr("Show toolbox"),
        tr("canvas tiles palette"), {},
        QKeySequence(QStringLiteral("Ctrl+Shift+B")), action_level::advanced,
        [] {}, true);
    add(QStringLiteral("topology.tidy"), tr("Tidy layout"),
        tr("arrange align overlap"), {}, {}, action_level::advanced,
        [this]
        {
            if (topology_ != nullptr)
                topology_->tidy_layout();
        });

    // Tools
    add(QStringLiteral("tools.search"), tr("Search actions"),
        tr("command palette"), QStringLiteral("search"),
        QKeySequence(QStringLiteral("Ctrl+K")), action_level::simple,
        [this] { open_palette(); });
    add(QStringLiteral("tools.setupCheck"), tr("Setup check"),
        tr("driver com0com permissions"), {}, {}, action_level::simple,
        [this] { open_setup_check(); });
    add(
        QStringLiteral("tools.plugins"), tr("Plugins..."),
        tr("plugin plugins extension fixture generator trust"), {}, {},
        action_level::simple, [this] { open_plugins(); }, false,
        [this] { return backend_.caps().plugins; });
    add(
        QStringLiteral("tools.decoded"), tr("Decoded traffic..."),
        tr("decode decoder frames triggers protocol plugin"), {}, {},
        action_level::advanced, [this] { show_decoded(); }, false,
        [this] { return backend_.caps().plugins; });
    add(
        QStringLiteral("tools.remote"), tr("Remote computer..."),
        tr("remote control watch pair seat other computer plugin"), {}, {},
        action_level::simple, [this] { show_remote(); }, false,
        [this] { return backend_.caps().plugins; });
    add(QStringLiteral("tools.benchmark"), tr("Benchmark"),
        tr("throughput speed"), {}, {}, action_level::advanced,
        [this] { open_benchmark(); });
    add(QStringLiteral("tools.refresh"), tr("Refresh now"), tr("reload"),
        QStringLiteral("refresh"), QKeySequence(Qt::Key_F5),
        action_level::simple,
        [this]
        {
            backend_.refresh();
            status_->refresh();
            status_->showMessage(tr("Refreshed."), 2000);
        });
    add(QStringLiteral("tools.settings"), tr("Settings"),
        tr("preferences theme density refresh baud"),
        QStringLiteral("settings"), QKeySequence(QStringLiteral("Ctrl+,")),
        action_level::simple, [this] { open_settings(); });

    // View
    add(
        QStringLiteral("view.advanced"), tr("Advanced mode"),
        tr("simple expert level"), {},
        QKeySequence(QStringLiteral("Ctrl+Shift+A")), action_level::simple,
        [] {}, true);
    add(
        QStringLiteral("view.ports"), tr("Ports"), tr("ports list"), {}, {},
        action_level::advanced, [] {}, true);
    add(
        QStringLiteral("view.inspector"), tr("Inspector"), tr("port settings"),
        {}, {}, action_level::advanced, [] {}, true);
    add(
        QStringLiteral("view.send"), tr("Send"), tr("send bytes"), {}, {},
        action_level::advanced, [] {}, true);
    add(
        QStringLiteral("view.monitor"), tr("Monitor"), tr("traffic"), {}, {},
        action_level::simple, [] {}, true);
    add(
        QStringLiteral("view.links"), tr("Show links as a list"),
        tr("links topology list accessible"), {}, {}, action_level::simple,
        [] {}, true);
    add(
        QStringLiteral("view.log"), tr("Log"), tr("events"), {}, {},
        action_level::advanced, [] {}, true);
    add(
        QStringLiteral("view.plot"), tr("Plot"),
        tr("chart graph numbers values telemetry"), {}, {},
        action_level::advanced, [] {}, true);
    add(
        QStringLiteral("view.json"), tr("Topology JSON"), tr("editor schema"),
        {}, {}, action_level::advanced, [] {}, true);
    add(
        QStringLiteral("view.theme.system"), tr("Follow the system"),
        tr("theme colour scheme"), {}, {}, action_level::simple,
        []
        {
            Theme::instance().set_mode(theme_mode::system);
            QSettings().setValue(QStringLiteral("ui/theme"),
                                 QStringLiteral("system"));
        },
        true);
    add(
        QStringLiteral("view.theme.light"), tr("Light"), tr("theme"), {}, {},
        action_level::simple,
        []
        {
            Theme::instance().set_mode(theme_mode::light);
            QSettings().setValue(QStringLiteral("ui/theme"),
                                 QStringLiteral("light"));
        },
        true);
    add(
        QStringLiteral("view.theme.dark"), tr("Dark"), tr("theme"), {}, {},
        action_level::simple,
        []
        {
            Theme::instance().set_mode(theme_mode::dark);
            QSettings().setValue(QStringLiteral("ui/theme"),
                                 QStringLiteral("dark"));
        },
        true);
    add(
        QStringLiteral("view.density.comfortable"), tr("Comfortable"),
        tr("density spacing"), {}, {}, action_level::simple,
        []
        {
            Theme::instance().set_density(density_mode::comfortable);
            QSettings().setValue(QStringLiteral("ui/density"),
                                 QStringLiteral("comfortable"));
        },
        true);
    add(
        QStringLiteral("view.density.compact"), tr("Compact"),
        tr("density spacing"), {}, {}, action_level::simple,
        []
        {
            Theme::instance().set_density(density_mode::compact);
            QSettings().setValue(QStringLiteral("ui/density"),
                                 QStringLiteral("compact"));
        },
        true);
    add(QStringLiteral("view.resetLayout"), tr("Reset layout"),
        tr("docks window"), {}, {}, action_level::simple,
        [this] { reset_layout(); });
    add(QStringLiteral("view.nextPane"), tr("Next pane"),
        tr("panes switch cycle monitor log"), {},
        QKeySequence(QStringLiteral("Ctrl+Tab")), action_level::advanced,
        [this]
        {
            if (dock_panes_ != nullptr)
                dock_panes_->cycle(1);
        });
    add(QStringLiteral("view.previousPane"), tr("Previous pane"),
        tr("panes switch cycle monitor log"), {},
        QKeySequence(QStringLiteral("Ctrl+Shift+Tab")), action_level::advanced,
        [this]
        {
            if (dock_panes_ != nullptr)
                dock_panes_->cycle(-1);
        });
    add(QStringLiteral("view.showLauncher"), tr("Show launcher"),
        tr("empty start"), {}, {}, action_level::simple,
        [this] { show_launcher(); });

    // Help
    add(QStringLiteral("help.contents"), tr("Help contents"),
        tr("manual help topics"), {}, QKeySequence(Qt::Key_F1),
        action_level::simple, [this] { open_help_contents(); });
    add(QStringLiteral("help.why"), tr("Why is nothing arriving?"),
        tr("troubleshoot no data"), {}, {}, action_level::simple,
        [this] { open_troubleshoot(); });
    add(QStringLiteral("help.shortcuts"), tr("Keyboard shortcuts"), tr("keys"),
        {}, {}, action_level::simple, [this] { open_shortcuts(); });
    add(QStringLiteral("help.environment"), tr("Copy diagnostic information"),
        tr("build environment bug report"), QStringLiteral("copy"), {},
        action_level::simple, [this] { copy_environment(); });
    add(QStringLiteral("help.licence"), tr("Licence..."),
        tr("licence edition pro community plugins import renew"), {}, {},
        action_level::simple, [this] { open_licence(); });
    add(QStringLiteral("help.support"), tr("Support..."),
        tr("support help contact bundle address issues"), {}, {},
        action_level::simple, [this] { open_support(); });
    // Without an update service, and while one cannot check, it is disabled.
    add(
        QStringLiteral("help.updates"), tr("Check for updates..."),
        tr("update version new release download"), {}, {}, action_level::simple,
        [this] { open_about(true); }, false, [this]
        { return update_service_ != nullptr && update_service_->available(); });
    add(QStringLiteral("help.about"), tr("About"),
        tr("version licence copyright"), {}, {}, action_level::simple,
        [this] { open_about(); });

    connect(&undo_, &UndoService::changed, this, [this] { update_actions(); });

    advanced_action_ = registry_.action(QStringLiteral("view.advanced"));
    monitor_action_ = registry_.action(QStringLiteral("view.monitor"));
    ports_action_ = registry_.action(QStringLiteral("view.ports"));
    inspector_action_ = registry_.action(QStringLiteral("view.inspector"));
    send_action_ = registry_.action(QStringLiteral("view.send"));
    links_action_ = registry_.action(QStringLiteral("view.links"));
    log_action_ = registry_.action(QStringLiteral("view.log"));
    plot_action_ = registry_.action(QStringLiteral("view.plot"));
    json_action_ = registry_.action(QStringLiteral("view.json"));
    if (QAction* toolbox = registry_.action(QStringLiteral("view.toolbox")))
    {
        toolbox->setChecked(true);
        connect(toolbox, &QAction::toggled, this,
                [this] { sync_canvas_editing(); });
    }
    if (QAction* network = registry_.action(QStringLiteral("ports.network"));
        network != nullptr && !backend_.caps().bridge)
    {
        network->setToolTip(tr("Not available in this build"));
    }
    if (QAction* plugins = registry_.action(QStringLiteral("tools.plugins"));
        plugins != nullptr && !backend_.caps().plugins)
    {
        plugins->setToolTip(
            backend_.caps().background_agent
                ? tr("Not available while the background agent runs your ports")
                : tr("Not available in this build"));
    }
    if (QAction* share = registry_.action(QStringLiteral("topology.share"));
        share != nullptr && !backend_.caps().share)
    {
        share->setToolTip(tr("Not available in this build"));
    }
    connect(advanced_action_, &QAction::toggled, this,
            [this](bool on) { level_.set_advanced(on); });

    auto* theme_group = new QActionGroup(this);
    theme_group->setExclusive(true);
    theme_group->addAction(
        registry_.action(QStringLiteral("view.theme.system")));
    theme_group->addAction(
        registry_.action(QStringLiteral("view.theme.light")));
    theme_group->addAction(registry_.action(QStringLiteral("view.theme.dark")));

    auto* density_group = new QActionGroup(this);
    density_group->setExclusive(true);
    density_group->addAction(
        registry_.action(QStringLiteral("view.density.comfortable")));
    density_group->addAction(
        registry_.action(QStringLiteral("view.density.compact")));
}

/// Builds the menu bar.  Every entry is an action that the registry already
/// owns, looked up by its id, so a menu item, a toolbar button and a shortcut
/// are one action with one state.  A separator marks a group of related
/// entries.
void ShellWindow::build_menus()
{
    // An id that the registry does not know is skipped, not an error, so a
    // menu never shows an entry that does nothing.
    const auto add = [this](QMenu* menu, const QString& id)
    {
        if (QAction* action = registry_.action(id))
            menu->addAction(action);
    };
    const auto add_menu = [this](const QString& title)
    { return menuBar()->addMenu(title); };

    // File: documents first, then export, then quit.
    QMenu* file = add_menu(tr("&File"));
    add(file, QStringLiteral("file.new"));
    add(file, QStringLiteral("file.open"));
    add(file, QStringLiteral("file.recent"));
    add(file, QStringLiteral("file.openCapture"));
    add(file, QStringLiteral("file.templates"));
    file->addSeparator();
    add(file, QStringLiteral("file.save"));
    add(file, QStringLiteral("file.saveAs"));
    file->addSeparator();
    add(file, QStringLiteral("file.exportCommand"));
    add(file, QStringLiteral("file.bundle"));
    file->addSeparator();
    add(file, QStringLiteral("file.quit"));

    QMenu* edit = add_menu(tr("&Edit"));
    add(edit, QStringLiteral("edit.undo"));
    add(edit, QStringLiteral("edit.redo"));
    edit->addSeparator();
    add(edit, QStringLiteral("edit.remove"));
    add(edit, QStringLiteral("edit.duplicate"));
    add(edit, QStringLiteral("topology.removeSetup"));

    // Ports: make one, then the ones that need a port chosen, then remove.
    QMenu* ports = add_menu(tr("&Ports"));
    add(ports, QStringLiteral("ports.add"));
    add(ports, QStringLiteral("ports.virtual"));
    add(ports, QStringLiteral("ports.pair"));
    add(ports, QStringLiteral("ports.attach"));
    ports->addSeparator();
    add(ports, QStringLiteral("ports.network"));
    add(ports, QStringLiteral("ports.mock"));
    ports->addSeparator();
    add(ports, QStringLiteral("ports.copyName"));
    // Renaming is offered only when the engine can do it.
    if (backend_.caps().rename_port)
        add(ports, QStringLiteral("ports.rename"));
    add(ports, QStringLiteral("ports.remove"));
    add(ports, QStringLiteral("topology.removeSetup"));

    // Topology: links between ports, what a link does, then adding to the
    // canvas and the canvas view.
    QMenu* topology = add_menu(tr("&Topology"));
    add(topology, QStringLiteral("topology.connect"));
    add(topology, QStringLiteral("topology.share"));
    add(topology, QStringLiteral("topology.watch"));
    add(topology, QStringLiteral("topology.addProgram"));
    topology->addSeparator();
    add(topology, QStringLiteral("topology.removeLink"));
    add(topology, QStringLiteral("topology.wiring"));
    add(topology, QStringLiteral("topology.owner"));
    topology->addSeparator();
    add(topology, QStringLiteral("topology.addPort"));
    add(topology, QStringLiteral("topology.addFixture"));
    add(topology, QStringLiteral("topology.addPair"));
    topology->addSeparator();
    add(topology, QStringLiteral("topology.tidy"));
    add(topology, QStringLiteral("topology.fit"));

    QMenu* tools = add_menu(tr("&Tools"));
    add(tools, QStringLiteral("tools.search"));
    add(tools, QStringLiteral("tools.setupCheck"));
    add(tools, QStringLiteral("tools.plugins"));
    add(tools, QStringLiteral("tools.decoded"));
    add(tools, QStringLiteral("tools.remote"));
    add(tools, QStringLiteral("tools.benchmark"));
    tools->addSeparator();
    add(tools, QStringLiteral("tools.refresh"));
    add(tools, QStringLiteral("tools.settings"));

    // View: panes first, then the theme and the density, then the layout.
    QMenu* view = add_menu(tr("&View"));
    add(view, QStringLiteral("view.advanced"));
    view->addSeparator();
    QMenu* panes = view->addMenu(tr("Panes"));
    panes->setObjectName(QStringLiteral("panesMenu"));
    add(panes, QStringLiteral("view.ports"));
    add(panes, QStringLiteral("view.inspector"));
    add(panes, QStringLiteral("view.send"));
    add(panes, QStringLiteral("view.monitor"));
    add(panes, QStringLiteral("view.links"));
    add(panes, QStringLiteral("view.plot"));
    add(panes, QStringLiteral("view.log"));
    add(panes, QStringLiteral("view.json"));
    // The panels of plugins go here, before the separator, as they appear.
    panes_menu_ = panes;
    panes_end_ = panes->addSeparator();
    add(panes, QStringLiteral("view.nextPane"));
    add(panes, QStringLiteral("view.previousPane"));
    add(view, QStringLiteral("view.toolbox"));
    view->addSeparator();
    QMenu* theme = view->addMenu(tr("Theme"));
    add(theme, QStringLiteral("view.theme.system"));
    add(theme, QStringLiteral("view.theme.light"));
    add(theme, QStringLiteral("view.theme.dark"));
    QMenu* density = view->addMenu(tr("Density"));
    add(density, QStringLiteral("view.density.comfortable"));
    add(density, QStringLiteral("view.density.compact"));
    view->addSeparator();
    add(view, QStringLiteral("view.resetLayout"));
    add(view, QStringLiteral("view.showLauncher"));

    // Help: the guides first, then licence, support and the about box.
    QMenu* help = add_menu(tr("&Help"));
    add(help, QStringLiteral("help.contents"));
    add(help, QStringLiteral("help.why"));
    add(help, QStringLiteral("help.shortcuts"));
    add(help, QStringLiteral("help.environment"));
    add(help, QStringLiteral("help.licence"));
    add(help, QStringLiteral("help.support"));
    add(help, QStringLiteral("help.updates"));
    add(help, QStringLiteral("help.about"));
}

void ShellWindow::build_toolbar()
{
    // The tool row sits at the top of the topology pane, next to what it acts
    // on; it is not a window-wide toolbar.  New, Open and Save live in File
    // with their shortcuts.  See docs/10-design-language.md.
    toolbar_ = new QToolBar(tr("Main toolbar"), this);
    toolbar_->setObjectName(QStringLiteral("mainToolbar"));
    toolbar_->setMovable(false);
    toolbar_->setFloatable(false);
    toolbar_->installEventFilter(this);
    toolbar_->setIconSize(QSize(16, 16));
    toolbar_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar_->setStyleSheet(QStringLiteral(
        "QToolBar#mainToolbar { background: transparent; padding: 0; }"));

    const auto add = [this](const QString& id)
    {
        if (QAction* action = registry_.action(id))
            toolbar_->addAction(action);
    };
    add(QStringLiteral("ports.attach"));
    add(QStringLiteral("topology.connect"));
    toolbar_->addSeparator();
    add(QStringLiteral("ports.mock"));
    add(QStringLiteral("topology.shareToolbar"));
    add(QStringLiteral("topology.fit"));
    toolbar_->addSeparator();
    add(QStringLiteral("ports.remove"));
    add(QStringLiteral("topology.removeSetup"));

    // A QToolBar makes its buttons unfocusable.  The tool row must be reachable
    // by keyboard, with the style's focus ring.
    for (QAction* action : toolbar_->actions())
    {
        if (auto* button =
                qobject_cast<QToolButton*>(toolbar_->widgetForAction(action)))
            button->setFocusPolicy(Qt::TabFocus);
    }

    // Menus, the action search and the mode switch share one row: the search
    // and the switch are the menu bar's right-hand corner widget.
    auto* corner = new QWidget(this);
    corner->setObjectName(QStringLiteral("headerCorner"));
    auto* corner_layout = new QHBoxLayout(corner);
    corner_layout->setContentsMargins(0, 0, Theme::instance().space(1), 0);
    corner_layout->setSpacing(Theme::instance().space(2));

    search_ = new QLineEdit(corner);
    search_->setProperty("search", true);
    search_->setPlaceholderText(tr("Search actions"));
    search_->setAccessibleName(tr("Search actions"));
    search_->setClearButtonEnabled(true);
    search_->setFixedWidth(280);
    search_->setFont(Theme::instance().font(text_style::body));
    // The search field leads with the magnifier from the icon set.
    search_
        ->addAction(IconProvider::instance().icon(QStringLiteral("search"),
                                                  colour_role::ink3, 16),
                    QLineEdit::LeadingPosition)
        ->setText(tr("Search actions"));
    // The menu bar gives its corner widget the whole header row; without a
    // vertical alignment the layout stretches the children to that height.
    corner_layout->addWidget(search_, 0, Qt::AlignVCenter);
    connect(search_, &QLineEdit::returnPressed, this,
            [this] { open_palette(); });
    menuBar()->setCornerWidget(corner, Qt::TopRightCorner);
}

void ShellWindow::build_central()
{
    // The banners sit above the body, so they show in Simple and Advanced
    // mode alike: one offers to start again what was running when the user
    // last quit (hidden until background running finds such a setup), the
    // other offers to recreate ports a restart took away.
    auto* body = new QWidget(this);
    auto* body_layout = new QVBoxLayout(body);
    body_layout->setContentsMargins(0, 0, 0, 0);
    body_layout->setSpacing(0);
    resume_banner_ = new NoteBanner(NoteBanner::kind::info, QString(), body);
    resume_banner_->setObjectName(QStringLiteral("resumeBanner"));
    resume_banner_->set_action(tr("Start again"),
                               [this] { start_running_setup(false); });
    resume_banner_->setVisible(false);
    body_layout->addWidget(resume_banner_);
    lost_banner_ = new NoteBanner(
        NoteBanner::kind::danger,
        tr("Some COM ports were lost. The helper service or the driver was "
           "restarted and removed the ports your programs had open."),
        body);
    lost_banner_->set_action(tr("Recreate ports"),
                             [this] { recreate_lost_ports(); });
    lost_banner_->setVisible(false);
    body_layout->addWidget(lost_banner_);
    agent_banner_ = new NoteBanner(NoteBanner::kind::warn, QString(), body);
    agent_banner_->setObjectName(QStringLiteral("agentBanner"));
    agent_banner_->set_action(tr("Dismiss"),
                              [this] { agent_banner_->setVisible(false); });
    agent_banner_->setVisible(false);
    body_layout->addWidget(agent_banner_);
    // The licence notice sits below the "Recreate ports" banner.
    licence_notice_ = new LicenceNotice(backend_, body);
    connect(licence_notice_, &LicenceNotice::licence_requested, this,
            [this] { open_licence(); });
    body_layout->addWidget(licence_notice_);
    // The plugin notices sit below the licence notices, one at a time.
    plugin_notice_ = new PluginNotice(body);
    body_layout->addWidget(plugin_notice_);
    central_ = new QStackedWidget(body);
    body_layout->addWidget(central_, 1);
    setCentralWidget(body);

    launcher_ = new Launcher(backend_, central_);
    connect(launcher_, &Launcher::job_requested, this,
            [this](const QString& job) { run_job(job); });
    connect(launcher_, &Launcher::setup_check_requested, this,
            [this] { open_setup_check(); });
    connect(launcher_, &Launcher::driver_setup_requested, this,
            [this] { open_driver_setup(); });
    connect(launcher_, &Launcher::browse_requested, this,
            [this] { open_document(); });
    connect(launcher_, &Launcher::open_recent_requested, this,
            [this](const QString& path) { open_path(path); });
    connect(launcher_, &Launcher::advanced_requested, this,
            [this] { level_.set_advanced(true); });
    central_->addWidget(launcher_);

    // Simple mode is the setups list and a guided page per job; the dock
    // grid and the canvas are Advanced mode (screens/08-simple-mode.md).
    simple_page_ = new simple::SimplePage(backend_, central_);
    connect(simple_page_, &simple::SimplePage::check_requested, this,
            [this] { open_setup_check(); });
    connect(simple_page_, &simple::SimplePage::driver_setup_requested, this,
            [this] { open_driver_setup(); });
    connect(simple_page_, &simple::SimplePage::open_requested, this,
            [this] { open_document(); });
    connect(simple_page_, &simple::SimplePage::save_requested, this,
            [this] { save_document(); });
    connect(simple_page_, &simple::SimplePage::examples_requested, this,
            [this] { open_templates(); });
    connect(simple_page_, &simple::SimplePage::advanced_requested, this,
            [this] { level_.set_advanced(true); });
    connect(simple_page_, &simple::SimplePage::troubleshoot_requested, this,
            [this] { open_troubleshoot(); });
    connect(simple_page_, &simple::SimplePage::remove_setup_requested, this,
            [this](vss::endpoint_id port)
            {
                remove_setup(
                    find_setup(backend_.ports(), backend_.links(), port));
            });
    connect(simple_page_, &simple::SimplePage::remove_all_requested, this,
            [this] { remove_all_setups(); });
    connect(simple_page_, &simple::SimplePage::setup_selected, this,
            [this](vss::endpoint_id port)
            {
                selection_.select_link(0);
                selection_.select_port(port);
            });
    connect(simple_page_, &simple::SimplePage::notes_changed, this,
            [this] { on_notes_changed(); });
    connect(simple_page_, &simple::SimplePage::message, this,
            [this](const QString& text)
            {
                status_->showMessage(text, 6000);
                log_local(text);
            });
    central_->addWidget(simple_page_);

    workspace_ = new QWidget(central_);
    auto* layout = new QVBoxLayout(workspace_);
    // The main window separators give the 8 px gap between panes.
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::instance().space(1));

    auto* card = new QFrame(workspace_);

    card->setObjectName(QStringLiteral("topologyPane"));
    card->setProperty("pane", true);
    polish(card);
    auto* card_layout = new QVBoxLayout(card);
    card_layout->setContentsMargins(1, 1, 1, 1);
    card_layout->setSpacing(0);

    // The tool row heads the pane, where a dock would have its title.
    auto* tools = new QWidget(card);
    auto* tools_layout = new QHBoxLayout(tools);
    tools_layout->setContentsMargins(Theme::instance().space(1), 6,
                                     Theme::instance().space(1), 6);
    tools_layout->setSpacing(0);
    toolbar_->setParent(tools);
    tools_layout->addWidget(toolbar_, 1);
    card_layout->addWidget(tools);

    topology_ = new topology::TopologyView(card);
    topology_->set_capabilities(backend_.caps());
    topology_->set_link_style(load_ui_settings().links);
    connect(topology_, &topology::TopologyView::places_changed, this,
            &ShellWindow::store_places);
    // Inset the diagram so its square view stays inside the pane's corners.
    // In Advanced mode the toolbox rail sits on the left of the canvas.
    auto* canvas_layout = new QHBoxLayout;
    const int inset = Theme::instance().space(1);
    canvas_layout->setContentsMargins(inset, 0, inset, inset);
    // The gap between the two is the edge that makes the toolbox wider.
    canvas_split_ = new QSplitter(Qt::Horizontal, card);
    canvas_split_->setObjectName(QStringLiteral("canvasSplit"));
    canvas_split_->setChildrenCollapsible(false);
    canvas_split_->setHandleWidth(inset);
    toolbox_ = new topology::Toolbox(canvas_split_);
    toolbox_->setVisible(false);
    canvas_split_->addWidget(toolbox_);
    canvas_split_->addWidget(topology_);
    canvas_split_->setStretchFactor(0, 0);
    canvas_split_->setStretchFactor(1, 1);
    connect(canvas_split_, &QSplitter::splitterMoved, this,
            [this] { toolbox_width_ = toolbox_->width(); });
    canvas_layout->addWidget(canvas_split_);
    card_layout->addLayout(canvas_layout, 1);
    layout->addWidget(card, 1);

    // The link bar under the diagram.  WP4 owns the diagram; the bar and its
    // owner arbitration belong to this package and can move with the dock
    // without changing its API.
    owner_bar_ = new OwnerBar(backend_, workspace_);
    connect(owner_bar_, &OwnerBar::message, this,
            [this](const QString& text)
            {
                status_->showMessage(text, 6000);
                log_local(text);
            });
    connect(
        owner_bar_, &OwnerBar::owner_changed, this,
        [this](vss::link_id id, vss::endpoint_id before, vss::endpoint_id after)
        {
            if (const auto link = backend_.link(id))
                undo_.push(owner_step(backend_, *link, before, after,
                                      tr("Change owner")));
        });
    layout->addWidget(owner_bar_);
    central_->addWidget(workspace_);

    connect(topology_, &topology::TopologyView::port_selected, this,
            [this](vss::endpoint_id id)
            {
                if (id != 0)
                {
                    selection_.select_link(0);
                    selection_.select_port(id);
                }
                else
                {
                    selection_.select_port(0);
                }
            });
    connect(topology_, &topology::TopologyView::link_selected, this,
            [this](vss::link_id id)
            {
                if (id != 0)
                {
                    selection_.select_port(0);
                    selection_.select_link(id);
                }
                else
                {
                    selection_.select_link(0);
                }
            });
    connect(topology_, &topology::TopologyView::inspect_requested, this,
            [this](vss::endpoint_id id) { inspect_port(id); });
    connect(topology_, &topology::TopologyView::copy_name_requested, this,
            [this](vss::endpoint_id id) { copy_port_name(id); });
    connect(topology_, &topology::TopologyView::connect_requested, this,
            [this](vss::endpoint_id id) { connect_from_port(id); });
    connect(topology_, &topology::TopologyView::remove_port_requested, this,
            [this](vss::endpoint_id id) { remove_port(id); });
    connect(topology_, &topology::TopologyView::remove_link_requested, this,
            [this](vss::link_id id) { remove_link(id); });
    connect(topology_, &topology::TopologyView::rename_requested, this,
            [this](vss::endpoint_id id) { show_rename(id); });
    connect(topology_, &topology::TopologyView::run_requested, this,
            [this](vss::endpoint_id id, bool run)
            { set_port_running(id, run); });
    connect(topology_, &topology::TopologyView::pause_requested, this,
            [this](vss::endpoint_id id, bool pause)
            { set_port_paused(id, pause); });
    connect(topology_, &topology::TopologyView::status_message, this,
            [this](const QString& text) { status_->showMessage(text, 4000); });
    connect(topology_, &topology::TopologyView::selection_changed, this,
            [this](int) { update_actions(); });

    canvas_ = new CanvasController(backend_, undo_, topology_, toolbox_, this);
    connect(canvas_, &CanvasController::message, this,
            [this](const QString& text)
            {
                status_->showMessage(text, 6000);
                log_local(text);
            });
    connect(canvas_, &CanvasController::driver_setup_requested, this,
            [this] { open_driver_setup(); });
    connect(canvas_, &CanvasController::network_requested, this,
            [this](vss::endpoint_id port, bool server)
            { open_network_endpoint_for(port, server); });
    connect(canvas_, &CanvasController::bus_with_requested, this,
            [this](vss::endpoint_id port) { open_bus_with(port); });
    connect(canvas_, &CanvasController::bus_watch_requested, this,
            [this](vss::link_id bus) { show_watch(bus); });
    connect(canvas_, &CanvasController::batch_finished, this,
            [this]
            {
                // A canvas step keeps the history: it was recorded by name.
                std::vector<vss::endpoint_id> ports;
                for (const auto& port : backend_.ports())
                    ports.push_back(port.id);
                std::sort(ports.begin(), ports.end());
                history_ports_ = std::move(ports);
                on_backend_changed();
            });
    canvas_->set_flow_opener(
        [this](canvas_item item)
        {
            switch (item)
            {
            case canvas_item::device:
                show_attach_device();
                break;
            case canvas_item::network:
                open_network_endpoint();
                break;
            case canvas_item::share:
                open_share_wizard();
                break;
            default:
                break;
            }
        });
    sync_canvas_editing();
}

/// Every dock is drawn as a pane: a rounded surface on the window ground with
/// its own header.  The dock's title bar is replaced by an empty widget, so
/// there are no float or close buttons; View shows and hides the panes and
/// Reset layout puts them back.
QDockWidget* ShellWindow::make_pane_dock(const QString& object_name,
                                         const QString& title,
                                         const page_maker& make_page,
                                         PaneHeader** header)
{
    auto* dock = new QDockWidget(title, this);
    dock->setObjectName(object_name);
    dock->setAllowedAreas(Qt::AllDockWidgetAreas);
    dock->setFeatures(QDockWidget::NoDockWidgetFeatures);
    dock->setTitleBarWidget(new QWidget(dock));
    auto* pane = new Pane(title, dock);
    pane->setObjectName(object_name + QStringLiteral("Pane"));
    // The dock takes the pane while it is empty, and the page is made inside
    // the pane. The dock lays out what it is given at once, and a page that is
    // moved into its pane has every widget in it styled a second time: both
    // are work for nothing before the window is shown.
    dock->setWidget(pane);
    pane->set_body(make_page(pane));
    if (header != nullptr)
        *header = pane->header();
    return dock;
}

void ShellWindow::build_docks()
{
    ports_dock_ = make_pane_dock(
        QStringLiteral("portsDock"), tr("Ports"), [this](QWidget* pane)
        { return ports_panel_ = new PortsPanel(backend_, selection_, pane); },
        &ports_header_);
    inspector_dock_ = make_pane_dock(
        QStringLiteral("inspectorDock"), tr("Inspector"), [this](QWidget* pane)
        { return inspector_panel_ = new InspectorPanel(backend_, pane); },
        &inspector_header_);
    send_dock_ = make_pane_dock(
        QStringLiteral("sendDock"), tr("Send"), [this](QWidget* pane)
        { return send_panel_ = new SendPanel(backend_, pane); }, &send_header_);
    monitor_dock_ = make_pane_dock(
        QStringLiteral("monitorDock"), tr("Monitor"), [this](QWidget* pane)
        { return monitor_panel_ = new MonitorPanel(backend_, pane); },
        &monitor_header_);
    {
        const ui_settings saved = load_ui_settings();
        monitor_panel_->set_history_rows(saved.monitor_rows);
        monitor_panel_->set_history_bytes(qint64{saved.monitor_payload_mb} *
                                          1024 * 1024);
    }
    behaviours_ = new FixtureBehaviours(backend_, this);
    inspector_panel_->set_behaviours(behaviours_);

    // The dock title bar already names each pane, so the pane headers do not
    // repeat it: Inspector and Send have nothing else in theirs and drop it,
    // Ports and Monitor keep theirs for the buttons and controls.
    inspector_header_->hide();
    send_header_->hide();
    ports_header_->title_label()->hide();
    ports_header_->set_count(-1);
    monitor_header_->title_label()->hide();

    // The Monitor controls share the pane's title row while it is wide enough.
    monitor_panel_->attach_header(monitor_header_);

    // The Ports pane carries its own Add port button.
    if (QAction* add = registry_.action(QStringLiteral("ports.add")))
    {
        auto* button = new QToolButton(ports_header_);
        button->setDefaultAction(add);
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setObjectName(QStringLiteral("portsAddButton"));
        button->setProperty("role", QStringLiteral("secondary"));
        ports_header_->add_action(button);
    }

    ports_dock_->setMinimumWidth(
        Theme::instance().metric(QStringLiteral("layout.ports.default")));
    inspector_dock_->setMinimumWidth(
        Theme::instance().metric(QStringLiteral("layout.inspector.default")));
    send_dock_->setMinimumHeight(
        Theme::instance().metric(QStringLiteral("layout.send.default")) + 24);
    monitor_dock_->setMinimumHeight(
        Theme::instance().metric(QStringLiteral("layout.monitor.default")));

    addDockWidget(Qt::LeftDockWidgetArea, ports_dock_);
    addDockWidget(Qt::RightDockWidgetArea, inspector_dock_);
    addDockWidget(Qt::RightDockWidgetArea, send_dock_);
    // The Inspector has the full height, and Send is the tab beside it.
    // The Inspector has the most to show, so its side goes down to the bottom
    // of the window.
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
    tabifyDockWidget(inspector_dock_, send_dock_);
    inspector_dock_->raise();
    addDockWidget(Qt::BottomDockWidgetArea, monitor_dock_);

    connect(ports_panel_, &PortsPanel::count_changed, this,
            [this](int) { update_dock_titles(); });
    connect(ports_panel_, &PortsPanel::inspect_requested, this,
            [this](vss::endpoint_id id) { inspect_port(id); });
    connect(ports_panel_, &PortsPanel::remove_requested, this,
            [this](vss::endpoint_id id)
            {
                selection_.select_port(id);
                remove_selected_port();
            });
    ports_panel_->set_menu_state_provider([this](vss::endpoint_id id)
                                          { return port_menu_state_for(id); });
    topology_->set_menu_state_provider([this](vss::endpoint_id id)
                                       { return port_menu_state_for(id); });
    topology_->set_link_panel_provider(
        [this](vss::link_id id)
        { return panel_menu_entries(true, link_place(id)); });
    connect(topology_, &topology::TopologyView::link_panel_requested, this,
            [this](const panel_menu_entry& entry, vss::link_id id)
            {
                const QString place = link_place(id);
                if (place.isEmpty())
                    return;
                run_panel_place(entry, place);
            });
    connect(ports_panel_, &PortsPanel::port_action_requested, this,
            [this](vss::endpoint_id id, port_menu_action action)
            { run_port_action(id, action); });
    connect(topology_, &topology::TopologyView::port_action_requested, this,
            [this](vss::endpoint_id id, port_menu_action action)
            { run_port_action(id, action); });
    connect(behaviours_, &FixtureBehaviours::error_message, this,
            [this](const QString& message)
            { ToastManager::instance().show(this, message); });
    connect(ports_panel_, &PortsPanel::path_copied, this,
            [this](const QString& path)
            { status_->showMessage(tr("Copied %1.").arg(path), 2500); });
    connect(ports_panel_, &PortsPanel::status_message, this,
            [this](const QString& message)
            { status_->showMessage(message, 3000); });
    connect(inspector_panel_, &InspectorPanel::troubleshoot_requested, this,
            [this] { open_troubleshoot(); });
    connect(inspector_panel_, &InspectorPanel::advanced_tools_requested, this,
            [this] { open_wiring(); });
    connect(inspector_panel_, &InspectorPanel::menu_requested, this,
            [this](vss::endpoint_id id, const QPoint& global)
            { ports_panel_->show_port_menu(id, global); });
    connect(inspector_panel_, &InspectorPanel::port_requested, this,
            [this](vss::endpoint_id id) { inspect_port(id); });
    connect(inspector_panel_, &InspectorPanel::run_requested, this,
            [this](vss::endpoint_id id, bool run)
            { set_port_running(id, run); });
    connect(inspector_panel_, &InspectorPanel::send_requested, this,
            [this](vss::endpoint_id id)
            { run_port_action(id, port_menu_action::send_bytes); });
    connect(inspector_panel_, &InspectorPanel::retry_requested, this,
            [this](vss::endpoint_id id) { connect_again(id); });
    connect(inspector_panel_, &InspectorPanel::problems_requested, this,
            [this](vss::endpoint_id id)
            {
                open_in_monitor(id);
                monitor_panel_->show_decoded_view();
            });
    connect(inspector_panel_, &InspectorPanel::pause_requested, this,
            [this](vss::endpoint_id id, bool pause)
            { set_port_paused(id, pause); });
    connect(inspector_panel_, &InspectorPanel::com_number_requested, this,
            [this](vss::endpoint_id id) { show_com_number(id); });
    connect(inspector_panel_, &InspectorPanel::release_port_requested, this,
            [this](vss::endpoint_id id) { show_release_port(id); });
    connect(inspector_panel_, &InspectorPanel::error_message, this,
            [this](const QString& message)
            { ToastManager::instance().show(this, message); });
    connect(send_panel_, &SendPanel::sent, this,
            [this](int bytes, const QString& name)
            {
                if (bytes > 0)
                    status_->showMessage(
                        tr("Queued %1 bytes to %2.").arg(bytes).arg(name),
                        3000);
            });
    connect(send_panel_, &SendPanel::status_message, this,
            [this](const QString& message)
            { status_->showMessage(message, 3000); });
    connect(send_panel_, &SendPanel::error_message, this,
            [this](const QString& message)
            { ToastManager::instance().show(this, message); });
    connect(monitor_panel_, &MonitorPanel::port_selected, this,
            [this](vss::endpoint_id id) { selection_.select_port(id); });
    connect(monitor_panel_, &MonitorPanel::status_message, this,
            [this](const QString& message)
            { status_->showMessage(message, 3000); });
    connect(monitor_panel_, &MonitorPanel::error_message, this,
            [this](const QString& message)
            { ToastManager::instance().show(this, message); });

    connect(&selection_, &SelectionService::port_changed, this,
            [this](vss::endpoint_id id)
            {
                inspector_panel_->set_selected_port(id);
                send_panel_->set_selected_port(id);
                monitor_panel_->set_selected_port(id);
                update_dock_titles();
            });
    inspector_panel_->set_selected_port(selection_.port());
    send_panel_->set_selected_port(selection_.port());
    monitor_panel_->set_selected_port(selection_.port());

    if (QAction* action = monitor_action_)
    {
        action->setChecked(true);
        connect(action, &QAction::toggled, this,
                [this](bool shown)
                {
                    if (!shown && raise_if_behind(monitor_dock_))
                        return;
                    if (monitor_dock_ != nullptr)
                    {
                        monitor_dock_->setVisible(shown);
                        if (shown)
                            monitor_dock_->raise();
                    }
                });
    }
    ports_panel_->set_advanced(level_.advanced());
    inspector_panel_->set_advanced(level_.advanced());
    send_panel_->set_advanced(level_.advanced());
    monitor_panel_->set_show_advanced_tabs(false);
    monitor_panel_->set_advanced(level_.advanced());
    update_dock_titles();

    links_dock_ = new QDockWidget(tr("Links"), this);
    links_dock_->setObjectName(QStringLiteral("linksDock"));
    links_dock_->setAllowedAreas(Qt::AllDockWidgetAreas);
    links_ = new topology::LinksList(links_dock_);
    links_dock_->setWidget(links_);
    addDockWidget(Qt::BottomDockWidgetArea, links_dock_);
    tabifyDockWidget(monitor_dock_, links_dock_);
    links_dock_->hide();

    connect(links_, &topology::LinksList::link_selected, this,
            [this](vss::link_id id)
            {
                if (id != 0)
                {
                    selection_.select_port(0);
                    selection_.select_link(id);
                }
                else
                {
                    selection_.select_link(0);
                }
            });
    if (links_action_ != nullptr)
    {
        links_action_->setChecked(false);
        connect(links_action_, &QAction::toggled, this,
                [this](bool shown)
                {
                    if (!shown && raise_if_behind(links_dock_))
                        return;
                    show_links_dock(shown);
                });
    }

    // Advanced bottom tabs.  Log and Topology JSON are tabified with the
    // Monitor dock; WP3 owns the Monitor pane, this package owns these two.
    // The canvas went back to the processor after start-up.
    connect(&rendering::render_events::instance(),
            &rendering::render_events::fell_back, this,
            [this](const QString& reason)
            {
                const QString text =
                    tr("The canvas is drawn on the processor: %1").arg(reason);
                if (status_ != nullptr)
                    status_->showMessage(text, 10000);
                log_local(text);
            });
    // The Log is a pane like the Monitor it is tabbed with: one title row,
    // with Clear on it, and the table straight under.
    PaneHeader* log_header = nullptr;
    log_dock_ = make_pane_dock(
        QStringLiteral("logDock"), tr("Log"), [this](QWidget* pane)
        { return event_log_ = new EventLogPanel(pane); }, &log_header);
    event_log_->attach_header(log_header);
    log_dock_->setMinimumHeight(
        Theme::instance().metric(QStringLiteral("layout.monitor.min")));

    // The Plot is a tab beside the Monitor, closed until it is asked for:
    // while it is closed it reads no traffic.
    PaneHeader* plot_header = nullptr;
    plot_dock_ = make_pane_dock(
        QStringLiteral("plotDock"), tr("Plot"), [this](QWidget* pane)
        { return plot_ = new PlotPanel(backend_, pane); }, &plot_header);
    plot_->attach_header(plot_header);
    plot_dock_->setMinimumHeight(
        Theme::instance().metric(QStringLiteral("layout.monitor.min")));

    json_dock_ = new QDockWidget(tr("Topology JSON"), this);
    json_editor_ = new TopologyJsonEditor(backend_, json_dock_);
    connect(json_editor_, &TopologyJsonEditor::message, this,
            [this](const QString& text)
            {
                if (status_ != nullptr)
                    status_->showMessage(text, 6000);
            });
    connect(json_editor_, &TopologyJsonEditor::applied, this,
            [this] { log_local(tr("Applied the topology JSON.")); });
    json_dock_->setObjectName(QStringLiteral("jsonDock"));
    json_dock_->setAllowedAreas(Qt::AllDockWidgetAreas);
    json_dock_->setWidget(json_editor_);
    json_dock_->setMinimumHeight(
        Theme::instance().metric(QStringLiteral("layout.monitor.min")));

    // The Debug access tab is the fourth of them, there only while debug
    // access is on.  It has no pane header: the tab names it.
    PaneHeader* debug_header = nullptr;
    debug_dock_ = make_pane_dock(
        QStringLiteral("debugAccessDock"), tr("Debug access"),
        [this](QWidget* pane)
        { return debug_panel_ = new support::DebugAccessPanel(pane); },
        &debug_header);
    debug_header->hide();
    debug_dock_->setMinimumHeight(
        Theme::instance().metric(QStringLiteral("layout.monitor.min")));
    connect(debug_panel_, &support::DebugAccessPanel::settings_requested, this,
            [this] { open_settings(3); });
    auto& debug_access = support::DebugAccess::instance();
    connect(&debug_access, &support::DebugAccess::changed, this,
            [this] { sync_debug_dock(); });
    connect(&debug_access, &support::DebugAccess::tab_requested, this,
            [this] { show_debug_tab(); });

    addDockWidget(Qt::BottomDockWidgetArea, plot_dock_);
    addDockWidget(Qt::BottomDockWidgetArea, log_dock_);
    addDockWidget(Qt::BottomDockWidgetArea, json_dock_);
    addDockWidget(Qt::BottomDockWidgetArea, debug_dock_);
    tabifyDockWidget(monitor_dock_, plot_dock_);
    tabifyDockWidget(plot_dock_, log_dock_);
    tabifyDockWidget(log_dock_, json_dock_);
    tabifyDockWidget(json_dock_, debug_dock_);
    debug_dock_->hide();
    plot_dock_->hide();
    monitor_dock_->raise();

    const auto wire_tab = [this](QAction* action, QDockWidget* dock, bool open)
    {
        if (action == nullptr || dock == nullptr)
            return;
        {
            const QSignalBlocker blocker(action);
            action->setChecked(open);
        }
        connect(action, &QAction::toggled, this,
                [this, dock](bool shown)
                {
                    if (dock == nullptr)
                        return;
                    if (!shown && raise_if_behind(dock))
                        return;
                    dock->setVisible(shown && level_.advanced());
                    // The Log and the JSON editor are tabs behind the Monitor:
                    // choosing one from the View menu has to bring it up, or
                    // the command seems to do nothing.
                    if (shown && level_.advanced())
                        dock->raise();
                });
    };
    wire_tab(plot_action_, plot_dock_, false);
    wire_tab(log_action_, log_dock_, true);
    wire_tab(json_action_, json_dock_, true);

    // The bottom panes can be dragged, tabbed, split and floated.
    dock_panes_ = new DockPanes(this);
    for (auto* slot : {&ports_action_, &inspector_action_, &send_action_})
    {
        QAction* action = *slot;
        QDockWidget* dock = slot == &ports_action_       ? ports_dock_
                            : slot == &inspector_action_ ? inspector_dock_
                                                         : send_dock_;
        if (action == nullptr)
            continue;
        {
            const QSignalBlocker blocker(action);
            action->setChecked(true);
        }
        connect(action, &QAction::toggled, this,
                [this, dock](bool shown)
                {
                    if (!shown && raise_if_behind(dock))
                        return;
                    dock->setVisible(shown && level_.advanced());
                    if (shown && level_.advanced())
                        dock->raise();
                });
    }
    dock_panes_->manage(ports_dock_);
    dock_panes_->manage(inspector_dock_);
    dock_panes_->manage(send_dock_);
    dock_panes_->manage(monitor_dock_);
    dock_panes_->manage(links_dock_);
    dock_panes_->manage(plot_dock_);
    dock_panes_->manage(log_dock_);
    dock_panes_->manage(json_dock_);
    dock_panes_->manage(debug_dock_);
    // Closing a pane is the user's choice, so the View entry unchecks. Hiding
    // for Simple mode or a tab change does not come through here.
    connect(dock_panes_, &DockPanes::pane_closed, this,
            [this](QDockWidget* dock)
            {
                if (dock == debug_dock_)
                {
                    debug_tab_closed_ = true;
                    return;
                }
                if (QAction* action = pane_action(dock))
                    action->setChecked(false);
            });
    connect(dock_panes_, &DockPanes::layout_changed, this,
            [this] { layout_customised_ = true; });

    resizeDocks(
        {ports_dock_},
        {Theme::instance().metric(QStringLiteral("layout.ports.default"))},
        Qt::Horizontal);
    resizeDocks(
        {inspector_dock_},
        {Theme::instance().metric(QStringLiteral("layout.inspector.default"))},
        Qt::Horizontal);
    resizeDocks(
        {send_dock_},
        {Theme::instance().metric(QStringLiteral("layout.send.default"))},
        Qt::Vertical);
    resizeDocks(
        {monitor_dock_},
        {Theme::instance().metric(QStringLiteral("layout.monitor.default"))},
        Qt::Vertical);
}

void ShellWindow::build_status()
{
    status_ = new StatusBar(backend_, this);
    // The panels of plugins, under the row of tabs: a panel has a tab only
    // while something feeds it, and this opens the others.
    auto* panels_menu = new QMenu(status_->panels_button());
    connect(panels_menu, &QMenu::aboutToShow, this,
            [this, panels_menu] { fill_panels_menu(panels_menu); });
    status_->panels_button()->setMenu(panels_menu);
    // The same menu at the end of the row of tabs, where a new tab appears.
    // The status bar has it only while the row has no room for it.
    tab_panels_ = new TabRowButton(this, monitor_dock_);
    tab_panels_->setText(status_->panels_button()->text());
    tab_panels_->setObjectName(QStringLiteral("tabPanelsButton"));
    tab_panels_->setAccessibleName(status_->panels_button()->accessibleName());
    tab_panels_->setToolTip(status_->panels_button()->toolTip());
    tab_panels_->setMenu(panels_menu);
    connect(tab_panels_, &TabRowButton::shown_changed, status_,
            [this](bool shown) { status_->set_panels_elsewhere(shown); });
    setStatusBar(status_);
    connect(status_, &StatusBar::level_requested, this,
            [this](bool advanced) { level_.set_advanced(advanced); });
    connect(status_, &StatusBar::licence_requested, this,
            [this] { open_licence(); });
    status_->set_plugin_backend(backend_.plugin_backend());
    connect(status_, &StatusBar::plugins_requested, this,
            [this] { open_plugins(); });
    connect(status_, &StatusBar::panel_requested, this,
            [this](const QString& plugin_id, const QString& panel_id)
            { open_plugin_panel(plugin_id, panel_id); });
    connect(status_, &StatusBar::update_requested, this,
            [this] { open_update_dialog(); });
    status_->set_advanced(level_.advanced());
    menuBar()->setFont(Theme::instance().font(text_style::body));
    // One header row: the menus on the left, the action search and the
    // Simple and Advanced switch on the right.
    const int header = Theme::instance().metric(QStringLiteral("header"));
    menuBar()->setFixedHeight(header);
    if (QWidget* corner = menuBar()->cornerWidget(Qt::TopRightCorner))
    {
        // The menu bar sizes a corner widget to its size hint and puts it at
        // the top, so make the widget as tall as the row and let its layout
        // centre the children.
        corner->setFixedHeight(header);
        if (auto* corner_layout = qobject_cast<QHBoxLayout*>(corner->layout()))
            corner_layout->addWidget(status_->release_level_switch(corner), 0,
                                     Qt::AlignVCenter);
    }
    toolbar_->setFixedHeight(
        Theme::instance().metric(QStringLiteral("buttonSmall")) + 4);
    // The panes sit 8 px in from the window edge, like the gaps between
    // them.
    const int gutter = Theme::instance().space(1);
    setContentsMargins(gutter, 0, gutter, 0);
    status_->setFixedHeight(
        Theme::instance().metric(QStringLiteral("statusBar")));
}

void ShellWindow::connect_plugins()
{
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return;
    plugin_notice_->set_backend(host);
    if (monitor_panel_ != nullptr)
        monitor_panel_->set_plugin_backend(host);
    if (inspector_panel_ != nullptr)
        inspector_panel_->set_plugin_backend(host);
    // A code or a control session a plugin asks for. Nothing waits on these
    // dialogs when the program ends.
    plugin_prompts_ = new support::PluginPromptQueue(*host, this, this);
    connect(qApp, &QCoreApplication::aboutToQuit, plugin_prompts_,
            &support::PluginPromptQueue::shut_down);
    connect(plugin_notice_, &PluginNotice::plugins_requested, this,
            [this] { open_plugins(); });
    connect(plugin_notice_, &PluginNotice::decision_requested, this,
            [this](const QString& id, const QString& folder)
            { open_plugins(id, folder, true); });
    connect(plugin_notice_, &PluginNotice::start_again_requested, this,
            [this, host](const QString& id)
            {
                host->start_again(id);
                status_->showMessage(tr("Started again."), 4000);
            });
    connect(host, &PluginBackend::snapshot_changed, this,
            [this] { update_plugin_surfaces(); });
    connect(&backend_, &StudioBackend::ports_changed, this,
            [this] { update_plugin_surfaces(); });
    connect(&backend_, &StudioBackend::links_changed, this,
            [this] { update_plugin_surfaces(); });
    if (toolbox_ != nullptr)
    {
        connect(toolbox_, &topology::Toolbox::show_in_plugins_requested, this,
                [this](const QString& id) { open_plugins(id); });
        // A tile of a fixture type puts that type on the canvas, as
        // `screens/10-plugins.md` says: the Add sheet of the type makes a mock
        // port, names the plugin's part on it and asks the plugin for the
        // instance with that port's name.  A type this build cannot place, or
        // one with settings the sheet cannot ask for, opens Plugins instead,
        // where the instance is added and its settings name the port.
        connect(toolbox_, &topology::Toolbox::plugin_add_requested, this,
                [this](const QString& plugin_id, const QString& type_id)
                {
                    VSS_PROFILE_ZONE("gui.shell.plugin_tile_add");
                    if (canvas_ != nullptr)
                    {
                        const auto choice =
                            canvas_->placeable_fixture_type(plugin_id, type_id);
                        if (choice.has_value())
                        {
                            canvas_->add_plugin_fixture(*choice);
                            return;
                        }
                    }
                    open_plugins(plugin_id);
                });
    }
    connect(inspector_panel_, &InspectorPanel::monitor_requested, this,
            [this](vss::endpoint_id id) { open_in_monitor(id); });
    connect(inspector_panel_, &InspectorPanel::decode_requested, this,
            [this](vss::endpoint_id id, const QString& plugin_id,
                   quint64 instance) { show_decode(id, plugin_id, instance); });
    connect(inspector_panel_, &InspectorPanel::decoder_settings_requested, this,
            [this](vss::endpoint_id id, const QString& plugin_id,
                   const QString& type_id, quint64 instance)
            {
                if (const auto port = backend_.port(id))
                    change_decoder_settings(plugin_id, type_id, port->name,
                                            instance);
            });
    connect(inspector_panel_, &InspectorPanel::tool_switched, this,
            [this](vss::endpoint_id id, const QString& plugin_id,
                   const QString& type_id, bool on)
            {
                if (const auto port = backend_.port(id))
                    switch_tool(plugin_id, type_id, port->name, on);
            });
    connect(inspector_panel_, &InspectorPanel::tool_open_requested, this,
            [this](vss::endpoint_id id, const QString& plugin_id,
                   const QString& panel_id)
            {
                if (const auto port = backend_.port(id))
                    open_tool(plugin_id, panel_id, port->name);
            });
    connect(inspector_panel_, &InspectorPanel::panel_entry_chosen, this,
            [this](vss::endpoint_id id, const panel_menu_entry& entry)
            {
                if (const auto port = backend_.port(id))
                    run_panel_place(entry, port->name);
            });
    connect(inspector_panel_, &InspectorPanel::plugin_action_requested, this,
            [this](const QString& id, int action)
            { handle_part_action(id, action); });
    update_plugin_surfaces();
}

void ShellWindow::update_plugin_surfaces()
{
    VSS_PROFILE_ZONE("gui.shell.plugin_surfaces");
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return;
    const plugin_snapshot_ptr snapshot = host->snapshot();
    if (!snapshot)
        return;
    // The Plugins group of the toolbox.
    if (toolbox_ != nullptr)
    {
        std::vector<topology::plugin_tile> tiles;
        for (const support::plugin_tile_text& each :
             support::plugin_toolbox_tiles(
                 *snapshot, backend_.caps().plugin_fixtures))
        {
            topology::plugin_tile tile;
            tile.plugin_id = each.plugin_id;
            tile.type_id = each.type_id;
            tile.label = each.label;
            tile.accessible_name = each.accessible_name;
            tile.accessible_description = each.accessible_description;
            tile.tooltip = each.tooltip;
            tile.enabled = each.enabled;
            tiles.push_back(std::move(tile));
        }
        toolbox_->set_plugin_tiles(std::move(tiles));
    }
    // The ports that a plugin provides, on the canvas and in the Inspector.
    auto parts = support::describe_port_parts(backend_.ports(),
                                              backend_.snapshot(), *snapshot);
    support::warn_of_equipment(parts, backend_);
    if (topology_ != nullptr)
        topology_->set_plugin_parts(parts);
    if (inspector_panel_ != nullptr)
        inspector_panel_->set_plugin_parts(parts);
    // What decodes each port: its line in the list and on the canvas.
    const bool can_decode = support::decode_availability_of(*snapshot).shown;
    QHash<vss::endpoint_id, QString> decoding;
    for (const port_view& port : backend_.ports())
    {
        QStringList names;
        for (const support::decoder_in_use& each :
             support::decoders_reading(*snapshot, port.name))
            names << each.type_name;
        for (const support::analysis_tool& each :
             support::analysis_tools_for(*snapshot, port.name))
        {
            if (each.on)
                names << each.choice.type_name;
        }
        if (!names.isEmpty())
            decoding.insert(port.id, names.join(QStringLiteral(", ")));
    }
    if (topology_ != nullptr)
        topology_->set_decoding(decoding);
    if (ports_panel_ != nullptr)
        ports_panel_->set_decoding(std::move(decoding), can_decode);
    // The plugins this setup uses, for the notice about one that stopped.
    QStringList used;
    for (const auto& part : parts)
        used << part.plugin_id;
    plugin_notice_->set_used_plugins(used);
    // The tabs of the panels that plugins declare.
    sync_plugin_docks();
}

void ShellWindow::make_plugin_fixture_instances()
{
    VSS_PROFILE_ZONE("gui.shell.fixture_instances");
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr || !backend_.caps().plugin_fixtures)
        return;
    const plugin_snapshot_ptr snapshot = host->snapshot();
    if (!snapshot)
        return;
    // Only the types Studio can make by naming the port, and only where the
    // plugin has room for one more instance.  A part whose plugin is not
    // installed, is switched off or cannot run keeps its note on the port, and
    // nothing here says otherwise.  Undoing such a placement on the canvas
    // takes the instance back, so the room rule is about the setups that came
    // before, not about one that was undone.
    const vss::config::document setup = backend_.snapshot();
    support::ask_fixture_instances(*host, *snapshot, setup.ports);
}

void ShellWindow::handle_part_action(const QString& plugin_id, int action)
{
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return;
    const plugin_snapshot_ptr snapshot = host->snapshot();
    const plugin_view* plugin = nullptr;
    if (snapshot)
    {
        for (const plugin_view& each : snapshot->plugins)
        {
            if (each.id == plugin_id &&
                (plugin == nullptr || plugin->state == plugin_state::not_used))
                plugin = &each;
        }
    }
    switch (static_cast<part_action>(action))
    {
    case part_action::none:
        break;
    case part_action::switch_on:
        if (plugin != nullptr)
            host->set_enabled(plugin->id, plugin->hash, true);
        break;
    case part_action::review_and_decide:
        open_plugins(plugin_id, plugin != nullptr ? plugin->folder : QString(),
                     true);
        break;
    case part_action::show_in_plugins:
        open_plugins(plugin_id, plugin != nullptr ? plugin->folder : QString());
        break;
    case part_action::licence:
        open_licence();
        break;
    case part_action::start_again:
        host->start_again(plugin_id);
        break;
    }
}

void ShellWindow::connect_backend()
{
    connect(&backend_, &StudioBackend::ports_changed, this,
            [this] { update_lost_banner(); });
    connect(&backend_, &StudioBackend::ports_changed, this,
            &ShellWindow::on_backend_changed);
    connect(&backend_, &StudioBackend::links_changed, this,
            &ShellWindow::on_backend_changed);
    connect(&backend_, &StudioBackend::stats_changed, this,
            [this]
            {
                VSS_PROFILE_ZONE("gui.shell.on_stats_changed");
                status_->refresh();
            });
    connect(&backend_, &StudioBackend::lines_changed, this,
            [this](vss::endpoint_id) { status_->refresh(); });
    connect(&backend_, &StudioBackend::batch_ready, this,
            [this](const event_batch& events)
            {
                VSS_PROFILE_ZONE("gui.shell.batch_support_log");
                support_log_.append(events);
            });
    connect(&backend_, &StudioBackend::batch_ready, this,
            [this](const event_batch& events)
            {
                VSS_PROFILE_ZONE("gui.shell.batch_event_log");
                if (event_log_ != nullptr)
                    event_log_->append(events);
            });
    connect(&backend_, &StudioBackend::batch_ready, this,
            [this](const event_batch& events)
            {
                VSS_PROFILE_ZONE("gui.shell.batch_plot");
                // Behind another tab it still records; a closed one does not.
                if (plot_dock_->isHidden())
                    plot_->skip_traffic(events);
                else
                    plot_->append(events);
            });
}

void ShellWindow::on_backend_changed()
{
    VSS_PROFILE_ZONE("gui.shell.on_backend_changed");
    if (canvas_ != nullptr && canvas_->in_batch())
        return;
    // A port that is added or removed has an identity the history cannot
    // restore, so the history only ever describes the ports it was made on.
    std::vector<vss::endpoint_id> ports;
    for (const auto& port : backend_.ports())
        ports.push_back(port.id);
    std::sort(ports.begin(), ports.end());
    if (ports != history_ports_)
    {
        history_ports_ = std::move(ports);
        undo_.clear();
    }
    if (!backend_.ports().empty())
        launcher_forced_ = false;
    QString signature;
    {
        VSS_PROFILE_ZONE("gui.shell.document_signature");
        signature = document_signature();
    }
    if (!loading_ && signature != last_signature_)
        set_dirty(true);
    last_signature_ = std::move(signature);
    {
        VSS_PROFILE_ZONE("gui.shell.status_refresh");
        status_->refresh();
    }
    {
        VSS_PROFILE_ZONE("gui.shell.update_content");
        update_content();
    }
    {
        VSS_PROFILE_ZONE("gui.shell.update_owner_bar");
        update_owner_bar();
    }
    if (json_editor_ != nullptr)
    {
        VSS_PROFILE_ZONE("gui.shell.json_reload");
        json_editor_->reload_if_clean();
    }
    validate_selection();
    {
        VSS_PROFILE_ZONE("gui.shell.update_dock_titles");
        update_dock_titles();
    }
    {
        VSS_PROFILE_ZONE("gui.shell.update_actions");
        update_actions();
    }
    update_resume_banner();
    {
        VSS_PROFILE_ZONE("gui.shell.update_tray");
        update_tray();
    }
    schedule_running_save();
}

void ShellWindow::on_level_changed(bool advanced)
{
    registry_.set_level(level_.level());
    if (advanced_action_ != nullptr)
    {
        const QSignalBlocker blocker(advanced_action_);
        advanced_action_->setChecked(advanced);
    }
    status_->set_advanced(advanced);
    sync_canvas_editing();
    if (ports_panel_ != nullptr)
        ports_panel_->set_advanced(advanced);
    if (inspector_panel_ != nullptr)
        inspector_panel_->set_advanced(advanced);
    if (send_panel_ != nullptr)
        send_panel_->set_advanced(advanced);
    if (monitor_panel_ != nullptr)
        monitor_panel_->set_advanced(advanced);
    if (send_dock_ != nullptr)
    {
        const int base =
            Theme::instance().metric(QStringLiteral("layout.send.default"));
        // The "Sending from" line is 24 high; Advanced adds the repeat and
        // saved-sends rows, and a line for a running repeat.
        send_dock_->setMinimumHeight(advanced ? base + 24 + 68 + 30
                                              : base + 24);
    }
    if (monitor_dock_ != nullptr)
    {
        const int base =
            Theme::instance().metric(QStringLiteral("layout.monitor.default"));
        monitor_dock_->setMinimumHeight(advanced ? base + 34 : base);
    }
    update_dock_titles();
    update_content();
    update_owner_bar();
    update_actions();
}

void ShellWindow::update_level_ui()
{
    status_->set_advanced(level_.advanced());
}

QAction* ShellWindow::pane_action(const QDockWidget* dock) const
{
    if (dock == ports_dock_)
        return ports_action_;
    if (dock == inspector_dock_)
        return inspector_action_;
    if (dock == send_dock_)
        return send_action_;
    if (dock == monitor_dock_)
        return monitor_action_;
    if (dock == links_dock_)
        return links_action_;
    if (dock == plot_dock_)
        return plot_action_;
    if (dock == log_dock_)
        return log_action_;
    if (dock == json_dock_)
        return json_action_;
    for (const plugin_panel_entry& each : plugin_panels_)
    {
        if (each.dock == dock)
            return plugin_panel_actions_.value(each.key, nullptr);
    }
    return nullptr;
}

bool ShellWindow::raise_if_behind(QDockWidget* dock)
{
    // Choosing an open pane that is a tab behind another brings it to the
    // front; it closes only when it is already showing.
    if (dock == nullptr || dock->isHidden() || dock->isFloating() ||
        !level_.advanced() || tabifiedDockWidgets(dock).isEmpty() ||
        !dock->visibleRegion().isEmpty())
        return false;
    if (QAction* action = pane_action(dock))
    {
        const QSignalBlocker blocker(action);
        action->setChecked(true);
    }
    dock->raise();
    return true;
}

void ShellWindow::show_pane(QDockWidget* dock)
{
    if (dock == nullptr)
        return;
    if (QAction* action = pane_action(dock))
    {
        const QSignalBlocker blocker(action);
        action->setChecked(true);
    }
    dock->show();
    dock->raise();
}

void ShellWindow::hide_all_docks()
{
    // The shell hides the panes for Simple mode and the launcher; that is not
    // the user closing them, so the View menu keeps its check marks.
    shell_hiding_docks_ = true;
    for (QDockWidget* dock :
         {ports_dock_, inspector_dock_, send_dock_, monitor_dock_, links_dock_,
          plot_dock_, log_dock_, json_dock_, debug_dock_})
    {
        if (dock != nullptr)
            dock->hide();
    }
    for (const plugin_panel_entry& each : plugin_panels_)
    {
        if (each.dock != nullptr)
            each.dock->hide();
    }
    shell_hiding_docks_ = false;
}

void ShellWindow::update_content()
{
    if (!level_.advanced())
    {
        central_->setCurrentWidget(simple_page_);
        hide_all_docks();
        sync_selection();
        status_->refresh();
        return;
    }
    // Advanced mode builds on the canvas, so an empty setup shows the empty
    // canvas with its toolbox; the launcher appears only from View, Show
    // launcher.
    if (launcher_forced_)
    {
        central_->setCurrentWidget(launcher_);
        launcher_->refresh();
        hide_all_docks();
    }
    else
    {
        central_->setCurrentWidget(workspace_);
        refresh_topology();
        for (QDockWidget* dock : {ports_dock_, inspector_dock_, send_dock_})
        {
            QAction* action = pane_action(dock);
            if (dock != nullptr)
                dock->setVisible(action == nullptr || action->isChecked());
        }
        // The Monitor stays closed if the user closed it.
        if (monitor_dock_ != nullptr)
            monitor_dock_->setVisible(monitor_action_ == nullptr ||
                                      monitor_action_->isChecked());
        const bool links_shown =
            links_action_ != nullptr && links_action_->isChecked();
        if (links_dock_ != nullptr)
            links_dock_->setVisible(links_shown);
        sync_advanced_docks();
    }
    sync_selection();
    status_->refresh();
}

void ShellWindow::update_lost_banner()
{
    if (lost_banner_ == nullptr)
        return;
    const bool lost =
        backend_.caps().recreate_ports && !backend_.lost_ports().empty();
    lost_banner_->setVisible(lost);
    update_tray();
}

void ShellWindow::recreate_lost_ports()
{
    if (recreate_thread_ != nullptr || lost_banner_ == nullptr)
        return;

    // Making a port takes a second or two, so it runs off the GUI thread.
    if (lost_banner_->action_button() != nullptr)
        lost_banner_->action_button()->setEnabled(false);
    auto outcome = std::make_shared<vss::result<std::size_t>>(
        vss::make_error_code(vss::errc::unsupported));
    recreate_thread_ = QThread::create(
        [this, outcome] { *outcome = backend_.recreate_lost_ports(); });
    connect(recreate_thread_, &QThread::finished, this,
            [this, outcome]
            {
                recreate_thread_->deleteLater();
                recreate_thread_ = nullptr;
                if (lost_banner_->action_button() != nullptr)
                    lost_banner_->action_button()->setEnabled(true);
                backend_.refresh();
                update_lost_banner();
                const QString text =
                    *outcome ? tr("Ports recreated.")
                             : tr("Could not recreate every port: %1")
                                   .arg(error_text(outcome->error()));
                status_->showMessage(text, 6000);
                log_local(text);
            });
    recreate_thread_->start();
}

void ShellWindow::update_title()
{
    QString name = title_override_.isEmpty() ? document_name(document_path_)
                                             : title_override_;
    if (dirty_)
        name += QLatin1Char('*');
    setWindowTitle(tr("%1 - Virtual Serial Studio").arg(name));
    if (json_editor_ != nullptr)
        json_editor_->set_document_path(document_path_);
    // The saved setup's name and the unsaved mark are part of what the
    // running setup keeps.
    schedule_running_save();
}

void ShellWindow::update_actions()
{
    registry_.refresh();
    update_undo_actions();
    update_title();
}

void ShellWindow::update_undo_actions()
{
    const bool supported = backend_.caps().undo;
    const struct
    {
        const char* id = nullptr;
        QString plain;
        QString with_step;
        QString step;
    } labels[] = {{"edit.undo", tr("Undo"), tr("Undo %1"), undo_.undo_text()},
                  {"edit.redo", tr("Redo"), tr("Redo %1"), undo_.redo_text()}};
    for (const auto& label : labels)
    {
        QAction* action = registry_.action(QString::fromLatin1(label.id));
        if (action == nullptr)
            continue;
        action->setText(label.step.isEmpty() ? label.plain
                                             : label.with_step.arg(label.step));
        action->setToolTip(supported ? action->text()
                                     : tr("Not available in this build"));
        action->setStatusTip(supported
                                 ? tr("Reverses connecting or removing a link, "
                                      "changing an owner and renaming a port.")
                                 : tr("This build cannot reverse changes."));
    }
}

void ShellWindow::undo_last()
{
    const QString text = undo_.undo_text();
    const QStringList before = place_names_in(backend_);
    const bool undone = undo_.undo();
    give_back_plugins(before);
    if (undone)
        status_->showMessage(tr("Undid %1.").arg(text), 4000);
    else if (!text.isEmpty())
        status_->showMessage(
            tr("Could not undo %1. The setup has changed since.").arg(text),
            6000);
}

void ShellWindow::redo_last()
{
    const QString text = undo_.redo_text();
    const QStringList before = place_names_in(backend_);
    const bool redone = undo_.redo();
    give_back_plugins(before);
    if (redone)
        status_->showMessage(tr("Redid %1.").arg(text), 4000);
    else if (!text.isEmpty())
        status_->showMessage(
            tr("Could not redo %1. The setup has changed since.").arg(text),
            6000);
}

void ShellWindow::give_back_plugins(const QStringList& before)
{
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return;
    QStringList back = place_names_in(backend_);
    back.removeIf([&before](const QString& name)
                  { return before.contains(name); });
    host->places_came_back(back);
}

void ShellWindow::update_status()
{
    status_->refresh();
}

void ShellWindow::update_dock_titles()
{
    if (ports_dock_ == nullptr)
        return;
    const auto ports = backend_.ports();
    ports_dock_->setWindowTitle(
        tr("Ports %1").arg(static_cast<qulonglong>(ports.size())));
}

QString ShellWindow::document_signature() const
{
    // What the saved setup holds, so that a change to any of it marks the
    // setup changed: a link's settings and a port's serial settings change a
    // link or port in place, and its id, name and ports stay.
    QStringList parts;
    for (const auto& port : backend_.ports())
    {
        const vss::serial_settings& serial = port.serial;
        parts << QStringLiteral("P%1:%2:%3:%4:%5")
                     .arg(static_cast<qulonglong>(port.id))
                     .arg(port.name, port.path)
                     .arg(static_cast<int>(port.kind))
                     .arg(QStringLiteral("%1/%2/%3/%4/%5/%6/%7/%8")
                              .arg(serial.baud_rate)
                              .arg(serial.data_bits)
                              .arg(static_cast<int>(serial.parity))
                              .arg(static_cast<int>(serial.stop_bits))
                              .arg(static_cast<int>(serial.flow_control))
                              .arg(static_cast<qlonglong>(
                                  serial.read_timeout.count()))
                              .arg(static_cast<qlonglong>(
                                  serial.write_timeout.count()))
                              .arg(serial.exclusive ? 1 : 0) +
                          (serial.follow_program ? QStringLiteral("/F")
                                                 : QString()));
    }
    for (const auto& link : backend_.links())
    {
        QStringList sources;
        QStringList targets;
        for (const auto id : link.sources)
            sources << QString::number(static_cast<qulonglong>(id));
        for (const auto id : link.targets)
            targets << QString::number(static_cast<qulonglong>(id));
        const vss::link_options& options = link.options;
        const vss::half_duplex_options& line = options.half_duplex;
        parts << QStringLiteral("L%1:%2:%3:%4:%5:%6:%7")
                     .arg(static_cast<qulonglong>(link.id))
                     .arg(static_cast<int>(link.shape))
                     .arg(static_cast<int>(link.mode))
                     .arg(static_cast<qulonglong>(link.owner))
                     .arg(sources.join(QLatin1Char(',')),
                          targets.join(QLatin1Char(',')))
                     .arg(QStringLiteral("%1/%2/%3/%4/%5/%6/%7/%8/%9/%10/%11/%12")
                              .arg(options.delay_ms)
                              .arg(options.jitter_ms)
                              .arg(static_cast<int>(options.policy))
                              .arg(options.emulate_modem_lines ? 1 : 0)
                              .arg(line.enabled ? 1 : 0)
                              .arg(line.bit_rate)
                              .arg(line.turnaround_ms)
                              .arg(static_cast<int>(line.on_collision))
                              .arg(line.rts_gating ? 1 : 0)
                              .arg(options.wire_timing.enabled ? 1 : 0)
                              .arg(options.wire_timing.bit_rate)
                              .arg(options.wire_timing.framing
                                       ? QString::fromStdString(vss::to_text(
                                             *options.wire_timing.framing))
                                       : QString()));
        const vss::modem_wiring& wires = options.wiring;
        if (wires != vss::modem_wiring{})
        {
            QString drawn =
                QStringLiteral("W%1:").arg(static_cast<qulonglong>(link.id));
            for (const bool wire :
                 {wires.dtr_to_dsr, wires.dtr_to_cts, wires.dtr_to_dcd,
                  wires.dtr_to_ri, wires.rts_to_dsr, wires.rts_to_cts,
                  wires.rts_to_dcd, wires.rts_to_ri})
                drawn += QLatin1Char(wire ? '1' : '0');
            parts << drawn;
        }
    }
    const auto notes = backend_.window_notes();
    for (const auto& place : notes.diagram)
        parts << QStringLiteral("D%1:%2:%3")
                     .arg(QString::fromStdString(place.port))
                     .arg(place.x)
                     .arg(place.y);
    for (const auto& job : notes.jobs)
        parts << QStringLiteral("J%1:%2:%3:%4")
                     .arg(QString::fromStdString(job.port),
                          QString::fromStdString(job.name))
                     .arg(job.type_here ? 1 : 0)
                     .arg(job.show_data ? 1 : 0);
    parts.sort();
    return parts.join(QLatin1Char('|'));
}

void ShellWindow::remove_selected_port()
{
    remove_port(selection_.port());
}

void ShellWindow::copy_selected_port()
{
    const vss::endpoint_id id = selection_.port();
    if (id == 0)
        return;
    const auto port = backend_.port(id);
    if (!port || port->path.isEmpty())
        return;
    QApplication::clipboard()->setText(port->path);
    status_->showMessage(tr("Copied %1.").arg(port->path), 2500);
}

void ShellWindow::inspect_port(vss::endpoint_id id)
{
    // The same port chosen again changes nothing in the selection, so the
    // Inspector is read again here: it shows the port in whatever state it is
    // in, connecting, open or failed, and is brought forward.
    selection_.select_port(id);
    inspector_panel_->set_selected_port(id);
    focus_inspector();
}

void ShellWindow::focus_inspector()
{
    if (inspector_dock_ == nullptr)
        return;
    show_pane(inspector_dock_);
    inspector_panel_->setFocus(Qt::ShortcutFocusReason);
}

void ShellWindow::apply_compact()
{
    const bool compact = width() < 1100 || height() < 700;
    if (compact == compact_)
        return;
    compact_ = compact;
    VSS_PROFILE_ZONE("gui.shell.apply_compact");

    // In a small window the controls of the Monitor need the whole width.
    setCorner(Qt::BottomRightCorner,
              compact ? Qt::BottomDockWidgetArea : Qt::RightDockWidgetArea);
    update_toolbar_style();
    // Two short panes do not fit above each other in a small window. A pane
    // the user has moved is not put back by a window size change.
    if (compact && !layout_customised_ &&
        !tabifiedDockWidgets(inspector_dock_).contains(send_dock_))
    {
        tabifyDockWidget(inspector_dock_, send_dock_);
        inspector_dock_->raise();
    }
    if (ports_panel_ != nullptr)
        ports_panel_->set_compact(compact_);
    apply_dock_sizes();
}

void ShellWindow::show_launcher()
{
    if (!level_.advanced())
    {
        simple_page_->show_jobs();
        update_content();
        return;
    }
    launcher_forced_ = true;
    update_content();
}

void ShellWindow::show_workspace()
{
    launcher_forced_ = false;
    update_content();
}

void ShellWindow::open_palette()
{
    CommandPalette palette(registry_, level_, this);
    if (!search_->text().trimmed().isEmpty())
        palette.set_query(search_->text());
    palette.exec();
    search_->clear();
    status_->refresh();
}

void ShellWindow::open_connect_ports()
{
    ConnectPortsDialog dialog(backend_, selection_.port(), level_.advanced(),
                              this);
    connect(&dialog, &ConnectPortsDialog::advanced_requested, this,
            [this, &dialog]
            {
                level_.set_advanced(true);
                dialog.set_advanced(true);
            });
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (const auto created = dialog.created_link())
    {
        if (const auto made = backend_.link(*created))
            undo_.push(connect_step(backend_, *made, tr("Connect ports")));
    }
    status_->refresh();
    if (!dialog.result_summary().isEmpty())
        ToastManager::instance().show(this, dialog.result_summary());
}

void ShellWindow::open_share_wizard()
{
    if (!backend_.caps().share)
    {
        status_->showMessage(tr("Sharing is not available in this build."),
                             4000);
        return;
    }
    ShareWizard wizard(backend_, level_.advanced(), this);
    connect(&wizard, &ShareWizard::advanced_requested, this,
            [this, &wizard]
            {
                level_.set_advanced(true);
                wizard.set_advanced(true);
            });
    connect(&wizard, &ShareWizard::open_monitor_requested, this,
            [this] { show_monitor(); });
    // A failed share is rolled back by the engine, but its transient
    // endpoint signals must not mark the setup dirty.
    loading_ = true;
    wizard.exec();
    loading_ = false;
    if (wizard.listener_count() > 0)
        set_dirty(true);
    status_->refresh();
}

void ShellWindow::open_network_endpoint()
{
    open_network_endpoint_for(selection_.port(), true);
}

void ShellWindow::open_bus_with(vss::endpoint_id port)
{
    ConnectPortsDialog dialog(backend_, port, level_.advanced(), this);
    dialog.set_mode(ConnectPortsDialog::mode::bus);
    connect(&dialog, &ConnectPortsDialog::advanced_requested, this,
            [this, &dialog]
            {
                level_.set_advanced(true);
                dialog.set_advanced(true);
            });
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (const auto created = dialog.created_link())
    {
        if (const auto made = backend_.link(*created))
            undo_.push(connect_step(backend_, *made, tr("Connect ports")));
    }
    status_->refresh();
    if (!dialog.result_summary().isEmpty())
        ToastManager::instance().show(this, dialog.result_summary());
}

void ShellWindow::open_network_endpoint_for(vss::endpoint_id port, bool server)
{
    if (!backend_.caps().bridge)
    {
        status_->showMessage(tr("Networking is not available in this build."),
                             4000);
        return;
    }
    NetworkEndpointDialog dialog(backend_, level_.advanced(), port, this);
    // The menu of a port says which role it wants; the toolbar's default is
    // the server, which the dialog starts on where the build has one.
    dialog.set_role(server ? network_role::server : network_role::client);
    connect(&dialog, &NetworkEndpointDialog::advanced_requested, this,
            [this, &dialog]
            {
                level_.set_advanced(true);
                dialog.set_advanced(true);
            });
    // A failed bridge is rolled back by the engine; do not dirty the setup
    // from the transient endpoint signals.
    loading_ = true;
    const int accepted = dialog.exec();
    loading_ = false;
    if (accepted != QDialog::Accepted)
        return;
    set_dirty(true);
    status_->refresh();
    ToastManager::instance().show(
        this, tr("Bridge is running on port %1.").arg(dialog.result_port()),
        tr("Open monitor"), [this] { show_monitor(); });
}

bool ShellWindow::setup_busy() const
{
    return apply_work_.busy() ||
           (json_editor_ != nullptr && json_editor_->busy());
}

void ShellWindow::apply_in_background(
    vss::config::document document, bool replace,
    std::function<void(const vss::result<void>&, failed_apply)> finished)
{
    if (setup_busy())
        return;
    struct outcome
    {
        vss::config::document document;
        vss::config::document before;
        std::vector<std::uint64_t> port_ids;
        std::vector<std::uint64_t> link_ids;
        vss::error_code error;
    };
    auto state = std::make_shared<outcome>();
    state->document = std::move(document);
    // What runs now, to see after a failure whether it was put back whole.
    if (replace)
    {
        state->before = backend_.snapshot();
        state->port_ids = sorted_ids(backend_.ports());
        state->link_ids = sorted_ids(backend_.links());
    }

    // Nothing in the window may change the setup while the engine works on
    // it, and the changes it makes meanwhile are not the user's edits.
    loading_ = true;
    const QList<QWidget*> locked = [this]
    {
        QList<QWidget*> widgets;
        widgets.push_back(centralWidget());
        widgets.push_back(menuBar());
        for (auto* dock : findChildren<QDockWidget*>())
            widgets.push_back(dock);
        return widgets;
    }();
    for (QWidget* widget : locked)
    {
        if (widget != nullptr)
            widget->setEnabled(false);
    }
    if (apply_bar_ == nullptr)
    {
        apply_bar_ = new QProgressBar(status_);
        apply_bar_->setRange(0, 0);
        apply_bar_->setTextVisible(false);
        apply_bar_->setFixedWidth(160);
        apply_bar_->setAccessibleName(tr("Progress"));
        status_->addPermanentWidget(apply_bar_);
    }
    apply_bar_->setVisible(true);
    status_->showMessage(
        tr("Setting up. Windows installs each new port, which can take up to "
           "a minute."));

    apply_work_.start(
        [this, state, replace]
        {
            const auto applied = replace
                                     ? backend_.replace(state->document)
                                     : backend_.apply(state->document, true);
            if (!applied)
                state->error = applied.error();
        },
        [this, state, replace,
         locked = QList<QPointer<QWidget>>(locked.begin(), locked.end()),
         finished = std::move(finished)]
        {
            for (const auto& widget : locked)
            {
                if (widget != nullptr)
                    widget->setEnabled(true);
            }
            apply_bar_->setVisible(false);
            status_->clearMessage();
            loading_ = false;
            backend_.refresh();
            // A setup says which plugin provides what at its ports.  Ask the
            // plugin for the instance of a fixture part it can run here, so
            // that opening a setup makes the fixture run at its port.  What
            // cannot be made keeps the note it already shows.
            if (!state->error)
                make_plugin_fixture_instances();
            if (!state->error || !replace)
            {
                finished(state->error ? vss::result<void>(state->error)
                                      : vss::result<void>{},
                         failed_apply::untouched);
                return;
            }
            // A replace that failed puts back what it removed as far as it
            // can.  When what runs is no longer the setup that was open, the
            // title must not say it is; when it is the same setup but some of
            // it was stopped and started again, it was not left unchanged.
            failed_apply left = failed_apply::untouched;
            if (!same_setup(backend_.snapshot(), state->before))
                left = failed_apply::different;
            else if (sorted_ids(backend_.ports()) != state->port_ids ||
                     sorted_ids(backend_.links()) != state->link_ids)
                left = failed_apply::remade;
            if (left == failed_apply::different)
            {
                last_signature_ = document_signature();
                set_dirty(true);
                update_title();
            }
            finished(state->error, left);
        });
}

void ShellWindow::open_templates()
{
    if (setup_busy() || !confirm_discard())
        return;

    TemplatesDialog dialog(backend_, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const auto document = dialog.result_document();
    if (!document)
        return;

    apply_in_background(
        *document, true,
        [this, title = dialog.result_title(),
         is_template = dialog.result_is_template(),
         path = dialog.result_path()](const vss::result<void>& applied,
                                      failed_apply left)
        {
            if (!applied)
            {
                // Say only what is true: nothing was changed only when
                // nothing was touched.
                const QString text =
                    left == failed_apply::different
                        ? tr("Not everything that was running could be put "
                             "back, so the setup is marked as changed.")
                    : left == failed_apply::remade
                        ? tr("The setup needs a device or network endpoint "
                             "that is not available on this PC. Check the "
                             "device, then try again.")
                        : tr("The setup needs a device or network endpoint "
                             "that is not available on this PC. Nothing was "
                             "changed. Check the device, then try again.");
                ErrorDialog error(tr("Could not open %1").arg(title), text,
                                  error_text(applied.error()), this);
                error.exec();
                status_->refresh();
                return;
            }

            if (is_template)
            {
                document_path_.clear();
                title_override_ = title;
                set_dirty(true);
            }
            else
            {
                document_path_ = path;
                title_override_.clear();
                set_dirty(false);
                const auto ports = backend_.ports();
                const auto links = backend_.links();
                add_recent(document_path_,
                           tr("%1 ports, %2 links")
                               .arg(static_cast<qulonglong>(ports.size()))
                               .arg(static_cast<qulonglong>(links.size())));
            }
            show_workspace();
            update_title();
            status_->refresh();
        });
}

void ShellWindow::show_monitor()
{
    if (monitor_dock_ == nullptr)
        return;
    monitor_dock_->show();
    monitor_dock_->raise();
    if (monitor_action_ != nullptr)
    {
        const QSignalBlocker blocker(monitor_action_);
        monitor_action_->setChecked(true);
    }
}

void ShellWindow::show_send()
{
    if (send_dock_ == nullptr)
        return;
    show_pane(send_dock_);
}

port_menu_state ShellWindow::port_menu_state_for(vss::endpoint_id id) const
{
    VSS_PROFILE_ZONE("gui.shell.port_menu_state");
    port_menu_state state;
    state.advanced = level_.advanced();
    state.script_available = backend_.caps().port_scripts;
    state.repeating = send_panel_ != nullptr && send_panel_->repeating() &&
                      send_panel_->repeat_port() == id;
    if (behaviours_ != nullptr && behaviours_->is_fixture(id))
    {
        // The fixture behaviours are an Advanced control, like the fixture
        // itself.
        state.fixture = state.advanced;
        state.generating = behaviours_->generating(id);
        state.echoing = behaviours_->echoing(id);
        state.echo_available = behaviours_->echo_available();
    }
    // "Decode as..." is shown while a plugin with a decoder is on. When none
    // can be used now it is disabled and says why.
    if (state.advanced)
    {
        if (PluginBackend* host = backend_.plugin_backend(); host != nullptr)
        {
            if (const plugin_snapshot_ptr snapshot = host->snapshot())
            {
                const support::decode_availability available =
                    support::decode_availability_of(*snapshot);
                state.decode_shown = available.shown;
                state.decode_enabled = available.enabled;
                state.decode_reason = available.reason;
                const auto port = backend_.port(id);
                const QString name = port ? port->name : QString();
                QStringList decoded;
                for (const support::decoder_in_use& each :
                     support::decoders_reading(*snapshot, name))
                    decoded << each.type_name;
                state.decoded_as = decoded.join(QStringLiteral(", "));
                for (const support::analysis_tool& each :
                     support::analysis_tools_for(*snapshot, name))
                {
                    port_menu_tool tool;
                    tool.plugin_id = each.choice.plugin_id;
                    tool.type_id = each.choice.type_id;
                    tool.panel_id = each.panel_id;
                    tool.name = each.choice.type_name;
                    tool.reason = each.choice.reason;
                    tool.on = each.on;
                    if (each.on)
                        tool.line = support::tool_finding(*snapshot, each);
                    if (tool.line.isEmpty())
                        tool.line = support::tool_purpose(each.choice);
                    state.tools.push_back(std::move(tool));
                }
            }
        }
        if (!state.tools.empty())
        {
            ShellWindow* const self = const_cast<ShellWindow*>(this);
            state.tool_chosen =
                [self, id](const port_menu_tool& tool, bool open)
            {
                const auto port = self->backend_.port(id);
                if (!port)
                    return;
                if (open)
                    self->open_tool(tool.plugin_id, tool.panel_id, port->name);
                else
                    self->switch_tool(tool.plugin_id, tool.type_id, port->name,
                                      !tool.on);
            };
        }
        // The entries that the panels of plugins add for a port.
        const auto here = backend_.port(id);
        state.panel_entries =
            panel_menu_entries(false, here ? here->name : QString());
        if (!state.panel_entries.empty())
        {
            // The menu is made from a const question, and the entry acts on
            // the window it came from.
            ShellWindow* const self = const_cast<ShellWindow*>(this);
            state.panel_chosen = [self, id](const panel_menu_entry& entry)
            {
                const auto port = self->backend_.port(id);
                if (port)
                    self->run_panel_place(entry, port->name);
            };
        }
    }
    return state;
}

QString ShellWindow::link_place(vss::link_id id) const
{
    for (const link_view& link : backend_.links())
    {
        if (link.id != id)
            continue;
        return link_place_name(link,
                               [this](vss::endpoint_id port) -> QString
                               {
                                   const auto found = backend_.port(port);
                                   return found ? found->name : QString();
                               });
    }
    return {};
}

std::vector<panel_menu_entry>
ShellWindow::panel_menu_entries(bool for_link, const QString& place) const
{
    std::vector<panel_menu_entry> out;
    if (!level_.advanced())
        return out;
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return out;
    const plugin_snapshot_ptr snapshot = host->snapshot();
    if (!snapshot)
        return out;
    for (support::place_panel_entry& each :
         support::panel_entries_for(*snapshot, for_link, place))
        out.push_back(std::move(each.entry));
    return out;
}

void ShellWindow::run_panel_place(const panel_menu_entry& entry,
                                  const QString& place)
{
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return;
    open_plugin_panel(entry.plugin_id, entry.panel_id);
    // The panel is open now, so the plugin has been told so before this event.
    if (plugin_panel_dock(entry.plugin_id, entry.panel_id) == nullptr)
        return;
    support::PluginPanel* page =
        plugin_panel_page(entry.plugin_id, entry.panel_id);
    if (page != nullptr && page->show_tool_place(place))
        return;
    host->panel_event(entry.plugin_id, entry.panel_id,
                      plugin_panel_event_kind::place, entry.action_id,
                      QJsonArray{place}, {});
}

namespace
{

/// What names a panel in the lists of the window and in the settings.
QString panel_key(const QString& plugin_id, const QString& panel_id)
{
    return plugin_id + QLatin1Char('/') + panel_id;
}

} // namespace

void ShellWindow::switch_tool(const QString& plugin_id, const QString& type_id,
                              const QString& place, bool on)
{
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return;
    const plugin_snapshot_ptr snapshot = host->snapshot();
    if (!snapshot)
        return;
    for (const support::analysis_tool& each :
         support::analysis_tools_for(*snapshot, place))
    {
        if (each.choice.plugin_id != plugin_id ||
            each.choice.type_id != type_id || each.on == on)
            continue;
        support::switch_analysis(*host, *snapshot, plugin_id, type_id, place,
                                 on);
        if (on)
        {
            // The tab stays for as long as the tool is on.
            const QString key = panel_key(plugin_id, each.panel_id);
            if (!each.panel_id.isEmpty() && !used_panels_.contains(key))
                expected_panels_.insert(key);
            open_tool(plugin_id, each.panel_id, place);
        }
        status_->showMessage(
            on ? tr("%1 is on for %2.").arg(each.choice.type_name, place)
               : tr("%1 is off for %2.").arg(each.choice.type_name, place),
            5000);
        return;
    }
}

void ShellWindow::open_tool(const QString& plugin_id, const QString& panel_id,
                            const QString& place)
{
    if (panel_id.isEmpty())
        return;
    open_plugin_panel(plugin_id, panel_id);
    if (support::PluginPanel* page = plugin_panel_page(plugin_id, panel_id))
        page->show_tool_place(place);
}

void ShellWindow::change_decoder_settings(const QString& plugin_id,
                                          const QString& type_id,
                                          const QString& place,
                                          quint64 instance)
{
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return;
    const plugin_snapshot_ptr snapshot = host->snapshot();
    if (!snapshot)
        return;
    const std::optional<support::decoder_to_change> found =
        support::find_decoder(*snapshot, plugin_id, type_id, instance);
    if (!found || found->choice.settings.empty())
        return;
    DecoderSettingsDialog dialog(found->choice.type_name, place,
                                 found->choice.settings, found->values,
                                 host->place_names(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    // The engine has no way to change a setting of a decoder that runs, so it
    // starts again.
    host->remove_instance(plugin_id, instance);
    support::start_decoder(*host, found->choice, place, dialog.values());
    status_->showMessage(tr("%1 started again on %2 with the new settings.")
                             .arg(found->choice.type_name, place),
                         5000);
}

void ShellWindow::open_in_monitor(vss::endpoint_id id)
{
    const auto port = backend_.port(id);
    show_monitor();
    const bool only = monitor_panel_->show_only_port(id);
    if (!port)
        return;
    status_->showMessage(
        only ? tr("The Monitor shows only %1. Choose All ports in its port "
                  "filter to see every port.")
                   .arg(port->name)
             : tr("The Monitor shows %1.").arg(port->name),
        6000);
}

void ShellWindow::show_decode(vss::endpoint_id id,
                              const QString& replace_plugin,
                              quint64 replace_instance)
{
    PluginBackend* host = backend_.plugin_backend();
    const auto port = backend_.port(id);
    if (host == nullptr || !port)
        return;
    const plugin_snapshot_ptr snapshot = host->snapshot();
    if (!snapshot)
        return;
    decode_question question;
    question.place = port->name;
    if (port->kind == vss::endpoint_kind::physical ||
        port->kind == vss::endpoint_kind::rfc2217)
        question.line = serial_short_label(port->serial);
    question.choices = support::decoder_choices_for(
        *snapshot, port->name, replace_plugin, replace_instance);
    question.places = host->place_names();
    QSettings settings;
    question.used_before =
        settings.value(QLatin1String(kDecodersUsed)).toStringList();
    for (const support::decoder_in_use& each :
         support::decoders_reading(*snapshot, port->name))
    {
        if (replace_instance == 0 || each.plugin_id != replace_plugin ||
            each.instance != replace_instance)
            continue;
        question.current = each.plugin_id + QLatin1Char('/') + each.type_id;
        question.current_values = each.values;
    }
    // The tool that finds out what an unknown protocol is, when there is one.
    const std::optional<support::analysis_tool> detective =
        support::unknown_protocol_tool(*snapshot, port->name);
    question.can_work_out = detective.has_value();
    DecodeDialog dialog(std::move(question), this);
    const bool accepted = dialog.exec() == QDialog::Accepted;
    if (dialog.wants_work_out() && detective)
    {
        if (detective->on)
            open_tool(detective->choice.plugin_id, detective->panel_id,
                      port->name);
        else
            switch_tool(detective->choice.plugin_id, detective->choice.type_id,
                        port->name, true);
        return;
    }
    if (!accepted || dialog.chosen() == nullptr)
        return;
    const support::decoder_choice choice = *dialog.chosen();
    // "Change...": the decoder the port had goes, so that it has one.
    if (replace_instance != 0)
        host->remove_instance(replace_plugin, replace_instance);
    support::start_decoder(*host, choice, port->name, dialog.values());
    QStringList used =
        settings.value(QLatin1String(kDecodersUsed)).toStringList();
    used.removeAll(support::decoder_key(choice));
    used.prepend(support::decoder_key(choice));
    while (used.size() > kDecodersKept)
        used.removeLast();
    settings.setValue(QLatin1String(kDecodersUsed), used);
    status_->showMessage(tr("Decoding %1 as %2. The Monitor shows the frames "
                            "in its Decoded view.")
                             .arg(port->name, choice.type_name),
                         8000);
    if (monitor_panel_ == nullptr)
        return;
    monitor_panel_->show_decoded_view();
    show_monitor();
}

void ShellWindow::show_decoded()
{
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return;
    // One window, kept: a second request brings it forward.
    if (decoded_dialog_ == nullptr)
    {
        decoded_dialog_ = new support::DecodedDialog(*host, this);
        decoded_dialog_->setAttribute(Qt::WA_DeleteOnClose);
    }
    decoded_dialog_->refresh();
    decoded_dialog_->show();
    decoded_dialog_->raise();
    decoded_dialog_->activateWindow();
}

void ShellWindow::show_remote()
{
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return;
    // One window, kept: a second request brings it forward.
    if (remote_dialog_ == nullptr)
    {
        remote_dialog_ = new support::RemoteDialog(*host, this);
        remote_dialog_->setAttribute(Qt::WA_DeleteOnClose);
        connect(remote_dialog_, &support::RemoteDialog::plugins_requested, this,
                [this](const QString& plugin_id) { open_plugins(plugin_id); });
    }
    remote_dialog_->refresh_availability();
    remote_dialog_->show();
    remote_dialog_->raise();
    remote_dialog_->activateWindow();
}

void ShellWindow::run_port_action(vss::endpoint_id id, port_menu_action action)
{
    selection_.select_port(id);
    switch (action)
    {
    case port_menu_action::send_bytes:
        show_send();
        send_panel_->send_from(id);
        break;
    case port_menu_action::toggle_repeat:
        show_send();
        send_panel_->toggle_repeat(id);
        break;
    case port_menu_action::open_monitor:
        open_in_monitor(id);
        break;
    case port_menu_action::decode_as:
        show_decode(id);
        break;
    case port_menu_action::edit_script:
        show_script(id);
        break;
    case port_menu_action::toggle_generator:
        behaviours_->toggle_generator(id);
        status_->showMessage(behaviours_->generating(id)
                                 ? tr("Generator started.")
                                 : tr("Generator stopped."),
                             3000);
        break;
    case port_menu_action::toggle_echo:
        behaviours_->toggle_echo(id);
        break;
    }
}

void ShellWindow::run_job(const QString& job)
{
    if (job == QLatin1String("add"))
        show_add_port();
    else if (job == QLatin1String("pair"))
        show_add_port(true);
    else if (job == QLatin1String("attach"))
        show_attach_device();
    else if (job == QLatin1String("share"))
        open_share_wizard();
    else if (job == QLatin1String("watch"))
        show_watch();
    else if (job == QLatin1String("connect"))
    {
        open_connect_ports();
        return;
    }
    else if (job == QLatin1String("network"))
    {
        open_network_endpoint();
        return;
    }
    else if (job == QLatin1String("templates"))
    {
        open_templates();
        return;
    }
    else if (job == QLatin1String("mock"))
    {
        registry_.action(QStringLiteral("ports.mock"))->trigger();
        return;
    }
    else
        placeholder(job);
}

void ShellWindow::show_add_port(bool pair_selected)
{
    AddPortDialog dialog(backend_, level_.advanced(),
                         pair_selected ? AddPortDialog::mode::linked_pair
                                       : AddPortDialog::mode::virtual_port,
                         vss::gui::host_platform(), this);
    connect(&dialog, &AddPortDialog::advanced_requested, this,
            [this, &dialog]
            {
                level_.set_advanced(true);
                dialog.set_advanced(true);
            });
    connect(&dialog, &AddPortDialog::setup_check_requested, this,
            [this] { open_setup_check(); });
    connect(&dialog, &AddPortDialog::driver_setup_requested, this,
            [this] { open_driver_setup(); });
    if (dialog.exec() != QDialog::Accepted)
        return;

    if (dialog.wants_attach())
    {
        show_attach_device();
        return;
    }
    if (dialog.created_ports().isEmpty())
        return;
    const auto pair = dialog.pair_result();
    if (!pair)
    {
        show_port_ready(dialog.created_ports().first(),
                        dialog.created_kind_token());
        return;
    }

    selection_.select_port(pair->first);
    update_actions();
    status_->showMessage(
        tr("Linked pair created. Program A opens %1; Program B opens %2.")
            .arg(pair->first_path, pair->second_path),
        8000);
}

void ShellWindow::show_pair()
{
    PairDialog dialog(backend_, level_.advanced(), vss::gui::host_platform(),
                      this);
    connect(&dialog, &PairDialog::advanced_requested, this,
            [this, &dialog]
            {
                level_.set_advanced(true);
                dialog.set_advanced(true);
            });
    connect(&dialog, &PairDialog::setup_check_requested, this,
            [this] { open_setup_check(); });
    connect(&dialog, &PairDialog::driver_setup_requested, this,
            [this] { open_driver_setup(); });
    if (dialog.exec() != QDialog::Accepted)
        return;
    const auto outcome = dialog.outcome();
    if (!outcome)
        return;
    selection_.select_port(outcome->first);
    update_actions();
    status_->showMessage(
        tr("Linked pair created. Program A opens %1; Program B opens %2.")
            .arg(outcome->first_path, outcome->second_path),
        8000);
}

void ShellWindow::show_attach_device()
{
    AttachDialog dialog(backend_, level_.advanced(), vss::gui::host_platform(),
                        this);
    if (dialog.exec() != QDialog::Accepted || dialog.logical_port() == 0)
        return;
    show_port_ready(dialog.logical_port(), QStringLiteral("auto"));
}

void ShellWindow::show_watch(vss::link_id bus)
{
    WatchDialog dialog(backend_, selection_.port(), vss::gui::host_platform(),
                       this);
    if (bus != 0)
        dialog.select_bus(bus);
    const int result = dialog.exec();
    // The empty list offers "Create a port": open that flow now the Watch
    // window has closed.
    if (dialog.create_port_chosen())
    {
        show_add_port();
        return;
    }
    if (result != QDialog::Accepted || dialog.link_id() == 0)
        return;
    const auto watcher = backend_.port(dialog.watcher_id());
    if (dialog.open_monitor_requested())
        focus_monitor(dialog.source_id());
    else
    {
        selection_.select_port(dialog.source_id());
        update_content();
        if (monitor_dock_ != nullptr)
            monitor_dock_->hide();
        if (monitor_action_ != nullptr)
        {
            const QSignalBlocker blocker(monitor_action_);
            monitor_action_->setChecked(false);
        }
    }
    status_->showMessage(
        tr("Watching %1. The watcher is %2.")
            .arg(dialog.watched_label(), watcher ? watcher->name : QString()),
        6000);
}

void ShellWindow::show_port_ready(vss::endpoint_id port,
                                  const QString& virtual_kind)
{
    if (!backend_.port(port))
        return;
    bool create_another = false;
    bool connect_requested = false;
    {
        PortReadyDialog dialog(backend_, port, virtual_kind, level_.advanced(),
                               vss::gui::host_platform(), this);
        connect(&dialog, &PortReadyDialog::create_another_requested, this,
                [&create_another] { create_another = true; });
        connect(&dialog, &PortReadyDialog::connect_requested, this,
                [&connect_requested](vss::endpoint_id)
                { connect_requested = true; });
        connect(&dialog, &PortReadyDialog::setup_check_requested, this,
                [this] { open_setup_check(); });
        dialog.exec();
    }
    if (create_another)
        show_add_port();
    else if (connect_requested)
        open_connect_ports();
}

void ShellWindow::focus_monitor(vss::endpoint_id port)
{
    if (monitor_action_ != nullptr)
    {
        const QSignalBlocker blocker(monitor_action_);
        monitor_action_->setChecked(true);
    }
    if (monitor_dock_ != nullptr)
    {
        monitor_dock_->show();
        monitor_dock_->raise();
        monitor_dock_->setFocus(Qt::OtherFocusReason);
    }
    selection_.select_port(port);
    update_content();
}

void ShellWindow::placeholder(const QString& what)
{
    status_->showMessage(tr("%1 is not available yet.").arg(what), 5000);
}

void ShellWindow::refresh_topology()
{
    VSS_PROFILE_ZONE("gui.shell.refresh_topology");
    if (topology_ != nullptr)
    {
        const auto ports = backend_.ports();
        QHash<vss::endpoint_id, QPoint> places;
        for (const auto& place : backend_.window_notes().diagram)
        {
            const auto port = std::ranges::find(
                ports, QString::fromStdString(place.port), &port_view::name);
            if (port != ports.end())
                places.insert(port->id, QPoint(place.x, place.y));
        }
        topology_->set_places(places);
        topology_->set_topology(ports, backend_.links());
    }
    if (links_ != nullptr)
    {
        VSS_PROFILE_ZONE("gui.shell.links_list");
        links_->set_links(backend_.links(), backend_.ports());
    }
}

void ShellWindow::store_places(const QHash<vss::endpoint_id, QPoint>& places)
{
    auto notes = backend_.window_notes();
    notes.diagram.clear();
    for (const auto& port : backend_.ports())
    {
        const auto place = places.constFind(port.id);
        if (place != places.cend())
            notes.diagram.push_back(
                {port.name.toStdString(), place->x(), place->y()});
    }
    if (backend_.set_window_notes(notes))
        on_notes_changed();
}

void ShellWindow::on_notes_changed()
{
    // No port or link changed, so the backend does not say anything.
    QString signature = document_signature();
    if (!loading_ && signature != last_signature_)
        set_dirty(true);
    last_signature_ = std::move(signature);
    if (json_editor_ != nullptr)
        json_editor_->reload_if_clean();
    schedule_running_save();
}

void ShellWindow::sync_selection()
{
    if (topology_ != nullptr)
        topology_->set_selection(selection_.port(), selection_.link());
    if (links_ != nullptr)
        links_->set_selected(selection_.link());
}

void ShellWindow::validate_selection()
{
    bool port_exists = false;
    for (const auto& port : backend_.ports())
        port_exists = port_exists || port.id == selection_.port();
    if (!port_exists && selection_.port() != 0)
        selection_.select_port(0);

    bool link_exists = false;
    for (const auto& link : backend_.links())
        link_exists = link_exists || link.id == selection_.link();
    if (!link_exists && selection_.link() != 0)
        selection_.select_link(0);
}

void ShellWindow::copy_port_name(vss::endpoint_id id)
{
    for (const auto& port : backend_.ports())
    {
        if (port.id != id)
            continue;
        QApplication::clipboard()->setText(port.name);
        status_->showMessage(topology_text::copied(port.name), 3000);
        return;
    }
}

void ShellWindow::connect_from_port(vss::endpoint_id id)
{
    selection_.select_link(0);
    selection_.select_port(id);
    if (QAction* action = registry_.action(QStringLiteral("topology.connect")))
        action->trigger();
}

void ShellWindow::remove_selection()
{
    if (selection_.link() != 0)
    {
        remove_link(selection_.link());
        return;
    }
    if (selection_.port() != 0)
        remove_port(selection_.port());
}

void ShellWindow::remove_selected_link()
{
    remove_link(selection_.link());
}

void ShellWindow::remove_link(vss::link_id id)
{
    if (id == 0)
        return;
    const auto link = backend_.link(id);
    if (!link)
        return;

    QHash<vss::endpoint_id, QString> names;
    for (const auto& port : backend_.ports())
        names.insert(port.id, port.name);
    const QString description = topology_text::link_name(*link, names);

    if (!ConfirmDialog::ask(
            tr("Remove link"),
            tr("Remove this link? %1. Nothing is saved until you "
               "save the setup.")
                .arg(description),
            tr("Remove link"), tr("Cancel"), true, this))
    {
        return;
    }

    const auto removed = backend_.disconnect(id);
    if (!removed)
    {
        ErrorDialog dialog(tr("Could not remove the link"),
                           error_text(removed.error()), {}, this);
        dialog.exec();
        return;
    }

    undo_.push(remove_link_step(backend_, *link, tr("Remove link")));
    selection_.select_link(0);
    backend_.refresh();
    status_->showMessage(tr("Removed the link."), 3000);
}

namespace
{

QString port_count_text(int count)
{
    return count == 1 ? ShellWindow::tr("1 port")
                      : ShellWindow::tr("%1 ports").arg(count);
}

QString link_count_text(int count)
{
    return count == 1 ? ShellWindow::tr("1 link")
                      : ShellWindow::tr("%1 links").arg(count);
}

} // namespace

void ShellWindow::remove_port(vss::endpoint_id id)
{
    if (id == 0)
        return;
    const auto port = backend_.port(id);
    if (!port)
        return;

    // A sentence in front of the question when a program has the port open.
    QString warning = removal_warning(*port);
    if (!warning.isEmpty())
        warning += QLatin1Char(' ');

    const auto ports = backend_.ports();
    const auto links = backend_.links();
    const setup_group group = find_setup(ports, links, id);
    // One program of a share: the port is taken off the link first, so the
    // link and the other programs carry on while this one is removed.
    const auto share = find_share(ports, links, id);
    const bool program_of_share =
        share && share->programs.contains(id) && share->programs.size() > 1;
    if (group.has_company())
    {
        // The port is one part of something built together.  Offer the whole
        // setup next to the single port so nobody has to hunt for it.
        const int others = static_cast<int>(group.ports.size()) - 1;
        const QVector<confirm_choice> choices{
            {tr("Cancel"), QStringLiteral("quiet"), true},
            {tr("Remove only %1").arg(port->name), {}, false},
            {tr("Remove the whole setup"), QStringLiteral("danger"), false}};
        const QString body =
            program_of_share
                ? tr("%1 is one of %2 programs sharing a device, in a setup "
                     "with %3: %4. Remove only %1 and the others keep "
                     "sharing, or close the whole setup. Nothing is saved "
                     "until you save the setup.")
                      .arg(port->name)
                      .arg(share->programs.size())
                      .arg(port_count_text(others),
                           setup_port_names(group, ports))
                : tr("%1 is part of a setup with %2: %3. Remove only %1 and "
                     "its links, or close the whole setup. Nothing is saved "
                     "until you save the setup.")
                      .arg(port->name, port_count_text(others),
                           setup_port_names(group, ports));
        ConfirmDialog dialog(tr("Remove %1?").arg(port->name), warning + body,
                             choices, 0, this);
        dialog.exec();
        if (dialog.chosen() == 2)
        {
            // Choosing it here is the confirmation.
            remove_setup(group, false);
            return;
        }
        if (dialog.chosen() != 1)
            return;
    }
    else if (!ConfirmDialog::ask(
                 tr("Remove %1?").arg(port->name),
                 warning + tr("Remove %1 and its links? Nothing is saved "
                              "until you save the setup.")
                               .arg(port->name),
                 tr("Remove port"), tr("Cancel"), true, this))
    {
        return;
    }

    vss::result<void> removed = vss::result<void>{};
    if (program_of_share)
    {
        const auto kept = vss::gui::remove_program_port(backend_, *share, id);
        if (!kept)
            removed = kept.error();
    }
    else
    {
        removed = backend_.remove_port(id);
    }
    if (!removed)
    {
        ErrorDialog dialog(tr("Could not remove %1").arg(port->name),
                           error_text(removed.error()), {}, this);
        dialog.exec();
        backend_.refresh();
        return;
    }

    selection_.clear();
    backend_.refresh();
    status_->showMessage(tr("Removed %1.").arg(port->name), 3000);
}

void ShellWindow::remove_selected_setup()
{
    const auto ports = backend_.ports();
    const auto links = backend_.links();
    const setup_group group =
        selection_.port() != 0
            ? find_setup(ports, links, selection_.port())
            : find_setup_of_link(ports, links, selection_.link());
    remove_setup(group);
}

void ShellWindow::remove_setup(const setup_group& group, bool confirm)
{
    if (group.empty())
        return;
    const auto ports = backend_.ports();
    const int port_count = static_cast<int>(group.ports.size());
    const int link_count = static_cast<int>(group.links.size());
    const QString what = link_count == 0
                             ? port_count_text(port_count)
                             : tr("%1 and %2")
                                   .arg(port_count_text(port_count),
                                        link_count_text(link_count));
    QString warnings;
    for (const vss::endpoint_id id : group.ports)
    {
        for (const port_view& port : ports)
        {
            const QString warning =
                port.id == id ? removal_warning(port) : QString();
            if (!warning.isEmpty() && !warnings.contains(warning))
                warnings += warning + QLatin1Char(' ');
        }
    }
    if (confirm &&
        !ConfirmDialog::ask(
            tr("Remove this setup?"),
            warnings +
                tr("This closes %1: %2. A program that has one of these ports "
                   "open loses it. Nothing is saved until you save the setup.")
                    .arg(what, setup_port_names(group, ports)),
            tr("Remove setup"), tr("Cancel"), true, this))
    {
        return;
    }

    int removed_ports = 0;
    for (const vss::endpoint_id id : group.ports)
    {
        const auto removed = backend_.remove_port(id);
        if (removed || removed.error() == vss::errc::not_found)
        {
            ++removed_ports;
            continue;
        }
        QString name = QString::number(static_cast<qulonglong>(id));
        if (const auto port = backend_.port(id))
            name = port->name;
        ErrorDialog dialog(
            tr("Could not remove %1").arg(name),
            tr("Part of the setup is still open. Close what is using it, "
               "then choose Remove setup again."),
            error_text(removed.error()), this);
        dialog.exec();
        break;
    }

    selection_.clear();
    backend_.refresh();
    if (removed_ports == port_count)
        status_->showMessage(tr("Removed the setup (%1).").arg(what), 4000);
    else
        status_->showMessage(tr("Removed %1 of %2.")
                                 .arg(port_count_text(removed_ports),
                                      port_count_text(port_count)),
                             4000);
}

void ShellWindow::remove_all_setups()
{
    const auto ports = backend_.ports();
    if (ports.empty())
        return;
    const auto links = backend_.links();
    int setups = 0;
    QSet<vss::endpoint_id> seen;
    for (const auto& port : ports)
    {
        if (seen.contains(port.id))
            continue;
        ++setups;
        for (const auto id : find_setup(ports, links, port.id).ports)
            seen.insert(id);
    }
    if (!ConfirmDialog::ask(
            tr("Remove all setups?"),
            tr("This closes %n setup(s) and every port in them. Programs "
               "using those ports lose them. Nothing is saved until you save.",
               nullptr, setups),
            tr("Remove all"), tr("Cancel"), true, this))
        return;
    int failed = 0;
    for (const auto& port : ports)
    {
        const auto removed = backend_.remove_port(port.id);
        if (!removed && removed.error() != vss::errc::not_found)
            ++failed;
    }
    selection_.clear();
    backend_.refresh();
    status_->showMessage(
        failed == 0 ? tr("Removed all setups.")
                    : tr("%n port(s) could not be removed.", nullptr, failed),
        5000);
}

vss::link_id ShellWindow::share_link_of_selection() const
{
    const auto ports = backend_.ports();
    const auto links = backend_.links();
    if (selection_.port() != 0)
    {
        const auto share = find_share(ports, links, selection_.port());
        return share ? share->link : 0;
    }
    if (selection_.link() != 0)
    {
        const auto share = find_share_of_link(ports, links, selection_.link());
        return share ? share->link : 0;
    }
    return 0;
}

void ShellWindow::add_program_port()
{
    const auto ports = backend_.ports();
    const auto links = backend_.links();
    const auto share =
        selection_.port() != 0
            ? find_share(ports, links, selection_.port())
            : find_share_of_link(ports, links, selection_.link());
    if (!share)
        return;
    const auto device = backend_.port(share->device);
    const QString device_name = device ? device->name : tr("the device");

    const auto added = vss::gui::add_program_port(
        backend_, *share, next_program_name(ports), true);
    if (!added)
    {
        ErrorDialog dialog(
            tr("Could not add a program port to %1").arg(device_name),
            tr("The setup is as it was. Check the device, then try again."),
            error_text(added.error()), this);
        dialog.exec();
        return;
    }
    backend_.refresh();
    selection_.select_port(added->port);
    const auto port = backend_.port(added->port);
    status_->showMessage(
        tr("Added %1 to %2.")
            .arg(port ? port_display_name(*port) : tr("a port"), device_name),
        4000);
}

void ShellWindow::set_port_running(vss::endpoint_id id, bool run)
{
    if (id == 0 || !backend_.caps().port_stop)
        return;
    const auto port = backend_.port(id);
    if (!port)
        return;
    const auto done = backend_.set_port_running(id, run);
    if (!done)
    {
        ToastManager::instance().show(
            this, run ? tr("Could not start %1.").arg(port->name)
                      : tr("Could not stop %1.").arg(port->name));
        return;
    }
    status_->showMessage(run ? tr("Started %1.").arg(port->name)
                             : tr("Stopped %1.").arg(port->name),
                         3000);
}

void ShellWindow::connect_again(vss::endpoint_id id)
{
    // A port that starts tries at once. Its links stay while it is stopped.
    if (id == 0 || !backend_.caps().port_stop ||
        !backend_.set_port_running(id, false))
        return;
    set_port_running(id, true);
}

void ShellWindow::set_port_paused(vss::endpoint_id id, bool pause)
{
    if (id == 0 || !backend_.caps().port_pause)
        return;
    const auto port = backend_.port(id);
    if (!port)
        return;
    const auto done = backend_.set_port_paused(id, pause);
    if (!done)
    {
        ToastManager::instance().show(
            this, pause ? tr("Could not pause %1.").arg(port->name)
                        : tr("Could not resume %1.").arg(port->name));
        return;
    }
    status_->showMessage(pause ? tr("Paused %1.").arg(port->name)
                               : tr("Resumed %1.").arg(port->name),
                         3000);
}

void ShellWindow::show_rename(vss::endpoint_id id)
{
    if (id == 0 || !backend_.caps().rename_port)
        return;
    const auto port = backend_.port(id);
    if (!port)
        return;

    RenameDialog dialog(backend_, id, this);
    if (dialog.exec() != QDialog::Accepted)
        return;

    undo_.push(rename_step(backend_, id, port->name, dialog.new_name(),
                           tr("Rename port")));
    selection_.select_port(id);
    status_->showMessage(
        tr("Renamed %1 to %2.").arg(port->name, dialog.new_name()), 3000);
}

void ShellWindow::show_script(vss::endpoint_id id)
{
    const auto port = backend_.port(id);
    if (!port || !backend_.caps().port_scripts)
        return;

    ScriptDialog dialog(backend_, id, this);
    if (dialog.exec() != QDialog::Accepted ||
        dialog.new_script() == dialog.old_script())
        return;

    const bool answers = !dialog.new_script().isEmpty();
    undo_.push(script_step(backend_, id, dialog.old_script(),
                           dialog.new_script(), tr("Change the script")));
    // The script is part of the saved setup.
    last_signature_ = document_signature();
    set_dirty(true);
    selection_.select_port(id);
    status_->showMessage(
        answers ? tr("A script answers on %1.").arg(port->name)
                : tr("The script of %1 is removed.").arg(port->name),
        3000);
}

void ShellWindow::show_com_number(vss::endpoint_id id)
{
    if (id == 0 || !backend_.caps().com_numbers)
        return;
    const auto port = backend_.port(id);
    if (!port || !port->driver_port)
        return;

    ComNumberDialog dialog(backend_, id, this);
    if (dialog.exec() != QDialog::Accepted)
        return;

    // The number is part of the saved setup.
    last_signature_ = document_signature();
    set_dirty(true);
    selection_.select_port(id);
    status_->showMessage(tr("%1 is now %2.").arg(port->name, dialog.com_name()),
                         3000);
}

void ShellWindow::show_release_port(vss::endpoint_id id)
{
    if (id == 0 || !backend_.caps().release_port)
        return;
    const auto port = backend_.port(id);
    if (!port || !port->driver_port)
        return;

    ReleasePortDialog dialog(backend_, id, this);
    if (dialog.exec() != QDialog::Accepted || !dialog.released())
        return;
    selection_.select_port(id);
    status_->showMessage(tr("Released %1.").arg(port->name), 3000);
}

void ShellWindow::show_links_dock(bool shown)
{
    if (links_dock_ == nullptr)
        return;
    if (shown && backend_.ports().empty())
        return;
    if (shown)
    {
        links_dock_->show();
        links_dock_->raise();
    }
    else
    {
        links_dock_->hide();
    }
}

void ShellWindow::open_add_fixture()
{
    AddFixtureDialog dialog(backend_, selection_.port(), this);
    connect(&dialog, &AddFixtureDialog::message, this,
            [this](const QString& text)
            {
                status_->showMessage(text, 6000);
                log_local(text);
            });
    dialog.exec();
    update_owner_bar();
    if (json_editor_ != nullptr)
        json_editor_->reload_if_clean();
}

void ShellWindow::open_wiring()
{
    vss::endpoint_id target = selection_.port();
    if (target == 0)
    {
        for (const auto& port : backend_.ports())
        {
            if (port.kind == vss::endpoint_kind::mock)
            {
                target = port.id;
                break;
            }
        }
    }
    if (target == 0)
    {
        const auto ports = backend_.ports();
        if (!ports.empty())
            target = ports.front().id;
    }
    if (target == 0)
    {
        status_->showMessage(tr("Add a port before opening the line matrix."),
                             6000);
        return;
    }
    WiringDialog dialog(backend_, target, this);
    dialog.exec();
    update_owner_bar();
}

void ShellWindow::open_benchmark()
{
    BenchmarkDialog dialog(backend_, this);
    connect(&dialog, &BenchmarkDialog::message, this,
            [this](const QString& text) { status_->showMessage(text, 6000); });
    dialog.exec();
}

void ShellWindow::open_export_command()
{
    ExportCommandDialog dialog(backend_, document_path_, this);
    connect(&dialog, &ExportCommandDialog::message, this,
            [this](const QString& text)
            {
                status_->showMessage(text, 6000);
                log_local(text);
            });
    dialog.exec();
}

void ShellWindow::show_owner_controls()
{
    update_owner_bar();
    if (owner_bar_ == nullptr || !owner_bar_->has_link())
    {
        status_->showMessage(
            tr("Select the target of a join or the device of a split with "
               "the owner policy to control who writes."),
            6000);
        return;
    }
    show_workspace();
    if (owner_bar_->give_button()->isEnabled())
    {
        owner_bar_->give_button()->setFocus(Qt::OtherFocusReason);
    }
    else if (owner_bar_->release_button()->isEnabled())
    {
        owner_bar_->release_button()->setFocus(Qt::OtherFocusReason);
    }
}

void ShellWindow::update_owner_bar()
{
    if (owner_bar_ == nullptr)
        return;
    if (!level_.advanced())
    {
        owner_bar_->clear();
        return;
    }
    std::optional<link_view> candidate;
    const auto consider = [&candidate](const link_view& link)
    {
        if (!candidate && OwnerBar::supports_owner(link))
            candidate = link;
    };
    if (selection_.link() != 0)
    {
        if (const auto link = backend_.link(selection_.link()))
            consider(*link);
    }
    if (!candidate && selection_.port() != 0)
    {
        for (const auto& link : backend_.links())
        {
            if (OwnerBar::meets_at(link, selection_.port()))
                consider(link);
        }
    }
    if (!candidate)
    {
        for (const auto& link : backend_.links())
            consider(link);
    }
    owner_bar_->set_link(candidate);
}

// -- the docks of plugin panels -----------------------------------------------

namespace
{

/// The object name of a panel's dock, which a saved layout names it by. It
/// holds the plugin's and the panel's ids, so it is the same in every run.
QString panel_object_name(const QString& plugin_id, const QString& panel_id)
{
    QString name = QStringLiteral("pluginPanelDock_") + plugin_id +
                   QLatin1Char('_') + panel_id;
    for (QChar& each : name)
    {
        if (!each.isLetterOrNumber() && each != QLatin1Char('.') &&
            each != QLatin1Char('-') && each != QLatin1Char('_'))
            each = QLatin1Char('_');
    }
    return name;
}

} // namespace

QDockWidget* ShellWindow::plugin_panel_dock(const QString& plugin_id,
                                            const QString& panel_id) const
{
    const QString key = panel_key(plugin_id, panel_id);
    for (const plugin_panel_entry& each : plugin_panels_)
    {
        if (each.key == key)
            return each.dock;
    }
    return nullptr;
}

support::PluginPanel*
ShellWindow::plugin_panel_page(const QString& plugin_id,
                               const QString& panel_id) const
{
    const QString key = panel_key(plugin_id, panel_id);
    for (const plugin_panel_entry& each : plugin_panels_)
    {
        if (each.key == key)
            return each.page;
    }
    return nullptr;
}

QAction* ShellWindow::plugin_panel_action(const QString& plugin_id,
                                          const QString& panel_id) const
{
    return plugin_panel_actions_.value(panel_key(plugin_id, panel_id), nullptr);
}

void ShellWindow::sync_plugin_docks()
{
    VSS_PROFILE_ZONE("gui.shell.plugin_docks");
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr || dock_panes_ == nullptr || monitor_dock_ == nullptr)
        return;
    const plugin_snapshot_ptr snapshot = host->snapshot();
    if (!snapshot)
        return;

    // The tab in front of the bottom group stays in front when a panel is
    // added beside it: a panel shows as a tab, it does not take the place of
    // what the user is looking at.
    QDockWidget* front = nullptr;
    if (level_.advanced())
    {
        QList<QDockWidget*> group = tabifiedDockWidgets(monitor_dock_);
        group.prepend(monitor_dock_);
        for (QDockWidget* each : group)
        {
            if (each != nullptr && each->isVisible() && !each->isFloating() &&
                !each->visibleRegion().isEmpty())
            {
                front = each;
                break;
            }
        }
    }

    QSet<QString> wanted;
    bool changed = false;
    for (const plugin_view& plugin : snapshot->plugins)
    {
        // A panel is there while its plugin can run: a plugin that is off,
        // stopped or waiting for a decision has no tab to fill.
        if (plugin.state != plugin_state::available)
            continue;
        for (const plugin_panel_decl& panel : plugin.panels)
        {
            const QString key = panel_key(plugin.id, panel.id);
            if (wanted.contains(key))
                continue;
            wanted.insert(key);
            const QString title = support::plain_text(panel.title);
            changed |= note_panel_use(key, support::panel_in_use(plugin));
            const auto have = std::find_if(
                plugin_panels_.begin(), plugin_panels_.end(),
                [&key](const plugin_panel_entry& each)
                { return each.key == key; });
            if (have != plugin_panels_.end())
            {
                if (QAction* action = plugin_panel_actions_.value(key))
                    action->setText(title);
                // The tab says in a few words what the panel found.
                const QString badge = support::plain_text(panel.view.badge);
                have->dock->setProperty("paneName", title);
                have->dock->setWindowTitle(
                    badge.isEmpty() ? title : tr("%1, %2").arg(title, badge));
                continue;
            }
            changed = true;
            support::PluginPanel* page = nullptr;
            PaneHeader* header = nullptr;
            QDockWidget* dock = make_pane_dock(
                panel_object_name(plugin.id, panel.id), title,
                [&](QWidget* pane)
                {
                    return page = new support::PluginPanel(*host, plugin.id,
                                                           panel.id, pane);
                },
                &header);
            // The dock's title bar already names the panel.
            if (header != nullptr)
                header->hide();
            dock->setMinimumHeight(
                Theme::instance().metric(QStringLiteral("layout.monitor.min")));
            addDockWidget(Qt::BottomDockWidgetArea, dock);
            tabifyDockWidget(monitor_dock_, dock);
            dock->hide();
            dock_panes_->manage(dock);
            connect(&backend_, &StudioBackend::ports_changed, page,
                    &support::PluginPanel::refresh_places);
            connect(page, &support::PluginPanel::plugins_requested, this,
                    [this](const QString& id) { open_plugins(id); });
            connect(page, &support::PluginPanel::tool_settings_requested, this,
                    [this](const QString& id, const QString& type,
                           const QString& place, quint64 instance)
                    { change_decoder_settings(id, type, place, instance); });
            plugin_panels_.push_back({key, plugin.id, panel.id, dock, page});

            QAction* action = plugin_panel_actions_.value(key);
            if (action == nullptr)
            {
                action_spec spec;
                spec.id = QStringLiteral("view.plugin.") + key;
                spec.text = title;
                spec.keywords = tr("panel plugin %1")
                                    .arg(support::plain_text(plugin.name));
                spec.level = action_level::advanced;
                spec.checkable = true;
                spec.handler = [] {};
                spec.enabled = [this, key]
                {
                    return std::any_of(plugin_panels_.begin(),
                                       plugin_panels_.end(),
                                       [&key](const plugin_panel_entry& each)
                                       { return each.key == key; });
                };
                action = registry_.add(std::move(spec));
                if (action != nullptr)
                {
                    action->setToolTip(
                        tr("%1, a panel of the plugin %2")
                            .arg(title, support::plain_text(plugin.name)));
                    {
                        const QSignalBlocker blocker(action);
                        action->setChecked(panel_wanted(key));
                    }
                    connect(action, &QAction::toggled, this,
                            [this, key](bool shown)
                            {
                                const auto found = std::find_if(
                                    plugin_panels_.begin(),
                                    plugin_panels_.end(),
                                    [&key](const plugin_panel_entry& each)
                                    { return each.key == key; });
                                if (found != plugin_panels_.end() &&
                                    found->dock != nullptr && !shown &&
                                    raise_if_behind(found->dock))
                                    return;
                                // What the user chose holds against what the
                                // use of the panel would show.
                                const bool used = used_panels_.contains(key);
                                if (shown)
                                    closed_panels_.remove(key);
                                else if (used)
                                    closed_panels_.insert(key);
                                if (shown && !used)
                                    opened_panels_.insert(key);
                                else if (!shown)
                                {
                                    opened_panels_.remove(key);
                                    expected_panels_.remove(key);
                                }
                                if (found != plugin_panels_.end() &&
                                    found->dock != nullptr)
                                {
                                    QDockWidget* shown_dock = found->dock;
                                    shown_dock->setVisible(shown &&
                                                           level_.advanced());
                                    if (shown && level_.advanced())
                                        shown_dock->raise();
                                }
                                sync_plugin_panel_open(key);
                            });
                    plugin_panel_actions_.insert(key, action);
                }
            }
            if (action != nullptr && panes_menu_ != nullptr &&
                !panes_menu_->actions().contains(action))
                panes_menu_->insertAction(panes_end_, action);
            sync_plugin_panel_open(key);
        }
    }

    // A panel whose plugin stopped goes, with its tab; its View entry goes
    // from the menu and comes back with the plugin.
    for (auto each = plugin_panels_.begin(); each != plugin_panels_.end();)
    {
        if (wanted.contains(each->key))
        {
            ++each;
            continue;
        }
        changed = true;
        const QString key = each->key;
        QDockWidget* dock = each->dock;
        plugin_panels_.erase(each);
        each = plugin_panels_.begin();
        used_panels_.remove(key);
        sync_plugin_panel_open(key);
        if (QAction* action = plugin_panel_actions_.value(key))
        {
            if (panes_menu_ != nullptr)
                panes_menu_->removeAction(action);
        }
        if (dock != nullptr)
        {
            dock->hide();
            removeDockWidget(dock);
            dock->deleteLater();
        }
    }
    status_->set_has_panels(!plugin_panels_.empty());
    tab_panels_->set_wanted(!plugin_panels_.empty());
    if (changed)
    {
        registry_.refresh();
        sync_advanced_docks();
        // Before the window is shown nothing is in front yet: the Monitor is.
        if (front == nullptr)
            front = monitor_dock_;
        if (front->isVisible() && !front->isFloating())
            front->raise();
        if (dock_panes_ != nullptr)
            dock_panes_->refresh_tab_bars();
    }
}

bool ShellWindow::panel_wanted(const QString& key) const
{
    return opened_panels_.contains(key) ||
           (used_panels_.contains(key) && !closed_panels_.contains(key));
}

// A panel has a tab while something feeds it, and while the user keeps it open.
bool ShellWindow::note_panel_use(const QString& key, bool used)
{
    if (used == used_panels_.contains(key))
        return false;
    const auto found = std::find_if(
        plugin_panels_.begin(), plugin_panels_.end(),
        [&key](const plugin_panel_entry& each) { return each.key == key; });
    QDockWidget* const dock =
        found == plugin_panels_.end() ? nullptr : found->dock;
    if (used)
    {
        used_panels_.insert(key);
        // It was opened for what has started now, not to be kept.
        if (expected_panels_.remove(key))
            opened_panels_.remove(key);
    }
    else
    {
        used_panels_.remove(key);
        // A panel does not go while it is being looked at, for example when
        // its own switch was used.
        if (dock != nullptr && dock->isVisible() &&
            !dock->visibleRegion().isEmpty())
        {
            opened_panels_.insert(key);
            expected_panels_.insert(key);
        }
    }
    QAction* action = plugin_panel_actions_.value(key);
    const bool shown = panel_wanted(key);
    if (dock == nullptr || action == nullptr || action->isChecked() == shown)
        return false;
    {
        const QSignalBlocker blocker(action);
        action->setChecked(shown);
    }
    sync_plugin_panel_open(key);
    return true;
}

void ShellWindow::show_wanted_panels()
{
    for (auto each = plugin_panel_actions_.cbegin();
         each != plugin_panel_actions_.cend(); ++each)
    {
        const QSignalBlocker blocker(each.value());
        each.value()->setChecked(panel_wanted(each.key()));
        sync_plugin_panel_open(each.key());
    }
}

void ShellWindow::fill_panels_menu(QMenu* menu)
{
    menu->clear();
    PluginBackend* host = backend_.plugin_backend();
    const plugin_snapshot_ptr snapshot =
        host != nullptr ? host->snapshot() : nullptr;
    if (!snapshot)
        return;
    for (const plugin_theme theme : support::plugin_themes())
    {
        bool named = false;
        for (const plugin_view& plugin : snapshot->plugins)
        {
            if (plugin.theme != theme)
                continue;
            for (const plugin_panel_entry& each : plugin_panels_)
            {
                QAction* action = plugin_panel_actions_.value(each.key);
                if (each.plugin_id != plugin.id || action == nullptr)
                    continue;
                if (!named)
                    menu->addSection(support::theme_name(theme));
                named = true;
                menu->addAction(action);
            }
        }
    }
}

void ShellWindow::sync_plugin_panel_open(const QString& key)
{
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return;
    const auto found = std::find_if(
        plugin_panels_.begin(), plugin_panels_.end(),
        [&key](const plugin_panel_entry& each) { return each.key == key; });
    QAction* action = plugin_panel_actions_.value(key, nullptr);
    const bool want =
        found != plugin_panels_.end() && action != nullptr &&
        action->isChecked();
    const bool told = plugin_panels_told_open_.contains(key);
    if (want == told)
        return;
    const QString plugin_id = key.section(QLatin1Char('/'), 0, 0);
    const QString panel_id = key.section(QLatin1Char('/'), 1);
    if (want)
    {
        plugin_panels_told_open_.insert(key);
        host->open_panel(plugin_id, panel_id);
    }
    else
    {
        plugin_panels_told_open_.remove(key);
        host->close_panel(plugin_id, panel_id);
    }
}

void ShellWindow::open_plugin_panel(const QString& plugin_id,
                                    const QString& panel_id)
{
    sync_plugin_docks();
    const QString key = panel_key(plugin_id, panel_id);
    const auto found = std::find_if(
        plugin_panels_.begin(), plugin_panels_.end(),
        [&key](const plugin_panel_entry& each) { return each.key == key; });
    QAction* action = plugin_panel_actions_.value(key, nullptr);
    if (found == plugin_panels_.end() || action == nullptr)
    {
        status_->showMessage(
            tr("That panel is not available. Its plugin has to be on and "
               "running."),
            5000);
        return;
    }
    // Panels are Advanced tabs, as the Log is; whoever asks for one from the
    // Simple page, the status bar or the Plugins page goes there.
    if (!level_.advanced())
        level_.set_advanced(true);
    if (launcher_forced_)
        show_workspace();
    QDockWidget* dock = found->dock;
    support::PluginPanel* page = found->page;
    show_pane(dock);
    sync_plugin_panel_open(key);
    if (page != nullptr)
        page->setFocus(Qt::OtherFocusReason);
}

void ShellWindow::sync_advanced_docks()
{
    for (const plugin_panel_entry& each : plugin_panels_)
    {
        const QAction* action = plugin_panel_actions_.value(each.key, nullptr);
        if (each.dock != nullptr)
            each.dock->setVisible(level_.advanced() && !launcher_forced_ &&
                                  action != nullptr && action->isChecked());
    }
    if (plot_dock_ != nullptr)
    {
        plot_dock_->setVisible(level_.advanced() && plot_action_ != nullptr &&
                               plot_action_->isChecked());
    }
    if (log_dock_ != nullptr)
    {
        log_dock_->setVisible(level_.advanced() && log_action_ != nullptr &&
                              log_action_->isChecked());
    }
    if (json_dock_ != nullptr)
    {
        json_dock_->setVisible(level_.advanced() && json_action_ != nullptr &&
                               json_action_->isChecked());
    }
    sync_debug_dock();
}

void ShellWindow::sync_debug_dock()
{
    if (debug_dock_ == nullptr)
        return;
    const bool on = support::DebugAccess::instance().enabled();
    // A tab the person closed stays closed until debug access is turned off
    // and on again.
    if (on && !debug_was_on_)
        debug_tab_closed_ = false;
    if (!on)
        debug_tab_closed_ = false;
    debug_was_on_ = on;
    // Simple mode and the launcher hide every pane.
    const bool shown = on && !debug_tab_closed_ && level_.advanced() &&
                       central_ != nullptr &&
                       central_->currentWidget() == workspace_;
    if (debug_dock_->isHidden() == shown)
        debug_dock_->setVisible(shown);
}

void ShellWindow::show_debug_tab()
{
    if (!support::DebugAccess::instance().enabled())
        return;
    if (!level_.advanced() ||
        (central_ != nullptr && central_->currentWidget() != workspace_))
    {
        // The tab belongs to Advanced mode.  Settings, which says the same
        // and has the switch, is what Simple mode opens.  Settings does not
        // open again from inside itself.
        if (!settings_open_)
            open_settings(3);
        return;
    }
    debug_tab_closed_ = false;
    sync_debug_dock();
    debug_dock_->raise();
}

void ShellWindow::log_local(const QString& text)
{
    if (event_log_ != nullptr)
        event_log_->add_local(text);
}

void ShellWindow::open_setup_check()
{
    SetupCheckDialog dialog(backend_, this);
    connect(&dialog, &SetupCheckDialog::restart_as_administrator_requested,
            this, &ShellWindow::restart_elevated);
    connect(&dialog, &SetupCheckDialog::continue_in_test_mode_requested, this,
            [this]
            {
                ToastManager::instance().show(
                    this, tr("Test mode. New ports only work "
                             "inside Virtual Serial Studio."));
            });
    dialog.exec();
    status_->refresh();
    launcher_->refresh();
}

void ShellWindow::open_driver_setup()
{
    DriverSetupDialog dialog(backend_, backend_.check_driver().problem, this);
    dialog.exec();
    // The banners keep an answer for a few seconds; this one is stale now.
    status_->invalidate_setup();
    launcher_->invalidate_setup();
    simple_page_->jobs()->invalidate_setup();
    status_->refresh();
    launcher_->refresh();
    simple_page_->jobs()->refresh();
    if (dialog.is_ready())
    {
        ToastManager::instance().show(
            this, tr("Virtual Serial Studio is set up. New ports can be "
                     "opened by other programs."));
    }
}

void ShellWindow::restart_elevated()
{
    if (!confirm_discard())
        return;
    QString error;
    if (relaunch_as_administrator(&error))
    {
        restarting_ = true;
        close();
        return;
    }
    if (!error.isEmpty())
    {
        ErrorDialog dialog(tr("Could not restart as administrator"), error, {},
                           this);
        dialog.exec();
    }
}

void ShellWindow::set_update_service(updates::UpdateService* service)
{
    if (service == update_service_)
        return;
    update_service_ = service;
    status_->set_update_service(service);
    if (service != nullptr)
    {
        // The banner sits in the body, directly below the licence notice.
        QWidget* body = centralWidget();
        update_notice_ = new UpdateNotice(*service, body);
        if (auto* column = qobject_cast<QVBoxLayout*>(body->layout()))
            column->insertWidget(column->indexOf(licence_notice_) + 1,
                                 update_notice_);
        connect(update_notice_, &UpdateNotice::answered, this,
                [this](bool turned_on)
                {
                    ToastManager::instance().show(
                        this, support::update_answer_toast(turned_on));
                });
        connect(update_notice_, &UpdateNotice::details_requested, this,
                [this] { open_update_dialog(); });
        connect(service, &updates::UpdateService::changed, this,
                [this] { update_update_action(); });
    }
    update_update_action();
}

void ShellWindow::update_update_action()
{
    QAction* action = registry_.action(QStringLiteral("help.updates"));
    if (action == nullptr)
        return;
    QString why;
    if (update_service_ != nullptr && !update_service_->available())
    {
        why = update_service_->state().state ==
                      updates::check_state::disabled_by_policy
                  ? tr("Update checks are turned off by your administrator.")
                  : tr("This build cannot check for updates.");
    }
    // An empty tooltip is the action's own text again.
    action->setToolTip(why);
    action->setStatusTip(why);
    registry_.refresh();
}

void ShellWindow::open_update_dialog()
{
    // The dialog itself is connected by the owner of the window.
    Q_EMIT update_dialog_requested();
}

void ShellWindow::show_update_dialog()
{
    if (update_service_ == nullptr || !update_service_->state().offer)
        return;
    support::UpdateDialog dialog(*update_service_, backend_, this);
    connect(&dialog, &support::UpdateDialog::toast_requested, this,
            [this](const QString& message)
            { ToastManager::instance().show(this, message); });
    dialog.exec();
}

void ShellWindow::open_settings(int page)
{
    SettingsDialog dialog(backend_, load_ui_settings(), update_service_, this);
    if (page >= 0)
        dialog.show_page(page);
    connect(&dialog, &SettingsDialog::advanced_changed, this,
            [this](bool advanced) { level_.set_advanced(advanced); });
    connect(&dialog, &SettingsDialog::settings_changed, this,
            [this](const ui_settings& changed)
            {
                topology_->set_link_style(changed.links);
                monitor_panel_->set_history_rows(changed.monitor_rows);
                monitor_panel_->set_history_bytes(
                    qint64{changed.monitor_payload_mb} * 1024 * 1024);
            });
    settings_open_ = true;
    dialog.exec();
    settings_open_ = false;
    update_actions();
    status_->refresh();
    launcher_->refresh();
}

void ShellWindow::open_troubleshoot()
{
    vss::endpoint_id port = selection_.port();
    if (port == 0)
    {
        const auto ports = backend_.ports();
        if (!ports.empty())
            port = ports.front().id;
    }
    TroubleshootDialog dialog(backend_, port, this);
    connect(&dialog, &TroubleshootDialog::bundle_requested, this,
            &ShellWindow::open_bundle);
    dialog.exec();
}

void ShellWindow::open_shortcuts()
{
    ShortcutsDialog dialog(shortcut_entries(registry_), this);
    dialog.exec();
}

void ShellWindow::open_about(bool updates_tab)
{
    AboutDialog dialog(backend_, update_service_, this);
    connect(&dialog, &AboutDialog::bundle_requested, this,
            &ShellWindow::open_bundle);
    // "Update..." closes About first; the update dialog follows once it has
    // closed, so two modal dialogs never stack.
    bool update_wanted = false;
    connect(&dialog, &AboutDialog::update_requested, this,
            [&dialog, &update_wanted]
            {
                update_wanted = true;
                dialog.accept();
            });
    if (updates_tab && update_service_ != nullptr)
    {
        dialog.show_updates_tab();
        update_service_->check_now();
    }
    dialog.exec();
    if (update_wanted)
        open_update_dialog();
}

void ShellWindow::open_plugins(const QString& plugin_id, const QString& folder,
                               bool decide)
{
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return;
    PluginsDialog dialog(*host, this);
    if (!plugin_id.isEmpty())
        dialog.select(plugin_id, folder);
    if (decide && dialog.selected() != nullptr)
    {
        // The question comes first, over the page.
        const plugin_view plugin = *dialog.selected();
        QTimer::singleShot(0, &dialog,
                           [&dialog, plugin] { dialog.review(plugin); });
    }
    connect(&dialog, &PluginsDialog::licence_requested, this, [this]
            { QTimer::singleShot(0, this, [this] { open_licence(); }); });
    // A panel's button closes this page first: the tab belongs to the window
    // behind it.
    connect(&dialog, &PluginsDialog::panel_requested, this,
            [this](const QString& owner, const QString& panel_id)
            {
                QTimer::singleShot(
                    0, this,
                    [this, owner, panel_id]
                    { open_plugin_panel(owner, panel_id); });
            });
    connect(&dialog, &PluginsDialog::show_on_canvas, this,
            &ShellWindow::select_place);
    connect(&dialog, &PluginsDialog::status_message, this,
            [this](const QString& text) { status_->showMessage(text, 4000); });
    dialog.exec();
}

void ShellWindow::select_place(const QString& name)
{
    const auto places = make_plugin_place_table(backend_);
    const auto found = places->find(name.toStdString());
    if (found == places->end())
        return;
    const auto& tap = found->second.tap;
    if (found->second.kind == vss::plugin::host::place_kind::link)
    {
        selection_.select_port(0);
        selection_.select_link(tap.link);
    }
    else if (!tap.endpoints.empty())
    {
        selection_.select_link(0);
        selection_.select_port(tap.endpoints.front());
    }
}

void ShellWindow::open_licence()
{
    LicenceDialog dialog(backend_, this);
    connect(&dialog, &LicenceDialog::plugins_requested, this,
            [this, &dialog]
            {
                dialog.accept();
                QTimer::singleShot(0, this, [this] { open_plugins(); });
            });
    dialog.exec();
}

void ShellWindow::open_support()
{
    SupportDialog dialog(backend_, this);
    connect(&dialog, &SupportDialog::bundle_requested, this,
            &ShellWindow::open_bundle);
    connect(&dialog, &SupportDialog::help_requested, this,
            &ShellWindow::open_help_contents);
    connect(&dialog, &SupportDialog::troubleshoot_requested, this,
            &ShellWindow::open_troubleshoot);
    dialog.exec();
}

void ShellWindow::open_help_contents()
{
    HelpContentsDialog dialog(this);
    dialog.exec();
    switch (dialog.requested())
    {
    case help_topic::none:
        break;
    case help_topic::setup_check:
        open_setup_check();
        break;
    case help_topic::troubleshoot:
        open_troubleshoot();
        break;
    case help_topic::shortcuts:
        open_shortcuts();
        break;
    case help_topic::about:
        open_about();
        break;
    }
}

void ShellWindow::open_bundle()
{
    SupportBundleDialog dialog(backend_, support_log_, this);
    dialog.exec();
}

void ShellWindow::copy_environment()
{
    QGuiApplication::clipboard()->setText(diagnostic_report());
    ToastManager::instance().show(this, tr("Diagnostic information copied."));
}

void ShellWindow::new_document()
{
    if (setup_busy() || !confirm_discard())
        return;
    if (const QString warning =
            new_setup_warning(ports_in_use(backend_.ports()));
        !warning.isEmpty() &&
        !ConfirmDialog::ask(tr("Start a new setup?"), warning, tr("Start new"),
                            tr("Cancel"), true, this))
    {
        return;
    }
    loading_ = true;
    const auto ports = backend_.ports();
    {
        const deleted_ports_hold hold(backend_.plugin_backend());
        for (const auto& port : ports)
            static_cast<void>(backend_.remove_port(port.id));
        // A saved setup can be opened again, with its decoders.
        if (PluginBackend* host = backend_.plugin_backend();
            host != nullptr && !document_path_.isEmpty())
            host->setup_closed();
    }
    backend_.refresh();
    loading_ = false;
    document_path_.clear();
    last_signature_ = document_signature();
    title_override_.clear();
    set_dirty(false);
    update_title();
    selection_.clear();
    log_local(tr("Started a new setup."));
    show_launcher();
    status_->refresh();
}

void ShellWindow::open_capture()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Open capture"), QString(),
        tr("Captures (*.cap *.jsonl *.ndjson);;All files (*)"));
    if (path.isEmpty())
        return;
    auto* window = new CaptureWindow(backend_, path, this);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->show();
}

void ShellWindow::open_document()
{
    if (setup_busy() || !confirm_discard())
        return;
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Open setup"), QString(),
        tr("Virtual Serial Studio setups (*.json);;All files (*)"));
    if (path.isEmpty())
        return;
    open_path(path);
}

void ShellWindow::open_path(const QString& path)
{
    if (setup_busy() || !confirm_discard())
        return;
    const auto document = vss::config::load_file(path.toStdString());
    if (!document)
    {
        ErrorDialog dialog(
            tr("Could not open %1").arg(QFileInfo(path).fileName()),
            error_text(document.error()), {}, this);
        dialog.exec();
        return;
    }
    if (std::string problem; !vss::check_port_scripts(*document, problem))
    {
        ErrorDialog dialog(
            tr("Could not open %1").arg(QFileInfo(path).fileName()),
            tr("The script of a port in this setup cannot run."),
            QString::fromStdString(problem), this);
        dialog.exec();
        return;
    }

    apply_in_background(
        *document, true,
        [this, path](const vss::result<void>& applied, failed_apply left)
        {
            if (!applied)
            {
                // As the template dialog does: the sentence is the message
                // and the engine text is behind Copy details.
                const bool different = left == failed_apply::different;
                ErrorDialog dialog(
                    tr("Could not open %1").arg(QFileInfo(path).fileName()),
                    different
                        ? tr("Not everything that was running could be put "
                             "back, so the setup is marked as changed.")
                        : error_text(applied.error()),
                    different ? error_text(applied.error()) : QString(), this);
                dialog.exec();
                return;
            }
            document_path_ = path;
            last_signature_ = document_signature();
            title_override_.clear();
            set_dirty(false);
            update_title();
            const auto ports = backend_.ports();
            const auto links = backend_.links();
            add_recent(path, tr("%1 ports, %2 links")
                                 .arg(static_cast<qulonglong>(ports.size()))
                                 .arg(static_cast<qulonglong>(links.size())));
            log_local(tr("Opened %1.").arg(QFileInfo(path).fileName()));
            show_workspace();
            status_->refresh();
        });
}

void ShellWindow::save_document()
{
    if (document_path_.isEmpty())
    {
        save_document_as();
        return;
    }
    const auto saved = vss::config::save_file(document_path_.toStdString(),
                                              backend_.snapshot());
    if (!saved)
    {
        ErrorDialog dialog(tr("Could not save this setup"),
                           error_text(saved.error()), {}, this);
        dialog.exec();
        return;
    }
    set_dirty(false);
    update_title();
    const auto ports = backend_.ports();
    const auto links = backend_.links();
    add_recent(document_path_, tr("%1 ports, %2 links")
                                   .arg(static_cast<qulonglong>(ports.size()))
                                   .arg(static_cast<qulonglong>(links.size())));
    const QString saved_name = QFileInfo(document_path_).fileName();
    status_->showMessage(tr("Saved %1.").arg(saved_name), 3000);
    log_local(tr("Saved %1.").arg(saved_name));
}

void ShellWindow::save_document_as()
{
    QString path = QFileDialog::getSaveFileName(
        this, tr("Save setup"),
        document_path_.isEmpty() ? QStringLiteral("lab.json") : document_path_,
        tr("Virtual Serial Studio setups (*.json)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QLatin1String(".json"), Qt::CaseInsensitive))
        path += QStringLiteral(".json");
    document_path_ = std::move(path);
    title_override_.clear();
    save_document();
}

bool ShellWindow::confirm_discard()
{
    if (!dirty_)
        return true;
    if (!load_ui_settings().ask_on_discard)
        return true;

    ConfirmDialog dialog(
        tr("Save changes to %1?").arg(document_name(document_path_)),
        tr("Your ports and links have changed since the last save. "
           "You can turn this prompt off in Settings."),
        QVector<confirm_choice>{
            {tr("Don't save"), QStringLiteral("quiet"), false},
            {tr("Cancel"), QString(), true},
            {tr("Save"), QStringLiteral("primary"), false}},
        2, this);
    dialog.exec();
    switch (dialog.chosen())
    {
    case 0:
        return true; // Don't save: carry on and discard.
    case 2:
        save_document();
        return !dirty_;
    default:
        return false;
    }
}

void ShellWindow::add_recent(const QString& path, const QString& summary)
{
    record_recent(path, summary);
    launcher_->refresh();
}

void ShellWindow::set_dirty(bool dirty)
{
    if (dirty_ == dirty)
        return;
    dirty_ = dirty;
    update_title();
}

namespace
{

/// Bumped whenever the set of panes or their object names change, so an old
/// saved state is dropped instead of half applied.
constexpr int kLayoutVersion = 3;

} // namespace

QByteArray ShellWindow::layout_state() const
{
    return saveState(kLayoutVersion);
}

bool ShellWindow::apply_layout_state(const QByteArray& state)
{
    if (state.isEmpty() || !restoreState(state, kLayoutVersion))
        return false;
    // A floating pane saved on a screen that is gone would be unreachable.
    if (dock_panes_ != nullptr)
        dock_panes_->rescue_offscreen();
    return true;
}

void ShellWindow::save_layout()
{
    QSettings settings;
    settings.setValue(QStringLiteral("ui/geometry"), saveGeometry());
    settings.setValue(QStringLiteral("ui/windowState"), layout_state());
    // Which panes are open is the View menu's state. The window state alone
    // cannot say: Simple mode hides every pane without closing it.
    QStringList open;
    for (const auto& [name, action] :
         {std::pair{QStringLiteral("ports"), ports_action_},
          std::pair{QStringLiteral("inspector"), inspector_action_},
          std::pair{QStringLiteral("send"), send_action_},
          std::pair{QStringLiteral("monitor"), monitor_action_},
          std::pair{QStringLiteral("links"), links_action_},
          std::pair{QStringLiteral("plot"), plot_action_},
          std::pair{QStringLiteral("log"), log_action_},
          std::pair{QStringLiteral("json"), json_action_}})
    {
        if (action != nullptr && action->isChecked())
            open.push_back(name);
    }
    settings.setValue(QStringLiteral("ui/panesOpen"), open);
    // The panels of plugins are open unless the user closed them, so what is
    // saved is the panels that were closed, named by plugin and panel. One
    // whose plugin is not here now stays closed for when it comes back.
    QStringList closed(closed_panels_.cbegin(), closed_panels_.cend());
    closed.sort();
    settings.setValue(QStringLiteral("ui/panelsClosed"), closed);
    QStringList opened;
    for (const QString& key : opened_panels_)
    {
        if (!expected_panels_.contains(key))
            opened << key;
    }
    opened.sort();
    settings.setValue(QStringLiteral("ui/panelsOpened"), opened);
    settings.setValue(QStringLiteral("ui/layoutCustom"), layout_customised_);
    if (toolbox_width_ > 0)
        settings.setValue(QStringLiteral("ui/toolboxWidth"), toolbox_width_);
    else
        settings.remove(QStringLiteral("ui/toolboxWidth"));
}

void ShellWindow::set_toolbox_width(int width)
{
    toolbox_width_ = width;
    // The canvas takes all the room that the toolbox does not ask for.
    canvas_split_->setSizes(
        {width > 0 ? width : toolbox_->sizeHint().width(), 1});
}

void ShellWindow::restore_layout()
{
    QSettings settings;
    const QByteArray geometry =
        settings.value(QStringLiteral("ui/geometry")).toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);
    const QByteArray state =
        settings.value(QStringLiteral("ui/windowState")).toByteArray();
    if (!state.isEmpty())
    {
        restored_state_ = apply_layout_state(state);
        if (!restored_state_)
            settings.remove(QStringLiteral("ui/windowState"));
    }
    if (restored_state_)
    {
        layout_customised_ =
            settings.value(QStringLiteral("ui/layoutCustom"), false).toBool();
    }
    set_toolbox_width(
        settings.value(QStringLiteral("ui/toolboxWidth"), 0).toInt());
    // The panels of plugins are shown while something feeds them, unless the
    // user closed them, and while the user keeps them open.
    closed_panels_.clear();
    for (const QString& key :
         settings.value(QStringLiteral("ui/panelsClosed")).toStringList())
        closed_panels_.insert(key);
    opened_panels_.clear();
    for (const QString& key :
         settings.value(QStringLiteral("ui/panelsOpened")).toStringList())
        opened_panels_.insert(key);
    show_wanted_panels();
    if (restored_state_ && settings.contains(QStringLiteral("ui/panesOpen")))
    {
        const QStringList open =
            settings.value(QStringLiteral("ui/panesOpen")).toStringList();
        for (const auto& [name, action] :
             {std::pair{QStringLiteral("ports"), ports_action_},
              std::pair{QStringLiteral("inspector"), inspector_action_},
              std::pair{QStringLiteral("send"), send_action_},
              std::pair{QStringLiteral("monitor"), monitor_action_},
              std::pair{QStringLiteral("links"), links_action_},
              std::pair{QStringLiteral("plot"), plot_action_},
              std::pair{QStringLiteral("log"), log_action_},
              std::pair{QStringLiteral("json"), json_action_}})
        {
            if (action == nullptr)
                continue;
            const QSignalBlocker blocker(action);
            action->setChecked(open.contains(name));
        }
    }
}

void ShellWindow::reset_layout()
{
    // The bottom panes go back to one tab group at the bottom, Monitor in
    // front, and the panes that start open are open.
    if (dock_panes_ != nullptr)
    {
        QVector<QDockWidget*> bottom = {monitor_dock_, links_dock_,
                                        plot_dock_,    log_dock_,
                                        json_dock_,    debug_dock_};
        for (const plugin_panel_entry& each : plugin_panels_)
            bottom.push_back(each.dock);
        for (QDockWidget* dock : bottom)
        {
            if (dock == nullptr)
                continue;
            if (dock->isFloating())
                dock->setFloating(false);
            removeDockWidget(dock);
            addDockWidget(Qt::BottomDockWidgetArea, dock);
        }
        for (QDockWidget* dock : bottom)
        {
            if (dock != nullptr && dock != monitor_dock_)
                tabifyDockWidget(monitor_dock_, dock);
        }
        // Every pane that starts open is open again; the links list and the
        // Plot start closed.
        for (QAction* action : {ports_action_, inspector_action_, send_action_,
                                monitor_action_, log_action_, json_action_})
        {
            if (action != nullptr)
                action->setChecked(true);
        }
        if (links_action_ != nullptr)
            links_action_->setChecked(false);
        if (plot_action_ != nullptr)
            plot_action_->setChecked(false);
        // The panels of plugins that something feeds are open again, and no
        // other is.
        closed_panels_.clear();
        opened_panels_.clear();
        expected_panels_.clear();
        show_wanted_panels();
        sync_advanced_docks();
    }
    for (QDockWidget* dock : {ports_dock_, inspector_dock_, send_dock_})
    {
        if (dock->isFloating())
            dock->setFloating(false);
        removeDockWidget(dock);
    }
    addDockWidget(Qt::LeftDockWidgetArea, ports_dock_);
    addDockWidget(Qt::RightDockWidgetArea, inspector_dock_);
    addDockWidget(Qt::RightDockWidgetArea, send_dock_);
    tabifyDockWidget(inspector_dock_, send_dock_);
    inspector_dock_->raise();
    layout_customised_ = false;
    set_toolbox_width(0);
    // The sizes depend on whether the window is compact; apply that again.
    compact_ = !compact_;
    apply_compact();
    show_workspace();
    if (monitor_dock_ != nullptr)
        monitor_dock_->raise();
    // QMainWindow lays the docks out after this returns; a queued resize is
    // what makes the default sizes stick, as at start-up.
    apply_dock_sizes();
    QTimer::singleShot(0, this, [this] { apply_dock_sizes(); });
    if (dock_panes_ != nullptr)
        dock_panes_->refresh_tab_bars();
    status_->showMessage(tr("Layout reset."), 2500);
}

void ShellWindow::apply_dock_sizes()
{
    const auto metric = [](const char* name)
    { return Theme::instance().metric(QString::fromLatin1(name)); };
    const int ports =
        metric(compact_ ? "layout.ports.min" : "layout.ports.default");
    const int inspector =
        metric(compact_ ? "layout.inspector.min" : "layout.inspector.default");
    const int monitor = compact_ ? 156 : metric("layout.monitor.default");

    // QMainWindow honours the requested split only when the dock cannot be
    // smaller at that moment. Hold the floor for the first layout pass, then
    // relax it to the documented minimum so the user can still resize.
    ports_dock_->setMinimumWidth(ports);
    inspector_dock_->setMinimumWidth(inspector);
    if (monitor_dock_ != nullptr)
        monitor_dock_->setMinimumHeight(monitor);
    resizeDocks({ports_dock_, inspector_dock_}, {ports, inspector},
                Qt::Horizontal);
    resizeDocks({monitor_dock_}, {monitor}, Qt::Vertical);
}

void ShellWindow::apply_theme_setting()
{
    const QString theme =
        QSettings()
            .value(QStringLiteral("ui/theme"), QStringLiteral("system"))
            .toString();
    // Already applied before the window was built; this changes nothing then.
    Theme::instance().set_mode(saved_theme_mode());
    for (const QString& name :
         {QStringLiteral("system"), QStringLiteral("light"),
          QStringLiteral("dark")})
    {
        QAction* action =
            registry_.action(QStringLiteral("view.theme.") + name);
        if (action != nullptr)
        {
            const QSignalBlocker blocker(action);
            action->setChecked(theme == name);
        }
    }
}

void ShellWindow::apply_density_setting()
{
    Theme::instance().set_density(saved_density_mode());
    sync_density_actions();
}

/// Ticks the one density action that matches the theme.  The actions are in an
/// exclusive group, which tracks the checked action through the action's
/// changed signal, so the action is not blocked here: a blocked change would
/// leave the group with no current action and the old tick in place.  The
/// registry runs an action on triggered, not toggled, so this does not feed
/// back into the theme or the saved setting.
void ShellWindow::sync_density_actions()
{
    const bool compact = Theme::instance().density() == density_mode::compact;
    QAction* comfortable_action =
        registry_.action(QStringLiteral("view.density.comfortable"));
    QAction* compact_action =
        registry_.action(QStringLiteral("view.density.compact"));
    if (comfortable_action == nullptr || compact_action == nullptr)
        return;
    (compact ? compact_action : comfortable_action)->setChecked(true);
    (compact ? comfortable_action : compact_action)->setChecked(false);
}

void ShellWindow::apply_menu_palette()
{
    if (menuBar() == nullptr)
        return;
    QPalette palette = Theme::instance().palette();
    const QColor ink = Theme::instance().colour(colour_role::ink);
    palette.setColor(QPalette::WindowText, ink);
    palette.setColor(QPalette::ButtonText, ink);
    palette.setColor(QPalette::Text, ink);
    menuBar()->setPalette(palette);
}

void ShellWindow::resizeEvent(QResizeEvent* event)
{
    VSS_PROFILE_ZONE("gui.shell.resize");
    {
        VSS_PROFILE_ZONE("gui.shell.resize.main_window");
        QMainWindow::resizeEvent(event);
    }
    apply_compact();
}

void ShellWindow::update_toolbar_style()
{
    // Show the labels while they all fit in the row, and only the icons when
    // they do not or when the window is compact.  Qt would otherwise shorten
    // the labels to "Attach ... device".  The width needed does not depend on
    // the current style, so this cannot flip back and forth.
    const QFontMetrics metrics(toolbar_->font());
    const int icon = toolbar_->iconSize().width();
    int needed = toolbar_->contentsMargins().left() +
                 toolbar_->contentsMargins().right();
    for (const QAction* action : toolbar_->actions())
    {
        if (!action->isVisible())
            continue;
        if (action->isSeparator())
        {
            needed += 13;
            continue;
        }
        needed += metrics.horizontalAdvance(action->text()) + icon + 40;
    }
    const bool icons_only = compact_ || needed > toolbar_->width();
    const auto style =
        icons_only ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon;
    if (toolbar_->toolButtonStyle() != style)
        toolbar_->setToolButtonStyle(style);
}

bool ShellWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == toolbar_ && event != nullptr &&
        (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        update_toolbar_style();
    return QMainWindow::eventFilter(watched, event);
}

void ShellWindow::showEvent(QShowEvent* event)
{
    QMainWindow::showEvent(event);
    if (!layout_sized_)
    {
        if (!restored_state_)
        {
            // QMainWindow lays the docks out after the first show; a queued
            // resize is what makes the default 360/340/196 sizes stick.
            QTimer::singleShot(0, this,
                               [this]
                               {
                                   if (!restored_state_)
                                       apply_dock_sizes();
                               });
        }
        layout_sized_ = true;
    }
    apply_compact();
}

bool ShellWindow::confirm_exit()
{
    const auto ports = backend_.ports();
    const QString warning = exit_warning(ports_in_use(ports));
    if (background_ && !ports.empty())
    {
        // With background running on, quitting is the one way to stop the
        // ports, so it is always confirmed while any run.
        const QString body =
            !warning.isEmpty()
                ? warning
                : tr("This stops %1 ports and %2 links. Studio offers to "
                     "start them again the next time it opens.")
                      .arg(static_cast<qulonglong>(ports.size()))
                      .arg(static_cast<qulonglong>(backend_.links().size()));
        return ConfirmDialog::ask(tr("Stop the ports and quit?"), body,
                                  tr("Stop the ports and quit"),
                                  tr("Keep running"), true, this);
    }
    if (warning.isEmpty())
        return true;
    return ConfirmDialog::ask(tr("Close Studio?"), warning, tr("Close Studio"),
                              tr("Keep Studio open"), true, this);
}

void ShellWindow::closeEvent(QCloseEvent* event)
{
    // The engine is part way through setting up ports; closing now would
    // leave half a setup.
    if (setup_busy())
    {
        event->ignore();
        return;
    }
    if (restarting_)
    {
        // The Studio that replaces this one (as administrator) starts the
        // same ports again, so this is not a Quit.
        save_layout();
        stops_ports_ = !backend_.ports().empty();
        if (background_)
        {
            save_running_now(false);
            QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        }
        event->accept();
        return;
    }

    if (background_ && !quitting_ && !backend_.ports().empty() &&
        load_ui_settings().keep_running_on_close)
    {
        if (tray_ != nullptr && tray_->visible())
        {
            save_layout();
            save_running_now(false);
            hide();
            event->ignore();
            show_background_notice();
            return;
        }
        // Nowhere to keep a hidden Studio: never hide what cannot be found.
        ConfirmDialog dialog(
            tr("Keep the ports running?"),
            tr("This desktop has no notification area to keep Studio in. "
               "Minimise the window to keep the ports running, or stop them "
               "and quit."),
            QVector<confirm_choice>{
                {tr("Cancel"), QString(), true},
                {tr("Stop the ports and quit"), QStringLiteral("danger"),
                 false},
                {tr("Minimise instead"), QStringLiteral("primary"), false}},
            2, this);
        dialog.exec();
        if (dialog.chosen() == 2)
            showMinimized();
        if (dialog.chosen() != 1)
        {
            event->ignore();
            return;
        }
        quitting_ = true;
    }

    if (!confirm_discard() || !confirm_exit())
    {
        quitting_ = false;
        event->ignore();
        return;
    }
    event->accept();
    finish_quit();
}

void ShellWindow::quit_studio()
{
    if (setup_busy())
        return;
    quitting_ = true;
    if (!confirm_discard() || !confirm_exit())
    {
        quitting_ = false;
        return;
    }
    finish_quit();
}

void ShellWindow::finish_quit()
{
    quitting_ = true;
    if (isVisible())
        save_layout();
    if (!background_)
        return;
    stops_ports_ = !backend_.ports().empty();
    save_running_now(true);
    if (running_save_ != nullptr)
        running_save_->stop();
    if (tray_ != nullptr)
        tray_->hide();
    // The window may be hidden, and the last window closing does not end the
    // program while background running is on, so end it here.
    QTimer::singleShot(0, qApp, &QCoreApplication::quit);
}

void ShellWindow::enable_background(const QString& running_path, bool use_tray)
{
    if (background_)
        return;
    background_ = true;
    running_path_ = running_path;
    QApplication::setQuitOnLastWindowClosed(false);

    running_save_ = new QTimer(this);
    running_save_->setSingleShot(true);
    running_save_->setInterval(1000);
    connect(running_save_, &QTimer::timeout, this,
            [this] { save_running_now(false); });
    // Signing out or shutting down ends Studio without a Quit: keep what
    // runs so it comes back.
    connect(qApp, &QGuiApplication::commitDataRequest, this,
            [this](QSessionManager&) { save_running_now(false); });

    if (use_tray)
    {
        tray_ = new StudioTray(this);
        connect(tray_, &StudioTray::open_requested, this,
                &ShellWindow::bring_to_front);
        connect(tray_, &StudioTray::quit_requested, this,
                &ShellWindow::quit_studio);
        connect(tray_, &StudioTray::sign_in_toggled, this,
                [this](bool on)
                {
                    if (!set_sign_in_start(on))
                        tray_->notify(tr("Could not change start at sign-in"),
                                      tr("Studio could not write the sign-in "
                                         "entry. Nothing was changed."),
                                      true);
                    tray_->set_sign_in(sign_in_start_available(),
                                       sign_in_start_enabled());
                });
        // Refresh the sign-in item each time the menu opens: the entry can
        // change in Preferences or outside Studio.
        connect(tray_->menu(), &QMenu::aboutToShow, this,
                [this]
                {
                    tray_->set_sign_in(sign_in_start_available(),
                                       sign_in_start_enabled());
                });
        tray_->set_sign_in(sign_in_start_available(), sign_in_start_enabled());
        tray_->show();
    }

    connect(&backend_, &StudioBackend::engine_lost, this,
            &ShellWindow::on_engine_lost);
    connect(&backend_, &StudioBackend::engine_back, this,
            &ShellWindow::on_engine_back);

    bool damaged = false;
    const auto setup = load_running_setup(running_path_, &damaged);
    if (damaged)
    {
        const QString text = tr("The ports from last time could not be read, "
                                "so Studio started without them.");
        status_->showMessage(text, 10000);
        log_local(text);
    }
    if (setup && !setup->state.stopped)
    {
        if (backend_.ports().empty())
            start_running_setup(true);
        else
            take_running_setup(setup->state);
    }
    update_resume_banner();
    update_tray();
}

bool ShellWindow::needed_in_background() const
{
    // Ports being started are a reason to stay: they may not be listed yet.
    return apply_work_.busy() || restore_failed_ || !backend_.ports().empty();
}

void ShellWindow::bring_to_front()
{
    if (isMinimized())
        showNormal();
    else
        show();
    raise();
    activateWindow();
}

void ShellWindow::schedule_running_save()
{
    // A fixed delay from the first change, not from the last: counters make
    // the ports change all the time while traffic flows.
    if (running_save_ != nullptr && !loading_ && !quitting_ &&
        !running_save_->isActive())
        running_save_->start();
}

void ShellWindow::save_running_now(bool stopped)
{
    if (!background_ || running_path_.isEmpty())
        return;
    if (engine_away_ && !stopped)
        return;
    if (backend_.ports().empty() && !stopped)
    {
        // Nothing runs: keep a stopped setup that can still be started
        // again, and otherwise forget the last one.
        const auto kept = support::load_running_state(running_path_);
        if (kept.stopped)
            return;
    }
    const support::running_state state{document_path_, dirty_, stopped};
    const auto document = backend_.snapshot();
    const auto text = vss::config::to_json(document);
    const QByteArray key =
        (text ? QByteArray::fromStdString(*text) : QByteArray()) +
        state.document_path.toUtf8() + (state.dirty ? "1" : "0") +
        (state.stopped ? "1" : "0");
    if (key == running_written_)
        return;
    if (support::save_running_setup(running_path_, document, state))
        running_written_ = key;
}

void ShellWindow::take_running_setup(const support::running_state& state)
{
    // Studio ended without a Quit and the background agent kept its ports.
    document_path_ = state.document_path;
    title_override_.clear();
    last_signature_ = document_signature();
    dirty_ = state.dirty;
    update_title();
    const QString text =
        tr("Your ports kept running while Studio was not: %1 ports, %2 links.")
            .arg(static_cast<qulonglong>(backend_.ports().size()))
            .arg(static_cast<qulonglong>(backend_.links().size()));
    status_->showMessage(text, 6000);
    log_local(text);
    show_workspace();
    status_->refresh();
}

void ShellWindow::on_engine_lost()
{
    // What the timer still had to write is the setup that has to come back.
    if (!engine_away_ && running_save_ != nullptr && running_save_->isActive())
    {
        running_save_->stop();
        save_running_now(false);
    }
    engine_away_ = true;
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(engine_losses_, [now](const auto& when)
                  { return now - when > std::chrono::minutes(2); });
    engine_losses_.push_back(now);
    const QString text = tr("The background agent stopped, and the ports with "
                            "it. Studio is starting it again.");
    status_->showMessage(text, 10000);
    log_local(text);
    status_->refresh();
}

void ShellWindow::on_engine_back(bool empty)
{
    // The ids of the new studio say nothing about the steps of the old one.
    undo_.clear();
    if (!empty)
    {
        engine_away_ = false;
        return;
    }
    // One change at a time: what the window was doing failed with the agent
    // and is about to say so.
    if (setup_busy())
    {
        QTimer::singleShot(200, this, [this] { on_engine_back(true); });
        return;
    }
    engine_away_ = false;
    constexpr std::size_t kLossesInARow = 3;
    if (engine_losses_.size() >= kLossesInARow)
    {
        support::running_state state =
            support::load_running_state(running_path_);
        state.stopped = true;
        support::save_running_state(running_path_, state);
        const QString text =
            tr("The background agent keeps stopping, so Studio did not start "
               "the ports again.");
        status_->showMessage(text, 10000);
        log_local(text);
        if (tray_ != nullptr && !isVisible())
            tray_->notify(tr("The ports are not running"),
                          tr("Open Studio to start them again."), true);
        restore_failed_ = true;
        // The backend shows the empty studio after this.
        QTimer::singleShot(0, this, [this] { update_resume_banner(); });
        return;
    }
    if (background_ && !support::load_running_state(running_path_).stopped)
        start_running_setup(true);
}

void ShellWindow::show_agent_missing(const QString& reason)
{
    const QString text =
        tr("The background agent could not be used, so your ports run in this "
           "window and stop if it does. %1")
            .arg(reason);
    agent_banner_->set_text(text);
    agent_banner_->setVisible(true);
    log_local(text);
}

void ShellWindow::start_running_setup(bool automatic)
{
    bool damaged = false;
    const auto setup = load_running_setup(running_path_, &damaged);
    if (!setup)
    {
        update_resume_banner();
        return;
    }
    if (!automatic && !backend_.ports().empty())
        return;

    apply_in_background(
        setup->document, false,
        [this, setup = *setup, automatic](const vss::result<void>& applied,
                                          failed_apply)
        {
            if (!applied)
            {
                const QString text =
                    tr("Could not start the ports from last time: %1")
                        .arg(error_text(applied.error()));
                status_->showMessage(text, 10000);
                log_local(text);
                if (tray_ != nullptr && !isVisible())
                    tray_->notify(
                        tr("Could not start the ports from last time"),
                        tr("Open Studio to see why and start them again."),
                        true);
                if (automatic)
                    restore_failed_ = true;
                // Offer it again from the banner, as after a Quit.
                support::running_state state = setup.state;
                state.stopped = true;
                support::save_running_state(running_path_, state);
                update_resume_banner();
                return;
            }
            restore_failed_ = false;
            if (PluginBackend* host = backend_.plugin_backend())
                host->forget_old_places(place_names_in(backend_));
            document_path_ = setup.state.document_path;
            title_override_.clear();
            last_signature_ = document_signature();
            dirty_ = setup.state.dirty;
            update_title();
            const QString text =
                automatic ? tr("Started the ports that were running before: "
                               "%1 ports, %2 links.")
                                .arg(setup.ports)
                                .arg(setup.links)
                          : tr("Started the ports again: %1 ports, %2 links.")
                                .arg(setup.ports)
                                .arg(setup.links);
            status_->showMessage(text, 6000);
            log_local(text);
            show_workspace();
            status_->refresh();
            save_running_now(false);
            update_resume_banner();
            update_tray();
        });
}

void ShellWindow::update_resume_banner()
{
    if (resume_banner_ == nullptr)
        return;
    if (!background_ || !backend_.ports().empty())
    {
        resume_banner_->setVisible(false);
        return;
    }
    const auto setup = load_running_setup(running_path_);
    if (!setup || !setup->state.stopped)
    {
        resume_banner_->setVisible(false);
        return;
    }
    resume_banner_->set_text(
        tr("Last time, %1 ports and %2 links were running.")
            .arg(setup->ports)
            .arg(setup->links));
    resume_banner_->setVisible(true);
}

void ShellWindow::update_tray()
{
    if (tray_ == nullptr)
        return;
    const bool lost =
        backend_.caps().recreate_ports && !backend_.lost_ports().empty();
    tray_->set_state(static_cast<int>(backend_.ports().size()),
                     static_cast<int>(backend_.links().size()), lost);
    if (lost && !was_lost_ && !isVisible())
        tray_->notify(tr("Some COM ports were lost"),
                      tr("Open Studio to recreate them."), true);
    was_lost_ = lost;
}

void ShellWindow::show_background_notice()
{
    if (tray_ == nullptr)
        return;
    QSettings settings;
    const QString key = QStringLiteral("ui/backgroundNoticeShown");
    if (settings.value(key, false).toBool())
        return;
    settings.setValue(key, true);
    tray_->notify(
        tr("Studio is still running your ports"),
        sign_in_start_available()
            ? tr("Open it again from this icon, or quit it there to stop the "
                 "ports. To have them back after a restart, choose Start when "
                 "I sign in in the same menu.")
            : tr("Open it again from this icon, or quit it there to stop the "
                 "ports."));
}

bool ShellWindow::run_selftest()
{
    QStringList failures;
    const auto fail = [&failures](const QString& text)
    {
        failures << text;
        std::fprintf(stderr, "selftest: FAIL: %s\n", text.toUtf8().constData());
    };

    show();
    QApplication::processEvents();

    // Simple mode is always the setups page; an empty setup in Advanced mode
    // is the empty canvas.
    if (!level_.advanced() && central_->currentWidget() != simple_page_)
        fail(QStringLiteral("Simple mode did not show the setups page"));
    if (level_.advanced() && backend_.ports().empty() &&
        central_->currentWidget() != workspace_)
        fail(QStringLiteral(
            "the empty Advanced studio did not show the canvas"));
    if (registry_.actions().isEmpty())
        fail(QStringLiteral("the action registry is empty"));
    // The application icon is in the program and draws something at the sizes
    // a title bar, a taskbar and a dock ask for.
    {
        const QIcon app_icon = IconProvider::instance().app_icon();
        if (app_icon.isNull())
        {
            fail(QStringLiteral("the application icon is missing"));
        }
        else
        {
            for (const int side : {16, 32, 256})
            {
                // At a display scale above 100 percent the pixmap has more
                // pixels than `side`, so the middle is found from its width.
                const QImage image = app_icon.pixmap(side, side).toImage();
                if (image.isNull() || image.width() < side ||
                    qAlpha(image.pixel(image.width() / 2,
                                       image.height() / 2)) == 0)
                {
                    fail(QStringLiteral(
                             "the application icon draws nothing at %1 px")
                             .arg(side));
                }
            }
        }
    }
    if (!registry_.shortcuts_unique())
    {
        fail(QStringLiteral("duplicate shortcuts: %1")
                 .arg(registry_.duplicate_shortcuts().join(
                     QStringLiteral(", "))));
    }
    if (registry_.action(QStringLiteral("file.new")) == nullptr)
        fail(QStringLiteral("File, New is not registered"));
    if (registry_.action(QStringLiteral("tools.search")) == nullptr)
        fail(QStringLiteral("the command palette action is not registered"));
    if (topology_ == nullptr ||
        topology_->accessibleName() != topology_text::view_name())
    {
        fail(QStringLiteral("the topology view is missing its name"));
    }
    if (links_action_ == nullptr ||
        registry_.action(QStringLiteral("view.links")) == nullptr)
    {
        fail(QStringLiteral("the links list action is not registered"));
    }

    const auto created = backend_.create_virtual_port(
        QStringLiteral("selftest"), vss::virtual_port_kind::loopback, true);
    if (!created)
    {
        fail(QStringLiteral("create_virtual_port: %1")
                 .arg(error_text(created.error())));
    }
    else
    {
        backend_.refresh();
        QApplication::processEvents();
        if (!level_.advanced())
        {
            // Simple mode keeps the setups page; the canvas is Advanced.
            if (central_->currentWidget() != simple_page_)
                fail(QStringLiteral("Simple mode left the setups page"));
        }
        else
        {
            if (central_->currentWidget() != workspace_)
                fail(QStringLiteral(
                    "the workspace did not replace the launcher"));
            if (!ports_dock_->isVisible())
                fail(QStringLiteral("the Ports dock is not visible"));
            if (topology_->node_count() != 1)
            {
                fail(QStringLiteral(
                    "the topology did not draw the created port"));
            }
            if (!topology_->summary().contains(QStringLiteral("1 port")))
                fail(QStringLiteral("the topology summary did not update"));
        }
        const auto removed = backend_.remove_port(*created);
        if (!removed)
            fail(QStringLiteral("remove_port: %1")
                     .arg(error_text(removed.error())));
        backend_.refresh();
        QApplication::processEvents();
        if (!level_.advanced() && central_->currentWidget() != simple_page_)
            fail(QStringLiteral("the setups page did not stay after removal"));
        if (level_.advanced() && central_->currentWidget() != workspace_)
            fail(QStringLiteral("the empty canvas did not stay after removal"));
    }

    // The canvas paints only while its page is the one on screen, and Simple
    // mode keeps the setups page up, so nothing in an offscreen self-test has
    // ever painted a canvas. Lift the workspace page, draw one frame and put
    // the page back: `gui.paint.canvas_background`, the first statement of
    // TopologyView::drawBackground, is a required zone of the `gui` profile in
    // perf/required-zones.json, so the GUI capture in the profiling leg needs
    // this frame to be a paint that really happened (docs/profiling.md).
    if (workspace_ == nullptr || topology_ == nullptr ||
        topology_->viewport() == nullptr)
    {
        fail(QStringLiteral("the canvas has no viewport to paint"));
    }
    else
    {
        QWidget* const shown = central_->currentWidget();
        central_->setCurrentWidget(workspace_);
        QApplication::processEvents();
        if (topology_->viewport()->width() < 2 ||
            topology_->viewport()->height() < 2)
        {
            fail(QStringLiteral("the canvas has no size to paint at"));
        }
        // Synchronous, so the frame is drawn here and not whenever the
        // platform next decides to expose the window.
        topology_->viewport()->repaint();
        // The software canvas paints through QGraphicsView, whose
        // drawBackground carries the zone. With a graphics device the GPU
        // canvas widget draws the whole frame itself and no drawBackground
        // runs at all, so the check is only made of the software path.
        if (!topology_->gpu_active() && topology_->last_paint_ms() <= 0.0)
            fail(QStringLiteral("the canvas painted no frame"));
        central_->setCurrentWidget(shown);
        QApplication::processEvents();
    }

    if (backend_.caps().shared_bus)
    {
        // A shared bus through the same backend the Connect dialog uses: three
        // members, one link, and the link goes when the members do.
        std::vector<vss::endpoint_id> members;
        for (const char* name : {"selftest-a", "selftest-b", "selftest-c"})
        {
            const auto member = backend_.create_virtual_port(
                QString::fromLatin1(name), vss::virtual_port_kind::loopback,
                true);
            if (!member)
            {
                fail(QStringLiteral("create_virtual_port for the bus: %1")
                         .arg(error_text(member.error())));
                break;
            }
            members.push_back(*member);
        }
        if (members.size() == 3)
        {
            const auto bus = backend_.bus(members, {});
            backend_.refresh();
            QApplication::processEvents();
            const auto links = backend_.links();
            if (!bus)
            {
                fail(QStringLiteral("bus: %1").arg(error_text(bus.error())));
            }
            else if (links.size() != 1 ||
                     links.front().shape != link_shape::bus ||
                     links.front().sources.size() != 3)
            {
                fail(QStringLiteral("the shared bus did not show as one link "
                                    "of three ports"));
            }
        }
        for (const vss::endpoint_id id : members)
            static_cast<void>(backend_.remove_port(id));
        backend_.refresh();
        QApplication::processEvents();
        if (!backend_.links().empty())
            fail(QStringLiteral("removing the members left the bus behind"));
    }

    qputenv("VSS_HIGH_CONTRAST", QByteArrayLiteral("1"));
    Theme::instance().set_mode(theme_mode::dark);
    Theme::instance().set_mode(theme_mode::light);
    if (qApp == nullptr || !qApp->styleSheet().isEmpty())
        fail(
            QStringLiteral("high contrast did not drop the custom stylesheet"));
    qunsetenv("VSS_HIGH_CONTRAST");
    qputenv("VSS_REDUCE_MOTION", QByteArrayLiteral("1"));
    if (!Theme::instance().reduced_motion() ||
        Theme::instance().motion_ms(motion_kind::hover) != 0)
    {
        fail(QStringLiteral("reduced motion did not stop the animations"));
    }
    qunsetenv("VSS_REDUCE_MOTION");
    Theme::instance().set_mode(theme_mode::dark);
    Theme::instance().set_mode(theme_mode::light);

    set_dirty(false);
    failures += run_accessibility_checks(registry_, this);
    if (!failures.isEmpty())
    {
        for (const auto& text : failures)
            std::fprintf(stderr, "selftest: %s\n", text.toUtf8().constData());
        return false;
    }
    return true;
}

} // namespace vss::gui

namespace vss::gui
{

void ShellWindow::sync_canvas_editing()
{
    if (canvas_ == nullptr)
        return;
    const bool advanced = level_.advanced();
    canvas_->set_editing(advanced);
    QAction* toolbox = registry_.action(QStringLiteral("view.toolbox"));
    if (toolbox_ != nullptr)
    {
        const bool shown = toolbox == nullptr || toolbox->isChecked();
        toolbox_->setVisible(advanced && shown);
    }
}

} // namespace vss::gui
