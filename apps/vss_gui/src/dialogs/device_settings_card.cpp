//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "dialogs/device_settings_card.hpp"

#include "dialogs/common.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"
#include "widgets/controls.hpp"

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace vss::gui
{

DeviceSettingsCard::DeviceSettingsCard(QWidget* parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("deviceSettingsCard"));
    setProperty("card", true);
    polish(this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 12, 14, 12);
    layout->setSpacing(8);

    auto* summary_row = new QHBoxLayout();
    summary_row->setContentsMargins(0, 0, 0, 0);
    summary_row->setSpacing(10);
    auto* summary_column = new QVBoxLayout();
    summary_column->setContentsMargins(0, 0, 0, 0);
    summary_column->setSpacing(0);
    auto* title = new QLabel(tr("Device settings"), this);
    title->setFont(semibold(Theme::instance().font(text_style::body)));
    summary_ = new QLabel(this);
    summary_->setFont(Theme::instance().font(text_style::body));
    summary_->setProperty("muted", true);
    summary_->setWordWrap(true);
    summary_column->addWidget(title);
    summary_column->addWidget(summary_);
    summary_row->addLayout(summary_column, 1);
    change_ = make_dialog_action_button(tr("Change"), "quiet", this);
    change_->setProperty("size", QStringLiteral("small"));
    polish(change_);
    change_->setCheckable(true);
    change_->setAccessibleName(tr("Change device settings"));
    summary_row->addWidget(change_, 0, Qt::AlignVCenter);
    layout->addLayout(summary_row);

    panel_ = new QWidget(this);
    auto* grid = new QGridLayout(panel_);
    grid->setContentsMargins(0, 4, 0, 0);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(8);
    // Common baud rates are offered, but any rate in range can be typed.
    baud_ = new QComboBox(panel_);
    baud_->setEditable(true);
    baud_->addItems({QStringLiteral("9600"), QStringLiteral("19200"),
                     QStringLiteral("38400"), QStringLiteral("57600"),
                     QStringLiteral("115200"), QStringLiteral("230400"),
                     QStringLiteral("460800"), QStringLiteral("921600"),
                     QStringLiteral("1000000"), QStringLiteral("2000000"),
                     QStringLiteral("3000000"), QStringLiteral("4000000"),
                     QStringLiteral("12000000")});
    baud_->setValidator(new QIntValidator(50, 12000000, baud_));
    data_bits_ = new QComboBox(panel_);
    for (int bits = 5; bits <= 8; ++bits)
        data_bits_->addItem(QString::number(bits), bits);
    parity_ = new QComboBox(panel_);
    parity_->addItem(tr("None"), static_cast<int>(vss::parity_mode::none));
    parity_->addItem(tr("Odd"), static_cast<int>(vss::parity_mode::odd));
    parity_->addItem(tr("Even"), static_cast<int>(vss::parity_mode::even));
    parity_->addItem(tr("Mark"), static_cast<int>(vss::parity_mode::mark));
    parity_->addItem(tr("Space"), static_cast<int>(vss::parity_mode::space));
    stop_bits_ = new QComboBox(panel_);
    stop_bits_->addItem(QStringLiteral("1"),
                        static_cast<int>(vss::stop_bits_mode::one));
    stop_bits_->addItem(QStringLiteral("1.5"),
                        static_cast<int>(vss::stop_bits_mode::one_point_five));
    stop_bits_->addItem(QStringLiteral("2"),
                        static_cast<int>(vss::stop_bits_mode::two));
    flow_ = new QComboBox(panel_);
    flow_->addItem(tr("None"), static_cast<int>(vss::flow_control_mode::none));
    flow_->addItem(tr("Hardware (RTS and CTS)"),
                   static_cast<int>(vss::flow_control_mode::hardware));
    flow_->addItem(tr("Software (XON and XOFF)"),
                   static_cast<int>(vss::flow_control_mode::software));
    grid->addWidget(new FormRow(tr("Baud rate"), baud_, {}, panel_), 0, 0);
    grid->addWidget(new FormRow(tr("Data bits"), data_bits_, {}, panel_), 0, 1);
    grid->addWidget(new FormRow(tr("Parity"), parity_, {}, panel_), 1, 0);
    grid->addWidget(new FormRow(tr("Stop bits"), stop_bits_, {}, panel_), 1, 1);
    grid->addWidget(new FormRow(tr("Flow control"), flow_, {}, panel_), 2, 0, 1,
                    2);
    layout->addWidget(panel_);
    panel_->hide();

    set_settings(settings_);

    connect(change_, &QPushButton::toggled, this,
            [this](bool open) { panel_->setVisible(open); });
    connect(baud_, &QComboBox::currentTextChanged, this,
            [this](const QString&) { read_fields(); });
    for (QComboBox* combo : {data_bits_, parity_, stop_bits_, flow_})
        connect(combo, &QComboBox::currentIndexChanged, this,
                [this](int) { read_fields(); });
}

void DeviceSettingsCard::set_settings(const vss::serial_settings& settings)
{
    const QSignalBlocker baud_blocker(baud_);
    const QSignalBlocker data_blocker(data_bits_);
    const QSignalBlocker parity_blocker(parity_);
    const QSignalBlocker stop_blocker(stop_bits_);
    const QSignalBlocker flow_blocker(flow_);
    settings_ = settings;
    baud_->setCurrentText(QString::number(settings_.baud_rate));
    data_bits_->setCurrentIndex(
        data_bits_->findData(static_cast<int>(settings_.data_bits)));
    parity_->setCurrentIndex(
        parity_->findData(static_cast<int>(settings_.parity)));
    stop_bits_->setCurrentIndex(
        stop_bits_->findData(static_cast<int>(settings_.stop_bits)));
    flow_->setCurrentIndex(
        flow_->findData(static_cast<int>(settings_.flow_control)));
    show_summary();
}

QString DeviceSettingsCard::summary_text() const
{
    return summary_->text();
}

bool DeviceSettingsCard::fields_visible() const
{
    return !panel_->isHidden();
}

void DeviceSettingsCard::set_fields_visible(bool visible)
{
    change_->setChecked(visible);
}

void DeviceSettingsCard::read_fields()
{
    // A baud rate that does not parse keeps the previous value.
    bool ok = false;
    const unsigned baud = baud_->currentText().trimmed().toUInt(&ok);
    if (ok)
        settings_.baud_rate = baud;
    settings_.data_bits =
        static_cast<unsigned>(data_bits_->currentData().toInt());
    settings_.parity =
        static_cast<vss::parity_mode>(parity_->currentData().toInt());
    settings_.stop_bits =
        static_cast<vss::stop_bits_mode>(stop_bits_->currentData().toInt());
    settings_.flow_control =
        static_cast<vss::flow_control_mode>(flow_->currentData().toInt());
    show_summary();
    Q_EMIT settings_changed();
}

void DeviceSettingsCard::show_summary()
{
    summary_->setText(serial_settings_summary(settings_));
}

} // namespace vss::gui
