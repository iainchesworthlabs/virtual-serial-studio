//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "widgets/port_menu.hpp"

#include "theme/icon_provider.hpp"
#include "theme/theme.hpp"

#include <QAction>
#include <QCoreApplication>
#include <QFontMetrics>
#include <QMenu>
#include <QPainter>
#include <QStyle>
#include <QWidgetAction>

#include <algorithm>

namespace vss::gui
{
namespace
{

QString text(const char* source)
{
    return QCoreApplication::translate("PortMenu", source);
}

QString send_label()
{
    return text("Send bytes");
}

QString repeat_label(bool running)
{
    return running ? text("Stop repeat") : text("Start repeat");
}

QString monitor_label()
{
    return text("Open in monitor");
}

QString decode_label()
{
    return text("Decode as...");
}

QString analyse_label()
{
    return QCoreApplication::translate("PortMenu", "Analyse");
}

QString simulate_label()
{
    return QCoreApplication::translate("PortMenu", "Simulate");
}

QString script_label()
{
    return QCoreApplication::translate("PortMenu", "Answer with a script...");
}

QString generator_label(bool running)
{
    return running ? text("Stop generator") : text("Start generator");
}

QString echo_label()
{
    return text("Echo received bytes");
}

/// An entry of two lines: the name of a tool, and under it what it is for or
/// what it found. The menu keeps the mouse and the keyboard, so the row only
/// draws.
class ToolRow : public QWidget
{
public:
    ToolRow(QMenu* menu, QAction* action, QString line)
        : QWidget(menu), menu_(menu), action_(action), line_(std::move(line))
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        const Theme& theme = Theme::instance();
        name_font_ = theme.font(text_style::body);
        line_font_ = theme.font(text_style::caption);
    }

    QSize sizeHint() const override
    {
        const QFontMetrics name(name_font_);
        const QFontMetrics line(line_font_);
        const int words =
            std::max(name.horizontalAdvance(action_->text()),
                     std::min(line.horizontalAdvance(line_), kMostWidth));
        return QSize(kIndent + words + kEnd,
                     name.height() + (line_.isEmpty() ? 0 : line.height()) +
                         12);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Theme& theme = Theme::instance();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool enabled = action_->isEnabled();
        if (menu_->activeAction() == action_)
        {
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme.colour(colour_role::fill));
            painter.drawRoundedRect(rect(), 6, 6);
        }
        if (action_->isChecked())
        {
            const QRect mark(8, (height() - 16) / 2, 16, 16);
            IconProvider::instance()
                .icon(QStringLiteral("done"), colour_role::accentText, 16)
                .paint(&painter,
                       QStyle::visualRect(layoutDirection(), rect(), mark));
        }
        const QFontMetrics name(name_font_);
        const QFontMetrics line(line_font_);
        const auto draw = [&](int top, int tall, const QFont& font,
                              const QFontMetrics& metrics, colour_role role,
                              const QString& words)
        {
            const QRect box(kIndent, top, width() - kIndent - kEnd, tall);
            painter.setFont(font);
            painter.setPen(
                theme.colour(enabled ? role : colour_role::disabledText));
            painter.drawText(
                QStyle::visualRect(layoutDirection(), rect(), box),
                Qt::AlignLeading | Qt::AlignVCenter,
                metrics.elidedText(words, Qt::ElideRight, box.width()));
        };
        draw(6, name.height(), name_font_, name, colour_role::ink,
             action_->text());
        if (!line_.isEmpty())
            draw(6 + name.height(), line.height(), line_font_, line,
                 colour_role::ink2, line_);
    }

private:
    static constexpr int kIndent = 32;
    static constexpr int kEnd = 16;
    static constexpr int kMostWidth = 320;

    QMenu* menu_;
    QAction* action_;
    QString line_;
    QFont name_font_;
    QFont line_font_;
};

/// "Analyse": each tool with a check mark while it is on, and a way to the
/// panel of each that is.
void add_tools(QMenu* menu, QObject* context, const port_menu_state& state)
{
    QMenu* analyse = menu->addMenu(analyse_label());
    analyse->setToolTipsVisible(true);
    const auto chosen = state.tool_chosen;
    for (const port_menu_tool& tool : state.tools)
    {
        auto* action = new QWidgetAction(analyse);
        action->setText(tool.name);
        QObject::connect(action, &QAction::triggered, context,
                         [chosen, tool]
                         {
                             if (chosen)
                                 chosen(tool, false);
                         });
        action->setCheckable(true);
        action->setChecked(tool.on);
        action->setEnabled(tool.reason.isEmpty());
        if (!tool.reason.isEmpty())
            action->setToolTip(tool.reason);
        action->setDefaultWidget(
            new ToolRow(analyse, action,
                        tool.on && !tool.line.isEmpty()
                            ? QCoreApplication::translate("PortMenu", "On. %1")
                                  .arg(tool.line)
                            : tool.line));
        analyse->addAction(action);
    }
    bool separated = false;
    for (const port_menu_tool& tool : state.tools)
    {
        if (!tool.on || tool.panel_id.isEmpty())
            continue;
        if (!separated)
            analyse->addSeparator();
        separated = true;
        analyse->addAction(
            QCoreApplication::translate("PortMenu", "Open the %1 panel")
                .arg(tool.name),
            context,
            [chosen, tool]
            {
                if (chosen)
                    chosen(tool, true);
            });
    }
}

} // namespace

QStringList port_menu_labels(const port_menu_state& state)
{
    QStringList labels;
    labels << send_label();
    if (state.advanced)
        labels << repeat_label(state.repeating);
    labels << monitor_label();
    if (state.advanced && state.decode_shown)
        labels << decode_label();
    if (state.advanced && !state.tools.empty())
        labels << analyse_label();
    if (state.advanced)
    {
        for (const panel_menu_entry& each : state.panel_entries)
            labels << each.label;
    }
    if (state.fixture)
        labels << simulate_label();
    else if (state.advanced)
        labels << script_label();
    return labels;
}

void add_panel_menu_entries(
    QMenu* menu, QObject* context, const std::vector<panel_menu_entry>& entries,
    const std::function<void(const panel_menu_entry&)>& chosen)
{
    for (const panel_menu_entry& entry : entries)
    {
        QAction* action = menu->addAction(
            entry.label, context,
            [chosen, entry]
            {
                if (chosen)
                    chosen(entry);
            });
        if (!entry.plugin_name.isEmpty())
            action->setToolTip(QCoreApplication::translate("PortMenu",
                                                           "From the plugin %1")
                                   .arg(entry.plugin_name));
    }
}

void add_port_menu_actions(QMenu* menu, QObject* context,
                           const port_menu_state& state,
                           std::function<void(port_menu_action)> trigger)
{
    const auto add = [&](const QString& label, port_menu_action action)
    {
        return menu->addAction(label, context, [trigger, action]
                               { trigger(action); });
    };

    add(send_label(), port_menu_action::send_bytes);
    if (state.advanced)
        add(repeat_label(state.repeating), port_menu_action::toggle_repeat);
    add(monitor_label(), port_menu_action::open_monitor);
    menu->addSeparator();
    if (state.advanced && state.decode_shown)
    {
        QAction* decode = add(decode_label(), port_menu_action::decode_as);
        decode->setEnabled(state.decode_enabled);
        if (!state.decode_enabled)
            decode->setToolTip(state.decode_reason);
        if (!state.decoded_as.isEmpty())
        {
            // The protocol stands where other entries have their shortcut.
            QString name = state.decoded_as;
            name.replace(QLatin1Char('&'), QLatin1String("&&"));
            decode->setText(decode_label() + QLatin1Char('\t') + name);
            decode->setCheckable(true);
            decode->setChecked(true);
        }
    }
    if (state.advanced && !state.tools.empty())
        add_tools(menu, context, state);
    if (state.advanced)
        add_panel_menu_entries(menu, context, state.panel_entries,
                               state.panel_chosen);

    // What stands in for a device: a menu of its own when there is more than
    // the script.
    QMenu* simulate = menu;
    if (state.fixture)
    {
        simulate = menu->addMenu(simulate_label());
        simulate->setToolTipsVisible(true);
    }
    const auto add_simulated =
        [&](const QString& label, port_menu_action action)
    {
        return simulate->addAction(label, context,
                                   [trigger, action] { trigger(action); });
    };
    if (state.advanced)
    {
        QAction* script =
            add_simulated(script_label(), port_menu_action::edit_script);
        script->setEnabled(state.script_available);
        if (!state.script_available)
            script->setToolTip(text("Not available in this build"));
    }
    // What the caller adds, such as Copy name, is another group.
    menu->addSeparator();
    if (!state.fixture)
        return;

    add_simulated(generator_label(state.generating),
                  port_menu_action::toggle_generator);
    QAction* echo = add_simulated(echo_label(), port_menu_action::toggle_echo);
    echo->setCheckable(true);
    echo->setChecked(state.echoing);
    if (!state.echo_available)
    {
        echo->setEnabled(false);
        echo->setToolTip(text("Not available in this build"));
    }
}

} // namespace vss::gui
