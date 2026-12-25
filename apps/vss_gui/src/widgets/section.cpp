//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "widgets/section.hpp"

#include "theme/focus_ring_style.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"

#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>

namespace vss::gui
{
namespace
{

/// The room for the chevron. The text and the content start after it.
constexpr int kChevronRoom = 20;
constexpr int kSide = Section::kSide;
constexpr int kHeaderHeight = 32;
constexpr int kSummaryGap = 12;

QFont title_font()
{
    QFont font = Theme::instance().font(text_style::body);
    font.setWeight(QFont::DemiBold);
    return font;
}

} // namespace

SectionHeader::SectionHeader(const QString& title, QWidget* parent)
    : QAbstractButton(parent)
{
    setText(title);
    setCheckable(true);
    setChecked(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    update_names();
    connect(this, &QAbstractButton::toggled, this, [this] { update_names(); });
    repaint_on_theme_change(this);
}

void SectionHeader::set_summary(const QString& summary)
{
    if (summary == summary_)
        return;
    summary_ = summary;
    update_names();
    update();
}

void SectionHeader::update_names()
{
    setAccessibleName(summary_.isEmpty() ? text()
                                         : tr("%1: %2").arg(text(), summary_));
    setAccessibleDescription(isChecked() ? tr("Open. Press to close.")
                                         : tr("Closed. Press to open."));
    // The summary can be cut off, so the whole of it is in the tool tip.
    setToolTip(summary_);
}

QSize SectionHeader::sizeHint() const
{
    const Theme& theme = Theme::instance();
    int width =
        kChevronRoom + QFontMetrics(title_font()).horizontalAdvance(text());
    if (!summary_.isEmpty())
    {
        width += kSummaryGap + QFontMetrics(theme.font(text_style::caption))
                                   .horizontalAdvance(summary_);
    }
    return QSize(width, std::max(kHeaderHeight,
                                 QFontMetrics(title_font()).height() + 12));
}

QSize SectionHeader::minimumSizeHint() const
{
    return QSize(kChevronRoom +
                     QFontMetrics(title_font()).horizontalAdvance(text()),
                 sizeHint().height());
}

void SectionHeader::nextCheckState()
{
    setChecked(!isChecked());
}

void SectionHeader::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    const Theme& theme = Theme::instance();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool mirrored = layoutDirection() == Qt::RightToLeft;

    if (underMouse() && isEnabled())
    {
        painter.setPen(Qt::NoPen);
        painter.setBrush(theme.colour(colour_role::hover));
        const int radius = theme.radius(QStringLiteral("control"));
        painter.drawRoundedRect(rect(), radius, radius);
    }

    // The chevron points down while the section is open and to its text while
    // it is closed.
    const qreal middle = height() / 2.0;
    const qreal centre = mirrored ? width() - 9.0 : 9.0;
    QPen stroke(theme.colour(colour_role::ink2), 1.5);
    stroke.setCapStyle(Qt::RoundCap);
    stroke.setJoinStyle(Qt::RoundJoin);
    painter.setPen(stroke);
    painter.setBrush(Qt::NoBrush);
    if (isChecked())
    {
        painter.drawPolyline(QPolygonF{QPointF(centre - 4, middle - 2),
                                       QPointF(centre, middle + 2),
                                       QPointF(centre + 4, middle - 2)});
    }
    else
    {
        const qreal ahead = mirrored ? -2.0 : 2.0;
        painter.drawPolyline(QPolygonF{QPointF(centre - ahead, middle - 4),
                                       QPointF(centre + ahead, middle),
                                       QPointF(centre - ahead, middle + 4)});
    }

    const QFont strong = title_font();
    const int title_width = QFontMetrics(strong).horizontalAdvance(text());
    const auto mirror = [&](const QRect& area)
    { return QStyle::visualRect(layoutDirection(), rect(), area); };
    painter.setFont(strong);
    painter.setPen(theme.colour(colour_role::ink));
    painter.drawText(mirror(QRect(kChevronRoom, 0, title_width + 2, height())),
                     Qt::AlignVCenter | Qt::AlignLeading | Qt::TextSingleLine,
                     text());

    const int left = kChevronRoom + title_width + kSummaryGap;
    const int room = width() - left - 4;
    if (!summary_.isEmpty() && room > 0)
    {
        const QFont small = theme.font(text_style::caption);
        painter.setFont(small);
        painter.setPen(theme.colour(colour_role::ink2));
        const Qt::Alignment ends = Qt::AlignVCenter | Qt::AlignAbsolute |
                                   (mirrored ? Qt::AlignLeft : Qt::AlignRight);
        painter.drawText(
            mirror(QRect(left, 0, room, height())), static_cast<int>(ends),
            QFontMetrics(small).elidedText(summary_, Qt::ElideRight, room));
    }

    if (hasFocus() && FocusRingStyle::keyboard_focus())
        FocusRingStyle::paint_ring(painter, QRectF(rect()),
                                   theme.radius(QStringLiteral("control")));
}

Section::Section(const QString& id, const QString& title, QWidget* parent)
    : QWidget(parent), id_(id)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* line = new QFrame(this);
    line->setObjectName(QStringLiteral("sectionLine"));
    line->setFrameShape(QFrame::NoFrame);
    line->setFixedHeight(1);
    line->setAutoFillBackground(true);
    const auto colour_line = [line]
    {
        QPalette palette = line->palette();
        palette.setColor(QPalette::Window,
                         Theme::instance().colour(colour_role::line));
        line->setPalette(palette);
    };
    colour_line();
    connect(&Theme::instance(), &Theme::theme_changed, line, colour_line);
    layout->addWidget(line);
    layout->addSpacing(4);

    // The line has the whole width; the header and the content keep the
    // distance of the panel from its sides.
    auto* sides = new QHBoxLayout();
    sides->setContentsMargins(kSide, 0, kSide, 0);
    header_ = new SectionHeader(title, this);
    sides->addWidget(header_);
    layout->addLayout(sides);

    body_ = new QWidget(this);
    body_layout_ = new QVBoxLayout(body_);
    body_layout_->setContentsMargins(kSide + kChevronRoom, 2, kSide, 12);
    body_layout_->setSpacing(8);
    layout->addWidget(body_);

    connect(header_, &QAbstractButton::toggled, body_, &QWidget::setVisible);
    connect(header_, &QAbstractButton::clicked, this,
            [this] { Q_EMIT expanded_changed(header_->isChecked()); });
}

void Section::set_summary(const QString& summary)
{
    header_->set_summary(summary);
}

void Section::set_expanded(bool expanded)
{
    header_->setChecked(expanded);
}

} // namespace vss::gui
