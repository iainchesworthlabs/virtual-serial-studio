//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The page of a plugin panel (docs/plugin-api-reference.md, "Panels"): what a
// view draws, what the person's changes send, and that a new view changes the
// widgets in place. The fake plugin backend records every event.
//

#include "qt_wait.hpp"
#include "test_framework.hpp"

#include "backend/fake_plugin_backend.hpp"
#include "support/plugin_panel.hpp"
#include "theme/theme.hpp"
#include "widgets/notes.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QJsonArray>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>

using namespace vss::gui;
using namespace vss::gui::support;

namespace
{

// NOLINTNEXTLINE(bugprone-throwing-static-initialization,cert-err58-cpp)
const QString kPlugin = QStringLiteral("com.virtualserialstudio.recorder");
// NOLINTNEXTLINE(bugprone-throwing-static-initialization,cert-err58-cpp)
const QString kPanel = QStringLiteral("recorder");

struct Rig
{
    FakePluginBackend backend;
    PluginPanel* panel = nullptr;

    explicit Rig(plugin_panel_view view = fake_recorder_view())
    {
        backend.set_plugins({fake_recorder_plugin()});
        backend.set_place_names({QStringLiteral("COM20"),
                                 QStringLiteral("COM21"),
                                 QStringLiteral("COM22")});
        backend.set_panel_view(kPlugin, kPanel, std::move(view));
        backend.flush();
        panel = new PluginPanel(backend, kPlugin, kPanel);
        panel->resize(520, 700);
        panel->show();
        QApplication::processEvents();
    }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;
    ~Rig() { delete panel; }

    void next(plugin_panel_view view)
    {
        backend.set_panel_view(kPlugin, kPanel, std::move(view));
        backend.flush();
        QApplication::processEvents();
    }
    std::vector<fake_panel_request> events() const
    {
        return backend.panel_events();
    }
};

} // namespace

TEST_CASE("plugin panel: draws the view, groups in order, the plugin named")
{
    Rig rig;
    PluginPanel& panel = *rig.panel;
    REQUIRE(panel.usable());
    REQUIRE_EQ(panel.heading_label()->text(), QStringLiteral("Recorder"));
    REQUIRE(panel.plugin_label()->text().contains(
        QStringLiteral("Diagnostics and replay")));
    // Items with no group come first; each group follows in the order of its
    // first item.
    REQUIRE_EQ(panel.group_headings(), (QStringList{QStringLiteral("Record"),
                                                    QStringLiteral("Files")}));
    REQUIRE(panel.control(QStringLiteral("name")) != nullptr);
    REQUIRE(panel.list_table(QStringLiteral("recordings")) != nullptr);
    REQUIRE_EQ(panel.list_table(QStringLiteral("recordings"))->rowCount(), 2);
    REQUIRE_EQ(panel.note_label(QStringLiteral("hint"))->text(),
               QStringLiteral("line one\nline two"));
    REQUIRE(panel.status_label()->isVisible());
    REQUIRE_EQ(panel.status_label()->text(),
               QStringLiteral("Ready to record."));
    REQUIRE(!panel.progress_bar()->isVisible());
    // Nothing is sent by drawing.
    REQUIRE(rig.events().empty());
}

TEST_CASE("plugin panel: an update that Studio could not show is said, until "
          "one arrives that it can")
{
    Rig rig;
    PluginPanel& panel = *rig.panel;
    REQUIRE(!panel.notice()->isVisibleTo(&panel));
    rig.backend.refuse_panel_view(
        kPlugin, kPanel, QStringLiteral("lists[0].group: must not be empty"));
    rig.backend.flush();
    QApplication::processEvents();
    REQUIRE(panel.notice()->isVisibleTo(&panel));
    REQUIRE(panel.notice()->text().contains(
        QStringLiteral("could not show the last update")));
    REQUIRE(panel.notice()->text().contains(
        QStringLiteral("lists[0].group: must not be empty")));
    // The view before it stands.
    REQUIRE_EQ(panel.status_label()->text(),
               QStringLiteral("Ready to record."));

    plugin_panel_view next;
    next.status = QStringLiteral("Recording.");
    rig.next(next);
    REQUIRE(!panel.notice()->isVisibleTo(&panel));
    REQUIRE_EQ(panel.status_label()->text(), QStringLiteral("Recording."));
}

TEST_CASE(
    "plugin panel: every widget has an accessible name and a 24 px target")
{
    Rig rig;
    for (const QString& id : {QStringLiteral("name"), QStringLiteral("keep"),
                              QStringLiteral("limit"), QStringLiteral("mode"),
                              QStringLiteral("ports"), QStringLiteral("folder"),
                              QStringLiteral("recordings")})
    {
        QWidget* widget = rig.panel->control(id);
        REQUIRE(widget != nullptr);
        REQUIRE(!widget->accessibleName().isEmpty());
        REQUIRE(widget->minimumHeight() >= 24);
    }
    for (const QString& id :
         {QStringLiteral("record"), QStringLiteral("play"),
          QStringLiteral("delete"), QStringLiteral("rename"),
          QStringLiteral("export")})
    {
        QPushButton* button = rig.panel->action_button(id);
        REQUIRE(button != nullptr);
        REQUIRE(!button->accessibleName().isEmpty());
        REQUIRE(button->minimumHeight() >= 24);
    }
    REQUIRE(!rig.panel->browse_button(QStringLiteral("folder"))
                 ->accessibleName()
                 .isEmpty());
}

TEST_CASE("plugin panel: a hostile text is shown as plain text")
{
    plugin_panel_view view = fake_recorder_view();
    view.status = QStringLiteral("<b>bold</b>\u202e\u0007 done");
    view.controls.front().label = QStringLiteral("<i>Name</i>\u202e");
    Rig rig(view);
    const QString status = rig.panel->status_label()->text();
    REQUIRE(!status.contains(QChar(0x202e)));
    REQUIRE(!status.contains(QChar(0x0007)));
    REQUIRE(status.contains(QStringLiteral("<b>bold</b>")));
    REQUIRE_EQ(rig.panel->status_label()->textFormat(), Qt::PlainText);
}

TEST_CASE("plugin panel: a changed control sends a change event")
{
    Rig rig;
    PluginPanel& panel = *rig.panel;

    auto* keep =
        qobject_cast<QCheckBox*>(panel.control(QStringLiteral("keep")));
    REQUIRE(keep != nullptr);
    keep->click();
    auto events = rig.events();
    REQUIRE_EQ(events.size(), std::size_t{1});
    REQUIRE(events[0].event == plugin_panel_event_kind::change);
    REQUIRE_EQ(events[0].id, QStringLiteral("keep"));
    REQUIRE(events[0].value.isBool());
    REQUIRE(events[0].value.toBool());

    auto* mode =
        qobject_cast<QComboBox*>(panel.control(QStringLiteral("mode")));
    REQUIRE(mode != nullptr);
    mode->setCurrentIndex(1);
    Q_EMIT mode->activated(1);
    events = rig.events();
    REQUIRE_EQ(events.size(), std::size_t{2});
    REQUIRE_EQ(events[1].value.toString(), QStringLiteral("bin"));

    // A text is sent after a pause, as one event, however many keys it took.
    auto* name =
        qobject_cast<QLineEdit*>(panel.control(QStringLiteral("name")));
    REQUIRE(name != nullptr);
    for (const QString& typed :
         {QStringLiteral("B"), QStringLiteral("Be"), QStringLiteral("Ben"),
          QStringLiteral("Bench 2")})
    {
        name->setText(typed);
        Q_EMIT name->textEdited(typed);
    }
    REQUIRE_EQ(rig.events().size(), std::size_t{2});
    panel.send_pending();
    events = rig.events();
    REQUIRE_EQ(events.size(), std::size_t{3});
    REQUIRE_EQ(events[2].id, QStringLiteral("name"));
    REQUIRE_EQ(events[2].value.toString(), QStringLiteral("Bench 2"));

    // A number is the same, and an integer goes as a whole number.
    auto* limit =
        qobject_cast<QDoubleSpinBox*>(panel.control(QStringLiteral("limit")));
    REQUIRE(limit != nullptr);
    limit->setValue(30);
    panel.send_pending();
    events = rig.events();
    REQUIRE_EQ(events.size(), std::size_t{4});
    REQUIRE_EQ(events[3].id, QStringLiteral("limit"));
    REQUIRE_EQ(events[3].value.toInteger(), qint64{30});
}

TEST_CASE("plugin panel: the pause ends by itself")
{
    Rig rig;
    auto* name =
        qobject_cast<QLineEdit*>(rig.panel->control(QStringLiteral("name")));
    name->setText(QStringLiteral("Late"));
    Q_EMIT name->textEdited(QStringLiteral("Late"));
    REQUIRE(vss_test::wait_until([&rig] { return !rig.events().empty(); }));
    REQUIRE_EQ(rig.events().size(), std::size_t{1});
}

TEST_CASE("plugin panel: places are a checkable list of the setup's names")
{
    Rig rig;
    auto* ports =
        qobject_cast<QListWidget*>(rig.panel->control(QStringLiteral("ports")));
    REQUIRE(ports != nullptr);
    REQUIRE_EQ(ports->count(), 3);
    REQUIRE_EQ(ports->item(1)->checkState(), Qt::Checked);
    ports->item(2)->setCheckState(Qt::Checked);
    const auto events = rig.events();
    REQUIRE_EQ(events.size(), std::size_t{1});
    REQUIRE(events[0].value.isArray());
    const QJsonArray sent = events[0].value.toArray();
    REQUIRE_EQ(sent.size(), 2);
    REQUIRE_EQ(sent.at(0).toString(), QStringLiteral("COM21"));
    REQUIRE_EQ(sent.at(1).toString(), QStringLiteral("COM22"));
}

TEST_CASE("plugin panel: a path is a line and a Browse button")
{
    Rig rig;
    QString asked_title;
    plugin_path_kind asked_kind = plugin_path_kind::file;
    plugin_path_access asked_access = plugin_path_access::read;
    rig.panel->set_path_picker(
        [&](const QString& title, plugin_path_kind kind,
            plugin_path_access access, const QString& start)
        {
            asked_title = title;
            asked_kind = kind;
            asked_access = access;
            REQUIRE_EQ(start, QStringLiteral("C:/Rec"));
            return QStringLiteral("D:/Elsewhere");
        });
    rig.panel->browse_button(QStringLiteral("folder"))->click();
    REQUIRE_EQ(asked_title, QStringLiteral("Folder"));
    REQUIRE(asked_kind == plugin_path_kind::directory);
    REQUIRE(asked_access == plugin_path_access::write);
    const auto events = rig.events();
    REQUIRE_EQ(events.size(), std::size_t{1});
    REQUIRE_EQ(events[0].id, QStringLiteral("folder"));
    REQUIRE_EQ(events[0].value.toString(), QStringLiteral("D:/Elsewhere"));

    // A picker that chooses nothing sends nothing.
    rig.backend.clear_panel_requests();
    rig.panel->set_path_picker(
        [](const QString&, plugin_path_kind, plugin_path_access, const QString&)
        { return QString(); });
    rig.panel->browse_button(QStringLiteral("folder"))->click();
    REQUIRE(rig.events().empty());
}

TEST_CASE("plugin panel: a list sends the row chosen and row actions follow it")
{
    Rig rig;
    PluginPanel& panel = *rig.panel;
    QPushButton* play = panel.action_button(QStringLiteral("play"));
    QPushButton* record = panel.action_button(QStringLiteral("record"));
    // An action that works on a row is off while no row is chosen.
    REQUIRE(!play->isEnabled());
    REQUIRE(record->isEnabled());

    QTableWidget* table = panel.list_table(QStringLiteral("recordings"));
    REQUIRE(table != nullptr);
    table->selectRow(1);
    auto events = rig.events();
    REQUIRE_EQ(events.size(), std::size_t{1});
    REQUIRE(events[0].event == plugin_panel_event_kind::select);
    REQUIRE_EQ(events[0].id, QStringLiteral("recordings"));
    REQUIRE_EQ(events[0].row, QStringLiteral("r2"));
    REQUIRE(play->isEnabled());

    play->click();
    events = rig.events();
    REQUIRE_EQ(events.size(), std::size_t{2});
    REQUIRE(events[1].event == plugin_panel_event_kind::action);
    REQUIRE_EQ(events[1].id, QStringLiteral("play"));
    REQUIRE_EQ(events[1].row, QStringLiteral("r2"));
    REQUIRE(!events[1].value.isDouble());

    record->click();
    events = rig.events();
    REQUIRE_EQ(events.size(), std::size_t{3});
    REQUIRE(events[2].row.isEmpty());
}

TEST_CASE("plugin panel: a confirm that is refused sends nothing")
{
    Rig rig;
    PluginPanel& panel = *rig.panel;
    panel.list_table(QStringLiteral("recordings"))->selectRow(0);
    rig.backend.clear_panel_requests();

    QString text;
    bool danger = false;
    bool answer = false;
    panel.set_confirmer(
        [&](const QString& words, const QString& action, bool is_danger)
        {
            text = words;
            danger = is_danger;
            REQUIRE_EQ(action, QStringLiteral("Delete"));
            return answer;
        });
    panel.action_button(QStringLiteral("delete"))->click();
    REQUIRE_EQ(text, QStringLiteral("Delete this recording for good?"));
    REQUIRE(danger);
    REQUIRE(rig.events().empty());

    answer = true;
    panel.action_button(QStringLiteral("delete"))->click();
    REQUIRE_EQ(rig.events().size(), std::size_t{1});
    REQUIRE_EQ(rig.events()[0].row, QStringLiteral("r1"));
}

TEST_CASE("plugin panel: an action that asks sends the answer as its value")
{
    Rig rig;
    PluginPanel& panel = *rig.panel;
    panel.list_table(QStringLiteral("recordings"))->selectRow(0);
    rig.backend.clear_panel_requests();

    std::optional<QString> reply;
    plugin_panel_ask seen;
    panel.set_asker(
        [&](const plugin_panel_ask& question, const QString&)
        {
            seen = question;
            return reply;
        });
    // Cancelling the question sends nothing.
    panel.action_button(QStringLiteral("rename"))->click();
    REQUIRE_EQ(seen.label, QStringLiteral("New name"));
    REQUIRE_EQ(seen.value, QStringLiteral("first"));
    REQUIRE(rig.events().empty());

    reply = QStringLiteral("renamed");
    panel.action_button(QStringLiteral("rename"))->click();
    REQUIRE_EQ(rig.events().size(), std::size_t{1});
    REQUIRE_EQ(rig.events()[0].value.toString(), QStringLiteral("renamed"));
    REQUIRE_EQ(rig.events()[0].row, QStringLiteral("r1"));

    // A path question asks for a path.
    panel.action_button(QStringLiteral("export"))->click();
    REQUIRE(seen.type == plugin_setting_type::path);
    REQUIRE(seen.path_access == plugin_path_access::write);
}

TEST_CASE("plugin panel: a new view of the same shape changes widgets in place")
{
    Rig rig;
    PluginPanel& panel = *rig.panel;
    REQUIRE_EQ(panel.rebuilds(), 1);
    QWidget* name = panel.control(QStringLiteral("name"));
    QTableWidget* table = panel.list_table(QStringLiteral("recordings"));
    REQUIRE(table != nullptr);

    plugin_panel_view next = fake_recorder_view();
    next.status = QStringLiteral("Recording");
    next.activity = plugin_panel_activity::recording;
    next.has_progress = true;
    next.progress = 0.5;
    next.lists[0].rows.push_back(
        {QStringLiteral("r3"),
         {QStringLiteral("third"), QStringLiteral("3 KB")}});
    next.lists[0].selected = QStringLiteral("r3");
    next.actions[0].enabled = false;
    next.controls[1].on = true;
    rig.next(next);

    // The same widgets, not new ones.
    REQUIRE_EQ(panel.rebuilds(), 1);
    REQUIRE(panel.control(QStringLiteral("name")) == name);
    REQUIRE(panel.list_table(QStringLiteral("recordings")) == table);
    REQUIRE_EQ(table->rowCount(), 3);
    REQUIRE_EQ(panel.status_label()->text(), QStringLiteral("Recording"));
    REQUIRE(panel.progress_bar()->isVisible());
    REQUIRE_EQ(panel.progress_bar()->value(), 500);
    REQUIRE(panel.activity() == plugin_panel_activity::recording);
    REQUIRE(!panel.action_button(QStringLiteral("record"))->isEnabled());
    REQUIRE(qobject_cast<QCheckBox*>(panel.control(QStringLiteral("keep")))
                ->isChecked());
    // The plugin chose the row; that is not the person's doing, so no event.
    REQUIRE(panel.action_button(QStringLiteral("play"))->isEnabled());
    REQUIRE(rig.events().empty());
}

TEST_CASE("plugin panel: the columns of a list fit what they hold")
{
    plugin_panel_view view = fake_recorder_view();
    const QString name = QStringLiteral("recording-2026-12-17-103045");
    view.lists[0].rows[0].cells[0] = name;
    Rig rig(view);
    QTableWidget* table = rig.panel->list_table(QStringLiteral("recordings"));
    REQUIRE(table != nullptr);
    REQUIRE(table->columnCount() > 1);
    REQUIRE(table->columnWidth(0) >= table->fontMetrics().horizontalAdvance(name));
}

TEST_CASE("plugin panel: a column grows with its values, and keeps the width "
          "that a person gave it")
{
    plugin_panel_view view = fake_recorder_view();
    Rig rig(view);
    const auto* table = rig.panel->list_table(QStringLiteral("recordings"));
    REQUIRE(table != nullptr);
    const int before = table->columnWidth(0);

    // A longer value makes the column wider, a short one leaves it.
    view.lists.front().rows.front().cells.front() =
        QStringLiteral("a much longer name than before");
    rig.next(view);
    const int wide = table->columnWidth(0);
    REQUIRE(wide > before);
    view.lists.front().rows.front().cells.front() = QStringLiteral("a");
    rig.next(view);
    REQUIRE_EQ(table->columnWidth(0), wide);

    table->horizontalHeader()->resizeSection(0, 60);
    view.lists.front().rows.front().cells.front() =
        QStringLiteral("a much longer name than before, and longer");
    rig.next(view);
    REQUIRE_EQ(table->columnWidth(0), 60);
}

TEST_CASE("plugin panel: a half-typed value survives a new view")
{
    Rig rig;
    PluginPanel& panel = *rig.panel;
    auto* name =
        qobject_cast<QLineEdit*>(panel.control(QStringLiteral("name")));
    name->setFocus();
    name->setText(QStringLiteral("Bench and mo"));
    Q_EMIT name->textEdited(QStringLiteral("Bench and mo"));

    plugin_panel_view next = fake_recorder_view();
    next.status = QStringLiteral("Still ready");
    rig.next(next);
    REQUIRE_EQ(panel.rebuilds(), 1);
    REQUIRE(panel.control(QStringLiteral("name")) == name);
    REQUIRE_EQ(name->text(), QStringLiteral("Bench and mo"));

    // Once it has been sent, the plugin's value is the one shown.
    panel.send_pending();
    next.controls[0].text = QStringLiteral("Bench and more");
    rig.next(next);
    REQUIRE_EQ(name->text(), QStringLiteral("Bench and more"));
}

TEST_CASE("plugin panel: a view of another shape is drawn again")
{
    Rig rig;
    PluginPanel& panel = *rig.panel;
    auto* name =
        qobject_cast<QLineEdit*>(panel.control(QStringLiteral("name")));
    name->setFocus();
    QApplication::processEvents();

    plugin_panel_view next = fake_recorder_view();
    next.controls.erase(next.controls.begin() + 1);
    next.controls[0].text = QStringLiteral("Other");
    rig.next(next);
    REQUIRE_EQ(panel.rebuilds(), 2);
    REQUIRE(panel.control(QStringLiteral("keep")) == nullptr);
    auto* again =
        qobject_cast<QLineEdit*>(panel.control(QStringLiteral("name")));
    REQUIRE(again != nullptr);
    REQUIRE_EQ(again->text(), QStringLiteral("Other"));
}

TEST_CASE("plugin panel: a plugin that is not running turns the panel off")
{
    Rig rig;
    rig.backend.change(kPlugin, [](plugin_view& plugin)
                       { plugin.state = plugin_state::stopped; });
    rig.backend.flush();
    QApplication::processEvents();
    REQUIRE(!rig.panel->usable());
    REQUIRE(rig.panel->notice()->isVisibleTo(rig.panel));
    REQUIRE(rig.panel->notice()->text().contains(
        QStringLiteral("Diagnostics and replay")));
    // The note has the way to the Plugins page.
    QString asked;
    QObject::connect(rig.panel, &PluginPanel::plugins_requested, rig.panel,
                     [&asked](const QString& id) { asked = id; });
    REQUIRE(rig.panel->notice()->action_button() != nullptr);
    rig.panel->notice()->action_button()->click();
    REQUIRE_EQ(asked, kPlugin);
    REQUIRE(!rig.panel->action_button(QStringLiteral("record"))->isEnabled() ||
            !rig.panel->action_button(QStringLiteral("record"))
                 ->isEnabledTo(rig.panel));
}

TEST_CASE("plugin panel: no view yet says it is waiting")
{
    FakePluginBackend backend;
    backend.set_plugins({fake_recorder_plugin()});
    backend.flush();
    PluginPanel panel(backend, kPlugin, kPanel);
    panel.show();
    REQUIRE(panel.usable());
    REQUIRE(panel.notice()->isVisibleTo(&panel));
    REQUIRE(panel.notice()->text().contains(
        QStringLiteral("Diagnostics and replay")));
}

TEST_CASE("plugin panel: the title is not repeated under the tab, and "
          "Configure opens the plugin's page")
{
    Rig rig;
    PluginPanel& panel = *rig.panel;
    // The dock's title bar names the panel; the page does not say it again.
    REQUIRE(!panel.heading_label()->isVisibleTo(&panel));
    REQUIRE(panel.plugin_label()->isVisibleTo(&panel));
    QPushButton* configure = panel.configure_button();
    REQUIRE(configure != nullptr);
    REQUIRE(configure->isVisibleTo(&panel));
    REQUIRE(configure->isEnabled());
    REQUIRE(configure->accessibleName().contains(
        QStringLiteral("Diagnostics and replay")));
    QString asked;
    QObject::connect(&panel, &PluginPanel::plugins_requested, &panel,
                     [&asked](const QString& id) { asked = id; });
    configure->click();
    REQUIRE_EQ(asked, kPlugin);
    // Pressing it sends nothing to the plugin.
    REQUIRE(rig.events().empty());
}

TEST_CASE("plugin panel: the groups stand side by side in a wide, short tab "
          "and one under another in a narrow one")
{
    Rig rig;
    PluginPanel& panel = *rig.panel;
    // 520 pixels is not enough for a column each.
    REQUIRE(!panel.in_columns());

    // A bottom pane: wide and short.
    panel.resize(1400, 260);
    QApplication::processEvents();
    REQUIRE(panel.in_columns());
    const QWidget* name = panel.control(QStringLiteral("name"));
    QTableWidget* table = panel.list_table(QStringLiteral("recordings"));
    REQUIRE(name != nullptr);
    REQUIRE(table != nullptr);
    // The list's group is a column to the right of the first one, at the top.
    const QPoint name_at = name->mapTo(&panel, QPoint(0, 0));
    const QPoint table_at = table->mapTo(&panel, QPoint(0, 0));
    REQUIRE(table_at.x() > name_at.x());
    REQUIRE(table_at.y() < 200);

    // A new view of another shape keeps the arrangement.
    plugin_panel_view next = fake_recorder_view();
    next.controls.erase(next.controls.begin() + 1);
    rig.next(next);
    REQUIRE(panel.in_columns());

    // Narrow again: one under another.
    panel.resize(520, 700);
    QApplication::processEvents();
    REQUIRE(!panel.in_columns());
}

TEST_CASE("plugin panel: a table is as high as its rows need, its headings "
          "stand at the left and a list named like its group is not named "
          "twice")
{
    // A table that changes its height moves what is around it a pass later.
    const auto settle = []
    {
        for (int pass = 0; pass < 5; ++pass)
            QApplication::processEvents();
    };
    plugin_panel_view view;
    const auto list_of = [](const QString& id, const QString& label, int rows)
    {
        plugin_panel_list list;
        list.id = id;
        list.label = label;
        list.group = QStringLiteral("Devices");
        list.columns = {{QStringLiteral("a"), QStringLiteral("Device")},
                        {QStringLiteral("b"), QStringLiteral("Requests")}};
        for (int row = 0; row < rows; ++row)
            list.rows.push_back(
                {QString::number(row),
                 {QString::number(row), QStringLiteral("24")}});
        return list;
    };
    view.lists = {
        list_of(QStringLiteral("short"), QStringLiteral("Devices"), 2),
        list_of(QStringLiteral("long"), QStringLiteral("Messages"), 40)};
    Rig rig(view);
    rig.panel->resize(520, 1000);
    settle();
    const auto rows_seen = [](const QTableWidget* table)
    { return table->viewport()->height() / table->rowHeight(0); };
    QTableWidget* few = rig.panel->list_table(QStringLiteral("short"));
    QTableWidget* many = rig.panel->list_table(QStringLiteral("long"));
    REQUIRE(few != nullptr);
    REQUIRE(many != nullptr);
    REQUIRE_EQ(rows_seen(few), 2);
    REQUIRE(rows_seen(many) >= 12);
    REQUIRE(rows_seen(many) < 40);
    REQUIRE((few->horizontalHeader()->defaultAlignment() & Qt::AlignLeft) != 0);

    const auto label_of = [](const QTableWidget* table)
    { return table->parentWidget()->findChild<QLabel*>(); };
    REQUIRE(!label_of(few)->isVisible());
    REQUIRE(label_of(many)->isVisible());

    // Rows that come later get their room too.
    view.lists[0] =
        list_of(QStringLiteral("short"), QStringLiteral("Devices"), 5);
    rig.next(view);
    settle();
    few = rig.panel->list_table(QStringLiteral("short"));
    REQUIRE(few != nullptr);
    REQUIRE_EQ(rows_seen(few), 5);

    // A tall panel with a column for each group gives its height to the list
    // that has more to show, and keeps the list at the top.
    view.lists[1].group = QStringLiteral("Traffic");
    rig.next(view);
    rig.panel->resize(1400, 900);
    settle();
    REQUIRE(rig.panel->in_columns());
    many = rig.panel->list_table(QStringLiteral("long"));
    REQUIRE(many != nullptr);
    REQUIRE(rows_seen(many) > 20);
    REQUIRE(many->mapTo(rig.panel, QPoint(0, 0)).y() < 200);
}

TEST_CASE("plugin panel: a finding is a card beside the lists, and the row to "
          "look at is marked")
{
    plugin_panel_view view;
    view.status = QStringLiteral("Measured for 5 min");
    plugin_panel_note finding;
    finding.id = QStringLiteral("finding");
    finding.label = QStringLiteral("Device 33 is the one to look at");
    finding.text = QStringLiteral("It missed 83 requests.\nThe others answer.");
    finding.finding = true;
    view.notes.push_back(finding);
    plugin_panel_list devices;
    devices.id = QStringLiteral("devices");
    devices.label = QStringLiteral("Devices");
    devices.columns = {
        {QStringLiteral("device"), QStringLiteral("Device")},
        {QStringLiteral("missed"), QStringLiteral("Missed"), true}};
    devices.rows = {
        {QStringLiteral("33"),
         {QStringLiteral("33"), QStringLiteral("83")},
         true},
        {QStringLiteral("8"), {QStringLiteral("8"), QStringLiteral("0")}}};
    view.lists.push_back(devices);
    Rig rig(view);
    rig.panel->resize(900, 400);
    QApplication::processEvents();

    auto* card = rig.panel->findChild<QWidget*>(QStringLiteral("panelFinding"));
    REQUIRE(card != nullptr);
    REQUIRE(card->isVisible());
    QStringList words;
    for (const QLabel* each : card->findChildren<QLabel*>())
        words << each->text();
    REQUIRE(words.contains(finding.label));
    REQUIRE(words.contains(QStringLiteral("It missed 83 requests.")));
    REQUIRE(words.contains(QStringLiteral("The others answer.")));
    REQUIRE(words.contains(view.status));

    QTableWidget* table = rig.panel->list_table(QStringLiteral("devices"));
    REQUIRE(table != nullptr);
    REQUIRE(table->mapTo(rig.panel, QPoint()).x() >
            card->mapTo(rig.panel, QPoint(card->width(), 0)).x());
    // The ground of the row follows the theme.
    const auto ground_of = [table](int row)
    {
        const QImage image = table->viewport()->grab().toImage();
        const QRect cell = table->visualItemRect(table->item(row, 0));
        return image.pixelColor((QPointF(cell.left() + 3, cell.center().y()) *
                                 image.devicePixelRatio())
                                    .toPoint());
    };
    Theme& theme = Theme::instance();
    const theme_mode before = theme.mode();
    for (const theme_mode mode : {theme_mode::light, theme_mode::dark})
    {
        theme.set_mode(mode);
        QApplication::processEvents();
        REQUIRE_EQ(ground_of(0).name(),
                   theme.colour(colour_role::amberSoft).name());
        REQUIRE(ground_of(1).name() !=
                theme.colour(colour_role::amberSoft).name());
    }
    theme.set_mode(before);
    // Numbers line up at their end.
    REQUIRE((table->item(0, 1)->textAlignment() &
             int(Qt::AlignTrailing | Qt::AlignRight)) != 0);
}

TEST_CASE("plugin panel: new values of a tool leave the room of its contents "
          "alone")
{
    // A tool with the name of its plugin has no "From ..." line at the foot.
    // Showing that line for a moment with every update takes a strip from the
    // contents and gives it back, which a person sees as a flickering bar.
    plugin_addition tool;
    tool.kind = plugin_addition_kind::link_behaviour;
    tool.type_id = QStringLiteral("bus-health");
    tool.type_name = QStringLiteral("Bus health");
    tool.decoder = true;
    tool.max_instances = 4;
    plugin_panel_decl decl;
    decl.id = QStringLiteral("overview");
    decl.title = QStringLiteral("Bus health");
    plugin_view plugin;
    plugin.id = QStringLiteral("org.example.health");
    plugin.name = QStringLiteral("Bus health");
    plugin.state = plugin_state::available;
    plugin.theme = plugin_theme::analyse;
    plugin.adds.push_back(tool);
    plugin.panels.push_back(decl);

    plugin_panel_list list;
    list.id = QStringLiteral("line");
    list.label = QStringLiteral("Whole line");
    list.columns = {{QStringLiteral("what"), QStringLiteral("What")},
                    {QStringLiteral("is"), QStringLiteral("Is")}};
    for (int row = 0; row < 40; ++row)
        list.rows.push_back(
            {QString::number(row), {QString::number(row), QString()}});
    plugin_panel_view view;
    view.lists.push_back(list);

    FakePluginBackend backend;
    backend.set_plugins({plugin});
    backend.set_place_names({QStringLiteral("bus")});
    backend.set_panel_view(plugin.id, decl.id, view);
    backend.flush();
    PluginPanel panel(backend, plugin.id, decl.id);
    panel.resize(900, 400);
    panel.show();
    const auto settle = []
    {
        for (int pass = 0; pass < 5; ++pass)
            QApplication::processEvents();
    };
    settle();

    auto* from = panel.findChild<QLabel*>(QStringLiteral("panelPlugin"));
    auto* room = panel.findChild<QWidget*>(QStringLiteral("panelScroll"));
    REQUIRE(from != nullptr);
    REQUIRE(room != nullptr);
    REQUIRE(!from->isVisible());

    /// Counts what happens to a widget between two updates.
    class Watcher final : public QObject
    {
    public:
        int resized = 0;
        int shown = 0;
        bool eventFilter(QObject* watched, QEvent* event) override
        {
            resized += event->type() == QEvent::Resize ? 1 : 0;
            shown += event->type() == QEvent::Show ? 1 : 0;
            return QObject::eventFilter(watched, event);
        }
    };
    Watcher of_room;
    Watcher of_line;
    room->installEventFilter(&of_room);
    from->installEventFilter(&of_line);
    for (int update = 0; update < 3; ++update)
    {
        view.lists[0].rows[0].cells[1] = QString::number(update);
        backend.set_panel_view(plugin.id, decl.id, view);
        backend.flush();
        settle();
    }
    REQUIRE_EQ(panel.list_table(list.id)->item(0, 1)->text(),
               QStringLiteral("2"));
    REQUIRE_EQ(of_room.resized, 0);
    REQUIRE_EQ(of_line.shown, 0);

    // A plugin with another name than its tool still says whose words these
    // are.
    plugin.name = QStringLiteral("Line tools");
    backend.set_plugins({plugin});
    backend.flush();
    settle();
    REQUIRE(from->isVisible());
}
