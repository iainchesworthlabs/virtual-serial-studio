//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "flows/decode_dialog.hpp"

#include "backend/canvas_edit.hpp"
#include "support/bundle_settings_form.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"
#include "widgets/notes.hpp"

#include <QApplication>
#include <QFontMetrics>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace vss::gui
{
namespace
{

/// The index of a protocol in the choices, or -1 for a heading.
constexpr int kChoiceRole = Qt::UserRole;
/// The second line of a row.
constexpr int kDetailRole = Qt::UserRole + 1;
/// The family of a row of the family list; empty for all of them.
constexpr int kFamilyRole = Qt::UserRole + 2;
/// A short text at the end of a row, such as how many protocols there are.
constexpr int kCountRole = Qt::UserRole + 3;

constexpr int kRowPadding = 10;

/// A row of either list: a name, what it is for under it, and a number at the
/// end of the line. A heading is a small line of its own.
class RowDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem& option,
                   const QModelIndex& index) const override
    {
        const Theme& theme = Theme::instance();
        const int caption =
            QFontMetrics(theme.font(text_style::caption)).height();
        const int body = QFontMetrics(theme.font(text_style::label)).height();
        const int width = option.rect.width();
        if (is_heading(index))
            return {width, caption + 14};
        if (index.data(kDetailRole).toString().isEmpty())
            return {width, std::max(32, body + 12)};
        return {width, body + caption + 14};
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override
    {
        const Theme& theme = Theme::instance();
        const bool enabled = (option.state & QStyle::State_Enabled) != 0;
        const bool selected = (option.state & QStyle::State_Selected) != 0;
        const bool hovered =
            enabled && (option.state & QStyle::State_MouseOver) != 0;
        const int start = static_cast<int>(
            QStyle::visualAlignment(option.direction, Qt::AlignLeft) |
            Qt::AlignVCenter);
        const int end = static_cast<int>(
            QStyle::visualAlignment(option.direction, Qt::AlignRight) |
            Qt::AlignVCenter);
        QRect inside = option.rect.adjusted(kRowPadding, 0, -kRowPadding, 0);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);

        if (is_heading(index))
        {
            const QFont font = semibold(theme.font(text_style::caption));
            painter->setFont(font);
            painter->setPen(theme.colour(colour_role::ink2));
            inside.setTop(inside.top() + 6);
            painter->drawText(inside, start,
                              QFontMetrics(font).elidedText(
                                  index.data(Qt::DisplayRole).toString(),
                                  Qt::ElideRight, inside.width()));
            painter->restore();
            return;
        }

        const QString count = index.data(kCountRole).toString();
        const QString detail = index.data(kDetailRole).toString();
        if (selected || hovered)
        {
            const qreal radius = theme.radius(QStringLiteral("inner"));
            const QRectF tile = QRectF(option.rect).adjusted(1, 1, -1, -1);
            painter->setPen(Qt::NoPen);
            painter->setBrush(theme.colour(selected ? colour_role::accentSoft
                                                    : colour_role::hover));
            painter->drawRoundedRect(tile, radius, radius);
            // The chosen protocol has an outline as well as a ground.
            if (selected && !detail.isEmpty())
            {
                painter->setBrush(Qt::NoBrush);
                painter->setPen(theme.colour(colour_role::accent));
                painter->drawRoundedRect(tile, radius, radius);
            }
            if (selected && (option.state & QStyle::State_HasFocus) != 0)
            {
                painter->setBrush(Qt::NoBrush);
                painter->setPen(QPen(theme.colour(colour_role::focus), 2));
                painter->drawRoundedRect(tile, radius, radius);
            }
        }

        // A family is in plain type until it is the chosen one.
        const QFont name_font = theme.font(
            count.isEmpty() || selected ? text_style::label : text_style::body);
        const QFont small = theme.font(text_style::caption);
        QRect name_rect = inside;
        if (!count.isEmpty())
        {
            const int width = QFontMetrics(small).horizontalAdvance(count) + 8;
            QRect at_end = inside;
            at_end.setLeft(at_end.right() - width);
            painter->setFont(small);
            painter->setPen(theme.colour(colour_role::ink2));
            painter->drawText(
                QStyle::visualRect(option.direction, inside, at_end), end,
                count);
            name_rect.setRight(name_rect.right() - width);
            name_rect = QStyle::visualRect(option.direction, inside, name_rect);
        }
        if (!detail.isEmpty())
        {
            const int body = QFontMetrics(name_font).height();
            name_rect.setTop(option.rect.top() + 6);
            name_rect.setHeight(body);
            QRect detail_rect = inside;
            detail_rect.setTop(name_rect.bottom() + 2);
            detail_rect.setHeight(QFontMetrics(small).height());
            painter->setFont(small);
            painter->setPen(theme.colour(colour_role::ink2));
            painter->drawText(detail_rect, start,
                              QFontMetrics(small).elidedText(
                                  detail, Qt::ElideRight, detail_rect.width()));
        }
        painter->setFont(name_font);
        painter->setPen(theme.colour(!enabled ? colour_role::disabledText
                                     : selected && detail.isEmpty()
                                         ? colour_role::accentText
                                         : colour_role::ink));
        painter->drawText(name_rect, start,
                          QFontMetrics(name_font).elidedText(
                              index.data(Qt::DisplayRole).toString(),
                              Qt::ElideRight, name_rect.width()));
        painter->restore();
    }

private:
    static bool is_heading(const QModelIndex& index)
    {
        return index.data(kChoiceRole).isValid() &&
               index.data(kChoiceRole).toInt() < 0;
    }
};

/// From this width the families have a column of their own.
constexpr int kThreeColumns = 800;

QListWidget* make_list(const QString& object_name,
                       const QString& accessible_name, QWidget* parent)
{
    auto* list = new QListWidget(parent);
    list->setObjectName(object_name);
    list->setAccessibleName(accessible_name);
    list->setItemDelegate(new RowDelegate(list));
    list->setMouseTracking(true);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setResizeMode(QListView::Adjust);
    return list;
}

QLabel* make_text(const QString& object_name, text_style style, bool muted,
                  QWidget* parent)
{
    auto* label = new QLabel(parent);
    label->setObjectName(object_name);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setFont(Theme::instance().font(style));
    if (muted)
        label->setProperty("muted", true);
    return label;
}

plugin_bundle_section_view section_of(std::vector<plugin_setting_view> settings)
{
    plugin_bundle_section_view section;
    section.settings = std::move(settings);
    return section;
}

/// The official plugin whose protocols belong to no one field, such as Modbus.
bool is_general(const support::decoder_choice& choice)
{
    return choice.official &&
           choice.plugin_id ==
               QLatin1String("com.virtualserialstudio.protocol");
}

/// Whether every word that was typed is in the name, the description or the
/// family of a protocol.
bool fits(const support::decoder_choice& choice, const QString& typed)
{
    const QString all = choice.type_name + QLatin1Char(' ') + choice.summary +
                        QLatin1Char(' ') + choice.description +
                        QLatin1Char(' ') + choice.plugin_name +
                        QLatin1Char(' ') + choice.type_id;
    const QStringList words = typed.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    return std::all_of(words.begin(), words.end(), [&all](const QString& word)
                       { return all.contains(word, Qt::CaseInsensitive); });
}

} // namespace

QString DecodeDialog::family_name(const QString& plugin_name) const
{
    const bool general = std::any_of(
        question_.choices.begin(), question_.choices.end(),
        [&plugin_name](const support::decoder_choice& each)
        { return each.plugin_name == plugin_name && is_general(each); });
    return general ? tr("General") : plugin_name;
}

DecodeDialog::DecodeDialog(decode_question question, QWidget* parent)
    : FlowDialog(tr("Decode %1").arg(question.place),
                 tr("Shows the traffic as messages. Decoding only "
                    "reads. It never changes or delays the data."),
                 parent),
      question_(std::move(question))
{
    setObjectName(QStringLiteral("decodeDialog"));
    std::stable_partition(question_.choices.begin(), question_.choices.end(),
                          is_general);
    use_columns(question_.line.isEmpty()
                    ? QString()
                    : tr("Port set to %1").arg(question_.line));
    if (!question_.current.isEmpty())
        drafts_.insert(question_.current, question_.current_values);

    build_columns();

    auto* cancel = add_footer_button(tr("Cancel"), QStringLiteral("outline"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    auto* start =
        add_footer_button(tr("Start decoding"), QStringLiteral("primary"));
    connect(start, &QPushButton::clicked, this, &QDialog::accept);

    fill_families();
    fill_protocols();
    if (!question_.current.isEmpty())
        select(question_.current);

    finish_layout(680);
    // The lists use the whole height: the room that keeps a short body at the
    // top is not wanted here.
    body_layout()->setStretch(body_layout()->count() - 1, 0);
    // Three columns need more room than the other dialogs, as far as the
    // screen has it.
    int width = 960;
    if (const QScreen* screen = parentWidget() != nullptr
                                    ? parentWidget()->screen()
                                    : QGuiApplication::primaryScreen())
        width = std::min(
            width, std::max(480, screen->availableGeometry().width() - 80));
    resize(width, height());
    family_side_->setVisible(width >= kThreeColumns && many_families_);
    focus_first(search_);
}

void DecodeDialog::resizeEvent(QResizeEvent* event)
{
    FlowDialog::resizeEvent(event);
    // On a narrow window the families are the headings of the list only.
    const bool wide = event->size().width() >= kThreeColumns;
    if (!wide && families_->currentRow() > 0)
        families_->setCurrentRow(0);
    family_side_->setVisible(wide && many_families_);
}

// The families on the left, the protocols in the middle and what is chosen on
// the right.
void DecodeDialog::build_columns()
{
    auto* columns = new QHBoxLayout();
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(0);
    const auto add_line = [](QBoxLayout* layout, QWidget* parent, bool upright)
    {
        auto* line = new QFrame(parent);
        line->setProperty("divider", true);
        if (upright)
            line->setFixedWidth(1);
        else
            line->setFixedHeight(1);
        layout->addWidget(line);
    };

    // The families stand on a shaded side of the window.
    family_side_ = new QFrame(body());
    family_side_->setObjectName(QStringLiteral("decodeFamilySide"));
    family_side_->setProperty("side", true);
    family_side_->setFixedWidth(204);
    auto* side = new QHBoxLayout(family_side_);
    side->setSpacing(8);
    families_ = make_list(QStringLiteral("decodeFamilies"),
                          tr("Families of protocols"), family_side_);
    auto* inner = new QVBoxLayout();
    inner->setContentsMargins(0, 12, 0, 8);
    inner->addWidget(families_);
    side->addLayout(inner, 1);
    add_line(side, family_side_, true);
    side->setContentsMargins(8, 0, 0, 0);
    columns->addWidget(family_side_);

    // The search field stands over the protocols of the chosen family.
    auto* middle = new QVBoxLayout();
    middle->setContentsMargins(0, 12, 0, 0);
    middle->setSpacing(8);
    auto* finder = new QHBoxLayout();
    finder->setContentsMargins(12, 0, 12, 0);
    search_ = new QLineEdit(body());
    search_->setObjectName(QStringLiteral("decodeSearch"));
    search_->setPlaceholderText(tr("Find a protocol, device or standard"));
    search_->setAccessibleName(tr("Find a protocol"));
    search_->setClearButtonEnabled(true);
    search_->installEventFilter(this);
    finder->addWidget(search_);
    middle->addLayout(finder);
    auto* rows = new QVBoxLayout();
    rows->setContentsMargins(8, 0, 4, 0);
    protocols_ =
        make_list(QStringLiteral("decodeProtocols"), tr("Protocols"), body());
    protocols_->setMinimumWidth(240);
    rows->addWidget(protocols_, 1);
    // Takes the place of the list when the search finds nothing.
    none_ =
        make_text(QStringLiteral("decodeNone"), text_style::body, true, body());
    none_->setText(
        question_.can_work_out
            ? tr("No protocol has that name. Try the device or the standard, "
                 "or work it out from the traffic.")
            : tr("No protocol has that name. Try the device or the "
                 "standard."));
    none_->setAlignment(Qt::AlignTop | Qt::AlignLeading);
    none_->setContentsMargins(10, 8, 10, 0);
    none_->hide();
    rows->addWidget(none_, 1);
    middle->addLayout(rows, 1);
    if (question_.can_work_out)
    {
        add_line(middle, body(), false);
        auto* unknown = new QHBoxLayout();
        unknown->setContentsMargins(12, 2, 4, 10);
        unknown->setSpacing(8);
        auto* ask = make_text(QStringLiteral("decodeUnknown"), text_style::body,
                              true, body());
        ask->setText(tr("Protocol not known?"));
        unknown->addWidget(ask, 1);
        work_out_ = new QPushButton(tr("Work it out from the traffic"), body());
        work_out_->setObjectName(QStringLiteral("decodeWorkOut"));
        set_role(work_out_, "quiet");
        work_out_->setAutoDefault(false);
        work_out_->setCursor(Qt::PointingHandCursor);
        connect(work_out_, &QPushButton::clicked, this,
                [this]
                {
                    wants_work_out_ = true;
                    reject();
                });
        unknown->addWidget(work_out_);
        middle->addLayout(unknown);
    }
    columns->addLayout(middle, 10);
    add_line(columns, body(), true);

    // The settings differ from protocol to protocol, so this side scrolls.
    auto* scroll = new QScrollArea(body());
    scroll->setObjectName(QStringLiteral("decodeDetails"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setFocusPolicy(Qt::NoFocus);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumWidth(240);
    details_ = new QWidget(scroll);
    auto* right = new QVBoxLayout(details_);
    right->setContentsMargins(20, 16, 20, 16);
    right->setSpacing(8);
    name_ = make_text(QStringLiteral("decodeName"), text_style::subtitle, false,
                      details_);
    right->addWidget(name_);
    description_ = make_text(QStringLiteral("decodeDescription"),
                             text_style::body, true, details_);
    right->addWidget(description_);
    note_ = new NoteBanner(details_);
    note_->setObjectName(QStringLiteral("decodeNote"));
    note_->set_kind(NoteBanner::kind::warn);
    note_->hide();
    right->addWidget(note_);
    settings_title_ = make_text(QStringLiteral("decodeSettingsTitle"),
                                text_style::heading, false, details_);
    settings_title_->setText(tr("Settings"));
    right->addWidget(settings_title_);
    hint_ = make_text(QStringLiteral("decodeHint"), text_style::caption, true,
                      details_);
    right->addWidget(hint_);
    right->addStretch(1);
    scroll->setWidget(details_);
    columns->addWidget(scroll, 9);
    body_layout()->addLayout(columns, 1);

    // Connected last: filling a list needs all three columns.
    connect(families_, &QListWidget::currentItemChanged, this,
            [this] { fill_protocols(); });
    connect(search_, &QLineEdit::textChanged, this,
            [this] { fill_protocols(); });
    connect(protocols_, &QListWidget::currentItemChanged, this,
            [this] { show_details(); });
    connect(protocols_, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem* item)
            {
                if (listed_choice(item) >= 0 && start_button()->isEnabled())
                    accept();
            });
}

void DecodeDialog::fill_families()
{
    const QSignalBlocker blocker(families_);
    QMap<QString, int> counts;
    QStringList order;
    for (const support::decoder_choice& each : question_.choices)
    {
        if (!counts.contains(each.plugin_name))
            order << each.plugin_name;
        ++counts[each.plugin_name];
    }
    // The protocols of no one field come first.
    if (const auto general =
            std::find_if(question_.choices.begin(), question_.choices.end(),
                         [](const support::decoder_choice& each)
                         { return is_general(each); });
        general != question_.choices.end())
    {
        order.removeAll(general->plugin_name);
        order.prepend(general->plugin_name);
    }
    const auto add =
        [this](const QString& text, const QString& family, int count)
    {
        auto* item = new QListWidgetItem(text, families_);
        item->setData(kFamilyRole, family);
        item->setData(kCountRole, QString::number(count));
        item->setData(Qt::AccessibleTextRole,
                      tr("%1, %n protocol(s)", nullptr, count).arg(text));
        item->setToolTip(text);
    };
    add(tr("All protocols"), QString(),
        static_cast<int>(question_.choices.size()));
    for (const QString& each : order)
        add(family_name(each), each, counts.value(each));
    families_->setCurrentRow(0);
    // One family is no choice.
    many_families_ = order.size() > 1;
    family_side_->setVisible(many_families_);
}

void DecodeDialog::add_heading(const QString& text)
{
    auto* item = new QListWidgetItem(text, protocols_);
    item->setData(kChoiceRole, -1);
    item->setFlags(Qt::NoItemFlags);
}

void DecodeDialog::add_protocol(std::size_t index)
{
    const support::decoder_choice& choice = question_.choices[index];
    auto* item = new QListWidgetItem(choice.type_name, protocols_);
    // A disabled row says why where its description would be.
    const QString line =
        choice.summary.isEmpty() ? choice.description : choice.summary;
    const QString detail = choice.usable ? line : choice.reason;
    item->setData(kChoiceRole, static_cast<int>(index));
    item->setData(kDetailRole, detail);
    item->setData(Qt::AccessibleDescriptionRole, detail);
    item->setToolTip(choice.usable ? choice.description : choice.reason);
    if (!choice.usable)
        item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
}

void DecodeDialog::fill_protocols()
{
    const QString typed = search_->text().trimmed();
    const QListWidgetItem* family_item = families_->currentItem();
    const QString family = family_item == nullptr
                               ? QString()
                               : family_item->data(kFamilyRole).toString();
    const QString before = shown_key_;
    {
        const QSignalBlocker blocker(protocols_);
        protocols_->clear();
        // Those used before come first, and only there: a protocol that is
        // listed twice reads as two.
        std::vector<bool> listed(question_.choices.size(), false);
        if (family.isEmpty() && typed.isEmpty())
        {
            bool heading = false;
            for (const QString& key : question_.used_before)
            {
                for (std::size_t at = 0; at < question_.choices.size(); ++at)
                {
                    if (listed[at] ||
                        support::decoder_key(question_.choices[at]) != key)
                        continue;
                    if (!heading)
                        add_heading(tr("Used before"));
                    heading = true;
                    add_protocol(at);
                    listed[at] = true;
                }
            }
        }
        QString under;
        for (std::size_t at = 0; at < question_.choices.size(); ++at)
        {
            const support::decoder_choice& each = question_.choices[at];
            if (listed[at] ||
                (!family.isEmpty() && each.plugin_name != family) ||
                !fits(each, typed))
                continue;
            if (family.isEmpty() && each.plugin_name != under)
            {
                under = each.plugin_name;
                add_heading(family_name(under));
            }
            add_protocol(at);
        }
        protocols_->setCurrentItem(nullptr);
    }
    const bool any = protocols_->count() > 0;
    protocols_->setVisible(any);
    none_->setVisible(!any);
    // Stay on what was chosen when it is still listed, or go to the first
    // that can be used.
    if (!before.isEmpty() && select(before))
        return;
    for (int row = 0; row < protocols_->count(); ++row)
    {
        if ((protocols_->item(row)->flags() & Qt::ItemIsEnabled) != 0)
        {
            protocols_->setCurrentRow(row);
            break;
        }
    }
    show_details();
}

int DecodeDialog::listed_choice(const QListWidgetItem* item) const
{
    if (item == nullptr)
        return -1;
    const int index = item->data(kChoiceRole).toInt();
    return index < static_cast<int>(question_.choices.size()) ? index : -1;
}

bool DecodeDialog::select(const QString& key)
{
    for (int row = 0; row < protocols_->count(); ++row)
    {
        QListWidgetItem* item = protocols_->item(row);
        const int index = listed_choice(item);
        if (index < 0 || (item->flags() & Qt::ItemIsEnabled) == 0 ||
            support::decoder_key(
                question_.choices[static_cast<std::size_t>(index)]) != key)
            continue;
        protocols_->setCurrentItem(item);
        protocols_->scrollToItem(item);
        show_details();
        return true;
    }
    return false;
}

const support::decoder_choice* DecodeDialog::chosen() const
{
    const int index = listed_choice(protocols_->currentItem());
    if (index < 0 || !question_.choices[static_cast<std::size_t>(index)].usable)
        return nullptr;
    return &question_.choices[static_cast<std::size_t>(index)];
}

QMap<QString, QString> DecodeDialog::values() const
{
    const support::decoder_choice* choice = chosen();
    if (choice == nullptr || form_ == nullptr)
        return {};
    return support::values_that_differ(
        choice->settings, instance_values_from_params(form_->settings_json()));
}

void DecodeDialog::keep_draft()
{
    if (form_ != nullptr && !shown_key_.isEmpty())
        drafts_.insert(shown_key_,
                       instance_values_from_params(form_->settings_json()));
}

void DecodeDialog::show_details()
{
    const support::decoder_choice* choice = chosen();
    const QString key =
        choice == nullptr ? QString() : support::decoder_key(*choice);
    if (!key.isEmpty() && key == shown_key_ && form_ != nullptr)
        return;
    keep_draft();
    // A search that finds nothing keeps the last choice in mind, so that
    // clearing it goes back there.
    if (!key.isEmpty())
        shown_key_ = key;
    if (form_ != nullptr)
    {
        form_->hide();
        form_->setParent(nullptr);
        form_->deleteLater();
        form_ = nullptr;
    }

    name_->setVisible(choice != nullptr);
    description_->setVisible(choice != nullptr &&
                             !choice->description.isEmpty());
    if (choice == nullptr)
        set_footer_text({});
    settings_title_->setVisible(choice != nullptr);
    hint_->setVisible(choice != nullptr);
    // Nothing can be started: say why for the first, which is why the rest
    // cannot be either when their plugins are off or need a licence.
    const bool say_why = choice == nullptr && protocols_->count() > 0;
    note_->setVisible(say_why);
    if (say_why)
    {
        const QString reason = question_.choices.front().reason;
        note_->set_text(reason.isEmpty() ? tr("Not available in this build")
                                         : reason);
    }
    if (choice != nullptr)
    {
        name_->setText(choice->type_name);
        description_->setText(choice->description);
        set_footer_text(
            choice->official
                ? tr("From the official plugin %1.").arg(choice->plugin_name)
                : tr("From the plugin %1.").arg(choice->plugin_name));
        const QMap<QString, QString> draft = drafts_.value(key);
        form_ = new support::BundleSettingsForm(
            section_of(support::settings_with_values(choice->settings, draft)),
            question_.places, details_);
        form_->setObjectName(QStringLiteral("decodeSettings"));
        auto* right = qobject_cast<QVBoxLayout*>(details_->layout());
        right->insertWidget(right->indexOf(hint_), form_);
        connect(form_, &support::BundleSettingsForm::changed, this,
                [this] { update_start(); });
        settings_title_->setVisible(!form_->empty());
    }
    update_start();
}

void DecodeDialog::update_start()
{
    if (start_button() == nullptr)
        return;
    const support::decoder_choice* choice = chosen();
    const QString missing = form_ == nullptr ? QString() : form_->missing();
    set_primary_enabled(choice != nullptr && missing.isEmpty());
    if (choice == nullptr)
    {
        set_primary_text(tr("Start decoding"));
        return;
    }
    // A long name does not make the button wider than its dialog.
    const QString text = tr("Decode as %1").arg(choice->type_name);
    start_button()->setText(
        QFontMetrics(start_button()->font())
            .elidedText(text, Qt::ElideRight, 280)
            .replace(QLatin1Char('&'), QLatin1String("&&")));
    start_button()->setAccessibleName(text);
    if (!missing.isEmpty())
        hint_->setText(
            tr("%1 must be given before it can start.").arg(missing));
    else
        hint_->setText(form_->empty()
                           ? tr("This protocol has no settings.")
                           : tr("You can change these later from the "
                                "Inspector."));
}

bool DecodeDialog::eventFilter(QObject* watched, QEvent* event)
{
    // Down goes from the search to the list, as in any list with a filter.
    if (watched == search_ && event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Down &&
        protocols_->isVisible())
    {
        protocols_->setFocus(Qt::TabFocusReason);
        return true;
    }
    return FlowDialog::eventFilter(watched, event);
}

// -- the settings of a decoder that runs --------------------------------------

DecoderSettingsDialog::DecoderSettingsDialog(
    const QString& name, const QString& place,
    std::vector<plugin_setting_view> settings,
    const QMap<QString, QString>& current, const QStringList& places,
    QWidget* parent)
    : FlowDialog(tr("Settings of %1").arg(name),
                 tr("For %1. It starts again with the new settings, and what "
                    "it found so far is cleared.")
                     .arg(place),
                 parent),
      settings_(std::move(settings))
{
    setObjectName(QStringLiteral("decoderSettingsDialog"));
    form_ = new support::BundleSettingsForm(
        section_of(support::settings_with_values(settings_, current)), places,
        body());
    form_->setObjectName(QStringLiteral("decodeSettings"));
    body_layout()->addWidget(form_);
    body_layout()->addStretch(1);
    auto* cancel = add_footer_button(tr("Cancel"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    auto* save = add_footer_button(tr("Save"), QStringLiteral("primary"));
    connect(save, &QPushButton::clicked, this, &QDialog::accept);
    const auto update = [this]
    { set_primary_enabled(form_->missing().isEmpty()); };
    connect(form_, &support::BundleSettingsForm::changed, this, update);
    update();
    finish_layout(520);
    if (!form_->controls().isEmpty())
        focus_first(form_->controls().front());
}

QMap<QString, QString> DecoderSettingsDialog::values() const
{
    return support::values_that_differ(
        settings_, instance_values_from_params(form_->settings_json()));
}

} // namespace vss::gui
