//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "shell/tab_row_button.hpp"

#include "theme/icon_provider.hpp"
#include "theme/theme.hpp"

#include <QApplication>
#include <QDockWidget>
#include <QEvent>
#include <QMainWindow>
#include <QTabBar>
#include <QTimer>

namespace vss::gui
{

TabRowButton::TabRowButton(QMainWindow* window, QDockWidget* dock)
    : QToolButton(window), window_(window), dock_(dock)
{
    setPopupMode(QToolButton::InstantPopup);
    setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    setFocusPolicy(Qt::StrongFocus);
    hide();
    const auto set_look = [this]
    {
        setIcon(IconProvider::instance().icon(QStringLiteral("add"),
                                              colour_role::ink2, 14));
        setIconSize(QSize(14, 14));
        schedule();
    };
    connect(&Theme::instance(), &Theme::theme_changed, this, set_look);
    set_look();
    // Qt makes, shows and hides the tab bars by itself.
    qApp->installEventFilter(this);
}

void TabRowButton::set_wanted(bool wanted)
{
    if (wanted_ == wanted)
        return;
    wanted_ = wanted;
    schedule();
}

QTabBar* TabRowButton::tab_bar() const
{
    if (dock_ == nullptr)
        return nullptr;
    const auto id = reinterpret_cast<quintptr>(dock_.data());
    for (QTabBar* bar :
         window_->findChildren<QTabBar*>(QString(), Qt::FindDirectChildrenOnly))
    {
        if (bar->isHidden())
            continue;
        for (int index = 0; index < bar->count(); ++index)
        {
            // The tab's data is the dock widget it stands for.
            if (bar->tabData(index).value<quintptr>() == id)
                return bar;
        }
    }
    return nullptr;
}

bool TabRowButton::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type())
    {
    case QEvent::Show:
    case QEvent::Hide:
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::Paint:
        if (qobject_cast<QTabBar*>(watched) != nullptr &&
            watched->parent() == window_)
            schedule();
        break;
    default:
        break;
    }
    return QToolButton::eventFilter(watched, event);
}

void TabRowButton::schedule()
{
    if (scheduled_)
        return;
    scheduled_ = true;
    QTimer::singleShot(0, this, [this] { follow(); });
}

void TabRowButton::follow()
{
    scheduled_ = false;
    QTabBar* const bar = wanted_ ? tab_bar() : nullptr;
    bool fits = false;
    if (bar != nullptr && bar->count() > 0)
    {
        const QSize size = sizeHint();
        const QRect last = bar->tabRect(bar->count() - 1);
        const bool from_right = bar->layoutDirection() == Qt::RightToLeft;
        const int x =
            from_right ? last.left() - 4 - size.width() : last.right() + 5;
        // Tabs that do not all fit have scroll buttons at the end of the row.
        fits = x >= 0 && x + size.width() <= bar->width();
        if (fits)
        {
            const QRect place(bar->pos() + QPoint(x, last.center().y() + 1 -
                                                         size.height() / 2),
                              size);
            if (geometry() != place)
                setGeometry(place);
            raise();
        }
    }
    if (isHidden() == fits)
        setVisible(fits);
    if (shown_ != fits)
    {
        shown_ = fits;
        Q_EMIT shown_changed(fits);
    }
}

} // namespace vss::gui
