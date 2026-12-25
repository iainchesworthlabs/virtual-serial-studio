//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include "flows/flow_dialog.hpp"
#include "support/plugin_parts.hpp"

#include <QHash>
#include <QMap>
#include <QStringList>

#include <vector>

class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;

namespace vss::gui
{

class NoteBanner;

namespace support
{
class BundleSettingsForm;
}

/// What "Decode as..." starts from.
struct decode_question
{
    /// The port to read.
    QString place;
    /// How that port is set, such as `9600 8N1`, or empty.
    QString line;
    std::vector<support::decoder_choice> choices;
    /// The decoders used before (`support::decoder_key`), the last one first.
    QStringList used_before;
    /// The names that a setting for a port or a link may take.
    QStringList places;
    /// For "Change...": the decoder that reads the port now and the settings
    /// it has, which the window starts on. Empty for a new one.
    QString current;
    QMap<QString, QString> current_values;
    /// There is a tool that finds out what an unknown protocol is.
    bool can_work_out = false;
};

/// "Decode <port>": finds a protocol by its family or by its name, says what
/// it is for and takes its settings
/// (`docs/gui-design/docs/screens/11-decoding-and-triggers.md`, "Decode a port
/// or a link"). It only chooses; the window makes the instance. A decoder that
/// cannot be used now is listed disabled, with the reason in place of its
/// description.
class DecodeDialog final : public FlowDialog
{
    Q_OBJECT

public:
    explicit DecodeDialog(decode_question question, QWidget* parent = nullptr);

    QLineEdit* search_box() const noexcept { return search_; }
    /// The families, `All protocols` first. Hidden when there is one family.
    QListWidget* family_list() const noexcept { return families_; }
    /// The protocols of the family that fit the search, under headings.
    QListWidget* protocol_list() const noexcept { return protocols_; }
    support::BundleSettingsForm* settings_form() const noexcept
    {
        return form_;
    }
    QPushButton* start_button() const noexcept { return primary_button(); }

    /// Selects the decoder with this key when it is listed.
    bool select(const QString& key);

    /// "Work it out from the traffic", or null when nothing can.
    QPushButton* work_out_button() const noexcept { return work_out_; }
    /// That button closed the window: nothing was chosen.
    bool wants_work_out() const noexcept { return wants_work_out_; }

    /// The decoder chosen, or null while none can be used.
    const support::decoder_choice* chosen() const;
    /// The settings of the decoder chosen that are not the plugin's own
    /// defaults, as `PluginBackend::add_instance` takes them.
    QMap<QString, QString> values() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    /// The name of the family of the protocols of a plugin.
    QString family_name(const QString& plugin_name) const;
    void build_columns();
    void fill_families();
    void fill_protocols();
    void add_heading(const QString& text);
    void add_protocol(std::size_t index);
    void show_details();
    void update_start();
    /// Keeps what was typed for the decoder on show, for when it is chosen
    /// again.
    void keep_draft();
    int listed_choice(const QListWidgetItem* item) const;

    decode_question question_;
    QLineEdit* search_ = nullptr;
    QFrame* family_side_ = nullptr;
    bool many_families_ = false;
    QListWidget* families_ = nullptr;
    QListWidget* protocols_ = nullptr;
    QLabel* none_ = nullptr;
    QPushButton* work_out_ = nullptr;
    bool wants_work_out_ = false;
    QWidget* details_ = nullptr;
    QLabel* name_ = nullptr;
    QLabel* description_ = nullptr;
    NoteBanner* note_ = nullptr;
    QLabel* settings_title_ = nullptr;
    QLabel* hint_ = nullptr;
    support::BundleSettingsForm* form_ = nullptr;
    QString shown_key_;
    QHash<QString, QMap<QString, QString>> drafts_;
};

/// The settings of a decoder that reads a port already. It only asks; the
/// window starts the decoder again with the new ones.
class DecoderSettingsDialog final : public FlowDialog
{
    Q_OBJECT

public:
    DecoderSettingsDialog(const QString& name, const QString& place,
                          std::vector<plugin_setting_view> settings,
                          const QMap<QString, QString>& current,
                          const QStringList& places, QWidget* parent = nullptr);

    support::BundleSettingsForm* settings_form() const noexcept
    {
        return form_;
    }
    QPushButton* save_button() const noexcept { return primary_button(); }
    /// The settings that are not the plugin's own defaults.
    QMap<QString, QString> values() const;

private:
    std::vector<plugin_setting_view> settings_;
    support::BundleSettingsForm* form_ = nullptr;
};

} // namespace vss::gui
