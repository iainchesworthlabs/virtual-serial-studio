//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_DIALOGS_DEVICE_SETTINGS_CARD_HPP
#define VSS_GUI_DIALOGS_DEVICE_SETTINGS_CARD_HPP

#include <vss/core/serial_settings.hpp>

#include <QFrame>

class QComboBox;
class QLabel;
class QPushButton;
class QWidget;

namespace vss::gui
{

/// "Device settings" with a summary of the baud rate and framing and a Change
/// button that shows the five fields.  A dialog that opens a real device puts
/// it under the device choice, so the device is opened at the speed it runs
/// at and not at the default.
class DeviceSettingsCard final : public QFrame
{
    Q_OBJECT

public:
    explicit DeviceSettingsCard(QWidget* parent = nullptr);

    vss::serial_settings settings() const noexcept { return settings_; }
    /// Shows `settings` in the fields and the summary.  Does not send
    /// #settings_changed.
    void set_settings(const vss::serial_settings& settings);

    QString summary_text() const;
    bool fields_visible() const;
    void set_fields_visible(bool visible);
    QPushButton* change_button() const noexcept { return change_; }

Q_SIGNALS:
    /// The user changed a field.
    void settings_changed();

private:
    void read_fields();
    void show_summary();

    vss::serial_settings settings_;
    QLabel* summary_ = nullptr;
    QPushButton* change_ = nullptr;
    QWidget* panel_ = nullptr;
    QComboBox* baud_ = nullptr;
    QComboBox* data_bits_ = nullptr;
    QComboBox* parity_ = nullptr;
    QComboBox* stop_bits_ = nullptr;
    QComboBox* flow_ = nullptr;
};

} // namespace vss::gui

#endif // VSS_GUI_DIALOGS_DEVICE_SETTINGS_CARD_HPP
