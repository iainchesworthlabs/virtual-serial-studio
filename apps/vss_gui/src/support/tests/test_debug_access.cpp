//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Debug access in the window: the Settings switches, the approval dialog, the
// chip text, what a program that was let in can read of the window, and that
// turning it off removes the pipe.  The audit log and the instance file go to
// a folder of the test's own.
//

#include "qt_input.hpp"
#include "qt_wait.hpp"
#include "test_framework.hpp"

#include "backend/fake_studio_backend.hpp"
#include "support/debug_access.hpp"
#include "support/debug_access_panel.hpp"
#include "support/settings.hpp"
#include "support/settings_dialog.hpp"
#include "theme/theme.hpp"
#include "widgets/controls.hpp"
#include "widgets/dialogs.hpp"

#include <vss/debug/client.hpp>
#include <vss/studio/studio.hpp>

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>

#include <atomic>
#include <memory>
#include <string>
#include <thread>

namespace support = vss::gui::support;
namespace dbg = vss::debug;

namespace
{

/// A debug client in a thread of its own, since the window answers it only
/// while the test's event loop runs.
struct asking_client
{
    explicit asking_client(std::string instance, dbg::scope_set scopes)
        : worker(
              [this, instance = std::move(instance), scopes]
              {
                  dbg::client_options options;
                  options.instance = instance;
                  options.scopes = scopes;
                  options.timeout = std::chrono::seconds(30);
                  auto made = dbg::client::connect(options);
                  connected = made.has_value();
                  if (made)
                  {
                      const auto status = (*made)->call("debug.status");
                      status_ok = status && status->ok;
                      const auto state = (*made)->call("debug.gui.state");
                      state_ok = state && state->ok;
                      state_json = state ? state->json : std::string{};
                      const auto snapshot = (*made)->call("debug.snapshot");
                      snapshot_ok = snapshot && snapshot->ok;
                  }
                  finished = true;
              })
    {
    }
    ~asking_client()
    {
        if (worker.joinable())
            worker.join();
    }
    std::atomic<bool> connected{false};
    std::atomic<bool> status_ok{false};
    std::atomic<bool> state_ok{false};
    std::atomic<bool> snapshot_ok{false};
    std::atomic<bool> finished{false};
    std::string state_json;
    std::thread worker;
};

/// Lets the debug access go of its studio when a test ends, which is before the
/// studio does: debug access outlives every test.
struct detach_at_end
{
    detach_at_end() = default;
    detach_at_end(const detach_at_end&) = delete;
    detach_at_end& operator=(const detach_at_end&) = delete;
    ~detach_at_end() { support::DebugAccess::instance().detach(); }
};

/// A debug client that connects, says what it was let do and then stays
/// connected until the test lets it go, as `vss_cli debug trace --follow` does.
struct staying_client
{
    explicit staying_client(std::string instance, dbg::scope_set scopes)
        : worker(
              [this, instance = std::move(instance), scopes]
              {
                  dbg::client_options options;
                  options.instance = instance;
                  options.scopes = scopes;
                  options.timeout = std::chrono::seconds(30);
                  auto made = dbg::client::connect(options);
                  connected = made.has_value();
                  if (made)
                  {
                      const auto status = (*made)->call("debug.status");
                      status_ok = status && status->ok;
                      asked = true;
                      while (!release.load())
                      {
                          // A ping notices that the server closed the pipe.
                          if (!(*made)->call("ping"))
                          {
                              lost = true;
                              break;
                          }
                          std::this_thread::sleep_for(
                              std::chrono::milliseconds(50));
                      }
                  }
                  finished = true;
              })
    {
    }
    ~staying_client()
    {
        release = true;
        if (worker.joinable())
            worker.join();
    }
    std::atomic<bool> connected{false};
    std::atomic<bool> status_ok{false};
    std::atomic<bool> asked{false};
    std::atomic<bool> lost{false};
    std::atomic<bool> release{false};
    std::atomic<bool> finished{false};
    std::thread worker;
};

QLabel* label_in(QWidget* parent, const char* name)
{
    return parent->findChild<QLabel*>(QString::fromLatin1(name));
}

QWidget* only_row(vss::gui::support::DebugAccessPanel& panel)
{
    // A row that was dropped is hidden until the event loop deletes it.
    QWidget* found = nullptr;
    for (QWidget* row :
         panel.findChildren<QWidget*>(QStringLiteral("debugProgramRow")))
    {
        if (!row->isVisibleTo(&panel))
            continue;
        if (found != nullptr)
            return nullptr;
        found = row;
    }
    return found;
}

QPushButton* approval_button(int index)
{
    for (QWidget* top : QApplication::topLevelWidgets())
    {
        if (top->objectName() != QStringLiteral("debugApprovalDialog"))
            continue;
        if (auto* dialog = qobject_cast<vss::gui::ConfirmDialog*>(top))
            return dialog->choice_button(index);
    }
    return nullptr;
}

} // namespace

TEST_CASE("debug access: it is off, and the Settings switches show that")
{
    QSettings().clear();
    vss::gui::FakeStudioBackend backend;
    auto& access = support::DebugAccess::instance();
    REQUIRE(!access.enabled());
    REQUIRE(access.chip_text().isEmpty());

    support::SettingsDialog dialog(backend, support::load_ui_settings());
    auto* on =
        dialog.findChild<QCheckBox*>(QStringLiteral("debugAccessSwitch"));
    auto* traffic =
        dialog.findChild<QCheckBox*>(QStringLiteral("debugTrafficSwitch"));
    auto* status =
        dialog.findChild<QLabel*>(QStringLiteral("debugAccessStatus"));
    REQUIRE(on != nullptr);
    REQUIRE(traffic != nullptr);
    REQUIRE(status != nullptr);
    REQUIRE(!on->isChecked());
    REQUIRE(!traffic->isEnabled());
    // Without a studio there is nothing to ask, and the switch says so.
    if (!access.available())
        REQUIRE(!on->isEnabled());
    REQUIRE(status->text().contains(QStringLiteral("off")));
}

TEST_CASE(
    "debug access: a program is asked, let in, and read; off removes the pipe")
{
    QSettings().clear();
    QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const QString base = folder.path();
    const std::filesystem::path audit =
        std::filesystem::path(base.toStdString()) / "audit";
    const std::filesystem::path instances =
        std::filesystem::path(base.toStdString()) / "instances";

    vss::studio engine;
    const detach_at_end detach;
    auto& access = support::DebugAccess::instance();
    access.attach(engine, nullptr);
    access.use_directories(audit, instances);
    REQUIRE(access.available());
    REQUIRE(access.enable());
    REQUIRE(access.enabled());
    REQUIRE(access.chip_text().contains(QStringLiteral("Debug access on")));

    // The Settings switches follow it.
    vss::gui::FakeStudioBackend backend;
    support::SettingsDialog dialog(backend, support::load_ui_settings());
    auto* on =
        dialog.findChild<QCheckBox*>(QStringLiteral("debugAccessSwitch"));
    REQUIRE(on != nullptr);
    REQUIRE(on->isChecked());

    const auto found = dbg::find_instances(instances);
    REQUIRE_EQ(found.size(), std::size_t{1});

    asking_client client(found[0].instance, dbg::bit(dbg::scope::read) |
                                                dbg::bit(dbg::scope::gui));
    // The dialog appears, and the person says Allow once.
    REQUIRE(vss_test::wait_until([] { return approval_button(1) != nullptr; }));
    approval_button(1)->click();
    REQUIRE(vss_test::wait_until([&] { return client.finished.load(); }));
    REQUIRE(client.connected.load());
    REQUIRE(client.status_ok.load());
    REQUIRE(client.snapshot_ok.load());
    // The window answered for itself, on its own thread.
    REQUIRE(client.state_ok.load());
    REQUIRE(client.state_json.find("windows") != std::string::npos);

    access.disable();
    REQUIRE(!access.enabled());
    REQUIRE(access.chip_text().isEmpty());
    REQUIRE(dbg::find_instances(instances).empty());
}

TEST_CASE("debug access: Don't allow refuses the program")
{
    QSettings().clear();
    QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const auto base = std::filesystem::path(folder.path().toStdString());

    vss::studio engine;
    const detach_at_end detach;
    auto& access = support::DebugAccess::instance();
    access.attach(engine, nullptr);
    access.use_directories(base / "audit", base / "instances");
    REQUIRE(access.enable());
    const auto found = dbg::find_instances(base / "instances");
    REQUIRE_EQ(found.size(), std::size_t{1});

    asking_client client(found[0].instance, dbg::bit(dbg::scope::read));
    REQUIRE(vss_test::wait_until([] { return approval_button(0) != nullptr; }));
    approval_button(0)->click();
    REQUIRE(vss_test::wait_until([&] { return client.finished.load(); }));
    REQUIRE(!client.connected.load());
    access.disable();
}

TEST_CASE("debug access tab: off, it says so and has nothing to disconnect")
{
    QSettings().clear();
    auto& access = support::DebugAccess::instance();
    REQUIRE(!access.enabled());
    support::DebugAccessPanel panel;
    panel.show();
    auto* summary = label_in(&panel, "debugPanelSummary");
    REQUIRE(summary != nullptr);
    REQUIRE(summary->text().contains(QStringLiteral("off")));
    REQUIRE(!panel.findChild<QPushButton*>(QStringLiteral("debugPanelTurnOff"))
                 ->isEnabled());
    REQUIRE(
        !panel
             .findChild<QPushButton*>(QStringLiteral("debugPanelDisconnectAll"))
             ->isEnabled());
    REQUIRE(!panel.findChild<QCheckBox*>(QStringLiteral("debugPanelTraffic"))
                 ->isEnabled());
    REQUIRE_EQ(panel.program_count(), 0);
}

TEST_CASE("debug access tab: with nothing connected it says what to expect")
{
    QSettings().clear();
    QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const auto base = std::filesystem::path(folder.path().toStdString());
    vss::studio engine;
    const detach_at_end detach;
    auto& access = support::DebugAccess::instance();
    access.attach(engine, nullptr);
    access.use_directories(base / "audit", base / "instances");
    REQUIRE(access.enable());

    support::DebugAccessPanel panel;
    panel.show();
    auto* empty = label_in(&panel, "debugPanelEmpty");
    REQUIRE(empty != nullptr);
    REQUIRE(empty->isVisibleTo(&panel));
    REQUIRE(empty->text().contains(QStringLiteral("asks you first")));
    REQUIRE(panel.findChild<QPushButton*>(QStringLiteral("debugPanelTurnOff"))
                ->isEnabled());
    // There is nobody to disconnect.
    REQUIRE(
        !panel
             .findChild<QPushButton*>(QStringLiteral("debugPanelDisconnectAll"))
             ->isEnabled());
    access.disable();
}

TEST_CASE("debug access tab: a program is listed while it waits, while it is "
          "connected, and Disconnect closes it")
{
    QSettings().clear();
    QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const auto base = std::filesystem::path(folder.path().toStdString());
    vss::studio engine;
    const detach_at_end detach;
    auto& access = support::DebugAccess::instance();
    access.attach(engine, nullptr);
    access.use_directories(base / "audit", base / "instances");
    REQUIRE(access.enable());
    const auto found = dbg::find_instances(base / "instances");
    REQUIRE_EQ(found.size(), std::size_t{1});

    support::DebugAccessPanel panel;
    panel.show();
    staying_client client(found[0].instance, dbg::bit(dbg::scope::read));

    // While the question is on the screen the program is listed as waiting,
    // with nothing to press: the answer is the question's.
    REQUIRE(vss_test::wait_until([] { return approval_button(1) != nullptr; }));
    panel.refresh();
    QWidget* row = only_row(panel);
    REQUIRE(row != nullptr);
    auto* state = label_in(row, "debugProgramState");
    REQUIRE(state != nullptr);
    REQUIRE_EQ(state->text(), QStringLiteral("Waiting for you"));
    REQUIRE(
        !row->findChild<QPushButton*>(QStringLiteral("debugProgramDisconnect"))
             ->isVisibleTo(row));
    // A waiting program is not a connected one.
    REQUIRE(access.clients().isEmpty());
    REQUIRE(access.chip_text() == QStringLiteral("Debug access on"));

    approval_button(1)->click();
    REQUIRE(vss_test::wait_until([&] { return client.asked.load(); }));
    panel.refresh();
    row = only_row(panel);
    REQUIRE(row != nullptr);
    REQUIRE_EQ(label_in(row, "debugProgramState")->text(),
               QStringLiteral("Connected"));
    REQUIRE_EQ(label_in(row, "debugProgramName")->text(),
               QStringLiteral("vss_cli"));
    REQUIRE(label_in(row, "debugProgramCan")
                ->text()
                .contains(QStringLiteral("read the state of Studio's ports")));
    const QString activity = label_in(row, "debugProgramActivity")->text();
    REQUIRE(activity.contains(QStringLiteral("Connected since")));
    REQUIRE(activity.contains(QStringLiteral("Requests: 1.")));
    REQUIRE(activity.contains(QStringLiteral("Last request: debug.status")));
    REQUIRE_EQ(label_in(row, "debugProgramTraffic")->text(),
               QStringLiteral("Cannot read the bytes of traffic."));
    auto* button =
        row->findChild<QPushButton*>(QStringLiteral("debugProgramDisconnect"));
    REQUIRE(button != nullptr);
    REQUIRE(button->isVisibleTo(row));
    REQUIRE_EQ(button->text(), QStringLiteral("Disconnect"));
    // A screen reader says which program the button is for.
    REQUIRE(button->accessibleName().startsWith(
        QStringLiteral("Disconnect vss_cli (process")));
    REQUIRE(access.chip_text().contains(QStringLiteral("1 connected")));

    button->click();
    REQUIRE(vss_test::wait_until(
        [&]
        {
            panel.refresh();
            return client.finished.load() && panel.program_count() == 0;
        }));
    REQUIRE(client.lost.load());
    // The window still has debug access on: only that program went.
    REQUIRE(access.enabled());
    access.disable();
}

TEST_CASE("debug access tab: a program allowed until Studio quits stays listed "
          "and its approval can be withdrawn")
{
    QSettings().clear();
    QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const auto base = std::filesystem::path(folder.path().toStdString());
    vss::studio engine;
    const detach_at_end detach;
    auto& access = support::DebugAccess::instance();
    access.attach(engine, nullptr);
    access.use_directories(base / "audit", base / "instances");
    REQUIRE(access.enable());
    const auto found = dbg::find_instances(base / "instances");

    support::DebugAccessPanel panel;
    panel.show();
    {
        staying_client client(found[0].instance, dbg::bit(dbg::scope::read));
        REQUIRE(
            vss_test::wait_until([] { return approval_button(2) != nullptr; }));
        approval_button(2)->click();
        REQUIRE(vss_test::wait_until([&] { return client.asked.load(); }));
        client.release = true;
        REQUIRE(vss_test::wait_until([&] { return client.finished.load(); }));
    }
    REQUIRE(vss_test::wait_until([&] { return access.clients().isEmpty(); }));
    panel.refresh();
    if (panel.program_count() == 0)
        VSS_SKIP("this system does not say which program connected");
    QWidget* row = only_row(panel);
    REQUIRE(row != nullptr);
    REQUIRE_EQ(label_in(row, "debugProgramState")->text(),
               QStringLiteral("Allowed, not connected"));
    REQUIRE(label_in(row, "debugProgramActivity")
                ->text()
                .contains(QStringLiteral("not asked again")));
    auto* button =
        row->findChild<QPushButton*>(QStringLiteral("debugProgramDisconnect"));
    REQUIRE(button != nullptr);
    REQUIRE_EQ(button->text(), QStringLiteral("Withdraw approval"));

    button->click();
    panel.refresh();
    REQUIRE_EQ(panel.program_count(), 0);
    REQUIRE(access.programs().isEmpty());
    // The next hello from that program is asked again.
    staying_client again(found[0].instance, dbg::bit(dbg::scope::read));
    REQUIRE(vss_test::wait_until([] { return approval_button(0) != nullptr; }));
    approval_button(0)->click();
    REQUIRE(vss_test::wait_until([&] { return again.finished.load(); }));
    access.disable();
}

TEST_CASE("debug access tab: the traffic switch counts down and Turn off "
          "removes debug access")
{
    QSettings().clear();
    QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const auto base = std::filesystem::path(folder.path().toStdString());
    vss::studio engine;
    const detach_at_end detach;
    auto& access = support::DebugAccess::instance();
    access.attach(engine, nullptr);
    access.use_directories(base / "audit", base / "instances");
    REQUIRE(access.enable());

    support::DebugAccessPanel panel;
    panel.show();
    auto* traffic =
        panel.findChild<QCheckBox*>(QStringLiteral("debugPanelTraffic"));
    auto* note = label_in(&panel, "debugPanelTrafficNote");
    REQUIRE(traffic != nullptr);
    REQUIRE(note != nullptr);
    REQUIRE(traffic->isEnabled());
    REQUIRE(!traffic->isChecked());
    REQUIRE(note->text().startsWith(QStringLiteral("Off.")));

    traffic->click();
    REQUIRE(access.traffic_on());
    panel.refresh();
    REQUIRE(traffic->isChecked());
    // Ten minutes, counting down.
    REQUIRE(
        note->text().contains(QStringLiteral("turns itself off in 10:00")) ||
        note->text().contains(QStringLiteral("turns itself off in 9:5")));
    REQUIRE(access.traffic_seconds_left() > 590);
    traffic->click();
    REQUIRE(!access.traffic_on());
    panel.refresh();
    REQUIRE(note->text().startsWith(QStringLiteral("Off.")));

    panel.findChild<QPushButton*>(QStringLiteral("debugPanelTurnOff"))->click();
    REQUIRE(!access.enabled());
    panel.refresh();
    REQUIRE(label_in(&panel, "debugPanelSummary")
                ->text()
                .contains(QStringLiteral("off")));
}

TEST_CASE("debug access tab: Disconnect all programs closes every program")
{
    QSettings().clear();
    QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const auto base = std::filesystem::path(folder.path().toStdString());
    vss::studio engine;
    const detach_at_end detach;
    auto& access = support::DebugAccess::instance();
    access.attach(engine, nullptr);
    access.use_directories(base / "audit", base / "instances");
    REQUIRE(access.enable());
    const auto found = dbg::find_instances(base / "instances");
    support::DebugAccessPanel panel;
    panel.show();
    staying_client client(found[0].instance, dbg::bit(dbg::scope::read));
    REQUIRE(vss_test::wait_until([] { return approval_button(2) != nullptr; }));
    approval_button(2)->click();
    REQUIRE(vss_test::wait_until([&] { return client.asked.load(); }));
    panel.refresh();
    auto* all = panel.findChild<QPushButton*>(
        QStringLiteral("debugPanelDisconnectAll"));
    REQUIRE(all->isEnabled());
    all->click();
    REQUIRE(vss_test::wait_until([&] { return client.finished.load(); }));
    REQUIRE(client.lost.load());
    panel.refresh();
    REQUIRE_EQ(panel.program_count(), 0);
    REQUIRE(access.enabled());
    access.disable();
}

TEST_CASE("debug access tab: Settings has a way to the tab, and the tab a way "
          "to Settings")
{
    QSettings().clear();
    QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const auto base = std::filesystem::path(folder.path().toStdString());
    vss::studio engine;
    const detach_at_end detach;
    auto& access = support::DebugAccess::instance();
    access.attach(engine, nullptr);
    access.use_directories(base / "audit", base / "instances");

    vss::gui::FakeStudioBackend backend;
    support::SettingsDialog dialog(backend, support::load_ui_settings());
    auto* show =
        dialog.findChild<QPushButton*>(QStringLiteral("debugAccessShowTab"));
    REQUIRE(show != nullptr);
    // Off, there is no tab to show.
    REQUIRE(!show->isEnabled());
    REQUIRE(access.enable());
    auto* advanced =
        dialog.findChild<QCheckBox*>(QStringLiteral("advancedSwitch"));
    REQUIRE(advanced != nullptr);
    // The tab is a tab of Advanced mode.
    advanced->setChecked(false);
    REQUIRE(!show->isEnabled());
    advanced->setChecked(true);
    REQUIRE(show->isEnabled());
    int asked = 0;
    QObject::connect(&access, &support::DebugAccess::tab_requested, &dialog,
                     [&asked] { ++asked; });
    show->click();
    REQUIRE_EQ(asked, 1);
    REQUIRE(access.enabled());

    support::DebugAccessPanel panel;
    int settings = 0;
    QObject::connect(&panel, &support::DebugAccessPanel::settings_requested,
                     &panel, [&settings] { ++settings; });
    panel.findChild<QPushButton*>(QStringLiteral("debugPanelSettings"))
        ->click();
    REQUIRE_EQ(settings, 1);
    access.disable();
}

TEST_CASE("debug access tab: pictures for review, when a folder is named")
{
    // Set VSS_DEBUG_GRAB_DIR to a folder outside the repository to have the
    // tab drawn to PNG files, in both themes and at 200 percent text. Without
    // it this test does nothing. The pictures are for a person to look at;
    // they are never committed.
    const QString folder =
        QString::fromLocal8Bit(qgetenv("VSS_DEBUG_GRAB_DIR"));
    if (folder.isEmpty())
        return;
    QDir().mkpath(folder);
    QSettings().clear();
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    const auto base = std::filesystem::path(scratch.path().toStdString());
    vss::studio engine;
    const detach_at_end detach;
    auto& access = support::DebugAccess::instance();
    access.attach(engine, nullptr);
    access.use_directories(base / "audit", base / "instances");
    REQUIRE(access.enable());

    using row = support::DebugAccess::program_row;
    const QDateTime now = QDateTime::currentDateTime();
    const auto make = [&](row::state status, const QString& name,
                          const QString& path, quint64 process)
    {
        row item;
        item.status = status;
        item.name = name;
        item.program = path;
        item.process = process;
        item.id = status == row::state::allowed ? 0 : process;
        return item;
    };
    QVector<row> rows;
    {
        row waiting = make(row::state::waiting, QStringLiteral("vss_cli"),
                           QStringLiteral("C:\\Program Files\\Virtual Serial "
                                          "Studio\\bin\\vss_cli.exe"),
                           9120);
        rows.push_back(waiting);
        row connected = make(row::state::connected, QStringLiteral("vss_cli"),
                             QStringLiteral("C:\\Program Files\\Virtual Serial "
                                            "Studio\\bin\\vss_cli.exe"),
                             4412);
        connected.can = {QStringLiteral("read the state of Studio's ports, its "
                                        "engine and Windows"),
                         QStringLiteral("read the bytes your ports carry, when "
                                        "the traffic switch is on")};
        connected.has_traffic_scope = true;
        connected.can_read_traffic = true;
        connected.since = now.addSecs(-95);
        connected.requests = 14;
        connected.last_operation = QStringLiteral("debug.snapshot");
        connected.last_at = now.addSecs(-12);
        rows.push_back(connected);
        row refused = make(row::state::connected, QStringLiteral("agent"),
                           QStringLiteral("C:\\tools\\agent\\agent.exe"), 7788);
        refused.can = {QStringLiteral("read the state of Studio's ports, its "
                                      "engine and Windows")};
        refused.since = now.addSecs(-1800);
        refused.requests = 202;
        refused.last_operation = QStringLiteral("debug.run");
        refused.last_ok = false;
        refused.last_at = now.addSecs(-3);
        rows.push_back(refused);
        row allowed = make(row::state::allowed, QStringLiteral("vss_cli"),
                           QStringLiteral("C:\\tools\\other\\vss_cli.exe"), 0);
        allowed.can = {QStringLiteral("read the state of Studio's ports, its "
                                      "engine and Windows")};
        rows.push_back(allowed);
    }

    for (const vss::gui::theme_mode mode :
         {vss::gui::theme_mode::light, vss::gui::theme_mode::dark})
    {
        vss::gui::Theme::instance().set_mode(mode);
        const QString theme = mode == vss::gui::theme_mode::light
                                  ? QStringLiteral("light")
                                  : QStringLiteral("dark");
        for (const double scale : {1.0, 2.0})
        {
            access.set_traffic(scale <= 1.0);
            support::DebugAccessPanel panel;
            panel.resize(900, 640);
            panel.show();
            // Let the change of the traffic switch settle, then show the rows
            // that a real session never has at once.
            vss_test::spin(150);
            panel.show_programs(rows);
            if (scale > 1.0)
            {
                vss_test::scale_text(&panel, scale);
                panel.resize(
                    panel.minimumSizeHint().expandedTo(QSize(900, 900)));
            }
            vss_test::spin(50);
            panel.grab().save(folder + QStringLiteral("/debug-access-") +
                              theme +
                              (scale > 1.0 ? QStringLiteral("-200")
                                           : QStringLiteral("-100")) +
                              QStringLiteral(".png"));
            panel.show_programs({});
            vss_test::spin(50);
            panel.grab().save(folder + QStringLiteral("/debug-access-empty-") +
                              theme +
                              (scale > 1.0 ? QStringLiteral("-200")
                                           : QStringLiteral("-100")) +
                              QStringLiteral(".png"));
        }
    }
    access.disable();
}
