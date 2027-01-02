//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_SHELL_SHELL_WINDOW_HPP
#define VSS_GUI_SHELL_SHELL_WINDOW_HPP

#include "backend/background_work.hpp"
#include "backend/studio_backend.hpp"
#include "panes/selection_service.hpp"
#include "shell/action_registry.hpp"
#include "shell/level_service.hpp"
#include "shell/undo_service.hpp"
#include "support/event_log.hpp"
#include "backend/plugin_view.hpp"
#include "widgets/port_menu.hpp"

#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <QSet>
#include <QString>

#include <chrono>
#include <functional>
#include <vector>

class QAction;
class QDockWidget;
class QLabel;
class QLineEdit;
class QMenu;
class QSplitter;
class QStackedWidget;
class QProgressBar;
class QThread;
class QTimer;
class QToolBar;

namespace vss::gui::support
{
struct running_state;
} // namespace vss::gui::support

namespace vss::gui
{

class EventLogPanel;
class PlotPanel;
class InspectorPanel;
class Launcher;
class LicenceNotice;
class PluginNotice;
namespace support
{
class PluginPanel;
class PluginPromptQueue;
class DebugAccessPanel;
class DecodedDialog;
class RemoteDialog;
}
class FixtureBehaviours;
struct setup_group;
class MonitorPanel;
class NoteBanner;
class OwnerBar;
class CanvasController;
class DockPanes;
class PaneHeader;
class PortsPanel;
class SendPanel;
class StatusBar;
class TabRowButton;
class StudioTray;
class TopologyJsonEditor;
class UpdateNotice;

namespace updates
{
class UpdateService;
} // namespace updates

namespace topology
{
class LinksList;
class TopologyView;
class Toolbox;
} // namespace topology

namespace simple
{
class SimplePage;
} // namespace simple

/// The redesigned frame: menu, toolbar, launcher, docks and status bar.
///
/// The panes are placeholders until WP3 to WP8.  Every action is registered
/// once and the menus, toolbar and palette are built from that registry.
class ShellWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit ShellWindow(StudioBackend& backend, QWidget* parent = nullptr);
    ~ShellWindow() override;

    bool run_selftest();

    /// Asks whether to close while programs have Studio's ports open, which
    /// closing removes under them.  True when none do, or the user agrees.
    bool confirm_exit();

    /// Turns on running in the background (see
    /// `docs/gui-design/docs/10-running-in-the-background.md`): closing the
    /// window keeps the ports running behind the notification-area icon, the
    /// running setup is kept in `running_path` a second after each change,
    /// and what was running when Studio last stopped without a Quit starts
    /// again now.  `use_tray` false is a desktop without a notification area.
    /// Only `main` calls this, so tests and the self-test keep the old
    /// close-means-quit behaviour unless they ask for it.
    void enable_background(const QString& running_path, bool use_tray);
    bool background_enabled() const noexcept { return background_; }

    /// Whether a Studio that was started hidden (`--background`) has a reason
    /// to stay: ports run, or the ports from last time could not start.  In
    /// the second case the notification that says so, and the Start again
    /// banner behind it, are only there while Studio is.
    bool needed_in_background() const;

    /// The background agent was to run the ports and could not be had, so they
    /// run in this process: a banner says so, and why.
    void show_agent_missing(const QString& reason);

    /// The person quit Studio, or restarted it as administrator, while ports
    /// ran: what runs them is to stop as well, wherever that is.
    bool stops_ports() const { return stops_ports_; }
    /// True while a document is being applied to the engine on a worker
    /// thread (opening a setup, a template, or starting the ports again).
    bool applying() const noexcept { return apply_work_.busy(); }

    /// The dock of a plugin's panel, or null while the plugin is not
    /// available or does not declare it. Docks exist only for plugins that
    /// can run now.
    QDockWidget* plugin_panel_dock(const QString& plugin_id,
                                   const QString& panel_id) const;
    /// The page inside that dock.
    support::PluginPanel* plugin_panel_page(const QString& plugin_id,
                                            const QString& panel_id) const;
    /// The View menu action of that panel, or null.
    QAction* plugin_panel_action(const QString& plugin_id,
                                 const QString& panel_id) const;
    /// Shows the panel's dock, in front, and opens the panel: Simple mode is
    /// left for Advanced, as other flows do. A panel that is not available
    /// says so in the status bar.
    void open_plugin_panel(const QString& plugin_id, const QString& panel_id);
    /// The entries that the panels of available plugins add to the menu of a
    /// port or a link, in the order of the plugins. None in Simple mode. With
    /// `place`, the panels of a decoder plugin are left out unless the plugin
    /// decodes that place.
    std::vector<panel_menu_entry>
    panel_menu_entries(bool for_link, const QString& place = {}) const;
    /// An entry of a port's or a link's menu was chosen: opens the panel and
    /// sends it the `place` event with the name of the place.
    void run_panel_place(const panel_menu_entry& entry, const QString& place);
    /// A link as a place, by the names of its ends, as the plugin service
    /// names it. Empty when there is no such link.
    QString link_place(vss::link_id id) const;
    /// What the menu of a port shows now, in the Ports list and on the
    /// Topology.
    port_menu_state port_menu_state_for(vss::endpoint_id id) const;
    /// Switches a tool of "Analyse", such as Bus health, on or off for a port
    /// or a link. Switched on, its panel is shown.
    void switch_tool(const QString& plugin_id, const QString& type_id,
                     const QString& place, bool on);
    /// Shows the panel of a tool, for that port or link.
    void open_tool(const QString& plugin_id, const QString& panel_id,
                   const QString& place);

    /// The movable bottom panes (Monitor, Links, Log, Topology JSON and the
    /// panels of plugins).
    DockPanes* dock_panes() const noexcept { return dock_panes_; }
    /// The layout as saved: sizes, tabs, floating and open panes.
    QByteArray layout_state() const;
    /// Restores a saved layout. A state that does not fit this version, or
    /// is damaged, changes nothing and the default layout stays.
    bool apply_layout_state(const QByteArray& state);
    /// Puts the panes back as they start.
    void reset_layout();

    /// Shows the window again and puts it in front: the notification-area
    /// icon, and a second Studio that was started while this one runs.
    void bring_to_front();

    /// Quit Studio: asks, stops every port and link, and ends the program.
    void quit_studio();

    /// Writes the running setup now.  `stopped` records a Quit.
    void save_running_now(bool stopped = false);

    bool eventFilter(QObject* watched, QEvent* event) override;

    StudioTray* tray() const noexcept { return tray_; }
    NoteBanner* resume_banner() const noexcept { return resume_banner_; }
    LicenceNotice* licence_notice() const noexcept { return licence_notice_; }
    PluginNotice* plugin_notice() const noexcept { return plugin_notice_; }

    /// Gives the window the update service, once, after the window is made
    /// and before it is shown. The window then has the update notice under
    /// the licence notice, the update chip in the status bar, and the About
    /// and Settings dialogs it opens have their update parts. Null, the
    /// default, means no update screen at all. `service` outlives the window.
    void set_update_service(updates::UpdateService* service);
    UpdateNotice* update_notice() const noexcept { return update_notice_; }

    /// Opens the update dialog and returns when it is closed. Nothing
    /// happens without a service or while no update is on offer. `main`
    /// connects `update_dialog_requested` to this; a test that only wants to
    /// know that the dialog was asked for leaves it unconnected.
    void show_update_dialog();

Q_SIGNALS:
    /// The person asked for the update dialog: the chip, "Details" on the
    /// notice, or "Update..." in About (which is closed first).
    void update_dialog_requested();

protected:
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void build_actions();
    void build_menus();
    void build_toolbar();
    void build_docks();
    /// Makes the page of a pane as a child of the widget it is given.
    using page_maker = std::function<QWidget*(QWidget* pane)>;
    QDockWidget* make_pane_dock(const QString& object_name,
                                const QString& title,
                                const page_maker& make_page,
                                PaneHeader** header);
    /// Makes and takes away the docks of plugin panels as the plugins that
    /// declare them become available or stop.
    void sync_plugin_docks();
    /// Tells the plugin that its panel is open or closed, as its View entry
    /// is checked or not.
    void sync_plugin_panel_open(const QString& key);
    /// Whether a panel has a tab: the user opened it, or something feeds it
    /// and the user has not closed it.
    bool panel_wanted(const QString& key) const;
    /// Something started or stopped feeding a panel. Returns whether its tab
    /// came or went.
    bool note_panel_use(const QString& key, bool used);
    /// Checks the View entries of the panels that are to have a tab.
    void show_wanted_panels();
    /// Every panel by theme, with a check mark for those with a tab.
    void fill_panels_menu(QMenu* menu);
    void build_central();
    void build_status();

    void connect_backend();
    void on_backend_changed();
    void on_level_changed(bool advanced);
    void update_level_ui();
    void update_content();
    void update_title();
    /// Shows the banner while ports of the Windows driver are lost.
    void update_lost_banner();
    void recreate_lost_ports();
    void update_actions();
    void update_status();
    void update_dock_titles();
    void apply_compact();
    void update_toolbar_style();
    QString document_signature() const;
    /// Keeps where the nodes of the diagram are with the setup.
    void store_places(const QHash<vss::endpoint_id, QPoint>& places);
    /// What the window keeps with the setup changed, and no port or link.
    void on_notes_changed();
    void remove_selected_port();
    void copy_selected_port();
    void focus_inspector();

    void show_launcher();
    void show_workspace();
    void open_palette();
    void open_connect_ports();
    void open_share_wizard();
    void open_network_endpoint();
    /// The network dialog for a port, as a server or a client.
    void open_network_endpoint_for(vss::endpoint_id port, bool server);
    /// The Connect dialog on Shared bus with a port ticked.
    void open_bus_with(vss::endpoint_id port);
    void open_templates();
    void show_monitor();
    /// Shows the Send dock and puts the cursor in its input.
    void show_send();
    /// "Inspect": selects the port and shows its Inspector, in any state.
    void inspect_port(vss::endpoint_id id);
    /// Shows the Monitor with only this port's traffic.
    void open_in_monitor(vss::endpoint_id id);
    /// "Decode as..." for a port: chooses a decoder and starts it. With
    /// `replace_plugin` and `replace_instance` (the Inspector's "Change..."),
    /// the decoder that port had is stopped when another is chosen.
    void show_decode(vss::endpoint_id id, const QString& replace_plugin = {},
                     quint64 replace_instance = 0);
    /// "Settings..." of a decoder or a tool that runs: asks for them and
    /// starts it again with the answer.
    void change_decoder_settings(const QString& plugin_id,
                                 const QString& type_id, const QString& place,
                                 quint64 instance);
    /// "Decoded traffic": what every running decoder has found.
    void show_decoded();
    /// "Remote computer": watch or control the other computer of a seat
    /// through the Remote plugin.
    void show_remote();
    void run_port_action(vss::endpoint_id id, port_menu_action action);
    void run_job(const QString& job);
    void placeholder(const QString& what);

    void refresh_topology();
    void sync_selection();
    void validate_selection();
    void copy_port_name(vss::endpoint_id id);
    void remove_selection();
    void remove_selected_link();
    void remove_link(vss::link_id id);
    void undo_last();
    void redo_last();
    /// Sets up again what plugins did at the ports and links that Undo or Redo
    /// made again: those that `before` does not name.
    void give_back_plugins(const QStringList& before);
    void update_undo_actions();
    void remove_port(vss::endpoint_id id);
    void remove_selected_setup();
    void remove_setup(const setup_group& group, bool confirm = true);
    void remove_all_setups();
    void add_program_port();
    vss::link_id share_link_of_selection() const;
    void show_rename(vss::endpoint_id id);
    /// The script that answers on a port, from the port's menu.
    void show_script(vss::endpoint_id id);
    /// Stops or starts a port that was made from an address.
    void set_port_running(vss::endpoint_id id, bool run);
    /// Tries the connection of a network client now, not at its next try.
    void connect_again(vss::endpoint_id id);
    void set_port_paused(vss::endpoint_id id, bool pause);
    void show_com_number(vss::endpoint_id id);
    void show_release_port(vss::endpoint_id id);
    void show_links_dock(bool shown);
    void connect_from_port(vss::endpoint_id id);

    // Advanced tools, WP7.  Each one replaces a placeholder handler with the
    // real dialog or dock; unsupported capabilities stay disabled inside.
    void open_add_fixture();
    void open_wiring();
    void open_benchmark();
    void open_export_command();
    void show_owner_controls();
    void update_owner_bar();
    void sync_advanced_docks();
    void sync_canvas_editing();
    void log_local(const QString& text);

    void open_setup_check();
    void open_driver_setup();
    /// `page` is a page of the dialog, or -1 for the one it opens on.
    void open_settings(int page = -1);
    /// Shows or hides the Debug access tab to follow debug access.
    void sync_debug_dock();
    /// The status bar chip and Settings ask for the tab.
    void show_debug_tab();
    void open_troubleshoot();
    void open_shortcuts();
    /// With `updates_tab` the dialog opens on the Updates tab and a check
    /// by hand starts.
    void open_about(bool updates_tab = false);
    /// Only says that the update dialog is wanted.
    void open_update_dialog();
    /// Sets the tooltip of "Check for updates..." and its enabled state from
    /// the service.
    void update_update_action();
    /// Selects the port or link that plugins know by this name, if it is there.
    void select_place(const QString& name);
    void open_licence();
    /// Opens Plugins, on the plugin with this id (and folder) when given, and
    /// asks for the decision about it when `decide` is set.
    void open_plugins(const QString& plugin_id = {}, const QString& folder = {},
                      bool decide = false);
    /// Shows what the plugin host reports in the toolbox, on the canvas and
    /// in the Inspector.
    void update_plugin_surfaces();
    /// Asks each plugin that runs for the instance that a setup this window
    /// read names on one of its ports: the instance whose settings name that
    /// port.  A part whose plugin is missing, or is not running, keeps its
    /// note and nothing is made for it, as before.
    void make_plugin_fixture_instances();
    void connect_plugins();
    /// A note's action, or "Show in Plugins", on a part a plugin provides.
    void handle_part_action(const QString& plugin_id, int action);
    void open_support();
    void open_help_contents();
    void open_bundle();
    void copy_environment();
    void restart_elevated();

    // WP5 basic flows.  Each opens one real dialog and acts on its result.
    void show_add_port(bool pair_selected = false);
    void show_pair();
    void show_attach_device();
    /// "Watch traffic".  With a bus, its entry is chosen to start with.
    void show_watch(vss::link_id bus = 0);
    void show_port_ready(vss::endpoint_id port, const QString& virtual_kind);
    void focus_monitor(vss::endpoint_id port);

    void new_document();
    void open_document();
    /// Asks for a capture file and shows it in a window of its own.
    void open_capture();
    void open_path(const QString& path);
    /// Puts `document` into the engine on a worker thread, with the window
    /// locked and a progress bar showing, then runs `finished` on the GUI
    /// thread.  `replace` makes the running setup equal the document (File,
    /// Open and templates); otherwise the document is added to what runs,
    /// which is for the restore at start-up.  Nothing happens while an
    /// earlier apply, or the JSON view's, is still running.  `finished` is
    /// told what a replace that failed left behind; when that is not the
    /// setup that was running, the setup is already marked as changed.
    enum class failed_apply
    {
        /// The same ports and links, with the same ids: nothing was touched.
        untouched,
        /// The same setup, but ports or links were removed and made again.
        remade,
        /// Not the setup that was running.
        different
    };
    void apply_in_background(
        vss::config::document document, bool replace,
        std::function<void(const vss::result<void>&, failed_apply)> finished);
    /// True while the engine is being given a setup, by the window or by the
    /// JSON view.  Opening, a new setup and quitting wait for it.
    bool setup_busy() const;
    void save_document();
    void save_document_as();
    bool confirm_discard();
    void add_recent(const QString& path, const QString& summary);
    void set_dirty(bool dirty);

    void save_layout();
    void restore_layout();
    /// Sets how wide the canvas toolbox is; 0 is the width it starts with.
    void set_toolbox_width(int width);
    void apply_dock_sizes();
    void hide_all_docks();
    QAction* pane_action(const QDockWidget* dock) const;
    void show_pane(QDockWidget* dock);
    bool raise_if_behind(QDockWidget* dock);
    void apply_theme_setting();
    void apply_density_setting();
    void sync_density_actions();
    void apply_menu_palette();

    // Running in the background.
    void schedule_running_save();
    /// Starts the running setup in `running_path_`.  `automatic` is the start
    /// after a restart; otherwise the user chose Start again.
    void start_running_setup(bool automatic);
    /// The ports of the running setup run already, in the background agent:
    /// takes the facts about it that only the last window knew.
    void take_running_setup(const support::running_state& state);
    void on_engine_lost();
    void on_engine_back(bool empty);
    void update_resume_banner();
    void update_tray();
    void show_background_notice();
    void finish_quit();

    StudioBackend& backend_;
    ActionRegistry registry_{this};
    LevelService level_{this};
    SelectionService selection_{this};
    support::EventLog support_log_{this};

    QStackedWidget* central_ = nullptr;
    Launcher* launcher_ = nullptr;
    /// The Simple-mode body: setups, jobs and setup pages.
    simple::SimplePage* simple_page_ = nullptr;
    QWidget* workspace_ = nullptr;
    topology::TopologyView* topology_ = nullptr;
    topology::Toolbox* toolbox_ = nullptr;
    /// The toolbox and the canvas, side by side.
    QSplitter* canvas_split_ = nullptr;
    /// The width the user gave the toolbox, or 0.
    int toolbox_width_ = 0;
    CanvasController* canvas_ = nullptr;
    topology::LinksList* links_ = nullptr;
    QDockWidget* ports_dock_ = nullptr;
    QDockWidget* inspector_dock_ = nullptr;
    QDockWidget* send_dock_ = nullptr;
    QDockWidget* monitor_dock_ = nullptr;
    QDockWidget* links_dock_ = nullptr;
    QDockWidget* log_dock_ = nullptr;
    QDockWidget* plot_dock_ = nullptr;
    QDockWidget* json_dock_ = nullptr;
    /// The Debug access tab beside Monitor, Log and Topology JSON.  Shown
    /// only while debug access is on.
    QDockWidget* debug_dock_ = nullptr;
    support::DebugAccessPanel* debug_panel_ = nullptr;
    /// The person closed the tab; it stays closed until debug access is
    /// turned off and on again, or they ask for it from the status bar chip
    /// or Settings.
    bool debug_tab_closed_ = false;
    bool debug_was_on_ = false;
    bool settings_open_ = false;
    DockPanes* dock_panes_ = nullptr;
    QToolBar* toolbar_ = nullptr;
    PaneHeader* ports_header_ = nullptr;
    PaneHeader* inspector_header_ = nullptr;
    PaneHeader* send_header_ = nullptr;
    PaneHeader* monitor_header_ = nullptr;
    QLineEdit* search_ = nullptr;
    StatusBar* status_ = nullptr;
    TabRowButton* tab_panels_ = nullptr;
    PortsPanel* ports_panel_ = nullptr;
    InspectorPanel* inspector_panel_ = nullptr;
    SendPanel* send_panel_ = nullptr;
    FixtureBehaviours* behaviours_ = nullptr;
    MonitorPanel* monitor_panel_ = nullptr;
    OwnerBar* owner_bar_ = nullptr;
    NoteBanner* lost_banner_ = nullptr;
    NoteBanner* agent_banner_ = nullptr;
    LicenceNotice* licence_notice_ = nullptr;
    PluginNotice* plugin_notice_ = nullptr;
    support::PluginPromptQueue* plugin_prompts_ = nullptr;
    /// The Decoded traffic window, made when first asked for and deleted when
    /// closed.
    QPointer<support::DecodedDialog> decoded_dialog_;
    /// The Remote computer window, kept in the same way.
    QPointer<support::RemoteDialog> remote_dialog_;
    UpdateNotice* update_notice_ = nullptr;
    updates::UpdateService* update_service_ = nullptr;
    QThread* recreate_thread_ = nullptr;
    EventLogPanel* event_log_ = nullptr;
    PlotPanel* plot_ = nullptr;
    TopologyJsonEditor* json_editor_ = nullptr;
    QAction* advanced_action_ = nullptr;
    QAction* monitor_action_ = nullptr;
    QAction* links_action_ = nullptr;
    QAction* log_action_ = nullptr;
    QAction* plot_action_ = nullptr;
    QAction* json_action_ = nullptr;
    QAction* ports_action_ = nullptr;
    QAction* inspector_action_ = nullptr;
    QAction* send_action_ = nullptr;
    /// One for each panel of each plugin that is available, by
    /// "<plugin id>/<panel id>".
    struct plugin_panel_entry
    {
        QString key;
        QString plugin_id;
        QString panel_id;
        QDockWidget* dock = nullptr;
        support::PluginPanel* page = nullptr;
    };
    std::vector<plugin_panel_entry> plugin_panels_;
    /// The View entries, kept for as long as the window lives: the registry
    /// has no way to take one away.
    QHash<QString, QAction*> plugin_panel_actions_;
    /// The panels that the user closed. Every other panel of a plugin that
    /// can run is open: a panel shows when its plugin loads. The set keeps the
    /// panels of plugins that are not here now, for when they come back.
    QSet<QString> closed_panels_;
    /// The panels the user opened while nothing feeds them, which are kept
    /// open, also after Studio starts again.
    QSet<QString> opened_panels_;
    /// The panels that something feeds now (`support::panel_in_use`).
    QSet<QString> used_panels_;
    /// The opened panels that are open only for now: opened together with a
    /// tool that starts, or looked at when the last tool stopped.
    QSet<QString> expected_panels_;
    /// The panels that were told they are open.
    QSet<QString> plugin_panels_told_open_;
    QMenu* panes_menu_ = nullptr;
    QAction* panes_end_ = nullptr;
    /// True once the user has moved a pane; the compact window then leaves
    /// the arrangement alone.
    bool layout_customised_ = false;

    QString document_path_;
    QString last_signature_;
    QString title_override_;
    bool dirty_ = false;
    bool loading_ = false;
    /// Applies a document to the engine on a worker thread: making ports
    /// installs devices in Windows and takes seconds.
    BackgroundWork apply_work_;
    QProgressBar* apply_bar_ = nullptr;
    UndoService undo_;
    /// The ports the history was recorded against; a change to the set
    /// clears the history.
    std::vector<vss::endpoint_id> history_ports_;
    bool launcher_forced_ = false;
    bool compact_ = false;
    bool layout_sized_ = false;
    bool restored_state_ = false;
    bool shell_hiding_docks_ = false;
    bool restarting_ = false;

    bool background_ = false;
    bool quitting_ = false;
    bool stops_ports_ = false;
    bool was_lost_ = false;
    bool restore_failed_ = false;
    /// The agent that ran the ports has gone.  Until they run again, or could
    /// not, the setup that ran is not written over.
    bool engine_away_ = false;
    /// When the agent went, lately: one that keeps going is not given the
    /// same ports again and again.
    std::vector<std::chrono::steady_clock::time_point> engine_losses_;
    QString running_path_;
    QByteArray running_written_;
    QTimer* running_save_ = nullptr;
    StudioTray* tray_ = nullptr;
    NoteBanner* resume_banner_ = nullptr;
};

} // namespace vss::gui

#endif // VSS_GUI_SHELL_SHELL_WINDOW_HPP
