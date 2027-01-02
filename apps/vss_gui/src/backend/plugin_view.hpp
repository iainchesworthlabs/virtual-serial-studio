//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the Plugins page is told (docs/gui-design/docs/screens/10-plugins.md,
// "Where the plugin state comes from"). A screen never reads a plugin's
// files, checks a signature or decides a state: it shows these values. Text
// that came from a plugin is kept exactly as it was given; the screen removes
// control and direction-override characters before it shows any of it.
//

#pragma once

#include <vss/license/license.hpp>

#include <QByteArray>
#include <QDate>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QMap>
#include <QMetaType>
#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

namespace vss::gui
{

/// The state groups of the table in the spec. Every plugin is in exactly one.
/// `docs/plugins.md` section 10 names ten; the screen spec splits two of them
/// further (Needs more isolation, Not used), and the screen spec is the copy
/// to build from.
enum class plugin_state
{
    available,
    starting,
    off,
    needs_decision,
    blocked,
    needs_isolation,
    not_used,
    needs_licence,
    stopped,
    needs_newer_studio,
    cannot_be_used,
    not_installed
};

/// Who stands behind a plugin. Only `official` is signed by Virtual Serial
/// Studio. The level comes from the host, never from anything a plugin says.
enum class plugin_trust
{
    official,
    /// Signed with a key the user or an administrator approved.
    third_party,
    /// Signed with a key nobody approved on this computer.
    unknown_key,
    unsigned_plugin
};

enum class plugin_installed_for
{
    with_studio,
    everyone,
    you_only
};

/// The sentence under "Why and what to do" for the state, where the state has
/// more than one (the notes table of the spec).
enum class plugin_note
{
    none,
    starting,
    backing_off,
    decision_first,
    decision_changed,
    blocked_official_only,
    blocked_named,
    blocked_protection,
    isolation_no_override,
    isolation_override,
    not_used_same,
    not_used_different_signer,
    not_used_reserved,
    needs_licence,
    stopped_failures,
    stopped_unresponsive,
    stopped_limit,
    could_not_start,
    newer_studio_version,
    newer_studio_capability,
    older_plugin,
    invalid_manifest,
    invalid_signature,
    withdrawn,
    expired,
    not_installed
};

enum class plugin_isolation
{
    full,
    partial,
    none
};

enum class plugin_timing
{
    by_studio,
    in_path,
    beside
};

enum class plugin_addition_kind
{
    fixture,
    generator,
    link_behaviour,
    connection
};

/// What a setting is, as the form draws it.
enum class plugin_setting_type
{
    boolean,
    integer,
    number,
    choice,
    text,
    bytes,
    /// A port or a link of the setup, by name.
    place,
    /// Several ports or links of the setup, by name.
    places,
    /// A file or a folder of this computer.
    path,
    /// A length of time. The numbers of the view are milliseconds, and its
    /// value is a text such as `1750us`.
    duration
};

/// What a plugin is for, by which the Plugins page and "Decode as..." group
/// what they list. It is the `theme` of the manifest, and for a plugin that
/// has none it follows from what the plugin adds.
enum class plugin_theme
{
    /// Reads traffic as the messages of a protocol.
    decode,
    /// Looks at a whole port or link. Its decoders are tools that are
    /// switched on and off, never offered as a protocol.
    analyse,
    record,
    simulate,
    /// Works with Studio on another computer.
    remote,
    other
};

/// The text of the value of a setting that names several places
/// (`plugin_parameter_ask::multiple`): a JSON array of the names, such as
/// `["COM3","COM4"]`. A name that has a comma in it stays whole.
inline QString plugin_list_value(const QStringList& names)
{
    QJsonArray list;
    for (const QString& name : names)
        list.push_back(name);
    return QString::fromUtf8(
        QJsonDocument(list).toJson(QJsonDocument::Compact));
}

/// What a `place` or `places` setting may name.
enum class plugin_place_kind
{
    any,
    port,
    link
};

/// What a `path` setting names, and what is done with it.
enum class plugin_path_kind
{
    file,
    directory
};

enum class plugin_path_access
{
    read,
    write
};

struct plugin_setting_choice
{
    QString value;
    /// The plugin's own label. Untrusted.
    QString label;

    bool operator==(const plugin_setting_choice&) const = default;
};

/// One setting that a plugin declares, for a bundle section
/// (`contributes.bundle_sections[].parameters`) or for an instance. Every text
/// is the plugin's. A setting of a kind the form cannot draw is left out.
struct plugin_setting_view
{
    QString id;
    QString label;
    QString help;
    QString unit;
    /// The default of a text, a choice or a bytes setting.
    QString default_text;
    std::vector<plugin_setting_choice> choices;
    double default_number = 0;
    double minimum = 0;
    double maximum = 0;
    double step = 1;
    /// The most characters of a text, or bytes of a bytes setting; 0 for no
    /// limit stated.
    int max_length = 0;
    /// For `places`: the most names, 1 to 128.
    int max_items = 128;
    plugin_setting_type type = plugin_setting_type::text;
    /// For `place` and `places`: what the setting may name.
    plugin_place_kind place_kind = plugin_place_kind::any;
    /// For `path`.
    plugin_path_kind path_kind = plugin_path_kind::file;
    plugin_path_access path_access = plugin_path_access::read;
    bool default_bool = false;
    bool has_minimum = false;
    bool has_maximum = false;
    /// The setting has no default and must be given.
    bool required = false;
    /// The setting has no default and the plugin says it can be left out
    /// (`"required": false`). The form marks it, starts it empty and sends no
    /// value for it while it is empty.
    bool optional = false;
};

/// A setting Studio asks for when it makes an instance: it has no default.
/// Text, a port or a link, and a duration or bytes (also typed as text) are
/// taken by one line of text. A check box, a number or a choice has a control
/// of its own, drawn from `typed`.
struct plugin_parameter_ask
{
    QString id;
    /// The plugin's label and help. Untrusted.
    QString label;
    QString help;
    /// It names a port or a link of the setup: a setting of type `port`, `link`
    /// or `place`, or a text setting called `port` or `place`.
    bool place_name = false;
    /// It names several (`multiple` in the manifest). Its value is a list of
    /// names, which `plugin_list_value` writes as text.
    bool multiple = false;
    /// A setting that has a control of its own: a check box, a spin box or a
    /// combo box.
    bool has_typed = false;
    plugin_setting_view typed;
};

struct plugin_addition
{
    plugin_addition_kind kind = plugin_addition_kind::fixture;
    QString type_name;
    /// The type's id in the plugin's description, which a setup records.
    QString type_id;
    /// The type's own description, for a toolbox tile.
    QString description;
    /// The plugin's own few words on what the type does, or empty.
    QString summary{};
    /// How many instances of it the plugin allows.
    int max_instances = 1;
    /// Settings with no default that Studio asks for in a small dialog.
    std::vector<plugin_parameter_ask> asks{};
    /// Settings that the person may change but need not give: what the sheet
    /// of a fixture type and "Decode as..." ask beside the ones in `asks`.
    /// Those that have a default, and, for a fixture type and a decoder,
    /// those that have none and say `"required": false` (`optional`) when the
    /// form can leave them empty: a file or folder, text, bytes, a port or a
    /// link. Only the kinds a form can draw.
    std::vector<plugin_setting_view> options{};
    /// It has another setting with no default, which Studio cannot ask for
    /// yet, so Studio cannot make an instance of it.
    bool needs_settings = false;
    /// The point is a decoder: it reads the data of a port or a link and
    /// reports what it found. It is a link behaviour in `kind`. The page
    /// calls it a decoder, or an analysis for a plugin of that theme.
    bool decoder = false;
    /// The id of the panel that manages this point (`panel` in the manifest),
    /// or empty. A point with a panel is not offered in "Add..." of the
    /// Plugins page: the panel makes its instances.
    QString panel_id{};
};

/// What the plugin's instances are doing, in the words of the page.
enum class plugin_instance_state
{
    /// The plugin is not running: the instance is kept for when it does.
    not_running,
    waiting,
    starting,
    running,
    stopping,
    refused
};

/// One instance Studio asked the plugin for.
struct plugin_instance_view
{
    /// Studio's number for it.
    quint64 number = 0;
    QString point_id;
    /// The name of its extension point in the plugin's description.
    QString point_name;
    plugin_instance_state state = plugin_instance_state::not_running;
    /// Studio's sentence for why it was refused.
    QString refusal;
    /// The plugin's own words about a refusal. Untrusted.
    QString reason;
    /// The ports and links its settings name, by name: what a decoder reads.
    QStringList places;
    /// The settings that were chosen for it, as the text `add_instance`
    /// takes. A setting that is not here has the plugin's default.
    QMap<QString, QString> values;
    /// The plugin has older settings than the ones set.
    bool settings_pending = false;
    /// An instance of a decoder: what it found can be shown.
    bool decoder = false;
    /// A panel made it (`panel.instance`). It is not saved in the setup and
    /// ends with the plugin.
    bool transient = false;
};

/// What a decoder found, as one row of the page's table.
struct plugin_found_row
{
    /// Seconds on the hub's clock, in nanoseconds.
    quint64 time_ns = 0;
    QString place;
    bool received = true;
    /// A frame's summary, or a trigger's text. The plugin's words.
    QString what;
    /// A frame's message name, or a trigger's kind; the plugin's own code for
    /// a custom trigger. Studio's name for the kinds it knows.
    QString kind;
    bool trigger = false;
};

/// What the store of one decoder instance holds, newest row first. Immutable.
struct plugin_found
{
    std::vector<plugin_found_row> rows;
    /// How many rows the store holds in all, when more than `rows`.
    quint64 held = 0;
    /// How many messages and how many problems it found since it started,
    /// also those that the store no longer holds.
    quint64 messages = 0;
    quint64 problems = 0;
    quint64 dropped = 0;
    quint64 refused = 0;
    quint64 over_budget = 0;
    /// Changes whenever the store does, so that a page can tell.
    quint64 revision = 0;
};
using plugin_found_ptr = std::shared_ptr<const plugin_found>;

/// One frame a decoder found, as a row of the Monitor's decoded view.
struct plugin_frame_row
{
    /// The port or link it was read from.
    QString place;
    bool received = true;
    /// Its length on the wire, in bytes.
    quint64 length = 0;
    /// The frame's message name and the value of each of its fields. The
    /// plugin's words, as they were given.
    QString text;
};

/// The frames of one decoder instance that arrived after those already read,
/// oldest first.
struct plugin_frames
{
    std::vector<plugin_frame_row> rows;
    /// Pass this back to read what arrives after `rows`.
    quint64 next = 0;
};

/// One permission a plugin declares, by its name in the manifest
/// (`ports.read`, `net.listen`, ...).
struct plugin_permission_view
{
    QString id;
    bool required = true;
    /// The plugin's own words on why it asks. Plain text; shown quoted.
    QString reason;
    /// The addresses of `net.listen` or the hosts of `net.outbound`.
    QStringList scope;
    /// The user (or an administrator) turned it down.
    bool turned_down = false;
    /// The permission was not in the version the user approved.
    bool is_new = false;
};

struct plugin_log_line
{
    QDateTime time;
    /// As the plugin wrote it. Plain text.
    QString text;
};

struct plugin_use
{
    /// "<type name> on <port or link name>".
    QString text;
    /// The name of the port or link, which selects it on the canvas.
    QString target_id;
};

/// A section a plugin can add to a support bundle.
struct plugin_bundle_section_view
{
    /// The section's id, which is also its folder in the zip.
    QString id;
    /// The plugin's title for it. Untrusted.
    QString title;
    /// Off by default and drawn amber. A manifest that says nothing is
    /// sensitive.
    bool sensitive = true;
    std::vector<plugin_setting_view> settings;
};

// -- panels (docs/plugin-api-reference.md, "Panels") ---------------------------
//
// A panel is a tab that Studio draws and the plugin fills. The plugin sends its
// whole view; Studio draws it and sends each change of the user back as an
// event. Nothing here is a widget: every text is the plugin's and untrusted,
// and a screen shows it as plain text.

/// What the plugin is doing for the user, in the view's `activity`.
enum class plugin_panel_activity
{
    idle,
    recording,
    playing
};

/// One control of a view. Which members hold the value depends on `type`:
/// `on` for a check box, `number` for an integer or a number, `text` for a
/// text, a choice, a place and a path, and `list` for places.
struct plugin_panel_control
{
    QString id;
    QString label;
    QString group;
    QString help;
    QString unit;
    QString text;
    QStringList list;
    std::vector<plugin_setting_choice> options;
    double number = 0;
    double minimum = 0;
    double maximum = 0;
    double step = 1;
    int max_length = 0;
    plugin_setting_type type = plugin_setting_type::text;
    plugin_place_kind place_kind = plugin_place_kind::any;
    plugin_path_kind path_kind = plugin_path_kind::file;
    plugin_path_access path_access = plugin_path_access::read;
    bool on = false;
    bool has_minimum = false;
    bool has_maximum = false;
    bool enabled = true;

    bool operator==(const plugin_panel_control&) const = default;
};

struct plugin_panel_column
{
    QString id;
    QString label;
    /// The cells are numbers, so they line up at their end.
    bool number = false;

    bool operator==(const plugin_panel_column&) const = default;
};

struct plugin_panel_row
{
    QString id;
    /// One text for each column.
    QStringList cells;
    /// The row to look at first.
    bool attention = false;

    bool operator==(const plugin_panel_row&) const = default;
};

struct plugin_panel_list
{
    QString id;
    QString label;
    QString group;
    std::vector<plugin_panel_column> columns;
    std::vector<plugin_panel_row> rows;
    /// The id of the selected row, or empty.
    QString selected;
    /// What Studio shows when there is no row.
    QString empty_text;

    bool operator==(const plugin_panel_list&) const = default;
};

struct plugin_panel_note
{
    QString id;
    QString label;
    QString group;
    QString text;
    /// Drawn in the fixed-width font.
    bool mono = false;
    /// What the panel concludes, drawn as a card beside the lists.
    bool finding = false;

    bool operator==(const plugin_panel_note&) const = default;
};

enum class plugin_action_role
{
    normal,
    primary,
    quiet,
    danger
};

/// The one question an action asks before it sends its event.
struct plugin_panel_ask
{
    /// `text` or `path`.
    plugin_setting_type type = plugin_setting_type::text;
    QString label;
    /// The start of the answer.
    QString value;
    plugin_path_kind path_kind = plugin_path_kind::file;
    plugin_path_access path_access = plugin_path_access::read;

    bool operator==(const plugin_panel_ask&) const = default;
};

struct plugin_panel_action
{
    QString id;
    QString label;
    QString group;
    /// The id of a list: the action works on its selected row, and is off
    /// when none is selected. Empty for an action that works on no row.
    QString row_list;
    /// Studio asks the user to confirm with this text before it sends the
    /// event. Empty for no question.
    QString confirm;
    plugin_panel_ask ask;
    plugin_action_role role = plugin_action_role::normal;
    bool has_ask = false;
    bool enabled = true;

    bool operator==(const plugin_panel_action&) const = default;
};

/// The whole of what a panel shows. Each view replaces the one before.
struct plugin_panel_view
{
    /// One line under the controls.
    QString status;
    /// A few words for the tab, such as "1 finding".
    QString badge;
    std::vector<plugin_panel_control> controls;
    std::vector<plugin_panel_list> lists;
    std::vector<plugin_panel_note> notes;
    std::vector<plugin_panel_action> actions;
    /// 0 to 1 when `has_progress`.
    double progress = 0;
    plugin_panel_activity activity = plugin_panel_activity::idle;
    bool has_progress = false;

    bool operator==(const plugin_panel_view&) const = default;
};

/// An entry a panel adds to the menu of a port or a link
/// (`place_actions` in the manifest).
struct plugin_place_action
{
    QString id;
    QString label;
    /// A port, a link, or either.
    plugin_place_kind kinds = plugin_place_kind::any;

    bool operator==(const plugin_place_action&) const = default;
};

/// A panel that a plugin declares, with the latest view it sent.
struct plugin_panel_decl
{
    QString id;
    QString title;
    QString description;
    std::vector<plugin_place_action> place_actions;
    /// The latest `panel.state`. Empty until the plugin has sent one.
    plugin_panel_view view;
    /// What is wrong with the view the plugin sent last, when Studio could not
    /// take it: `view` is then an older one. Empty when it took it.
    QString refused;
    /// The plugin has sent a view since the panel was opened.
    bool has_view = false;
};

/// What the user did in a panel (`panel.event`, `kind`).
enum class plugin_panel_event_kind
{
    /// The control `id` was changed to `value`.
    change,
    /// The action `id` was pressed. `value` holds the answer to its question.
    action,
    /// The row `row` of the list `id` was chosen.
    select,
    /// The entry `id` of a port's or a link's menu was chosen. `value` is a
    /// list that holds the name of the place.
    place
};

struct plugin_view
{
    // The text, dates and lists come first and the numbers, enumerators and
    // flags last, each kind together, so that the struct has no gaps.

    // -- identity, as the plugin says it. Plain text, never markup.
    QString id;
    QString name;
    QString version;
    QString author;
    QString description;
    /// The plugin's own few words on what it does, or empty.
    QString summary;
    QString folder;

    // -- what the host found
    /// The id of the signing key, or empty.
    QString key_id;
    /// The name the user saw when they approved the key, or empty.
    QString key_name;
    QDate key_approved_on;
    /// The first 16 characters of the plugin's hash.
    QString fingerprint;
    /// The whole hash, as the decision is tied to it.
    QString hash;

    /// The reason code of docs/plugins.md section 12, or empty.
    QString reason_code;
    /// The host's own line, for "Copy details" only.
    QString detail;
    /// What the running plugin last said of itself. Plain text, untrusted.
    QString status_text;

    // -- names the notes use
    QString limit_name;
    QString capability_name;
    QString studio_version;
    QDate expires;
    vss::license::status licence_status = vss::license::no_licence();
    /// For Not used: the copy that is used, as a row of this list.
    QString used_copy_folder;
    QString used_copy_author;
    QString used_copy_id;
    QString this_version_text;

    // -- isolation
    /// What is missing, for "Partial: <what is missing>".
    QString isolation_missing;
    QDate override_on;

    /// The program of this computer it runs with, or empty.
    QString runtime_name;

    std::vector<plugin_addition> adds;
    /// The sections it can add to a support bundle.
    std::vector<plugin_bundle_section_view> bundle_sections;
    std::vector<plugin_permission_view> permissions;
    std::vector<plugin_use> used_in;
    /// What Studio runs of this plugin.
    std::vector<plugin_instance_view> instances;
    /// The panels it declares, with the latest view of each.
    std::vector<plugin_panel_decl> panels;
    std::vector<plugin_log_line> log;

    // -- enumerators and numbers
    plugin_installed_for installed_for = plugin_installed_for::you_only;
    plugin_trust trust = plugin_trust::unsigned_plugin;
    plugin_theme theme = plugin_theme::other;
    plugin_state state = plugin_state::off;
    plugin_note note = plugin_note::none;
    /// For Needs a licence.
    vss::license::reason licence_reason = vss::license::reason::ok;
    /// The plugin told Studio what its own licence check found
    /// (`licence.report`). Only a reason other than `ok` is shown.
    bool has_licence_report = false;
    vss::license::reason licence_report_reason = vss::license::reason::ok;
    /// An adapter plugin said what it listens on (`adapter.state`). The
    /// address and the protocol are the plugin's words, untrusted.
    bool has_adapter_state = false;
    bool adapter_listening = false;
    QString adapter_address;
    QString adapter_protocol;
    plugin_trust used_copy_trust = plugin_trust::unsigned_plugin;
    /// Where the copy that runs instead of this one is installed.
    plugin_installed_for used_copy_installed_for =
        plugin_installed_for::everyone;
    /// The copy that runs instead of this one is known.
    bool has_used_copy = false;
    plugin_isolation isolation = plugin_isolation::none;
    plugin_timing timing = plugin_timing::by_studio;
    int back_off_seconds = 0;
    int attempt = 0;
    int failure_count = 0;
    int budget_us = 0;

    // -- flags
    /// The user switched it on. In a build that cannot run plugins the state
    /// stays Off and this is only the wish.
    bool wished_on = false;
    bool newer_than_used_copy = false;
    /// The user may let it run without isolation (docs/plugins.md 9.2).
    bool override_allowed = false;
    bool override_active = false;
    /// This version is not the one the user approved.
    bool differs_from_approved = false;
    /// It was granted `bundle.section`: its sections may be asked for.
    bool bundle_granted = false;
};

/// The note at the top of the dialog, one at a time, in this priority.
enum class plugin_banner
{
    none,
    policy_untrusted,
    official_only,
    user_plugins_off,
    no_licence_for_official
};

/// A plugin that reads the data of ports or links now.
struct plugin_reader
{
    QString plugin_name;
    /// The plugin and the panel that says it reads or plays, or empty when
    /// the host says it without a panel.
    QString plugin_id;
    QString panel_id;
    /// It records the data, not only shows it.
    bool recording = false;
    /// It plays a recording back into ports (a panel's `activity`).
    bool playing = false;
    int port_count = 0;
};

struct plugin_snapshot
{
    std::vector<plugin_view> plugins;
    /// Plugins that read or record data now. A plugin never reads data
    /// without being here.
    std::vector<plugin_reader> readers;
    plugin_banner banner = plugin_banner::none;
    /// The folder an administrator puts a plugin in, for "Add a plugin...".
    QString machine_folder;
    QString user_folder;
    /// An administrator turned per-user plugins off.
    bool user_plugins_allowed = true;
    /// This build can start a plugin. False until a sandbox exists: every
    /// plugin that would be allowed is then shown as Off.
    bool can_run_plugins = false;
    /// The plugin folders have not been read yet.
    bool looking = false;
    /// One line of the host for "Copy details" of a policy that could not be
    /// trusted.
    QString policy_detail;
};

using plugin_snapshot_ptr = std::shared_ptr<const plugin_snapshot>;

/// A public key file the user chose, as the backend read it.
struct plugin_key_file_view
{
    enum class problem
    {
        none,
        not_a_key_file,
        id_in_use,
        id_is_official_or_administrators,
        text_not_plain
    };
    problem failure = problem::none;
    QString path;
    QString author;
    QString key_id;
    /// Sixteen hex characters.
    QString fingerprint;
    /// The file lies inside a plugin folder.
    bool inside_plugin_folder = false;
};

/// What adding a plugin folder does to the user's own copy of the same
/// plugin.
enum class plugin_replacement
{
    /// The user has no copy: the folder is added.
    none,
    /// The user's copy has an older version than the folder.
    upgrade,
    /// The user's copy has the same version, with other files.
    replace,
    /// The user's copy has a newer version than the folder.
    downgrade
};

/// What the host found in a plugin folder the user chose, before anything is
/// copied. `plugin` holds the verdict as the list would show it once the
/// plugin was installed for this user.
struct plugin_inspection_view
{
    enum class problem
    {
        none,
        /// The folder has no readable plugin.json.
        not_a_plugin,
        /// The user has a copy with exactly these files already. A copy with
        /// other files is not this problem: it is replaced, see `replaces`.
        already_installed,
        /// A plugin with this id is installed for everyone on the computer,
        /// and that copy is the one that runs.
        installed_for_everyone,
        /// A plugin with this id came with Studio, and that copy is the one
        /// that runs.
        came_with_studio,
        /// The user's own plugin folder is off, or cannot be written.
        cannot_write
    };
    problem failure = problem::not_a_plugin;
    /// The folder the user chose.
    QString folder;
    plugin_view plugin;
    /// The version of the user's own copy, which adding the folder replaces.
    /// Empty when `replaces` is `none`.
    QString installed_version;
    /// What adding the folder does to the user's own copy of the plugin.
    plugin_replacement replaces = plugin_replacement::none;
    /// The plugin can be added: nothing is wrong that adding would not fix.
    bool can_install = false;
};

enum class plugin_request_kind
{
    decide,
    set_enabled,
    approve_key,
    remove_key,
    set_no_isolation,
    rescan,
    add_plugin,
    remove_plugin,
    start_again,
    add_instance,
    remove_instance
};

enum class plugin_request_error
{
    none,
    /// "That folder is not a plugin..."
    not_a_plugin,
    /// "<plugin name> is already installed for you...": a copy with these
    /// files, or a copy with other files that the request did not ask to
    /// replace.
    already_installed,
    /// "<plugin name> is already installed for everyone..."
    installed_for_everyone,
    /// "<plugin name> came with Studio..."
    came_with_studio,
    /// The per-user folders are off, or the copy failed.
    cannot_write,
    /// The key file's fingerprint is not the one the user confirmed.
    fingerprint_changed
};

struct plugin_request_result
{
    plugin_request_kind kind = plugin_request_kind::rescan;
    plugin_request_error error = plugin_request_error::none;
    QString plugin_id;
    /// The name of the plugin the result is about, where there is one.
    QString plugin_name;
    /// `rescan`: how many plugins were found. `add_plugin`: unused.
    int count = 0;
    /// `approve_key`: the author's name.
    QString author;
    /// `add_plugin`: what was done to the user's own copy of the plugin, when
    /// there was one.
    plugin_replacement replaced = plugin_replacement::none;
};

/// A decision about one plugin version, for its hash only.
struct plugin_decision_request
{
    QString plugin_id;
    QString hash;
    QString key_id;
    /// The permissions the user left on, by id. The needed ones are always
    /// in it.
    QStringList granted;
    bool switch_on = false;
};

/// A secret a running plugin asked Studio to show once (`secret.show`). The
/// text is the plugin's own; it is held only while the dialog is open and is
/// never written anywhere.
struct plugin_secret_request
{
    /// Names the request in `answer_secret`.
    quint64 id = 0;
    QString plugin_id;
    QString plugin_name;
    QString label;
    QString text;
    /// How long the secret is good for, from the moment it was asked.
    int seconds = 0;
};

/// A control session a running plugin asked for. Every text is the plugin's.
struct plugin_control_request
{
    quint64 id = 0;
    QString plugin_id;
    QString plugin_name;
    QString peer;
    QString reason;
    /// Scope names of the remote control, such as `monitor`.
    QStringList scopes;
    /// How long the session's token would live.
    int life_seconds = 0;
};

/// What came back for one request to the other computer (`remote_call`).
/// Every text is the other computer's or the plugin's, and untrusted.
struct plugin_remote_answer
{
    /// Names the request, as `remote_call` returned it.
    quint64 request = 0;
    /// The other computer answered; `result` is its reply.
    bool answered = false;
    /// When it did not: the code of the control API (`forbidden`,
    /// `unauthenticated`, `unavailable`), or of the plugin API
    /// (`plugin_unavailable`, `busy`, `timeout`, `refused`).
    QString error_value;
    /// The plugin's one line.
    QString message;
    /// The reply, as one JSON object.
    QByteArray result;
    QByteArray data;
};

/// One frame that the other computer sent on its own, as one JSON object.
struct plugin_remote_event
{
    QByteArray event;
    QByteArray data;
};

/// A request to a running plugin for one section of a support bundle.
struct plugin_bundle_request
{
    QString plugin_id;
    /// A section of the plugin's manifest.
    QString section;
    /// What the user chose, as one JSON object.
    QString settings = QStringLiteral("{}");
};

/// Why a section was not prepared. The page writes the sentence; nothing here
/// is the plugin's own wording.
enum class plugin_bundle_problem
{
    none,
    /// The user cancelled it.
    cancelled,
    /// The plugin is not running, or stopped before it answered.
    plugin_stopped,
    /// The plugin did not answer in time.
    no_answer,
    /// The plugin may not add this section, or it is not one it declared.
    not_allowed,
    /// The files did not pass Studio's check.
    files_not_accepted,
    /// The files could not be read as they were checked.
    files_unreadable,
    /// The plugin did not prepare the section.
    not_prepared
};

/// One file of a prepared section: its name below the section's folder, and
/// its bytes, which were read once and checked against the hash that the
/// host measured.
struct plugin_bundle_file
{
    QString name;
    QByteArray data;
};

/// How a request for a section ended.
struct plugin_bundle_result
{
    /// The number `prepare_bundle_section` returned.
    quint64 request = 0;
    plugin_bundle_problem problem = plugin_bundle_problem::none;
    std::vector<plugin_bundle_file> files;
};

} // namespace vss::gui

Q_DECLARE_METATYPE(vss::gui::plugin_remote_answer)
Q_DECLARE_METATYPE(vss::gui::plugin_remote_event)
Q_DECLARE_METATYPE(vss::gui::plugin_secret_request)
Q_DECLARE_METATYPE(vss::gui::plugin_control_request)
Q_DECLARE_METATYPE(vss::gui::plugin_request_result)
Q_DECLARE_METATYPE(vss::gui::plugin_key_file_view)
Q_DECLARE_METATYPE(vss::gui::plugin_inspection_view)
Q_DECLARE_METATYPE(vss::gui::plugin_bundle_result)
