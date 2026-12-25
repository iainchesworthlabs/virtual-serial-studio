//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The first line of the panel of a tool that looks at a whole port or link,
// such as Bus health: which one, and whether the tool is on for it. Studio
// draws it, so that every such tool is switched the same way.
//

#pragma once

#include "support/plugin_parts.hpp"

#include "backend/plugin_view.hpp"

#include <QString>
#include <QStringList>
#include <QWidget>

#include <vector>

class QComboBox;
class QHBoxLayout;
class QLabel;
class QPushButton;

namespace vss::gui
{

class PluginBackend;
class Switch;

namespace support
{

class AnalysisStrip final : public QWidget
{
    Q_OBJECT

public:
    AnalysisStrip(PluginBackend& backend, QString plugin_id,
                  QWidget* parent = nullptr);

    /// Draws the state of the tool. `places` are the names of the ports and
    /// links. The place that is shown stays while it is there; the first one
    /// is one that the tool is on for, or else one that is decoded.
    void update_from(const plugin_snapshot& snapshot,
                     const QStringList& places);

    /// Puts the actions of the panel at the end of the row, in place of those
    /// that were there. It takes the widget.
    void set_actions(QWidget* actions);

    /// The port or link that is shown, or empty when there is none.
    QString place() const;
    /// Shows another one. False when it is not in the setup.
    bool show_place(const QString& place);

    QComboBox* place_combo() const noexcept { return places_; }
    Switch* tool_switch() const noexcept { return switch_; }
    /// The name of the tool, as the label of the switch says it.
    QString tool_name() const;

    QPushButton* settings_button() const noexcept { return settings_; }
    QLabel* state_label() const noexcept { return state_; }
    /// The control of a setting that the row shows, or null.
    QWidget* setting_control(const QString& id) const;

Q_SIGNALS:
    void place_changed(const QString& place);
    void settings_requested(const QString& type_id, const QString& place,
                            quint64 instance);

private:
    /// A setting with a control in the row.
    struct field
    {
        QString id;
        QWidget* control = nullptr;
    };

    void draw(const plugin_snapshot& snapshot);
    /// Shows the first settings of the tool, as they are set for the place.
    void draw_settings(const std::vector<plugin_setting_view>& settings);
    /// Starts the tool again with another value for one setting.
    void change_setting(const QString& id, const QString& value);
    /// A field of the row: its caption over `control`.
    QWidget* add_field(const QString& caption, QWidget* control);

    PluginBackend& backend_;
    QString plugin_id_;
    QString type_id_;
    quint64 instance_ = 0;
    decoder_choice choice_;
    QMap<QString, QString> values_;
    std::vector<field> fields_;
    /// The widgets of the fields of settings, and which settings they are for.
    std::vector<QWidget*> field_boxes_;
    QStringList field_ids_;
    /// Which places the combo lists and which of them the tool is on for.
    QStringList listed_;
    QComboBox* places_ = nullptr;
    Switch* switch_ = nullptr;
    QLabel* switch_word_ = nullptr;
    QPushButton* settings_ = nullptr;
    QLabel* state_ = nullptr;
    QWidget* row_ = nullptr;
    QWidget* switch_box_ = nullptr;
    QWidget* settings_box_ = nullptr;
    QHBoxLayout* line_ = nullptr;
    QWidget* actions_ = nullptr;
};

} // namespace support
} // namespace vss::gui
