//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "support/plugins_dialog.hpp"

#include "support/licence_text.hpp"
#include "support/plugin_cards.hpp"
#include "support/plugin_dialogs.hpp"
#include "support/plugin_parts.hpp"
#include "support/plugin_widgets.hpp"
#include "theme/icon_provider.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"
#include "widgets/controls.hpp"
#include "widgets/dialogs.hpp"

#include <vss/core/profile.hpp>

#include <QAccessible>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <set>

namespace vss::gui::support
{
namespace
{

/// The page fits three cards beside the name of a theme.
constexpr int kPageWidth = 1040;
constexpr int kFilterWidth = 200;
constexpr int kMaxLogLines = 200;

QString instance_state_text(plugin_instance_state state)
{
    switch (state)
    {
    case plugin_instance_state::not_running:
        return QCoreApplication::translate("PluginsDialog", "Not running");
    case plugin_instance_state::waiting:
        return QCoreApplication::translate("PluginsDialog", "Waiting");
    case plugin_instance_state::starting:
        return QCoreApplication::translate("PluginsDialog", "Starting");
    case plugin_instance_state::running:
        return QCoreApplication::translate("PluginsDialog", "Running");
    case plugin_instance_state::stopping:
        return QCoreApplication::translate("PluginsDialog", "Stopping");
    case plugin_instance_state::refused:
        return QCoreApplication::translate("PluginsDialog", "Refused");
    }
    return {};
}

QPushButton* make_button(const QString& text, const char* role, QWidget* parent,
                         const QString& object_name = {})
{
    QPushButton* button = make_dialog_button(text, role, parent);
    button->setAutoDefault(false);
    if (!object_name.isEmpty())
        button->setObjectName(object_name);
    return button;
}

/// Where the open setup uses the plugin: what the backend lists, and the ports
/// and links that an instance of the plugin works on. An instance is kept for
/// every setup, so `places`, the names in the open one, says which count.
std::vector<plugin_use> uses_of(const plugin_view& plugin,
                                const QStringList& places)
{
    std::vector<plugin_use> uses = plugin.used_in;
    for (const plugin_instance_view& instance : plugin.instances)
    {
        for (const QString& place : instance.places)
        {
            if (!places.contains(place))
                continue;
            uses.push_back(
                {QCoreApplication::translate("PluginsDialog", "%1 on %2")
                     .arg(plain_text(instance.point_name), plain_text(place)),
                 place});
        }
    }
    return uses;
}

QString open_path_text(const plugin_view& plugin)
{
    return plugin.folder;
}

} // namespace

// -- one card of the list ----------------------------------------------------

class PluginsDialog::Row final : public QWidget
{
public:
    Row(bool copy, QWidget* parent) : QWidget(parent)
    {
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(12, 9, 8, 9);
        layout->setSpacing(10);

        // The name, a short line under it, and the state chip when the card
        // has one. The chip has a line of its own, so that a wide one takes no
        // room from the name.
        auto* words = new QVBoxLayout();
        words->setSpacing(1);
        words->addStretch(1);
        name = new ElidedLabel(this);
        name->setFont(Theme::instance().font(text_style::label));
        name->setObjectName(QStringLiteral("pluginRowName"));
        words->addWidget(name);
        second = new QLabel(this);
        second->setTextFormat(Qt::PlainText);
        second->setWordWrap(true);
        second->setFont(Theme::instance().font(text_style::caption));
        second->setProperty("muted", true);
        second->setObjectName(QStringLiteral("pluginRowSecond"));
        words->addWidget(second);
        chip = new StatusChip(this);
        chip->set_small(true);
        chip->setObjectName(QStringLiteral("pluginRowChip"));
        words->addWidget(chip, 0, Qt::AlignLeading);
        words->addStretch(1);
        layout->addLayout(words, 1);
        if (!copy)
        {
            toggle_switch = new Switch(QString(), this);
            toggle_switch->setObjectName(QStringLiteral("pluginRowSwitch"));
            layout->addWidget(toggle_switch, 0, Qt::AlignVCenter);
        }
        // The list item carries the accessible name of the card; the parts of
        // it are not read again.
        setFocusPolicy(Qt::NoFocus);
        // The list draws the card under the mouse.
        setMouseTracking(true);
        for (QWidget* each : findChildren<QWidget*>())
            each->setMouseTracking(true);
    }

    /// Called when the card's size wants to change, such as when the text gets
    /// larger, so the list can give it the room.
    std::function<void()> on_size_change;

    void update_from(const plugin_view& plugin, bool can_run)
    {
        name->set_full_text(plugin.name);
        const QString line = wrappable_text(card_line(plugin));
        if (second->text() != line)
            second->setText(line);
        // Who made it and which version, which the card has no room for.
        setToolTip(plain_text(plugin.name) + QLatin1Char('\n') +
                   row_second_line(plugin));
        chip->set_kind(chip_kind(plugin.state));
        chip->set_text(state_text(plugin.state));
        // The switch says on or off. A chip that said it again would be noise
        // that hides the cards that need reading, so the chip is for the other
        // states, and for a copy that is not used, which has no switch.
        chip->setVisible(toggle_switch == nullptr ||
                         (plugin.state != plugin_state::available &&
                          plugin.state != plugin_state::off));
        if (toggle_switch == nullptr)
            return;
        const bool usable = switch_usable(plugin);
        toggle_switch->setEnabled(usable);
        toggle_switch->blockSignals(true);
        toggle_switch->setChecked(switch_shown_on(plugin));
        toggle_switch->blockSignals(false);
        toggle_switch->setAccessibleName(plain_text(plugin.name));
        QString reason;
        if (!usable)
            reason = note_for(plugin).text;
        else if (!can_run && !switch_shown_on(plugin))
            reason = not_available_in_build();
        toggle_switch->setToolTip(reason);
        toggle_switch->setAccessibleDescription(reason);
    }

public:
    ElidedLabel* name = nullptr;
    QLabel* second = nullptr;
    StatusChip* chip = nullptr;
    Switch* toggle_switch = nullptr;

protected:
    bool event(QEvent* event) override
    {
        const bool result = QWidget::event(event);
        if ((event->type() == QEvent::FontChange ||
             event->type() == QEvent::LayoutRequest) &&
            on_size_change)
            on_size_change();
        return result;
    }
};

// -- construction -------------------------------------------------------------

PluginsDialog::PluginsDialog(PluginBackend& backend, QWidget* parent)
    : QDialog(parent), backend_(backend), snapshot_(backend.snapshot())
{
    build();
    refresh_all();
    // What a decoder found is read from its store about four times a second
    // while the page is open.
    found_timer_ = new QTimer(this);
    found_timer_->setInterval(250);
    connect(found_timer_, &QTimer::timeout, this,
            &PluginsDialog::refresh_found);
    found_timer_->start();
    connect(&backend_, &PluginBackend::snapshot_changed, this,
            &PluginsDialog::on_snapshot_changed);
    connect(&backend_, &PluginBackend::request_finished, this,
            &PluginsDialog::on_request_finished);
    connect(&backend_, &PluginBackend::key_file_read, this,
            &PluginsDialog::on_key_file_read);
    connect(&backend_, &PluginBackend::plugin_inspected, this,
            &PluginsDialog::on_plugin_inspected);
}

void PluginsDialog::build()
{
    VSS_PROFILE_ZONE("gui.support.plugins.build");
    setObjectName(QStringLiteral("pluginsDialog"));
    const QString title = dialog_title();
    setWindowTitle(title);
    setAccessibleName(title);
    setAccessibleDescription(dialog_sub());
    setProperty("surface", QStringLiteral("sunken"));
    polish(this);
    resize(kPageWidth, 760);
    setMinimumWidth(
        Theme::instance().metric(QStringLiteral("layout.dialogWidths.small")));

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // -- heading and the header chip
    auto* header = new QWidget(this);
    auto* header_layout = new QVBoxLayout(header);
    header_layout->setContentsMargins(24, 16, 24, 14);
    header_layout->setSpacing(4);
    auto* top_row = new QHBoxLayout();
    top_row->setSpacing(12);
    auto* heading = make_plain_label(title, header, text_style::title);
    heading->setObjectName(QStringLiteral("dialogHeading"));
    top_row->addWidget(heading, 0, Qt::AlignVCenter);
    top_row->addStretch(1);
    filter_ = new QLineEdit(header);
    filter_->setObjectName(QStringLiteral("pluginsFilter"));
    filter_->setPlaceholderText(
        QCoreApplication::translate("PluginsDialog", "Filter plugins"));
    filter_->setAccessibleName(
        QCoreApplication::translate("PluginsDialog", "Filter plugins"));
    filter_->setClearButtonEnabled(true);
    filter_->setMinimumWidth(kFilterWidth);
    top_row->addWidget(filter_, 0, Qt::AlignVCenter);
    header_chip_ = new StatusChip(header);
    header_chip_->setObjectName(QStringLiteral("pluginsHeaderChip"));
    top_row->addWidget(header_chip_, 0, Qt::AlignVCenter);
    header_layout->addLayout(top_row);

    top_note_ = make_plain_note(header);
    top_note_->setObjectName(QStringLiteral("pluginsTopNote"));
    top_note_->hide();
    connect(top_note_, &NoteBanner::action_triggered, this,
            [this]
            {
                if (snapshot_ &&
                    snapshot_->banner == plugin_banner::policy_untrusted)
                {
                    QGuiApplication::clipboard()->setText(
                        plain_text(snapshot_->policy_detail));
                }
                else
                    Q_EMIT licence_requested();
            });
    header_layout->addWidget(top_note_);

    message_note_ = make_plain_note(header);
    message_note_->setObjectName(QStringLiteral("pluginsMessageNote"));
    message_note_->hide();
    header_layout->addWidget(message_note_);
    outer->addWidget(header);

    const auto make_line = [this]
    {
        auto* line = new QFrame(this);
        line->setProperty("divider", true);
        line->setFixedHeight(1);
        polish(line);
        return line;
    };
    outer->addWidget(make_line());

    // -- the body: the cards of all plugins, and behind each card the page
    // with its details
    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("pluginsPages"));
    overview_ = new QWidget(pages_);
    auto* overview = new QVBoxLayout(overview_);
    overview->setContentsMargins(0, 0, 0, 0);
    overview->setSpacing(0);

    auto* cards = new PluginCards(overview_);
    list_ = cards;
    list_->setObjectName(QStringLiteral("pluginsList"));
    list_->setAccessibleName(
        QCoreApplication::translate("PluginsDialog", "Installed plugins"));
    overview->addWidget(list_, 1);
    connect(cards, &PluginCards::card_opened, this,
            [this](QListWidgetItem*) { show_details(true); });

    empty_ = new QWidget(overview_);
    empty_->setObjectName(QStringLiteral("pluginsEmpty"));
    auto* empty_layout = new QVBoxLayout(empty_);
    empty_layout->setContentsMargins(24, 20, 24, 16);
    empty_layout->setSpacing(8);
    empty_title_ =
        make_plain_label(QCoreApplication::translate(
                             "PluginsDialog", "No plugins are installed"),
                         empty_, text_style::heading);
    empty_title_->setObjectName(QStringLiteral("pluginsEmptyTitle"));
    empty_layout->addWidget(empty_title_);
    empty_text_ = make_muted_label(
        QCoreApplication::translate(
            "PluginsDialog",
            "Plugins are folders that you or your administrator put in "
            "the plugin folder. Studio does not download anything."),
        empty_);
    empty_text_->setObjectName(QStringLiteral("pluginsEmptyText"));
    empty_layout->addWidget(empty_text_);
    empty_button_ = make_button(
        QCoreApplication::translate("PluginsDialog", "Open the plugin folder"),
        nullptr, empty_, QStringLiteral("pluginsEmptyOpen"));
    connect(empty_button_, &QPushButton::clicked, this,
            [this] { open_plugin_folder(); });
    empty_layout->addWidget(empty_button_, 0, Qt::AlignLeft);
    empty_layout->addStretch(1);
    overview->addWidget(empty_, 1);
    empty_->hide();

    auto* machine_row = new QWidget(overview_);
    auto* machine_layout = new QHBoxLayout(machine_row);
    machine_layout->setContentsMargins(24, 8, 24, 8);
    machine_layout->setSpacing(4);
    machine_line_ =
        make_muted_label(QString(), machine_row, text_style::caption);
    machine_line_->setObjectName(QStringLiteral("pluginsMachineLine"));
    machine_line_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    machine_layout->addWidget(machine_line_, 1);
    machine_copy_ = new CopyButton(machine_row);
    machine_copy_->setObjectName(QStringLiteral("pluginsMachineCopy"));
    connect(machine_copy_, &CopyButton::copied, this,
            [this]
            {
                ToastManager::instance().show(
                    this, QCoreApplication::translate("PluginsDialog",
                                                      "Path copied."));
            });
    machine_layout->addWidget(machine_copy_, 0, Qt::AlignTop);
    overview->addWidget(make_line());
    overview->addWidget(machine_row);
    pages_->addWidget(overview_);

    details_ = new QWidget(pages_);
    auto* details = new QVBoxLayout(details_);
    details->setContentsMargins(24, 12, 24, 8);
    details->setSpacing(8);
    back_ =
        make_button(QCoreApplication::translate("PluginsDialog", "All plugins"),
                    "quiet", details_, QStringLiteral("pluginsBack"));
    back_->setIcon(IconProvider::instance().icon(QStringLiteral("back"),
                                                 colour_role::ink2, 16));
    connect(back_, &QPushButton::clicked, this,
            [this] { show_details(false); });
    details->addWidget(back_, 0, Qt::AlignLeading);

    detail_scroll_ = new QScrollArea(details_);
    detail_scroll_->setObjectName(QStringLiteral("pluginsDetailScroll"));
    detail_scroll_->setFrameShape(QFrame::NoFrame);
    detail_scroll_->setWidgetResizable(true);
    detail_scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    detail_scroll_->setFocusPolicy(Qt::StrongFocus);
    detail_scroll_->setAccessibleName(
        QCoreApplication::translate("PluginsDialog", "Plugin details"));
    detail_ = new QWidget(detail_scroll_);
    detail_scroll_->setWidget(detail_);
    details->addWidget(detail_scroll_, 1);
    pages_->addWidget(details_);
    outer->addWidget(pages_, 1);

    // -- footer
    QHBoxLayout* footer_layout = nullptr;
    QFrame* footer = make_dialog_footer(this, footer_layout);
    // Adding a plugin is what most people come here to do, so it is a button
    // of its own. The three other things are rare, and share a menu.
    add_ = make_button(
        QCoreApplication::translate("PluginsDialog", "Add a plugin..."),
        nullptr, footer, QStringLiteral("pluginsAdd"));
    connect(add_, &QPushButton::clicked, this, [this] { add_plugin(); });
    footer_layout->insertWidget(0, add_);
    more_ = make_button(
        QCoreApplication::translate("PluginsDialog", "More options"), nullptr,
        footer, QStringLiteral("pluginsMore"));
    auto* more_menu = new QMenu(more_);
    more_menu->setToolTipsVisible(true);
    import_action_ = more_menu->addAction(
        QCoreApplication::translate("PluginsDialog", "Import a key..."));
    import_action_->setObjectName(QStringLiteral("pluginsImportKey"));
    connect(import_action_, &QAction::triggered, this,
            [this] { import_key(); });
    folder_action_ = more_menu->addAction(
        QCoreApplication::translate("PluginsDialog", "Open the plugin folder"));
    folder_action_->setObjectName(QStringLiteral("pluginsOpenFolder"));
    connect(folder_action_, &QAction::triggered, this,
            [this] { open_plugin_folder(); });
    check_action_ = more_menu->addAction(
        QCoreApplication::translate("PluginsDialog", "Check again"));
    check_action_->setObjectName(QStringLiteral("pluginsCheckAgain"));
    connect(check_action_, &QAction::triggered, this,
            [this] { check_again(); });
    more_->setMenu(more_menu);
    footer_layout->insertWidget(1, more_);

    remove_ = make_button(
        QCoreApplication::translate("PluginsDialog", "Remove plugin..."),
        "quiet", footer, QStringLiteral("pluginsRemove"));
    connect(remove_, &QPushButton::clicked, this,
            [this] { remove_selected(); });
    footer_layout->insertWidget(2, remove_);
    copy_ = make_button(
        QCoreApplication::translate("PluginsDialog", "Copy details"), "quiet",
        footer, QStringLiteral("pluginsCopyDetails"));
    connect(copy_, &QPushButton::clicked, this, [this] { copy_details(); });
    footer_layout->addWidget(copy_);
    close_ = make_button(QCoreApplication::translate("PluginsDialog", "Close"),
                         "primary", footer, QStringLiteral("pluginsClose"));
    close_->setDefault(true);
    connect(close_, &QPushButton::clicked, this, &QDialog::accept);
    footer_layout->addWidget(close_);
    outer->addWidget(footer);

    connect(filter_, &QLineEdit::textChanged, this, [this] { apply_filter(); });
    connect(list_, &QListWidget::currentItemChanged, this,
            [this] { on_current_row_changed(); });

    // Tab order: the page that is shown, then the footer.
    setTabOrder(filter_, list_);
    setTabOrder(list_, machine_copy_);
    setTabOrder(machine_copy_, back_);
    setTabOrder(back_, detail_scroll_);
    setTabOrder(detail_scroll_, add_);
    setTabOrder(add_, more_);
    setTabOrder(more_, remove_);
    setTabOrder(remove_, copy_);
    setTabOrder(copy_, close_);

    show_details(false);
    // Initial focus is the list.
    list_->setFocus(Qt::OtherFocusReason);
    QTimer::singleShot(0, list_,
                       [this] { list_->setFocus(Qt::OtherFocusReason); });
}

void PluginsDialog::show_details(bool shown)
{
    const bool changed = (pages_->currentWidget() == details_) != shown;
    pages_->setCurrentWidget(shown ? details_ : overview_);
    // Each page has the buttons that act on what it shows.
    filter_->setVisible(!shown);
    add_->setVisible(!shown);
    more_->setVisible(!shown);
    remove_->setVisible(shown);
    copy_->setVisible(shown);
    if (!changed || !isVisible())
        return;
    if (shown)
        back_->setFocus(Qt::OtherFocusReason);
    else
        list_->setFocus(Qt::OtherFocusReason);
}

bool PluginsDialog::details_shown() const
{
    return pages_->currentWidget() == details_;
}

// -- the data -----------------------------------------------------------------

QString PluginsDialog::key_of(const plugin_view& plugin) const
{
    return plugin.id + QLatin1Char('|') + plugin.folder;
}

const plugin_view* PluginsDialog::selected() const
{
    if (!snapshot_)
        return nullptr;
    for (const plugin_view& each : snapshot_->plugins)
    {
        if (key_of(each) == selected_key_)
            return &each;
    }
    return nullptr;
}

void PluginsDialog::on_snapshot_changed()
{
    refresh_all();
}

void PluginsDialog::refresh_all()
{
    snapshot_ = backend_.snapshot();
    if (!snapshot_)
        snapshot_ = std::make_shared<const plugin_snapshot>();
    const plugin_snapshot& snapshot = *snapshot_;
    refresh_header(snapshot);
    refresh_list(snapshot);
    refresh_detail();
}

void PluginsDialog::refresh_header(const plugin_snapshot& snapshot)
{
    int running = 0;
    int attention = 0;
    int needs_licence = 0;
    for (const plugin_view& each : snapshot.plugins)
    {
        if (counts_as_running(each.state))
            ++running;
        if (needs_attention(each.state))
            ++attention;
        if (each.state == plugin_state::needs_licence)
            ++needs_licence;
    }
    header_chip_->set_text(
        header_chip_text(running, attention, needs_licence));
    header_chip_->set_kind(header_chip_warns(running, attention, needs_licence)
                               ? StatusChip::kind::waiting
                               : StatusChip::kind::healthy);

    const banner_text banner = top_note_text(snapshot.banner);
    top_note_->setVisible(banner.shown);
    if (banner.shown)
    {
        top_note_->set_kind(banner.kind);
        if (top_note_->text() != banner.text)
            top_note_->set_text(banner.text);
        if (banner.action.isEmpty())
            top_note_->clear_action();
        else if (top_note_->action_button() == nullptr ||
                 top_note_->action_button()->text() != banner.action)
            top_note_->set_action(banner.action);
        if (top_note_->action_button() != nullptr)
            top_note_->action_button()->setVisible(!banner.action.isEmpty());
    }

    const bool user_folder_usable = snapshot.user_plugins_allowed;
    const QString reason = QCoreApplication::translate(
        "PluginsDialog",
        "Your administrator installs the plugins on this computer.");
    add_->setEnabled(user_folder_usable);
    folder_action_->setEnabled(user_folder_usable);
    empty_button_->setEnabled(user_folder_usable);
    for (QPushButton* button : {add_, empty_button_})
    {
        button->setToolTip(user_folder_usable ? QString() : reason);
        button->setAccessibleDescription(user_folder_usable ? QString()
                                                            : reason);
    }
    // A menu entry has the same reason as a tooltip, and as its status text,
    // which is what assistive technology reads for it.
    folder_action_->setToolTip(user_folder_usable ? QString() : reason);
    folder_action_->setStatusTip(user_folder_usable ? QString() : reason);

    const QString machine = plain_text(snapshot.machine_folder);
    machine_line_->setText(
        QCoreApplication::translate(
            "PluginsDialog",
            "To install a plugin for everyone on this computer, an "
            "administrator puts its folder in %1.")
            .arg(wrappable_text(machine)));
    machine_copy_->set_copy_text(
        machine, QCoreApplication::translate("PluginsDialog", "folder path"));
    machine_copy_->setVisible(!machine.isEmpty());
}

namespace
{

/// A row of the list, or the heading of a theme, which has no plugin.
struct ordered_row
{
    const plugin_view* plugin = nullptr;
    bool copy = false;
    plugin_theme theme = plugin_theme::other;
};

/// The name of a theme and what its plugins are for, beside their cards.
class ThemeHeading final : public QWidget
{
public:
    ThemeHeading(plugin_theme theme, QWidget* parent) : QWidget(parent)
    {
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 2, 0, 0);
        layout->setSpacing(2);
        auto* name =
            make_plain_label(theme_name(theme), this, text_style::heading);
        name->setObjectName(QStringLiteral("pluginThemeName"));
        layout->addWidget(name);
        const QString summary = theme_summary(theme);
        if (!summary.isEmpty())
            layout->addWidget(make_muted_label(summary, this));
        layout->addStretch(1);
        setFocusPolicy(Qt::NoFocus);
    }
};

std::vector<ordered_row> order_rows(const plugin_snapshot& snapshot)
{
    std::vector<const plugin_view*> main;
    std::multimap<QString, const plugin_view*> copies;
    for (const plugin_view& each : snapshot.plugins)
    {
        bool has_used_copy = false;
        if (each.state == plugin_state::not_used)
        {
            for (const plugin_view& other : snapshot.plugins)
            {
                if (&other != &each && other.id == each.id &&
                    other.state != plugin_state::not_used)
                    has_used_copy = true;
            }
        }
        if (has_used_copy)
            copies.emplace(each.id, &each);
        else
            main.push_back(&each);
    }
    std::stable_sort(main.begin(), main.end(),
                     [](const plugin_view* left, const plugin_view* right)
                     {
                         const bool left_first = needs_attention(left->state);
                         const bool right_first = needs_attention(right->state);
                         if (left_first != right_first)
                             return left_first;
                         const int by_name = QString::compare(
                             plain_text(left->name), plain_text(right->name),
                             Qt::CaseInsensitive);
                         if (by_name != 0)
                             return by_name < 0;
                         return left->id < right->id;
                     });
    std::vector<ordered_row> rows;
    for (const plugin_theme theme : plugin_themes())
    {
        bool named = false;
        for (const plugin_view* each : main)
        {
            if (each->theme != theme)
                continue;
            if (!named)
                rows.push_back({nullptr, false, theme});
            named = true;
            rows.push_back({each, false, theme});
            const auto range = copies.equal_range(each->id);
            for (auto copy = range.first; copy != range.second; ++copy)
                rows.push_back({copy->second, true, theme});
        }
    }
    return rows;
}

} // namespace

void PluginsDialog::refresh_list(const plugin_snapshot& snapshot)
{
    const std::vector<ordered_row> rows = order_rows(snapshot);
    const auto row_key = [this](const ordered_row& row)
    { return row.plugin != nullptr ? key_of(*row.plugin) : QString(); };

    // The same rows in the same order: change them in place, so a switch that
    // has the focus keeps it.
    bool same = static_cast<int>(rows.size()) == list_->count();
    for (std::size_t index = 0; same && index < rows.size(); ++index)
    {
        const QListWidgetItem* item = list_->item(static_cast<int>(index));
        same = item->data(Qt::UserRole).toString() == row_key(rows[index]) &&
               item->data(Qt::UserRole + 1).toBool() == rows[index].copy &&
               item->data(Qt::UserRole + 2).toInt() ==
                   static_cast<int>(rows[index].theme);
    }

    const QSignalBlocker blocker(list_);
    if (!same)
    {
        const bool had_focus = list_->hasFocus();
        rebuilding_ = true;
        list_->clear();
        for (const ordered_row& row : rows)
        {
            auto* item = new QListWidgetItem(list_);
            item->setData(Qt::UserRole, row_key(row));
            item->setData(Qt::UserRole + 1, row.copy);
            item->setData(Qt::UserRole + 2, static_cast<int>(row.theme));
            if (row.plugin == nullptr)
            {
                // A heading is read, but cannot be chosen.
                item->setFlags(Qt::NoItemFlags);
                item->setData(Qt::AccessibleTextRole, theme_name(row.theme));
                item->setData(Qt::AccessibleDescriptionRole,
                              theme_summary(row.theme));
                auto* heading = new ThemeHeading(row.theme, list_);
                item->setSizeHint(heading->sizeHint());
                list_->setItemWidget(item, heading);
                continue;
            }
            auto* widget = new Row(row.copy, list_);
            item->setSizeHint(widget->sizeHint());
            list_->setItemWidget(item, widget);
            widget->on_size_change = [this] { refresh_row_sizes(); };
            if (widget->toggle_switch != nullptr)
            {
                const QString id = row.plugin->id;
                const QString folder = row.plugin->folder;
                connect(widget->toggle_switch, &QCheckBox::clicked, this,
                        [this, id, folder](bool on)
                        { on_switch_clicked(id, folder, on); });
            }
        }
        rebuilding_ = false;
        if (had_focus)
            list_->setFocus(Qt::OtherFocusReason);
    }
    for (std::size_t index = 0; index < rows.size(); ++index)
    {
        if (rows[index].plugin == nullptr)
            continue;
        QListWidgetItem* item = list_->item(static_cast<int>(index));
        auto* widget = static_cast<Row*>(list_->itemWidget(item));
        if (item == nullptr || widget == nullptr)
            continue;
        widget->update_from(*rows[index].plugin, snapshot.can_run_plugins);
        const QString name = row_accessible_name(*rows[index].plugin);
        item->setData(Qt::AccessibleTextRole, name);
        item->setData(Qt::AccessibleDescriptionRole,
                      rows[index].plugin->state == plugin_state::not_used
                          ? note_for(*rows[index].plugin).text
                          : QString());
    }
    refresh_row_sizes();

    // Selection: keep the row, else the one that was just added, else the
    // first.
    int target = -1;
    for (int index = 0; index < list_->count(); ++index)
    {
        if (!selected_key_.isEmpty() &&
            list_->item(index)->data(Qt::UserRole).toString() == selected_key_)
            target = index;
    }
    if (waiting_for_add_)
    {
        for (int index = 0; index < list_->count(); ++index)
        {
            const QString key =
                list_->item(index)->data(Qt::UserRole).toString();
            if (!key.isEmpty() &&
                std::find(before_add_.begin(), before_add_.end(), key) ==
                    before_add_.end())
            {
                target = index;
                waiting_for_add_ = false;
                break;
            }
        }
    }
    // The first one that needs attention, else the first plugin. The first
    // item is the heading of its theme.
    if (target < 0 && list_->count() > 1)
    {
        const auto attention =
            std::find_if(rows.begin(), rows.end(),
                         [](const ordered_row& row) {
                             return row.plugin != nullptr &&
                                    needs_attention(row.plugin->state);
                         });
        target = attention == rows.end()
                     ? 1
                     : static_cast<int>(attention - rows.begin());
    }
    if (target >= 0)
    {
        list_->setCurrentRow(target);
        selected_key_ = list_->item(target)->data(Qt::UserRole).toString();
    }
    else
    {
        selected_key_.clear();
    }
    apply_filter();
}

QListWidget* PluginsDialog::list() const noexcept
{
    return list_;
}

void PluginsDialog::refresh_row_sizes()
{
    // The list asks each card for its height when it lays them out.
    if (!rebuilding_)
        list_->schedule_layout();
}

void PluginsDialog::apply_filter()
{
    const QString needle = plain_text(filter_->text()).trimmed();
    int visible = 0;
    QListWidgetItem* heading = nullptr;
    for (int index = 0; index < list_->count(); ++index)
    {
        QListWidgetItem* item = list_->item(index);
        const QString key = item->data(Qt::UserRole).toString();
        if (key.isEmpty())
        {
            // Shown again by the first row under it that matches.
            heading = item;
            heading->setHidden(true);
            continue;
        }
        bool matches = needle.isEmpty();
        if (!matches && snapshot_)
        {
            for (const plugin_view& each : snapshot_->plugins)
            {
                if (key_of(each) == key &&
                    plain_text(each.name).contains(needle, Qt::CaseInsensitive))
                    matches = true;
            }
        }
        item->setHidden(!matches);
        if (matches)
        {
            ++visible;
            if (heading != nullptr)
                heading->setHidden(false);
        }
    }
    const bool looking = snapshot_ && snapshot_->looking;
    const bool none_installed = list_->count() == 0 && !looking;
    const bool no_match = !none_installed && visible == 0;
    const bool waiting = list_->count() == 0 && looking;
    list_->setVisible(!none_installed && !no_match && !waiting);
    empty_->setVisible(none_installed || no_match || waiting);
    empty_title_->setVisible(none_installed);
    empty_button_->setVisible(none_installed);
    if (waiting)
    {
        empty_text_->setText(QCoreApplication::translate(
            "PluginsDialog", "Looking for plugins..."));
    }
    else if (no_match)
    {
        empty_text_->setText(QCoreApplication::translate(
                                 "PluginsDialog", "No plugin matches %1.")
                                 .arg(plain_text(filter_->text())));
    }
    else
    {
        empty_text_->setText(QCoreApplication::translate(
            "PluginsDialog",
            "Plugins are folders that you or your administrator put in the "
            "plugin folder. Studio does not download anything."));
    }
    // A selection that is hidden by the filter stays selected; the detail
    // belongs to it.
}

void PluginsDialog::on_current_row_changed()
{
    QListWidgetItem* item = list_->currentItem();
    selected_key_ =
        item != nullptr ? item->data(Qt::UserRole).toString() : QString();
    refresh_detail();
}

Switch* PluginsDialog::row_switch(const QString& plugin_id,
                                  const QString& folder) const
{
    for (int index = 0; index < list_->count(); ++index)
    {
        const QString key = list_->item(index)->data(Qt::UserRole).toString();
        const bool by_id = folder.isEmpty()
                               ? key.startsWith(plugin_id + QLatin1Char('|'))
                               : key == plugin_id + QLatin1Char('|') + folder;
        if (by_id)
        {
            auto* row =
                static_cast<Row*>(list_->itemWidget(list_->item(index)));
            return row != nullptr ? row->toggle_switch : nullptr;
        }
    }
    return nullptr;
}

StatusChip* PluginsDialog::row_chip(const QString& plugin_id,
                                    const QString& folder) const
{
    for (int index = 0; index < list_->count(); ++index)
    {
        const QString key = list_->item(index)->data(Qt::UserRole).toString();
        const bool match = folder.isEmpty()
                               ? key.startsWith(plugin_id + QLatin1Char('|'))
                               : key == plugin_id + QLatin1Char('|') + folder;
        if (match)
        {
            auto* row =
                static_cast<Row*>(list_->itemWidget(list_->item(index)));
            return row != nullptr ? row->chip : nullptr;
        }
    }
    return nullptr;
}

QStringList PluginsDialog::row_keys() const
{
    QStringList keys;
    for (int index = 0; index < list_->count(); ++index)
    {
        const QString key = list_->item(index)->data(Qt::UserRole).toString();
        if (!key.isEmpty())
            keys << key;
    }
    return keys;
}

bool PluginsDialog::select(const QString& plugin_id, const QString& folder)
{
    for (int index = 0; index < list_->count(); ++index)
    {
        const QString key = list_->item(index)->data(Qt::UserRole).toString();
        const bool match = folder.isEmpty()
                               ? key.startsWith(plugin_id + QLatin1Char('|'))
                               : key == plugin_id + QLatin1Char('|') + folder;
        if (match)
        {
            list_->setCurrentRow(index);
            show_details(true);
            return true;
        }
    }
    return false;
}

QString PluginsDialog::details_text() const
{
    const plugin_view* plugin = selected();
    return plugin != nullptr ? copy_details_text(*plugin) : QString();
}

// -- the detail ---------------------------------------------------------------

QString PluginsDialog::detail_signature(const plugin_view& plugin,
                                        const plugin_snapshot& snapshot)
{
    QStringList parts;
    parts << plugin.id << plugin.name << plugin.version << plugin.author
          << plugin.description << plugin.folder << plugin.key_id
          << plugin.key_name << plugin.key_approved_on.toString(Qt::ISODate)
          << plugin.hash << plugin.reason_code << plugin.detail
          << plugin.limit_name << plugin.capability_name
          << plugin.studio_version << plugin.expires.toString(Qt::ISODate)
          << plugin.used_copy_folder << plugin.used_copy_author
          << plugin.used_copy_id << plugin.isolation_missing
          << plugin.override_on.toString(Qt::ISODate) << plugin.runtime_name
          << plugin.status_text << plugin.adapter_address
          << plugin.adapter_protocol
          << QString::number(plugin.has_adapter_state)
          << QString::number(plugin.adapter_listening);
    parts << QString::number(static_cast<int>(plugin.state))
          << QString::number(static_cast<int>(plugin.note))
          << QString::number(static_cast<int>(plugin.trust))
          << QString::number(static_cast<int>(plugin.installed_for))
          << QString::number(static_cast<int>(plugin.isolation))
          << QString::number(static_cast<int>(plugin.timing))
          << QString::number(static_cast<int>(plugin.licence_reason))
          << QString::number(plugin.has_licence_report)
          << QString::number(static_cast<int>(plugin.licence_report_reason))
          << QString::number(static_cast<int>(plugin.used_copy_trust))
          << QString::number(plugin.back_off_seconds)
          << QString::number(plugin.attempt)
          << QString::number(plugin.failure_count)
          << QString::number(plugin.budget_us)
          << QString::number(plugin.wished_on)
          << QString::number(plugin.override_active)
          << QString::number(plugin.override_allowed)
          << QString::number(plugin.newer_than_used_copy)
          << QString::number(snapshot.can_run_plugins)
          << QString::number(snapshot.user_plugins_allowed);
    for (const plugin_addition& each : plugin.adds)
        parts << QString::number(static_cast<int>(each.kind)) << each.type_name
              << each.type_id << QString::number(each.max_instances)
              << QString::number(each.needs_settings) << each.panel_id;
    // The panels' names and menu entries, but never a view: a view changes
    // all the time and is the panel's, not the page's.
    for (const plugin_panel_decl& each : plugin.panels)
        parts << each.id << each.title << each.description;
    for (const plugin_instance_view& each : plugin.instances)
    {
        parts << QString::number(each.number) << each.point_id
              << each.places.join(QLatin1Char('\x1f'))
              << QString::number(static_cast<int>(each.state)) << each.refusal
              << each.reason << QString::number(each.settings_pending)
              << QString::number(each.transient);
    }
    for (const plugin_permission_view& each : plugin.permissions)
    {
        parts << each.id << QString::number(each.required) << each.reason
              << each.scope.join(QLatin1Char('\x1f'))
              << QString::number(each.turned_down)
              << QString::number(each.is_new);
    }
    for (const plugin_use& each : plugin.used_in)
        parts << each.text << each.target_id;
    for (const plugin_log_line& each : plugin.log)
        parts << each.time.toString(Qt::ISODate) << each.text;
    return parts.join(QLatin1Char('\x1e'));
}

void PluginsDialog::refresh_found()
{
    for (found_view& each : found_views_)
    {
        if (each.table.isNull() ||
            (!each.table->isVisibleTo(this) && !each.empty->isVisibleTo(this)))
            continue;
        const plugin_found_ptr found =
            backend_.found(each.plugin_id, each.number);
        if (!found || found->revision == each.revision)
            continue;
        each.revision = found->revision;
        const bool any = !found->rows.empty();
        each.empty->setVisible(!any);
        each.table->setVisible(any);
        each.table->setUpdatesEnabled(false);
        each.table->setRowCount(static_cast<int>(found->rows.size()));
        int row = 0;
        for (const plugin_found_row& line : found->rows)
        {
            const auto cell = [&each, row](int column, const QString& text)
            {
                auto* item = new QTableWidgetItem(plain_text(text));
                item->setFlags(item->flags() & ~Qt::ItemIsEditable);
                each.table->setItem(row, column, item);
            };
            cell(0,
                 QCoreApplication::translate("PluginsDialog", "%1 s")
                     .arg(static_cast<double>(line.time_ns) / 1e9, 0, 'f', 3));
            cell(1, line.place);
            cell(2,
                 line.received
                     ? QCoreApplication::translate("PluginsDialog", "Received")
                     : QCoreApplication::translate("PluginsDialog", "Sent"));
            cell(3, line.what);
            cell(4, line.kind);
            ++row;
        }
        each.table->setUpdatesEnabled(true);
        // What the store left out, and what is not shown.
        QStringList parts;
        if (found->dropped != 0 || found->refused != 0 ||
            found->over_budget != 0)
        {
            parts << QCoreApplication::translate(
                         "PluginsDialog",
                         "Left out: %1 dropped to stay within the limits, %2 "
                         "refused, %3 over the rate limit.")
                         .arg(found->dropped)
                         .arg(found->refused)
                         .arg(found->over_budget);
        }
        if (found->held > found->rows.size())
        {
            parts << QCoreApplication::translate("PluginsDialog",
                                                 "Showing the newest %1 of %2.")
                         .arg(found->rows.size())
                         .arg(found->held);
        }
        each.counts->setText(parts.join(QLatin1Char(' ')));
        each.counts->setVisible(!parts.isEmpty());
    }
}

void PluginsDialog::add_instance_of(const plugin_view& plugin,
                                    const plugin_addition& point)
{
    // A point with nothing to ask for is made at once. One with settings to
    // ask for asks first, and nothing is made if the person cancels.
    if (point.asks.empty())
    {
        backend_.add_instance(plugin.id, point.type_id, {});
        return;
    }
    auto* ask =
        new PluginInstanceDialog(plugin, point, backend_.place_names(), this);
    connect(ask, &QDialog::finished, ask, &QObject::deleteLater);
    const QString plugin_id = plugin.id;
    const QString point_id = point.type_id;
    connect(ask, &QDialog::accepted, this, [this, ask, plugin_id, point_id]
            { backend_.add_instance(plugin_id, point_id, ask->values()); });
    ask->open();
}

void PluginsDialog::refresh_detail()
{
    const plugin_view* plugin = selected();
    const plugin_snapshot& snapshot = *snapshot_;

    // The state of the selected plugin, announced once when it changes.
    if (plugin != nullptr)
    {
        const QString state_key =
            key_of(*plugin) + QLatin1Char('|') +
            QString::number(static_cast<int>(plugin->state));
        if (!announced_state_key_.isEmpty() &&
            announced_state_key_.section(QLatin1Char('|'), 0, 1) ==
                key_of(*plugin) &&
            announced_state_key_ != state_key && isVisible())
        {
            announce_polite(
                this,
                QCoreApplication::translate("PluginsDialog", "%1, %2")
                    .arg(plain_text(plugin->name), state_text(plugin->state)));
        }
        announced_state_key_ = state_key;
    }
    else
    {
        announced_state_key_.clear();
    }

    // Footer.
    QString remove_reason;
    bool can_remove = plugin != nullptr &&
                      plugin->state != plugin_state::not_installed &&
                      plugin->installed_for == plugin_installed_for::you_only;
    if (plugin != nullptr &&
        plugin->installed_for == plugin_installed_for::everyone)
        remove_reason = QCoreApplication::translate(
            "PluginsDialog", "Installed by your administrator");
    else if (plugin != nullptr &&
             plugin->installed_for == plugin_installed_for::with_studio)
        remove_reason =
            QCoreApplication::translate("PluginsDialog", "Came with Studio");
    remove_->setEnabled(can_remove);
    remove_->setToolTip(remove_reason);
    remove_->setAccessibleDescription(remove_reason);
    copy_->setEnabled(plugin != nullptr);

    const QString signature =
        plugin != nullptr ? detail_signature(*plugin, snapshot) : QString();
    if (signature == shown_detail_signature_ && detail_ != nullptr &&
        detail_->layout() != nullptr)
        return;
    shown_detail_signature_ = signature;
    found_views_.clear();

    const bool had_focus = detail_ != nullptr &&
                           detail_->isAncestorOf(QApplication::focusWidget());
    const int scroll_position = detail_scroll_->verticalScrollBar()->value();

    auto* root = new QWidget();
    auto* layout = new QVBoxLayout(root);
    layout->setContentsMargins(0, 0, 8, 8);
    layout->setSpacing(10);
    detail_scroll_->setWidget(root);
    detail_ = root;

    if (plugin == nullptr)
    {
        auto* none = make_muted_label(
            QCoreApplication::translate("PluginsDialog",
                                        "Select a plugin to see its details."),
            root);
        none->setObjectName(QStringLiteral("pluginsNoSelection"));
        layout->addWidget(none);
        layout->addStretch(1);
        return;
    }
    const plugin_view& view = *plugin;
    const plugin_view copy_of_view = view;

    // -- heading: name and the state chip. There is no "Plugin" mark: all of
    // this dialog is about plugins, and the mark took room from the name.
    auto* heading_row = new QHBoxLayout();
    heading_row->setSpacing(8);
    auto* name = new ElidedLabel(root);
    name->setFont(Theme::instance().font(text_style::title));
    name->setObjectName(QStringLiteral("pluginDetailName"));
    name->set_full_text(view.name);
    heading_row->addWidget(name, 1, Qt::AlignVCenter);
    auto* chip =
        new StatusChip(state_text(view.state), chip_kind(view.state), root);
    chip->setObjectName(QStringLiteral("pluginDetailChip"));
    heading_row->addWidget(chip, 0, Qt::AlignVCenter);
    layout->addLayout(heading_row);

    // -- why and what to do
    const plugin_note_text note = note_for(view);
    if (note.shown)
    {
        auto* banner = make_plain_note(root);
        banner->setObjectName(QStringLiteral("pluginDetailNote"));
        banner->set_kind(note.kind);
        banner->set_text(note.text);
        layout->addWidget(banner);
        if (!note.actions.empty())
        {
            // The actions wrap to another line at large text.
            auto* actions_box = new QWidget(root);
            auto* actions = new FlowLayout(nullptr);
            actions_box->setLayout(actions);
            for (const plugin_action action : note.actions)
            {
                // The step to take next is a normal button, so that it is
                // seen and its edge lines up with the banner. The others are
                // quiet.
                QPushButton* button =
                    make_button(action_text(action),
                                is_next_step(action) ? nullptr : "quiet", root,
                                QStringLiteral("pluginAction.%1")
                                    .arg(static_cast<int>(action)));
                connect(button, &QPushButton::clicked, this,
                        [this, action, copy_of_view]
                        { do_action(action, copy_of_view); });
                button->setParent(actions_box);
                actions->addWidget(button);
            }
            layout->addWidget(actions_box);
        }
    }
    else if (view.state == plugin_state::off && !snapshot.can_run_plugins)
    {
        // A build that cannot run plugins: the wish is kept and the plugin
        // stays off, and it says why.
        auto* banner = make_plain_note(root);
        banner->setObjectName(QStringLiteral("pluginDetailNote"));
        banner->set_kind(NoteBanner::kind::info);
        banner->set_text(not_available_in_build());
        layout->addWidget(banner);
    }

    // -- what the plugin said of its licence check. It sits under the banner
    // for the state, where a disagreement is seen, and not among the facts.
    if (view.has_licence_report &&
        view.licence_report_reason != vss::license::reason::ok)
    {
        QString text =
            QCoreApplication::translate(
                "PluginsDialog", "This plugin did not accept the licence: %1")
                .arg(reason_sentence(view.licence_report_reason,
                                     view.licence_status));
        // Studio looked and found nothing wrong, so one of them is wrong.
        if (view.licence_reason == vss::license::reason::ok &&
            view.state != plugin_state::needs_licence)
        {
            text += QLatin1Char(' ') +
                    QCoreApplication::translate(
                        "PluginsDialog",
                        "Studio and the plugin disagree. Check that Studio "
                        "and the plugin are both up to date.");
        }
        auto* report = make_plain_note(root);
        report->setObjectName(QStringLiteral("pluginDetailLicenceReport"));
        report->set_kind(NoteBanner::kind::warn);
        report->set_text(text);
        layout->addWidget(report);
    }

    // -- the definition list, in two groups: who made it and what it adds,
    // then the technical facts, which come after what it may do.
    const auto make_form = []
    {
        auto* result = new WrappedFormLayout();
        result->setLabelAlignment(Qt::AlignLeft | Qt::AlignTop);
        result->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        result->setRowWrapPolicy(QFormLayout::WrapLongRows);
        result->setHorizontalSpacing(16);
        result->setVerticalSpacing(8);
        return result;
    };
    QFormLayout* form = make_form();
    QFormLayout* technical = make_form();
    QFormLayout* current = form;
    const auto row =
        [&](const QString& label, QWidget* value, const QString& object_name)
    {
        value->setObjectName(object_name);
        current->addRow(make_muted_label(label, root), value);
    };

    if (!view.adds.empty())
    {
        // One label for each addition. Text from a plugin never holds a line
        // break, so a break in one label would be removed.
        auto* adds_box = new QWidget(root);
        auto* adds_layout = new QVBoxLayout(adds_box);
        adds_layout->setContentsMargins(0, 0, 0, 0);
        adds_layout->setSpacing(2);
        for (const plugin_addition& each : view.adds)
            adds_layout->addWidget(make_plain_label(
                addition_text(each, view.theme), adds_box, text_style::body,
                true));
        row(QCoreApplication::translate("PluginsDialog", "What it adds"),
            adds_box, QStringLiteral("pluginDetailAdds"));
    }
    if (!plain_text(view.description).isEmpty())
    {
        row(QCoreApplication::translate("PluginsDialog", "Description"),
            make_plain_label(view.description, root, text_style::body, true),
            QStringLiteral("pluginDetailDescription"));
    }
    if (!plain_text(view.version).isEmpty())
    {
        row(QCoreApplication::translate("PluginsDialog", "Version"),
            make_fixed_label(plain_text(view.version), root),
            QStringLiteral("pluginDetailVersion"));
    }
    row(QCoreApplication::translate("PluginsDialog", "Made by"),
        make_plain_label(view.trust == plugin_trust::official
                             ? display_author(view)
                             : view.author,
                         root, text_style::body, true),
        QStringLiteral("pluginDetailAuthor"));
    // What the running plugin last said of itself: its own words, as text.
    if (!plain_text(view.status_text).isEmpty())
    {
        row(QCoreApplication::translate("PluginsDialog", "Status"),
            make_plain_label(view.status_text, root, text_style::body, true),
            QStringLiteral("pluginDetailStatus"));
    }
    // What an adapter said it listens on, as the plugin's own words.
    if (view.has_adapter_state)
    {
        const QString address = plain_text(view.adapter_address);
        const QString protocol = plain_text(view.adapter_protocol);
        QString text;
        if (!view.adapter_listening)
            text = QCoreApplication::translate("PluginsDialog",
                                               "Not waiting for a connection");
        else if (protocol.isEmpty())
            text = QCoreApplication::translate("PluginsDialog",
                                               "Waiting for a connection at %1")
                       .arg(address);
        else
            text = QCoreApplication::translate("PluginsDialog",
                                               "Waiting for a connection at "
                                               "%1 (%2)")
                       .arg(address, protocol);
        row(QCoreApplication::translate("PluginsDialog", "Listening"),
            make_plain_label(text, root, text_style::body, true),
            QStringLiteral("pluginDetailListening"));
    }

    // Signature, with the badge for an official plugin only.
    if (view.state != plugin_state::not_installed)
    {
        auto* signature_box = new QWidget(root);
        auto* signature_layout = new QVBoxLayout(signature_box);
        signature_layout->setContentsMargins(0, 0, 0, 0);
        signature_layout->setSpacing(4);
        auto* sentence_row = new QHBoxLayout();
        sentence_row->setSpacing(8);
        QLabel* sentence =
            make_plain_label(signature_sentence(view), signature_box);
        sentence->setObjectName(QStringLiteral("pluginDetailSignatureText"));
        const bool official = view.trust == plugin_trust::official;
        // The badge follows the sentence. With the sentence stretched across
        // the pane it sat at the far edge, away from the words it belongs to.
        // The sentence is held to the width of one line and given nearly all
        // the stretch, so it takes that width and the badge is next to it,
        // and where the pane is narrower the sentence still wraps. (A wrapping
        // label that is not stretched is given about half its width, and one
        // that shares the stretch equally with a spacer does not reach it.)
        if (official)
        {
            sentence->setMaximumWidth(
                sentence->fontMetrics().horizontalAdvance(sentence->text()) +
                4);
        }
        sentence_row->addWidget(sentence, official ? 1000 : 1);
        if (official)
        {
            // Only the host's own trust level draws this; nothing a plugin
            // says about itself can.
            auto* badge =
                new Tag(official_badge_text(), Tag::variant::ok, signature_box);
            badge->setObjectName(QStringLiteral("pluginOfficialBadge"));
            badge->setAccessibleName(official_badge_text());
            sentence_row->addWidget(badge, 0, Qt::AlignTop);
            sentence_row->addStretch(1);
        }
        signature_layout->addLayout(sentence_row);
        if (view.trust == plugin_trust::unknown_key)
        {
            QPushButton* import_button =
                make_button(QCoreApplication::translate(
                                "PluginsDialog", "Import the author's key..."),
                            "quiet", signature_box,
                            QStringLiteral("pluginDetailImportKey"));
            connect(import_button, &QPushButton::clicked, this,
                    [this] { import_key(); });
            signature_layout->addWidget(import_button, 0, Qt::AlignLeft);
        }
        signature_layout->addWidget(make_muted_label(
            QCoreApplication::translate(
                "PluginsDialog",
                "A signature shows who made a plugin and that its files "
                "are unchanged. It does not show that the plugin is "
                "safe."),
            signature_box, text_style::caption));
        const QString runtime = runtime_line(view);
        if (!runtime.isEmpty())
        {
            auto* warn = make_plain_note(signature_box);
            warn->setObjectName(QStringLiteral("pluginDetailRuntime"));
            warn->set_kind(NoteBanner::kind::warn);
            warn->set_text(runtime);
            signature_layout->addWidget(warn);
        }
        row(QCoreApplication::translate("PluginsDialog", "Signature"),
            signature_box, QStringLiteral("pluginDetailSignature"));
    }

    if (view.trust == plugin_trust::third_party && !view.key_id.isEmpty())
    {
        auto* key_box = new QWidget(root);
        auto* key_layout = new QVBoxLayout(key_box);
        key_layout->setContentsMargins(0, 0, 0, 0);
        key_layout->setSpacing(4);
        const QString key_text =
            view.key_approved_on.isValid()
                ? QCoreApplication::translate("PluginsDialog",
                                              "%1, approved on %2")
                      .arg(plain_text(view.key_id),
                           QLocale().toString(view.key_approved_on,
                                              QLocale::LongFormat))
                : plain_text(view.key_id);
        auto* key_label = make_plain_label(key_text, key_box);
        key_label->setObjectName(QStringLiteral("pluginDetailKeyText"));
        key_layout->addWidget(key_label);
        QPushButton* remove_key_button = make_button(
            QCoreApplication::translate("PluginsDialog", "Remove this key..."),
            "quiet", key_box, QStringLiteral("pluginDetailRemoveKey"));
        connect(remove_key_button, &QPushButton::clicked, this,
                [this, copy_of_view] { remove_key(copy_of_view); });
        key_layout->addWidget(remove_key_button, 0, Qt::AlignLeft);
        row(QCoreApplication::translate("PluginsDialog", "Signing key"),
            key_box, QStringLiteral("pluginDetailKey"));
    }

    // From here on the rows are the technical facts.
    current = technical;

    if (!view.fingerprint.isEmpty())
    {
        auto* print_box = new QWidget(root);
        auto* print_layout = new QHBoxLayout(print_box);
        print_layout->setContentsMargins(0, 0, 0, 0);
        print_layout->setSpacing(6);
        auto* print = make_fixed_label(plain_text(view.fingerprint), print_box);
        print->setObjectName(QStringLiteral("pluginDetailFingerprintText"));
        print_layout->addWidget(print, 0, Qt::AlignVCenter);
        auto* copy_button = new CopyButton(print_box);
        copy_button->setObjectName(
            QStringLiteral("pluginDetailFingerprintCopy"));
        copy_button->set_copy_text(
            plain_text(view.fingerprint),
            QCoreApplication::translate("PluginsDialog", "fingerprint"));
        connect(copy_button, &CopyButton::copied, this,
                [this]
                {
                    ToastManager::instance().show(
                        this, QCoreApplication::translate(
                                  "PluginsDialog", "Fingerprint copied."));
                });
        print_layout->addWidget(copy_button, 0, Qt::AlignVCenter);
        print_layout->addStretch(1);
        row(QCoreApplication::translate("PluginsDialog", "Fingerprint"),
            print_box, QStringLiteral("pluginDetailFingerprint"));
    }

    if (view.expires.isValid())
    {
        row(QCoreApplication::translate("PluginsDialog", "Expires"),
            make_plain_label(
                QLocale().toString(view.expires, QLocale::LongFormat), root),
            QStringLiteral("pluginDetailExpires"));
    }

    if (view.state == plugin_state::needs_licence)
    {
        row(QCoreApplication::translate("PluginsDialog", "Licence"),
            make_plain_label(
                reason_sentence(view.licence_reason, view.licence_status),
                root),
            QStringLiteral("pluginDetailLicence"));
    }
    else if (view.trust == plugin_trust::official &&
             (view.state == plugin_state::available ||
              view.state == plugin_state::starting ||
              view.state == plugin_state::off ||
              view.state == plugin_state::stopped))
    {
        row(QCoreApplication::translate("PluginsDialog", "Licence"),
            make_plain_label(QCoreApplication::translate(
                                 "PluginsDialog", "Included in your licence"),
                             root),
            QStringLiteral("pluginDetailLicence"));
    }

    if (view.state != plugin_state::not_installed)
    {
        // "Beside the data" means nothing until it is explained, and a person
        // should not have to hover to learn it, so the sentence is shown.
        auto* timing_box = new QWidget(root);
        auto* timing_layout = new QVBoxLayout(timing_box);
        timing_layout->setContentsMargins(0, 0, 0, 0);
        timing_layout->setSpacing(2);
        auto* timing = make_plain_label(timing_text(view.timing), timing_box);
        timing->setObjectName(QStringLiteral("pluginDetailTimingText"));
        timing_layout->addWidget(timing);
        auto* timing_sentence_label = make_muted_label(
            timing_sentence(view), timing_box, text_style::caption);
        timing_sentence_label->setObjectName(
            QStringLiteral("pluginDetailTimingSentence"));
        timing_layout->addWidget(timing_sentence_label);
        row(QCoreApplication::translate("PluginsDialog", "Timing"), timing_box,
            QStringLiteral("pluginDetailTiming"));

        auto* isolation_box = new QWidget(root);
        auto* isolation_layout = new QHBoxLayout(isolation_box);
        isolation_layout->setContentsMargins(0, 0, 0, 0);
        isolation_layout->setSpacing(8);
        auto* isolation = make_plain_label(isolation_text(view), isolation_box);
        isolation->setObjectName(QStringLiteral("pluginDetailIsolationText"));
        isolation_layout->addWidget(isolation, 1);
        if (view.override_active)
        {
            QPushButton* undo = make_button(
                QCoreApplication::translate("PluginsDialog", "Undo"), "quiet",
                isolation_box, QStringLiteral("pluginDetailUndoIsolation"));
            connect(undo, &QPushButton::clicked, this,
                    [this, copy_of_view]
                    {
                        backend_.set_no_isolation(copy_of_view.id,
                                                  copy_of_view.hash, false);
                    });
            isolation_layout->addWidget(undo, 0, Qt::AlignTop);
        }
        row(QCoreApplication::translate("PluginsDialog", "Isolation"),
            isolation_box, QStringLiteral("pluginDetailIsolation"));

        row(QCoreApplication::translate("PluginsDialog", "Installed for"),
            make_plain_label(installed_for_text(view.installed_for), root),
            QStringLiteral("pluginDetailInstalledFor"));
    }

    if (!view.folder.isEmpty())
    {
        auto* folder_box = new QWidget(root);
        auto* folder_layout = new QVBoxLayout(folder_box);
        folder_layout->setContentsMargins(0, 0, 0, 0);
        folder_layout->setSpacing(4);
        auto* path = make_fixed_label(plain_text(view.folder), folder_box);
        path->setWordWrap(true);
        path->setObjectName(QStringLiteral("pluginDetailFolderText"));
        folder_layout->addWidget(path);
        // The actions are together under the path. The copy button used to be
        // at the far edge of the pane, away from the path it copies, where
        // the fingerprint's sits beside its value.
        auto* path_actions = new QHBoxLayout();
        path_actions->setSpacing(6);
        QPushButton* show = make_button(
            QCoreApplication::translate("PluginsDialog", "Show in folder"),
            "quiet", folder_box, QStringLiteral("pluginDetailShowFolder"));
        connect(show, &QPushButton::clicked, this,
                [this, copy_of_view]
                {
                    if (opener_)
                        opener_(open_path_text(copy_of_view));
                    else
                        QDesktopServices::openUrl(
                            QUrl::fromLocalFile(open_path_text(copy_of_view)));
                });
        path_actions->addWidget(show, 0, Qt::AlignVCenter);
        auto* copy_button = new CopyButton(folder_box);
        copy_button->setObjectName(QStringLiteral("pluginDetailFolderCopy"));
        copy_button->set_copy_text(
            plain_text(view.folder),
            QCoreApplication::translate("PluginsDialog", "folder path"));
        connect(copy_button, &CopyButton::copied, this,
                [this]
                {
                    ToastManager::instance().show(
                        this, QCoreApplication::translate("PluginsDialog",
                                                          "Path copied."));
                });
        path_actions->addWidget(copy_button, 0, Qt::AlignVCenter);
        path_actions->addStretch(1);
        folder_layout->addLayout(path_actions);
        row(QCoreApplication::translate("PluginsDialog", "Folder"), folder_box,
            QStringLiteral("pluginDetailFolder"));
    }
    layout->addLayout(form);

    // -- what it may do
    if (!view.permissions.empty())
    {
        auto* permissions_heading = make_plain_label(
            QCoreApplication::translate("PluginsDialog", "What it may do"),
            root, text_style::heading);
        permissions_heading->setObjectName(QStringLiteral("pluginDetailMayDo"));
        layout->addWidget(permissions_heading);
        // A reason is shown in quotation marks, and this one line says whose
        // words they are.
        const bool has_reason = std::any_of(
            view.permissions.begin(), view.permissions.end(),
            [](const plugin_permission_view& each)
            { return !each.reason.isEmpty(); });
        if (has_reason)
        {
            auto* whose = make_muted_label(
                QCoreApplication::translate(
                    "PluginsDialog",
                    "The words in quotation marks are the plugin's own."),
                root, text_style::caption);
            whose->setObjectName(QStringLiteral("pluginDetailReasonsNote"));
            layout->addWidget(whose);
        }
        for (const plugin_permission_view& each : view.permissions)
        {
            const QString reason =
                each.reason.isEmpty() ? QString() : quoted(each.reason);
            QFrame* line = make_permission_row(
                permission_sentence(each), is_amber_permission(each.id),
                !each.turned_down,
                each.turned_down ? QCoreApplication::translate("PluginsDialog",
                                                               "Not allowed")
                                 : QString(),
                reason, root);
            line->setObjectName(QStringLiteral("permission.") + each.id);
            layout->addWidget(line);
        }
        QPushButton* change = make_button(
            QCoreApplication::translate("PluginsDialog",
                                        "Change what it may do..."),
            "quiet", root, QStringLiteral("pluginDetailChangePermissions"));
        const bool by_administrator =
            view.installed_for == plugin_installed_for::everyone;
        const bool decidable = view.state == plugin_state::needs_decision ||
                               view.state == plugin_state::off ||
                               view.state == plugin_state::available ||
                               view.state == plugin_state::starting ||
                               view.state == plugin_state::stopped ||
                               view.state == plugin_state::needs_licence;
        change->setEnabled(!by_administrator && decidable);
        if (by_administrator)
        {
            change->setToolTip(QCoreApplication::translate(
                "PluginsDialog", "Set by your administrator"));
            change->setAccessibleDescription(QCoreApplication::translate(
                "PluginsDialog", "Set by your administrator"));
        }
        connect(change, &QPushButton::clicked, this,
                [this, copy_of_view] { review(copy_of_view, true); });
        layout->addWidget(change, 0, Qt::AlignLeft);
    }

    // -- what it runs
    if (!view.adds.empty())
    {
        auto* runs_heading = make_plain_label(
            QCoreApplication::translate("PluginsDialog", "What it runs"), root,
            text_style::heading);
        layout->addWidget(runs_heading);
        if (view.instances.empty())
        {
            // "Nothing is set up yet" is true only when the person can set
            // something up from here. A plugin whose panel makes what it runs
            // says where to go.
            const plugin_panel_decl* managing = nullptr;
            for (const plugin_addition& point : view.adds)
            {
                if (point.panel_id.isEmpty() || managing != nullptr)
                    continue;
                for (const plugin_panel_decl& panel : view.panels)
                {
                    if (panel.id == point.panel_id)
                        managing = &panel;
                }
            }
            auto* none = make_muted_label(
                managing != nullptr
                    ? QCoreApplication::translate("PluginsDialog",
                                                  "Open %1 to set it up.")
                          .arg(plain_text(managing->title))
                    : QCoreApplication::translate("PluginsDialog",
                                                  "Nothing is set up yet."),
                root);
            none->setObjectName(QStringLiteral("pluginDetailNoInstances"));
            layout->addWidget(none);
        }
        for (const plugin_instance_view& instance : view.instances)
        {
            auto* row_box = new QVBoxLayout();
            row_box->setSpacing(2);
            auto* row_line = new QHBoxLayout();
            row_line->setSpacing(8);
            auto* point_label = make_plain_label(instance.point_name, root,
                                                 text_style::body, true);
            point_label->setObjectName(QStringLiteral("pluginInstanceName"));
            row_line->addWidget(point_label, 1);
            auto* state_label =
                make_muted_label(instance_state_text(instance.state), root);
            state_label->setObjectName(QStringLiteral("pluginInstanceState"));
            row_line->addWidget(state_label, 0, Qt::AlignTop);
            QPushButton* take_away = make_button(
                instance.transient
                    ? QCoreApplication::translate("PluginsDialog", "Stop")
                    : QCoreApplication::translate("PluginsDialog", "Remove"),
                "quiet", root, QStringLiteral("pluginInstanceRemove"));
            take_away->setAccessibleName(
                (instance.transient
                     ? QCoreApplication::translate("PluginsDialog", "Stop %1")
                     : QCoreApplication::translate("PluginsDialog",
                                                   "Remove %1"))
                    .arg(plain_text(instance.point_name)));
            const QString plugin_id = view.id;
            const quint64 number = instance.number;
            connect(take_away, &QPushButton::clicked, this,
                    [this, plugin_id, number]
                    { backend_.remove_instance(plugin_id, number); });
            row_line->addWidget(take_away, 0, Qt::AlignTop);
            row_box->addLayout(row_line);
            if (instance.transient)
            {
                // Which panel made it: the one of the point it is of.
                QString panel_title;
                for (const plugin_addition& point : view.adds)
                {
                    if (point.type_id != instance.point_id)
                        continue;
                    for (const plugin_panel_decl& panel : view.panels)
                    {
                        if (panel.id == point.panel_id)
                            panel_title = plain_text(panel.title);
                    }
                }
                auto* started = make_muted_label(
                    panel_title.isEmpty()
                        ? QCoreApplication::translate(
                              "PluginsDialog",
                              "Started from a panel. It is not saved with "
                              "the setup.")
                        : QCoreApplication::translate(
                              "PluginsDialog",
                              "Started from the panel %1. It is not saved "
                              "with the setup.")
                              .arg(panel_title),
                    root, text_style::caption);
                started->setObjectName(QStringLiteral("pluginInstanceFromPanel"));
                row_box->addWidget(started);
            }
            if (instance.state == plugin_instance_state::refused)
            {
                row_box->addWidget(make_muted_label(instance.refusal, root,
                                                    text_style::caption));
                if (!instance.reason.trimmed().isEmpty())
                {
                    auto* says = make_plain_label(
                        QCoreApplication::translate("PluginsDialog",
                                                    "The plugin says: %1")
                            .arg(quoted(instance.reason)),
                        root, text_style::caption, true);
                    says->setObjectName(QStringLiteral("pluginInstanceSays"));
                    row_box->addWidget(says);
                }
            }
            if (instance.settings_pending)
            {
                row_box->addWidget(make_muted_label(
                    QCoreApplication::translate("PluginsDialog",
                                                "Sending the new settings"),
                    root, text_style::caption));
            }
            layout->addLayout(row_box);
            if (instance.decoder)
            {
                // What the decoder found: a plain table that the timer
                // fills from the instance's store.
                auto* found_heading =
                    make_plain_label(QCoreApplication::translate(
                                         "PluginsDialog", "What it found"),
                                     root, text_style::body);
                layout->addWidget(found_heading);
                layout->addWidget(make_muted_label(
                    QCoreApplication::translate(
                        "PluginsDialog", "These words come from the plugin."),
                    root, text_style::caption));
                found_view made;
                made.plugin_id = view.id;
                made.number = instance.number;
                made.empty =
                    make_muted_label(QCoreApplication::translate(
                                         "PluginsDialog", "Nothing found yet."),
                                     root);
                made.empty->setObjectName(QStringLiteral("pluginFoundEmpty"));
                layout->addWidget(made.empty);
                made.counts = make_muted_label({}, root, text_style::caption);
                made.counts->setObjectName(QStringLiteral("pluginFoundCounts"));
                made.counts->setVisible(false);
                layout->addWidget(made.counts);
                made.table = new QTableWidget(0, 5, root);
                made.table->setObjectName(QStringLiteral("pluginFoundTable"));
                made.table->setHorizontalHeaderLabels(
                    {QCoreApplication::translate("PluginsDialog", "Time"),
                     QCoreApplication::translate("PluginsDialog", "Place"),
                     QCoreApplication::translate("PluginsDialog", "Direction"),
                     QCoreApplication::translate("PluginsDialog", "What"),
                     QCoreApplication::translate("PluginsDialog", "Kind")});
                made.table->setEditTriggers(QAbstractItemView::NoEditTriggers);
                made.table->setSelectionBehavior(QAbstractItemView::SelectRows);
                made.table->setSelectionMode(
                    QAbstractItemView::SingleSelection);
                made.table->verticalHeader()->setVisible(false);
                made.table->horizontalHeader()->setStretchLastSection(true);
                made.table->setMinimumHeight(160);
                made.table->setVisible(false);
                made.table->setAccessibleName(
                    QCoreApplication::translate("PluginsDialog",
                                                "What %1 found")
                        .arg(plain_text(instance.point_name)));
                layout->addWidget(made.table);
                found_views_.push_back(std::move(made));
            }
        }
        // What can still be added: the points that have room, and can be
        // started without settings Studio cannot ask for yet.
        QPushButton* add_instance =
            make_button(QCoreApplication::translate("PluginsDialog", "Add..."),
                        "quiet", root, QStringLiteral("pluginInstanceAdd"));
        auto* menu = new QMenu(add_instance);
        int offered = 0;
        int by_hand = 0;
        for (const plugin_addition& point : view.adds)
        {
            // A point that a panel manages is not offered here: the panel
            // makes its instances.
            if (!point.panel_id.isEmpty())
                continue;
            ++by_hand;
            int have = 0;
            for (const plugin_instance_view& each : view.instances)
            {
                if (each.point_id == point.type_id)
                    ++have;
            }
            const bool room = have < point.max_instances;
            QAction* entry = menu->addAction(plain_text(point.type_name));
            entry->setEnabled(room && !point.needs_settings);
            if (point.needs_settings)
                entry->setToolTip(QCoreApplication::translate(
                    "PluginsDialog",
                    "This needs settings that Studio cannot ask for yet."));
            else if (!room)
                entry->setToolTip(QCoreApplication::translate(
                    "PluginsDialog", "The plugin allows no more of these."));
            if (room && !point.needs_settings)
                ++offered;
            connect(entry, &QAction::triggered, this,
                    [this, plugin_copy = view, point_copy = point]
                    { add_instance_of(plugin_copy, point_copy); });
        }
        add_instance->setMenu(menu);
        const bool usable = view.state != plugin_state::cannot_be_used &&
                            view.state != plugin_state::needs_newer_studio &&
                            view.state != plugin_state::blocked &&
                            view.state != plugin_state::not_used;
        add_instance->setEnabled(usable && offered > 0);
        // With nothing here to add, the button would only be a dead end.
        add_instance->setVisible(by_hand > 0);
        layout->addWidget(add_instance, 0, Qt::AlignLeft);
        // A button that cannot be pressed says why, in words beside it.
        if (usable && by_hand > 0 && offered == 0)
        {
            const bool settings_block = std::any_of(
                view.adds.begin(), view.adds.end(),
                [](const plugin_addition& each) { return each.needs_settings; });
            auto* why = make_muted_label(
                settings_block
                    ? QCoreApplication::translate(
                          "PluginsDialog",
                          "Nothing can be added from here yet. Everything this "
                          "plugin adds needs a secret, and Studio cannot ask "
                          "for that yet.")
                    : QCoreApplication::translate(
                          "PluginsDialog",
                          "The plugin allows no more of what it adds."),
                root, text_style::caption);
            why->setObjectName(QStringLiteral("pluginInstanceAddWhy"));
            layout->addWidget(why);
        }
    }

    // -- its panels
    if (!view.panels.empty())
    {
        auto* panels_heading = make_plain_label(
            QCoreApplication::translate("PluginsDialog", "Panels"), root,
            text_style::heading);
        layout->addWidget(panels_heading);
        const bool can_open = view.state == plugin_state::available;
        auto* buttons = new QWidget(root);
        auto* flow = new FlowLayout(nullptr, 8, 6);
        buttons->setLayout(flow);
        for (const plugin_panel_decl& panel : view.panels)
        {
            QPushButton* open = make_button(
                QCoreApplication::translate("PluginsDialog", "Open %1")
                    .arg(plain_text(panel.title)),
                "secondary", root, QStringLiteral("pluginPanelOpen"));
            open->setProperty("panelId", panel.id);
            open->setEnabled(can_open);
            const QString description = plain_text(panel.description);
            if (!can_open)
            {
                const QString why = QCoreApplication::translate(
                    "PluginsDialog", "Switch the plugin on to open its panel.");
                open->setToolTip(why);
                open->setAccessibleDescription(why);
            }
            else if (!description.isEmpty())
            {
                open->setToolTip(description);
                open->setAccessibleDescription(description);
            }
            const QString plugin_id = view.id;
            const QString panel_id = panel.id;
            connect(open, &QPushButton::clicked, this,
                    [this, plugin_id, panel_id]
                    {
                        Q_EMIT panel_requested(plugin_id, panel_id);
                        accept();
                    });
            flow->addWidget(open);
        }
        layout->addWidget(buttons);
    }

    // -- where it is used
    auto* used_heading = make_plain_label(
        QCoreApplication::translate("PluginsDialog", "Used in this setup"),
        root, text_style::heading);
    layout->addWidget(used_heading);
    const std::vector<plugin_use> uses = uses_of(view, backend_.place_names());
    if (uses.empty())
    {
        auto* none =
            make_muted_label(QCoreApplication::translate(
                                 "PluginsDialog", "Not used in this setup."),
                             root);
        none->setObjectName(QStringLiteral("pluginDetailNotUsed"));
        layout->addWidget(none);
    }
    for (const plugin_use& use : uses)
    {
        auto* use_row = new QHBoxLayout();
        use_row->setSpacing(8);
        use_row->addWidget(
            make_plain_label(use.text, root, text_style::body, true), 1);
        QPushButton* show =
            make_button(QCoreApplication::translate("PluginsDialog", "Show"),
                        "quiet", root, QStringLiteral("pluginDetailShowUse"));
        show->setAccessibleDescription(plain_text(use.text));
        const QString target = use.target_id;
        connect(show, &QPushButton::clicked, this,
                [this, target]
                {
                    Q_EMIT show_on_canvas(target);
                    accept();
                });
        use_row->addWidget(show, 0, Qt::AlignTop);
        layout->addLayout(use_row);
    }

    // -- the technical facts, after what the plugin may do and where it is
    // used, because that is what a person decides on
    if (technical->rowCount() > 0)
    {
        auto* technical_heading = make_plain_label(
            QCoreApplication::translate("PluginsDialog", "Technical details"),
            root, text_style::heading);
        technical_heading->setObjectName(
            QStringLiteral("pluginDetailTechnical"));
        layout->addWidget(technical_heading);
        layout->addLayout(technical);
    }
    else
    {
        // Never added to a layout, so nothing else owns it.
        delete technical;
    }

    // -- the log
    if (!view.log.empty())
    {
        const int shown =
            std::min<int>(kMaxLogLines, static_cast<int>(view.log.size()));
        auto* log = new Disclosure(
            QCoreApplication::translate("PluginsDialog", "Recent messages (%1)")
                .arg(shown),
            root);
        log->setObjectName(QStringLiteral("pluginDetailLog"));
        auto* content = new QWidget();
        auto* content_layout = new QVBoxLayout(content);
        content_layout->setContentsMargins(0, 4, 0, 0);
        content_layout->setSpacing(6);
        auto* text = new QPlainTextEdit(content);
        text->setObjectName(QStringLiteral("pluginDetailLogText"));
        text->setReadOnly(true);
        text->setLineWrapMode(QPlainTextEdit::WidgetWidth);
        text->setFont(Theme::instance().font(text_style::data));
        text->setAccessibleName(
            QCoreApplication::translate("PluginsDialog", "Messages from %1")
                .arg(plain_text(view.name)));
        text->setMinimumHeight(120);
        QStringList lines;
        const int first = static_cast<int>(view.log.size()) - shown;
        for (int index = first; index < static_cast<int>(view.log.size());
             ++index)
        {
            const plugin_log_line& line =
                view.log[static_cast<std::size_t>(index)];
            // The host's log lines carry no time; a line that has one shows it.
            if (line.time.isValid())
                lines << QStringLiteral("%1 %2").arg(
                    QLocale().toString(line.time, QLocale::ShortFormat),
                    plain_text(line.text));
            else
                lines << plain_text(line.text);
        }
        text->setPlainText(lines.join(QLatin1Char('\n')));
        content_layout->addWidget(text);
        QPushButton* copy_log = make_button(
            QCoreApplication::translate("PluginsDialog", "Copy"), "quiet",
            content, QStringLiteral("pluginDetailCopyLog"));
        connect(copy_log, &QPushButton::clicked, this,
                [this, text]
                {
                    QGuiApplication::clipboard()->setText(text->toPlainText());
                    ToastManager::instance().show(
                        this, QCoreApplication::translate("PluginsDialog",
                                                          "Copied."));
                });
        content_layout->addWidget(copy_log, 0, Qt::AlignLeft);
        content_layout->addWidget(make_muted_label(
            QCoreApplication::translate("PluginsDialog",
                                        "These lines come from the plugin."),
            content, text_style::caption));
        log->set_content(content);
        layout->addWidget(log);
    }
    layout->addStretch(1);

    detail_scroll_->verticalScrollBar()->setValue(scroll_position);
    if (had_focus)
        list_->setFocus(Qt::OtherFocusReason);
}

// -- actions ------------------------------------------------------------------

void PluginsDialog::do_action(plugin_action action, const plugin_view& plugin)
{
    switch (action)
    {
    case plugin_action::start_now:
    case plugin_action::start_again:
        backend_.start_again(plugin.id);
        Q_EMIT status_message(
            QCoreApplication::translate("PluginsDialog", "%1 started again.")
                .arg(plain_text(plugin.name)));
        break;
    case plugin_action::review_and_decide:
        review(plugin);
        break;
    case plugin_action::show_used_copy:
        select(plugin.used_copy_id.isEmpty() ? plugin.id : plugin.used_copy_id,
               plugin.used_copy_folder);
        break;
    case plugin_action::copy_details:
        copy_details();
        break;
    case plugin_action::run_without_isolation:
        run_without_isolation(plugin);
        break;
    case plugin_action::licence:
        Q_EMIT licence_requested();
        break;
    case plugin_action::show_log:
    {
        if (auto* log = detail_->findChild<Disclosure*>(
                QStringLiteral("pluginDetailLog")))
        {
            log->set_expanded(true);
            if (auto* text = log->findChild<QPlainTextEdit*>())
                text->setFocus(Qt::OtherFocusReason);
        }
        break;
    }
    }
}

void PluginsDialog::on_switch_clicked(const QString& plugin_id,
                                      const QString& folder, bool on)
{
    const plugin_view* plugin = nullptr;
    for (const plugin_view& each : snapshot_->plugins)
    {
        if (each.id == plugin_id && each.folder == folder)
            plugin = &each;
    }
    if (plugin == nullptr)
        return;
    const plugin_view view = *plugin;
    if (view.state == plugin_state::needs_decision)
    {
        // The decision comes first; the switch stays as it was until the
        // host says otherwise.
        if (Switch* box = row_switch(plugin_id, folder))
        {
            const QSignalBlocker blocker(box);
            box->setChecked(false);
        }
        if (on)
            review(view);
        return;
    }
    backend_.set_enabled(view.id, view.hash, on);
    if (snapshot_->can_run_plugins)
    {
        Q_EMIT status_message(
            on ? QCoreApplication::translate("PluginsDialog", "%1 is on.")
                     .arg(plain_text(view.name))
               : QCoreApplication::translate("PluginsDialog", "%1 is off.")
                     .arg(plain_text(view.name)));
    }
}

void PluginsDialog::review(const plugin_view& plugin, bool permissions_step)
{
    PluginDecisionDialog dialog(backend_, plugin,
                                permissions_step
                                    ? PluginDecisionDialog::mode::permissions
                                    : PluginDecisionDialog::mode::decide,
                                this);
    connect(&dialog, &PluginDecisionDialog::import_key_requested, this,
            [this] { QTimer::singleShot(0, this, [this] { import_key(); }); });
    dialog.exec();
}

void PluginsDialog::run_without_isolation(const plugin_view& plugin)
{
    PluginNoIsolationDialog dialog(backend_, plugin, this);
    dialog.exec();
}

void PluginsDialog::remove_selected()
{
    const plugin_view* plugin = selected();
    if (plugin == nullptr || !remove_->isEnabled())
        return;
    const plugin_view view = *plugin;
    PluginRemoveDialog dialog(backend_, view, this);
    dialog.exec();
}

void PluginsDialog::remove_key(const plugin_view& plugin)
{
    ConfirmDialog dialog(
        QCoreApplication::translate("PluginsDialog", "Remove the key of %1?")
            .arg(display_author(plugin)),
        QCoreApplication::translate(
            "PluginsDialog",
            "Plugins signed with this key stop running and ask again."),
        QCoreApplication::translate("PluginsDialog", "Remove key"),
        QCoreApplication::translate("PluginsDialog", "Cancel"), true, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    backend_.remove_key(plugin.key_id);
}

void PluginsDialog::copy_details()
{
    const QString text = details_text();
    if (text.isEmpty() && snapshot_ &&
        snapshot_->banner == plugin_banner::policy_untrusted)
        QGuiApplication::clipboard()->setText(
            plain_text(snapshot_->policy_detail));
    else
        QGuiApplication::clipboard()->setText(text);
    ToastManager::instance().show(
        this, QCoreApplication::translate("PluginsDialog", "Details copied."));
}

void PluginsDialog::add_plugin()
{
    if (!add_->isEnabled())
        return;
    QString folder;
    if (folder_picker_)
        folder = folder_picker_();
    else
        folder = QFileDialog::getExistingDirectory(
            this, QCoreApplication::translate("PluginsDialog",
                                              "Choose a plugin's folder"));
    if (folder.isEmpty())
        return;
    clear_message();
    before_add_.clear();
    for (const QString& key : row_keys())
        before_add_.push_back(key);
    // The host looks first, and the person sees what it found before
    // anything is copied.
    pending_inspection_ = backend_.inspect_plugin(folder);
}

void PluginsDialog::on_plugin_inspected(quint64 request,
                                        const plugin_inspection_view& found)
{
    if (request != pending_inspection_)
        return;
    pending_inspection_ = 0;
    waiting_for_add_ = true;
    PluginInstallDialog dialog(backend_, found, this);
    if (dialog.exec() != QDialog::Accepted)
    {
        waiting_for_add_ = false;
        return;
    }
    // A plugin that replaces the user's copy has no new row: the row that is
    // there is the one to show.
    if (found.replaces == plugin_replacement::none)
        return;
    waiting_for_add_ = false;
    if (!snapshot_)
        return;
    for (const plugin_view& each : snapshot_->plugins)
    {
        if (each.id == found.plugin.id &&
            each.installed_for == plugin_installed_for::you_only)
        {
            selected_key_ = key_of(each);
            break;
        }
    }
}

void PluginsDialog::import_key()
{
    QString path;
    if (key_picker_)
    {
        path = key_picker_();
    }
    else
    {
        path = QFileDialog::getOpenFileName(
            this,
            QCoreApplication::translate("PluginsDialog",
                                        "Choose an author's public key file"),
            QString(),
            QCoreApplication::translate("PluginsDialog",
                                        "Plugin key files (*.vsskey.json)"));
    }
    if (path.isEmpty())
        return;
    clear_message();
    // A file with a control character or a direction mark in its name is
    // refused before anything reads it.
    const QString name = QFileInfo(path).fileName();
    if (plain_text(name) != name)
    {
        show_message(
            NoteBanner::kind::warn,
            QCoreApplication::translate("PluginsDialog",
                                        "That file is not a plugin key file."));
        return;
    }
    pending_key_request_ = backend_.read_key_file(path);
}

void PluginsDialog::open_plugin_folder()
{
    if (!snapshot_ || !snapshot_->user_plugins_allowed)
        return;
    const QString folder = snapshot_->user_folder;
    if (folder.isEmpty())
        return;
    if (opener_)
        opener_(folder);
    else
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

void PluginsDialog::check_again()
{
    backend_.rescan();
}

void PluginsDialog::show_message(NoteBanner::kind kind, const QString& text)
{
    message_note_->set_kind(kind);
    message_note_->set_text(text);
    message_note_->show();
}

void PluginsDialog::clear_message()
{
    message_note_->hide();
}

void PluginsDialog::on_key_file_read(quint64 request,
                                     const plugin_key_file_view& key)
{
    if (request != pending_key_request_)
        return;
    pending_key_request_ = 0;
    using problem = plugin_key_file_view::problem;
    switch (key.failure)
    {
    case problem::none:
    {
        PluginKeyImportDialog dialog(backend_, key, this);
        dialog.exec();
        break;
    }
    case problem::not_a_key_file:
    case problem::text_not_plain:
        show_message(
            NoteBanner::kind::warn,
            QCoreApplication::translate("PluginsDialog",
                                        "That file is not a plugin key file."));
        break;
    case problem::id_in_use:
        show_message(
            NoteBanner::kind::warn,
            QCoreApplication::translate(
                "PluginsDialog",
                "A key with the id %1 is already approved. An id cannot "
                "change its key.")
                .arg(plain_text(key.key_id)));
        break;
    case problem::id_is_official_or_administrators:
        show_message(NoteBanner::kind::warn,
                     QCoreApplication::translate(
                         "PluginsDialog",
                         "The id %1 belongs to a key that is already on this "
                         "computer.")
                         .arg(plain_text(key.key_id)));
        break;
    }
}

// What the person is told when the host has finished adding a plugin.
void PluginsDialog::on_plugin_added(const plugin_request_result& result)
{
    if (result.error == plugin_request_error::none)
    {
        const QString name = plain_text(result.plugin_name);
        QString text;
        switch (result.replaced)
        {
        case plugin_replacement::none:
            text = QCoreApplication::translate(
                "PluginsDialog",
                "Added for you only. Review it before it runs.");
            break;
        case plugin_replacement::upgrade:
            text = QCoreApplication::translate("PluginsDialog",
                                               "Upgraded %1. Review it "
                                               "before it runs.")
                       .arg(name);
            break;
        case plugin_replacement::replace:
        case plugin_replacement::downgrade:
            text = QCoreApplication::translate("PluginsDialog",
                                               "Replaced %1. Review it "
                                               "before it runs.")
                       .arg(name);
            break;
        }
        ToastManager::instance().show(this, text);
        return;
    }
    waiting_for_add_ = false;
    if (result.error == plugin_request_error::already_installed)
    {
        show_message(NoteBanner::kind::warn,
                     QCoreApplication::translate(
                         "PluginsDialog", "%1 is already installed for you.")
                         .arg(plain_text(result.plugin_name)));
    }
    else if (result.error == plugin_request_error::installed_for_everyone ||
             result.error == plugin_request_error::came_with_studio)
    {
        show_message(
            NoteBanner::kind::warn,
            installed_elsewhere_text(
                result.error == plugin_request_error::came_with_studio
                    ? plugin_installed_for::with_studio
                    : plugin_installed_for::everyone,
                result.plugin_name));
    }
    else if (result.error == plugin_request_error::not_a_plugin)
    {
        show_message(
            NoteBanner::kind::warn,
            QCoreApplication::translate(
                "PluginsDialog",
                "That folder is not a plugin. A plugin's folder holds "
                "a file named plugin.json."));
    }
}

void PluginsDialog::on_request_finished(const plugin_request_result& result)
{
    switch (result.kind)
    {
    case plugin_request_kind::rescan:
        ToastManager::instance().show(
            this, result.count == 1
                      ? QCoreApplication::translate("PluginsDialog",
                                                    "Checked. 1 plugin found.")
                      : QCoreApplication::translate(
                            "PluginsDialog", "Checked. %n plugins found.",
                            nullptr, result.count));
        break;
    case plugin_request_kind::add_plugin:
        on_plugin_added(result);
        break;
    case plugin_request_kind::approve_key:
        if (result.error == plugin_request_error::none)
        {
            ToastManager::instance().show(
                this, QCoreApplication::translate("PluginsDialog",
                                                  "The key of %1 is approved.")
                          .arg(plain_text(result.author)));
        }
        else
        {
            show_message(
                NoteBanner::kind::warn,
                QCoreApplication::translate(
                    "PluginsDialog", "That file is not a plugin key file."));
        }
        break;
    case plugin_request_kind::decide:
    case plugin_request_kind::set_enabled:
    case plugin_request_kind::remove_key:
    case plugin_request_kind::set_no_isolation:
    case plugin_request_kind::remove_plugin:
    case plugin_request_kind::start_again:
    case plugin_request_kind::add_instance:
    case plugin_request_kind::remove_instance:
        break;
    }
}

void PluginsDialog::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_F6 && event->modifiers() == Qt::NoModifier)
    {
        move_focus_between_panes();
        event->accept();
        return;
    }
    // Escape goes back to all plugins first, and then closes the page.
    if (event->matches(QKeySequence::Cancel) && details_shown())
    {
        show_details(false);
        event->accept();
        return;
    }
    QDialog::keyPressEvent(event);
}

void PluginsDialog::move_focus_between_panes()
{
    QWidget* focus = QApplication::focusWidget();
    const bool in_detail =
        focus != nullptr &&
        (detail_scroll_ == focus || detail_scroll_->isAncestorOf(focus));
    if (in_detail || details_shown())
    {
        show_details(false);
        list_->setFocus(Qt::TabFocusReason);
        return;
    }
    if (selected() == nullptr)
        return;
    show_details(true);
    // The first control of the detail, else the detail itself, which scrolls.
    for (QWidget* child : detail_->findChildren<QWidget*>())
    {
        if (child->isVisibleTo(this) && child->isEnabled() &&
            (child->focusPolicy() & Qt::TabFocus) != 0)
        {
            child->setFocus(Qt::TabFocusReason);
            return;
        }
    }
    detail_scroll_->setFocus(Qt::TabFocusReason);
}

} // namespace vss::gui::support
