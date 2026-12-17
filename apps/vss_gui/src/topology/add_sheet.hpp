//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include "backend/canvas_edit.hpp"
#include "backend/com_number_uses.hpp"

#include <QDialog>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <map>
#include <utility>
#include <vector>

class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QToolButton;
class QWidget;

namespace vss::gui
{
class FormRow;
class NoteBanner;
}

namespace vss::gui::support
{
class BundleSettingsForm;
}

namespace vss::gui::topology
{

/// The label of a bundle's slot: "End A", "Source", "Target 2", ...
QString slot_label(canvas_item item, int index, int slots);

/// The Add sheet: what a toolbox tile will add, before it is added.
///
/// One row per slot with its kind (New port, New fixture, Loopback or a port
/// already on the canvas) and a name; "How many" for the bundles with a count;
/// "More settings" for the serial settings of the new ports.  Enter adds, Esc
/// cancels.  The sheet builds a `bundle_request` and does not call the
/// backend itself.  With an attempt set, Add hands the request to it: an empty
/// answer closes the sheet, anything else is the reason the add failed, shown
/// in the sheet, which stays open with what was typed so it can be fixed.
class AddSheet final : public QDialog
{
    Q_OBJECT

public:
    AddSheet(canvas_item item, const std::vector<port_view>& ports,
             QWidget* parent = nullptr);

    using attempt_function =
        std::function<QString(const bundle_request& request)>;
    void set_attempt(attempt_function attempt)
    {
        attempt_ = std::move(attempt);
    }
    /// Asked after a failed attempt: true when the reason can be fixed by the
    /// guided set-up, which adds that action to the reason.
    void set_setup_offer(std::function<bool()> offered)
    {
        setup_offered_ = std::move(offered);
    }

    /// Offers a "COM number" row (Automatic, then the free numbers) on the
    /// Port tile, where Windows can give a port a number.  `uses` are the
    /// numbers that are taken and by what.
    void set_com_numbers(std::map<unsigned, com_use> uses);
    QComboBox* com_number_combo() const noexcept { return com_; }
    /// Offers the fixture types of plugins (capability `plugin_fixtures`): the
    /// kind chooser of each slot gets one entry per type.  A type the plugin
    /// host cannot place now is not in the list at all, so no entry that
    /// could not be filled is ever shown disabled.
    void set_plugin_fixture_choices(std::vector<plugin_fixture_choice> choices);
    /// The sheet adds this one fixture type of a plugin, as the tile of a
    /// plugin's fixture type asks: titled "Add <type name>", and saying which
    /// plugin provides it.  Call it after the choices are set.
    void set_plugin_fixture_placed(const QString& plugin_id,
                                   const QString& type_id);
    /// Offers the buses of the setup as what a monitor watches: the first row
    /// of a Monitor sheet gets one entry per bus, "Bus of a, b, c".  Choosing
    /// one makes the monitor from the first member of the bus (see
    /// `bus_watch`), so the request names that port.  Other tiles ignore it.
    void set_bus_choices(std::vector<bus_watch> buses);
    /// Chooses the entry of `bus` in slot `index`, when the sheet has one.
    void set_slot_bus(int index, vss::link_id bus);
    /// For the tests: what the kind chooser of a row offers, and the muted
    /// line naming the plugin (empty when there is none).
    QStringList slot_kind_entries(int index) const;
    QString plugin_note_text() const;
    /// What the sheet says when a path is chosen for a setting that the plugin
    /// is not allowed to use; empty when it says nothing.
    QString files_note_text() const;
    /// The form that asks the other settings of the plugin's fixture type
    /// (a file to play, a choice, a number), or null while the sheet adds
    /// nothing that has any. The port is the slot's, so it is not in it.
    support::BundleSettingsForm* plugin_settings_form() const noexcept
    {
        return extras_form_;
    }
    FormRow* com_number_row() const noexcept { return com_row_; }
    /// The COM number typed or chosen; 0 for Automatic or text that is not one.
    unsigned com_number() const;

    bundle_request request() const;
    int count() const;
    void set_count(int count);
    /// Sets slot `index` to an existing port, or back to a new one.
    void set_slot_kind(int index, slot_kind kind, const QString& existing = {});
    void set_slot_name(int index, const QString& name);
    int slot_rows() const;
    QString slot_row_label(int index) const;
    /// For the tests: the settings fields, whether they can be edited and the
    /// line that says where they come from (empty when it is hidden).
    bool settings_editable() const;
    QString settings_note() const;
    QComboBox* baud_combo() const noexcept { return baud_; }
    QComboBox* framing_combo() const noexcept { return framing_; }
    QPushButton* add_button() const noexcept { return add_; }
    /// Shows the reason the last Add failed, under the sheet.
    void show_error(const QString& text);
    QString error_text() const;
    /// What Add does: the attempt, or accept when there is none.
    void submit();

Q_SIGNALS:
    /// The user chose "Set up Virtual Serial Studio" under the reason. The
    /// sheet closes first, so the two dialogs do not stack.
    void driver_setup_requested();

protected:
    /// The rows are measured with the theme applied only once the sheet is
    /// shown, so the height is fitted to them then.
    void showEvent(QShowEvent* event) override;

private:
    struct row
    {
        QLabel* label = nullptr;
        QComboBox* kind = nullptr;
        QLineEdit* name = nullptr;
    };

    void rebuild_rows(int slots);
    void update_state();
    void sync_name_visibility(int index);
    void rename_default(int index);
    /// Puts the plugin and type ids of choice `which` into `slot`, when that
    /// choice is one the sheet was given.
    void apply_choice(bundle_slot& slot, int which) const;
    /// Which of `fixtures_` a slot that names a plugin type refers to.
    int choice_row(const bundle_slot& slot) const;
    /// The type among `fixtures_` that has settings to ask and that a row of
    /// this sheet names, or -1.
    int asked_choice() const;
    /// Draws the form for `asked_choice()`, again when it changed.
    void sync_extras();
    /// Every setting with no default that must be given has a value.
    bool extras_ready() const;
    /// Shows or hides the line about a plugin that may not use the path the
    /// person chose.
    void update_files_note();
    /// Sizes the sheet to its content: `adjustSize()`, then the height that
    /// the rows need at this width when the screen has room for it.
    void fit_to_content();
    /// The name of the port a row names when it is an existing port or a bus,
    /// and empty when it is a new one.  A bus is named by its first member.
    QString existing_name(const row& line) const;
    /// A monitor runs at the speed of the port it watches: with an existing
    /// port as the watched end, the fields show that port's settings and
    /// cannot be changed. Without one they are the user's to set.
    void update_source_settings();

    canvas_item item_;
    std::vector<port_view> ports_;
    /// The fixture types of plugins on offer, as `plugin_fixture_choices`
    /// made them.  Empty when the build cannot place one.
    std::vector<plugin_fixture_choice> fixtures_;
    /// The buses a monitor can watch, as `watchable_buses` made them.
    std::vector<bus_watch> buses_;
    /// The one type this sheet adds, when a plugin's tile opened it, or -1.
    int placed_ = -1;
    QLabel* heading_ = nullptr;
    QLabel* plugin_note_ = nullptr;
    QWidget* extras_host_ = nullptr;
    support::BundleSettingsForm* extras_form_ = nullptr;
    QLabel* files_note_ = nullptr;
    int extras_for_ = -1;
    QVector<row> rows_;
    QGridLayout* grid_ = nullptr;
    QWidget* rows_host_ = nullptr;
    QSpinBox* count_ = nullptr;
    QToolButton* more_ = nullptr;
    QWidget* settings_ = nullptr;
    QComboBox* baud_ = nullptr;
    QComboBox* com_ = nullptr;
    FormRow* com_row_ = nullptr;
    std::map<unsigned, com_use> com_uses_;
    QComboBox* framing_ = nullptr;
    QLabel* settings_note_ = nullptr;
    QString source_name_;
    NoteBanner* error_ = nullptr;
    attempt_function attempt_;
    std::function<bool()> setup_offered_;
    QPushButton* add_ = nullptr;
};

} // namespace vss::gui::topology
