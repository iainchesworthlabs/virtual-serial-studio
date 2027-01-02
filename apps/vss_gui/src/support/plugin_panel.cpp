//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "support/plugin_panel.hpp"

#include "support/analysis_strip.hpp"

#include "support/plugin_text.hpp"
#include "support/plugin_widgets.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"
#include "widgets/dialogs.hpp"
#include "widgets/notes.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QSpacerItem>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace vss::gui::support
{
namespace
{

/// How long a text or a number rests before it is sent.
constexpr int kPauseMs = 400;
/// The least height of a control, so that a target is at least 24 pixels.
constexpr int kControlHeight = 28;
/// The least width of a group that stands beside another, as a column. A
/// group with a list wants two.
constexpr int kColumnWidth = 280;
/// The card of a finding, and the rows of a table of numbers.
constexpr int kCardWidth = 268;
constexpr int kNumberRowHeight = 35;
/// The share of a column's spare height that a list gets, where the space at
/// the column's end gets one.
constexpr int kListStretch = 100;
/// A bound a number does not state.
constexpr double kUnbounded = 1.0e12;

/// A note keeps the line breaks the plugin wrote, and each line is made
/// breakable on its own.
QString note_text(const QString& text)
{
    QStringList lines;
    for (const QString& line : text.split(QLatin1Char('\n')))
        lines << wrappable_text(line);
    return lines.join(QLatin1Char('\n'));
}

const char* role_name(plugin_action_role role)
{
    switch (role)
    {
    case plugin_action_role::primary:
        return "primary";
    case plugin_action_role::quiet:
        return "quiet";
    case plugin_action_role::danger:
        return "danger";
    case plugin_action_role::normal:
        break;
    }
    return "secondary";
}

QString shape_token(const QString& kind, const QString& id,
                    const QString& group, const QString& extra = {})
{
    return kind + QLatin1Char('|') + id + QLatin1Char('|') + group +
           QLatin1Char('|') + extra;
}

QStringList checked_names(const QListWidget* list)
{
    QStringList out;
    for (int each = 0; each < list->count(); ++each)
    {
        const QListWidgetItem* entry = list->item(each);
        if (entry->checkState() == Qt::Checked)
            out << entry->data(Qt::UserRole).toString();
    }
    return out;
}

/// Whether the row of a cell is one to look at first.
constexpr int kAttentionRole = Qt::UserRole + 1;

/// Draws the ground of a row that is marked, which the style sheet of a table
/// leaves out.
class MarkedDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override
    {
        // The colour is asked for here, so that it follows the theme.
        if (index.data(kAttentionRole).toBool() &&
            (option.state & QStyle::State_Selected) == 0)
            painter->fillRect(option.rect,
                              Theme::instance().colour(colour_role::amberSoft));
        QStyledItemDelegate::paint(painter, option, index);
    }
};

/// The table of a list. It is as high as its rows need: a short list leaves no
/// empty rows, a long one asks for `kUsualRows` and takes more when the panel
/// has room.
class PanelTable final : public QTableWidget
{
public:
    PanelTable(int columns, QWidget* parent) : QTableWidget(0, columns, parent)
    {
        setShowGrid(false);
        setItemDelegate(new MarkedDelegate(this));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        connect(horizontalScrollBar(), &QScrollBar::rangeChanged, this,
                [this] { fit(); });
        connect(horizontalHeader(), &QHeaderView::sectionResized, this,
                [this](int column, int, int)
                {
                    // The last column follows the width of the table.
                    if (!sizing_columns_ && column + 1 < columnCount())
                        chosen_widths_.insert(column);
                });
        fit();
    }

    /// Makes the columns as wide as what they hold, up to a limit. The last
    /// column takes the rest. With `again`, a list of a new shape starts from
    /// nothing. Without it, a column only grows, so that values that change
    /// do not move the table, and keeps the width that a person has dragged.
    void fit_columns(bool again)
    {
        const QScopedValueRollback sizing(sizing_columns_, true);
        if (again)
            chosen_widths_.clear();
        const int widest = fontMetrics().averageCharWidth() * 40;
        for (int column = 0; column + 1 < columnCount(); ++column)
        {
            if (chosen_widths_.contains(column))
                continue;
            const int wanted =
                std::min(std::max(sizeHintForColumn(column),
                                  horizontalHeader()->sectionSizeHint(column)),
                         widest);
            wanted_.resize(static_cast<std::size_t>(columnCount()), 0);
            int& least = wanted_[static_cast<std::size_t>(column)];
            least = again ? wanted : std::max(least, wanted);
            setColumnWidth(column, least);
        }
        spread();
    }

    /// A table of numbers takes the whole width: what is left over goes to
    /// every column, so that a number is not far from the next one.
    void set_spread(bool spread) { spread_ = spread; }

    QSize sizeHint() const override
    {
        return {QTableWidget::sizeHint().width(), height_of(kUsualRows)};
    }

    /// Settles the least and the greatest height, after the rows changed.
    void fit()
    {
        setMinimumHeight(height_of(kLeastRows));
        setMaximumHeight(height_of(rowCount()));
        updateGeometry();
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QTableWidget::resizeEvent(event);
        const QScopedValueRollback sizing(sizing_columns_, true);
        spread();
    }

private:
    void spread()
    {
        if (!spread_ || !chosen_widths_.isEmpty() || wanted_.empty() ||
            wanted_.size() != static_cast<std::size_t>(columnCount()))
            return;
        const int last = columnCount() - 1;
        int used = std::max(sizeHintForColumn(last),
                            horizontalHeader()->sectionSizeHint(last));
        for (int column = 0; column < last; ++column)
            used += wanted_[static_cast<std::size_t>(column)];
        const int more =
            std::max(0, viewport()->width() - used) / columnCount();
        for (int column = 0; column < last; ++column)
            setColumnWidth(column,
                           wanted_[static_cast<std::size_t>(column)] + more);
    }

    static constexpr int kLeastRows = 4;
    static constexpr int kUsualRows = 12;

    /// The height that shows the first `rows` rows, or all when there are
    /// fewer, with the headings and a scroll bar that is needed.
    int height_of(int rows) const
    {
        int height = 2 * frameWidth() + horizontalHeader()->sizeHint().height();
        for (int row = 0; row < std::min(rows, rowCount()); ++row)
            height += rowHeight(row);
        const QScrollBar* bar = horizontalScrollBar();
        if (bar->maximum() > bar->minimum())
            height += bar->sizeHint().height();
        return height;
    }

    bool sizing_columns_ = false;
    bool spread_ = false;
    std::vector<int> wanted_; ///< the least width of each column
    QSet<int> chosen_widths_; ///< the columns that a person has dragged
};

} // namespace

QString PluginPanel::key(item::kind what, const QString& id)
{
    return QString::number(static_cast<int>(what)) + QLatin1Char(':') + id;
}

QString PluginPanel::item_key_of(const QWidget* widget)
{
    for (const QWidget* at = widget; at != nullptr; at = at->parentWidget())
    {
        const QVariant mark = at->property("itemKey");
        if (mark.isValid())
            return mark.toString();
    }
    return {};
}

PluginPanel::PluginPanel(PluginBackend& backend, QString plugin_id,
                         QString panel_id, QWidget* parent)
    : QWidget(parent), backend_(backend), plugin_id_(std::move(plugin_id)),
      panel_id_(std::move(panel_id))
{
    setObjectName(QStringLiteral("pluginPanel"));
    build_frame();
    connect(&backend_, &PluginBackend::snapshot_changed, this,
            [this] { refresh(); });
    refresh();
}

void PluginPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    arrange_groups();
}

void PluginPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (!stale_)
        return;
    stale_ = false;
    draw();
    update_availability();
}

PluginPanel::~PluginPanel()
{
    // The widgets go first, while the members they call back into are there:
    // a field that loses the focus as it is deleted says it was left.
    applying_ = true;
    delete scroll_;
    scroll_ = nullptr;
}

void PluginPanel::build_frame()
{
    // The dock's title bar names the panel, so the page starts with one line:
    // whose words these are, what the panel is for, and a way to the plugin's
    // page. The content gets the rest of the height.
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(8, 6, 8, 6);
    outer->setSpacing(6);

    head_ = new QHBoxLayout();
    head_->setSpacing(8);
    // The title stays for the tests and the screen reader's name of the page,
    // but is not drawn: the tab already shows it.
    heading_ = make_plain_label({}, this, text_style::subtitle, true);
    heading_->setObjectName(QStringLiteral("panelHeading"));
    heading_->hide();
    from_ = make_muted_label({}, this, text_style::caption, true);
    from_->setObjectName(QStringLiteral("panelPlugin"));
    head_->addWidget(from_, 0, Qt::AlignVCenter);
    about_ = make_muted_label({}, this, text_style::caption, true);
    about_->setObjectName(QStringLiteral("panelAbout"));
    about_->hide();
    head_->addWidget(about_, 1, Qt::AlignVCenter);
    configure_ = new QPushButton(
        QCoreApplication::translate("PluginPanel", "Configure"), this);
    configure_->setObjectName(QStringLiteral("panelConfigure"));
    configure_->setAutoDefault(false);
    configure_->setCursor(Qt::PointingHandCursor);
    set_role(configure_, "quiet");
    connect(configure_, &QPushButton::clicked, this,
            [this] { Q_EMIT plugins_requested(plugin_id_); });
    head_->addWidget(configure_, 0, Qt::AlignVCenter);
    outer->addLayout(head_);

    notice_ = make_plain_note(this);
    notice_->setObjectName(QStringLiteral("panelNotice"));
    notice_->set_kind(NoteBanner::kind::warn);
    notice_->hide();
    outer->addWidget(notice_);

    scroll_ = new QScrollArea(this);
    scroll_->setObjectName(QStringLiteral("panelScroll"));
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setFocusPolicy(Qt::NoFocus);
    content_ = new QWidget(scroll_);
    content_layout_ = new QBoxLayout(QBoxLayout::TopToBottom, content_);
    content_layout_->setContentsMargins(0, 0, 0, 0);
    scroll_->setWidget(content_);
    outer->addWidget(scroll_, 1);

    progress_ = new QProgressBar(this);
    progress_->setObjectName(QStringLiteral("panelProgress"));
    progress_->setRange(0, 1000);
    progress_->setTextVisible(false);
    progress_->setAccessibleName(
        QCoreApplication::translate("PluginPanel", "Progress"));
    progress_->hide();
    outer->addWidget(progress_);

    status_ = make_plain_label({}, this, text_style::body, true);
    status_->setObjectName(QStringLiteral("panelStatus"));
    status_->hide();
    foot_ = new QHBoxLayout();
    foot_->setSpacing(8);
    foot_->addWidget(status_, 1);
    outer->addLayout(foot_);
}

void PluginPanel::set_tool_layout(bool tool)
{
    if (tool_layout_ == tool)
        return;
    tool_layout_ = tool;
    // The row with the port and the switch says what the panel is for. Whose
    // words the rest are stands at the bottom then.
    if (tool)
        foot_->addWidget(from_, 0, Qt::AlignBottom);
    else
        head_->insertWidget(0, from_, 0, Qt::AlignVCenter);
    about_->setVisible(!tool && !description_.isEmpty());
    configure_->setVisible(!tool);
}

// -- reading the view ---------------------------------------------------------

void PluginPanel::refresh()
{
    const plugin_snapshot_ptr snapshot = backend_.snapshot();
    if (!snapshot)
        return;
    take_view(*snapshot);
}

void PluginPanel::take_view(const plugin_snapshot& snapshot)
{
    const plugin_view* plugin = nullptr;
    for (const plugin_view& each : snapshot.plugins)
    {
        if (each.id == plugin_id_ &&
            (plugin == nullptr || plugin->state == plugin_state::not_used))
            plugin = &each;
    }
    const plugin_panel_decl* panel = nullptr;
    if (plugin != nullptr)
    {
        for (const plugin_panel_decl& each : plugin->panels)
        {
            if (each.id == panel_id_)
                panel = &each;
        }
    }
    present_ = panel != nullptr;
    state_ = plugin != nullptr ? plugin->state : plugin_state::not_installed;
    usable_ = present_ && state_ == plugin_state::available;
    if (plugin != nullptr)
        plugin_name_ = plain_text(plugin->name);
    if (panel != nullptr)
    {
        title_text_ = plain_text(panel->title);
        description_ = plain_text(panel->description);
    }
    refused_ = panel != nullptr ? plain_text(panel->refused) : QString();
    heading_->setText(wrappable_text(title_text_));
    from_->setText(
        wrappable_text(QCoreApplication::translate("PluginPanel", "From %1")
                           .arg(plugin_name_)));
    from_->setAccessibleName(
        QCoreApplication::translate("PluginPanel", "From the plugin %1")
            .arg(plugin_name_));
    heading_->setAccessibleName(title_text_);
    configure_->setToolTip(
        QCoreApplication::translate("PluginPanel",
                                    "Open the settings of %1 in Plugins")
            .arg(plugin_name_));
    configure_->setAccessibleName(
        QCoreApplication::translate("PluginPanel", "Configure %1")
            .arg(plugin_name_));
    configure_->setEnabled(present_);
    about_->setText(wrappable_text(description_));
    about_->setVisible(!tool_layout_ && !description_.isEmpty());
    setAccessibleName(
        QCoreApplication::translate("PluginPanel", "%1, panel of the plugin %2")
            .arg(title_text_, plugin_name_));

    update_strip(snapshot, plugin, panel);
    // A tool with the name of its plugin has said whose words these are. This
    // is settled once for each update: a line that is shown and hidden again
    // takes room from the contents for a moment, which is seen as a flicker.
    const bool said = tool_layout_ && strip_ != nullptr &&
                      strip_->tool_name() == plugin_name_;
    from_->setVisible(!plugin_name_.isEmpty() && !said);

    const bool had_view = has_view_;
    const bool changed =
        panel != nullptr && (!had_view || view_ != panel->view);
    if (panel != nullptr && panel->has_view)
    {
        has_view_ = true;
        if (changed || !had_view)
        {
            ++views_taken_;
            const plugin_panel_view next = panel->view;
            const bool same_shape = had_view && shape_of(next) == shape_;
            view_ = next;
            activity_ = next.activity;
            if (!isVisible())
                stale_ = true;
            else if (same_shape)
                update_in_place();
            else
                draw();
        }
    }
    else if (panel != nullptr && !had_view)
    {
        // The plugin has not sent a view yet: an empty one, so that the
        // widgets are there for the first.
        has_view_ = false;
    }
    update_availability();
}

void PluginPanel::update_strip(const plugin_snapshot& snapshot,
                               const plugin_view* plugin,
                               const plugin_panel_decl* panel)
{
    const bool tool = usable_ && plugin != nullptr && panel != nullptr &&
                      plugin->theme == plugin_theme::analyse;
    set_tool_layout(tool);
    if (!tool)
    {
        if (strip_ != nullptr)
            strip_->hide();
        return;
    }
    // The first entry for a place is the one that shows the panel for it.
    place_action_ = panel->place_actions.empty()
                        ? QString()
                        : panel->place_actions.front().id;
    if (strip_ == nullptr)
    {
        strip_ = new AnalysisStrip(backend_, plugin_id_, this);
        auto* outer = qobject_cast<QVBoxLayout*>(layout());
        outer->insertWidget(outer->indexOf(notice_), strip_);
        connect(strip_, &AnalysisStrip::place_changed, this,
                [this](const QString& place)
                {
                    if (place.isEmpty() || place == told_place_ ||
                        place_action_.isEmpty())
                        return;
                    told_place_ = place;
                    backend_.panel_event(plugin_id_, panel_id_,
                                         plugin_panel_event_kind::place,
                                         place_action_, QJsonArray{place}, {});
                });
        connect(strip_, &AnalysisStrip::settings_requested, this,
                [this](const QString& type_id, const QString& place,
                       quint64 instance) {
                    Q_EMIT tool_settings_requested(plugin_id_, type_id, place,
                                                   instance);
                });
    }
    strip_->update_from(snapshot, names_for(plugin_place_kind::any));
}

bool PluginPanel::show_tool_place(const QString& place)
{
    return strip_ != nullptr && !strip_->isHidden() &&
           strip_->show_place(place);
}

void PluginPanel::update_availability()
{
    QString text;
    if (!present_)
    {
        text = QCoreApplication::translate(
            "PluginPanel", "This panel is not available. Its plugin is not "
                           "installed or does not declare it.");
    }
    else if (!usable_)
    {
        text = QCoreApplication::translate(
                   "PluginPanel",
                   "%1 is not running, so this panel is off. Open Plugins "
                   "to start it.")
                   .arg(plugin_name_);
    }
    else if (!refused_.isEmpty())
    {
        // Without this the panel would stand still and nothing would say why.
        text = QCoreApplication::translate(
                   "PluginPanel",
                   "Studio could not show the last update from %1, so what is "
                   "here can be out of date. A newer version of the plugin may "
                   "put this right. Reason: %2")
                   .arg(plugin_name_, refused_);
    }
    else if (!has_view_)
    {
        text = QCoreApplication::translate("PluginPanel",
                                           "Waiting for %1 to show this panel.")
                   .arg(plugin_name_);
    }
    notice_->set_kind(!usable_ || !refused_.isEmpty() ? NoteBanner::kind::warn
                                                      : NoteBanner::kind::info);
    notice_->set_text(text);
    // A plugin that is not running is started in Plugins, so the note says
    // where, and the way there is a button.
    if (present_ && !usable_)
        notice_->set_action(
            QCoreApplication::translate("PluginPanel", "Plugins"),
            [this] { Q_EMIT plugins_requested(plugin_id_); });
    else
        notice_->clear_action();
    notice_->setVisible(!text.isEmpty());
    content_->setEnabled(usable_);
    status_->setText(wrappable_text(view_.status));
    // Beside a finding, the status is the last line of its card.
    status_->setVisible(has_view_ && !view_.status.isEmpty() &&
                        card_status_ == nullptr);
    if (card_status_ != nullptr)
    {
        card_status_->setText(wrappable_text(view_.status));
        card_status_->setVisible(!view_.status.isEmpty());
    }
    progress_->setVisible(has_view_ && view_.has_progress);
    if (view_.has_progress)
    {
        progress_->setValue(static_cast<int>(
            std::lround(std::clamp(view_.progress, 0.0, 1.0) * 1000.0)));
    }
    progress_->setEnabled(usable_);
    status_->setEnabled(usable_);
}

QStringList PluginPanel::shape_of(const plugin_panel_view& view) const
{
    QStringList out;
    for (const plugin_panel_control& each : view.controls)
        out << shape_token(QStringLiteral("c"), each.id, each.group,
                           QString::number(static_cast<int>(each.type)));
    for (const plugin_panel_list& each : view.lists)
    {
        QStringList columns;
        for (const plugin_panel_column& column : each.columns)
            columns << column.id;
        out << shape_token(QStringLiteral("l"), each.id, each.group,
                           columns.join(QLatin1Char(',')));
    }
    for (const plugin_panel_note& each : view.notes)
        out << shape_token(QStringLiteral("n"), each.id, each.group,
                           QStringLiteral("%1%2").arg(
                               each.mono ? QStringLiteral("m") : QString(),
                               each.finding ? QStringLiteral("f") : QString()));
    for (const plugin_panel_action& each : view.actions)
        out << shape_token(
            QStringLiteral("a"), each.id, each.group,
            each.row_list + (each.has_ask ? QStringLiteral("?") : QString()));
    return out;
}

// -- drawing ------------------------------------------------------------------

void PluginPanel::draw()
{
    // What waits to be sent is sent first: the widgets that hold it go.
    send_pending();
    ++rebuilds_;
    shape_ = shape_of(view_);

    const QString focus_key =
        content_ != nullptr && QApplication::focusWidget() != nullptr &&
                content_->isAncestorOf(QApplication::focusWidget())
            ? item_key_of(QApplication::focusWidget())
            : QString();
    const int scroll_at = scroll_->verticalScrollBar()->value();

    items_.clear();
    headings_.clear();
    groups_.clear();
    content_end_ = nullptr;
    card_ = nullptr;
    card_status_ = nullptr;
    lead_ = nullptr;
    content_ = new QWidget(scroll_);
    auto* page = new QVBoxLayout(content_);
    page->setContentsMargins(0, 0, 0, 0);
    page->setSpacing(12);
    content_layout_ = new QBoxLayout(QBoxLayout::TopToBottom);
    page->addLayout(content_layout_, 1);
    content_layout_->setContentsMargins(0, 0, 0, 0);
    content_layout_->setSpacing(8);

    struct section
    {
        QString group;
        std::vector<const plugin_panel_control*> controls;
        std::vector<const plugin_panel_list*> lists;
        std::vector<const plugin_panel_note*> notes;
        std::vector<const plugin_panel_action*> actions;
    };
    // The items that have no group come first, then each group in the order
    // of its first item.
    std::vector<section> sections;
    sections.push_back({});
    const auto section_of = [&sections](const QString& group) -> section&
    {
        if (group.isEmpty())
            return sections.front();
        for (section& each : sections)
        {
            if (each.group == group)
                return each;
        }
        sections.push_back({});
        sections.back().group = group;
        return sections.back();
    };
    for (const plugin_panel_control& each : view_.controls)
        section_of(each.group).controls.push_back(&each);
    for (const plugin_panel_list& each : view_.lists)
        section_of(each.group).lists.push_back(&each);
    for (const plugin_panel_note& each : view_.notes)
        section_of(each.group).notes.push_back(&each);
    for (const plugin_panel_action& each : view_.actions)
        section_of(each.group).actions.push_back(&each);

    bool has_strip_actions = false;
    for (const section& each : sections)
    {
        if (each.controls.empty() && each.lists.empty() && each.notes.empty() &&
            each.actions.empty())
            continue;
        QWidget* holder = nullptr;
        QVBoxLayout* layout = nullptr;
        if (each.group.isEmpty())
        {
            holder = new QWidget(content_);
            layout = new QVBoxLayout(holder);
            layout->setContentsMargins(0, 0, 0, 0);
        }
        else
        {
            auto* frame = new QFrame(content_);
            frame->setProperty("group", true);
            polish(frame);
            frame->setObjectName(QStringLiteral("panelGroup"));
            layout = new QVBoxLayout(frame);
            layout->setContentsMargins(10, 8, 10, 10);
            auto* name =
                make_plain_label(each.group, frame, text_style::heading, true);
            name->setObjectName(QStringLiteral("panelGroupName"));
            layout->addWidget(name);
            frame->setAccessibleName(plain_text(each.group));
            headings_ << plain_text(each.group);
            holder = frame;
        }
        layout->setSpacing(6);
        for (const plugin_panel_control* control : each.controls)
        {
            item made;
            made.what = item::kind::control;
            made.id = control->id;
            made.type = control->type;
            QWidget* box = make_control(*control, made);
            made.box = box;
            layout->addWidget(box);
            items_.insert(key(item::kind::control, control->id), made);
        }
        for (const plugin_panel_list* list : each.lists)
        {
            item made;
            made.what = item::kind::list;
            made.id = list->id;
            QWidget* box = make_list(*list, made);
            made.box = box;
            layout->addWidget(box, kListStretch);
            items_.insert(key(item::kind::list, list->id), made);
        }
        // The conclusion of a tool stands beside its lists, not under them.
        const bool leads = each.group.isEmpty() &&
                           std::any_of(each.notes.begin(), each.notes.end(),
                                       [](const plugin_panel_note* note)
                                       { return note->finding; });
        for (const plugin_panel_note* note : each.notes)
        {
            if (leads && note->finding && card_ == nullptr)
            {
                item made;
                made.what = item::kind::note;
                made.id = note->id;
                card_ = make_finding(*note, made);
                made.box = card_;
                items_.insert(key(item::kind::note, note->id), made);
                continue;
            }
            item made;
            made.what = item::kind::note;
            made.id = note->id;
            QWidget* box = make_note(*note, made);
            made.box = box;
            layout->addWidget(box);
            items_.insert(key(item::kind::note, note->id), made);
        }
        // The actions of a tool are in the row with its switch.
        const bool in_strip = each.group.isEmpty() && strip_ != nullptr;
        if (in_strip)
            has_strip_actions = true;
        if (!each.actions.empty())
        {
            auto* row =
                new QWidget(in_strip ? static_cast<QWidget*>(strip_) : holder);
            QLayout* flow = nullptr;
            if (in_strip)
            {
                flow = new QHBoxLayout(row);
                flow->setContentsMargins(0, 0, 0, 0);
                flow->setSpacing(8);
            }
            else
            {
                flow = new FlowLayout(nullptr, 8, 6);
                row->setLayout(flow);
            }
            for (const plugin_panel_action* action : each.actions)
            {
                item made;
                made.what = item::kind::action;
                made.id = action->id;
                made.row_list = action->row_list;
                QWidget* button = make_action(*action, made);
                made.box = button;
                flow->addWidget(button);
                items_.insert(key(item::kind::action, action->id), made);
            }
            if (in_strip)
            {
                strip_->set_actions(row);
                row->show();
            }
            else
                layout->addWidget(row);
        }
        else if (in_strip)
            strip_->set_actions(nullptr);
        if (leads)
        {
            auto* lead = new QWidget(content_);
            lead_ = new QBoxLayout(QBoxLayout::LeftToRight, lead);
            lead_->setContentsMargins(0, 0, 0, 0);
            lead_->setSpacing(20);
            lead_->addWidget(card_);
            lead_->addWidget(holder, 1);
            layout->addStretch(1);
            page->insertWidget(0, lead);
            continue;
        }
        // The space at the end grows only when the groups are columns, so
        // that the items of a short column stay at its top. The lists come
        // before it, until they show all their rows.
        auto* end =
            new QSpacerItem(0, 0, QSizePolicy::Minimum, QSizePolicy::Fixed);
        layout->addItem(end);
        layout->setStretch(layout->count() - 1, 1);
        content_layout_->addWidget(holder);
        const int room = each.lists.empty() ? 1 : 2;
        // Such as a log, whose lines should not wrap when there is room.
        const bool long_lines = std::any_of(
            each.notes.begin(), each.notes.end(),
            [](const plugin_panel_note* note) { return note->mono; });
        groups_.push_back({holder, end, room, long_lines ? 2 : room});
    }
    if (strip_ != nullptr && !has_strip_actions)
        strip_->set_actions(nullptr);
    content_end_ =
        new QSpacerItem(0, 0, QSizePolicy::Minimum, QSizePolicy::Expanding);
    content_layout_->addItem(content_end_);
    arrange_groups(true);

    // Fill every widget from the view, then put the window back as it was.
    update_in_place();
    // The old page goes now; a field that loses the focus with it says
    // nothing.
    applying_ = true;
    scroll_->setWidget(content_);
    applying_ = false;
    content_->setEnabled(usable_);
    // The scroll bar has no range until the content is laid out.
    QTimer::singleShot(0, this, [this, scroll_at]
                       { scroll_->verticalScrollBar()->setValue(scroll_at); });
    if (!focus_key.isEmpty())
    {
        const auto found = items_.constFind(focus_key);
        if (found != items_.constEnd() && found->editor != nullptr)
            found->editor->setFocus(Qt::OtherFocusReason);
    }
}

void PluginPanel::arrange_groups(bool force)
{
    if (content_layout_ == nullptr || content_end_ == nullptr)
        return;
    // A bottom pane is wide and short: groups one under another leave most of
    // its width empty and push all but the first out of sight. Each group
    // gets a column when there is room for all of them.
    int wanted = 0;
    for (const group_slot& each : groups_)
        wanted += each.weight * kColumnWidth;
    // The page's own width, less its margins: the scroll area has not been
    // resized yet when the page is.
    const QMargins margins =
        layout() != nullptr ? layout()->contentsMargins() : QMargins();
    const int room = width() - margins.left() - margins.right();
    if (lead_ != nullptr)
    {
        // The card is a column beside the lists, or above them when the panel
        // is narrow.
        const bool beside = room >= kCardWidth + 2 * kColumnWidth;
        lead_->setDirection(beside ? QBoxLayout::LeftToRight
                                   : QBoxLayout::TopToBottom);
        card_->setMinimumWidth(beside ? kCardWidth : 0);
        card_->setMaximumWidth(beside ? kCardWidth : QWIDGETSIZE_MAX);
    }
    const bool columns = groups_.size() > 1 && room >= wanted;
    if (!force && columns == in_columns_)
        return;
    in_columns_ = columns;
    content_layout_->setDirection(columns ? QBoxLayout::LeftToRight
                                          : QBoxLayout::TopToBottom);
    for (std::size_t each = 0; each < groups_.size(); ++each)
    {
        const group_slot& slot = groups_[each];
        content_layout_->setStretch(static_cast<int>(each),
                                    columns ? slot.share : 0);
        slot.end->changeSize(0, 0, QSizePolicy::Minimum,
                             columns ? QSizePolicy::Expanding
                                     : QSizePolicy::Fixed);
        if (slot.box != nullptr && slot.box->layout() != nullptr)
            slot.box->layout()->invalidate();
    }
    content_end_->changeSize(0, 0, QSizePolicy::Minimum,
                             columns ? QSizePolicy::Fixed
                                     : QSizePolicy::Expanding);
    content_layout_->setStretch(static_cast<int>(groups_.size()),
                                columns ? 0 : 1);
    content_layout_->invalidate();
}

void PluginPanel::leave_field(const QString& id)
{
    // Leaving a field that is going away is not a change.
    if (applying_)
        return;
    // A field that was typed in sends its value when the person leaves it,
    // and only when the pause timer has not sent it yet.
    const auto found = items_.constFind(key(item::kind::control, id));
    if (found != items_.constEnd() && found->timer != nullptr &&
        found->timer->isActive())
        send_control(id);
}

QLineEdit* PluginPanel::make_path_editor(QWidget* box, QVBoxLayout* layout,
                                         const QString& id, const QString& mark,
                                         item& made)
{
    auto* line = new QWidget(box);
    auto* row = new QHBoxLayout(line);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    auto* edit = new QLineEdit(line);
    connect(edit, &QLineEdit::textEdited, this,
            [this, id] { change_later(id); });
    connect(edit, &QLineEdit::editingFinished, this,
            [this, id] { leave_field(id); });
    row->addWidget(edit, 1);
    made.browse = new QPushButton(
        QCoreApplication::translate("PluginPanel", "Browse..."), line);
    made.browse->setObjectName(QStringLiteral("panelBrowse"));
    made.browse->setMinimumHeight(kControlHeight);
    set_role(made.browse, "secondary");
    // The button asks for a path with the kind and the access the plugin
    // declared, and a chosen path is sent at once, not after a pause.
    connect(made.browse, &QPushButton::clicked, this,
            [this, id, edit]
            {
                const plugin_panel_control* found = control_of(id);
                if (found == nullptr)
                    return;
                const QString chosen =
                    pick_path(plain_text(found->label), found->path_kind,
                              found->path_access, edit->text());
                if (chosen.isEmpty())
                    return;
                {
                    const QSignalBlocker blocker(edit);
                    edit->setText(chosen);
                }
                send_control(id);
            });
    row->addWidget(made.browse, 0);
    line->setProperty("itemKey", mark);
    edit->setProperty("itemKey", mark);
    made.browse->setProperty("itemKey", mark);
    layout->addWidget(line);
    return edit;
}

QWidget* PluginPanel::make_control(const plugin_panel_control& control,
                                   item& made)
{
    auto* box = new QWidget(content_);
    box->setObjectName(QStringLiteral("panelControl"));
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    const QString id = control.id;
    const QString mark = key(item::kind::control, id);

    // A check box carries its own words. Every other control has a label
    // above it, and `update_control` fills the words in.
    const bool check = control.type == plugin_setting_type::boolean;
    if (!check)
    {
        made.label = make_plain_label({}, box, text_style::body, true);
        layout->addWidget(made.label);
    }

    // The type picks the editor. A switch, a choice and a list of places
    // send their value at once. A number, a path and text send it after a
    // short pause, or when the person leaves the field.
    QWidget* editor = nullptr;
    switch (control.type)
    {
    case plugin_setting_type::boolean:
    {
        auto* box_check = new QCheckBox(box);
        connect(box_check, &QCheckBox::toggled, this,
                [this, id]
                {
                    if (!applying_)
                        send_control(id);
                });
        editor = box_check;
        break;
    }
    case plugin_setting_type::integer:
    case plugin_setting_type::number:
    case plugin_setting_type::duration:
    {
        auto* spin = new QDoubleSpinBox(box);
        spin->setKeyboardTracking(false);
        connect(spin, &QDoubleSpinBox::valueChanged, this,
                [this, id]
                {
                    if (!applying_)
                        change_later(id);
                });
        connect(spin, &QDoubleSpinBox::editingFinished, this,
                [this, id] { leave_field(id); });
        editor = spin;
        break;
    }
    case plugin_setting_type::choice:
    case plugin_setting_type::place:
    {
        auto* combo = new QComboBox(box);
        connect(combo, &QComboBox::activated, this,
                [this, id](int) { send_control(id); });
        editor = combo;
        break;
    }
    case plugin_setting_type::places:
    {
        auto* list = new QListWidget(box);
        list->setSelectionMode(QAbstractItemView::NoSelection);
        list->setMinimumHeight(kControlHeight * 3);
        list->setMaximumHeight(kControlHeight * 6);
        connect(list, &QListWidget::itemChanged, this,
                [this, id](QListWidgetItem*)
                {
                    if (!applying_)
                        send_control(id);
                });
        editor = list;
        break;
    }
    case plugin_setting_type::path:
        // A path has a line and a Browse button in one row, and the row goes
        // into the layout here, not below.
        editor = make_path_editor(box, layout, id, mark, made);
        break;
    case plugin_setting_type::text:
    case plugin_setting_type::bytes:
    {
        auto* edit = new QLineEdit(box);
        connect(edit, &QLineEdit::textEdited, this,
                [this, id] { change_later(id); });
        connect(edit, &QLineEdit::editingFinished, this,
                [this, id] { leave_field(id); });
        editor = edit;
        break;
    }
    }
    // What every editor has: the key that ties it to its control, a target
    // tall enough to hit and a name the tests can find.
    editor->setProperty("itemKey", mark);
    editor->setMinimumHeight(control.type == plugin_setting_type::places
                                 ? kControlHeight * 3
                                 : kControlHeight);
    editor->setObjectName(QStringLiteral("panelValue"));
    if (control.type != plugin_setting_type::path)
        layout->addWidget(editor);
    made.editor = editor;

    made.help = make_muted_label({}, box, text_style::caption, true);
    made.help->hide();
    layout->addWidget(made.help);

    // The editors that send after a pause have a timer for it.
    if (control.type != plugin_setting_type::boolean &&
        control.type != plugin_setting_type::choice &&
        control.type != plugin_setting_type::place &&
        control.type != plugin_setting_type::places)
    {
        made.timer = new QTimer(box);
        made.timer->setSingleShot(true);
        made.timer->setInterval(kPauseMs);
        connect(made.timer, &QTimer::timeout, this,
                [this, id] { send_control(id); });
    }
    return box;
}

QWidget* PluginPanel::make_list(const plugin_panel_list& list, item& made)
{
    auto* box = new QWidget(content_);
    box->setObjectName(QStringLiteral("panelList"));
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    made.label = make_plain_label({}, box, text_style::body, true);
    layout->addWidget(made.label);

    auto* table = new PanelTable(static_cast<int>(list.columns.size()), box);
    table->setObjectName(QStringLiteral("panelTable"));
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setStretchLastSection(true);
    // The headings stand over their cells, which start at the left. A centred
    // heading of the wide last column is far from what it names.
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeading |
                                                   Qt::AlignVCenter);
    table->setProperty("itemKey", key(item::kind::list, list.id));
    const QString id = list.id;
    connect(table, &QTableWidget::itemSelectionChanged, this,
            [this, id]
            {
                if (applying_)
                    return;
                update_row_actions();
                const QString row = selected_row(id);
                if (!row.isEmpty())
                    send(plugin_panel_event_kind::select, id,
                         QJsonValue(QJsonValue::Undefined), row);
            });
    made.editor = table;
    layout->addWidget(table, 1);
    made.empty = make_muted_label({}, box, text_style::body, true);
    made.empty->setObjectName(QStringLiteral("panelEmpty"));
    layout->addWidget(made.empty);
    // The box is never taller than its table, so that a tall panel gives its
    // room to the tables that have more rows to show.
    for (QLabel* text : {made.label, made.empty})
        text->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    layout->setSizeConstraint(QLayout::SetMinAndMaxSize);
    return box;
}

QWidget* PluginPanel::make_note(const plugin_panel_note& note, item& made)
{
    auto* box = new QWidget(content_);
    box->setObjectName(QStringLiteral("panelNote"));
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    made.label = make_muted_label({}, box, text_style::caption, true);
    layout->addWidget(made.label);
    auto* text = new QLabel(box);
    text->setTextFormat(Qt::PlainText);
    text->setWordWrap(true);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse |
                                  Qt::TextSelectableByKeyboard);
    text->setProperty("itemKey", key(item::kind::note, note.id));
    made.editor = text;
    layout->addWidget(text);
    return box;
}

QFrame* PluginPanel::make_finding(const plugin_panel_note& note, item& made)
{
    auto* card = new QFrame(content_);
    card->setObjectName(QStringLiteral("panelFinding"));
    card->setProperty("surface", "sunken");
    polish(card);
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(6);
    made.label = make_plain_label({}, card, text_style::heading, true);
    layout->addWidget(made.label);
    const auto add_text = [&](bool muted)
    {
        auto* text = new QLabel(card);
        text->setTextFormat(Qt::PlainText);
        text->setWordWrap(true);
        text->setTextInteractionFlags(Qt::TextSelectableByMouse |
                                      Qt::TextSelectableByKeyboard);
        text->setProperty("itemKey", key(item::kind::note, note.id));
        text->setProperty("muted", muted);
        layout->addWidget(text);
        return text;
    };
    made.editor = add_text(false);
    made.help = add_text(true);
    layout->addStretch(1);
    card_status_ = make_muted_label({}, card, text_style::caption, true);
    card_status_->setObjectName(QStringLiteral("panelFindingStatus"));
    layout->addWidget(card_status_);
    return card;
}

QWidget* PluginPanel::make_action(const plugin_panel_action& action, item& made)
{
    auto* button = new QPushButton(content_);
    button->setObjectName(QStringLiteral("panelAction"));
    button->setMinimumHeight(kControlHeight);
    button->setAutoDefault(false);
    button->setCursor(Qt::PointingHandCursor);
    button->setProperty("itemKey", key(item::kind::action, action.id));
    const QString id = action.id;
    connect(button, &QPushButton::clicked, this,
            [this, id]
            {
                const plugin_panel_action* found = action_of(id);
                if (found != nullptr)
                    press(*found);
            });
    made.editor = button;
    return button;
}

// -- changing in place --------------------------------------------------------

void PluginPanel::update_in_place()
{
    applying_ = true;
    for (const plugin_panel_control& each : view_.controls)
    {
        const auto found = items_.find(key(item::kind::control, each.id));
        if (found != items_.end())
            update_control(*found, each);
    }
    for (const plugin_panel_list& each : view_.lists)
    {
        const auto found = items_.find(key(item::kind::list, each.id));
        if (found != items_.end())
            update_list(*found, each);
    }
    for (const plugin_panel_note& each : view_.notes)
    {
        const auto found = items_.find(key(item::kind::note, each.id));
        if (found != items_.end())
            update_note(*found, each);
    }
    for (const plugin_panel_action& each : view_.actions)
    {
        const auto found = items_.find(key(item::kind::action, each.id));
        if (found != items_.end())
            update_action(*found, each);
    }
    applying_ = false;
    update_row_actions();
}

QStringList PluginPanel::names_for(plugin_place_kind kind) const
{
    return backend_.place_names_for(kind);
}

void PluginPanel::refresh_places()
{
    // The place controls hold the names the setup has now.
    if (!has_view_)
        return;
    applying_ = true;
    for (const plugin_panel_control& each : view_.controls)
    {
        if (each.type != plugin_setting_type::place &&
            each.type != plugin_setting_type::places)
            continue;
        const auto found = items_.find(key(item::kind::control, each.id));
        if (found != items_.end())
            update_control(*found, each);
    }
    applying_ = false;
}

void PluginPanel::update_control(item& each, const plugin_panel_control& c)
{
    // Put what the plugin says into the editor that is already there. The
    // signals of the editor are blocked, so that this is not a change the
    // person made.
    const QString name = plain_text(c.label);
    if (each.label != nullptr)
        each.label->setText(wrappable_text(c.label));
    each.box->setEnabled(c.enabled);
    each.editor->setAccessibleName(name);
    each.editor->setAccessibleDescription(plain_text(c.help));
    each.help->setText(wrappable_text(c.help));
    each.help->setVisible(!c.help.isEmpty());
    const QSignalBlocker block_editor(each.editor);
    // While the person types, the value the plugin sends does not overwrite
    // what they have typed.
    const bool typing = each.timer != nullptr && each.timer->isActive();

    switch (c.type)
    {
    case plugin_setting_type::boolean:
    {
        auto* check = qobject_cast<QCheckBox*>(each.editor);
        check->setText(wrappable_text(c.label));
        check->setChecked(c.on);
        break;
    }
    case plugin_setting_type::integer:
    case plugin_setting_type::number:
    case plugin_setting_type::duration:
    {
        auto* spin = qobject_cast<QDoubleSpinBox*>(each.editor);
        // An integer has no decimals. A limit the plugin did not give is the
        // widest the spin box takes.
        const bool whole = c.type == plugin_setting_type::integer;
        spin->setDecimals(whole ? 0 : 3);
        spin->setRange(c.has_minimum ? c.minimum : -kUnbounded,
                       c.has_maximum ? c.maximum : kUnbounded);
        spin->setSingleStep(c.step > 0 ? c.step : 1.0);
        spin->setSuffix(c.unit.isEmpty()
                            ? QString()
                            : QStringLiteral(" ") + plain_text(c.unit));
        if (!typing)
            spin->setValue(c.number);
        break;
    }
    case plugin_setting_type::choice:
    {
        auto* combo = qobject_cast<QComboBox*>(each.editor);
        // Make the entries again only when their values changed. When they
        // are the same, only the words of the entries change.
        bool same = combo->count() == static_cast<int>(c.options.size());
        for (std::size_t at = 0; same && at < c.options.size(); ++at)
            same = combo->itemData(static_cast<int>(at)).toString() ==
                   c.options[at].value;
        if (!same)
        {
            combo->clear();
            for (const plugin_setting_choice& option : c.options)
                combo->addItem(plain_text(option.label), option.value);
        }
        else
        {
            for (std::size_t at = 0; at < c.options.size(); ++at)
                combo->setItemText(static_cast<int>(at),
                                   plain_text(c.options[at].label));
        }
        combo->setCurrentIndex(combo->findData(c.text));
        break;
    }
    case plugin_setting_type::place:
    {
        auto* combo = qobject_cast<QComboBox*>(each.editor);
        combo->clear();
        // The first entry has no place, so that nothing is chosen for the
        // person.
        combo->addItem(QCoreApplication::translate("PluginPanel", "Not chosen"),
                       QString());
        QStringList names = names_for(c.place_kind);
        if (!c.text.isEmpty() && !names.contains(c.text))
            names << c.text;
        for (const QString& place : names)
            combo->addItem(place, place);
        combo->setCurrentIndex(std::max(0, combo->findData(c.text)));
        break;
    }
    case plugin_setting_type::places:
    {
        auto* list = qobject_cast<QListWidget*>(each.editor);
        // The names of the ports and links the setup has, and then the names
        // the plugin holds that the setup does not have. Each name the plugin
        // holds is ticked.
        QStringList names = names_for(c.place_kind);
        for (const QString& chosen : c.list)
        {
            if (!names.contains(chosen))
                names << chosen;
        }
        list->clear();
        for (const QString& place : names)
        {
            auto* entry = new QListWidgetItem(place, list);
            entry->setData(Qt::UserRole, place);
            entry->setFlags(entry->flags() | Qt::ItemIsUserCheckable);
            entry->setCheckState(c.list.contains(place) ? Qt::Checked
                                                        : Qt::Unchecked);
        }
        break;
    }
    case plugin_setting_type::path:
    {
        auto* edit = qobject_cast<QLineEdit*>(each.editor);
        // The text follows the plugin unless the person is typing. The hint
        // and the name of the Browse button follow the kind and the label.
        if (!typing && edit->text() != c.text)
            edit->setText(c.text);
        edit->setPlaceholderText(
            c.path_kind == plugin_path_kind::directory
                ? QCoreApplication::translate("PluginPanel", "A folder")
                : QCoreApplication::translate("PluginPanel", "A file"));
        each.browse->setAccessibleName(
            QCoreApplication::translate("PluginPanel", "Browse for %1")
                .arg(name));
        break;
    }
    case plugin_setting_type::text:
    case plugin_setting_type::bytes:
    {
        auto* edit = qobject_cast<QLineEdit*>(each.editor);
        edit->setMaxLength(c.max_length > 0 ? c.max_length : 1024);
        // Keep the place of the cursor when the text is set from outside.
        if (!typing && edit->text() != c.text)
        {
            const int cursor = edit->cursorPosition();
            edit->setText(c.text);
            edit->setCursorPosition(
                std::min(cursor, static_cast<int>(c.text.size())));
        }
        break;
    }
    }
}

void PluginPanel::update_list(item& each, const plugin_panel_list& list)
{
    auto* table = static_cast<PanelTable*>(each.editor);
    const QString name = plain_text(list.label);
    each.label->setText(wrappable_text(list.label));
    // A list named like its group would say the same words twice in a row.
    // Nor does one that stands beside a finding, whose first column says it.
    each.label->setVisible(!name.isEmpty() && name != plain_text(list.group) &&
                           (card_ == nullptr || !list.group.isEmpty()));
    table->setAccessibleName(name);
    const QString before = selected_row(list.id);

    if (each.rows_shown != list.rows || each.columns_shown != list.columns)
    {
        const QSignalBlocker blocker(table);
        const int scroll_at = table->verticalScrollBar()->value();
        table->setUpdatesEnabled(false);
        QStringList headers;
        for (const plugin_panel_column& column : list.columns)
            headers << plain_text(column.label);
        table->setColumnCount(static_cast<int>(list.columns.size()));
        table->setHorizontalHeaderLabels(headers);
        // Numbers line up at their end, under a heading that does too.
        const bool numbers = std::any_of(
            list.columns.begin(), list.columns.end(),
            [](const plugin_panel_column& column) { return column.number; });
        table->set_spread(numbers);
        const auto alignment_of = [&list](int column) -> Qt::Alignment
        {
            const auto at = static_cast<std::size_t>(column);
            return (at < list.columns.size() && list.columns[at].number
                        ? Qt::AlignTrailing
                        : Qt::AlignLeading) |
                   Qt::AlignVCenter;
        };
        for (int column = 0; column < table->columnCount(); ++column)
        {
            if (QTableWidgetItem* head = table->horizontalHeaderItem(column))
                head->setTextAlignment(alignment_of(column));
        }
        table->setRowCount(static_cast<int>(list.rows.size()));
        int row = 0;
        for (const plugin_panel_row& entry : list.rows)
        {
            for (int column = 0; column < table->columnCount(); ++column)
            {
                const QString cell = column < entry.cells.size()
                                         ? plain_text(entry.cells.at(column))
                                         : QString();
                auto* made = new QTableWidgetItem(cell);
                made->setToolTip(cell);
                made->setTextAlignment(alignment_of(column));
                if (numbers && column == 0)
                    made->setFont(semibold(table->font()));
                made->setData(kAttentionRole, entry.attention);
                if (column == 0)
                    made->setData(Qt::UserRole, entry.id);
                table->setItem(row, column, made);
            }
            // The row's id is on every cell, so that any cell finds it.
            for (int column = 1; column < table->columnCount(); ++column)
                table->item(row, column)->setData(Qt::UserRole, entry.id);
            ++row;
        }
        if (numbers)
        {
            for (int each_row = 0; each_row < table->rowCount(); ++each_row)
                table->setRowHeight(each_row, kNumberRowHeight);
        }
        // A list of a new shape, or one that was empty, gets new widths.
        table->fit_columns(each.columns_shown != list.columns ||
                           each.rows_shown.empty());
        table->fit();
        table->setUpdatesEnabled(true);
        table->verticalScrollBar()->setValue(scroll_at);
        each.rows_shown = list.rows;
        each.columns_shown = list.columns;
    }

    // The plugin's choice wins; with none stated, the person's stays while
    // its row is there.
    QString wanted = list.selected;
    if (wanted.isEmpty())
    {
        const bool kept = std::any_of(list.rows.begin(), list.rows.end(),
                                      [&before](const plugin_panel_row& row)
                                      { return row.id == before; });
        wanted = kept ? before : QString();
    }
    {
        const QSignalBlocker blocker(table);
        table->clearSelection();
        for (int row = 0; row < table->rowCount(); ++row)
        {
            const QTableWidgetItem* first = table->item(row, 0);
            if (first != nullptr && !wanted.isEmpty() &&
                first->data(Qt::UserRole).toString() == wanted)
            {
                table->selectRow(row);
                break;
            }
        }
    }
    const bool none = list.rows.empty();
    table->setVisible(!none);
    each.empty->setText(wrappable_text(
        list.empty_text.isEmpty() ? QString() : list.empty_text));
    each.empty->setVisible(none && !list.empty_text.isEmpty());
}

void PluginPanel::update_note(item& each, const plugin_panel_note& note)
{
    auto* text = qobject_cast<QLabel*>(each.editor);
    QString words = note.text;
    if (each.help != nullptr)
    {
        // The first line of a finding is what was seen. The rest, which is
        // muted, is what else is known.
        const qsizetype end = words.indexOf(QLatin1Char('\n'));
        const QString rest = end < 0 ? QString() : words.mid(end + 1);
        words = words.left(end < 0 ? words.size() : end);
        each.help->setText(note_text(rest));
        each.help->setVisible(!rest.trimmed().isEmpty());
        each.help->setAccessibleName(plain_text(note.label));
        each.help->setAccessibleDescription(plain_text(rest));
        text->setVisible(!words.trimmed().isEmpty());
    }
    text->setText(note_text(words));
    text->setFont(Theme::instance().font(note.mono ? text_style::data
                                                   : text_style::body));
    text->setAccessibleName(
        note.label.trimmed().isEmpty()
            ? QCoreApplication::translate("PluginPanel", "Note")
            : plain_text(note.label));
    text->setAccessibleDescription(plain_text(words));
    each.label->setText(wrappable_text(note.label));
    each.label->setVisible(!note.label.isEmpty());
}

void PluginPanel::update_action(item& each, const plugin_panel_action& action)
{
    auto* button = qobject_cast<QPushButton*>(each.editor);
    button->setText(plain_text(action.label));
    button->setAccessibleName(plain_text(action.label));
    set_role(button, role_name(action.role));
    each.row_list = action.row_list;
    // The enabled state is settled with the rows, in `update_row_actions`.
    button->setProperty("viewEnabled", action.enabled);
}

void PluginPanel::update_row_actions()
{
    for (const plugin_panel_action& action : view_.actions)
    {
        const auto found = items_.find(key(item::kind::action, action.id));
        if (found == items_.end())
            continue;
        bool on = action.enabled;
        if (!action.row_list.isEmpty())
            on = on && !selected_row(action.row_list).isEmpty();
        found->editor->setEnabled(on);
        const QString why =
            action.row_list.isEmpty() || !action.enabled ||
                    !selected_row(action.row_list).isEmpty()
                ? QString()
                : QCoreApplication::translate(
                      "PluginPanel", "Choose a row of the list first.");
        found->editor->setToolTip(why);
        found->editor->setAccessibleDescription(why);
    }
}

// -- what the person does -----------------------------------------------------

void PluginPanel::send(plugin_panel_event_kind kind, const QString& id,
                       const QJsonValue& value, const QString& row)
{
    backend_.panel_event(plugin_id_, panel_id_, kind, id, value, row);
}

const plugin_panel_control* PluginPanel::control_of(const QString& id) const
{
    for (const plugin_panel_control& each : view_.controls)
    {
        if (each.id == id)
            return &each;
    }
    return nullptr;
}

const plugin_panel_action* PluginPanel::action_of(const QString& id) const
{
    for (const plugin_panel_action& each : view_.actions)
    {
        if (each.id == id)
            return &each;
    }
    return nullptr;
}

void PluginPanel::change_later(const QString& id)
{
    const auto found = items_.constFind(key(item::kind::control, id));
    if (found != items_.constEnd() && found->timer != nullptr)
        found->timer->start();
}

void PluginPanel::send_pending()
{
    // Collect first: sending can come back into `items_`.
    QStringList waiting;
    for (auto each = items_.constBegin(); each != items_.constEnd(); ++each)
    {
        if (each->timer != nullptr && each->timer->isActive())
            waiting << each->id;
    }
    for (const QString& id : waiting)
        send_control(id);
}

void PluginPanel::send_control(const QString& id)
{
    const auto found = items_.constFind(key(item::kind::control, id));
    if (found == items_.constEnd())
        return;
    if (found->timer != nullptr)
        found->timer->stop();
    QJsonValue value;
    switch (found->type)
    {
    case plugin_setting_type::boolean:
        value = qobject_cast<QCheckBox*>(found->editor)->isChecked();
        break;
    case plugin_setting_type::integer:
        value = static_cast<qint64>(std::llround(
            qobject_cast<QDoubleSpinBox*>(found->editor)->value()));
        break;
    case plugin_setting_type::number:
    case plugin_setting_type::duration:
        value = qobject_cast<QDoubleSpinBox*>(found->editor)->value();
        break;
    case plugin_setting_type::choice:
    case plugin_setting_type::place:
        value =
            qobject_cast<QComboBox*>(found->editor)->currentData().toString();
        break;
    case plugin_setting_type::places:
        value = QJsonArray::fromStringList(
            checked_names(qobject_cast<QListWidget*>(found->editor)));
        break;
    case plugin_setting_type::path:
    case plugin_setting_type::text:
    case plugin_setting_type::bytes:
        value = qobject_cast<QLineEdit*>(found->editor)->text();
        break;
    }
    send(plugin_panel_event_kind::change, id, value);
}

QString PluginPanel::selected_row(const QString& list_id) const
{
    const auto found = items_.constFind(key(item::kind::list, list_id));
    if (found == items_.constEnd())
        return {};
    const auto* table = qobject_cast<const QTableWidget*>(found->editor);
    if (table == nullptr)
        return {};
    const QList<QTableWidgetItem*> chosen = table->selectedItems();
    return chosen.isEmpty() ? QString()
                            : chosen.first()->data(Qt::UserRole).toString();
}

QString PluginPanel::pick_path(const QString& title, plugin_path_kind kind,
                               plugin_path_access access,
                               const QString& start) const
{
    if (picker_)
        return picker_(title, kind, access, start);
    if (kind == plugin_path_kind::directory)
        return QFileDialog::getExistingDirectory(window(), title, start);
    if (access == plugin_path_access::write)
        return QFileDialog::getSaveFileName(window(), title, start);
    return QFileDialog::getOpenFileName(window(), title, start);
}

void PluginPanel::press(const plugin_panel_action& action)
{
    // The values that wait are sent first, so the plugin acts on what the
    // person sees.
    send_pending();
    const QString label = plain_text(action.label);
    QString row;
    if (!action.row_list.isEmpty())
    {
        row = selected_row(action.row_list);
        if (row.isEmpty())
            return;
    }
    if (!action.confirm.isEmpty())
    {
        const bool danger = action.role == plugin_action_role::danger;
        bool go = false;
        if (confirm_)
        {
            go = confirm_(plain_text(action.confirm), label, danger);
        }
        else
        {
            // Cancel is the default: Enter never confirms.
            QVector<confirm_choice> choices;
            choices.push_back(
                {QCoreApplication::translate("PluginPanel", "Cancel"),
                 QString(), true});
            choices.push_back(
                {label,
                 danger ? QStringLiteral("danger") : QStringLiteral("primary"),
                 false});
            ConfirmDialog dialog(label,
                                 wrappable_text(plain_text(action.confirm)),
                                 choices, 0, window());
            dialog.exec();
            go = dialog.chosen() == 1;
        }
        if (!go)
            return;
    }
    QJsonValue value{QJsonValue::Undefined};
    if (action.has_ask)
    {
        std::optional<QString> answer;
        if (asker_)
        {
            answer = asker_(action.ask, label);
        }
        else if (action.ask.type == plugin_setting_type::path)
        {
            const QString chosen =
                pick_path(plain_text(action.ask.label), action.ask.path_kind,
                          action.ask.path_access, action.ask.value);
            if (!chosen.isEmpty())
                answer = chosen;
        }
        else
        {
            bool ok = false;
            const QString text = QInputDialog::getText(
                window(), label, plain_text(action.ask.label),
                QLineEdit::Normal, action.ask.value, &ok);
            if (ok)
                answer = text;
        }
        if (!answer.has_value())
            return;
        value = *answer;
    }
    send(plugin_panel_event_kind::action, action.id, value, row);
}

// -- for tests ----------------------------------------------------------------

QWidget* PluginPanel::control(const QString& id) const
{
    for (const item::kind what : {item::kind::control, item::kind::list})
    {
        const auto found = items_.constFind(key(what, id));
        if (found != items_.constEnd())
            return found->editor;
    }
    return nullptr;
}

QPushButton* PluginPanel::browse_button(const QString& id) const
{
    const auto found = items_.constFind(key(item::kind::control, id));
    return found != items_.constEnd() ? found->browse : nullptr;
}

QPushButton* PluginPanel::action_button(const QString& id) const
{
    const auto found = items_.constFind(key(item::kind::action, id));
    return found != items_.constEnd()
               ? qobject_cast<QPushButton*>(found->editor)
               : nullptr;
}

QTableWidget* PluginPanel::list_table(const QString& id) const
{
    const auto found = items_.constFind(key(item::kind::list, id));
    return found != items_.constEnd()
               ? qobject_cast<QTableWidget*>(found->editor)
               : nullptr;
}

QLabel* PluginPanel::list_empty(const QString& id) const
{
    const auto found = items_.constFind(key(item::kind::list, id));
    return found != items_.constEnd() ? found->empty : nullptr;
}

QLabel* PluginPanel::note_label(const QString& id) const
{
    const auto found = items_.constFind(key(item::kind::note, id));
    return found != items_.constEnd() ? qobject_cast<QLabel*>(found->editor)
                                      : nullptr;
}

QStringList PluginPanel::group_headings() const
{
    return headings_;
}

} // namespace vss::gui::support
