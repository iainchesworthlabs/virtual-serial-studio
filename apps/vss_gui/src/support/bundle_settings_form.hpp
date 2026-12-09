//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The settings of one support bundle section, drawn from what the plugin's
// manifest declares (docs/plugins.md, section 7.8): a check box, a spin box, a
// combo box or a line edit for each, labelled with the plugin's own words as
// plain text. The plugin draws nothing. The values leave as one JSON object,
// the `settings` of `bundle.prepare`.
//

#pragma once

#include "backend/plugin_view.hpp"

#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

namespace vss::gui::support
{

class BundleSettingsForm final : public QWidget
{
    Q_OBJECT

public:
    /// `places` are the names a port or link setting may take.
    BundleSettingsForm(const plugin_bundle_section_view& section,
                       const QStringList& places, QWidget* parent = nullptr);

    /// The values as one compact JSON object. A text, bytes or place setting
    /// that is empty is left out; the others always hold a value.
    QString settings_json() const;

    /// The controls, in the order the manifest declares them, for the keyboard
    /// order of the dialog.
    QVector<QWidget*> controls() const { return controls_; }

    /// Whether the section has any setting the form can draw.
    bool empty() const noexcept { return controls_.isEmpty(); }

Q_SIGNALS:
    /// A value changed. A burst of typing sends many; the dialog waits a
    /// moment before it asks the plugin again.
    void changed();

private:
    struct field
    {
        QString id;
        plugin_setting_type type = plugin_setting_type::text;
        QWidget* control = nullptr;
    };

    QVector<field> fields_;
    QVector<QWidget*> controls_;
};

} // namespace vss::gui::support
