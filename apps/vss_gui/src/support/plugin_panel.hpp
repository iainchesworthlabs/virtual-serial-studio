//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The page of a plugin panel (docs/plugin-api-reference.md, "Panels"; the
// design is section 7.10 of docs/plugins.md). A plugin sends its whole view as
// data; this page draws it with Studio's own widgets and tells the backend what
// the user did. It never changes a value itself: the plugin owns the state and
// sends a new view. Every text is the plugin's and is shown as plain text, and
// the plugin's name is shown beside the panel's title.
//
// A new view changes the widgets in place when it has the same shape as the
// last one, so a half-typed value, the focus and the scroll position stay. A
// view of another shape is drawn again, and the focus goes back to the item
// with the same id.
//

#pragma once

#include "backend/plugin_backend.hpp"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QTableWidget;
class QTimer;
class QBoxLayout;
class QResizeEvent;
class QShowEvent;
class QSpacerItem;
class QVBoxLayout;

namespace vss::gui
{
class NoteBanner;
}

namespace vss::gui::support
{

class AnalysisStrip;

class PluginPanel final : public QWidget
{
    Q_OBJECT

public:
    /// Chooses a file or a folder and returns its path; empty when the person
    /// chose none. The default opens the native dialog.
    using path_picker =
        std::function<QString(const QString& title, plugin_path_kind kind,
                              plugin_path_access access, const QString& start)>;
    /// Asks the person to confirm an action. `text` is the plugin's own;
    /// `action` is the button's label. True means go on.
    using confirmer = std::function<bool(const QString& text,
                                         const QString& action, bool danger)>;
    /// Asks the one question of an action. Nothing when the person cancels.
    using asker = std::function<std::optional<QString>(
        const plugin_panel_ask& question, const QString& action)>;

    PluginPanel(PluginBackend& backend, QString plugin_id, QString panel_id,
                QWidget* parent = nullptr);
    ~PluginPanel() override;

    const QString& plugin_id() const noexcept { return plugin_id_; }
    const QString& panel_id() const noexcept { return panel_id_; }
    /// The panel's title as the dock shows it: plain text.
    QString title() const { return title_text_; }
    /// The name of the plugin, as plain text.
    QString plugin_name() const { return plugin_name_; }
    /// The plugin is in the snapshot, declares the panel and can run.
    bool usable() const noexcept { return usable_; }
    /// What the last view said the plugin is doing.
    plugin_panel_activity activity() const noexcept { return activity_; }

    void set_path_picker(path_picker picker) { picker_ = std::move(picker); }
    void set_confirmer(confirmer confirm) { confirm_ = std::move(confirm); }
    void set_asker(asker ask) { asker_ = std::move(ask); }

    /// Reads the view again and, when it changed, draws it.
    void refresh();
    /// Reads the names of the ports and links again, for the controls that
    /// name a place.
    void refresh_places();

    /// For the panel of a tool that looks at a port or a link (Bus health):
    /// shows that one. False when the panel has no such switch or the place is
    /// not in the setup.
    bool show_tool_place(const QString& place);
    /// The line with the port or link and the switch, or null.
    AnalysisStrip* tool_strip() const noexcept { return strip_; }

    /// Sends every change that waits for its pause now (a text or a number
    /// that is being typed).
    void send_pending();

    // -- for tests
    /// The widget that holds the value of a control, or the list's table.
    QWidget* control(const QString& id) const;
    QPushButton* browse_button(const QString& id) const;
    QPushButton* action_button(const QString& id) const;
    QTableWidget* list_table(const QString& id) const;
    QLabel* list_empty(const QString& id) const;
    QLabel* note_label(const QString& id) const;
    QLabel* status_label() const noexcept { return status_; }
    QProgressBar* progress_bar() const noexcept { return progress_; }
    QLabel* heading_label() const noexcept { return heading_; }
    QLabel* plugin_label() const noexcept { return from_; }
    NoteBanner* notice() const noexcept { return notice_; }
    QPushButton* configure_button() const noexcept { return configure_; }
    /// True when the groups stand side by side, as columns.
    bool in_columns() const noexcept { return in_columns_; }
    /// The group headings in the order they are drawn.
    QStringList group_headings() const;
    /// How many times the widgets were drawn again, not changed in place.
    int rebuilds() const noexcept { return rebuilds_; }
    /// How many views were taken in all.
    int views_taken() const noexcept { return views_taken_; }

protected:
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

Q_SIGNALS:
    /// The note of a plugin that is not running, or the Configure button,
    /// asked for the Plugins page, on this plugin.
    void plugins_requested(const QString& plugin_id);
    /// "Settings..." of the tool that this panel switches.
    void tool_settings_requested(const QString& plugin_id,
                                 const QString& type_id, const QString& place,
                                 quint64 instance);

private:
    struct item
    {
        enum class kind
        {
            control,
            list,
            note,
            action
        };
        kind what = kind::control;
        QString id;
        plugin_setting_type type = plugin_setting_type::text;
        QWidget* box = nullptr;
        QWidget* editor = nullptr;
        QLabel* label = nullptr;
        QLabel* help = nullptr;
        QLabel* empty = nullptr;
        QPushButton* browse = nullptr;
        QTimer* timer = nullptr;
        /// The list an action works on the selected row of.
        QString row_list;
        /// What a list shows now, to tell whether a new view changes it.
        std::vector<plugin_panel_row> rows_shown;
        std::vector<plugin_panel_column> columns_shown;
    };

    void build_frame();
    /// Makes the switch of a tool the first time its plugin is seen, and
    /// brings it up to date.
    void update_strip(const plugin_snapshot& snapshot,
                      const plugin_view* plugin,
                      const plugin_panel_decl* panel);
    void take_view(const plugin_snapshot& snapshot);
    void draw();
    void update_in_place();
    void update_availability();
    /// Puts the groups side by side when the page is wide enough for each
    /// to have a column, and one under another when it is not.
    void arrange_groups(bool force = false);
    QStringList shape_of(const plugin_panel_view& view) const;
    static QString item_key_of(const QWidget* widget);
    QWidget* make_control(const plugin_panel_control& control, item& made);
    /// The line and the Browse button of a `path` control. The row goes into
    /// `layout`; the line is returned as the editor.
    QLineEdit* make_path_editor(QWidget* box, QVBoxLayout* layout,
                                const QString& id, const QString& mark,
                                item& made);
    /// A field the person leaves sends its value if the pause timer has not.
    void leave_field(const QString& id);
    QWidget* make_list(const plugin_panel_list& list, item& made);
    QWidget* make_note(const plugin_panel_note& note, item& made);
    /// The card of a finding, beside the lists: the conclusion, the reasons
    /// and, at its end, the status of the panel.
    QFrame* make_finding(const plugin_panel_note& note, item& made);
    /// The page of a tool begins with its switch, without the line that says
    /// what the panel is for.
    void set_tool_layout(bool tool);
    QWidget* make_action(const plugin_panel_action& action, item& made);
    void update_control(item& each, const plugin_panel_control& control);
    void update_list(item& each, const plugin_panel_list& list);
    void update_note(item& each, const plugin_panel_note& note);
    void update_action(item& each, const plugin_panel_action& action);
    void update_row_actions();
    QStringList names_for(plugin_place_kind kind) const;
    void send(plugin_panel_event_kind kind, const QString& id,
              const QJsonValue& value = QJsonValue(QJsonValue::Undefined),
              const QString& row = {});
    void send_control(const QString& id);
    void change_later(const QString& id);
    void press(const plugin_panel_action& action);
    QString selected_row(const QString& list_id) const;
    QString pick_path(const QString& title, plugin_path_kind kind,
                      plugin_path_access access, const QString& start) const;
    const plugin_panel_control* control_of(const QString& id) const;
    const plugin_panel_action* action_of(const QString& id) const;
    static QString key(item::kind what, const QString& id);

    PluginBackend& backend_;
    QString plugin_id_;
    QString panel_id_;
    QString title_text_;
    QString plugin_name_;
    QString description_;
    plugin_panel_view view_;
    bool has_view_ = false;
    /// What is wrong with the last view, when Studio could not take it.
    QString refused_;
    bool usable_ = false;
    bool present_ = false;
    plugin_state state_ = plugin_state::off;
    plugin_panel_activity activity_ = plugin_panel_activity::idle;
    QStringList shape_;
    QHash<QString, item> items_;
    QStringList headings_;
    int rebuilds_ = 0;
    int views_taken_ = 0;
    bool applying_ = false;
    /// A view came while the page was hidden: it is drawn when it is shown,
    /// so a tab that nobody has opened costs nothing.
    bool stale_ = false;

    AnalysisStrip* strip_ = nullptr;
    /// The entry of a port's menu that tells the plugin which port or link
    /// its panel shows.
    QString place_action_;
    QString told_place_;
    QLabel* heading_ = nullptr;
    QLabel* from_ = nullptr;
    QLabel* about_ = nullptr;
    NoteBanner* notice_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QWidget* content_ = nullptr;
    QBoxLayout* content_layout_ = nullptr;
    /// The card of a finding, the line in it for the status, and the layout
    /// of the card and the lists beside it. Null without a finding.
    QFrame* card_ = nullptr;
    QLabel* card_status_ = nullptr;
    QBoxLayout* lead_ = nullptr;
    QHBoxLayout* head_ = nullptr;
    QHBoxLayout* foot_ = nullptr;
    bool tool_layout_ = false;
    /// What `arrange_groups` changes: each group with the columns it
    /// needs, its share of the width, and the space at its end, and the space
    /// after the last group.
    struct group_slot
    {
        QWidget* box = nullptr;
        QSpacerItem* end = nullptr;
        int weight = 1;
        int share = 1;
    };
    std::vector<group_slot> groups_;
    QSpacerItem* content_end_ = nullptr;
    bool in_columns_ = false;
    QPushButton* configure_ = nullptr;
    QLabel* status_ = nullptr;
    QProgressBar* progress_ = nullptr;

    path_picker picker_;
    confirmer confirm_;
    asker asker_;
};

} // namespace vss::gui::support
