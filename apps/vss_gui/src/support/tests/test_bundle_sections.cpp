//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The sections a plugin adds to a support bundle
// (docs/gui-design/docs/screens/09-licence-and-support.md, "Bundle format",
// and docs/plugins.md, section 19.5): the builder's manifest entry and
// folder, and the dialog's rows, which ask a running plugin through the fake
// plugin backend. The dialog never blocks and never reaches a plugin itself,
// so every answer here is delivered by the fake, as the service would.
//

#include "qt_wait.hpp"
#include "test_framework.hpp"
#include "zip_reader.hpp"

#include "backend/canvas_edit.hpp"
#include "backend/fake_studio_backend.hpp"
#include "support/bundle.hpp"
#include "support/bundle_settings_form.hpp"
#include "support/event_log.hpp"
#include "support/support_bundle_dialog.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>

using namespace vss::gui;
namespace zip = vss::gui::test_zip;
using vss::gui::support::SupportBundleDialog;

namespace
{

constexpr QLatin1StringView kDiagnostics("com.virtualserialstudio."
                                         "diagnostics");
constexpr QLatin1StringView kProtocol("com.virtualserialstudio.protocol");

plugin_setting_view text_setting(const QString& id, const QString& label,
                                 int max_length = 0)
{
    plugin_setting_view setting;
    setting.id = id;
    setting.label = label;
    setting.type = plugin_setting_type::text;
    setting.max_length = max_length;
    return setting;
}

plugin_bundle_section_view section_of(const QString& id, const QString& title,
                                      bool sensitive,
                                      std::vector<plugin_setting_view> settings)
{
    plugin_bundle_section_view section;
    section.id = id;
    section.title = title;
    section.sensitive = sensitive;
    section.settings = std::move(settings);
    return section;
}

/// A plugin that is on and holds `bundle.section`, with the two sections of
/// the Diagnostics plugin.
plugin_view diagnostics_plugin()
{
    plugin_view view;
    view.id = kDiagnostics;
    view.name = QStringLiteral("Diagnostics and replay");
    view.state = plugin_state::available;
    view.bundle_granted = true;
    view.bundle_sections.push_back(section_of(
        QStringLiteral("traffic"), QStringLiteral("Recorded traffic"), true,
        {text_setting(QStringLiteral("ranges"),
                      QStringLiteral("Time ranges to blank"), 1024)}));
    view.bundle_sections.push_back(section_of(
        QStringLiteral("notes"), QStringLiteral("Your notes"), false,
        {text_setting(QStringLiteral("text"), QStringLiteral("Notes"), 4096)}));
    return view;
}

plugin_view protocol_plugin()
{
    plugin_view view;
    view.id = kProtocol;
    view.name = QStringLiteral("Protocol decoding and triggers");
    view.state = plugin_state::available;
    view.bundle_granted = true;
    plugin_setting_view count;
    count.id = QStringLiteral("max_triggers");
    count.label = QStringLiteral("Most triggers to include");
    count.type = plugin_setting_type::integer;
    count.default_number = 1000;
    count.has_minimum = true;
    count.minimum = 1;
    count.has_maximum = true;
    count.maximum = 10000;
    plugin_setting_view values;
    values.id = QStringLiteral("include_values");
    values.label = QStringLiteral("Include the values that were expected");
    values.type = plugin_setting_type::boolean;
    values.default_bool = true;
    view.bundle_sections.push_back(
        section_of(QStringLiteral("triggers"),
                   QStringLiteral("Decoded triggers"), true, {count, values}));
    return view;
}

/// A dialog's world: the fake backends with plugins in them.
struct rig
{
    FakeStudioBackend backend;
    support::EventLog log;

    explicit rig(std::vector<plugin_view> plugins)
    {
        capabilities caps = backend.caps();
        caps.plugins = true;
        backend.set_capabilities(caps);
        backend.fake_plugins().set_plugins(std::move(plugins));
        backend.fake_plugins().flush();
    }

    FakePluginBackend& plugins() { return backend.fake_plugins(); }
};

std::vector<plugin_bundle_file> one_file(const QString& name,
                                         const QByteArray& data)
{
    std::vector<plugin_bundle_file> files;
    files.push_back({name, data});
    return files;
}

const support::bundle_file* file_in(const SupportBundleDialog& dialog,
                                    const QString& name)
{
    for (const support::bundle_file& file : dialog.files())
    {
        if (file.name == name)
            return &file;
    }
    return nullptr;
}

QJsonObject manifest_of(const SupportBundleDialog& dialog)
{
    return QJsonDocument::fromJson(dialog.files().first().data).object();
}

QJsonObject manifest_entry(const QJsonObject& manifest, const QString& id)
{
    for (const QJsonValue value :
         manifest.value(QLatin1String("sections")).toArray())
    {
        if (value.toObject().value(QLatin1String("id")).toString() == id)
            return value.toObject();
    }
    return {};
}

bool has_label(QWidget& parent, const QString& text)
{
    for (QLabel* label : parent.findChildren<QLabel*>())
    {
        if (label->text() == text)
            return true;
    }
    return false;
}

void deliver(rig& world)
{
    world.plugins().flush();
}

} // namespace

// -- the builder -------------------------------------------------------------

TEST_CASE("bundle sections: a plugin's section has a folder and a manifest "
          "entry")
{
    FakeStudioBackend backend;
    support::EventLog log;
    support::bundle_selection none;
    none.environment = false;
    none.driver = false;
    none.setup = false;
    none.event_log = false;
    none.counters = false;
    none.serial_ports = false;
    none.licence = false;

    // Bytes that Studio's own cleaning would change: an address, a word that
    // looks like a secret, a line that holds the computer name.
    const QByteArray traffic("password=hunter2\r\nnot text: \x00\xff\x80\n",
                             32);
    support::added_section added;
    added.plugin_id = kDiagnostics;
    added.id = QStringLiteral("traffic");
    added.title = QStringLiteral("Recorded traffic");
    added.sensitive = true;
    added.files.push_back({QStringLiteral("capture.csv"), traffic});
    added.files.push_back({QStringLiteral("index.json"), QByteArray("{}")});

    support::bundle_identity who;
    who.computer_name = QStringLiteral("MARKERHOST");
    who.user_name = QStringLiteral("markeruser");
    const auto contents = support::build_bundle(
        backend, log, none, who, QDateTime::currentDateTimeUtc(), {added});

    // The manifest comes first and the files follow it, under the folder.
    const QVector<support::bundle_file> files = contents.files();
    REQUIRE_EQ(files.size(), 3);
    REQUIRE_EQ(files.at(0).name, QStringLiteral("manifest.json"));
    REQUIRE_EQ(files.at(1).name, QStringLiteral("traffic/capture.csv"));
    REQUIRE_EQ(files.at(2).name, QStringLiteral("traffic/index.json"));
    // The plugin's bytes are not Studio's to change.
    REQUIRE_EQ(files.at(1).data, traffic);

    const QJsonObject manifest =
        QJsonDocument::fromJson(files.at(0).data).object();
    const QJsonObject entry =
        manifest_entry(manifest, QStringLiteral("traffic"));
    REQUIRE_EQ(entry.value(QLatin1String("title")).toString(),
               QStringLiteral("Recorded traffic"));
    REQUIRE(entry.value(QLatin1String("sensitive")).toBool());
    REQUIRE_EQ(entry.value(QLatin1String("added_by")).toString(), kDiagnostics);
    QStringList listed;
    for (const QJsonValue name : entry.value(QLatin1String("files")).toArray())
        listed << name.toString();
    REQUIRE_EQ(listed, (QStringList{QStringLiteral("traffic/capture.csv"),
                                    QStringLiteral("traffic/index.json")}));

    // Without a section from a plugin, Studio never writes the folder.
    const auto plain = support::build_bundle(backend, log, none, who,
                                             QDateTime::currentDateTimeUtc());
    for (const support::bundle_file& file : plain.files())
        REQUIRE(!file.name.startsWith(QStringLiteral("traffic/")));
    REQUIRE(
        manifest_entry(QJsonDocument::fromJson(plain.manifest.data).object(),
                       QStringLiteral("traffic"))
            .isEmpty());
}

TEST_CASE("bundle sections: a section that could escape its folder, or take "
          "Studio's place, is left out")
{
    FakeStudioBackend backend;
    support::EventLog log;
    support::bundle_selection only_environment;
    only_environment.driver = false;
    only_environment.setup = false;
    only_environment.event_log = false;
    only_environment.counters = false;
    only_environment.serial_ports = false;
    only_environment.licence = false;

    const auto make = [](const QString& id, const QString& name)
    {
        support::added_section added;
        added.plugin_id = kDiagnostics;
        added.id = id;
        added.title = QStringLiteral("T");
        added.files.push_back({name, QByteArray("x")});
        return added;
    };
    const QVector<support::added_section> added{
        make(QStringLiteral("environment"), QStringLiteral("a.txt")),
        make(QStringLiteral("notes"), QStringLiteral("../a.txt")),
        make(QStringLiteral("notes"), QStringLiteral("/a.txt")),
        make(QStringLiteral("notes"), QStringLiteral("a\\b.txt")),
        make(QStringLiteral("a/b"), QStringLiteral("a.txt")),
        make(QStringLiteral(".."), QStringLiteral("a.txt")),
        make(QStringLiteral("notes"), QStringLiteral("ok.txt")),
        // A second section with an id that is taken.
        make(QStringLiteral("notes"), QStringLiteral("second.txt"))};
    const auto contents = support::build_bundle(
        backend, log, only_environment, support::current_bundle_identity(),
        QDateTime::currentDateTimeUtc(), added);
    QStringList names;
    for (const support::bundle_file& file : contents.files())
        names << file.name;
    REQUIRE(names.contains(QStringLiteral("notes/ok.txt")));
    REQUIRE(!names.contains(QStringLiteral("notes/second.txt")));
    REQUIRE(!names.contains(QStringLiteral("environment/a.txt")));
    REQUIRE_EQ(names.size(), 3);
}

// -- the rows ---------------------------------------------------------------

TEST_CASE("bundle sections: a row for each section of a running plugin that "
          "was granted bundle.section")
{
    plugin_view off = protocol_plugin();
    off.id = QStringLiteral("com.example.off");
    off.state = plugin_state::off;
    plugin_view failed = protocol_plugin();
    failed.id = QStringLiteral("com.example.failed");
    failed.state = plugin_state::stopped;
    plugin_view refused = protocol_plugin();
    refused.id = QStringLiteral("com.example.refused");
    refused.bundle_granted = false;
    plugin_view none;
    none.id = QStringLiteral("com.example.none");
    none.state = plugin_state::available;
    none.bundle_granted = true;

    rig world(
        {diagnostics_plugin(), off, failed, refused, none, protocol_plugin()});
    SupportBundleDialog dialog(world.backend, world.log);
    // Studio's rows are as they were; the plugins' rows come after them.
    REQUIRE_EQ(dialog.checks().size(), 7);
    REQUIRE_EQ(dialog.plugin_checks().size(), 3);
    REQUIRE(dialog.plugin_check(kDiagnostics, QStringLiteral("traffic")) !=
            nullptr);
    REQUIRE(dialog.plugin_check(kDiagnostics, QStringLiteral("notes")) !=
            nullptr);
    REQUIRE(dialog.plugin_check(kProtocol, QStringLiteral("triggers")) !=
            nullptr);
    REQUIRE(dialog.plugin_check(QStringLiteral("com.example.off"),
                                QStringLiteral("triggers")) == nullptr);
    REQUIRE(dialog.plugin_check(QStringLiteral("com.example.failed"),
                                QStringLiteral("triggers")) == nullptr);
    REQUIRE(dialog.plugin_check(QStringLiteral("com.example.refused"),
                                QStringLiteral("triggers")) == nullptr);

    // Every row is off, and nothing was asked of any plugin.
    for (const QCheckBox* check : dialog.plugin_checks())
        REQUIRE(!check->isChecked());
    REQUIRE(world.plugins().bundle_requests().empty());
    REQUIRE_EQ(dialog.files().size(), 7);
}

TEST_CASE("bundle sections: without a plugin the dialog is as it was")
{
    FakeStudioBackend backend;
    support::EventLog log;
    SupportBundleDialog without(backend, log);
    REQUIRE(without.plugin_checks().isEmpty());

    // A plugin host with plugins that add nothing changes nothing either.
    plugin_view quiet;
    quiet.id = QStringLiteral("com.example.quiet");
    quiet.state = plugin_state::available;
    quiet.bundle_granted = true;
    rig world({quiet});
    SupportBundleDialog dialog(world.backend, world.log);
    REQUIRE(dialog.plugin_checks().isEmpty());
    REQUIRE_EQ(dialog.checks().size(), without.checks().size());
    REQUIRE_EQ(dialog.files().size(), without.files().size());
}

TEST_CASE("bundle sections: the row names the plugin as plain text, amber when "
          "sensitive, and is off")
{
    plugin_view hostile = diagnostics_plugin();
    hostile.name = QStringLiteral("Evil") + QChar(0x202e) +
                   QStringLiteral(" <b>name</b>") + QChar(0x01) +
                   QStringLiteral(" plugin");
    rig world({hostile});
    SupportBundleDialog dialog(world.backend, world.log);

    QCheckBox* traffic =
        dialog.plugin_check(kDiagnostics, QStringLiteral("traffic"));
    QCheckBox* notes =
        dialog.plugin_check(kDiagnostics, QStringLiteral("notes"));
    REQUIRE(traffic != nullptr);
    REQUIRE(notes != nullptr);
    REQUIRE(!traffic->isChecked());
    REQUIRE(!notes->isChecked());

    // The words of the spec, with the name as text: no direction override, no
    // control character, no markup read.
    const QString added_by = traffic->accessibleDescription();
    REQUIRE(added_by.startsWith(QStringLiteral("Added by ")));
    REQUIRE(!added_by.contains(QChar(0x202e)));
    REQUIRE(!added_by.contains(QChar(0x01)));
    REQUIRE(added_by.contains(QStringLiteral("<b>name</b>")));
    REQUIRE(has_label(*traffic->parentWidget(), added_by));
    for (QLabel* label : traffic->parentWidget()->findChildren<QLabel*>())
        REQUIRE(label->textFormat() != Qt::RichText);

    // A sensitive section is an amber row that says "Off by default"; the
    // other is an ordinary row.
    REQUIRE_EQ(traffic->parentWidget()->property("note").toString(),
               QStringLiteral("warn"));
    REQUIRE(
        has_label(*traffic->parentWidget(), QStringLiteral("Off by default")));
    REQUIRE(notes->parentWidget()->property("note").toString().isEmpty());
    REQUIRE(
        !has_label(*notes->parentWidget(), QStringLiteral("Off by default")));

    // The title and the folder.
    REQUIRE_EQ(traffic->accessibleName(), QStringLiteral("Recorded traffic"));
    REQUIRE(has_label(*traffic->parentWidget(), QStringLiteral("traffic/")));
}

TEST_CASE("bundle sections: ticking a row asks the plugin, shows progress and "
          "cancel, and keeps Save off until the answer")
{
    rig world({diagnostics_plugin()});
    SupportBundleDialog dialog(world.backend, world.log);
    QCheckBox* notes =
        dialog.plugin_check(kDiagnostics, QStringLiteral("notes"));
    REQUIRE(dialog.save_button()->isEnabled());

    notes->setChecked(true);
    // One request, for that section, with the settings as one JSON object. The
    // dialog did not wait for it.
    REQUIRE_EQ(world.plugins().bundle_requests().size(), std::size_t{1});
    const fake_bundle_request asked = world.plugins().bundle_requests().front();
    REQUIRE_EQ(asked.plugin_id, kDiagnostics);
    REQUIRE_EQ(asked.section, QStringLiteral("notes"));
    REQUIRE(QJsonDocument::fromJson(asked.settings.toUtf8()).isObject());

    // The row waits: a line, a Cancel button and no Save.
    REQUIRE(dialog.preparing());
    REQUIRE_EQ(dialog.plugin_status(kDiagnostics, QStringLiteral("notes")),
               QStringLiteral("Waiting for the plugin."));
    QPushButton* cancel =
        dialog.plugin_cancel(kDiagnostics, QStringLiteral("notes"));
    REQUIRE(cancel != nullptr);
    REQUIRE(cancel->isVisibleTo(&dialog));
    REQUIRE_EQ(cancel->text(), QStringLiteral("Cancel"));
    REQUIRE(!cancel->accessibleName().isEmpty());
    REQUIRE(!dialog.save_button()->isEnabled());
    // Nothing of the section is in the bundle yet.
    REQUIRE(file_in(dialog, QStringLiteral("notes/notes.txt")) == nullptr);

    // How far the plugin is.
    world.plugins().report_bundle_progress(asked.number, 3, 10);
    deliver(world);
    REQUIRE_EQ(dialog.plugin_status(kDiagnostics, QStringLiteral("notes")),
               QStringLiteral("3 of 10"));
    // Only the latest of a burst is shown.
    world.plugins().report_bundle_progress(asked.number, 4, 10);
    world.plugins().report_bundle_progress(asked.number, 9, 10);
    deliver(world);
    REQUIRE_EQ(dialog.plugin_status(kDiagnostics, QStringLiteral("notes")),
               QStringLiteral("9 of 10"));

    // The answer: the files are in the list, the count and the manifest.
    world.plugins().finish_bundle(
        asked.number, one_file(QStringLiteral("notes.txt"),
                               QByteArray("The port drops bytes.\n")));
    deliver(world);
    REQUIRE(!dialog.preparing());
    REQUIRE(dialog.save_button()->isEnabled());
    REQUIRE(
        dialog.plugin_status(kDiagnostics, QStringLiteral("notes")).isEmpty());
    REQUIRE(!cancel->isVisibleTo(&dialog));
    REQUIRE(file_in(dialog, QStringLiteral("notes/notes.txt")) != nullptr);
    REQUIRE_EQ(dialog.file_count_label()->text(), QStringLiteral("8 files"));
    const QJsonObject entry =
        manifest_entry(manifest_of(dialog), QStringLiteral("notes"));
    REQUIRE_EQ(entry.value(QLatin1String("added_by")).toString(), kDiagnostics);
    REQUIRE(!entry.value(QLatin1String("sensitive")).toBool());
    REQUIRE_EQ(entry.value(QLatin1String("title")).toString(),
               QStringLiteral("Your notes"));

    // Unticking takes it out at once.
    notes->setChecked(false);
    REQUIRE(file_in(dialog, QStringLiteral("notes/notes.txt")) == nullptr);
    REQUIRE_EQ(dialog.file_count_label()->text(), QStringLiteral("7 files"));
}

TEST_CASE("bundle sections: Cancel unticks the row and cancels the request")
{
    rig world({diagnostics_plugin()});
    SupportBundleDialog dialog(world.backend, world.log);
    QCheckBox* traffic =
        dialog.plugin_check(kDiagnostics, QStringLiteral("traffic"));
    traffic->setChecked(true);
    const quint64 number = world.plugins().bundle_requests().front().number;
    REQUIRE(!dialog.save_button()->isEnabled());

    dialog.plugin_cancel(kDiagnostics, QStringLiteral("traffic"))->click();
    REQUIRE(!traffic->isChecked());
    REQUIRE_EQ(world.plugins().bundle_cancels(),
               (std::vector<quint64>{number}));
    REQUIRE(dialog.save_button()->isEnabled());
    REQUIRE(!dialog.preparing());
    REQUIRE(dialog.plugin_status(kDiagnostics, QStringLiteral("traffic"))
                .isEmpty());

    // The host answers a cancelled request; the row has no use for it.
    deliver(world);
    REQUIRE(!traffic->isChecked());
    REQUIRE(dialog.plugin_status(kDiagnostics, QStringLiteral("traffic"))
                .isEmpty());
    REQUIRE_EQ(dialog.files().size(), 7);

    // An answer that arrives late for a request nobody waits for changes
    // nothing: it cannot tick a row or add a file.
    world.plugins().finish_bundle(number, one_file(QStringLiteral("a"), "b"));
    deliver(world);
    REQUIRE_EQ(dialog.files().size(), 7);
}

TEST_CASE("bundle sections: a section that fails says why on its row, is not "
          "ticked, and leaves the bundle alone")
{
    rig world({diagnostics_plugin()});
    SupportBundleDialog dialog(world.backend, world.log);
    QCheckBox* notes =
        dialog.plugin_check(kDiagnostics, QStringLiteral("notes"));
    QCheckBox* traffic =
        dialog.plugin_check(kDiagnostics, QStringLiteral("traffic"));
    // A copy: the list the dialog holds changes as sections arrive.
    const QVector<support::bundle_file> before(dialog.files().cbegin(),
                                               dialog.files().cend());

    notes->setChecked(true);
    traffic->setChecked(true);
    const auto& asked = world.plugins().bundle_requests();
    REQUIRE_EQ(asked.size(), std::size_t{2});
    // One plugin does not answer in time; the other does.
    world.plugins().fail_bundle(asked[0].number,
                                plugin_bundle_problem::no_answer);
    world.plugins().finish_bundle(
        asked[1].number, one_file(QStringLiteral("capture.csv"), "1,2"));
    deliver(world);

    REQUIRE(!notes->isChecked());
    REQUIRE_EQ(dialog.plugin_status(kDiagnostics, QStringLiteral("notes")),
               QStringLiteral("Not added. The plugin did not answer in time."));
    REQUIRE(traffic->isChecked());
    REQUIRE(!dialog.preparing());
    REQUIRE(dialog.save_button()->isEnabled());
    // The rest of the bundle is what it was, plus the section that came.
    QStringList names;
    for (const support::bundle_file& file : dialog.files())
        names << file.name;
    REQUIRE(names.contains(QStringLiteral("traffic/capture.csv")));
    REQUIRE(!names.contains(QStringLiteral("notes/notes.txt")));
    REQUIRE_EQ(dialog.files().size(), before.size() + 1);
    for (int index = 0; index < before.size(); ++index)
        REQUIRE_EQ(dialog.files().at(index).name, before.at(index).name);

    // Each problem has a sentence of Studio's own, and no word of the plugin.
    const std::vector<std::pair<plugin_bundle_problem, QString>> sentences{
        {plugin_bundle_problem::plugin_stopped,
         QStringLiteral("The plugin is not running.")},
        {plugin_bundle_problem::not_allowed,
         QStringLiteral("The plugin may not add this section.")},
        {plugin_bundle_problem::files_not_accepted,
         QStringLiteral("The files of this section did not pass Studio's "
                        "check.")},
        {plugin_bundle_problem::files_unreadable,
         QStringLiteral("Studio could not read the files of this section.")},
        {plugin_bundle_problem::not_prepared,
         QStringLiteral("The plugin could not prepare this section.")}};
    for (const auto& [problem, sentence] : sentences)
    {
        notes->setChecked(true);
        REQUIRE(dialog.plugin_status(kDiagnostics, QStringLiteral("notes")) ==
                QStringLiteral("Waiting for the plugin."));
        world.plugins().fail_bundle(
            world.plugins().bundle_requests().back().number, problem);
        deliver(world);
        // A section with settings that the plugin could not prepare stays
        // ticked, so the person can change the settings (the next test case).
        if (problem == plugin_bundle_problem::not_prepared)
        {
            REQUIRE_EQ(
                dialog.plugin_status(kDiagnostics, QStringLiteral("notes")),
                QStringLiteral("Not added. ") + sentence);
            REQUIRE(notes->isChecked());
            notes->setChecked(false);
            continue;
        }
        REQUIRE_EQ(dialog.plugin_status(kDiagnostics, QStringLiteral("notes")),
                   QStringLiteral("Not added. ") + sentence);
        REQUIRE(!notes->isChecked());
    }
    // Ticking again clears the line.
    notes->setChecked(true);
    REQUIRE_EQ(dialog.plugin_status(kDiagnostics, QStringLiteral("notes")),
               QStringLiteral("Waiting for the plugin."));
}

TEST_CASE("bundle sections: a section with settings that the plugin could not "
          "prepare stays ticked with its settings open, and a change asks "
          "again")
{
    // Diagnostics and replay refuses to prepare Your notes while the notes
    // are empty. The Notes field has to stay, or no note can ever be added.
    rig world({diagnostics_plugin()});
    SupportBundleDialog dialog(world.backend, world.log);
    QCheckBox* notes =
        dialog.plugin_check(kDiagnostics, QStringLiteral("notes"));
    notes->setChecked(true);
    REQUIRE_EQ(world.plugins().bundle_requests().size(), std::size_t{1});
    world.plugins().fail_bundle(
        world.plugins().bundle_requests().front().number,
        plugin_bundle_problem::not_prepared);
    deliver(world);

    REQUIRE(notes->isChecked());
    REQUIRE_EQ(dialog.plugin_status(kDiagnostics, QStringLiteral("notes")),
               QStringLiteral("Not added. The plugin could not prepare this "
                              "section."));
    REQUIRE(file_in(dialog, QStringLiteral("notes/notes.txt")) == nullptr);
    REQUIRE(!dialog.preparing());
    REQUIRE(dialog.save_button()->isEnabled());

    support::BundleSettingsForm* form =
        dialog.plugin_form(kDiagnostics, QStringLiteral("notes"));
    REQUIRE(form != nullptr);
    REQUIRE(form->isVisibleTo(&dialog));
    auto* edit = qobject_cast<QLineEdit*>(form->controls().first());
    REQUIRE(edit != nullptr);
    edit->setText(QStringLiteral("Meter reply had a wrong CRC."));

    REQUIRE(vss_test::wait_until(
        [&world] { return world.plugins().bundle_requests().size() == 2; }));
    const fake_bundle_request second = world.plugins().bundle_requests().back();
    const QJsonObject settings =
        QJsonDocument::fromJson(second.settings.toUtf8()).object();
    REQUIRE_EQ(settings.value(QLatin1String("text")).toString(),
               QStringLiteral("Meter reply had a wrong CRC."));
    world.plugins().finish_bundle(
        second.number,
        one_file(QStringLiteral("notes.txt"), "Meter reply had a wrong CRC."));
    deliver(world);
    REQUIRE(notes->isChecked());
    REQUIRE(file_in(dialog, QStringLiteral("notes/notes.txt")) != nullptr);
    REQUIRE(
        dialog.plugin_status(kDiagnostics, QStringLiteral("notes")).isEmpty());
}

TEST_CASE("bundle sections: changing a setting drops the old files and asks "
          "again once the typing stops")
{
    rig world({diagnostics_plugin()});
    SupportBundleDialog dialog(world.backend, world.log);
    QCheckBox* notes =
        dialog.plugin_check(kDiagnostics, QStringLiteral("notes"));
    notes->setChecked(true);
    world.plugins().finish_bundle(
        world.plugins().bundle_requests().front().number,
        one_file(QStringLiteral("notes.txt"), "first"));
    deliver(world);
    REQUIRE(file_in(dialog, QStringLiteral("notes/notes.txt")) != nullptr);

    support::BundleSettingsForm* form =
        dialog.plugin_form(kDiagnostics, QStringLiteral("notes"));
    REQUIRE(form != nullptr);
    REQUIRE(form->isVisibleTo(&dialog));
    auto* edit = qobject_cast<QLineEdit*>(form->controls().first());
    REQUIRE(edit != nullptr);
    REQUIRE_EQ(edit->accessibleName(), QStringLiteral("Notes"));
    edit->setText(QStringLiteral("two ports"));
    edit->setText(QStringLiteral("two ports, one cable"));

    // At once: what was prepared is for the old settings.
    REQUIRE(file_in(dialog, QStringLiteral("notes/notes.txt")) == nullptr);
    REQUIRE(!dialog.save_button()->isEnabled());
    REQUIRE_EQ(world.plugins().bundle_requests().size(), std::size_t{1});

    // Then once, with the settings as they are.
    REQUIRE(vss_test::wait_until(
        [&world] { return world.plugins().bundle_requests().size() == 2; }));
    vss_test::spin(600);
    REQUIRE_EQ(world.plugins().bundle_requests().size(), std::size_t{2});
    const fake_bundle_request second = world.plugins().bundle_requests().back();
    const QJsonObject settings =
        QJsonDocument::fromJson(second.settings.toUtf8()).object();
    REQUIRE_EQ(settings.value(QLatin1String("text")).toString(),
               QStringLiteral("two ports, one cable"));

    world.plugins().finish_bundle(
        second.number, one_file(QStringLiteral("notes.txt"), "second"));
    deliver(world);
    REQUIRE(dialog.save_button()->isEnabled());
    REQUIRE_EQ(file_in(dialog, QStringLiteral("notes/notes.txt"))->data,
               QByteArray("second"));
}

TEST_CASE("bundle sections: the settings are drawn from the manifest and sent "
          "as one object")
{
    rig world({protocol_plugin()});
    SupportBundleDialog dialog(world.backend, world.log);
    QCheckBox* triggers =
        dialog.plugin_check(kProtocol, QStringLiteral("triggers"));
    triggers->setChecked(true);
    const QJsonObject settings =
        QJsonDocument::fromJson(
            world.plugins().bundle_requests().front().settings.toUtf8())
            .object();
    REQUIRE_EQ(settings.value(QLatin1String("max_triggers")).toInt(), 1000);
    REQUIRE(settings.value(QLatin1String("include_values")).toBool());
    REQUIRE_EQ(settings.size(), 2);

    support::BundleSettingsForm* form =
        dialog.plugin_form(kProtocol, QStringLiteral("triggers"));
    REQUIRE_EQ(form->controls().size(), 2);
    for (QWidget* control : form->controls())
    {
        REQUIRE(!control->accessibleName().isEmpty());
        REQUIRE(control->minimumHeight() >= 24);
        REQUIRE(control->focusPolicy() != Qt::NoFocus);
    }
}

TEST_CASE("bundle sections: a ticked row with settings has the room its words "
          "need at every width the dialog opens at")
{
    plugin_setting_view places;
    places.id = QStringLiteral("places");
    places.label = QStringLiteral("Places to include");
    places.type = plugin_setting_type::places;
    places.max_items = 4;
    places.help = QStringLiteral(
        "Leave every place unticked to include the traffic of all of them.");
    plugin_setting_view blank = text_setting(
        QStringLiteral("ranges"), QStringLiteral("Time ranges to blank"), 1024);
    blank.help = QStringLiteral(
        "Ranges of the recording to leave out, as seconds from its start, "
        "such as 12.5-30, 90-120.");
    plugin_setting_view marker;
    marker.id = QStringLiteral("markers");
    marker.label = QStringLiteral("Keep the markers a person added");
    marker.type = plugin_setting_type::boolean;
    marker.default_bool = true;
    marker.help = QStringLiteral(
        "The notes a person put on the timeline while recording.");

    plugin_view view = diagnostics_plugin();
    view.bundle_sections.clear();
    view.bundle_sections.push_back(section_of(
        QStringLiteral("traffic"), QStringLiteral("Recorded traffic"), true,
        {places, blank, marker}));
    const QString long_id =
        QStringLiteral("com.virtualserialstudio.advanced-fixture.results");
    view.bundle_sections.push_back(
        section_of(long_id, QStringLiteral("Advanced fixture results"), true,
                   {blank, marker}));
    const QStringList section_ids = {QStringLiteral("traffic"), long_id};

    rig world({view});
    SupportBundleDialog dialog(world.backend, world.log);
    dialog.show();
    QApplication::processEvents();

    std::string cut;
    for (const QSize size :
         {QSize(860, 720), QSize(1040, 720), QSize(1400, 720)})
    {
        dialog.resize(size);
        for (const QString& id : section_ids)
        {
            QCheckBox* check = dialog.plugin_check(kDiagnostics, id);
            REQUIRE(check != nullptr);
            check->setChecked(true);
        }
        QApplication::processEvents();
        QApplication::processEvents();

        for (const QString& id : section_ids)
        {
            const QCheckBox* check = dialog.plugin_check(kDiagnostics, id);
            REQUIRE(check != nullptr);
            const QWidget* row = check->parentWidget();
            REQUIRE(row != nullptr);
            REQUIRE(row->layout() != nullptr);
            const std::string where = id.left(12).toStdString() + " at " +
                                      std::to_string(size.width()) + " wide: ";
            const int needed = row->layout()->totalHeightForWidth(row->width());
            if (row->height() < needed)
                cut += "\n  " + where + "row is " +
                       std::to_string(row->height()) + " px for " +
                       std::to_string(needed) + " px of content";
            // The words keep most of the row: the file name and the chip are
            // under them, not beside them.
            const QLabel* heading = row->findChildren<QLabel*>().first();
            if (heading->width() < row->width() / 2)
                cut += "\n  " + where + "the title is " +
                       std::to_string(heading->width()) + " px in a row " +
                       std::to_string(row->width()) + " px wide";
            for (QLabel* label : row->findChildren<QLabel*>())
            {
                if (!label->wordWrap() || !label->isVisibleTo(row) ||
                    label->text().isEmpty())
                    continue;
                if (label->height() < label->heightForWidth(label->width()))
                    cut +=
                        "\n  " + where + "label '" +
                        label->text().left(24).toStdString() + "' is " +
                        std::to_string(label->height()) + " px for " +
                        std::to_string(label->heightForWidth(label->width())) +
                        " px";
            }
            // Nothing a row holds is drawn outside it.
            for (QWidget* child : row->findChildren<QWidget*>())
            {
                if (!child->isVisibleTo(row) ||
                    child->parentWidget() == nullptr)
                    continue;
                const QRect at(child->mapTo(row, QPoint(0, 0)), child->size());
                if (!row->rect().contains(at))
                    cut += "\n  " + where + child->metaObject()->className() +
                           " reaches outside the row";
            }
        }
    }
    REQUIRE_EQ(cut, std::string());
}

TEST_CASE("settings form: a setting that may be left out says so, starts empty "
          "and sends nothing until it has a value")
{
    plugin_setting_view file;
    file.id = QStringLiteral("scenario");
    file.label = QStringLiteral("Scenario file");
    file.type = plugin_setting_type::path;
    file.optional = true;
    plugin_setting_view note =
        text_setting(QStringLiteral("note"), QStringLiteral("Note"));
    note.optional = true;
    plugin_setting_view marker;
    marker.id = QStringLiteral("marker");
    marker.label = QStringLiteral("Marker");
    marker.type = plugin_setting_type::bytes;
    marker.optional = true;
    plugin_setting_view peer;
    peer.id = QStringLiteral("peer");
    peer.label = QStringLiteral("Peer");
    peer.type = plugin_setting_type::place;
    peer.place_kind = plugin_place_kind::port;
    peer.optional = true;
    // One that is not optional keeps its own words.
    const plugin_setting_view plain =
        text_setting(QStringLiteral("name"), QStringLiteral("Name"));
    plugin_bundle_section_view section;
    section.settings = {file, note, marker, peer, plain};

    support::BundleSettingsForm form(
        section, {QStringLiteral("COM3"), QStringLiteral("COM4")});
    REQUIRE_EQ(form.controls().size(), 5);
    // Every control says it may be left out, to a screen reader as well as on
    // the screen, and the one that is not optional does not.
    REQUIRE_EQ(form.controls()[0]->accessibleName(),
               QStringLiteral("Scenario file (optional)"));
    REQUIRE_EQ(form.controls()[1]->accessibleName(),
               QStringLiteral("Note (optional)"));
    REQUIRE_EQ(form.controls()[2]->accessibleName(),
               QStringLiteral("Marker (optional)"));
    REQUIRE_EQ(form.controls()[3]->accessibleName(),
               QStringLiteral("Peer (optional)"));
    REQUIRE_EQ(form.controls()[4]->accessibleName(), QStringLiteral("Name"));
    QStringList words;
    for (const QLabel* label : form.findChildren<QLabel*>())
        words << label->text();
    REQUIRE(words.contains(QStringLiteral("Scenario file (optional)")));
    REQUIRE(words.contains(QStringLiteral("Name")));
    for (QWidget* control : form.controls())
    {
        REQUIRE(control->minimumHeight() >= 24);
        REQUIRE(control->focusPolicy() != Qt::NoFocus);
    }
    // The Browse button is named for the setting, and is a target of 24 pixels
    // or more.
    QPushButton* browse = form.browse_button(QStringLiteral("scenario"));
    REQUIRE(browse != nullptr);
    REQUIRE(browse->accessibleName().contains(QStringLiteral("Scenario file")));
    REQUIRE(browse->minimumHeight() >= 24);
    REQUIRE(browse->focusPolicy() != Qt::NoFocus);

    // Empty, nothing of the optional settings is sent: not an empty string and
    // not a first place of the list. The one that is not optional is empty too
    // and is left out the same way.
    REQUIRE_EQ(form.settings_json(), QStringLiteral("{}"));

    // The title of the file window is the setting's own label.
    QString title;
    form.set_path_picker(
        [&title](const QString& asked, plugin_path_kind, plugin_path_access,
                 const QString&)
        {
            title = asked;
            return QStringLiteral("C:/scenarios/bench.json");
        });
    browse->click();
    REQUIRE_EQ(title, QStringLiteral("Scenario file"));
    const QJsonObject chosen =
        QJsonDocument::fromJson(form.settings_json().toUtf8()).object();
    REQUIRE_EQ(chosen.size(), 1);
    REQUIRE_EQ(chosen.value(QLatin1String("scenario")).toString(),
               QStringLiteral("C:/scenarios/bench.json"));
}

TEST_CASE("bundle sections: closing the dialog cancels what waits")
{
    rig world({diagnostics_plugin()});
    {
        SupportBundleDialog dialog(world.backend, world.log);
        dialog.plugin_check(kDiagnostics, QStringLiteral("notes"))
            ->setChecked(true);
        dialog.plugin_check(kDiagnostics, QStringLiteral("traffic"))
            ->setChecked(true);
        const auto& asked = world.plugins().bundle_requests();
        REQUIRE_EQ(asked.size(), std::size_t{2});
        // One of them is answered already; it needs no cancel.
        world.plugins().finish_bundle(asked[0].number,
                                      one_file(QStringLiteral("a"), "b"));
        deliver(world);
        dialog.reject();
        REQUIRE_EQ(world.plugins().bundle_cancels(),
                   (std::vector<quint64>{asked[1].number}));
    }

    // A dialog that is destroyed while it waits cancels as well.
    rig other({diagnostics_plugin()});
    {
        SupportBundleDialog dialog(other.backend, other.log);
        dialog.plugin_check(kDiagnostics, QStringLiteral("notes"))
            ->setChecked(true);
    }
    REQUIRE_EQ(other.plugins().bundle_cancels().size(), std::size_t{1});
}

TEST_CASE("bundle sections: the preview shows the section's bytes and the zip "
          "holds the same")
{
    rig world({diagnostics_plugin()});
    SupportBundleDialog dialog(world.backend, world.log);
    dialog.plugin_check(kDiagnostics, QStringLiteral("traffic"))
        ->setChecked(true);
    dialog.plugin_check(kDiagnostics, QStringLiteral("notes"))
        ->setChecked(true);
    const auto& asked = world.plugins().bundle_requests();

    // A text file, a file that is not text, an empty file, and a file over the
    // preview limit, one of them in a folder of the section.
    QByteArray binary;
    for (int value = 0; value < 256; ++value)
        binary.append(static_cast<char>(value));
    const QByteArray text("line one\nline two with e-acute \xc3\xa9\n");
    QByteArray big;
    for (qsizetype at = 0; at < support::kBundlePreviewLimit + 4096; ++at)
        big.append(at % 80 == 79 ? '\n' : static_cast<char>('a' + (at % 26)));
    std::vector<plugin_bundle_file> files;
    files.push_back({QStringLiteral("capture.bin"), binary});
    files.push_back({QStringLiteral("empty.txt"), QByteArray()});
    files.push_back({QStringLiteral("part/big.txt"), big});
    world.plugins().finish_bundle(asked[0].number, files);
    world.plugins().finish_bundle(asked[1].number,
                                  one_file(QStringLiteral("notes.txt"), text));
    deliver(world);
    REQUIRE(dialog.save_button()->isEnabled());

    QListWidget* list = dialog.file_list();
    const auto show = [&list](const QString& name)
    {
        for (int row = 0; row < list->count(); ++row)
        {
            if (list->item(row)->text() == name)
            {
                list->setCurrentRow(row);
                return true;
            }
        }
        return false;
    };

    // The text, exactly.
    REQUIRE(show(QStringLiteral("notes/notes.txt")));
    REQUIRE_EQ(dialog.preview()->toPlainText().toUtf8(), text);
    REQUIRE_EQ(dialog.preview()->accessibleName(),
               QStringLiteral("Preview of notes/notes.txt"));
    REQUIRE(!dialog.shortened_note()->isVisibleTo(&dialog));
    // A file that is not text, as a hex dump of every byte.
    REQUIRE(show(QStringLiteral("traffic/capture.bin")));
    const QString dump = dialog.preview()->toPlainText();
    REQUIRE(dump.startsWith(QStringLiteral("00000000  00 01 02 03")));
    REQUIRE(dump.contains(QStringLiteral("000000f0  f0 f1 f2 f3")));
    REQUIRE_EQ(dump.count(QLatin1Char('\n')), 16);
    // An empty file shows nothing, and the list gives its size.
    REQUIRE(show(QStringLiteral("traffic/empty.txt")));
    REQUIRE(dialog.preview()->toPlainText().isEmpty());
    // A file over the limit follows the rule of the other files.
    REQUIRE(show(QStringLiteral("traffic/part/big.txt")));
    REQUIRE(dialog.shortened_note()->isVisibleTo(&dialog));
    REQUIRE_EQ(dialog.preview()->toPlainText().toUtf8(),
               big.left(support::kBundlePreviewLimit));

    // The zip holds every file of the list, with the bytes the dialog holds,
    // and the plugin's bytes as they were given.
    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("with-plugin.zip"));
    QString error;
    REQUIRE(dialog.write_bundle(path, &error));
    QFile written(path);
    REQUIRE(written.open(QIODevice::ReadOnly));
    const QVector<zip::zip_entry> entries = zip::read_zip(written.readAll());
    REQUIRE_EQ(entries.size(), dialog.files().size());
    for (qsizetype index = 0; index < entries.size(); ++index)
    {
        REQUIRE_EQ(entries.at(index).name, dialog.files().at(index).name);
        REQUIRE_EQ(entries.at(index).data, dialog.files().at(index).data);
    }
    const auto entry_named = [&entries](const QString& name)
    {
        for (const zip::zip_entry& each : entries)
        {
            if (each.name == name)
                return each.data;
        }
        return QByteArray("missing");
    };
    REQUIRE_EQ(entry_named(QStringLiteral("traffic/capture.bin")), binary);
    REQUIRE_EQ(entry_named(QStringLiteral("traffic/part/big.txt")), big);
    REQUIRE_EQ(entry_named(QStringLiteral("notes/notes.txt")), text);

    // The manifest lists the sections that were ticked, with the plugin.
    const QJsonObject manifest =
        QJsonDocument::fromJson(entry_named(QStringLiteral("manifest.json")))
            .object();
    const QJsonObject traffic =
        manifest_entry(manifest, QStringLiteral("traffic"));
    REQUIRE(traffic.value(QLatin1String("sensitive")).toBool());
    REQUIRE_EQ(traffic.value(QLatin1String("added_by")).toString(),
               kDiagnostics);
    REQUIRE_EQ(traffic.value(QLatin1String("files")).toArray().size(), 3);
}

TEST_CASE("settings form: a duration is given in milliseconds, what runs is "
          "where it starts, and only what differs is kept")
{
    plugin_setting_view silence;
    silence.id = QStringLiteral("silence");
    silence.label = QStringLiteral("Silence");
    silence.type = plugin_setting_type::duration;
    silence.default_number = 1.75;
    silence.has_maximum = true;
    silence.maximum = 1000;
    plugin_setting_view requests;
    requests.id = QStringLiteral("requests");
    requests.label = QStringLiteral("Requests");
    requests.type = plugin_setting_type::choice;
    requests.default_text = QStringLiteral("tx");
    requests.choices = {{QStringLiteral("tx"), QStringLiteral("Sent")},
                        {QStringLiteral("rx"), QStringLiteral("Received")}};
    plugin_setting_view file;
    file.id = QStringLiteral("description");
    file.label = QStringLiteral("Description file");
    file.type = plugin_setting_type::path;
    file.required = true;
    const std::vector<plugin_setting_view> settings{silence, requests, file};

    REQUIRE_EQ(support::encode_duration(1.75), QStringLiteral("1750us"));
    REQUIRE_EQ(support::decode_duration(QStringLiteral("1750us")).value_or(0.0),
               1.75);
    REQUIRE_EQ(support::decode_duration(QStringLiteral("1s")).value_or(0.0),
               1000.0);
    REQUIRE_EQ(
        support::decode_duration(QStringLiteral("500000ns")).value_or(0.0),
        0.5);
    REQUIRE(!support::decode_duration(QStringLiteral("soon")).has_value());

    const QMap<QString, QString> running{
        {QStringLiteral("silence"), QStringLiteral("2ms")},
        {QStringLiteral("requests"), QStringLiteral("rx")}};
    plugin_bundle_section_view section;
    section.settings = support::settings_with_values(settings, running);
    support::BundleSettingsForm form(section, {});
    const auto values = [&]
    {
        return support::values_that_differ(
            settings,
            vss::gui::instance_values_from_params(form.settings_json()));
    };
    REQUIRE_EQ(values().value(QStringLiteral("silence")),
               QStringLiteral("2000us"));
    REQUIRE_EQ(values().value(QStringLiteral("requests")),
               QStringLiteral("rx"));
    // The file has to be given, and the form says which one is missing.
    REQUIRE_EQ(form.missing(), QStringLiteral("Description file"));
    qobject_cast<QLineEdit*>(form.controls()[2])
        ->setText(QStringLiteral("/tmp/a.json"));
    REQUIRE(form.missing().isEmpty());
    // Back at the plugin's own values, nothing but the file is recorded.
    qobject_cast<QDoubleSpinBox*>(form.controls()[0])->setValue(1.75);
    qobject_cast<QComboBox*>(form.controls()[1])->setCurrentIndex(0);
    REQUIRE_EQ(values().keys(), QStringList{QStringLiteral("description")});
}
