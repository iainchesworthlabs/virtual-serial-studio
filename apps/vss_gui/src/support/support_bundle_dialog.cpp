//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "support/support_bundle_dialog.hpp"
#include "language/bidi.hpp"

#include "backend/plugin_backend.hpp"
#include "support/build_info.hpp"
#include "support/bundle_settings_form.hpp"
#include "support/plugin_text.hpp"
#include "support/setup_facts.hpp"
#include "support/zip_writer.hpp"
#include "theme/theme.hpp"
#include "widgets/chips.hpp"
#include "widgets/common.hpp"
#include "widgets/controls.hpp"
#include "widgets/dialogs.hpp"
#include "widgets/notes.hpp"

#include <vss/core/profile.hpp>

#include <QAccessible>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QStringDecoder>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace vss::gui::support
{
namespace
{

/// The size of a file as the list shows it: "1.2 kB". The traditional format
/// counts 1024 bytes to the kB, as the 256 kB limit of the preview does.
QString size_text(qsizetype bytes)
{
    return QLocale().formattedDataSize(bytes, 1,
                                       QLocale::DataSizeTraditionalFormat);
}

QString count_text(int files)
{
    if (files == 1)
        return QCoreApplication::translate("SupportBundleDialog", "1 file");
    return QCoreApplication::translate("SupportBundleDialog", "%n files",
                                       nullptr, files);
}

/// A row of the checklist. A click anywhere on it, on the words as well as on
/// the box, ticks or unticks the box.
class click_row final : public QFrame
{
public:
    using QFrame::QFrame;

    void set_check(QCheckBox* check) { check_ = check; }

protected:
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (check_ != nullptr && check_->isEnabled() &&
            event->button() == Qt::LeftButton &&
            rect().contains(event->position().toPoint()))
        {
            check_->setFocus(Qt::MouseFocusReason);
            check_->click();
        }
        QFrame::mouseReleaseEvent(event);
    }

private:
    QCheckBox* check_ = nullptr;
};

constexpr int kSizeRole = Qt::UserRole + 1;

/// The file name in the fixed font at the left of a row, and its size at the
/// right in the muted ink. Colours and fonts come from the theme.
class file_row_delegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override
    {
        QStyleOptionViewItem item = option;
        initStyleOption(&item, index);
        const QString name = item.text;
        item.text.clear();
        item.icon = QIcon();
        const QWidget* widget = item.widget;
        QStyle* style =
            widget != nullptr ? widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &item, painter, widget);

        const Theme& theme = Theme::instance();
        const QRect area = item.rect.adjusted(10, 0, -10, 0);
        painter->save();
        painter->setFont(theme.font(text_style::caption));
        painter->setPen(theme.colour(colour_role::ink3));
        const QString size = index.data(kSizeRole).toString();
        const int size_width =
            painter->fontMetrics().horizontalAdvance(size) + 12;
        painter->drawText(area, Qt::AlignRight | Qt::AlignVCenter, size);
        painter->setFont(theme.font(text_style::data));
        painter->setPen(theme.colour(colour_role::ink));
        const QRect name_area = area.adjusted(0, 0, -size_width, 0);
        painter->drawText(name_area, Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(
                              name, Qt::ElideMiddle, name_area.width()));
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem& option,
                   const QModelIndex& index) const override
    {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(std::max(size.height(), Theme::instance().row_height()));
        return size;
    }
};

/// The sentence for a section that was not prepared. The words are Studio's:
/// nothing of the plugin's own is in it.
QString problem_text(plugin_bundle_problem problem)
{
    switch (problem)
    {
    case plugin_bundle_problem::none:
        break;
    case plugin_bundle_problem::cancelled:
        return QCoreApplication::translate("SupportBundleDialog", "Cancelled.");
    case plugin_bundle_problem::plugin_stopped:
        return QCoreApplication::translate("SupportBundleDialog",
                                           "The plugin is not running.");
    case plugin_bundle_problem::no_answer:
        return QCoreApplication::translate(
            "SupportBundleDialog", "The plugin did not answer in time.");
    case plugin_bundle_problem::not_allowed:
        return QCoreApplication::translate(
            "SupportBundleDialog", "The plugin may not add this section.");
    case plugin_bundle_problem::files_not_accepted:
        return QCoreApplication::translate(
            "SupportBundleDialog",
            "The files of this section did not pass Studio's check.");
    case plugin_bundle_problem::files_unreadable:
        return QCoreApplication::translate(
            "SupportBundleDialog",
            "Studio could not read the files of this section.");
    case plugin_bundle_problem::not_prepared:
        break;
    }
    return QCoreApplication::translate(
        "SupportBundleDialog", "The plugin could not prepare this section.");
}

/// Tells assistive technology about a change, politely: it waits for the
/// person to finish what they were hearing.
void announce_politely(QWidget* widget, const QString& text)
{
    if (widget == nullptr || text.isEmpty())
        return;
    QAccessibleAnnouncementEvent event(widget, text);
    event.setPoliteness(QAccessible::AnnouncementPoliteness::Polite);
    QAccessible::updateAccessibility(&event);
}

/// The bytes as text, or, when they are not text, as rows of a hex dump: the
/// offset, the bytes in hex and the bytes as characters. Either way the
/// preview shows every byte it was given.
QString preview_text(const QByteArray& bytes)
{
    QStringDecoder decoder(QStringDecoder::Utf8,
                           QStringConverter::Flag::Stateless);
    QString text = decoder(bytes);
    if (!decoder.hasError() && !bytes.contains('\0'))
        return text;
    QString dump;
    constexpr qsizetype kRowBytes = 16;
    for (qsizetype start = 0; start < bytes.size(); start += kRowBytes)
    {
        QString hex;
        QString chars;
        for (qsizetype at = start; at < start + kRowBytes; ++at)
        {
            if (at >= bytes.size())
            {
                hex += QStringLiteral("   ");
                continue;
            }
            const auto value = static_cast<unsigned char>(bytes.at(at));
            hex += QStringLiteral("%1 ").arg(static_cast<uint>(value), 2, 16,
                                             QLatin1Char('0'));
            chars +=
                value >= 0x20 && value < 0x7f ? QChar(value) : QLatin1Char('.');
        }
        dump += QStringLiteral("%1  %2 %3\n")
                    .arg(static_cast<qlonglong>(start), 8, 16, QLatin1Char('0'))
                    .arg(hex, chars);
    }
    return dump;
}

QLabel* caption_label(const QString& text, QWidget* parent, bool semibold)
{
    auto* label = new QLabel(text, parent);
    QFont font = Theme::instance().font(text_style::caption);
    if (semibold)
        font.setWeight(QFont::DemiBold);
    label->setFont(font);
    label->setWordWrap(true);
    return label;
}

/// "Could not save the bundle". The spec lists the buttons in this order:
/// "Copy details" (quiet), "Choose another place" (primary), Cancel.
class save_failed_dialog final : public QDialog
{
public:
    save_failed_dialog(const QString& details, QWidget* parent)
        : QDialog(parent), details_(details)
    {
        const QString title = QCoreApplication::translate(
            "SupportBundleDialog", "Could not save the bundle");
        setObjectName(QStringLiteral("bundleSaveFailed"));
        setWindowTitle(title);
        setAccessibleName(title);
        setProperty("surface", QStringLiteral("panel"));
        polish(this);
        setMinimumWidth(Theme::instance().metric(
            QStringLiteral("layout.dialogWidths.small")));

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(20, 20, 20, 0);
        layout->setSpacing(12);
        add_dialog_heading(
            layout, title,
            QCoreApplication::translate(
                "SupportBundleDialog",
                "Studio could not write to that folder. Choose another place, "
                "such as your Documents folder."),
            this);
        layout->addStretch(1);

        QHBoxLayout* footer_layout = nullptr;
        QFrame* footer = make_dialog_footer(this, footer_layout);
        auto* copy = make_dialog_button(
            QCoreApplication::translate("SupportBundleDialog", "Copy details"),
            "quiet", footer);
        copy->setAutoDefault(false);
        connect(copy, &QPushButton::clicked, this,
                [this] { QGuiApplication::clipboard()->setText(details_); });
        footer_layout->addWidget(copy);
        auto* again = make_dialog_button(
            QCoreApplication::translate("SupportBundleDialog",
                                        "Choose another place"),
            "primary", footer);
        again->setDefault(true);
        connect(again, &QPushButton::clicked, this,
                [this]
                {
                    another_ = true;
                    accept();
                });
        footer_layout->addWidget(again);
        auto* cancel = make_dialog_button(
            QCoreApplication::translate("SupportBundleDialog", "Cancel"),
            nullptr, footer);
        cancel->setAutoDefault(false);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        footer_layout->addWidget(cancel);
        layout->addWidget(footer);

        again->setFocus(Qt::OtherFocusReason);
        QTimer::singleShot(0, again,
                           [again] { again->setFocus(Qt::OtherFocusReason); });
    }

    bool another_place() const noexcept { return another_; }

private:
    QString details_;
    bool another_ = false;
};

/// The line under the words of a row: the file the row adds, and "Off by
/// default" when the row is amber. It sits under the words, not beside them,
/// because the checklist is a narrow column and a name and a chip beside the
/// words left them a few letters to a line.
void add_tag_line(QVBoxLayout* column, QWidget* frame, const QString& tag,
                  bool amber)
{
    if (tag.isEmpty() && !amber)
        return;
    auto* line = new QHBoxLayout();
    line->setContentsMargins(0, 2, 0, 0);
    line->setSpacing(8);
    if (!tag.isEmpty())
    {
        auto* tag_label = new QLabel(frame);
        tag_label->setTextFormat(Qt::PlainText);
        tag_label->setText(wrappable_text(tag));
        tag_label->setWordWrap(true);
        tag_label->setFont(Theme::instance().font(text_style::data));
        tag_label->setProperty("muted", true);
        polish(tag_label);
        line->addWidget(tag_label, 1, Qt::AlignVCenter);
    }
    else
    {
        line->addStretch(1);
    }
    if (amber)
    {
        // The amber row is never colour alone: it carries these words too.
        auto* chip =
            new StatusChip(QCoreApplication::translate("SupportBundleDialog",
                                                       "Off by default"),
                           StatusChip::kind::waiting, frame);
        chip->set_small(true);
        chip->setAccessibleName(chip->text());
        line->addWidget(chip, 0, Qt::AlignVCenter);
    }
    column->addLayout(line);
}

} // namespace

SupportBundleDialog::SupportBundleDialog(StudioBackend& backend,
                                         const EventLog& log, QWidget* parent)
    : QDialog(parent), backend_(backend), log_(log)
{
    available_ = backend_.caps().diagnostics;
    has_licence_ = bundle_has_licence(backend_);
    names_computers_ = bundle_licence_names_computers(backend_);
    plugins_ = available_ ? backend_.plugin_backend() : nullptr;
    opener_ = [](const QString& folder)
    { static_cast<void>(open_folder(folder)); };
    build();
    rebuild();
}

SupportBundleDialog::~SupportBundleDialog()
{
    // A dialog that is destroyed without being closed still asks nothing more
    // of a plugin.
    for (int index = 0; index < plugin_rows_.size(); ++index)
        stop_asking(index);
}

void SupportBundleDialog::done(int result)
{
    for (int index = 0; index < plugin_rows_.size(); ++index)
        stop_asking(index);
    QDialog::done(result);
}

QFrame* SupportBundleDialog::add_row(QWidget* parent,
                                     const QString& object_name,
                                     bool bundle_selection::* member,
                                     const QString& title,
                                     const QString& description,
                                     const QString& tag, bool amber)
{
    auto* frame = new click_row(parent);
    frame->setAttribute(Qt::WA_StyledBackground, true);
    if (amber)
        frame->setProperty("note", QStringLiteral("warn"));
    auto* layout = new QHBoxLayout(frame);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(12);

    auto* check = new QCheckBox(frame);
    check->setObjectName(object_name);
    check->setAccessibleName(title);
    check->setAccessibleDescription(description);
    check->setChecked(selection_.*member);
    frame->set_check(check);
    layout->addWidget(check, 0, Qt::AlignTop);

    auto* column = new QVBoxLayout();
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(2);
    auto* heading = new QLabel(title, frame);
    QFont font = Theme::instance().font(text_style::body);
    font.setWeight(QFont::DemiBold);
    heading->setFont(font);
    heading->setWordWrap(true);
    column->addWidget(heading);
    auto* detail = new QLabel(description, frame);
    detail->setFont(Theme::instance().font(text_style::caption));
    detail->setWordWrap(true);
    if (!amber)
    {
        detail->setProperty("muted", true);
        polish(detail);
    }
    column->addWidget(detail);
    add_tag_line(column, frame, tag, amber);
    layout->addLayout(column, 1);
    polish(frame);

    rows_.push_back({check, member});
    return frame;
}

void SupportBundleDialog::build()
{
    VSS_PROFILE_ZONE("gui.support.bundle_dialog.build");
    VSS_PROFILE_MESSAGE("gui.dialog.support_bundle.opened");
    const QString title = QCoreApplication::translate(
        "SupportBundleDialog", "Create a support bundle");
    setWindowTitle(title);
    setAccessibleName(title);
    setProperty("surface", QStringLiteral("panel"));
    polish(this);
    const int width =
        Theme::instance().metric(QStringLiteral("layout.dialogWidths.wide"));
    resize(width, 720);
    setMinimumWidth(width);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto* header = new QWidget(this);
    auto* header_layout = new QVBoxLayout(header);
    header_layout->setContentsMargins(24, 20, 24, 14);
    header_layout->setSpacing(4);
    add_dialog_heading(
        header_layout, title,
        QCoreApplication::translate(
            "SupportBundleDialog",
            "Gathers what a helper needs to understand your setup. Nothing is "
            "sent anywhere. You choose where to save it."),
        header);
    outer->addWidget(header);

    // The two columns scroll together inside the dialog, so they stay usable
    // at 200 percent text.
    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFocusPolicy(Qt::NoFocus);
    auto* body = new QWidget(scroll);
    auto* body_layout = new QHBoxLayout(body);
    body_layout->setContentsMargins(24, 4, 24, 16);
    body_layout->setSpacing(20);
    scroll->setWidget(body);
    outer->addWidget(scroll, 1);

    // -- Left: the checklist -------------------------------------------------
    auto* left = new QWidget(body);
    left->setMinimumWidth(330);
    auto* left_layout = new QVBoxLayout(left);
    left_layout->setContentsMargins(0, 0, 0, 0);
    left_layout->setSpacing(12);

    // Builds without diagnostics support get a banner here and disabled
    // controls further down.
    if (!available_)
    {
        left_layout->addWidget(new NoteBanner(
            NoteBanner::kind::warn,
            QCoreApplication::translate(
                "SupportBundleDialog",
                "Creating a support bundle is not available in this build."),
            left));
    }

    left_layout->addWidget(caption_label(
        QCoreApplication::translate("SupportBundleDialog", "Include"), left,
        true));

    auto* list = new QFrame(left);
    list->setProperty("card", true);
    polish(list);
    auto* list_layout = new QVBoxLayout(list);
    list_layout->setContentsMargins(0, 0, 0, 0);
    list_layout->setSpacing(0);

    list_layout->addWidget(add_row(
        list, QStringLiteral("bundleEnvironment"),
        &bundle_selection::environment,
        QCoreApplication::translate("SupportBundleDialog",
                                    "Version and environment"),
        QCoreApplication::translate(
            "SupportBundleDialog",
            "Build, compiler, Qt version, operating system, architecture and "
            "edition."),
        QStringLiteral("environment.txt"), false));
    list_layout->addWidget(add_row(
        list, QStringLiteral("bundleDriver"), &bundle_selection::driver,
        QCoreApplication::translate("SupportBundleDialog", "Driver state"),
        QCoreApplication::translate(
            "SupportBundleDialog",
            "Whether the Studio driver and com0com are present, their "
            "versions, how the driver is signed, the helper service's state "
            "and the results of the setup check."),
        QStringLiteral("driver.txt"), false));
    list_layout->addWidget(
        add_row(list, QStringLiteral("bundleSetup"), &bundle_selection::setup,
                QCoreApplication::translate("SupportBundleDialog", "Setup"),
                QCoreApplication::translate(
                    "SupportBundleDialog",
                    "Ports, links and their settings, as a topology file."),
                QStringLiteral("setup.json"), false));
    list_layout->addWidget(
        add_row(list, QStringLiteral("bundleLog"), &bundle_selection::event_log,
                QCoreApplication::translate("SupportBundleDialog", "Event log"),
                QCoreApplication::translate(
                    "SupportBundleDialog",
                    "State changes and errors since the setup was opened."),
                QStringLiteral("log.txt"), false));
    list_layout->addWidget(add_row(
        list, QStringLiteral("bundleCounters"), &bundle_selection::counters,
        QCoreApplication::translate("SupportBundleDialog", "Port counters"),
        QCoreApplication::translate(
            "SupportBundleDialog",
            "State, bytes in and out, and bytes dropped for each port."),
        QStringLiteral("counters.csv"), false));
    list_layout->addWidget(add_row(
        list, QStringLiteral("bundleSerialPorts"),
        &bundle_selection::serial_ports,
        QCoreApplication::translate("SupportBundleDialog",
                                    "Serial ports on this computer"),
        QCoreApplication::translate(
            "SupportBundleDialog",
            "One line for each serial port: name, description, vendor and "
            "product ids, and driver."),
        QStringLiteral("serial-ports.txt"), false));
    list_layout->addWidget(add_row(
        list, QStringLiteral("bundleCallTrace"), &bundle_selection::call_trace,
        QCoreApplication::translate("SupportBundleDialog", "Calls to Windows"),
        QCoreApplication::translate(
            "SupportBundleDialog",
            "The calls Studio made to Windows and its libraries that failed, "
            "with the code Windows gave and the calls around each. Not the "
            "bytes your ports carry. Off unless you turn it on."),
        QStringLiteral("trace.txt"), false));
    if (has_licence_)
    {
        list_layout->addWidget(add_row(
            list, QStringLiteral("bundleLicence"), &bundle_selection::licence,
            QCoreApplication::translate("SupportBundleDialog", "Licence"),
            QCoreApplication::translate(
                "SupportBundleDialog",
                "Licence number, edition, term and state. Not the licence "
                "file."),
            QStringLiteral("licence.txt"), false));
        list_layout->addWidget(add_row(
            list, QStringLiteral("bundleLicenseeName"),
            &bundle_selection::licensee_name,
            QCoreApplication::translate("SupportBundleDialog", "Licensee name"),
            QCoreApplication::translate(
                "SupportBundleDialog",
                "The name your licence was issued to. Turn this on if you are "
                "writing to support about the licence itself."),
            QStringLiteral("licence.txt"), true));
    }
    if (names_computers_)
    {
        list_layout->addWidget(
            add_row(list, QStringLiteral("bundleComputerName"),
                    &bundle_selection::computer_name,
                    QCoreApplication::translate("SupportBundleDialog",
                                                "This computer's name"),
                    QCoreApplication::translate("SupportBundleDialog",
                                                "Needed when a licence names "
                                                "computers."),
                    QStringLiteral("licence.txt"), true));
    }
    add_plugin_rows(list, list_layout);
    left_layout->addWidget(list);

    // What is always left out, as a muted block.
    auto* left_out = new QFrame(left);
    left_out->setProperty("group", true);
    polish(left_out);
    auto* left_out_layout = new QVBoxLayout(left_out);
    left_out_layout->setContentsMargins(12, 10, 12, 10);
    left_out_layout->setSpacing(4);
    left_out_layout->addWidget(caption_label(
        QCoreApplication::translate("SupportBundleDialog", "Always left out"),
        left_out, true));
    auto* left_out_text = caption_label(
        QCoreApplication::translate(
            "SupportBundleDialog",
            "The bytes your ports sent and received are never included. "
            "Passwords, tokens and keys are replaced with [redacted]. The "
            "path of your home folder is shortened to ~. The name of this "
            "computer and your user name are not included. Serial numbers of "
            "devices are not included. The licence file itself is never "
            "included."),
        left_out, false);
    left_out_text->setProperty("muted", true);
    polish(left_out_text);
    left_out_layout->addWidget(left_out_text);
    left_layout->addWidget(left_out);

    left_layout->addWidget(new NoteBanner(
        NoteBanner::kind::info,
        QCoreApplication::translate(
            "SupportBundleDialog",
            "Nothing leaves this computer until you share the file yourself."),
        left));
    left_layout->addStretch(1);
    body_layout->addWidget(left, 10);

    // -- Right: the preview --------------------------------------------------
    auto* right = new QWidget(body);
    auto* right_layout = new QVBoxLayout(right);
    right_layout->setContentsMargins(0, 0, 0, 0);
    right_layout->setSpacing(8);
    auto* preview_heading = new QLabel(
        QCoreApplication::translate("SupportBundleDialog", "Preview"), right);
    preview_heading->setFont(Theme::instance().font(text_style::heading));
    right_layout->addWidget(preview_heading);

    list_ = new QListWidget(right);
    list_->setObjectName(QStringLiteral("bundleFiles"));
    list_->setAccessibleName(QCoreApplication::translate(
        "SupportBundleDialog", "Files in the bundle"));
    list_->setItemDelegate(new file_row_delegate(list_));
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setMinimumHeight(Theme::instance().row_height() * 4 + 4);
    list_->setMaximumHeight(Theme::instance().row_height() * 6 + 4);
    right_layout->addWidget(list_);

    auto* exact =
        caption_label(QCoreApplication::translate(
                          "SupportBundleDialog",
                          "This is exactly what the file will contain."),
                      right, false);
    exact->setProperty("muted", true);
    polish(exact);
    right_layout->addWidget(exact);

    preview_ = new QPlainTextEdit(right);
    keep_left_to_right(preview_);
    preview_->setObjectName(QStringLiteral("bundlePreview"));
    preview_->setReadOnly(true);
    preview_->setLineWrapMode(QPlainTextEdit::NoWrap);
    preview_->setFont(Theme::instance().font(text_style::data));
    preview_->setMinimumHeight(220);
    right_layout->addWidget(preview_, 1);

    shortened_ =
        caption_label(QCoreApplication::translate(
                          "SupportBundleDialog",
                          "Preview shortened. The saved file is complete."),
                      right, false);
    shortened_->setObjectName(QStringLiteral("bundleShortened"));
    shortened_->setProperty("muted", true);
    polish(shortened_);
    shortened_->hide();
    right_layout->addWidget(shortened_);
    body_layout->addWidget(right, 11);

    connect(list_, &QListWidget::currentRowChanged, this,
            &SupportBundleDialog::show_file);

    // -- Footer --------------------------------------------------------------
    QHBoxLayout* footer_layout = nullptr;
    QFrame* footer = make_dialog_footer(this, footer_layout);
    auto* file_name = new QLabel(bundle_default_name(), footer);
    file_name->setObjectName(QStringLiteral("bundleName"));
    file_name->setFont(Theme::instance().font(text_style::data));
    file_name->setTextInteractionFlags(Qt::TextSelectableByMouse);
    footer_layout->insertWidget(0, file_name, 0, Qt::AlignVCenter);
    count_ = new QLabel(footer);
    count_->setObjectName(QStringLiteral("bundleCount"));
    count_->setFont(Theme::instance().font(text_style::caption));
    count_->setProperty("muted", true);
    polish(count_);
    footer_layout->insertWidget(1, count_, 0, Qt::AlignVCenter);

    copy_ =
        make_dialog_button(QCoreApplication::translate("SupportBundleDialog",
                                                       "Copy environment only"),
                           "quiet", footer);
    copy_->setObjectName(QStringLiteral("bundleCopyEnvironment"));
    copy_->setAutoDefault(false);
    connect(copy_, &QPushButton::clicked, this,
            &SupportBundleDialog::copy_environment);
    footer_layout->addWidget(copy_);
    cancel_ = make_dialog_button(
        QCoreApplication::translate("SupportBundleDialog", "Cancel"), nullptr,
        footer);
    cancel_->setObjectName(QStringLiteral("bundleCancel"));
    cancel_->setAutoDefault(false);
    connect(cancel_, &QPushButton::clicked, this, &QDialog::reject);
    footer_layout->addWidget(cancel_);
    save_ = make_dialog_button(
        QCoreApplication::translate("SupportBundleDialog", "Save bundle"),
        "primary", footer);
    save_->setObjectName(QStringLiteral("saveBundle"));
    save_->setDefault(true);
    update_save();
    if (!available_)
        save_->setToolTip(QCoreApplication::translate(
            "SupportBundleDialog", "Not available in this build"));
    connect(save_, &QPushButton::clicked, this, &SupportBundleDialog::save);
    footer_layout->addWidget(save_);
    outer->addWidget(footer);

    // Each toggle writes its member of the selection and rebuilds the bundle.
    // The boxes were set before this point, so the first state does not fire.
    for (const row& entry : rows_)
    {
        QCheckBox* box = entry.check;
        bool bundle_selection::* member = entry.member;
        connect(box, &QCheckBox::toggled, this,
                [this, member](bool on)
                {
                    selection_.*member = on;
                    update_amber_rows();
                    rebuild();
                });
        if (!available_)
        {
            box->setEnabled(false);
            box->setToolTip(QCoreApplication::translate(
                "SupportBundleDialog", "Not available in this build"));
        }
    }
    update_amber_rows();

    // Keyboard order: the checklist, the list of files, the preview, then the
    // buttons.
    QWidget* previous = nullptr;
    const auto chain = [&previous](QWidget* next)
    {
        if (previous != nullptr)
            setTabOrder(previous, next);
        previous = next;
    };
    for (const row& entry : rows_)
        chain(entry.check);
    for (const plugin_row& entry : plugin_rows_)
    {
        chain(entry.check);
        if (entry.form != nullptr)
        {
            for (QWidget* control : entry.form->controls())
                chain(control);
        }
        chain(entry.cancel);
    }
    chain(list_);
    chain(preview_);
    chain(copy_);
    chain(cancel_);
    chain(save_);

    // The checklist takes the first focus, now and again once the event loop
    // runs, in case showing the dialog moves focus elsewhere first. Without
    // diagnostics support nothing can be ticked, so Cancel takes it.
    QWidget* first = available_ && !rows_.isEmpty()
                         ? static_cast<QWidget*>(rows_.first().check)
                         : static_cast<QWidget*>(cancel_);
    first->setFocus(Qt::OtherFocusReason);
    QTimer::singleShot(0, first,
                       [first] { first->setFocus(Qt::OtherFocusReason); });
}

void SupportBundleDialog::update_amber_rows()
{
    // The two amber rows add to licence.txt, so they do nothing while the
    // Licence row is off. They are greyed then, and keep their state.
    if (!available_)
        return;
    for (const row& entry : rows_)
    {
        const bool amber = entry.member == &bundle_selection::licensee_name ||
                           entry.member == &bundle_selection::computer_name;
        if (amber)
            entry.check->setEnabled(selection_.licence);
    }
}

QVector<QCheckBox*> SupportBundleDialog::checks() const
{
    QVector<QCheckBox*> all;
    for (const row& entry : rows_)
        all.push_back(entry.check);
    return all;
}

QCheckBox* SupportBundleDialog::check(const QString& object_name) const
{
    for (const row& entry : rows_)
    {
        if (entry.check->objectName() == object_name)
            return entry.check;
    }
    return nullptr;
}

bundle_selection SupportBundleDialog::selection() const
{
    return selection_;
}

int SupportBundleDialog::selected_file_count() const
{
    return static_cast<int>(files_.size());
}

QString SupportBundleDialog::bundle_name() const
{
    return bundle_default_name();
}

QString SupportBundleDialog::suggested_path() const
{
    return QDir(QDir::homePath()).filePath(bundle_name());
}

void SupportBundleDialog::rebuild()
{
    VSS_PROFILE_ZONE("gui.support.bundle_dialog.rebuild");
    // The one place the contents are made: the preview shows these bytes and
    // `write_bundle` writes them.
    if (available_)
    {
        // The sections of plugins that are ticked and prepared: the bytes the
        // plugin's files held when the host checked them.
        QVector<added_section> added;
        for (const plugin_row& entry : plugin_rows_)
        {
            if (!entry.check->isChecked() || entry.state != phase::ready)
                continue;
            added_section part;
            part.plugin_id = entry.plugin_id;
            part.id = entry.section.id;
            part.title = plain_text(entry.section.title);
            part.sensitive = entry.section.sensitive;
            part.files = entry.files;
            added.push_back(std::move(part));
        }
        files_ =
            build_bundle(backend_, log_, selection_, current_bundle_identity(),
                         QDateTime::currentDateTimeUtc(), added)
                .files();
    }
    else
    {
        files_.clear();
    }
    refresh_list();
    update_counts();
}

void SupportBundleDialog::refresh_list()
{
    QString keep;
    if (const QListWidgetItem* item = list_->currentItem())
        keep = item->data(Qt::DisplayRole).toString();

    // Changing the rows must not preview each one in turn.
    const QSignalBlocker blocker(list_);
    list_->clear();
    int select = 0;
    for (qsizetype index = 0; index < files_.size(); ++index)
    {
        const bundle_file& file = files_.at(index);
        auto* item = new QListWidgetItem(file.name, list_);
        const QString size = size_text(file.data.size());
        item->setData(kSizeRole, size);
        item->setData(Qt::AccessibleTextRole,
                      QStringLiteral("%1, %2").arg(file.name, size));
        if (file.name == keep)
            select = static_cast<int>(index);
    }
    if (!files_.isEmpty())
        list_->setCurrentRow(select);
    show_file(list_->currentRow());
}

void SupportBundleDialog::show_file(int index)
{
    if (index < 0 || index >= files_.size())
    {
        preview_->clear();
        preview_->setAccessibleName(
            QCoreApplication::translate("SupportBundleDialog", "Preview"));
        shortened_->hide();
        return;
    }
    const bundle_file& file = files_.at(index);
    QByteArray shown = file.data;
    const bool cut = shown.size() > kBundlePreviewLimit;
    if (cut)
    {
        // Stop at the start of a character, not in the middle of one.
        qsizetype end = kBundlePreviewLimit;
        while (end > 0 &&
               (static_cast<unsigned char>(shown.at(end)) & 0xC0) == 0x80)
            --end;
        shown.truncate(end);
    }
    preview_->setPlainText(preview_text(shown));
    preview_->moveCursor(QTextCursor::Start);
    preview_->setAccessibleName(
        QCoreApplication::translate("SupportBundleDialog", "Preview of %1")
            .arg(file.name));
    shortened_->setVisible(cut);
}

void SupportBundleDialog::update_counts()
{
    VSS_PROFILE_ZONE("gui.support.bundle_dialog.update_counts");
    if (count_ == nullptr)
        return;
    count_->setText(count_text(selected_file_count()));
    count_->setAccessibleName(count_->text());
}

bool SupportBundleDialog::write_bundle(const QString& path, QString* error)
{
    VSS_PROFILE_ZONE_NAMED(zone, "gui.support.bundle_dialog.write");
    VSS_PROFILE_ZONE_TEXT(zone, path.toStdString());
    // The files the preview shows, so the zip cannot differ from what the
    // person looked at.
    StoredZipWriter writer;
    for (const bundle_file& file : files_)
    {
        if (!writer.add_file(file.name, file.data))
        {
            if (error != nullptr)
                *error = QCoreApplication::translate(
                    "SupportBundleDialog", "The bundle has too many files.");
            return false;
        }
    }

    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly))
    {
        if (error != nullptr)
            *error = output.errorString();
        return false;
    }
    const QByteArray archive = writer.data();
    if (output.write(archive) != archive.size())
    {
        if (error != nullptr)
            *error = output.errorString();
        output.cancelWriting();
        return false;
    }
    if (!output.commit())
    {
        if (error != nullptr)
            *error = output.errorString();
        return false;
    }
    return true;
}

QString SupportBundleDialog::pick_path()
{
    if (picker_)
        return picker_(suggested_path());
    return QFileDialog::getSaveFileName(
        this,
        QCoreApplication::translate("SupportBundleDialog",
                                    "Save support bundle"),
        suggested_path(),
        QCoreApplication::translate("SupportBundleDialog",
                                    "ZIP archives (*.zip)"));
}

bool SupportBundleDialog::show_save_failure(const QString& details)
{
    save_failed_dialog dialog(details, this);
    dialog.exec();
    return dialog.another_place();
}

void SupportBundleDialog::saved(const QString& path)
{
    const QFileInfo info(path);
    const QString folder = info.absolutePath();
    // The toast belongs to the window behind this dialog, which closes next.
    QWidget* anchor = parentWidget() != nullptr ? parentWidget() : this;
    folder_opener opener = opener_;
    ToastManager::instance().show(
        anchor,
        QCoreApplication::translate("SupportBundleDialog", "Saved %1.")
            .arg(info.fileName()),
        QCoreApplication::translate("SupportBundleDialog", "Show in folder"),
        [opener, folder]
        {
            if (opener)
                opener(folder);
        });
    accept();
}

void SupportBundleDialog::save()
{
    VSS_PROFILE_ZONE("gui.support.bundle_dialog.save");
    if (!available_)
        return;
    for (;;)
    {
        QString path = pick_path();
        if (path.isEmpty())
            return;
        if (!path.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive))
            path += QStringLiteral(".zip");

        QString error;
        if (write_bundle(path, &error))
        {
            saved(path);
            return;
        }
        if (!show_save_failure(error))
            return;
    }
}

void SupportBundleDialog::copy_environment()
{
    // The same text the environment file holds, cleaned in the same way.
    bundle_selection only;
    only.driver = false;
    only.setup = false;
    only.event_log = false;
    only.counters = false;
    only.serial_ports = false;
    only.call_trace = false;
    only.licence = false;
    const bundle_contents contents = build_bundle(backend_, log_, only);
    QString text;
    if (!contents.sections.isEmpty() &&
        !contents.sections.first().files.isEmpty())
        text = QString::fromUtf8(contents.sections.first().files.first().data);
    QGuiApplication::clipboard()->setText(text);
    ToastManager::instance().show(
        this, QCoreApplication::translate("SupportBundleDialog",
                                          "Environment copied."));
}

// -- the rows of plugins' sections --------------------------------------------

void SupportBundleDialog::add_plugin_rows(QWidget* list,
                                          QVBoxLayout* list_layout)
{
    if (plugins_ == nullptr)
        return;
    const plugin_snapshot_ptr snapshot = plugins_->snapshot();
    if (!snapshot)
        return;
    const QStringList places = plugins_->place_names();
    for (const plugin_view& plugin : snapshot->plugins)
    {
        // A plugin that is off, has failed or was not granted the permission
        // has no row.
        if (plugin.state != plugin_state::available || !plugin.bundle_granted)
            continue;
        for (const plugin_bundle_section_view& section : plugin.bundle_sections)
        {
            const int index = static_cast<int>(plugin_rows_.size());
            plugin_row entry;
            entry.plugin_id = plugin.id;
            entry.plugin_name = plugin.name;
            entry.section = section;

            const QString title = plain_text(
                section.title.isEmpty() ? section.id : section.title);
            const QString added_by = QCoreApplication::translate(
                                         "SupportBundleDialog", "Added by %1")
                                         .arg(plain_text(plugin.name));

            auto* frame = new click_row(list);
            frame->setAttribute(Qt::WA_StyledBackground, true);
            if (section.sensitive)
                frame->setProperty("note", QStringLiteral("warn"));
            auto* layout = new QHBoxLayout(frame);
            layout->setContentsMargins(12, 10, 12, 10);
            layout->setSpacing(12);

            auto* check = new QCheckBox(frame);
            check->setObjectName(QStringLiteral("bundlePlugin_%1_%2")
                                     .arg(plugin.id, section.id));
            check->setAccessibleName(title);
            check->setAccessibleDescription(added_by);
            // A section of a plugin is off until the person ticks it, every
            // time the dialog opens.
            check->setChecked(false);
            frame->set_check(check);
            layout->addWidget(check, 0, Qt::AlignTop);

            auto* column = new QVBoxLayout();
            column->setContentsMargins(0, 0, 0, 0);
            column->setSpacing(2);
            auto* heading = new QLabel(frame);
            heading->setTextFormat(Qt::PlainText);
            heading->setText(wrappable_text(title));
            QFont font = Theme::instance().font(text_style::body);
            font.setWeight(QFont::DemiBold);
            heading->setFont(font);
            heading->setWordWrap(true);
            column->addWidget(heading);
            auto* detail = new QLabel(frame);
            detail->setTextFormat(Qt::PlainText);
            detail->setText(added_by);
            detail->setFont(Theme::instance().font(text_style::caption));
            detail->setWordWrap(true);
            if (!section.sensitive)
            {
                detail->setProperty("muted", true);
                polish(detail);
            }
            column->addWidget(detail);
            add_tag_line(column, frame, section.id + QLatin1Char('/'),
                         section.sensitive);

            entry.status = new QLabel(frame);
            entry.status->setObjectName(QStringLiteral("bundlePluginStatus"));
            entry.status->setTextFormat(Qt::PlainText);
            entry.status->setFont(Theme::instance().font(text_style::caption));
            entry.status->setWordWrap(true);
            entry.status->hide();
            column->addWidget(entry.status);

            entry.cancel = make_dialog_button(
                QCoreApplication::translate("SupportBundleDialog", "Cancel"),
                "quiet", frame);
            entry.cancel->setObjectName(QStringLiteral("bundlePluginCancel"));
            entry.cancel->setAutoDefault(false);
            entry.cancel->setAccessibleName(
                QCoreApplication::translate("SupportBundleDialog", "Cancel %1")
                    .arg(title));
            entry.cancel->hide();
            column->addWidget(entry.cancel, 0, Qt::AlignLeft);

            entry.form = new BundleSettingsForm(section, places, frame);
            entry.form->setObjectName(QStringLiteral("bundlePluginSettings"));
            if (entry.form->empty())
            {
                delete entry.form;
                entry.form = nullptr;
            }
            else
            {
                entry.form->hide();
                column->addWidget(entry.form);
            }
            layout->addLayout(column, 1);
            polish(frame);

            entry.frame = frame;
            entry.check = check;
            entry.settle = new QTimer(this);
            entry.settle->setSingleShot(true);
            entry.settle->setInterval(400);
            plugin_rows_.push_back(entry);
            list_layout->addWidget(frame);

            connect(check, &QCheckBox::toggled, this,
                    [this, index](bool on) { plugin_row_toggled(index, on); });
            connect(plugin_rows_[index].cancel, &QPushButton::clicked, this,
                    [this, index]
                    { plugin_rows_[index].check->setChecked(false); });
            connect(plugin_rows_[index].settle, &QTimer::timeout, this,
                    [this, index] { ask_plugin(index); });
            if (plugin_rows_[index].form != nullptr)
            {
                connect(plugin_rows_[index].form, &BundleSettingsForm::changed,
                        this, [this, index] { plugin_row_changed(index); });
            }
        }
    }
    if (plugin_rows_.isEmpty())
        return;
    connect(plugins_, &PluginBackend::bundle_section_progress, this,
            &SupportBundleDialog::plugin_progressed);
    connect(plugins_, &PluginBackend::bundle_section_prepared, this,
            &SupportBundleDialog::plugin_prepared);
}

void SupportBundleDialog::plugin_row_toggled(int index, bool on)
{
    plugin_row& entry = plugin_rows_[index];
    if (on)
    {
        if (entry.form != nullptr)
            entry.form->show();
        ask_plugin(index);
        return;
    }
    stop_asking(index);
    entry.state = phase::idle;
    entry.files.clear();
    if (entry.form != nullptr)
        entry.form->hide();
    show_plugin_state(index);
    update_save();
    rebuild();
}

void SupportBundleDialog::plugin_row_changed(int index)
{
    plugin_row& entry = plugin_rows_[index];
    if (!entry.check->isChecked())
        return;
    // What was prepared is for the old settings: it leaves the preview, and
    // the plugin is asked again once the person has stopped typing.
    const bool had_files = entry.state == phase::ready;
    stop_asking(index);
    entry.state = phase::waiting;
    entry.has_progress = false;
    entry.files.clear();
    show_plugin_state(index);
    update_save();
    if (had_files)
        rebuild();
    entry.settle->start();
}

void SupportBundleDialog::ask_plugin(int index)
{
    plugin_row& entry = plugin_rows_[index];
    stop_asking(index);
    const bool had_files = entry.state == phase::ready;
    entry.state = phase::waiting;
    entry.has_progress = false;
    entry.announced = -1;
    entry.files.clear();
    plugin_bundle_request request;
    request.plugin_id = entry.plugin_id;
    request.section = entry.section.id;
    request.settings = entry.form != nullptr ? entry.form->settings_json()
                                             : QStringLiteral("{}");
    entry.request = plugins_->prepare_bundle_section(request);
    show_plugin_state(index);
    update_save();
    if (had_files)
        rebuild();
}

void SupportBundleDialog::stop_asking(int index)
{
    plugin_row& entry = plugin_rows_[index];
    if (entry.settle != nullptr)
        entry.settle->stop();
    if (entry.request != 0 && plugins_ != nullptr)
        plugins_->cancel_bundle_section(entry.request);
    // The answer to what was cancelled is not for this row any more.
    entry.request = 0;
}

void SupportBundleDialog::show_plugin_state(int index)
{
    plugin_row& entry = plugin_rows_[index];
    switch (entry.state)
    {
    case phase::idle:
    case phase::ready:
        entry.status->clear();
        entry.status->hide();
        entry.cancel->hide();
        break;
    case phase::waiting:
    {
        const QString text =
            entry.has_progress
                ? QCoreApplication::translate("SupportBundleDialog", "%1 of %2")
                      .arg(entry.done)
                      .arg(entry.total)
                : QCoreApplication::translate("SupportBundleDialog",
                                              "Waiting for the plugin.");
        entry.status->setText(text);
        entry.status->setAccessibleName(text);
        entry.status->setProperty("muted", true);
        polish(entry.status);
        entry.status->show();
        entry.cancel->show();
        break;
    }
    case phase::failed:
        // The text was set when the section failed, and stays until the row is
        // ticked again.
        entry.status->show();
        entry.cancel->hide();
        break;
    }
}

void SupportBundleDialog::plugin_progressed(quint64 request, quint64 done,
                                            quint64 total)
{
    const int index = plugin_row_for(request);
    if (index < 0)
        return;
    plugin_row& entry = plugin_rows_[index];
    if (entry.state != phase::waiting || total == 0)
        return;
    entry.has_progress = true;
    entry.done = std::min(done, total);
    entry.total = total;
    show_plugin_state(index);
    // A polite announcement for each tenth of the way, not for each report.
    const int tenth = static_cast<int>(entry.done * 10 / entry.total);
    if (tenth > entry.announced && isVisible())
    {
        entry.announced = tenth;
        announce_politely(entry.status, entry.status->text());
    }
}

void SupportBundleDialog::plugin_prepared(const plugin_bundle_result& result)
{
    const int index = plugin_row_for(result.request);
    if (index < 0)
        return;
    plugin_row& entry = plugin_rows_[index];
    entry.request = 0;
    if (result.problem == plugin_bundle_problem::none)
    {
        entry.files.clear();
        for (const plugin_bundle_file& file : result.files)
            entry.files.push_back({file.name, file.data});
        entry.state = phase::ready;
        show_plugin_state(index);
        update_save();
        rebuild();
        return;
    }
    // The section is left out and says why; the rest of the bundle stays.
    entry.state = phase::failed;
    entry.files.clear();
    // A plugin that could not prepare a section with settings may need other
    // settings, such as notes that are still empty. The row stays ticked and
    // its settings stay open, so the person can change them; a change asks
    // the plugin again (plugin_row_changed). Any other problem unticks it.
    const bool keep_settings_open =
        result.problem == plugin_bundle_problem::not_prepared &&
        entry.form != nullptr;
    const QString text =
        QCoreApplication::translate("SupportBundleDialog", "Not added. %1")
            .arg(problem_text(result.problem));
    entry.status->setText(text);
    entry.status->setAccessibleName(text);
    entry.status->setProperty("muted", QVariant());
    polish(entry.status);
    if (!keep_settings_open)
    {
        {
            const QSignalBlocker blocker(entry.check);
            entry.check->setChecked(false);
        }
        if (entry.form != nullptr)
            entry.form->hide();
    }
    show_plugin_state(index);
    update_save();
    rebuild();
    if (isVisible())
        announce_politely(entry.status, text);
}

int SupportBundleDialog::plugin_row_of(const QString& plugin_id,
                                       const QString& section_id) const
{
    for (int index = 0; index < plugin_rows_.size(); ++index)
    {
        if (plugin_rows_.at(index).plugin_id == plugin_id &&
            plugin_rows_.at(index).section.id == section_id)
            return index;
    }
    return -1;
}

int SupportBundleDialog::plugin_row_for(quint64 request) const
{
    if (request == 0)
        return -1;
    for (int index = 0; index < plugin_rows_.size(); ++index)
    {
        if (plugin_rows_.at(index).request == request)
            return index;
    }
    return -1;
}

QVector<QCheckBox*> SupportBundleDialog::plugin_checks() const
{
    QVector<QCheckBox*> all;
    for (const plugin_row& entry : plugin_rows_)
        all.push_back(entry.check);
    return all;
}

QCheckBox* SupportBundleDialog::plugin_check(const QString& plugin_id,
                                             const QString& section_id) const
{
    const int index = plugin_row_of(plugin_id, section_id);
    return index < 0 ? nullptr : plugin_rows_.at(index).check;
}

QString SupportBundleDialog::plugin_status(const QString& plugin_id,
                                           const QString& section_id) const
{
    const int index = plugin_row_of(plugin_id, section_id);
    if (index < 0 || !plugin_rows_.at(index).status->isVisibleTo(this))
        return {};
    return plugin_rows_.at(index).status->text();
}

QPushButton* SupportBundleDialog::plugin_cancel(const QString& plugin_id,
                                                const QString& section_id) const
{
    const int index = plugin_row_of(plugin_id, section_id);
    return index < 0 ? nullptr : plugin_rows_.at(index).cancel;
}

BundleSettingsForm*
SupportBundleDialog::plugin_form(const QString& plugin_id,
                                 const QString& section_id) const
{
    const int index = plugin_row_of(plugin_id, section_id);
    return index < 0 ? nullptr : plugin_rows_.at(index).form;
}

bool SupportBundleDialog::preparing() const
{
    return std::any_of(
        plugin_rows_.begin(), plugin_rows_.end(), [](const plugin_row& entry)
        { return entry.check->isChecked() && entry.state == phase::waiting; });
}

void SupportBundleDialog::update_save()
{
    if (save_ == nullptr)
        return;
    const bool waiting = preparing();
    save_->setEnabled(available_ && !waiting);
    if (available_)
    {
        save_->setToolTip(
            waiting ? QCoreApplication::translate("SupportBundleDialog",
                                                  "Waiting for the plugin.")
                    : QString());
    }
}

} // namespace vss::gui::support
