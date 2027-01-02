# Screens 10: plugins

No mockups yet. The design behind these screens is `docs/plugins.md`; it is under review, and nothing here is built until the owner has agreed it. Dialog anatomy, components and voice are as in screens 01 and `07-copy-deck.md`. Every string below is wrapped in `tr()` with the context named in its section. `<...>` is a value filled at run time. Text that comes from a plugin (its name, description, author, parameter labels, status text) is shown as plain text, exactly as given after control and direction-override characters are removed, and is never passed through `tr()` or used as a format string.

The words: a **plugin** adds something to Studio. It is **installed** when Studio has found it on this computer, **on** when the user has switched it on, and **available** when it is on and can be used now. "Official" means signed by Virtual Serial Studio. Never "safe" or "trusted" as a claim about a plugin, and never that a plugin "is verified": a signature says who made it, not that it is safe. The one place the word appears is the fixed label for a plugin signed by someone else, "Not verified by Virtual Serial Studio" (decided by the owner; `docs/plugins.md`, section 8.1). Never "activate" or "unlock" (the Licence screens' rule).

Decided by the owner: a plugin's fixture types appear in the Advanced toolbox, only while the plugin is installed and on, and are marked as provided by a plugin, with the plugin's name and trust level.

## Where the plugin state comes from
The GUI reads one list, `StudioBackend::plugins()`, a `plugin_view` for each installed plugin, and one signal, `plugins_changed`. `FakeStudioBackend` can return any state, so every variant below has a test. The view is computed by the plugin host (`docs/plugins.md`, sections 5 and 12); the GUI never reads a plugin's files, checks a signature or decides a state. Licence reasons come from the licence service (`screens/09-licence-and-support.md`) and are shown with its sentences, unchanged. `capabilities::plugins` says whether the backend has a plugin host at all; without it the Plugins item is shown disabled with the tooltip "Not available in this build".

Every plugin is in exactly one row of this table. The GUI shows the state, never the reason code alone; the code is in Copy details.

| State | Reason codes (`docs/plugins.md`, section 12) | Chip | Can be switched on | Toolbox |
|---|---|---|---|---|
| Available | running | "On" ok, filled | It is on | Tiles shown |
| Starting | starting, backing off | "Starting" waiting, hollow | It is on | Tiles shown, disabled |
| Off | switched off by the user | "Off" neutral, hollow | Yes | Tiles hidden |
| Needs your decision | untrusted, changed | "Needs your decision" warn, hollow | After the decision | Tiles hidden |
| Blocked by your administrator | policy, sandbox_insufficient with no override allowed | "Blocked" neutral, hollow | No | Tiles hidden |
| Needs more isolation | sandbox_insufficient where the user may override | "Not isolated" warn, hollow | After "Run without isolation..." | Tiles hidden |
| Not used | shadowed, reserved_id | "Not used" neutral, hollow | No | Tiles hidden |
| Needs a licence | not_licensed | "Needs a licence" warn, hollow | It stays on; it runs when the licence allows | Tiles shown, disabled |
| Stopped after failing | quarantined, start_failed, unresponsive, misbehaving | "Stopped" failed, cross | It is on; **Start again** | Tiles shown, disabled |
| Needs a newer Studio | api_incompatible, capability_missing, unsupported manifest version | "Not compatible" neutral, hollow | No | Tiles hidden |
| Can't be used | manifest_invalid, layout_invalid, signature_invalid, revoked, expired | "Can't be used" failed, cross | No | Tiles hidden |
| Not installed | named by a setup, not found on this computer | "Not installed" neutral, hollow | No | Tiles hidden |

A chip is text plus dot shape, never colour alone. The heading of the detail always shows the chip. A row of the list shows it only for a state that its Switch cannot say (see "The list").

## Menu and entry points
Tools menu, after "Setup check": **Plugins...**. It is in the action registry, so Search actions (Ctrl+K) finds it as "Plugins". No shortcut key. Shown in Simple and Advanced mode.

Other ways in: the "Plugin" mark on a toolbox tile, a port or a link (its menu has "Show in Plugins"); the notice banners below; the Licence dialog's row for an official plugin (a link "Plugins").

## Plugins (width 860)
Context `PluginsDialog`. Opens: Tools, Plugins. Title "Plugins". Sub "Plugins add fixtures, generators, link behaviours and connections to other tools. Each one runs as its own program, apart from Studio."

Header chip: "<n> on" (`%n`, the plugins that are Available or Starting; ok) or, when any plugin is in Needs your decision, Stopped after failing or Can't be used, "<n> need attention" (`%n`; "1 needs attention"; warn). When none runs and at least one is in Needs a licence, "Needs a licence" (warn): a plugin that waits for a licence is switched on but does not run, so it is not counted as on.

Top NoteBanner, only one, in this order of priority:
- Policy file could not be trusted (warn): "A policy file was found on this computer and could not be trusted, so only official plugins will run." Action "Copy details".
- Official only by policy (info): "Your administrator allows only official plugins on this computer."
- Per-user plugins off by policy (info): "Your administrator installs the plugins on this computer. Plugins in your own plugin folder are not used."
- No licence and at least one official plugin installed (info): "Official plugins need a Pro licence." Action "Licence".

### The overview
The page has two views. It opens with the overview, on `sunken` ground: the title, the filter field "Filter plugins" and the header chip in one line, then the themes, each a band with a line under it. The name of the theme and its line stand at the left (204 wide), the plugins as cards beside them, up to three in a row. In a window with no room for two cards beside the names, the names stand above the cards.

The cards are one list with the accessible name "Installed plugins". In a theme, the plugins that need attention come first, then the order is by name. The arrow keys move over the cards, Space switches the plugin of the card, and Enter, a click or F6 opens its detail. Opening the page for one plugin, such as with "Show in Plugins", opens the detail at once.

Themes, in this order. A theme with no plugin (or none that matches the filter) has no heading. A heading is the name (group style) with the line under it (muted); it is read by a screen reader, but it cannot be chosen and the arrow keys pass it.

| Theme (`theme` in the manifest) | Heading | Line |
|---|---|---|
| `decode` | "Decode" | "Read the traffic as messages" |
| `analyse` | "Analyse" | "Look at a whole line" |
| `record` | "Record and replay" | "Keep the traffic and play it again" |
| `simulate` | "Simulate" | "Stand in for a device" |
| `remote` | "Other computers" | "Reach a second Studio" |
| none of them | "Other" | none |

Card: the plugin's name (600), a second line (12, `ink3`) and a Switch at the right. The second line is the `summary` of the manifest, else "%n protocol(s)" for a plugin with decoders, else its description, cut to two lines. A plugin that is not official has its trust line there too. A plugin in any state but On and Off has its state chip under the line, so a card with a chip is a card to read. A copy that is not used (see "Installed for" below) is its own card, directly after the copy that is used, with no Switch and always with its chip.

Trust line, one of:
- "Official"
- "Signed by <author name>"
- "Unsigned"
- "Signed by an author you have not approved"

Switch: accessible name "<plugin name>", label text "On" or "Off". It is disabled, with the row's reason as its tooltip and accessible description, in the states where the table above says the plugin cannot be switched on. Switching on a plugin in Needs your decision opens the decision dialog first. Space toggles.

Row accessible name: "<plugin name>, <trust line>, <state>", for example "Modbus fixture, Official, On".

Empty list: an EmptyState, title "No plugins are installed", text "Plugins are folders that you or your administrator put in the plugin folder. Studio does not download anything." Button "Open the plugin folder". With a filter and no match: "No plugin matches <text>."

Under the list, one row with two buttons: "Add a plugin..." and the menu button "More options". The row wraps to a second line at large text. The menu has "Import a key..." (opens "Import an author's key" below), "Open the plugin folder" (opens the per-user plugin folder in the file manager) and "Check again" (rescans; toast "Checked. <n> plugins found." with `%n`). Adding a plugin is the one thing most people come here to do, so it is a button of its own; the other three are rare and share a menu.

"Add a plugin..." opens a folder chooser with the title "Choose a plugin's folder". The host looks into the folder first, off the GUI thread, and copies nothing. The dialog "Add a plugin" (below) then shows what it found. Only when the person confirms does Studio copy the folder into the per-user plugin folder and select the new row, which is in Needs your decision. Nothing runs. Toast "Added for you only. Review it before it runs." A folder with no description file: "That folder is not a plugin. A plugin's folder holds a file named plugin.json." A plugin installed for you with exactly these files: "<plugin name> is already installed for you. Its files are the same as the ones in this folder." Both are shown in the dialog, where they cannot be confirmed.

A plugin installed for you with other files is not refused: the folder is another version of it, and the dialog offers to replace the copy (see "Add a plugin" below). This is how a plugin is upgraded, and it is the same flow for a version that is the same or older. When the person confirms, Studio switches the plugin off if it is running, waits until it has stopped, and replaces the plugin's folder with the copy. The plugin's settings, its instances and its saved data stay. The row that was there is selected. Toast "Upgraded <plugin name>. Review it before it runs." for a newer version, "Replaced <plugin name>. Review it before it runs." for the same version or an older one. The new files are a version nobody has decided about, so the plugin does not run until the person decides, and its row is in Needs your decision.

A plugin that is installed for everyone or came with Studio is not replaced for the user, as before: that copy runs, and a copy added for the user would not.

Studio never asks for administrator rights. A muted line under the buttons, with a CopyButton for the path: "To install a plugin for everyone on this computer, an administrator puts its folder in <machine plugin folder>."

When the administrator has turned per-user plugins off, "Add a plugin..." and the menu entry "Open the plugin folder" are disabled with the tooltip "Your administrator installs the plugins on this computer."

### The detail
It takes the place of the overview. "All plugins" at the top (and Escape) goes back to the card. Heading: the plugin's name in title type, then the state chip. There is no "Plugin" mark here, because everything in this dialog is a plugin.

Order, top to bottom: the heading; why and what to do; the licence report, when there is one; who made it and what it adds (the definition list, first group); "What it may do"; "What it runs"; "Used in this setup"; "Technical details" (the definition list, second group); "Recent messages". What a plugin can do to this computer comes before where its files are, because that is what a person decides on. Nothing is hidden or collapsed: all of it is one scroll away.

**Why and what to do.** A NoteBanner directly under the heading in every state but Available and Off. One sentence of why, one of what to do, and the action:

| State | Kind | Text | Actions |
|---|---|---|---|
| Starting | info | "Starting." or, after a failure, "It stopped unexpectedly. Starting again in <n> seconds (attempt <a> of 5)." (`%n`) | "Start now" |
| Stopped after a start that failed | danger | "Studio could not start it. The details say why." (Not "Starting": the host does not try again by itself.) | "Start again", "Copy details" |
| Needs your decision, first time | warn | "You have not decided whether to run this plugin." | "Review and decide" |
| Needs your decision, changed | warn | "This plugin changed since you approved it. Review it again before it runs." | "Review and decide" |
| Blocked, official only | info | "Your administrator allows only official plugins. This one is not official." | none |
| Blocked, named | info | "Your administrator has blocked this plugin." | none |
| Blocked, protection | info | "Your administrator requires more isolation than this computer can give this plugin." | "Copy details" |
| Needs more isolation, override not allowed | info | "Studio cannot keep this plugin apart from your files and other programs on this computer, so it will not run. Only your administrator can allow it." | "Copy details" |
| Needs more isolation | warn | "Studio cannot keep this plugin apart from your files and other programs on this computer, so it will not run." | "Run without isolation...", "Copy details" |
| Not used, same plugin for everyone | info | "The copy installed for everyone is used. This copy, installed for you only, is not." With a newer version here: "This copy is newer (version <version>), and it is still not used. Ask your administrator to update the copy for everyone." | "Show the copy that is used" |
| Not used, different signer | warn | "Another plugin with the same identifier is installed, <trust line>. This one, <trust line>, is not used. They are not the same plugin." | "Show the copy that is used", "Copy details" |
| Not used, reserved name | danger | "Its identifier is one that only official plugins may use, and it is not signed by Virtual Serial Studio. It will not run." | "Copy details" |
| Needs a licence | warn | The licence service's reason sentence, then "Its settings are kept, and it runs again when a licence allows it." | "Licence" |
| Stopped after failing | danger | "It stopped <n> times in 10 minutes, so Studio stopped starting it." (`%n`) or "It did not answer, so Studio stopped it." or "It sent more than it is allowed to (<limit name>), so Studio stopped it." | "Start again", "Show log" |
| Needs a newer Studio | info | "This plugin needs a newer version of Studio. This is version <version>." or "This plugin needs something this build does not have: <capability name>." | none |
| Needs an older plugin | info | "This plugin was made for an older version of Studio. Ask its author for a newer one." | none |
| Can't be used, manifest | danger | "Its description file is not valid, so Studio cannot tell what it is." | "Copy details" |
| Can't be used, signature | danger | "Its signature does not match its files. They may have been changed. Get the plugin again from its author." | "Copy details" |
| Can't be used, withdrawn | danger | "This plugin was withdrawn by Virtual Serial Studio. It will not run." | none |
| Can't be used, expired | warn | "This plugin expired on <date>. Look for a newer version." | Unofficial plugins only: "Run until Studio closes" |
| Not installed | info | "A setup uses this plugin, and it is not installed on this computer. Its parts of the setup are kept." | none |

There is never a way to run a plugin whose signature failed or that was withdrawn.

The actions are buttons in a row directly under the banner, wrapping at large text. The one that is the next step to take is a normal button: "Start now", "Review and decide", "Show the copy that is used", "Licence" and "Start again". The others are quiet: "Copy details", "Show log" and "Run without isolation...". "Run without isolation..." is never the normal button, however alone it stands, because it is the step that gives a plugin more access.

**Definition list.** Rows that have no value are left out. It is in two groups, with the heading "Technical details" over the second. The first group is "What it adds", "Description", "Version", "Made by", "Status", "Signature" and "Signing key". The second is "Fingerprint", "Expires", "Licence", "Timing", "Isolation", "Installed for" and "Folder".

| Row label | Value |
|---|---|
| "What it adds" | One line for each: "Fixture: <type name>", "Generator: <type name>", "Decoder: <type name>", "Analysis: <type name>" (a decoder of a plugin with the theme `analyse`), "Link behaviour: <type name>", "Connection: <type name>" |
| "Description" | The plugin's description |
| "Version" | `<version>` in the fixed font |
| "Made by" | `<author name>`; for an official plugin "Virtual Serial Studio" |
| "Signature" | One of the sentences below |
| "Fingerprint" | The first 16 characters of the plugin's hash in the fixed font, with a CopyButton (toast "Fingerprint copied.") |
| "Expires" | `<date>` |
| "Licence" | "Included in your licence", or the licence service's reason sentence |
| "Timing" | "Timed by Studio", "In the path of the data", or "Beside the data" (see below) |
| "Isolation" | "Full", "Partial: <what is missing>", "None on this computer", or, after the override below, "None. You allowed this on <date>." with a quiet button "Undo" |
| "Installed for" | "Everyone on this computer", "You only", or "Came with Studio" |
| "Folder" | The path in the fixed font, and under it a quiet button "Show in folder" and a CopyButton |

Signature sentences:
- Official: "Signed by Virtual Serial Studio." with the Virtual Serial Studio badge directly after it, not at the far edge.
- Third-party, approved: "Signed by <author name>. Not verified by Virtual Serial Studio."
- Signed with a key that is not on this computer: "Signed with a key that Studio does not have (<key id>), so the signature could not be checked." with a quiet button "Import the author's key...".
- Unsigned: "Not signed. Studio cannot tell who made it or whether it was changed."

A muted line under the Signature row, always: "A signature shows who made a plugin and that its files are unchanged. It does not show that the plugin is safe."

When the plugin runs with a program that is not part of it: a warn line, "Uses the <runtime name> on this computer. Those files are not covered by the signature."

Timing sentences, as a muted line under the value, which is also its accessible description. A value such as "Beside the data" means nothing to a person who has to hover to learn it:
- "Timed by Studio": "Studio carries out this plugin's rules itself, so its timing is exact and it keeps working if the plugin stops."
- "In the path of the data": "Data on a link waits for this plugin, for up to <n> microseconds each time."
- "Beside the data": "This plugin watches and acts, and data never waits for it."

**Permissions.** A section headed "What it may do", a list with one row for each permission the plugin declares: a check mark or a dash, the permission sentence, and for one the user turned down the muted word "Not allowed". The plugin's own reason, when it gives one, is a second line in quotes: "“<reason>”". One muted line under the heading, when any permission has a reason, says whose words they are: "The words in quotation marks are the plugin's own." Permission sentences:

| Permission | Sentence |
|---|---|
| `ports.read` | "See your ports and links, their state and their counters." |
| `traffic.tap` | "Read the data that passes through the ports and links you use it on." |
| `ports.write` | "Send data from the ports you use it on." |
| `topology.modify` | "Add, remove and connect ports and links." |
| `modifier.inline` | "Hold, change or drop data on the links you use it on." |
| `faults` | "Cause line errors and disconnections, and set timed replies." |
| `serial.devices` | "See the list of serial devices on this computer." |
| `serial.session` | "Use a serial device of this computer by itself: send to it, reset it and change its speed." |
| `licence.read` | "Read your licence file. The file holds your name." |
| `fs.read` | "Read files in a folder you choose." |
| `fs.write` | "Write files in a folder you choose." |
| `net.listen` | "Accept connections on <address>." With a loopback address: "Accept connections from programs on this computer, on <address>." |
| `net.outbound` | "Connect to <hosts>." |
| `process.spawn` | "Start other programs." |
| `bundle.section` | "Add a section to a support bundle. You see it and choose whether to include it." |
| `data.private` | "Keep its own files in a folder of its own." |

`traffic.tap`, `modifier.inline`, `net.listen`, `net.outbound`, `fs.write`, `serial.session` and `process.spawn` are drawn as amber rows with the warning icon. Button under the list: "Change what it may do..." (opens the decision dialog on its permissions step; disabled for a plugin an administrator installed, with the tooltip "Set by your administrator").

**Where it is used.** A section headed "Used in this setup": one row for each port or link of the open setup that an instance names in its settings, "<type name> on <port or link name>", with a quiet button "Show" that closes the page and selects it on the canvas. None: "Not used in this setup."

**Settings.** Only when the plugin declares settings of its own (not of an instance): a form built from its parameters (see "Settings forms" below).

**Log.** A disclosure "Recent messages (<n>)". A read-only fixed-font view with the accessible name "Messages from <plugin name>", the last 200 lines, each with its time. Button "Copy". Muted line: "These lines come from the plugin."

### Footer
Left: quiet "Remove plugin..." (plugins installed for you only; disabled for a plugin installed for everyone with the tooltip "Installed by your administrator", and for one that came with Studio with the tooltip "Came with Studio"). Right: "Copy details" (quiet), Close (primary).

"Remove plugin..." asks first: title "Remove <plugin name>?", text "Studio deletes the plugin's folder. Setups that use it keep their parts, which stop working until the plugin is installed again. Its saved data is kept unless you tick the box." Check box "Also delete its saved data" (off). Buttons Cancel (default), "Remove plugin" (danger).

Copy details gives the plugin id, version, state, reason code, fingerprint, signer key id, who it is installed for, isolation level and the host's message. Never file contents, never a setting marked secret.

Acceptance: every state in the tables can be shown from `FakeStudioBackend`; a state change updates the open dialog without closing it and is announced once as a polite live region; the list, the detail and the footer are reachable in that order by keyboard, and F6 moves between the list and the detail; every switch and button has a 24 px target; the dialog works at 200 percent text with the detail scrolling inside the dialog; both themes from tokens only; no string is built by joining translated fragments; no network call.

## Add a plugin (width 560)
Context `PluginInstallDialog`. Opens after "Add a plugin..." and the choice of a folder, once the host has looked into it. Modal. Initial focus and default are Cancel. Title "Add <plugin name>?"; for a folder that is not a plugin, "Add a plugin". Sub "Studio copies the folder into your own plugin folder. Nothing runs."

When the folder is another version of a plugin the user has (see "Plugins" above), the dialog replaces the copy instead of adding one. The title is "Upgrade <plugin name>?" for a newer version, "Replace <plugin name>?" for the same version with other files and "Replace <plugin name> with an older version?" for an older one. Sub "Studio stops the plugin, replaces your copy with the files in this folder and keeps its settings and saved data. A version you have not decided about does not run until you do."

Top NoteBanner:
- A plugin that can be added: what its state will be, in the sentence of the table above (for example "You have not decided whether to run this plugin."); when there is none, info "Nothing is wrong with it." For a copy that replaces the user's own, "This plugin changed since you approved it. Review it again before it runs." when the user decided about their copy.
- A copy that is not newer than the user's own: the sentence above comes second, and the banner is warn at least, never info. First line, for the same version "Your copy has the same version, <version>, with other files." and for an older one "Your copy is version <version>. This folder holds an older version."
- A plugin that cannot be used (danger): "Studio cannot add this plugin." and a second line, the sentence of the table above for its state.
- Not a plugin, already installed for you with these files, and per-user plugins off by policy (danger): the sentences of "Plugins", above, "That folder is not a plugin. A plugin's folder holds a file named plugin.json.", "<plugin name> is already installed for you. Its files are the same as the ones in this folder." and "Your administrator installs the plugins on this computer."

Body: the plugin's name, then a definition list with the rows "Version", "Your version" (only when the copy replaces the user's own), "Made by", "Signature" (the signature sentence of the detail), "Signing key" and "Fingerprint" as in the detail; rows with no value are left out. Then the line "To install it for everyone on this computer, an administrator runs this command. Studio never asks for administrator rights." and the command in a CodeBlock with a CopyButton, accessible name "Install command": `vss_cli plugin install <folder> --for-everyone` (the folder in double quotes when it has a space). When a copy for everyone is installed already, the command ends with `--replace`, so that the administrator can put this copy in its place.

Buttons: Cancel, "Add plugin" (primary, not the default). "Add plugin" is "Upgrade plugin" for a newer version and "Replace plugin" for the same version or an older one. The button is disabled when the banner is danger. Cancel copies nothing and replaces nothing.

Acceptance: Enter alone cancels; nothing is copied until the button is pressed; a copy of the user's own is replaced only by the button of this dialog, which asks the host to replace; a plugin that cannot be used cannot be confirmed; text from the manifest is plain text; the command is only text, and Studio never starts a program with more rights.

## Decide about a plugin (width 640)
Context `PluginDecisionDialog`. Opens from "Review and decide", from switching on a plugin that needs a decision, and from "Change what it may do...". Modal. Initial focus is Cancel. No button is the default except Cancel for anything but an official plugin.

Title, by trust level:
- Official: "Switch on <plugin name>?"
- Signed: "Run a plugin from <author name>?"
- Unsigned: "Run an unofficial plugin?"

Top NoteBanner:
- Official (info): "Signed by Virtual Serial Studio."
- Signed, author approved before (info): "Signed by <author name>, whose plugins you have approved before. Not verified by Virtual Serial Studio."
- Signed, author not approved (warn): "Signed by <author name>. Not verified by Virtual Serial Studio. Only run it if you know who that is."
- Unsigned (danger): "Unofficial plugin. It can do anything Studio can." Second line: "Studio cannot tell who made it or whether it was changed."

A plugin that changed after the person decided about an earlier copy adds, above the list (warn): "You allowed an earlier version of this plugin. Look at what changed before you allow this one." and, when it asks for more, "It asks for more than before:" with the new permission sentences.

Body: the plugin's name, version and fingerprint (fixed font); "What it adds" as in the detail; then the heading "It asks to:" and the permission list. A permission the plugin marks as needed is a row with a check mark and the muted word "Needed". One it marks as optional is a check box, ticked by default, that the user can untick. The amber rows are amber here too.

Isolation line, by what this computer can give:
- "Studio runs it apart from your files and other programs."
- "Studio can only partly keep it apart on this computer: <what is missing>."
- "Studio cannot keep it apart on this computer. It runs with your own access to files and the network." (official plugins only)
- For any other plugin that cannot be kept apart at all: "Studio cannot keep it apart on this computer, so it will not run here." The run button is then "Decide anyway", which stores the decision and leaves the plugin in Needs more isolation.

A plugin signed with a key that is not on this computer is decided as an unsigned plugin is: the title and the banner are the unsigned ones, with a third line in the banner, "It is signed with a key that Studio does not have (<key id>), so the signature could not be checked." and a quiet button "Import the author's key..." beside it. Approving an author is done by importing the author's key (below), never by a tick in this dialog.

Buttons: Cancel; then "Switch on" (official), "Run this plugin" (signed) or "Run anyway" (unsigned, danger role). Cancel leaves everything unchanged and the plugin off.

Acceptance: the dialog cannot be answered by Enter alone for a signed or unsigned plugin (Cancel is the default); every permission sentence is read by a screen reader with its state ("Needed", "ticked", "not ticked"); the fingerprint shown equals the one in the Plugins dialog; a decision is stored for that fingerprint only.

## Import an author's key (width 560)
Context `PluginKeyImportDialog`. Opens from "Import the author's key..." on a plugin, and from "Import a key..." in the "More options" menu under the list in Plugins. Decided by the owner: an author publishes a small public key file; the user imports it here and compares its fingerprint with what the author published; only then is the key approved. A key is never approved because it lies in a plugin's own folder.

Step 1 is a file chooser, title "Choose an author's public key file", filter "Plugin key files (*.vsskey.json)". A file that is not a key file: "That file is not a plugin key file." A key id that is already in use: "A key with the id <key id> is already approved. An id cannot change its key." or, for an official or administrator's key, "The id <key id> belongs to a key that is already on this computer."

Step 2 is the dialog. Modal. Initial focus and default are Cancel. Title "Approve the key of <author name>?". Sub "Plugins signed with this key will be shown as signed by <author name>. Not verified by Virtual Serial Studio."

Body, a definition list:

| Row label | Value |
|---|---|
| "Author" | `<author name>`, plain text as the file gives it |
| "Key id" | `<key id>` in the fixed font |
| "Fingerprint" | Sixteen hex characters in groups of four, in the fixed font at the large size, with a CopyButton (toast "Fingerprint copied.") |
| "File" | The path in the fixed font |

Under the list, a NoteBanner (warn): "Compare the fingerprint with the one the author published, on their website or in a message from them. If they differ, do not approve the key."

When the file was chosen from inside a plugin's folder, a second NoteBanner (warn): "This key file came with the plugin. Anyone who changed the plugin could have changed this file too, so compare the fingerprint with one from somewhere else."

Check box "The fingerprint is the one the author published" (off). "Approve this key" (primary role, not the default) is disabled until it is ticked. Buttons: Cancel, "Approve this key".

Afterwards: toast "The key of <author name> is approved." Plugins signed with it are checked again at once; one whose signature holds becomes "Signed by <author name>" and still needs its own decision before it runs. One whose signature does not hold with the key becomes Can't be used, with the signature sentence.

The detail of a signed third-party plugin gains a row "Signing key": "<key id>, approved on <date>" with a quiet button "Remove this key...". Removing asks first: title "Remove the key of <author name>?", text "Plugins signed with this key stop running and ask again.", buttons Cancel (default), "Remove key" (danger).

Studio never opens this dialog by itself, never fills in the tick, and never looks for key files in plugin folders.

Acceptance: the dialog cannot be answered by Enter alone; the fingerprint is read by a screen reader character by character, in its groups; a key file with a control character or a direction mark in the name is refused; the second banner appears exactly when the chosen file lies inside a plugin root; approving a key never switches a plugin on.

## Run a plugin without isolation (width 520)
Context `PluginNoIsolationDialog`. Opens from "Run without isolation...". Modal. Initial focus and default are Cancel. It is offered only where `docs/plugins.md`, section 9.2, allows the override: Studio installed for one user, or an administrator's policy that allows it.

Title "Run <plugin name> without isolation?". NoteBanner (danger): "It will run with your own access to your files, the network and other programs." For an unsigned plugin, a second line: "Studio cannot tell who made it or whether it was changed."

Body: the plugin's name, version and fingerprint (fixed font), then "This applies to this version of this plugin only. A changed plugin asks again."

Check box "I understand that Studio is not keeping this plugin apart" (off). "Run without isolation" (danger role) is disabled until it is ticked. Buttons: Cancel, "Run without isolation".

Afterwards the Isolation row says so and offers Undo, and the plugin's row and every part it provides carry the trust line unchanged; nothing presents the plugin as safer than it is.

Acceptance: the dialog cannot be answered by Enter alone; it is never shown on an install for everyone without the policy; the override is stored for that fingerprint only and Undo removes it and stops the plugin; a screen reader hears the banner before the buttons.

## A plugin shows a code (width 480)
Context `PluginSecretDialog`. Opens when a running plugin hands Studio a secret to show, such as a pairing code or a one-time password (`secret.show`, `libs/vss_plugin_host/include/vss/plugin/host/secret_point.hpp`). Modal to the main window. Initial focus and default are Close. Studio shows the secret once and keeps it nowhere: not in the log, not in a snapshot, not in a setting, not in a support bundle.

Title "Code from a plugin". Sub (Studio's own words): "<plugin name> asks you to read this." with the plugin's name from its manifest, as plain text. Under it, smaller, the plugin's id.

Body, in this order:
- A box with a border and the heading "The plugin says" that sets the plugin's words apart from Studio's:
  - the plugin's label for the code (plain text, body font, at most 64 bytes), for example "Pairing code";
  - the code itself, in the fixed font at the large size, selectable with the mouse and the keyboard, never rich text and never a link. A long code wraps; nothing is cut. The accessible name is the label, and the accessible description is the code with a space between the characters, so that a screen reader reads it one character at a time.
- A countdown line: "Good for <time>." with the time as "4 min 30 s", "5 min" or "45 s". It changes once a second. It is announced as a polite live region at a minute, at 30 seconds, at 10 seconds and at the end, not every second. At zero the code is removed from the dialog, Copy is disabled, and the line says "This code is no longer good. Ask the plugin for a new one."
- A muted line: "Studio does not keep this code. Only give it to someone you mean to."

Buttons: "Copy" (quiet) puts the code on the clipboard and changes to "Copied" for two seconds; nothing else ever copies it. "Close" (primary, default). Close, Escape and the window's close button all do the same.

What the plugin is told. Seen: the dialog was on the screen and the person pressed Copy, or closed it (Close, Escape, the window's button), while the code was still shown. Not seen: the dialog could not be shown, Studio is closing, or the time ran out before the person did anything. The code is removed from memory when the dialog closes or its time runs out.

Two plugins at once: the second dialog waits until the first is closed, and Studio shows one such dialog at a time. A code's time counts from the moment the plugin asked, so a code whose time ran out while it waited is not shown, and the plugin is told it was not seen.

Acceptance: the dialog works at 200 percent text; a screen reader reads the plugin's name, then "The plugin says", the label and the code, then the buttons; a label or code with markup, direction marks or control characters is shown as plain text and never as markup.

## A plugin asks for a control session (width 560)
Context `PluginControlDialog`. Opens when a running plugin asks Studio's remote control for a session on someone's behalf (`control.session.request`, `docs/plugins.md`, section 7.7). Modal to the main window. Initial focus and default are Refuse. Closing the dialog, Escape and the window's close button are Refuse. Nothing is remembered: every session asks.

Title "Allow remote control?". Sub "<plugin name> asks to use this computer's ports for another computer."

Body, in this order:
- "It says the other computer is: <peer>", the plugin's own text, or "It did not say which computer." when it gave none.
- When the plugin gave a reason, a box with a border and the heading "The plugin's own words", holding the reason in quotation marks.
- The heading "It asks to be allowed to:" and one row for each scope, with one sentence (a scope that appears twice is shown once):

| Scope | Sentence |
|---|---|
| `monitor` | "See the ports, links and their state" |
| `monitor.data` | "See the bytes that pass through the ports" |
| `control.ports` | "Add, change and remove ports and links" |
| `control.data` | "Send bytes into the ports" |
| `control.faults` | "Cause faults on ports and links" |
| `control.apply` | "Apply a whole setup" |
| `record` | "Start and stop recordings" |
| any other name | "<scope>. Studio does not describe this one." |

  `monitor.data`, `control.data`, `record` and a scope Studio does not describe are drawn as amber rows with the warning icon, with the accessible description "This lets the other side see or send data." Studio draws `record` amber as well as the two data scopes, because a recording is the data. When any row is amber, a warn banner follows the list: "The other computer can read or write what your ports carry."
- "This lasts <n> hour(s), or until the plugin stops. You are asked again each time." The time is the request's `token_life` in whole hours, or in minutes when it is not a whole number of hours.

Buttons: "Refuse" (default), "Allow" (primary, not the default). The dialog cannot be answered by Enter alone on Allow.

What the plugin is told: Allow is yes. Refuse, close, Escape, a plugin that stopped first and a Studio that is closing are all no.

Two plugins at once: the second dialog waits until the first is answered. A request that waited more than two minutes is answered no without being shown, because the plugin has stopped waiting.

Acceptance: the dialog works at 200 percent text; a screen reader reads the title, the sub, the two lines of the plugin's own, then every scope row, then the buttons; the amber rows carry the warning icon and the description above, never colour alone.

## What a plugin runs (in the detail)
Context `PluginsDialog`. A section headed "What it runs", between the permissions and "Used in this setup", for a plugin whose description declares extension points. It lists the instances Studio asks the plugin for, which are kept by plugin id in Studio's own settings (the file `plugin-instances.json` in Studio's folder) so that they come back at the next start. They are not in the setup file: the setup schema does not change. An instance names its ports by name inside its settings; there is no other binding to the setup yet.

- None yet: the muted line "Nothing is set up yet." That line is said only when something can be set up from here. A plugin that has a point that a panel manages says "Open <panel title> to set it up." instead (`<panel title>` is the title of the first such panel, as plain text).
- One row for each instance: the name of its extension point from the description (plain text), its state in words on the right, and a quiet button "Remove" (accessible name "Remove <point name>"). An instance that a panel made (`transient`) has the quiet button "Stop" (accessible name "Stop <point name>") and, under its row, the muted line "Started from the panel <panel title>. It is not saved with the setup." Both buttons call `remove_instance`. States: "Not running" (the plugin is not running; the instance is kept), "Waiting", "Starting", "Running", "Stopping", "Refused".
- A refused instance shows Studio's sentence under its row (muted): "The plugin does not offer this." (the description has no such point), "The plugin allows no more of these.", "The plugin did not answer." or "The plugin turned it down."; and when the plugin gave a reason of its own, "The plugin says: “<reason>”" as plain text.
- While the plugin still has older settings than the ones set, the muted line "Sending the new settings".
- A quiet button "Add..." opens a menu with one entry for each extension point of the plugin that no panel manages. A point with the key `panel` in the manifest is not in the menu: its panel makes its instances. When every point of the plugin is managed by a panel, the button is not shown. An entry is disabled when the plugin allows no more of that point (tooltip "The plugin allows no more of these.") and when the point has a setting with no default that Studio cannot ask for yet, which is a secret (tooltip "This needs settings that Studio cannot ask for yet."). Adding makes the instance with the next free number and the default settings, and calls the service with the whole new list. The button is disabled for a plugin that cannot be used, needs a newer Studio, is blocked or is not used. When it is disabled for any other reason, because no entry can be chosen, a muted caption under it says why: "Nothing can be added from here yet. Everything this plugin adds needs a secret, and Studio cannot ask for that yet." or "The plugin allows no more of what it adds.".
- A point with a setting that has no default asks for it first, in the dialog "Add <point name>" below: a line of text for text, a duration and bytes, a combo box of the ports and links for a port or a link, and the controls of "Settings forms" for a check box, a number and a choice. Those controls start with a value, so Add can be pressed at once when they are all there is. The values leave as text and the backend gives each the type the description declares before it is checked. A path with no default is asked with a line of text and the button "Browse..." (accessible name "Browse for <label>"), which opens the system's file or folder dialog as the setting's `kind` and `access` say. A setting that has no default and says `"required": false` is not asked for here, and it does not stop the point from being added; the Add sheet of a fixture type draws it (see the toolbox tile, below). A point with a secret that has no default cannot be added from the page yet: its entry in the menu is disabled with the tooltip "This needs settings that Studio cannot ask for yet.". Forms for changing an instance's settings afterwards are not part of this release: `Settings forms`, below, are the design.

### Support bundle sections
A plugin that declares sections for the support bundle is answered when it sends `bundle.result`, so that nothing is refused as an unknown message. The support bundle dialog does not ask a plugin for a section in this release: nothing is added to a bundle from a plugin, and no row for one is shown.

### What it found (decoders)
Context `PluginsDialog`. Under the row of each running instance of a decoder, a section headed "What it found": a plain table of the newest frames and triggers the decoder handed Studio, newest first, at most 300 rows. Columns: "Time" (seconds on the hub's clock, for example "12.345 s"), "Place", "Direction" ("Received" or "Sent"), "What" (a frame's summary; a trigger's text) and "Kind" (a frame: its message name; a trigger: "Framing", "Unknown type", "Unknown value", "Check", "Length", "Timeout", "Sequence", "Contention", "Line error", "Decoder lost", or for a custom one the plugin's own code). The table is read only, has the accessible name "What <point name> found", and is reachable by keyboard.

Every text in a row is the plugin's own: plain text, never rich text, with control characters and direction marks removed. A muted line under the heading says "These words come from the plugin." With nothing yet: "Nothing found yet." When the store has dropped or refused anything, a muted line: "Left out: <n> dropped to stay within the limits, <n> refused, <n> over the rate limit." (only the counts that are not zero). When more than 300 rows are held: "Showing the newest 300 of <n>."

The table is refreshed about four times a second while it is on the screen, from the instance's store (which the decoder fills; the page never touches the plugin's threads). The store keeps what it holds for as long as the plugin is installed. A trigger has a kind and no severity in the plugin API, so the table shows none.

The places a decoder reads come from its settings: a setting of type `port`, `link` or `place` (one name, or a list of names when the manifest says `multiple`), and the keys `places`, `place` and `port` for a setting the manifest does not declare, such as the `place` that Studio adds. There is no binding in the setup file yet.

### Add <point name> (width 520)
Context `PluginInstanceDialog`. Opens from an entry of the "Add..." menu whose extension point has settings to ask for. Modal. Title "Add <point name>". Sub "<plugin name> needs these settings first."

One row for each setting that has no default and is text: the plugin's label (plain text), then the field, then the plugin's help text as a muted line. A setting of type `port`, `link` or `place` (or a text setting named `port` or `place`) is an editable combo box of the names of the ports and links in the setup, with nothing chosen at first; the same setting with `multiple` in the manifest is a list of the same names with a check box on each, and nothing ticked at first, and no more can be ticked than `max_items`; a path is a line of text with "Browse..."; any other is a line of text. The value of a `multiple` setting leaves the dialog as the text of a JSON array of the names, such as `["COM3","COM4"]`; a plain name that is not an array is one place, even when it has a comma in it. The label is the field's accessible name and the help its accessible description. A muted line under the rows: "These words come from the plugin."

Buttons: Cancel, "Add" (primary). "Add" is disabled until every field has a value (a list of places needs one ticked). Nothing is made if the person cancels. Studio checks what was given against the plugin's description (type, length, plain text); a value it refuses makes no instance.

Acceptance: every row and button is reachable by keyboard in the order of the page; the state words are text, never colour alone; the section reads as a list.

## What a plugin said of its licence
Context `PluginsDialog`. An official plugin checks the licence itself and tells Studio what it found (`licence.report`, reason as the licence library names it, `ok` when it accepted). When the reason is not `ok`, the detail shows a warn banner under the banner for the state, near the top, where a disagreement is seen: "This plugin did not accept the licence: <sentence>", where the sentence is the one the Licence page already shows for that reason, never text from the plugin. When Studio's own check found the licence fine and the plugin's row does not say it needs one, the banner adds: "Studio and the plugin disagree. Check that Studio and the plugin are both up to date."

## Plugins that record, and the places they may use
A plugin that was granted `traffic.tap` and asks Studio to record names the places it wants by name: a port by its name as the Ports list shows it, and a link by the names of its ends, "<first end> - <second end>" (several ends on one side are joined by "+"). A name Studio does not know is refused, and the plugin is told so. Studio publishes the table of names, with each port's line settings and control lines, from the GUI thread whenever the ports or links change, so that nothing the plugin does waits on the GUI. The "Recording" chip in the status bar shows while one runs.

## Toolbox (Advanced mode)
Context `Toolbox`, extending `screens/07-canvas-editor.md`. A third group under **Ports** and **Bundles**, with the group label **Plugins**. The group is absent when it would be empty. One tile for each fixture type of each plugin that is installed and on, ordered by plugin name, then type name.

A tile is the same 64 by 56 tile: the fixture icon, the type's name as its label (it wraps, as `07-canvas-editor.md` says), and the **plugin mark**: the `plugin` icon from `IconProvider`, 12 px, in the tile's top right corner, in `ink3`. The mark is a shape, so it reads without colour.

- Accessible name: "<type name>, plugin". Accessible description: "Fixture from the plugin <plugin name>. <trust line>." then the type's description.
- Tooltip, three lines: the type's name; "From the plugin <plugin name>"; the trust line.
- Enter, Space or a double-click opens the Add sheet as for a built-in fixture, and a drag onto the canvas opens it at the drop point. Only an enabled tile can be dragged; a disabled tile stays focusable and its reason stays in the tooltip. A type that can no longer be placed when the tile is dropped says so in the status line and adds nothing. The sheet is titled "Add <type name>", with the type's settings form under the usual fields and the muted line "Provided by the plugin <plugin name> (<trust line>)." A type that asks for one place (a setting of type `port`, `link` or `place` that is not `multiple`, or a text setting called `port` or `place`) and other settings it can draw is placed: the port is the slot's port, and under the name the sheet shows "Settings" with a control for each other setting, the ones with no default first (a path has "Browse..."), and the muted line "These words come from the plugin." "Add" is disabled until each setting with no default has a value. A setting with no default that the plugin says can be left out (`"required": false`) is listed after the ones that must be given, in the manifest's order among the settings that have a default. Its label ends with " (optional)", which is also part of its accessible name, and it starts empty (a path has "Browse..."). A field left empty sends the plugin no value, and "Add" does not wait for it. The sheet draws such a setting only for a path, text, bytes, a port or a link. A check box, a number, a choice, a duration and a secret with no default are not drawn, because the first three always hold a value. When the person turned down `fs.read` for the plugin (or `fs.write`, for a path that is written), the sheet says so once a path is chosen: "<plugin> is not allowed to read files, so it will turn down what you choose here. To change that, open Plugins and choose "Change what it may do..."." "Add" stays on, and the plugin gives its own reason on the Plugins page. What was chosen is kept in the port's `params` in the setup, so opening the setup asks the plugin for the same instance. A part panel-managed (`panel` in the manifest) has no tile.

Recommendation, and the rule: **hide what the user switched off or cannot switch on; show disabled, with the reason, what the user switched on and cannot use right now.**

| Plugin state | Tile | Reason, as accessible description and, under the type's name, as tooltip |
|---|---|---|
| Available | Enabled | none |
| Starting | Disabled | "<plugin name> is starting." |
| Needs a licence | Disabled | The licence service's reason sentence |
| Stopped after failing | Disabled | "<plugin name> has stopped. Open Plugins to start it again." |
| Off, Needs your decision, Blocked, Needs a newer Studio, Can't be used, Not installed | Hidden | |

Why: a tile for a plugin the user never switched on, or was told they may not run, is clutter and an advertisement; the Plugins dialog is where those are explained. A tile that was there yesterday and is gone today, because a licence ended or the plugin crashed, looks like a fault in Studio, so it stays, disabled, and says why. This is the rule of `08-engine-gaps.md` (never hidden without a reason once the user has it), applied to what the user has chosen to have.

A disabled tile still takes focus, so its reason can be read, and its context menu has "Show in Plugins". In the command palette, a hidden type is absent and a disabled type is listed with its reason, as "Needs Advanced mode" items are.

Generators and link behaviours from plugins are not toolbox tiles: they are added from a port's or a link's menu ("Add a generator", "Add a link behaviour"), where the same rule applies to the plugin entries, under a separator and the heading "Plugins".

Acceptance: switching a plugin off removes its tiles at once, and on returns them, without restarting; a disabled tile's reason is announced; the group label follows the group; the rail's keyboard order is Ports, Bundles, Plugins.

## A plugin's parts on the canvas and in the lists
Context `PluginMark`. Anything a plugin provides carries the plugin mark and says whose it is.

- **Canvas node of a plugin fixture**: the fixture card with the plugin mark beside its icon, and under the name the line "<type name>" (12, `ink3`). StatusChip "Fixture" as for any fixture.
- **Link with a link behaviour**: the plugin mark at the middle of the link. Accessible name of the link gains ", with <type name> from <plugin name>".
- **Ports list and Inspector**: a row "Provided by" with "<type name>, from the plugin <plugin name> (<trust line>)" and the plugin's state chip; a quiet button "Show in Plugins".
- The context menu of each gains "Show in Plugins".

### When a file the part needs is missing
A fixture whose settings name a file or a folder (a path setting) that is missing or cannot be read while its plugin runs is drawn as a part whose plugin is not available: the chip "File missing" in place of "Fixture", the accessible name "<port name>, <type name>, file missing", and in the Inspector a warn NoteBanner "The file <path> that this fixture needs is missing or cannot be read. The port stays open and sends nothing until it can. Remove the port and add the fixture again to choose another file." (a folder: "The folder <path> ... another folder."). Nothing is removed and the setup is not changed. The check is repeated about every two seconds at most.

### When the plugin is not available
The setup is never changed and nothing is removed. The port stays a port: it keeps its name, its place on the canvas, its links, its settings and its plugin settings. It stays open as a plain fixture that says nothing, so the programs and links around it keep working.

- The node is drawn in the disabled style (the tokens that disabled controls use) with the chip "Plugin not available" (neutral, hollow) in place of "Fixture". Accessible name: "<port name>, <type name>, plugin not available".
- The Inspector shows a NoteBanner with the reason and the action from this table:

| Plugin state | Kind | Text | Action |
|---|---|---|---|
| Off | info | "This fixture comes from the plugin <plugin name>, which is switched off. The port stays open and sends nothing." | "Switch on" |
| Needs your decision | warn | "This fixture comes from the plugin <plugin name>, which is waiting for your decision. The port stays open and sends nothing." | "Review and decide" |
| Blocked | info | "This fixture comes from the plugin <plugin name>, which your administrator has blocked. The port stays open and sends nothing." | "Show in Plugins" |
| Needs a licence | warn | "This fixture comes from the plugin <plugin name>. " then the licence service's reason sentence, then " The port stays open and sends nothing." (one string with a placeholder for the sentence) | "Licence" |
| Stopped after failing, fixed replies | warn | "The plugin <plugin name> has stopped. This fixture still sends its fixed replies. Anything the plugin worked out itself has stopped." | "Start again" |
| Stopped after failing, no fixed replies | danger | "The plugin <plugin name> has stopped, so this fixture sends nothing." | "Start again" |
| Needs a newer Studio, Can't be used | info | "This fixture comes from the plugin <plugin name>, which cannot run in this version of Studio. The port stays open and sends nothing." | "Show in Plugins" |
| Not installed | info | "This fixture needs the plugin <plugin name>, which is not installed on this computer. The port stays open and sends nothing." | "Show in Plugins" |

- The fixture's plugin settings are shown read-only, with the muted line "These settings are kept. They apply again when the plugin is available."
- A link behaviour whose plugin is not available: the link passes data unchanged, the plugin mark on it is drawn in the disabled style, and the Inspector says "The link behaviour <type name> is not running, so data on this link passes unchanged." with the same action. If the behaviour was set to stop data when the plugin does not answer: "…so data on this link is being dropped." and the link shows its fault state.
- A generator whose plugin is not available stops. The Inspector says "The generator <type name> is not running."

**Opening a setup.** Info NoteBanner at the top of the window, in the place of the Licence notices and below them, once for each file opened: "This setup uses plugins that are not available: <names>. Those parts are kept and do not run." Action "Plugins", "Dismiss". When every one is an official plugin missing only a licence, the Licence screens' banner is shown instead, and not both.

**Saving.** Saving keeps every plugin part exactly as it was read, whether or not the plugin is installed: the type, the plugin's id and the settings. Studio never offers to remove them and never removes them on save. A setup made on a computer with a plugin opens on one without it, and opens again, unchanged, on the first.

The plugin part is written in the setup file itself, as a list named `plugins` on the port or the link (decision 13 of `docs/plugins.md`, section 7.8). There is no second file.

**Removing.** The user can remove such a port or behaviour like any other. Nothing else removes it.

When the plugin becomes available again, its parts start again with their kept settings, without a prompt, and a toast says "<plugin name> is available. <n> parts of this setup are running again." (`%n`; "1 part of this setup is running again.").

Acceptance: a setup with a fixture from each unavailable state opens, shows the right chip and banner, saves, and reads back byte for byte the same; no state removes or renames a port; a screen reader hears the state on the node; the disabled style still meets the contrast rule for text.

## Settings forms
Context `PluginSettingsForm`. One generic form builds every plugin's settings from the parameters its description file declares (`docs/plugins.md`, section 7.8). Plugin code never draws anything.

- One row for each parameter, in the declared order: its label, its control, its unit, and its help text as a muted line. The label is the control's accessible name; the unit is part of it ("Reply delay, milliseconds").
- Controls by type: check box; spin box; combo box; line edit; hex field; a spin box with a unit; a choice among existing ports or links; a path field with "Browse..."; a hidden field with a "Show" toggle for a secret.
- A value outside its limits marks the field `invalid` with the muted line "Enter a value from <min> to <max>." or "Use at most <n> characters." (`%n`) or "Use hexadecimal bytes, such as 02 31 03."
- A value the plugin turns down keeps the old value and shows the plugin's reason under the field: "The plugin says: “<reason>”".
- Buttons, where the form is its own dialog: "Restore defaults" (quiet), Cancel, "Apply" (primary).

Acceptance: a form of every parameter type is reachable and operable by keyboard alone, in both themes, at 200 percent text; each control has a 24 px target and a visible focus ring; no plugin text is interpreted as rich text.

## Plugin notices (main window)
Context `PluginNotice`. NoteBanners at the top of the window, in the same place as the Licence notices and below them. One at a time. Never modal, never taking focus, announced politely, once.

| Event | Kind | Text | Actions |
|---|---|---|---|
| A plugin that is used in this setup stopped after failing | warn | "The plugin <plugin name> has stopped. Parts of this setup that use it are not running." | "Plugins", "Start again", "Dismiss" |
| A link behaviour did not answer in time, passing | warn | "<plugin name> did not answer in time. Data on <link name> is passing unchanged." | "Plugins", "Reset", "Dismiss" |
| A link behaviour did not answer in time, dropping | danger | "<plugin name> did not answer in time. Data on <link name> is being dropped." | "Plugins", "Reset", "Dismiss" |
| A plugin was withdrawn while it ran | warn | "<plugin name> was withdrawn by Virtual Serial Studio and has been stopped." | "Plugins", "Dismiss" |
| A new plugin was found | info | "A new plugin was found: <plugin name>. It will not run until you decide." | "Review and decide", "Dismiss" |
| A plugin changed | warn | "<plugin name> changed since you approved it and has been stopped." | "Review and decide", "Dismiss" |

Status bar, after an action: "<plugin name> is on.", "<plugin name> is off.", "<plugin name> started again."

## Panels
Context `PluginPanel`, in a dock. Design: `docs/plugins.md` section 7.10; messages: `docs/plugin-api-reference.md`, "Panels". A plugin that declares `contributes.panels` has a tab for each panel in the bottom group, beside the Monitor. The plugin sends its whole view as data. Studio draws it with its own widgets and sends what the person does back. Studio never changes a value itself: the plugin owns the state and sends a new view.

**The tab.** Titled with the panel's title (plain text). There can be one only while its plugin is available (Available state). It shows while something feeds it: a part of the plugin is in the setup or was started by a panel (a plugin that adds no parts always feeds its panels). It opens behind the front tab, and goes with the last part, unless it is the tab in front. What the user does wins: a tab that was closed stays closed, and one that was opened while nothing feeds it stays open, both also in the next run (`ui/panelsClosed`, `ui/panelsOpened`). It is an Advanced pane like the Log: a View, Panes entry with the panel's title (checkable, and found by Search actions), hidden in Simple mode and shown again, as checked, in Advanced. Choosing the entry opens the tab and sends `panel.open`; closing it sends `panel.close`. The tab is tabbed with the Monitor, can be moved like any pane, and is saved with the layout under the name `pluginPanelDock_<plugin id>_<panel id>`; a layout that names a panel whose plugin is not there is applied without it, and the panel is open again when the plugin is seen. Reset layout puts the tabs back in the bottom group and shows only those that something feeds. When the plugin stops, its tab and its View entry go.

**The button "Panels".** After the last tab of the bottom group, with a plus sign, in Advanced mode while there is at least one panel. While the bottom group has no tabs it is in the status bar, before "Setup ready". A menu: every panel with a check mark for those that have a tab, under the names of the themes. Accessible name "Panels of plugins".

**The page.** A heading row: the panel's title and, beside it in muted text, "From <plugin name>". The panel's description under it, muted. A note banner (warn) "<plugin name> is not running, so this panel is off. Open Plugins to start it." while the plugin is not available, and (info) "Waiting for <plugin name> to show this panel." before the first view. The content scrolls. At the bottom, outside the scroll: a progress bar (when the view has `progress`) and the status line (`status`).

The items that share a `group` are drawn together under the group's name in a group frame, in the order of the first item of each group; the items with no group come first, without a frame. In a group: controls, then lists, then notes, then the actions in a row that wraps.

| Item | Drawn as |
|---|---|
| `bool` | Check box with the label as its text |
| `int`, `number` | Label above a spin box, with the unit as its suffix; bounds and step from the view |
| `text` | Label above a line edit; at most `max_length` characters |
| `choice` | Label above a combo box of the options' labels |
| `place` | Label above a combo box of the ports and links, with "Not chosen" first; the kinds the control names |
| `places` | Label above a list of the ports and links with a check box on each |
| `path` | Label above a line edit and the button "Browse..." (accessible name "Browse for <label>") |
| list | Label above a table of its columns and rows, one row selectable. With no row, the list's `empty` text in its place |
| note | Muted caption (the note's label) above the text, selectable, in the fixed font when `mono` |
| action | Button: `primary` filled, `quiet` quiet, `danger` danger, none secondary |

Every text from the plugin (labels, help, cells, notes, status, the title) is plain text with control and direction characters removed, and a note keeps its line breaks. The label is the widget's accessible name and the help its accessible description. Every target is at least 24 px, and the page works in both themes and at 200 percent.

**What the person does.**

- Changing a control sends `change` with the control's id and its value: a boolean, a whole number (`int`), a number, text, a text (`choice`, `place`, `path`), or a list of names (`places`). A check box, a choice, a place and a path send at once. A text and a number send once the person stops for 400 ms, or leaves the field, or presses an action (the changes that wait go first).
- Choosing a row of a list sends `select` with the list's id and the row's id.
- An action sends `action` with its id. With a `row` list it works on the list's selected row, sends that row's id in `row`, and is disabled (tooltip "Choose a row of the list first.") while no row is selected. With `confirm` it first asks, in a dialog with the action's label as its title, the plugin's text as its body, Cancel as the default and the action's label as the other button (red for `danger`). With `ask` it asks one question before it sends: a line of text in a small dialog, or the file or folder dialog for a path; the answer is the `value`; cancelling sends nothing. The confirmation comes first.
- Choosing an entry that a panel adds to the menu of a port or a link sends `place` (see below).

**Updating.** A new view of the same shape (the same items, in the same groups, with the same types) changes the widgets in place: a half-typed value, the focus, the selection and the scroll position stay. A value that is being typed is not replaced until it has been sent. A view of another shape draws the page again, and the focus goes back to the item with the same id.

**Entries in the menus of ports and links.** In Advanced mode, the menu of a port (Ports list, canvas, a monitor link's watched port) and of a link (canvas, in and out of edit mode) gains one entry for each `place_actions` entry of each available plugin's panels whose `kinds` fit (a port or a link; `any` fits both), after "Open in monitor" and "Decode as...". The label is the plugin's (plain text), the tooltip "From the plugin <plugin name>". Choosing it opens the panel's tab, as the View entry does, and sends `place` with the entry's id and a list that holds the name of the port, or of the link as the plugins name a link ("<first end> - <second end>"). The panels of a plugin with the theme `decode` have an entry only where that plugin decodes the port or link. The panels of a plugin with the theme `analyse` have none in the menu of a port: "Analyse" leads to them.

**Tools of a whole line.** A plugin with the theme `analyse` is switched, not decoded with. Two places switch it, and both show the same state.

- *The strip of the panel*, the first row of each of the plugin's panels: the combo "Port or link" (a place where the tool is on ends ", on"), a Switch under the tool's name with "On" or "Off" beside it, the first three settings of the tool that are a choice or a time, each with its label above, a button "More settings" for the others, and the actions of the panel at the right. A changed setting starts the tool again with it. With no such setting the button reads "Settings...". Both are disabled while the tool is off, with the tooltip "Switch it on to change its settings." Under the row, muted and only when there is something to say: "Off. Switch it on to look at the traffic on <place>.", "Starting.", "The plugin refused to start it." or the reason why the plugin cannot be used. The combo starts at a place where the tool is on, then at one that is decoded, then at the first. Changing the combo sends the panel's `place` event.
- *The finding.* A note of the kind `finding` is a card (268 wide, `sunken`) at the left of the lists, with its label as the heading and the status line of the view at its foot. In a narrow tab it stands above the lists. The tab ends with the `badge` of the view, such as "Bus health, 1 finding".
- *The submenu "Analyse"* in the menu of a port, after "Decode as...": one checkable entry for each tool, with a second line that says what it found while it is on ("On. Device 33 is the one to look at") and else what it is for, disabled with its reason as the tooltip when the plugin cannot be used, then a separator and "Open the <tool> panel" for each tool that is on.

A tool with a setting for the protocol starts with the protocol that the place is decoded as. Switching a tool on opens its panel, and the status bar says "<tool> is on for <place>."

**From the Plugins page.** The plugin's detail has a section "Panels" with a button "Open <panel title>" for each panel. It is disabled, with the tooltip "Switch the plugin on to open its panel.", while the plugin is not available. Pressing it closes the page and opens the tab.

**Chip.** See "A plugin is reading traffic".

Acceptance: a view with a control of every type, two groups, a list, a note and an action of each role is drawn in both themes and at 200 percent text with every control reachable by Tab, named, and 24 px high at least; an in-place update keeps what the person was typing; closing the tab sends `panel.close` once; no plugin text is read as rich text.

## A plugin is reading traffic (status bar)
Context `PluginTrafficChip`. While any plugin records, plays or reads the data of a port or link, a StatusChip in the status bar, left of the edition chip: "Recording" (warn, filled dot) for a recording, "Playing" (neutral, filled dot) while a panel says its plugin plays a recording back, "Reading data" (neutral, filled dot) for a live view. It is a button. The readers are what the host reports (`readers` of the snapshot) and one for each panel of an available plugin whose latest view has `activity` `recording` or `playing`. When exactly one panel is the source, the chip opens that panel's tab (switching to Advanced mode if needed) and its accessible name is "<plugin name> is recording. Open its panel." or "<plugin name> is playing a recording. Open its panel."; for any other source it opens Plugins. Accessible name: "<plugin name> is recording data on <n> ports. Open Plugins." (`%n`; "on 1 port") or "<plugin name> is reading data on <n> ports. Open Plugins." With more than one plugin: "<n> plugins are reading data. Open Plugins." The chip is there for as long as the reading goes on and cannot be dismissed. Data is never read by a plugin without it.

## New assets and components
- Icon `plugin` in `docs/gui-design/icons/` (a puzzle piece outline in the set's stroke style), loaded through `IconProvider`. To be drawn with the first GUI slice.
- No new component: StatusChip, Switch, NoteBanner, EmptyState and the definition list are reused. The chip kinds used are those `04-components.md` already has.

## Accessibility notes for all of the above
Chips and marks carry text or shape, never colour alone. State changes are polite live regions and are announced once. Initial focus: the list in Plugins, Cancel in the decision dialog and in "Remove <plugin name>?". All of it works in both themes from tokens only, with icons from `IconProvider`, targets of at least 24 px, a visible focus ring, and 200 percent text.
