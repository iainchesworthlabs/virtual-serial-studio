//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_PANES_INSPECTOR_PANEL_HPP
#define VSS_GUI_PANES_INSPECTOR_PANEL_HPP

#include "backend/plugin_part_view.hpp"
#include "backend/studio_backend.hpp"
#include "panes/traffic_strip.hpp"
#include "support/plugin_parts.hpp"
#include "widgets/port_menu.hpp"

#include <QElapsedTimer>
#include <QWidget>

#include <array>
#include <optional>
#include <vector>

class QBoxLayout;
class QComboBox;
class QLabel;
class QPushButton;
class QScrollArea;
class QTimer;
class QVBoxLayout;

namespace vss::gui
{

class CopyButton;
class FixtureBehaviours;
class FixturePanel;
class NoteBanner;
class PluginBackend;
class Section;
class StatusChip;
class Switch;

/// The Inspector dock. At the top what the port is, its state, what is wrong
/// with it and its traffic; under it a section for each thing that belongs to
/// it. A closed section says in its line what is in it, and which are open is
/// remembered.
class InspectorPanel final : public QWidget
{
    Q_OBJECT

public:
    explicit InspectorPanel(StudioBackend& backend, QWidget* parent = nullptr);

    void set_advanced(bool advanced);
    void set_selected_port(vss::endpoint_id id);
    /// What the ports that a plugin provides say about their plugins, from
    /// the shell. The selected port's is shown as "Provided by", its note and
    /// its action; a port with none shows nothing of it.
    void set_plugin_parts(
        const QHash<vss::endpoint_id, vss::gui::part_description>& parts);
    /// The "Provided by" block, hidden for a port no plugin provides.
    QWidget* plugin_block() const noexcept { return plugin_block_; }
    NoteBanner* plugin_note() const noexcept { return plugin_note_; }
    /// Shown while what the plugin sends gets to real equipment on a bus.
    NoteBanner* plugin_bus_note() const noexcept { return plugin_bus_note_; }
    /// The "monitor" block, hidden for a port that is not a monitor.
    QWidget* monitor_block() const noexcept { return monitor_block_; }
    QPushButton* monitor_open_button() const noexcept { return monitor_open_; }
    QComboBox* monitor_direction_combo() const noexcept
    {
        return monitor_direction_;
    }
    QPushButton* plugin_show_button() const noexcept { return plugin_show_; }
    /// Where the decoders are, for the "Decoding" block. The block follows
    /// the host's snapshot: a decoder that is added or taken away shows or
    /// goes without the port being selected again. Null for none.
    void set_plugin_backend(PluginBackend* plugins);
    /// The "Decoding" block: the decoders that read the selected port and
    /// the buttons to change or stop them, or "Decode as..." when none does.
    /// Hidden when there is nothing to say.
    QWidget* decoding_block() const noexcept;
    /// The section "Analyse": a switch for each tool that looks at the whole
    /// line. Hidden when there is none, and in Simple mode while none is on.
    Section* analyse_section() const noexcept { return analyse_section_; }
    Section* links_section() const noexcept { return links_section_; }
    Section* record_section() const noexcept { return record_section_; }
    Section* connection_section() const noexcept { return connection_section_; }
    /// What is wrong with the port, or hidden.
    NoteBanner* problem_note() const noexcept { return problem_; }
    /// Reads the counters of all ports, as the timer does once a second.
    void sample();
    void refresh();
    /// Adds the fixture behaviour section (echo, generator) for a mock
    /// fixture in Advanced mode.
    void set_behaviours(FixtureBehaviours* behaviours);

    /// "Change..." beside the COM number of a driver port.
    QPushButton* com_change_button() const noexcept { return com_change_; }
    /// "Release port..." (Advanced), for a driver port a program has open.
    QPushButton* release_button() const noexcept { return release_; }

Q_SIGNALS:
    void troubleshoot_requested();
    void advanced_tools_requested();
    void com_number_requested(vss::endpoint_id id);
    void release_port_requested(vss::endpoint_id id);
    /// The Stop or Start button: `run` is true to start.
    void run_requested(vss::endpoint_id id, bool run);
    /// The Pause or Resume button: `pause` is true to pause.
    void pause_requested(vss::endpoint_id id, bool pause);
    /// "Open <port> in the Monitor", for a port that is a monitor.
    void monitor_requested(vss::endpoint_id id);
    /// "Send...": the pane that sends bytes, for this port.
    void send_requested(vss::endpoint_id id);
    /// "Try now": connect again without waiting for the next try.
    void retry_requested(vss::endpoint_id id);
    /// The number of problems: where the decoders found them.
    void problems_requested(vss::endpoint_id id);
    /// "Decode as..." or "Change..." in the "Decoding" block: choose a
    /// decoder for this port. For "Change...", `instance` is the number of
    /// the decoder it has now, of the plugin `plugin_id`, which the answer
    /// replaces; for "Decode as..." both are empty.
    void decode_requested(vss::endpoint_id id, const QString& plugin_id,
                          quint64 instance);
    /// The switch of a tool in the section "Analyse".
    void tool_switched(vss::endpoint_id id, const QString& plugin_id,
                       const QString& type_id, bool on);
    /// "Open" of a tool: its panel, for this port.
    void tool_open_requested(vss::endpoint_id id, const QString& plugin_id,
                             const QString& panel_id);
    /// An entry that the panel of a plugin has for this port.
    void panel_entry_chosen(vss::endpoint_id id,
                            const vss::gui::panel_menu_entry& entry);
    /// "More": the menu of the port, at a place on the screen.
    void menu_requested(vss::endpoint_id id, const QPoint& global);
    /// A port at the other end of a link.
    void port_requested(vss::endpoint_id id);
    /// "Settings..." of a decoder or a tool that reads this port.
    void decoder_settings_requested(vss::endpoint_id id,
                                    const QString& plugin_id,
                                    const QString& type_id, quint64 instance);
    void error_message(const QString& message);
    /// "Show in Plugins" or the action of the note: `action` is a
    /// `vss::gui::part_action`.
    void plugin_action_requested(const QString& plugin_id, int action);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    /// One line of a section: what it is at the left, its value at the right.
    struct fact
    {
        QWidget* row = nullptr;
        QLabel* caption = nullptr;
        QLabel* value = nullptr;
    };
    /// What one decoder found, and the count it had last.
    struct found_row
    {
        QString plugin_id;
        quint64 instance = 0;
        QString name;
        fact messages;
        fact problems;
        fact last;
        QPushButton* show = nullptr;
        quint64 seen = 0;
        QElapsedTimer since;
    };

    void build();
    static fact add_fact(QBoxLayout* rows, const QString& name,
                         const char* object_name);
    void add_decoder_rows(const support::decoder_in_use& decoder, bool several);
    void update_found();
    void set_lost(bool lost);
    void build_header(QVBoxLayout* layout);
    void build_sections(QVBoxLayout* layout);
    Section* add_section(const char* id, const QString& title, bool open);
    void add_panel_entries(QVBoxLayout* rows, QWidget* parent,
                           const std::vector<panel_menu_entry>& entries);
    void update_plugin_sections();
    void update_analyse(const plugin_snapshot* snapshot);
    void update_record(const plugin_snapshot* snapshot);
    void update_links();
    void update_problem(const port_view& port);
    void update_traffic();
    void update_content();
    void update_connection_rows(const port_view& port);
    /// What the TX count of a fixture is: bytes written to it, and by whom.
    QString fixture_feed_note(const port_view& port) const;
    void update_lines();
    void update_plugin_part();
    void update_monitor_block();
    void update_decoding(const plugin_snapshot* snapshot);
    void set_line(vss::control_line line, bool state);
    QString serial_description() const;

    StudioBackend& backend_;
    vss::endpoint_id selected_ = 0;
    std::optional<port_view> port_;
    bool advanced_ = false;
    bool refreshing_ = false;

    QScrollArea* scroll_ = nullptr;
    QWidget* content_ = nullptr;
    QLabel* empty_ = nullptr;
    QLabel* name_ = nullptr;
    StatusChip* state_ = nullptr;
    QLabel* path_ = nullptr;
    CopyButton* copy_ = nullptr;
    QLabel* traffic_ = nullptr;
    /// The longest delay of the last minute, once data passed.
    QLabel* delay_ = nullptr;
    QPushButton* run_button_ = nullptr;
    QPushButton* pause_button_ = nullptr;
    QPushButton* more_ = nullptr;
    QPushButton* send_button_ = nullptr;
    QPushButton* try_now_ = nullptr;
    QWidget* traffic_line_ = nullptr;
    QWidget* path_row_ = nullptr;
    NoteBanner* problem_ = nullptr;
    QWidget* traffic_box_ = nullptr;
    TrafficStrip* traffic_strip_ = nullptr;
    TrafficHistory history_;
    QTimer* sample_timer_ = nullptr;
    QElapsedTimer since_sample_;
    Section* decoding_section_ = nullptr;
    Section* analyse_section_ = nullptr;
    Section* connection_section_ = nullptr;
    Section* port_section_ = nullptr;
    Section* links_section_ = nullptr;
    Section* lines_section_ = nullptr;
    Section* simulate_section_ = nullptr;
    Section* record_section_ = nullptr;
    /// What the rows of a section show now, to leave them alone while it is
    /// the same.
    QString analyse_signature_;
    QString record_signature_;
    QString links_signature_;
    /// Owns the rows taken out until they are deleted. It has no parent and is
    /// never shown.
    QWidget removed_rows_;
    std::vector<found_row> found_rows_;
    /// The rows of a network client's connection: some while it is up, the
    /// others while it is not.
    fact connected_row_;
    fact up_for_row_;
    fact tries_row_;
    fact reconnects_row_;
    fact error_row_;
    std::array<fact, 3> event_rows_;
    /// A network client that is not connected now.
    bool lost_ = false;
    QPushButton* com_change_ = nullptr;
    QPushButton* release_ = nullptr;
    fact serial_row_;
    Section* program_section_ = nullptr;
    fact program_speed_;
    QLabel* help_text_ = nullptr;
    QLabel* help_link_ = nullptr;
    fact lines_out_;
    fact lines_in_;
    fact lines_none_;
    QWidget* advanced_lines_ = nullptr;
    Switch* dtr_ = nullptr;
    Switch* rts_ = nullptr;
    QPushButton* break_ = nullptr;
    QLabel* advanced_link_ = nullptr;
    FixturePanel* fixture_panel_ = nullptr;
    QVBoxLayout* content_layout_ = nullptr;
    QWidget* monitor_block_ = nullptr;
    QLabel* monitor_text_ = nullptr;
    QPushButton* monitor_open_ = nullptr;
    QComboBox* monitor_direction_ = nullptr;
    QLabel* monitor_direction_hint_ = nullptr;
    vss::link_id monitor_link_ = 0;
    vss::endpoint_id watched_ = 0;
    QHash<vss::endpoint_id, vss::gui::part_description> plugin_parts_;
    QWidget* plugin_block_ = nullptr;
    QLabel* plugin_provided_ = nullptr;
    StatusChip* plugin_chip_ = nullptr;
    QPushButton* plugin_show_ = nullptr;
    NoteBanner* plugin_note_ = nullptr;
    NoteBanner* plugin_bus_note_ = nullptr;
    QLabel* plugin_kept_ = nullptr;
    QString plugin_id_;
    PluginBackend* plugins_ = nullptr;
    QString decoding_signature_;
    vss::gui::part_action plugin_note_action_ = vss::gui::part_action::none;
};

} // namespace vss::gui

#endif // VSS_GUI_PANES_INSPECTOR_PANEL_HPP
