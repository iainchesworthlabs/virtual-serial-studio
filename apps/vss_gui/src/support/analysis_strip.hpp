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

#include "backend/plugin_view.hpp"

#include <QString>
#include <QStringList>
#include <QWidget>

class QComboBox;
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

    /// The port or link that is shown, or empty when there is none.
    QString place() const;
    /// Shows another one. False when it is not in the setup.
    bool show_place(const QString& place);

    QComboBox* place_combo() const noexcept { return places_; }
    Switch* tool_switch() const noexcept { return switch_; }
    QPushButton* settings_button() const noexcept { return settings_; }
    QLabel* state_label() const noexcept { return state_; }

Q_SIGNALS:
    void place_changed(const QString& place);
    void settings_requested(const QString& type_id, const QString& place,
                            quint64 instance);

private:
    void draw(const plugin_snapshot& snapshot);

    PluginBackend& backend_;
    QString plugin_id_;
    QString type_id_;
    quint64 instance_ = 0;
    /// Which places the combo lists and which of them the tool is on for.
    QStringList listed_;
    QComboBox* places_ = nullptr;
    Switch* switch_ = nullptr;
    QPushButton* settings_ = nullptr;
    QLabel* state_ = nullptr;
};

} // namespace support
} // namespace vss::gui
