//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <QPointer>
#include <QToolButton>

class QDockWidget;
class QMainWindow;
class QTabBar;

namespace vss::gui
{

/// A button that stands after the last tab of the group that a dock is in. Qt
/// owns the tab bars of a main window and has no place in them for a button,
/// so this one is laid over the free end of the bar and follows it.
///
/// It shows while it is wanted, the dock is in a row of tabs, and the row has
/// room for it.
class TabRowButton final : public QToolButton
{
    Q_OBJECT

public:
    TabRowButton(QMainWindow* window, QDockWidget* dock);

    void set_wanted(bool wanted);
    /// The tab bar it stands on now, or null.
    QTabBar* tab_bar() const;

Q_SIGNALS:
    /// It came or went. The menu needs another button while it is gone.
    void shown_changed(bool shown);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void schedule();
    void follow();

    QMainWindow* window_ = nullptr;
    QPointer<QDockWidget> dock_;
    bool wanted_ = false;
    bool scheduled_ = false;
    bool shown_ = false;
};

} // namespace vss::gui
