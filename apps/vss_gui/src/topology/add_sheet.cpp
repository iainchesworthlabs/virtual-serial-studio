//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "topology/add_sheet.hpp"

#include "theme/icon_provider.hpp"
#include "theme/theme.hpp"
#include "backend/com_numbers.hpp"
#include "support/bundle_settings_form.hpp"
#include "support/plugin_text.hpp"
#include "topology/toolbox.hpp"
#include "widgets/common.hpp"
#include "widgets/controls.hpp"
#include "widgets/notes.hpp"

#include <vss/core/profile.hpp>

#include <QComboBox>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QScreen>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace vss::gui::topology
{
namespace
{

/// The arrow of a collapsed section points the way the text reads on.
Qt::ArrowType collapsed_arrow()
{
    return QGuiApplication::layoutDirection() == Qt::RightToLeft
               ? Qt::LeftArrow
               : Qt::RightArrow;
}

constexpr int kKindNew = 0;
constexpr int kKindFixture = 1;
constexpr int kKindLoopback = 2;
constexpr int kKindExisting = 3;
/// A fixture type of a plugin.  The entry's data is this plus the type's place
/// in `fixtures_`, so one int says both the kind and which type.
constexpr int kKindPlugin = 4;
/// A bus of the setup.  The entry's data is this plus the bus's place in
/// `buses_`.  It is far above the plugin types, which count up from
/// `kKindPlugin`, so the two never meet.
constexpr int kKindBus = 100000;

struct framing
{
    unsigned data_bits = 8;
    vss::parity_mode parity{};
    vss::stop_bits_mode stop_bits{};
    const char* label = nullptr;
};

constexpr framing kFramings[] = {
    {8, vss::parity_mode::none, vss::stop_bits_mode::one, "8N1"},
    {7, vss::parity_mode::even, vss::stop_bits_mode::one, "7E1"},
    {7, vss::parity_mode::odd, vss::stop_bits_mode::one, "7O1"},
    {8, vss::parity_mode::even, vss::stop_bits_mode::one, "8E1"},
    {8, vss::parity_mode::none, vss::stop_bits_mode::two, "8N2"},
};

bool single_kind(canvas_item item)
{
    return item == canvas_item::port || item == canvas_item::fixture ||
           item == canvas_item::loopback;
}

} // namespace

QString slot_label(canvas_item item, int index, int slots)
{
    const int number = index + 1;
    switch (item)
    {
    case canvas_item::pair:
        return index == 0 ? AddSheet::tr("End A") : AddSheet::tr("End B");
    case canvas_item::split:
        return index == 0 ? AddSheet::tr("Source")
                          : AddSheet::tr("Target %1").arg(index);
    case canvas_item::join:
        return index == 0 ? AddSheet::tr("Target")
                          : AddSheet::tr("Source %1").arg(index);
    case canvas_item::switch_link:
        return index == 0 ? AddSheet::tr("Device")
                          : AddSheet::tr("Program %1").arg(index);
    case canvas_item::bus:
        return AddSheet::tr("Member %1").arg(number);
    case canvas_item::redirect:
        return index == 0 ? AddSheet::tr("From") : AddSheet::tr("To");
    case canvas_item::monitor:
        return index == 0 ? AddSheet::tr("Watched") : AddSheet::tr("Copy");
    case canvas_item::bench:
        return index % 2 == 0 ? AddSheet::tr("Fixture %1").arg(index / 2 + 1)
                              : AddSheet::tr("Port %1").arg(index / 2 + 1);
    case canvas_item::port:
    case canvas_item::fixture:
    case canvas_item::loopback:
    case canvas_item::device:
    case canvas_item::network:
    case canvas_item::share:
        break;
    }
    return slots == 1 ? AddSheet::tr("Name")
                      : AddSheet::tr("Name %1").arg(number);
}

AddSheet::AddSheet(canvas_item item, const std::vector<port_view>& ports,
                   QWidget* parent)
    : QDialog(parent), item_(item), ports_(ports)
{
    // The title, name and surface style make this a panel-style dialog; the
    // title doubles as the accessible name.
    const QString title = tr("Add %1").arg(item_label(item).toLower());
    setWindowTitle(title);
    setAccessibleName(title);
    setObjectName(QStringLiteral("canvasAddSheet"));
    setProperty("surface", QStringLiteral("panel"));
    polish(this);
    setMinimumWidth(340);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);

    // Top to bottom: heading and description, the count (if it can vary), one
    // row per port, optional line settings, an error banner and the buttons.
    auto* heading = new QHBoxLayout();
    heading->setSpacing(8);
    auto* icon = new QLabel(this);
    icon->setPixmap(IconProvider::instance()
                        .icon(item_icon(item), colour_role::ink, 20)
                        .pixmap(20, 20));
    heading->addWidget(icon);
    heading_ = make_label(title, text_style::subtitle, this);
    heading->addWidget(heading_, 1);
    layout->addLayout(heading);
    auto* description =
        make_label(item_description(item), text_style::caption, this);
    description->setWordWrap(true);
    description->setProperty("muted", true);
    layout->addWidget(description);

    // The count box is only shown when the item can have a varying number of
    // ports. Changing it rebuilds the rows.
    if (minimum_count(item) != maximum_count(item))
    {
        count_ = new QSpinBox(this);
        count_->setObjectName(QStringLiteral("addSheetCount"));
        count_->setAccessibleName(tr("How many"));
        count_->setRange(minimum_count(item), maximum_count(item));
        count_->setValue(default_count(item));
        layout->addWidget(new FormRow(tr("How many"), count_, {}, this));
        connect(count_, &QSpinBox::valueChanged, this,
                [this](int value) { rebuild_rows(slot_count(item_, value)); });
    }

    // The rows are made and replaced by rebuild_rows(), so they get a host of
    // their own to be built into.
    rows_host_ = new QWidget(this);
    grid_ = new QGridLayout(rows_host_);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setHorizontalSpacing(8);
    grid_->setVerticalSpacing(8);
    layout->addWidget(rows_host_);

    // The muted line naming the plugin a fixture type comes from.  It stays
    // hidden until the sheet was opened from a plugin's tile.
    plugin_note_ = new QLabel(this);
    plugin_note_->setObjectName(QStringLiteral("addSheetPluginNote"));
    plugin_note_->setWordWrap(true);
    plugin_note_->setFont(Theme::instance().font(text_style::caption));
    plugin_note_->setProperty("muted", true);
    plugin_note_->hide();
    layout->addWidget(plugin_note_);

    // The settings of a plugin's fixture type beyond its port: a file to
    // play, a choice, a number. Hidden until a row names a type that has any.
    extras_host_ = new QWidget(this);
    extras_host_->setObjectName(QStringLiteral("addSheetPluginSettings"));
    auto* extras_layout = new QVBoxLayout(extras_host_);
    extras_layout->setContentsMargins(0, 0, 0, 0);
    extras_layout->setSpacing(6);
    extras_host_->hide();
    layout->addWidget(extras_host_);

    // The COM number row stays hidden until set_com_numbers() offers it.
    com_ = new QComboBox(this);
    com_->setObjectName(QStringLiteral("addSheetCom"));
    com_->setEditable(true);
    com_->setInsertPolicy(QComboBox::NoInsert);
    com_->setAccessibleName(tr("COM number"));
    com_->setValidator(new QRegularExpressionValidator(
        QRegularExpression(
            QStringLiteral("(?:[Cc][Oo][Mm])?[0-9]{0,3}|Automatic")),
        com_));
    com_row_ = new FormRow(tr("COM number"), com_, {}, this);
    com_row_->setVisible(false);
    layout->addWidget(com_row_);
    connect(com_, &QComboBox::currentTextChanged, this,
            [this] { update_state(); });

    // Baud rate and framing are rarely needed, so they sit behind a toggle
    // that is closed at first.
    more_ = new QToolButton(this);
    more_->setObjectName(QStringLiteral("addSheetMore"));
    more_->setText(tr("More settings"));
    more_->setCheckable(true);
    more_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    more_->setArrowType(collapsed_arrow());
    layout->addWidget(more_);

    settings_ = new QWidget(this);
    auto* settings_layout = new QHBoxLayout(settings_);
    settings_layout->setContentsMargins(0, 0, 0, 0);
    baud_ = new QComboBox(settings_);
    baud_->setAccessibleName(tr("Baud rate"));
    baud_->setEditable(true);
    for (const int value : {9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600,
                                1000000, 2000000, 3000000, 4000000, 12000000})
        baud_->addItem(QString::number(value), value);
    baud_->setCurrentText(QStringLiteral("115200"));
    // The baud rate can be typed as well as chosen, within a sane range.
    baud_->setValidator(new QIntValidator(50, 12'000'000, baud_));
    framing_ = new QComboBox(settings_);
    framing_->setAccessibleName(tr("Framing"));
    for (const auto& value : kFramings)
        framing_->addItem(QString::fromLatin1(value.label));
    settings_layout->addWidget(new FormRow(tr("Baud rate"), baud_, {}, this));
    settings_layout->addWidget(new FormRow(tr("Framing"), framing_, {}, this));
    settings_->setVisible(false);
    layout->addWidget(settings_);
    settings_note_ = new QLabel(this);
    settings_note_->setObjectName(QStringLiteral("addSheetSettingsNote"));
    settings_note_->setWordWrap(true);
    settings_note_->setFont(Theme::instance().font(text_style::caption));
    settings_note_->setProperty("muted", true);
    settings_note_->hide();
    layout->addWidget(settings_note_);
    connect(more_, &QToolButton::toggled, this,
            [this](bool on)
            {
                settings_->setVisible(on);
                more_->setArrowType(on ? Qt::DownArrow : collapsed_arrow());
                adjustSize();
            });

    // The error banner stays hidden until show_error() has something to say.
    error_ = new NoteBanner(NoteBanner::kind::danger, {}, this);
    error_->setObjectName(QStringLiteral("addSheetError"));
    error_->hide();
    layout->addWidget(error_);

    auto* buttons = new QHBoxLayout();
    buttons->addStretch(1);
    auto* cancel = new QPushButton(tr("Cancel"), this);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(cancel);
    // Add is the default button, so Enter adds; update_state() enables it.
    add_ = new QPushButton(tr("Add"), this);
    add_->setObjectName(QStringLiteral("addSheetAdd"));
    set_role(add_, "primary");
    add_->setDefault(true);
    connect(add_, &QPushButton::clicked, this, [this] { submit(); });
    buttons->addWidget(add_);
    layout->addLayout(buttons);

    // Make the first set of rows now that the widgets they update exist.
    rebuild_rows(slot_count(item, default_count(item)));
}

void AddSheet::rebuild_rows(int slots)
{
    VSS_PROFILE_ZONE("gui.topology.add_sheet.rebuild_rows");
    // Keep what the user typed in the rows that stay.
    QVector<bundle_slot> kept;
    // The data of the kind each kept row had, so a row that watched a bus is
    // put back on the bus and not on the port that stands for it.
    QVector<int> kept_kind;
    for (const row& line : rows_)
    {
        bundle_slot slot;
        const int kind = line.kind->currentData().toInt();
        slot.kind = kind >= kKindBus        ? slot_kind::existing
                    : kind == kKindExisting ? slot_kind::existing
                    : kind == kKindFixture  ? slot_kind::new_fixture
                    : kind == kKindLoopback ? slot_kind::new_loopback
                    : kind >= kKindPlugin   ? slot_kind::plugin_fixture
                                            : slot_kind::new_port;
        slot.name = slot.kind == slot_kind::existing ? existing_name(line)
                                                     : line.name->text();
        if (slot.kind == slot_kind::plugin_fixture)
            apply_choice(slot, kind - kKindPlugin);
        kept.append(slot);
        kept_kind.append(kind);
        delete line.label;
        delete line.kind;
        delete line.name;
    }
    rows_.clear();

    // Defaults for rows that did not exist before, plus the names already in
    // use so new ones do not clash with them.
    bundle_request fresh = default_request(
        item_, ports_,
        count_ != nullptr ? count_->value() : default_count(item_));
    QStringList taken;
    for (const bundle_slot& slot : kept)
        taken.append(slot.name);

    // Build one row per slot: label, kind chooser and name box. The kind
    // chooser lists the three new kinds, then every existing port.
    for (int index = 0; index < slots; ++index)
    {
        row line;
        line.label = new QLabel(slot_label(item_, index, slots), rows_host_);
        line.kind = new QComboBox(rows_host_);
        line.kind->setAccessibleName(
            tr("%1 kind").arg(slot_label(item_, index, slots)));
        line.kind->addItem(tr("New port"), kKindNew);
        line.kind->addItem(tr("New fixture"), kKindFixture);
        line.kind->addItem(tr("Loopback"), kKindLoopback);
        // One entry per fixture type of a plugin that is available now.  A
        // type that cannot be placed is not here at all, so no entry that
        // lies is shown disabled.
        for (std::size_t which = 0; which < fixtures_.size(); ++which)
        {
            line.kind->addItem(
                tr("%1 (plugin)").arg(fixtures_[which].type_name),
                kKindPlugin + static_cast<int>(which));
        }
        // The watched end of a monitor can be a bus as a whole.
        if (item_ == canvas_item::monitor && index == 0)
        {
            for (std::size_t which = 0; which < buses_.size(); ++which)
            {
                line.kind->addItem(buses_[which].label,
                                   kKindBus + static_cast<int>(which));
            }
        }
        for (const port_view& port : ports_)
            line.kind->addItem(port.name, kKindExisting);
        line.name = new QLineEdit(rows_host_);
        line.name->setAccessibleName(
            tr("%1 name").arg(slot_label(item_, index, slots)));

        // A row that was already there keeps what it had; the others take
        // the default.
        bundle_slot slot =
            index < kept.size() ? kept[index] : fresh.slots.value(index);
        if (placed_ >= 0 && slot.kind != slot_kind::plugin_fixture &&
            slot.kind != slot_kind::existing)
        {
            // A sheet opened from the tile of a plugin's fixture type adds
            // that type in every row, including one that was there before the
            // sheet knew which type it adds.
            slot.kind = slot_kind::plugin_fixture;
            apply_choice(slot, placed_);
            static const QRegularExpression made_up(
                QStringLiteral("^(port|fixture|loopback)-\\d+$"));
            if (index < kept.size() && made_up.match(slot.name).hasMatch())
            {
                // A name the sheet made up for another kind follows the type,
                // as choosing another kind in the row does.
                slot.name = next_free_name(ports_, slot.type_id, taken);
                taken.append(slot.name);
            }
        }
        if (index >= kept.size())
        {
            // A new row gets a name nothing else has.
            slot.name = next_free_name(ports_, slot_name_base(slot), taken);
            taken.append(slot.name);
        }
        // Select the matching kind: indexes 0 to 2 are the new kinds, in the
        // order added above, and an existing port is found by its name.
        switch (slot.kind)
        {
        case slot_kind::new_port:
            line.kind->setCurrentIndex(0);
            break;
        case slot_kind::new_fixture:
            line.kind->setCurrentIndex(1);
            break;
        case slot_kind::new_loopback:
            line.kind->setCurrentIndex(2);
            break;
        case slot_kind::plugin_fixture:
            line.kind->setCurrentIndex(std::max(
                0, line.kind->findData(kKindPlugin + choice_row(slot))));
            break;
        case slot_kind::existing:
        {
            // A row that watched a bus stays on it while the bus is there.
            const int bus_entry =
                index < kept_kind.size() && kept_kind[index] >= kKindBus
                    ? line.kind->findData(kept_kind[index])
                    : -1;
            line.kind->setCurrentIndex(
                bus_entry >= 0 ? bus_entry
                               : std::max(0, line.kind->findText(slot.name)));
            break;
        }
        }
        if (slot.kind != slot_kind::existing)
            line.name->setText(slot.name);
        // Items that only ever make one kind of port have nothing to choose.
        line.kind->setVisible(!single_kind(item_));

        grid_->addWidget(line.label, index, 0);
        grid_->addWidget(line.kind, index, 1);
        grid_->addWidget(line.name, index, 2);
        rows_.append(line);

        // Changing a row's kind may rename it and show or hide its name box;
        // any change revalidates the whole sheet.
        const int position = index;
        connect(line.kind, &QComboBox::currentIndexChanged, this,
                [this, position]
                {
                    rename_default(position);
                    sync_name_visibility(position);
                    update_state();
                });
        connect(line.name, &QLineEdit::textChanged, this,
                [this] { update_state(); });
        sync_name_visibility(index);
    }
    // Let the name column take the width, then size the dialog to fit and put
    // focus on the first name.
    grid_->setColumnStretch(2, 1);
    update_state();
    adjustSize();
    if (!rows_.isEmpty())
        rows_.first().name->setFocus(Qt::OtherFocusReason);
}

void AddSheet::set_com_numbers(std::map<unsigned, com_use> uses)
{
    if (item_ != canvas_item::port)
        return;
    com_uses_ = std::move(uses);
    const QSignalBlocker block(com_);
    com_->clear();
    com_->addItem(tr("Automatic"));
    for (const unsigned candidate :
         free_com_numbers(com_uses_, 1, 48))
        com_->addItem(QStringLiteral("COM%1").arg(candidate));
    com_->setCurrentIndex(0);
    com_row_->set_hint(
        tr("A program that opens a fixed name such as COM3 needs the same "
           "number every time. Automatic picks a free one."));
    com_row_->setVisible(true);
    update_state();
    adjustSize();
}

unsigned AddSheet::com_number() const
{
    if (com_row_ == nullptr || com_row_->isHidden())
        return 0;
    QString text = com_->currentText().trimmed();
    if (text.startsWith(QLatin1String("com"), Qt::CaseInsensitive))
        text.remove(0, 3);
    bool ok = false;
    const unsigned value = text.toUInt(&ok);
    return ok ? value : 0U;
}

void AddSheet::rename_default(int index)
{
    if (index < 0 || index >= rows_.size())
        return;
    // A name the sheet made up follows the kind ("port-2" becomes
    // "fixture-1"); a name the user typed stays.  A plugin type's id is a
    // base too, so a row moved off it stops carrying its name.
    QStringList bases{QStringLiteral("port"), QStringLiteral("fixture"),
                      QStringLiteral("loopback")};
    for (const plugin_fixture_choice& each : fixtures_)
        bases.append(each.type_id);
    const QRegularExpression made_up(
        QStringLiteral("^(%1)-\\d+$").arg(bases.join(QLatin1Char('|'))));
    QLineEdit* name = rows_[index].name;
    if (!made_up.match(name->text()).hasMatch())
        return;
    const int kind = rows_[index].kind->currentData().toInt();
    if (kind >= kKindBus)
        return;
    const int which = kind >= kKindPlugin ? kind - kKindPlugin : -1;
    if (which >= static_cast<int>(fixtures_.size()))
        return;
    const QString base =
        which >= 0 ? fixtures_.at(static_cast<std::size_t>(which)).type_id
        : kind == kKindFixture  ? QStringLiteral("fixture")
        : kind == kKindLoopback ? QStringLiteral("loopback")
                                : QStringLiteral("port");
    if (name->text().startsWith(base + QLatin1Char('-')))
        return;
    QStringList taken;
    for (int other = 0; other < rows_.size(); ++other)
    {
        if (other != index)
            taken.append(rows_[other].name->text());
    }
    name->setText(next_free_name(ports_, base, taken));
}

void AddSheet::sync_name_visibility(int index)
{
    if (index < 0 || index >= rows_.size())
        return;
    // An existing port and a bus are chosen, not named.
    const int kind = rows_[index].kind->currentData().toInt();
    const bool existing = kind == kKindExisting || kind >= kKindBus;
    rows_[index].name->setVisible(!existing);
}

void AddSheet::update_state()
{
    VSS_PROFILE_ZONE("gui.topology.add_sheet.update_state");
    const bundle_request value = request();
    QStringList names;
    bool ok = true;
    for (const bundle_slot& slot : value.slots)
    {
        if (slot.name.trimmed().isEmpty() || names.contains(slot.name))
            ok = false;
        names.append(slot.name);
        if (slot.kind != slot_kind::existing)
        {
            const bool taken = std::any_of(ports_.begin(), ports_.end(),
                                           [&slot](const port_view& port)
                                           { return port.name == slot.name; });
            if (taken)
                ok = false;
        }
    }
    if (com_row_ != nullptr && !com_row_->isHidden())
    {
        com_row_->clear_error();
        const unsigned number = com_number();
        const bool automatic =
            com_->currentText().trimmed().compare(tr("Automatic"),
                                                  Qt::CaseInsensitive) == 0 ||
            com_->currentText().trimmed().isEmpty();
        QString reason;
        if (!automatic && (number < 1 || number > 255))
            reason = tr("Choose a number from 1 to 255, or Automatic.");
        else if (const auto found = com_uses_.find(number);
                 !automatic && found != com_uses_.end())
            reason = tr("COM%1 is used by %2. Choose a free number.")
                         .arg(number)
                         .arg(com_use_text(found->second));
        if (!reason.isEmpty())
        {
            com_row_->set_error(reason);
            ok = false;
        }
    }
    sync_extras();
    update_files_note();
    if (!extras_ready())
        ok = false;
    if (add_ != nullptr)
        add_->setEnabled(ok);
    update_source_settings();
}

int AddSheet::asked_choice() const
{
    for (const row& line : rows_)
    {
        const int kind = line.kind->currentData().toInt();
        int which = -1;
        if (single_kind(item_) && placed_ >= 0)
            which = placed_;
        else if (kind >= kKindPlugin)
            which = kind - kKindPlugin;
        if (which >= 0 && which < static_cast<int>(fixtures_.size()) &&
            !fixtures_.at(static_cast<std::size_t>(which)).settings.empty())
            return which;
    }
    return -1;
}

void AddSheet::sync_extras()
{
    if (extras_host_ == nullptr)
        return;
    const int which = asked_choice();
    if (which == extras_for_)
        return;
    extras_for_ = which;
    if (extras_form_ != nullptr)
    {
        delete extras_form_;
        extras_form_ = nullptr;
    }
    // The note about the files goes with the rest of the host's children.
    files_note_ = nullptr;
    // Everything above the form goes with it: the heading and the note.
    while (QLayoutItem* item = extras_host_->layout()->takeAt(0))
    {
        delete item->widget();
        delete item;
    }
    if (which < 0)
    {
        extras_host_->hide();
        fit_to_content();
        return;
    }
    const plugin_fixture_choice& chosen =
        fixtures_.at(static_cast<std::size_t>(which));
    plugin_bundle_section_view section;
    for (const plugin_fixture_setting& each : chosen.settings)
        section.settings.push_back(each.setting);
    QStringList names;
    for (const port_view& port : ports_)
        names << port.name;
    auto* heading = make_label(tr("Settings"), text_style::heading,
                               extras_host_);
    extras_host_->layout()->addWidget(heading);
    extras_form_ = new support::BundleSettingsForm(section, names, extras_host_);
    extras_form_->setObjectName(QStringLiteral("addSheetPluginForm"));
    extras_host_->layout()->addWidget(extras_form_);
    auto* source = make_label(tr("These words come from the plugin."),
                              text_style::caption, extras_host_);
    source->setProperty("muted", true);
    extras_host_->layout()->addWidget(source);
    // Studio's own words, not the plugin's: what happens when the person
    // chooses a file that the plugin may not read. Hidden until they do.
    files_note_ = make_label(QString(), text_style::caption, extras_host_);
    files_note_->setObjectName(QStringLiteral("addSheetFilesNote"));
    files_note_->setWordWrap(true);
    files_note_->hide();
    extras_host_->layout()->addWidget(files_note_);
    connect(extras_form_, &support::BundleSettingsForm::changed, this,
            [this] { update_state(); });
    extras_host_->show();
    fit_to_content();
}

bool AddSheet::extras_ready() const
{
    const int which = extras_for_;
    if (which < 0 || extras_form_ == nullptr ||
        which >= static_cast<int>(fixtures_.size()))
        return true;
    const QJsonObject given =
        QJsonDocument::fromJson(extras_form_->settings_json().toUtf8())
            .object();
    for (const plugin_fixture_setting& each :
         fixtures_.at(static_cast<std::size_t>(which)).settings)
    {
        // A text, a path, a place or a list that is empty is left out of the
        // form's answer, so a missing one is a missing value.
        if (each.required && !given.contains(each.setting.id))
            return false;
    }
    return true;
}

void AddSheet::update_files_note()
{
    if (files_note_ == nullptr)
        return;
    QStringList notes;
    if (extras_form_ != nullptr && extras_for_ >= 0 &&
        extras_for_ < static_cast<int>(fixtures_.size()))
    {
        const QJsonObject given =
            QJsonDocument::fromJson(extras_form_->settings_json().toUtf8())
                .object();
        for (const plugin_fixture_setting& each :
             fixtures_.at(static_cast<std::size_t>(extras_for_)).settings)
        {
            // Only once a path is chosen for the setting that is refused.
            if (!each.denied_note.isEmpty() &&
                given.contains(each.setting.id) &&
                !notes.contains(each.denied_note))
                notes << each.denied_note;
        }
    }
    const QString text = notes.join(QLatin1Char(' '));
    if (files_note_->text() == text &&
        files_note_->isHidden() == text.isEmpty())
        return;
    files_note_->setText(text);
    files_note_->setVisible(!text.isEmpty());
    fit_to_content();
}

void AddSheet::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);
    fit_to_content();
}

void AddSheet::fit_to_content()
{
    adjustSize();
    // adjustSize() keeps a window to two thirds of the screen, and the least
    // size of the layout counts each wrapped line of help text as one line. A
    // sheet with several settings then came out shorter than its rows need,
    // and squeezed them. Give it the height the layout asks for at this
    // width, as far as the screen has room.
    if (layout() == nullptr || !layout()->hasHeightForWidth())
        return;
    const int needed = layout()->totalHeightForWidth(width());
    const QScreen* on = screen();
    const int frame = frameGeometry().height() - geometry().height();
    const int room =
        on != nullptr ? on->availableGeometry().height() - frame : needed;
    const int wanted = std::min(needed, room);
    if (wanted > height())
        resize(width(), wanted);
}

QString AddSheet::files_note_text() const
{
    return files_note_ == nullptr || files_note_->isHidden()
               ? QString()
               : files_note_->text();
}

void AddSheet::update_source_settings()
{
    if (item_ != canvas_item::monitor || settings_note_ == nullptr ||
        rows_.isEmpty())
        return;
    // A bus is watched at its first member, so its settings are that port's.
    const QString name = existing_name(rows_.first());
    const bool existing = !name.isEmpty();
    if (name == source_name_)
        return;
    source_name_ = name;
    const auto port =
        std::find_if(ports_.begin(), ports_.end(),
                     [&name](const port_view& view) { return view.name == name; });
    const bool follow = existing && port != ports_.end();
    baud_->setEnabled(!follow);
    framing_->setEnabled(!follow);
    settings_note_->setVisible(follow);
    if (!follow)
        return;
    // Show what the port really has, in the open, so it is not a hidden
    // default that differs from the port.
    const vss::serial_settings& have = port->serial;
    baud_->setCurrentText(QString::number(have.baud_rate));
    int index = -1;
    for (std::size_t each = 0; each < std::size(kFramings); ++each)
    {
        if (kFramings[each].data_bits == have.data_bits &&
            kFramings[each].parity == have.parity &&
            kFramings[each].stop_bits == have.stop_bits)
            index = static_cast<int>(each);
    }
    if (index < 0)
    {
        // A framing the list does not have is shown as it is.
        framing_->addItem(QString::fromStdString(vss::to_label(have)));
        index = framing_->count() - 1;
    }
    framing_->setCurrentIndex(index);
    settings_note_->setText(
        tr("Taken from %1. A monitor runs at the speed of the port it "
           "watches.")
            .arg(name));
    if (!more_->isChecked())
        more_->setChecked(true);
}

bool AddSheet::settings_editable() const
{
    return baud_->isEnabled() && framing_->isEnabled();
}

QString AddSheet::settings_note() const
{
    return settings_note_->isHidden() ? QString() : settings_note_->text();
}

bundle_request AddSheet::request() const
{
    bundle_request value;
    value.item = item_;
    for (const row& line : rows_)
    {
        bundle_slot slot;
        const int kind = line.kind->currentData().toInt();
        const int which =
            kind >= kKindPlugin && kind < kKindBus ? kind - kKindPlugin : -1;
        if (single_kind(item_) && placed_ >= 0)
        {
            // The sheet of a plugin's tile adds that type.
            slot.kind = slot_kind::plugin_fixture;
            apply_choice(slot, placed_);
        }
        else if (single_kind(item_))
            slot.kind = default_slot_kind(item_, 0);
        else if (which >= 0 && which < static_cast<int>(fixtures_.size()))
        {
            slot.kind = slot_kind::plugin_fixture;
            apply_choice(slot, which);
        }
        else if (kind == kKindExisting || kind >= kKindBus)
            slot.kind = slot_kind::existing;
        else if (kind == kKindFixture)
            slot.kind = slot_kind::new_fixture;
        else if (kind == kKindLoopback)
            slot.kind = slot_kind::new_loopback;
        else
            slot.kind = slot_kind::new_port;
        slot.name = slot.kind == slot_kind::existing
                        ? existing_name(line)
                        : line.name->text().trimmed();
        if (slot.kind == slot_kind::new_port && single_kind(item_))
            slot.com_number = com_number();
        // What the form asked goes with every slot of the type it was drawn
        // for. An empty answer is no answer.
        if (slot.kind == slot_kind::plugin_fixture && extras_form_ != nullptr &&
            extras_for_ >= 0 && extras_for_ == choice_row(slot))
        {
            const QString json = extras_form_->settings_json();
            if (!QJsonDocument::fromJson(json.toUtf8()).object().isEmpty())
                slot.params_json = json;
        }
        value.slots.append(slot);
    }
    bool ok = false;
    const int baud = baud_->currentText().toInt(&ok);
    if (ok && baud > 0)
        value.settings.baud_rate = static_cast<unsigned>(baud);
    const int index = std::clamp(framing_->currentIndex(), 0,
                                 static_cast<int>(std::size(kFramings)) - 1);
    value.settings.data_bits = kFramings[index].data_bits;
    value.settings.parity = kFramings[index].parity;
    value.settings.stop_bits = kFramings[index].stop_bits;
    return value;
}

int AddSheet::count() const
{
    return count_ == nullptr ? default_count(item_) : count_->value();
}

void AddSheet::set_count(int value)
{
    if (count_ != nullptr)
        count_->setValue(value);
}

void AddSheet::set_slot_kind(int index, slot_kind kind, const QString& existing)
{
    if (index < 0 || index >= rows_.size())
        return;
    QComboBox* combo = rows_[index].kind;
    switch (kind)
    {
    case slot_kind::new_port:
        combo->setCurrentIndex(0);
        break;
    case slot_kind::new_fixture:
        combo->setCurrentIndex(1);
        break;
    case slot_kind::new_loopback:
        combo->setCurrentIndex(2);
        break;
    case slot_kind::plugin_fixture:
        combo->setCurrentIndex(std::max(
            0, combo->findData(kKindPlugin + (placed_ >= 0 ? placed_ : 0))));
        break;
    case slot_kind::existing:
        combo->setCurrentIndex(std::max(0, combo->findText(existing)));
        break;
    }
}

void AddSheet::set_slot_name(int index, const QString& name)
{
    if (index >= 0 && index < rows_.size())
        rows_[index].name->setText(name);
}

int AddSheet::slot_rows() const
{
    return static_cast<int>(rows_.size());
}

QString AddSheet::slot_row_label(int index) const
{
    return index >= 0 && index < rows_.size() ? rows_[index].label->text()
                                              : QString();
}

QString AddSheet::existing_name(const row& line) const
{
    const int kind = line.kind->currentData().toInt();
    if (kind == kKindExisting)
        return line.kind->currentText();
    if (kind < kKindBus)
        return {};
    const std::size_t which = static_cast<std::size_t>(kind - kKindBus);
    if (which >= buses_.size())
        return {};
    for (const port_view& port : ports_)
    {
        if (port.id == buses_[which].port)
            return port.name;
    }
    return {};
}

void AddSheet::set_bus_choices(std::vector<bus_watch> buses)
{
    VSS_PROFILE_ZONE("gui.topology.add_sheet.bus_choices");
    buses_ = std::move(buses);
    if (!rows_.isEmpty())
        rebuild_rows(static_cast<int>(rows_.size()));
}

void AddSheet::set_slot_bus(int index, vss::link_id bus)
{
    if (index < 0 || index >= rows_.size())
        return;
    for (std::size_t which = 0; which < buses_.size(); ++which)
    {
        if (buses_[which].bus != bus)
            continue;
        QComboBox* combo = rows_[index].kind;
        const int entry = combo->findData(kKindBus + static_cast<int>(which));
        if (entry >= 0)
            combo->setCurrentIndex(entry);
        return;
    }
}

void AddSheet::set_plugin_fixture_choices(
    std::vector<plugin_fixture_choice> choices)
{
    VSS_PROFILE_ZONE("gui.topology.add_sheet.plugin_choices");
    fixtures_ = std::move(choices);
    if (placed_ >= static_cast<int>(fixtures_.size()))
        placed_ = -1;
    if (!rows_.isEmpty())
        rebuild_rows(static_cast<int>(rows_.size()));
}

void AddSheet::set_plugin_fixture_placed(const QString& plugin_id,
                                         const QString& type_id)
{
    const auto found = std::find_if(
        fixtures_.begin(), fixtures_.end(),
        [&](const plugin_fixture_choice& each)
        { return each.plugin_id == plugin_id && each.type_id == type_id; });
    if (found == fixtures_.end())
        return;
    placed_ = static_cast<int>(found - fixtures_.begin());
    const plugin_fixture_choice& chosen = *found;
    // The sheet of a plugin's tile is named for the type and says whose it
    // is: `screens/10-plugins.md`, "Toolbox".
    const QString title = tr("Add %1").arg(chosen.type_name);
    setWindowTitle(title);
    setAccessibleName(title);
    if (heading_ != nullptr)
        heading_->setText(title);
    if (plugin_note_ != nullptr)
    {
        plugin_note_->setText(chosen.provided_by);
        plugin_note_->setVisible(true);
    }
    if (!rows_.isEmpty())
        rebuild_rows(static_cast<int>(rows_.size()));
}

QStringList AddSheet::slot_kind_entries(int index) const
{
    if (index < 0 || index >= rows_.size())
        return {};
    QStringList out;
    const QComboBox* combo = rows_[index].kind;
    for (int each = 0; each < combo->count(); ++each)
        out.append(combo->itemText(each));
    return out;
}

QString AddSheet::plugin_note_text() const
{
    return plugin_note_ == nullptr || plugin_note_->isHidden()
               ? QString()
               : plugin_note_->text();
}

void AddSheet::apply_choice(bundle_slot& slot, int which) const
{
    if (which < 0 || which >= static_cast<int>(fixtures_.size()))
        return;
    const plugin_fixture_choice& chosen =
        fixtures_.at(static_cast<std::size_t>(which));
    slot.plugin_id = chosen.plugin_id;
    slot.plugin_name = chosen.plugin_name;
    slot.type_id = chosen.type_id;
}

int AddSheet::choice_row(const bundle_slot& slot) const
{
    const auto found =
        std::find_if(fixtures_.begin(), fixtures_.end(),
                     [&slot](const plugin_fixture_choice& each)
                     {
                         return each.plugin_id == slot.plugin_id &&
                                each.type_id == slot.type_id;
                     });
    if (found != fixtures_.end())
        return static_cast<int>(found - fixtures_.begin());
    return placed_ >= 0 ? placed_ : 0;
}

void AddSheet::show_error(const QString& text)
{
    error_->set_text(text);
    error_->clear_action();
    error_->setVisible(!text.isEmpty());
    adjustSize();
}

QString AddSheet::error_text() const
{
    return error_->isHidden() ? QString() : error_->text();
}

void AddSheet::submit()
{
    VSS_PROFILE_ZONE("gui.topology.add_sheet.submit");
    if (!add_->isEnabled())
        return;
    if (!attempt_)
    {
        accept();
        return;
    }
    const QString failure = attempt_(request());
    if (failure.isEmpty())
    {
        accept();
        return;
    }
    // Stay open with what was typed, say why, and put the cursor back in the
    // first name so the next try is one edit away.
    show_error(failure);
    if (setup_offered_ && setup_offered_())
    {
        error_->set_action(tr("Set up Virtual Serial Studio"),
                           [this]
                           {
                               reject();
                               Q_EMIT driver_setup_requested();
                           });
    }
    for (const row& line : rows_)
    {
        if (line.name->isVisibleTo(this))
        {
            line.name->setFocus(Qt::OtherFocusReason);
            line.name->selectAll();
            break;
        }
    }
}

} // namespace vss::gui::topology
