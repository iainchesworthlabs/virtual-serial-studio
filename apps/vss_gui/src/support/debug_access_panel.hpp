//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include "support/debug_access.hpp"

#include <QHash>
#include <QString>
#include <QWidget>

class QLabel;
class QPushButton;
class QTimer;
class QVBoxLayout;

namespace vss::gui
{
class Group;
class StatusChip;
class Switch;
} // namespace vss::gui

namespace vss::gui::support
{

/// The Debug access tab, one of the bottom tabs beside Monitor, Log and
/// Topology JSON.  The window shows it while debug access is on.
///
/// It lists every program that waits for the person's answer, is connected, or
/// was allowed until Studio quits, says what each may do and what it has been
/// doing, and has the controls: disconnect one program, disconnect all, the
/// traffic switch with its countdown, turn debug access off, and a way to the
/// Settings page.  It reads `DebugAccess` and changes nothing but through it.
class DebugAccessPanel final : public QWidget
{
    Q_OBJECT

public:
    explicit DebugAccessPanel(QWidget* parent = nullptr);

    /// Reads `DebugAccess` again.  The panel does this by itself when
    /// something changes and once a second while it is shown, for the ages
    /// and the countdown.
    void refresh();
    /// Shows these programs in place of the ones `DebugAccess` has, until the
    /// next `refresh`.  For a picture of every state at once, which a real
    /// session shows one at a time.
    void show_programs(const QVector<DebugAccess::program_row>& programs);

    /// How many programs are listed.
    int program_count() const;

Q_SIGNALS:
    /// The person asked for the Settings page of debug access.
    void settings_requested();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    struct row_widgets
    {
        Group* frame = nullptr;
        QLabel* name = nullptr;
        StatusChip* chip = nullptr;
        QPushButton* button = nullptr;
        QLabel* where = nullptr;
        QLabel* can = nullptr;
        QLabel* activity = nullptr;
        QLabel* traffic = nullptr;
    };

    row_widgets make_row(const QString& key);
    void fill_row(row_widgets& row, const DebugAccess::program_row& entry);
    void drop_row(const QString& key);

    QLabel* summary_ = nullptr;
    QPushButton* turn_off_ = nullptr;
    QPushButton* disconnect_all_ = nullptr;
    QPushButton* settings_ = nullptr;
    Switch* traffic_ = nullptr;
    QLabel* traffic_note_ = nullptr;
    QLabel* list_title_ = nullptr;
    QLabel* empty_ = nullptr;
    QLabel* explain_ = nullptr;
    QVBoxLayout* rows_ = nullptr;
    QWidget* rows_holder_ = nullptr;
    QHash<QString, row_widgets> shown_;
    bool syncing_ = false;
    QTimer* tick_ = nullptr;
    QTimer* coalesce_ = nullptr;
};

} // namespace vss::gui::support
