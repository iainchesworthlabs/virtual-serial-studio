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

#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include <functional>
#include <optional>
#include <vector>

class QPushButton;
class QVBoxLayout;

namespace vss::gui::support
{

/// How a setting that names several ports or links (`multiple` in the
/// manifest) travels as the text of an instance's settings: a JSON array of
/// the names, such as `["COM3","COM4"]`. A plain name that is not an array is
/// one place, even when it has a comma in it. The backend that makes the
/// instance reads it back the same way.
QString encode_places(const QStringList& names);
QStringList decode_places(const QString& text);

/// How a duration travels as the text of a setting: whole microseconds, such
/// as `1750us`. Reading takes every unit a manifest may use.
QString encode_duration(double milliseconds);
std::optional<double> decode_duration(const QString& text);

/// The settings of a point with `values` (what an instance runs with, as
/// `plugin_instance_view::values`) in the place of their defaults, so that a
/// form starts on them. A value that does not read as its type is left out.
std::vector<plugin_setting_view>
settings_with_values(std::vector<plugin_setting_view> settings,
                     const QMap<QString, QString>& values);

/// `values` without those that are the plugin's default, so that a setup
/// records only what the person chose.
QMap<QString, QString>
values_that_differ(const std::vector<plugin_setting_view>& settings,
                   QMap<QString, QString> values);

/// The settings of a point of a plugin, or of one bundle section, as a form.
class BundleSettingsForm final : public QWidget
{
    Q_OBJECT

public:
    /// `places` are the names a port or link setting may take.
    BundleSettingsForm(const plugin_bundle_section_view& section,
                       const QStringList& places, QWidget* parent = nullptr);

    /// Chooses a file or a folder for a `path` setting and returns its path;
    /// empty when the person chose none. The default opens the native dialog.
    using path_picker = std::function<QString(
        const QString& title, plugin_path_kind kind, plugin_path_access access,
        const QString& start)>;
    void set_path_picker(path_picker picker) { picker_ = std::move(picker); }
    /// The Browse button of a `path` setting, or null.
    QPushButton* browse_button(const QString& id) const;

    /// The values as one compact JSON object. A text, bytes, path or place
    /// setting that is empty is left out, and so is a `places` setting with
    /// none ticked; the others always hold a value. A `places` setting is an
    /// array.
    QString settings_json() const;

    /// The label of the first setting that must be given and is empty, or
    /// nothing when every such setting has a value.
    QString missing() const;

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
        QPushButton* browse = nullptr;
        /// The label when the setting must be given, or empty.
        QString required_label;
    };

    QString pick(const QString& title, plugin_path_kind kind,
                 plugin_path_access access, const QString& start) const;

    /// A list of check boxes, one for each place, for a `places` setting.
    QWidget* make_places_list(const plugin_setting_view& setting,
                              const QStringList& places);
    /// A line and a Browse button for a `path` setting. It adds its own row
    /// and help to `layout`, because the form reads the line, not the row.
    void add_path_setting(QVBoxLayout* layout,
                          const plugin_setting_view& setting,
                          const QString& name);

    path_picker picker_;
    QVector<field> fields_;
    QVector<QWidget*> controls_;
};

} // namespace vss::gui::support
