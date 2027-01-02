# The plugin framework (design)

Status: **reviewed**. The owner went through this design on 13 November 2026. Section 17 records each decision
and lists what is still open. Part of it is built: the checks, the plugin host, the sandbox on Windows and the Plugins
page. See [What is built](#what-is-built) for what runs and what does not. It builds on the decisions in
[Editions, licensing and plugins](editions.md) and on the protocol of [the per-user agent](agent.md), and it does not
repeat them.

## What is built

Studio runs plugins. The checks that come before a plugin runs are a library, `libs/vss_plugin`. The plugin host,
`libs/vss_plugin_host`, starts each installed plugin that may run as a process of its own, keeps it running and stops
it. The window has a Plugins page (**Tools, Plugins...**), and `vss_cli plugin run <id>` runs one plugin from a command
line. Each of these has tests. **The four official plugins are in the Pro release 1.0.0-beta.9**, a pre-release that
has files for Windows and Linux. They are Diagnostics and replay (section 19), Protocol decoding and triggers (section
20), Remote control and monitoring ([remote control](remote-control.md)) and Advanced fixture, a scripted device for a bench. Nine more are planned
for Pro 1.0.0 ([what they do](pro/more-plugins.md)), and most of them are decoders of section 20.6. A plugin that someone else writes runs the same way, after the user decides about it.

The ways in for a user:

- **The window.** The Plugins page lists the plugins on this computer with their trust line, state and a switch. It asks
  before a plugin runs, shows what the plugin may do and how far this computer keeps it apart, and shows its status and
  messages as plain text. Plugins also appear in the Advanced toolbox and on the canvas, in the status bar and in
  notices. Studio stops the plugins, each asked first, when it closes.
- **`vss_cli plugin list`, `verify`, `install` and `remove`.** They read the plugin folders, check a plugin and put one
  on the computer or take it off. They run nothing from a plugin.
- **`vss_cli plugin run <id>`.** It runs one installed plugin under the plugin host and prints each change of its state
  and each line of its output. It makes no decision about trust: a plugin that needs one is not run, and the command
  says to decide in Studio. `--instance <kind>:<type>[=<params>]` makes an instance of an extension point from the
  command line.
- **A setup file.** A port or a link may name the plugins it needs (`plugins`). Studio checks the list when it reads
  the setup and never needs the plugin to do so.

`libs/vss_plugin` is the library of checks.

| Part | File in `libs/vss_plugin/src` | Used by |
|---|---|---|
| The manifest reader, its limits and the parameter types | `manifest.cpp`, `parameters.cpp` | Discovery, `verify`, the Plugins page, a fuzz target |
| The reason codes (section 12) | `error.cpp` | Everything below |
| The hash of a plugin and the check of its files against the manifest | `hash.cpp`, `measure.cpp` | Discovery |
| Discovery: the plugin folders, which copy counts (`shadowed`), `too_many` | `discover.cpp`, `locations.cpp` | The plugin host, `vss_cli plugin list` |
| Who may write a file, and so the kind of install | `access.cpp` and the files under `platform` | The plugin host, `vss_cli plugin list` |
| The administrator's policy file | `policy.cpp` | `verify`, and so the plugin host (which plugins may run, the least sandbox, whether the per-user folder counts) and `vss_cli plugin list`, which says where the file is and whether it can be used |
| The official key list, the plugin signature and the revocation list signature | `signature.cpp`, `official_roots.cpp`, `revocations.cpp` | `verify`, and a fuzz target. The key list is built into the library |
| The trust store (`trust.json`) | `trust_store.cpp` | The plugin host, which writes the user's decisions to it, and a fuzz target |
| `verify`: whether a plugin may run | `verify.cpp` | `inspect_plugin`, and so the plugin host, `vss_cli plugin list` and `verify` |
| Looking at a plugin folder, installing and removing a plugin | `install.cpp` | `vss_cli plugin verify`, `install` and `remove`, and the Plugins page |
| The licence question for an official plugin | `licence.cpp` | The plugin host, which asks it at every scan of the plugin folders |
| The view of a panel: its limits, the strict reader and the writer | `panel_view.cpp` | The plugin host, Studio, the tests and a fuzz target |
| The messages `hello`, `hello_ack`, `ping`, `pong`, `status`, `log`, `shutdown`, `bye`, `ok` and `error` | `protocol.cpp` | The plugin host, the tests and a fuzz target |
| The messages of the extension points (instances and parameters, generators, fixtures and rules, modifiers, adapters, capture, panels, bundle sections, decoders and triggers, and the licence file) | `api_*.cpp`, listed in [the API reference](plugin-api-reference.md) | The plugin host (see below), the tests and a fuzz target |
| The session with one plugin: who speaks first, the time limits, the size limits | `session.cpp` | The plugin host |
| The restart and quarantine rules | `lifecycle.cpp` | The plugin host |

`libs/vss_plugin_host` is the host. Its parts, each with its own tests:

| Part | File in `libs/vss_plugin_host/src` | What it does |
|---|---|---|
| The service | `service.cpp`, `start_plan.cpp`, `runner.cpp` | Finds the plugins, checks each, says whether and how it runs, keeps it running, starts it again after a failure by the rules of `lifecycle.cpp`, and writes the user's decisions to the trust store |
| The process | `process.cpp`, `platform/` | Starts the plugin as a process of its own with its program and arguments, an environment made for it and a private channel to the host, and nothing else. Captures its output, and ending it ends everything it started |
| The sandbox | `sandbox.cpp`, `platform/windows` | On Windows, a job object and an AppContainer of its own (section 9.2). On Linux and macOS no confinement, and the start says so |
| Instances | `instances.cpp`, `extension.cpp` | Makes the instances wanted of a plugin, tells it when their parameters change and makes them again when the plugin starts again |
| Generators | `generator_point.cpp`, `generator_feed.cpp` | Writes a plugin's bytes to a port within the credit it was given. Patterns are not made yet |
| Decoders | `decoder_point.cpp`, `decode_store.cpp`, `traffic_tap.cpp` | Sends a decoder the traffic of the places the user chose and keeps the frames and triggers it finds, within limits |
| Capture and replay | `capture_point.cpp`, `recording.cpp`, `timeline_point.cpp` | Records the traffic of the places a plugin names into its data folder, and plays a recording onto a port at its recorded time, never early. A recording of several places plays the one that `source_place` names. An instance of a fixture plays through the fixture's own write, so the bytes arrive at its port as the device sent them |
| Fixtures | `fixture_point.cpp` | Stands a plugin in for a device at a mock port that Studio makes: sends it what arrives at the port, and does at the port what it answers, with the delay of a reply held by the engine |
| Panels | `panel_point.cpp` | Keeps the views that a plugin sends for its panels (section 7.10), checks each one, and hands it to Studio, which draws it. Sends `panel.open`, `panel.close` and `panel.event`, and makes and stops the instances that a panel manages, as instances that are not saved |
| Bundle sections | `bundle_point.cpp`, `bundle_sections.cpp` | Asks a plugin for its sections of a support bundle and checks each file. The support bundle dialog lists them |
| Device sessions | `device_point.cpp` | Gives a plugin a serial device to itself for a while, and starts the port that used it again afterwards (section 7.11) |
| Chosen files | `file_point.cpp` | Reads and writes the files that the user picked in a panel, and no others (section 7.12) |
| The licence file | `licence_point.cpp` | Hands the licence file to a plugin that asks (`licence.get`), always to an official plugin and to any other only with `licence.read`, and keeps what the plugin reports of its check for the Plugins page |
| Secrets and control | `secret_point.cpp`, `control_point.cpp`, `control_relay.cpp` | Shows a code a plugin has for the user once, and gives a plugin a session with the control gateway only after the user allows it, through a token the plugin never sees |

Not built, as the design describes it: a separate launcher program (`apps/vss_plugin_launcher`; the host starts the
process itself), the sandbox on Linux and macOS, behaviour modifiers on the
route stage, automation adapters beyond the capture the host offers, the pattern generator, official plugin files for
macOS, and the plugin host in the agent (it lives in Studio's own process today). Section 14 says which part of the code layout
is built, and the sections below mark what is designed and not built.

`vss_cli plugin list` and `vss_cli plugin verify` check the signature, run `verify` and, for an official plugin that
names an edition, the licence question, as far as a command line can: they read the policy file, the official key list
built into the library and the date of the computer, and they have no licence, no revocation list and no engine
capabilities. `vss_cli plugin install` and `remove` put a plugin on the computer and take it off.

## 1. Scope and what is already decided

Decided in `editions.md`, and taken as given here:

- Plugins run **out of process** and talk to Studio over the agent's framing. A plugin author chooses their own
  licence, a crash cannot take Studio down, and permissions can be limited.
- Four **extension points**: generators, fixture types, behaviour modifiers and automation adapters. Behaviour
  modifiers are in the first version.
- A plugin declares extension points, parameters and permissions in a **manifest**. Studio draws the settings from the
  declared parameters, so no plugin code runs in the GUI process.
- Three **trust levels**: official (signed by the owner), third-party signed, and unsigned with a warning. An
  administrator can allow only official plugins. Trust decisions are tied to the file's hash. Each release carries a
  revocation list and plugins carry an expiry date.
- **No network for plugins, no telemetry.** Studio's only connection of its own is the update check
  ([Online updates](updates.md)); a plugin gets no network from Studio, and the framework has no update client of its
  own. Timing that must be exact stays in the engine.
- The signing key and the signing job are the owner's. This page designs the verifier and the file formats. It does
  not create, hold or name any key.

Not in this page, and referenced only:

| Area | Where it is decided | What this page assumes |
|---|---|---|
| Licence files, seats, which edition may load which plugin | `docs/licensing.md` | `licence_service::check(feature)` answers "may this plugin run now" (section 8.7). This page does not look inside a licence |
| The signed-file envelope, the Ed25519 code and the trust list | `docs/licensing.md`, `vss::signed_file` | The plugin signature is one more purpose of that envelope, with its own key (section 8.2). There is one verifier, not two |
| The plain support bundle (version, driver state, setup, log, serial ports; never traffic) | `docs/licensing.md` and `screens/09-licence-and-support.md` | A plugin can add a section to it (section 19). Studio owns the bundle, its dialog and its preview |
| The rule model for response timing: matches, actions, clocks, determinism, replaying a recording | `docs/response-timing.md` (a design that is partly built; that page says which part) | Section 6 is the plugin side only: which tier a plugin declares and what the host holds it to. Where the two pages differ, that page is right |
| The Plugins screens and their strings | `docs/gui-design/docs/screens/10-plugins.md` and `11-decoding-and-triggers.md` | Section 10 names the failures; the screen spec has the words |
| Security of the remote control endpoint (tokens, OAuth, bindings to other computers) | The remote-control work | An automation adapter gets the engine's agent operations through the proxy of section 7.7. How an adapter is exposed to the network is not designed here |
| Website and downloads | The website work | none |
| `vss_core` behaviour, the JSON topology schema | Unchanged without a request | Section 6 shows how the first version avoids both. Where it cannot, it says so |

## 2. Goals and non-goals

Goals, in order of priority:

1. **A bad plugin cannot hurt anything but itself.** Not Studio, not the engine, not the other plugins, not the user's
   files beyond what it was given. Where the system cannot enforce that, it says so on the screen.
2. **A plugin never makes Studio slower or less reliable.** The GUI thread never waits for a plugin, the hub never
   waits for a plugin, and what one plugin costs in memory, queue space and CPU is bounded.
3. **What the user is told is true.** A badge, a signer, a sandbox level, a status: each says what was checked and
   never more.
4. **Failures are visible and recoverable.** Every failure has a name, a message and an action.
5. **Test labs can rely on it.** Behaviour is deterministic where the user asks for it, and a fault is repeatable.

Non-goals for the first version:

- In-process plugins with a C ABI or WASM. Not in the first version (decision 12). They stay possible later, and
  need a licence position from the owner first.
- A plugin store, an update client of the framework's own, or network access for the framework. A plugin is installed
  by putting a directory in place. The update check of Studio ([Online updates](updates.md), section 8) can offer a
  newer version of an official plugin that is already installed; the framework has no network code for it.
- Plugins that draw their own windows. A plugin has parameters and a status line, nothing else, in Studio.
- Hot code loading. A plugin changes by stopping and starting.

## 3. Vocabulary

| Term | Meaning |
|---|---|
| Plugin | A directory with a manifest, a signature file (optional) and the files the manifest lists, at least one of them an executable |
| Plugin host | The `vss_agent` supervisor code that finds, checks, starts and watches plugins. The plugins are its child processes |
| Launcher | A very small program, `vss_plugin_launcher`, that the agent starts first. It applies the sandbox and then runs the plugin (section 9) |
| Instance | One use of an extension point: a generator on port 3, a modifier on link 5. A plugin has any number of instances up to its declared limit |
| Engine rule | A declarative piece of behaviour that the engine carries out without asking the plugin (section 6) |
| Plugin API | The messages between the host and a plugin (section 7). Its version is not the agent protocol's version |

## 4. Where the pieces live

```
  Studio (vss_gui)         vss_cli                      Studio never talks to a plugin process.
        \                   /                            It sees plugins through the agent.
         \  agent protocol  /
          v                v
        +------------------------------- vss_agent (one for each user) ------------------+
        |  hub + studio  <--- engine rules                                                  |
        |       ^                                                                           |
        |  plugin host: discover, verify, trust, supervise, route requests, enforce budgets |
        +-----|------------------|------------------|--------------------------------------+
              | plugin API       | plugin API       | plugin API       (one private channel for each plugin)
        +-----v----+       +-----v----+       +-----v----+
        | plugin A |       | plugin B |       | plugin C |   sandboxed child processes
        +----------+       +----------+       +----------+
```

**The host lives in the agent, not in Studio.** The reasons: plugins act on ports, and ports outlive the window
(`agent.md`, section 1); a test rig runs with no window at all; and the agent has no Qt and no GUI thread to protect.
Until `RemoteStudioBackend` exists, the same code runs inside `vss_gui` or `vss_cli` through a `plugin_host` library
that takes a `studio` and an executor. The agent is its first user, not its only one. The library is `libs/vss_plugin`
(section 14), with no Qt in it.

Studio's part is small: a **Plugins page** (list, status, trust, settings) built from views the agent sends, and the
trust prompts. It does not parse a manifest, verify a signature or read a plugin's files.

## 5. Plugin lifecycle

### 5.1 States

```
discovered -> verified -> trusted -> enabled -> starting -> ready -> stopping -> stopped
                |            |          |           |          |
                v            v          v           v          v
            rejected     untrusted   disabled    backing-off  degraded
                                                      |
                                                      v
                                                 quarantined
```

| State | Meaning | Leaves by |
|---|---|---|
| `discovered` | A directory with a manifest was found | Parse and verify |
| `rejected` | Manifest invalid, signature bad, hash mismatch, revoked, expired, or a policy forbids it. A reason code is kept | A change of files, a new revocation list or a new policy, which re-run the checks |
| `verified` | Structure and signature check out; the trust level is known | A trust decision |
| `untrusted` | Verified, and no stored decision for this hash | The user decides (section 8.4) |
| `trusted` | A decision exists for this exact hash | The user enables it |
| `disabled` | Trusted and switched off by the user, by policy, by the licence or by a quarantine | The user enables it |
| `enabled` | Should be running | The supervisor starts it |
| `starting` | Process started, no valid `hello` yet (limit: 5 s) | `ready` or a failure |
| `ready` | Handshake done, permissions granted | Normal run |
| `degraded` | Running, but a budget was exceeded, the sandbox is weaker than asked, or it reports a problem. Its instances may be in fail-open or fail-closed mode | Back to `ready` when the cause stops |
| `backing-off` | Exited or was killed; waiting before the next start | The timer, or the user pressing Start |
| `quarantined` | Too many failures; the supervisor stopped trying | The user, by Start. The count resets |
| `stopping`, `stopped` | An orderly stop (section 5.5) | |

State is kept per plugin id **and** hash. A new hash is a new plugin as far as trust goes, and an old instance does not
carry over (section 8.4).

### 5.2 Discover

Search roots, in this order, the first to hold an id wins and a second is reported as `shadowed`:

| Root | Holds | Writable by |
|---|---|---|
| `<install>/studio-plugins/` | Official plugins that come with Studio or with a Pro install. It is not `<install>/plugins/`: the Linux package keeps Qt's own plug-ins there | Administrator |
| Machine plugin directory (`%ProgramData%\Virtual Serial Studio\plugins`, `/usr/local/share/virtual-serial-studio/plugins`, `/Library/Application Support/Virtual Serial Studio/plugins`) | Plugins an administrator installs for everyone | Administrator |
| Per-user plugin directory (`%LOCALAPPDATA%\Virtual Serial Studio\plugins`, `$XDG_DATA_HOME/virtual-serial-studio/plugins`, `~/Library/Application Support/Virtual Serial Studio/plugins`) | Plugins the user installs | The user |

Rules:

- Discovery runs at agent start, when the user presses Rescan, and when a directory changes (watched at most once a
  second per root). It runs on a worker, never on the GUI thread.
- A symbolic link or junction in a plugin directory is not followed. A plugin directory must be a real directory
  owned by the user or by an administrator, with no write access for others (Windows: the ACL is read, and an entry
  that grants write to `Everyone` or `Users` on a machine or install root rejects the plugin).
- At most 64 plugins, and a manifest of at most 256 KiB. More is `rejected: too_many` or `manifest_too_large`.
- An entry of a root whose name starts with a dot is skipped, whatever it is. `vss_cli plugin install` works in
  `<root>/.vss-work/`, and a folder there, finished or half made, is never a plugin.

**Scope.** A plugin has a scope, from the root it was found in. The host's view of a plugin carries it and the
Plugins page shows it (`screens/10-plugins.md`).

| | Came with Studio | For everyone on this computer | For this user |
|---|---|---|---|
| Root | `<install>/studio-plugins/` | The machine plugin directory | The per-user plugin directory |
| Put there by | The installer | An administrator | The user |
| Removed or replaced by | The installer | An administrator | The user |
| Listed for | Every user | Every user | That user |
| Switched on and off, and decided about | By each user, for themselves, inside the policy | The same | The same |

- **Studio never raises its own rights.** From the window a user adds a plugin for themselves: Studio copies the
  folder into the per-user root. A plugin for everyone is put in the machine root by an administrator, by hand,
  with an installer or with `vss_cli plugin install --for-everyone` from an administrator's prompt. The window shows
  the path to use.
- **An administrator can turn the per-user root off** (`user_plugins: false` in the policy, section 8.6). It is
  then not searched, and the page says so.
- **The same id in two scopes.** The wider scope wins, in the order of the table, and the other copy is
  `shadowed`: listed under the winner with its version and scope, and never run. When the shadowed copy is the
  newer one, the page says that too, so that a user is not left wondering why their update did nothing. There is
  no way for a per-user copy to replace a copy for everyone in the first version.
- **The same id from a different signer is a different plugin.** A decision is stored for an id, a hash and,
  for a signed plugin, the key. It never carries over to a plugin with the same id that is signed by another
  key or is not signed. The page shows the two as a conflict and names both signers. Nothing is swapped in
  silently.
- **Reserved ids.** An id that starts with `com.virtualserialstudio.` is accepted only with an official
  signature. Anything else that uses it is `rejected: reserved_id`.

**Studio installed for one user.** Studio itself may be installed for everyone or for one user, depending on the
rights a person has on the computer. This was investigated on 13 November 2026 by reading the packaging in
`cmake/packaging/`, `docs/releasing.md` and `docs/agent.md`. Nothing was installed on a computer to try it; the
tests of section 16 do that when the host exists.

What the packages do today:

| | For everyone | For one user |
|---|---|---|
| Windows | The NSIS installer. It asks for an administrator once and installs into `%ProgramFiles%`. It has no mode for one user, on purpose (`VssPackage-windows.cmake` says why) | The zip, unpacked anywhere the user can write. Nothing is registered |
| Linux | The deb or rpm, into `/opt/virtual-serial-studio`, owned by root | The release archive, unpacked anywhere the user can write |
| macOS | The app in `/Applications`, when root owns it (a management tool put it there) | The app dragged from the disk image, into `~/Applications` or into `/Applications`. A person who drags it owns it and can change it, so it counts as for one user wherever it lies |

So an install for one user already exists on every platform, as an archive. **No installer gets a second mode.**
What changes is that Studio works out which kind it is and behaves accordingly.

- **How Studio tells.** By the folder, not by a registry value or a file that says so. The install is *for
  everyone* when nobody but an administrator can write to the folder that holds the programs or to any folder
  above it (Windows: only Administrators, SYSTEM and TrustedInstaller have write access; Linux and macOS: root
  owns them and no group or other has write access). Anything else is *for one user*. The check is the one
  already written for a plugin directory, run once when the agent starts. A build tree is for one user.
- **The install root** of an install for one user is checked as the per-user root is: owned by the user, not
  writable by others. Its plugins still show as "Came with Studio".
- **An official plugin loses nothing**, because its trust comes from its signature and not from its folder.
- **The machine root and the policy file** are read by both kinds when they exist, and are an administrator's.
- **A policy binds Studio, not the person.** A user who may run their own programs can run a copy of Studio that
  ignores the policy, whatever this design does. A policy holds where the administrator also controls which
  programs run (AppLocker or App Control on Windows, and the like elsewhere). The page says which kind of
  install is running, and a diagnostic bundle records it.
- **Running without isolation** (section 9.2) follows the kind: an install for one user offers the override
  unless a policy file is there and forbids it; an install for everyone offers it only where the policy allows.
- **The sandbox needs no administrator** on any of the three systems (the mechanisms of section 9.2 are all
  open to an ordinary user), so the launcher works the same in both kinds and is never installed with special
  rights.

**Both kinds on one computer.** This is possible and will happen: the installer for everyone, and a zip of a
newer version in a user's folder. There is one agent for each user (`docs/agent.md`, section 2), and a client
starts the agent that lies beside it only when none is running. So today the agent that runs is the one whose
window or command was started first, and a window from the other copy would talk to it. For plugins that is not
good enough, because the agent decides the install root, the launcher and the kind of install. Needed, as an
addition to the agent's `hello` when the agent owns the host (today Studio's own process does):

- The agent's reply to `hello` carries the folder it runs from and the kind of install.
- A client that finds an agent from another folder says so ("Another copy of Studio is running the ports:
  `<folder>`") and offers the restart that `docs/agent.md` already plans for a version mismatch. It does not
  carry on silently. Where the protocol numbers differ, the existing `version_mismatch` path already does this.
- The Plugins page shows the folder and the kind of the agent it is connected to, since that is the copy whose
  plugins run.

**The driver** is only on Windows, is per machine, and needs an administrator to set up, from the installer or
from "Set up Virtual Serial Studio". A Studio from the zip uses the driver and the helper service when they are
there and works without driver ports when they are not, as it does today. No plugin and no part of the plugin
host talks to the driver or to the helper service, and neither is started by the launcher. "Studio never raises
its own rights" above is about plugins; the driver set-up keeps the prompt it has.

**Left for the installers' own work, not this design:** adding `vss_agent` and `vss_plugin_launcher` to the
four packages and their signing lists (`docs/agent.md`, step 9), and creating the machine plugin directory with
the right owner in the installer for everyone, so that it never has to be made by a program a user runs.

**Installing from a command line.** `vss_cli plugin install <folder>` copies a plugin folder into a plugin root, and
`vss_cli plugin remove <id>` removes one (`libs/vss_plugin/include/vss/plugin/install.hpp`). Installing never runs
anything from the plugin. It looks at the source with the checks of 5.3 and refuses a source whose manifest or layout is
wrong, whose files are not the ones the manifest lists, whose signature does not hold, whose id only official plugins may
use, or that was revoked; a plugin without a signature needs `--allow-unsigned`. An expired plugin, one that this computer
cannot isolate and one the licence does not cover are installed, with what is wrong reported, because those depend on
the computer and change. The folder is measured, then each file is copied from one open handle with its digest taken as it is
copied, and must be the file that was measured; the bytes of `plugin.json` and `plugin.sig` that were parsed and
checked must be the measured ones, so the files copied are the files judged. A file keeps its owner's read and execute
bits, is never writable by the group or others, and the program the manifest runs is executable for its owner. The copy
is made in `<root>/.vss-work/<unique>/`, measured again, and must have the hash of the first look, before it is renamed
to `<root>/<plugin id>` in one step; on a replace the old folder is moved into the same work folder, and a work folder
that cannot be removed is an error that names it. Discovery skips every entry of a root whose name starts with a dot,
so the work folder, and what a cut-off install leaves in it, is never a plugin; the next install clears it. A source
signed with a key nobody approved is treated like an unsigned one and needs `--allow-unsigned`. The plugin id becomes a folder name only when the manifest reader accepted it and it
does not begin with the name of a Windows device (`con`, `nul`, `com1`, and so on), on every system. A copy is not
flushed to disk before the rename, because the standard library has no portable way to do it, so a power loss can leave
a folder whose files are shorter than they were; the next look at it finds the files wrong. The machine root is written only when only an
administrator can change it, and it is never made by a command that cannot: when it is not there, the nearest folder
above it that is must pass the same test. A plugin installed for everyone may not run confined until a later step gives
the confined plugin read access to it. The package is taken as a folder: Studio has no zip reader, and the user unzips a plugin
with the system's own tool.

### 5.3 Verify

In this order, stopping at the first failure. Each step has a reason code (section 12).

1. **Read the manifest bytes once**, into memory. Everything after works on these bytes. The file is never read again
   for the decision.
2. **Parse** with a depth limit, size limits and unknown-key rejection (section 13).
3. **Check the layout**: every listed file exists, is a regular file, has a normalised relative path with no `..`, no
   absolute path, no drive letter, no alternate data stream, no reserved device name, and no case-insensitive
   duplicate. No file exists that the manifest does not list (a signed plugin only).
4. **Check the signature** if there is one: a signed envelope that names the manifest by its hash (section 8.2). The signing key
   must be known: an official key built into Studio, or a key the user has trusted.
5. **Check every listed file's hash** against the manifest (signed plugins). An unsigned plugin has no hashes in its
   manifest, so the verifier computes a tree hash itself (section 8.3).
6. **Check revocation and expiry** (section 8.5): the key, the plugin hash and the plugin id against the list, and
   `not_after` against the clock high-water mark.
7. **Check the policy** (section 8.6) and the **entitlement** (section 8.7).
8. **Check compatibility**: the plugin API range the manifest asks for against the host's, and the engine
   capabilities it requires (`requires.capabilities`) against what the agent has. A missing capability is not
   `rejected`; it is `disabled: capability_missing`, shown as "Not available in this build", as `08-engine-gaps.md`
   requires.

Verification hashes files, so it runs on a worker and takes as long as the files are large. The result is cached by
(path, size, modification time, hash of the manifest) for display only. **A start never trusts the cache**: the check
in section 5.4 repeats.

### 5.4 Start

The point of the start sequence is that **what is checked is what runs** (no gap between check and use).

1. Open every file of the plugin for reading with write and delete denied (Windows: share mode read only; elsewhere
   the files are opened and kept, and the verifier checks the descriptor's device, inode and size again after hashing).
   The handles are kept until the process is gone.
2. Hash the files **through those handles** and compare with the verified hash. A mismatch is `rejected: changed`.
3. Create the plugin's channel (section 7.1) and its data directory (section 9.4).
4. Ask the launcher to start the plugin: executable path, arguments from the manifest (fixed strings, no shell), the
   sandbox profile derived from the **granted** permissions, resource limits, and the channel's inherited handle.
   The launcher runs the executable from the open handle where the system allows it (Linux `execveat` with
   `AT_EMPTY_PATH`, macOS and Windows by path with the directory held closed to writers).
5. Wait up to 5 s for `hello`. No `hello`, or one that is wrong, kills the process: `start_failed: no_hello`.
6. Reply with `hello_ack` (granted permissions, parameter values, the engine's capabilities, limits). The plugin is
   `ready`.

### 5.5 Supervise

| Mechanism | Rule |
|---|---|
| Heartbeat | The host sends `ping` every 5 s when the channel has been quiet. No `pong` within 5 s counts as a miss; three misses in a row kill the plugin: `unresponsive`. Any frame resets the count |
| Exit | An exit with any code, a signal or a closed channel is a failure unless the host asked for the stop. Exit code 0 on its own, with the host not asking, still counts as an exit and is restarted, since a plugin is meant to stay |
| Budgets | Memory, CPU time, open files and child processes by the sandbox (section 9.3). Frames in and out, bytes in and out and log lines per second by the host (section 7.9). Breaking one is a failure of that budget, with its name |
| Status | The plugin may send `status` (`ok`, `warning`, `error` and a short text). It is shown, and it never changes the lifecycle on its own |

**Restart with back-off.** After a failure the state is `backing-off`:

| Failure number in the window | Wait |
|---|---|
| 1st | 1 s |
| 2nd | 2 s |
| 3rd | 4 s |
| 4th | 8 s |
| 5th | `quarantined` |

A random addition of up to 20 percent is made to each wait so that several plugins that failed together do not start
together. The count is **failures in the last 10 minutes** (a window), and it resets when a run lasts 5 minutes after
being `ready`. A plugin that starts, becomes `ready` and crashes within seconds counts the same as one that never
starts. A `quarantined` plugin is not started again until the user presses Start, and then it gets a fresh count. A
plugin that fails five times, is started by the user and fails again, is `quarantined` again after five more.

The clock for waits is the monotonic clock. The host takes a clock object in its constructor so that tests step it.

**What happens to instances while a plugin is down** is set by each extension point (sections 7.4 to 7.7): a modifier
follows its fail-open or fail-closed rule, a generator stops, a fixture goes silent, an adapter's callers get
`plugin_unavailable`. Engine rules (section 6) **keep running**, because they live in the engine.

### 5.6 Stop

An orderly stop (user disables, Studio quits, the agent shuts down, policy changes):

1. Send `shutdown` with a reason. Instances are told first (`instance.stop`), and ports the plugin made through the
   proxy are not removed (they belong to the topology, not to the plugin; section 7.7).
2. Wait up to 3 s for the plugin to answer `bye` and exit.
3. Terminate: `SIGTERM` to the process group, 1 s, then `SIGKILL`; on Windows closing the job object kills the whole
   process tree.
4. Release the file handles and the channel, remove the data directory's lock.

On agent exit the host stops every plugin in parallel and waits for the slowest, at most 5 s in all.

A plugin that ignores a stop is killed, never waited for. No stop blocks any thread that serves a port.

## 6. Response timing: declared to the engine

This is open decision 1 of `editions.md`. Since this page was first written the decision has its own page,
`docs/response-timing.md`, which designs the rule model in full: what a rule matches and does, the three places a
rule set sits (`peer`, `station`, `inline`), the one clock, determinism, limits, and what happens when the plugin
dies. **That page owns the rule language.** The two agree on the answer: a plugin hands the engine a bounded,
declarative rule set and is not in the path of the bytes. This section keeps what the plugin framework has to add:
the tier a plugin declares in its manifest, what the host holds it to, and the capability flags. Sections 6.3 and
6.6 are a summary to be replaced by a reference when that page is agreed.

Two points where the pages meet:

- Its `ask` action (a rule waits for a plugin's answer, with a timeout and an `on_timeout`) is this page's inline
  tier T1, seen from the engine. The batch, budget and circuit breaker of section 7.6 are how the host carries an
  `ask` to the plugin.
- Its `inline` role puts a rule set on one direction of a link, through one optional stage on a route in `hub`.
  A behaviour modifier uses that same stage (section 7.6, decision 5). `vss_core` gets one stage, not one for
  rules and another for plugins.

### 6.1 The problem

A round trip from the engine to another process is tens to hundreds of microseconds when everything is fast, and
milliseconds when the plugin is busy, paged out or being scheduled with other work. A plugin on the path of a byte
cannot promise a latency, so any response that has to arrive at a given time cannot depend on one. The cases:

| Case | Needs |
|---|---|
| A fixed or random delay on a link or a reply | Time exact to the engine's timer, not to a process wake-up |
| "When this arrives, answer with that, after that long" | The same, plus a match on the bytes |
| A fault on cue: drop, corrupt, truncate, duplicate a reply, drop a line | A decision at the moment the bytes pass |
| A repeatable run | A seeded random source inside the engine, one clock |
| RS-485 turnaround | Already in the engine (`half_duplex`), unchanged |
| "Reply depending on the state of a simulated instrument" (a measured value, a mode) | Logic. This is the plugin's job, and its latency is the plugin's latency |

### 6.2 Proposal: three tiers, and the plugin chooses the tier by what it declares

| Tier | Where it runs | Latency | What the plugin does |
|---|---|---|---|
| **T0 Engine rules** | In the engine's process on the port's strand, from a table the plugin sent | Timer exact; no process hop | Sends a *rule set* and changes it between events. Is not on the path at all |
| **T1 Inline** | In the plugin, with the engine waiting up to a declared budget | Round trip plus the plugin's work, bounded by a timeout | Receives batches of bytes and returns a decision for each (section 7.6) |
| **T2 Async** | In the plugin, never waited for | Not bounded, not on the path | Reads copies of traffic and sends commands (generate, change a rule, inject a fault) |

**The rule: if a behaviour can be written as a rule, it must be, and the engine runs it.** A plugin that wants a reply
50 ms after a request sends a rule, not a reply at 50 ms. The plugin decides *what* (the table), and the engine decides
*when* (the timer). A plugin that needs to compute the reply from state uses T1 or T2, and its manifest says so.

### 6.3 What an engine rule is

The language is the one that already exists as `vss::responder_script` in `libs/vss_studio/include/vss/studio/responder.hpp`
(match with a mask on a byte stream, reply, delay, jitter, a seed, a poll list), made larger in a few steps and given
a name. It lives in `vss_studio`, not in `vss_core`. A rule set is data: the plugin sends JSON that is parsed by the
same parser as the script file (unknown keys are errors), and nothing in it is code.

A rule is `{trigger, guard, actions, limits}`:

| Part | Content | Status |
|---|---|---|
| Trigger | A byte pattern with a mask in a stream (exists). Also: an idle gap of at least N microseconds; a line change (DTR, RTS); "bytes received count reaches N"; a timer from a poll list (exists) | Pattern, mask and poll exist. The rest is new |
| Guard | A rule fires `count` times (once, N times, always); only in step k of a named sequence; every nth match; with probability p drawn from the seeded source | New |
| Actions, in order | `reply` bytes (exists); after a delay and jitter (exists, in milliseconds; new: microseconds and distributions: fixed, uniform, normal truncated, a list to cycle through); `drop` the trigger's bytes; `corrupt` (flip bits at positions or with a rate); `truncate` to n bytes; `duplicate`; `set_line` (DTR, RTS, BREAK) after a delay; `raise_fault` (parity, framing, overrun, break, hang-up, disconnect), which `studio::inject_fault` already provides; `emit_event` with a tag (so a plugin or a harness can be told it fired, asynchronously) | Reply and delay exist; the others are new |
| Limits | Rules per set (256), actions per rule (16), reply length (4 KiB), total pending timers (1024), delay (up to one minute, as `max_link_delay_ms`) | New |
| Seed | One seed for a set, and every random choice draws from a generator the engine owns, so the same input gives the same output | Exists for jitter |

The engine reports each firing as an event (time, rule, action), which is what a harness reads to learn what
happened. The time is the engine's clock, which is the single clock the editions page asks for.

What is **not** a rule: anything with a loop, a variable or a call. If someone needs arithmetic on the reply (a
checksum, a counter in the payload), the rule may name a **template** with a small fixed set of functions: `crc16` and
`crc32` over a range, `lrc`, `sum8`, a counter with a start and a width, and a random byte string of n bytes from the
seeded source. That covers the framing of the common instruments without a program. The set is closed; adding a
function is a change to Studio, with a version.

### 6.4 How a plugin declares it

In the manifest, each instance kind says how fast its answers must be:

```json
"timing": {
  "class": "rules",          // "rules", "inline" or "async"
  "budget_us": 2000,         // inline only: the most the engine waits
  "on_timeout": "fail_open"  // inline only: "fail_open" or "fail_closed"
}
```

The class is a promise the host holds the plugin to. An instance declared `rules` may send rule sets, patterns and
replies that the engine times (`after_us`). A plain write from it, whose timing would be the plugin's own, is refused
with `not_declared`. An `inline` instance that does not meet its own `budget_us` is flagged `degraded: timing`
(section 7.6). The Plugins page shows the class beside the plugin, so that a user knows which plugin is carried by
the engine and which is in the path.

### 6.5 Alternatives, and why not

| Alternative | Why not |
|---|---|
| Every response goes through the plugin and the plugin is told to be fast | Cannot be kept. The scheduler, a page fault, or a garbage collector in a plugin written in a managed language decides. A test that depends on 5 ms precision would be a test of the machine's load |
| A shared memory ring read by the plugin with a spinning thread | Lower latency (a few microseconds) and a lot more danger: the engine's data is mapped into a process we do not trust, the plugin burns a core, and it would be platform-specific code with its own `#if`s. Rules reach the same timing by not asking |
| Compiled filters loaded into the engine (a C ABI plugin or WASM) | Runs untrusted code in the engine's process, which is the thing this design exists to avoid. WASM would be the least bad and is a large dependency; it stays open as the in-process option of section 16 |
| A scripting language in the engine | The engine would carry an interpreter, its parser, its limits and its security. A closed rule table does most of what test labs ask, is verifiable on load, and has no way to loop |
| Only T1 with a short timeout | The timeout is a budget, not a guarantee, and it is paid on every chunk |

### 6.6 What this needs from the engine

| Need | Where | Change to `vss_core` or the JSON schema? |
|---|---|---|
| Run a rule set on an endpoint | `vss::responder` in `vss_studio` already does this for a port a program would open, using `endpoint::write` | No. The extensions (new triggers, guards, actions, microseconds) are in `vss_studio` |
| Rules and modifiers on a **link** (hold, corrupt, drop or duplicate what crosses it) | The route stage in `hub` that `docs/response-timing.md` adds (its decision 2) | **Yes, `vss_core`.** The owner asked for it (decision 5). The stage is null unless something is installed, so a link with nothing on it behaves as before |
| Delay with microsecond resolution | `delay_line` in `vss_core` is in milliseconds | Not needed for rules on a port (they use a timer in `vss_studio`). For links it is part of the same question |
| A plugin's rule set saved with the topology | The JSON schema | **No.** The rule set is part of the plugin instance's own state (section 7.8), stored beside the topology by the agent, not in it |

`capabilities` gains flags by name: `engine_rules` (T0 exists in the connected agent), `rules_link` (rules on links),
`rules_microseconds`. A plugin manifest lists the ones it needs in `requires.capabilities`. When a flag is missing the
plugin is `disabled: capability_missing` or its instance refuses with `unsupported`, and the page says "Not available
in this build". Nothing pretends to carry out a rule it cannot.

### 6.7 Why this is the right split

- **Determinism.** The same rule set and seed give the same run. A plugin on the path cannot give that.
- **Failure safety.** A crash of the plugin does not stop the rules. Test rigs survive a plugin that falls over.
- **Verifiability.** A rule set is data. The host can bound it, validate it and show it to the user. Code in a plugin
  cannot be bounded before it runs.
- **One clock.** Timestamps and firing times are from the engine, so reports agree.
- **Cost of being wrong is small.** If the rule language turns out too small, a plugin falls back to T1 for the case
  and loses only precision, not function.

## 7. The plugin API

**What is public and what is not** (decided by the owner).

- **The plugin API is public, documented and free to use.** Anyone may write a plugin against it, in any
  language, and need ask nobody. This section, the manifest of section 13 and the formats of sections 19 and 20
  are its documentation, and they are part of this repository under its licence.
- **The official plugins built on it are private.** Their source is not part of this repository. They use the
  same API as everyone else: no part of it is kept for them.
- **The agent's own protocol is private.** How Studio, `vss_cli` and the agent talk to each other
  (`libs/vss_agent_proto`) is an internal matter that changes without notice, and a plugin never speaks it. The
  plugin API borrows its framing (below) and nothing else.

Every message of the extension points is listed, with its direction, its fields and their limits, in
[the plugin API reference](plugin-api-reference.md). The headers `libs/vss_plugin/include/vss/plugin/api_*.hpp` are the
definition in code, and where the reference and this section differ the reference follows the code.

### 7.1 Transport and framing

- **A private channel for each plugin**, made by the host before the plugin starts and inherited by the plugin: a
  pipe (Windows, inherited by an explicit handle list, so nothing else is inherited) or a `socketpair` (elsewhere,
  with every other descriptor closed in the child before the program runs). There is no listening socket and no
  way for another process to connect. The plugin is told the handle number in its environment variable
  `VSS_PLUGIN_CHANNEL`.
- **On Windows the plugin's handle is for synchronous I/O**, so that a plain `ReadFile` works. Windows then does one
  operation at a time on it: a read that waits for data holds up a write of another thread until the next message
  comes. A plugin that reads and writes on different threads asks `PeekNamedPipe` first, and reads only when there is
  something to read.
- **The Windows pipe has a name for a moment, and the name is no way in.** Only a named pipe can be read without a
  thread for each plugin (overlapped I/O), so the host makes one with a name of 128 random bits, as the first and
  only instance, for this user only and no remote client, and opens the one client end itself at once, before
  the plugin exists. If anything else had opened it first, the host's own open fails and the plugin is not
  started. Once both ends are open nothing else can connect.
- **Framing is the agent's** (`libs/vss_agent_proto`): `u32 size`, `u32 header size`, a JSON header, a blob, with
  a frame of at most 1 MiB. The same frame reader is reused. Bytes of traffic travel in the blob, never in JSON.
  The plugin API has limits of its own on the header: at most 64 KiB, JSON depth 8, a text of at most 1024
  bytes and a list of at most 256 entries in the messages of section 7.3. A header is small because the bytes
  are in the blob, and the limit bounds the work one message can ask of the host.
- A plugin's standard input is at its end from the start (the null device). Its standard output and error are one
  pipe, read by the host and kept as log lines
  (section 7.3), at most 64 KiB per second, truncated, never trusted as markup.
- No shell, no environment other than the minimum (`VSS_PLUGIN_CHANNEL`, `VSS_PLUGIN_DATA`, `VSS_PLUGIN_ID`, a
  sanitised `PATH`, `HOME` set to the data directory, and `LANG`).

### 7.2 Versioning

Two numbers, in the `hello` of each side: `api` as `major.minor`.

- A **minor** change only adds: new optional fields, new operations, new capability names. A reader ignores unknown
  *optional* fields of a **known** message (the opposite of the manifest, section 13, where unknown keys are
  errors).
- A **major** change may break. A plugin asks for a range in its manifest (`requires.api`: `{"min": "1.0", "max": "1.x"}`);
  the host picks the highest version both support and says it in `hello_ack`. The host in the first release supports
  only 1.x. If the range excludes it, the plugin is `disabled: api_incompatible` with both numbers shown.
- This is a deliberate difference from `agent.md`: the client of the agent ships with it and gets no compatibility
  code, but plugins are shipped by other people on other schedules, so a plugin must keep working across Studio
  releases within a major version. **Two things never change at all: the messages `hello`, `hello_ack`, `shutdown`
  and the error reply, and the meaning of the frame header.**
- Operations are named and namespaced (`generator.start`). A message the host does not know is answered with
  `error: unknown_op` and the channel stays open. A plugin that sends more than 20 of them in a minute is killed as
  `misbehaving`.

### 7.3 Messages common to all plugins

Request and reply use the id scheme of the agent protocol: the sender picks a non-zero `id`, the reply repeats it.
Either side may send requests. A request that waits more than its timeout (default 10 s; the table below names the
exceptions) is failed with `error: timeout` and, for the host, counts as a miss towards `unresponsive`.

| Message | From | Content |
|---|---|---|
| `hello` | plugin | `api` (`major.minor`), `plugin_id`, `pid`, `version`. The channel is the identity; the id and the version are checked against the manifest, the version without its build metadata (13.3) |
| `hello_ack` | host | The negotiated `api`, the **granted** permissions, the parameter values (already validated), the engine capability flags by name, the limits (frame rate, bytes per second, instances, queue sizes), `clock` (see below), the plugin's data directory |
| `ping`, `pong` | either | Liveness |
| `status` | plugin | `level` (`ok`, `warning`, `error`), a text of at most 200 characters, a `code` from the manifest's declared messages (optional) |
| `log` | plugin | `level` and text. Rate limited. Never shown as markup |
| `params.changed` | host | Instance id, the changed parameters with validated values. The plugin acknowledges with a reply (`ok`, or `error` with a reason that Studio shows beside the parameter) |
| `instance.create` / `instance.stop` | host | Section 7.4 and after |
| `shutdown`, `bye` | host, plugin | Section 5.6 |
| `error` | either | `{category, value, message}`. Categories: `vss.plugin.api` (the plugin API's own: `unknown_op`, `bad_request`, `refused`, `not_granted`, `not_declared`, `timeout`, `busy`, `unsupported`, `plugin_unavailable`), `vss` (the engine's, passed through) |

`clock` (built as a base only: `hello_ack_message` in `libs/vss_plugin/include/vss/plugin/protocol.hpp` has
`clock_epoch_ns`, and `docs/plugin-api-reference.md`, "The clock", says what it is): the
host gives the plugin a monotonic base: `{"epoch_ns": n}` and every timestamp in the API is nanoseconds
since a base on the **host's** clock. Today each message names its own base (the start of the decoder, the start of a
recording), and `epoch_ns` names the run; making them all count from the one base is not built. A plugin does not tell the host what time it is, and a timestamp it sends
(where the API accepts one) is checked against the host's clock and clamped.

**Messages a plugin must not be able to send:** none that makes the host do something the plugin was not granted.
Every operation is checked against the permissions in `hello_ack`, at the moment of the call, not at the start.

### 7.4 Generators (T2, or T0 with a pattern)

A generator produces bytes onto a port.

| Message | From | Content |
|---|---|---|
| `generator.start` | host | `instance`, `place` (the hub's name for the port), `params` |
| `generator.write` | plugin | `instance`, blob. Needs credit |
| `generator.credit` | host | `instance`, `bytes`: how many more bytes the plugin may send |
| `generator.pattern` | plugin | `instance`, a *declared pattern*: `{"bytes": hex, "repeat": n or 0, "period_us": n, "burst": n, "jitter": ...}`. The engine generates it (T0) |
| `generator.stop` | host | `instance` |
| `generator.done` | plugin | `instance`, a reason |

**Flow control by credit.** The host grants at most 64 KiB of credit to start and tops up as the engine takes bytes,
so a plugin can never get ahead of the port by more than that. A write without credit is dropped and counted, because a
`generator.write` is a notification and has no id to answer, and a plugin that keeps going is killed as `misbehaving`. A generator is a source of async traffic. When it must be periodic and exact, it uses
`generator.pattern`, which the engine runs.

### 7.5 Fixture types (T0 plus T2)

A fixture type simulates a device. A fixture is an endpoint the agent makes (a mock, like Studio's own fixtures), bound
to an instance. The plugin sees what the other side writes and decides how to answer.

| Message | From | Content |
|---|---|---|
| `fixture.create` | host | `instance`, `place` (the hub's name for the port), `params` |
| `fixture.data` | host | `instance`, `ts_ns`, blob: bytes that arrived at the fixture. Coalesced: up to 8 KiB or 1 ms of arrivals in one frame |
| `fixture.line` | host | `instance`, `ts_ns`, the new state of DTR, RTS (for a fixture these are the lines the program set) |
| `fixture.reply` | plugin | `instance`, blob, `after_us` (optional): bytes to write to the fixture. With `after_us`, the **engine** holds the bytes and writes them at the time (a one-off rule), so the delay is exact, not a delay of the plugin's |
| `fixture.line.set` | plugin | `instance`, DTR, RTS, `after_us` |
| `fixture.fault` | plugin | `instance`, a `fault` (`parity`, `framing`, `overrun`, `break`, `hang_up` or `disconnect`) |
| `rules.set` | plugin | `instance`, a rule set (section 6.3). It replaces the instance's set atomically. The reply says whether it was accepted, with the position of the first error otherwise |
| `rules.event` | host | `instance`, `ts_ns`, `rule` (its name), `action` (the kind of the action, as `docs/response-timing.md` names it): a rule fired |

Most fixtures send one `rules.set` when created and again when a parameter changes. The device behaviour (what a
"Model 2000 multimeter" answers to `*IDN?`) is a rule set the plugin builds from its parameters. The plugin process
can then die and the fixture still answers. **State that changes** (the reading) is `rules.set` with a new reply, sent
whenever the value changes; a rig that needs the reading to be a function of time uses T1/T2 and accepts the latency.

**Decided by the owner:** a plugin's fixture types appear in the Advanced toolbox, only while the plugin is installed
and switched on, and are marked as provided by a plugin with the plugin's name and trust level. A type of a plugin
that the user switched on and that cannot run now (starting, failed, no licence) is shown disabled with the reason;
a type of a plugin that is off or cannot be switched on is not shown. `screens/10-plugins.md` has the rule, the
mark and the strings. For that the host's view of a plugin carries, for each fixture type, its id, name,
description and parameters, taken from the verified manifest, so the toolbox never asks a plugin process anything.

### 7.6 Behaviour modifiers

A modifier changes traffic on a link. It is the most dangerous extension point, since it sits in the path of bytes, so
it has the most rules.

**How it sits in the path.** By a stage on the route, inside the engine. This is decision 5: the owner asked for a
route hook in the first version, in place of the earlier plan to insert two hidden endpoints into the link.

`docs/response-timing.md` adds one optional stage to a route for its `inline` rule sets. It sits after the owner
policy and before the half-duplex line and the link's delay line. A modifier is a second user of **that same
stage**. The stage hands the chunks of one direction of one link to the host, the host carries them to the plugin
and gives the stage the result.

- No endpoint and no link is made for a modifier. Nothing internal has to be hidden, kept out of the saved setup
  or put back afterwards.
- When an instance goes away, its part of the stage is removed and the bytes it held are released in order,
  ahead of anything routed later, as that page says for an `inline` set that is removed.
- With nothing installed the stage is a null pointer and a link behaves as it does today.
- When a link has both a rule set and modifiers, **the rule set runs first** and the modifiers follow in the
  order of the link's bindings (section 7.8). The reasons:
  - A rule then matches the bytes the program sent, at the time the engine read them. What a rule set does on a
    run does not depend on a plugin being fast, slow or stopped, which is what `docs/response-timing.md` promises
    for rules. The other order would put a plugin's round trip and its failures in front of every rule.
  - A modifier that fails open passes bytes unchanged. With rules first that changes nothing for the rules.
  - A recording replays into the rules as it was recorded.
  - The cost: a rule's delay is no longer the last thing before the wire, because the modifier's round trip
    follows it. So a link direction that has a modifier is marked "not exactly repeatable" in a run, and the
    run's report names the modifier.
  - Weighed and not taken: refusing a rule set and a modifier on the same link direction. It is simpler, and it
    stops the common case of a scripted fault with a plugin that corrupts frames.

  The owner agreed to this order on 13 November 2026, and `docs/response-timing.md`, which owns the stage, says
  the same ("Where a rule set sits" and "Determinism"). From that page: the stage keeps a direction's bytes in
  order from one user to the next; when a modifier is removed, the bytes it had not yet answered for pass on
  unchanged first; and bytes a rule still holds go on when they are due.
- Two capability flags cover the one stage: `rules_link` for `inline` rule sets, which is that page's, and
  `route_hook` for modifiers.
- The capability `route_hook` says the engine has the stage and the host can use it for modifiers. Without it a
  modifier is `disabled: capability_missing` and the page says "Not available in this build".

So the modifier slice comes after the slice of `docs/response-timing.md` that adds the stage.

| Message | From | Content |
|---|---|---|
| `modifier.create` | host | `instance`, `place` (the hub's name for the link), `direction` (`a_to_b`, `b_to_a` or both as two instances), `params`, `budget_us`, `max_batch_bytes`, `max_batch_us`, `on_timeout` |
| `modifier.batch` | host | `instance`, `seq`, `ts_ns` of the first chunk, `chunks`: list of `{offset, length, ts_ns}`; the bytes as one blob |
| `modifier.result` | plugin | `seq`, `actions`: one for each chunk, in order, and a blob for what replaced them |
| `modifier.stop` | host | |

**Batching.** The host collects the chunks the stage hands it into a batch, and sends it when the first of these happens:
`max_batch_bytes` (default 4 KiB), `max_batch_us` since the first chunk (default 200 µs), or the arrival of a byte the
plugin declared as a flush trigger (`flush_on`, optional). At most **one batch is outstanding** per instance and
direction: bytes that arrive while a batch is out wait in a bounded queue (default 64 KiB). That keeps order, caps the
memory, and makes the plugin's speed the throttle of the link instead of letting the link flood the plugin.

**Actions** for a chunk: `pass`, `drop`, `replace` (a range of the result blob), `delay_us` (the engine holds the
bytes; the delay is T0, exact), `split` (deliver in n parts with gaps, also engine timed), `insert_before` and
`insert_after` (a range of the blob), `fault` (a `fault_kind` raised at the time the chunk passes). They are a closed
set, so the host can bound the output: the result may be at most 4 times the batch (plus 1 KiB) and the sum of delays
at most the one minute limit. A result that breaks a bound is a failure of the whole batch (the timeout rule applies)
and counts toward the circuit breaker.

**Timeout and failure.** `budget_us` is what the engine waits for one result. When it passes:

| `on_timeout` | What the bytes of that batch do | What follows |
|---|---|---|
| `fail_open` | Pass unchanged, in order | Later bytes go through the plugin again; a late result for an old `seq` is discarded |
| `fail_closed` | Are dropped, and counted | Later bytes go through the plugin again; the link has lost data, as a broken wire would |

Three timeouts in a row, or five in a minute, **trip a circuit breaker**: the instance is bypassed (`fail_open`) or the
link is faulted (`fail_closed`: the host disconnects the instance's path and raises `bus-fault`-style events and a
visible state on the link) until the user resets it or the plugin shows five good answers in a row after a probe. The
user sees the state, not just a log line (section 10). The manifest sets a default; the **user may override it per
instance**, and the administrator's policy may force `fail_closed` or `fail_open` for all.

Which default? **`fail_open` is the default for a modifier.** A modifier is a test aid. A hung plugin that stops all
traffic on a link looks, to the user and to the program on the other end, like a broken cable, and the cause is
hidden. Failing open shows traffic *unmodified* and says so loudly. A test that must not run unmodified selects
`fail_closed` for itself, and gets the link marked as failed.

**What it costs.** The inline path costs the round trip: expect 50 to 300 µs on an idle machine, and the host
measures it (a 99th percentile over the last 10 000 batches) and shows it on the instance. It is a number the user can
read, not a promise. A plugin that declares `budget_us` below what the host measures for it on this machine is
`degraded: timing`.

**Async modifiers (T2)** do not hold bytes. They receive a copy of the link's traffic (`traffic.tap`, bounded queue
with a drop count) and send commands: `rules.set`, `fault`, `generator.pattern`, `inject`. A latency in them delays
only what they decide, never the bytes.

### 7.7 Automation adapters

An adapter lets another tool drive Studio. The plugin's process holds the connection to the outside tool (a test
harness, a language binding's server, a monitoring source) and translates between it and the **agent proxy**.

| Message | From | Content |
|---|---|---|
| `agent.call` | plugin | `op` and its arguments, as in the agent protocol (section 5 of `agent.md`). Only the operations in the plugin's granted set are allowed |
| `agent.subscribe` | plugin | The agent's event stream, filtered by the grant (counters only, or taps) |
| `agent.event` | host | One event of a subscription: `subscription` (the `id` of the `agent.subscribe`), `kind`, `place`, `t_ns`, and in the blob the bytes of the event when the subscription asked for data |
| `adapter.state` | plugin | `listening` and the **exact address** it listens on, if any, and the protocol name. Shown on the page |

Rules for the proxy:

- Granted operation groups are separate permissions (section 9.1): `agent.read` (list, view), `agent.traffic` (taps and
  the event log), `agent.send` (write bytes), `agent.topology` (create, remove and connect ports and links),
  `agent.faults` (faults and rules). A group not granted returns `not_granted`.
- Every call is **attributed**: the agent logs the plugin id and the operation, and an operation that changes the
  topology is recorded as made by that plugin, in the same record that already says which client made a port. The
  audit record is local, in the agent's log, without traffic bytes.
- The proxy does **not** let a plugin do what a client cannot: it is the same entry point as a client connection, with
  a smaller set of operations, and it is no way to reach `shutdown` of the agent, a plugin's own settings, trust or
  policy. Those are operations of Studio, never of the proxy.
- An adapter that listens on a network socket asks for `net.listen` with a bind (loopback by default). The security of
  that endpoint (tokens, administrator control) is the remote-control work, which owns the rules for what an adapter
  must do before it accepts a connection. **This page requires only that the address be declared, granted, shown and
  never wider than the grant.**

**The control relay.** The remote control and monitoring plugin uses the control gateway (`remote-control.md`) through
the host, and never holds a token or opens a connection. A confined plugin cannot reach this computer's loopback
addresses on Windows; a TCP port is open to every local user, while the gateway's local endpoint (a named pipe or a Unix
socket) is the user's alone; and a token the plugin never sees cannot leak from it. The host keeps one `control_relay`
for the plugin (`libs/vss_plugin_host`, `control_relay.hpp`):

| Message | From | Content |
|---|---|---|
| `control.session.request` | plugin | `scopes`, `peer` (untrusted text, at most 64 bytes) and `reason` (at most 256 bytes). The answer is `ok` with `session`, the `scopes` granted and `expires`, or an error: `permission_denied` or `plugin_unavailable` |
| `control.frame` | both ways | `session`, and in the frame's header one header of the gateway's protocol, unchanged, with its bytes in the blob |
| `control.session.close` | plugin | `session` |
| `control.session.closed` | host | `session`, a `code` and a plain `reason`. The code is `revoked` (the gateway said `unauthenticated` before the token's time was up), `expired` (the token's time has passed), `gateway_closed` (the connection ended for any other reason), `refused_frame` (the host closed the session because of a frame it refused) or `host_stopped` (the host closed it, as `control.session.close` or because the plugin stopped) |

- A request names scope names the control API has, never `admin`, and a plugin has at most four sessions and one request
  open at a time. Nothing is made until the user approves the exact scopes that will be asked of the gateway, shown with
  the plugin's name and the cleaned `peer` text. The id, name, `peer` and `reason` come from the plugin and its manifest,
  so they are cleaned (no control, invisible or direction characters, odd spaces made ordinary) and cut to 64 bytes, and
  the prompt shows the `reason` set apart as the plugin's own words.
- The gateway keeps 256 token records, and a revoked one stays for the rest of its life and a week more, so a plugin must
  not be able to use them up. While the host holds a session for the same `peer` and the same scopes a second request is
  refused (`busy`); at most eight tokens are made for a plugin in 24 hours, and a request over that is refused before
  anyone is asked. After the user refuses, further requests are refused without asking for a minute, then twice as long
  after each refusal up to 15 minutes, until the user approves.
- On approval the host connects to the gateway's administration endpoint as the user and makes a token for these scopes
  on the local endpoint only, with a life of 24 hours unless set otherwise and a label `plugin:<id> <peer>`. It connects
  to the gateway's local endpoint, says `hello` with the id of that token and signs the gateway's challenge. It opens the
  session only when the gateway answers as that token. The token never crosses a connection after it is made. The host
  holds it in memory only and wipes it when the challenge is signed. It appears in no message to the plugin, no error
  text and no log line.
- **The one rule that matters:** a plugin's frames only ever travel on a connection whose `hello` named the plugin's
  own token. A `hello` without a token is the user's, with the local role, so the relay never sends a plugin's frame on a
  connection it did not make that way, and a frame of the plugin that asks for `hello` or `hello.prove` is refused and its session closed.
- Each session has a token of its own. When the session ends (the plugin closes it, the gateway closes it or the token is
  revoked or ends, the plugin stops or fails) the host closes the connection and revokes the token on the administration
  endpoint, within a time limit, so a plugin that has gone leaves no usable token behind.
- A frame for a session number the host does not know is dropped without a word. When a session ends the plugin is told
  why, with a `code` and a `reason`; it never holds the token.
- If no gateway runs the plugin is told `plugin_unavailable` and nothing is tried again. A plugin that reads slowly
  makes the host stop reading that connection, so the gateway's own back-pressure applies, and a plugin whose frames the
  gateway does not take as fast as they come loses the session.

### 7.8 Parameters and state

Parameters are the only way a user's settings reach a plugin. Types, all with limits in the manifest:

| Type | Constraints | Rendered as |
|---|---|---|
| `bool` | | A check box |
| `int`, `number` | `min`, `max`, `step`, `unit` | A spin box with the unit |
| `enum` | `options`, a list of `{value, label}` | A combo box |
| `string` | `max_length`. A `pattern` (a restricted grammar, not a general regex, to avoid catastrophic matching) is part of the design and is **not built**: the manifest reader has no such key and refuses a manifest that has one as an unknown key | A line edit |
| `bytes` | `max_length`, format `hex` | A hex field |
| `duration` | `min`, `max`, unit | A spin box with a unit |
| `port`, `link`, `place` | `port` names a port, `link` a link and `place` either. `multiple` and `max_items` (below) | A choice among the existing ones, or with `multiple` a list to tick |
| `path` | `file` or `directory`, `must_exist`, read or write | A browse button; the chosen path is checked against the grant |
| `secret` | `max_length` | A hidden field. The value is stored by the agent in the plugin's private data only, never in the topology, a log or a support bundle |

**A setting that names several places.** A `port`, `link` or `place` setting can say `"multiple": true`. Its value is then a list of names and not one name. `max_items` is from 1 to 128 and is 128 when the manifest does not say. The manifest refuses `multiple` and `max_items` for any other type, and `max_items` without `multiple`. The setting has no `default`.

```json
{ "id": "places", "type": "place", "multiple": true, "max_items": 16, "label": "Record these" }
```

- The plugin receives the names as a JSON array of text in `params` of `instance.create` and `params.changed`, such as `{"places":["COM3","Wire A to B"]}`. A name is plain text of 1 to 100 bytes, as for a single port or link. A name can have a comma in it, and it stays whole. No name is given twice.
- The list has at least one name, unless the setting says `"required": false`. Then the list can be empty, or the plugin is sent no value for it.
- Studio draws the setting as a list of the ports and links of the setup, with a check box on each. The Add sheet gives the names that the user ticked, and no more than `max_items`.
- A setup or a list of instances that a Studio from before `multiple` wrote can hold the names as one text, joined by commas. When the manifest declares the setting `multiple`, Studio splits that text at the commas, trims each part, drops the empty and repeated parts, and keeps the list from then on.

A setting with no default must be given before an instance can be made. A setting can say `"required": false`: then
the user may leave it out, and the plugin is sent no value for it, so the plugin must work without it. It is for a
file, a secret or another setting that only adds something, such as the trigger rules file of a decoder. `required`
is `true` when the manifest does not say, and a setting with a default is never missing.  A decoder is not given its
place by a setting: Studio adds the port or link the user chose, as `place`, to the instance's settings.

The Add sheet of a **fixture** type shows an optional setting that has no default. It is an empty field marked
"(optional)". The setting can be a `path` (the field has a Browse button), a `string`, `bytes`, a `port` or a `link`. A
field that stays empty sends no value.

Studio does not show a `bool`, an `int`, a `number` or an `enum` that has no default, because its control always holds
a value. Give it a default if the sheet must show it. Studio does not show a `duration` or a `secret`. A decoder, a
modifier, a generator or an adapter has no sheet that shows its settings.

Labels and help texts come from the manifest, may be given in several languages (`labels.en`, `labels.de` and so on,
the best match is shown), are plain text only, and have limits. **A manifest string is data, never markup, and is
never used as a format string.** The GUI wraps its own words in `tr()`; a plugin's words are shown as they are.

The page is built from the parameters by one generic form with the accessible names the GUI rules require (the
parameter's label is its accessible name, the unit is part of it), keyboard order from the declared order, and
targets of at least 24 px. A plugin cannot change that.

Validation is done by the **agent** from the manifest, then the values are sent. A plugin is always sent valid
values, and a plugin may still refuse a combination with a reason (`params.changed` error), which the form shows
beside the field.

**State, and the setup that uses a plugin.** Two things are kept, in two places:

| What | Where | Why there |
|---|---|---|
| The **binding**: this port is a fixture of type T from plugin P, or this link has behaviour T from plugin P, with its parameter values (never a `secret`) and the `on_timeout` choice | With the setup, so it travels with the file | A setup opened on another computer, or after the plugin is removed, must still say what it was made of, and must save again unchanged |
| The **run state**: the rule set the plugin last sent, secrets, anything the plugin stores | The agent's private area, `plugins/<id>/instances/` | It is this computer's, can be large, and is rebuilt by the plugin |

Rules for the binding, whatever the plugin's state (the screens are in `screens/10-plugins.md`):

- **A setup is never changed or refused because a plugin is missing, off, blocked, unlicensed, failed or
  incompatible.** The port stays a port, as a plain fixture that says nothing, with its name, place and links. A
  link with a behaviour passes data unchanged (or is faulted, if the user chose fail-closed). A generator stops.
- The binding is read and written back **as it was read**, including a plugin id and parameters this Studio knows
  nothing about. Parameters are validated only when the plugin is present; an unknown plugin's values are kept
  as opaque JSON, with size and depth limits.
- When the plugin becomes available, its instances are made again from the bindings, without a prompt.
- Only the user removes a binding.

**Where the binding is written (decision 13): in the topology file.** The owner asked for this additive change to
the schema, so that a setup that is shared says which plugins it needs and where to get them. A port or a link
may carry a list:

```json
"plugins": [
  { "id": "com.example.modbus-fixture", "kind": "fixture", "type": "meter", "name": "Modbus fixture",
    "publisher": "Example Ltd", "key_id": "<hex>", "version": "1.2.0",
    "get_it_from": "https://example.com/plugins",
    "params": { "address": 17 }, "on_timeout": "fail_open" }
]
```

- A port has at most one fixture type or one generator, and any number of decoders. A link has any number of
  modifiers and decoders. **The order of the list is the order modifiers are applied in.**
- `kind` is what the plugin provides there: `fixture`, `generator`, `modifier` or `decoder`. A kind this
  Studio does not know is kept as it is, so a newer setup still opens.
- `id` is the plugin's manifest id, which is the identifier. There is no second identifier such as a UUID. For a
  signed plugin `key_id` says whose it was, so that a different plugin with the same id is noticed.
- `name`, `publisher`, `version` and `get_it_from` are for a person who opens the setup without the plugin.
  They are plain text with the manifest's text rules. **Studio shows `get_it_from` and never opens or fetches
  it.** It is copied from the manifest's author address when the binding is made.
- A `secret` parameter is never written.
- A reader that does not know the plugin keeps every entry and writes it back as it was read.

This is a change to the schema and to `vss_config`'s reader and writer. `vss_core` is not touched. The key is
optional and the file's `version` stays 1. The reader refuses a key it does not know, so a Studio built before
this list does not open a setup that has it. The alternative that was not
taken is a file beside the setup (`<name>.plugins.json`), which needs no schema change but is lost when a
person sends only the setup. The running setup that the agent keeps (`running-setup.json`) holds the same list.

### 7.9 Limits per plugin (defaults, set in the host, never raised by a manifest above the host's maximum)

| Limit | Default |
|---|---|
| Instances | 16 (maximum 256) |
| Frames per second in | 2000 sustained, burst 4000 |
| Bytes per second in, and out | 8 MiB |
| Outstanding requests | 32 |
| Log lines | 100 per second, 64 KiB per second |
| Outstanding inline batches | 1 per instance and direction |
| Rule sets | 256 rules each, 4 sets |
| Open files, processes, memory | By the sandbox (section 9.3) |

Over a rate: the host stops reading the channel for the rest of the second (back-pressure), and a plugin that keeps
doing it for 10 seconds is killed as `misbehaving` with the limit's name.

### 7.10 Panels

A plugin often needs a place of its own on the main screen: Diagnostics and replay needs a Record button, a list of
recordings and a way to play one. Before panels, the only way to reach such a plugin was the Add menu of the Plugins
page, which asks for every setting of an extension point in one dialog and shows what the plugin runs as a list of
instances. That suits a decoder with one setting. It does not suit a tool that a person uses over and over.

A **panel** is a tab that Studio draws and the plugin fills. It sits in the bottom area beside the Monitor. The plugin
declares it in the manifest and sends its content as a *view*: a list of controls, lists, notes and actions, all plain
data. Studio draws the view with its own widgets, so the look, the keyboard use and the screen reader names are
Studio's, and a plugin cannot draw anything else or run code in Studio.

**What the manifest says.**

```json
"contributes": {
  "panels": [
    {
      "id": "recorder",
      "title": { "en": "Recorder" },
      "description": { "en": "Record the traffic of ports and links, and play it back." },
      "place_actions": [
        { "id": "record-place", "label": { "en": "Record this port" }, "kinds": "port" },
        { "id": "record-link", "label": { "en": "Record this link" }, "kinds": "link" }
      ]
    }
  ]
}
```

An extension point can name the panel that manages it with `"panel": "recorder"`. Studio then leaves it out of the Add
menu, because the panel makes its instances (`panel.instance`). The key must name a panel of the same manifest. At most
4 panels, and at most 4 `place_actions` for each. A plugin that uses panels writes `"min": "1.3"` under `requires.api`.

**What happens.**

1. Studio opens the tab when the plugin is available, as a tab behind the one in front, unless the user closed it
   before (Studio remembers that, and **Reset layout** forgets it). The user opens a closed tab from the View menu, the
   Recording chip, a `place_action`, or the **Open** button of the plugin's page. Studio sends `panel.open`. The
   plugin answers with `panel.state`.
2. The plugin sends a new `panel.state` whenever the view changes. Studio does not poll.
3. The user edits a control, presses an action or chooses a row. Studio sends `panel.event`. The plugin changes its own
   state and sends the new view. Studio never changes a value on its own, so the plugin is the single owner of the state.
4. When the plugin has to make or stop an instance (a recording, a replay), it sends `panel.instance`. Studio checks the
   parameters against the manifest, as it does for the Add menu, and makes an instance that is not saved with the setup.
5. `activity` in the view puts a chip in the status bar while the plugin records or plays. The chip names the plugin,
   and pressing it opens the panel. A plugin cannot read traffic without a sign on the screen.

**Why a view and not a form of the manifest.** A panel changes while it is open: a list gets a row when a recording
ends, a button turns off while a replay runs. A static form in the manifest cannot say that. A view that the plugin
sends can, and it needs no more than the vocabulary of controls that the Add dialog and the bundle dialog already
share, plus a list.

**Limits.** A view is at most 64 KiB, 64 controls, 4 lists of 500 rows, 4 notes and 32 actions. The host takes at most
5 views in one second for one panel. Text is plain text with control characters and direction marks removed, and a
panel shows the plugin's name beside its title so a person knows who wrote the words.

**How Studio draws it.** The dock's title names the panel, so the page starts with one line: the plugin's name, the
panel's `description` and a **Configure** button that opens the plugin's page in Plugins. A plugin whose panel needs a
setting before it can work says so in the view (a note and a disabled action), and the person goes to Configure. The
groups of the view stand side by side as columns when the tab is wide enough for each (about 280 pixels, twice that for
a group with a list), and one under another when it is not. A group with a fixed-width note, such as a log, gets twice the
width of the others.

**Not in this release.** A panel cannot draw a chart, a picture or a custom widget. A plugin cannot bring its panel to
the front on its own: only the user, or a menu entry the user chose, does.

### 7.11 Device sessions

A plugin that manages a board needs the board's serial device to itself for a while: it puts the board into its
bootloader with DTR and RTS, changes the speed and talks to it byte by byte. No other extension point gives that. An
instance of a generator writes to a port of the setup, whose speed and lines belong to the setup.

- **The plugin asks, the host holds the device.** `device.open` takes a path of `device.list`. The plugin never has a
  handle, so a confined plugin can do this, and the host can always take the device back.
- **A port of the setup that uses the device is in the way.** `device.list` names it. The plugin must say `take_over` to
  have it stopped, and a plugin asks the person first. The port keeps its name and links, and starts again when the
  session ends: on `device.close`, when the plugin stops or fails, or when Studio closes.
- **The host times the steps.** A reset into a bootloader is a few changes of two lines with waits of 50 to 100 ms.
  `device.steps` carries them out on the thread of the device, whatever the plugin and its channel do.
- **The same device, not the same name.** A board with its own USB port goes away when it restarts and can come back
  under another name. `device.reopen` looks for the identity of the device and not for its path.
- **Permission.** `serial.session`. It is an amber permission: a program that can reset and write a board can also erase
  it.

Each open device has a thread in the host, because opening a device and changing its lines are driver calls that can
take long. `device_hub` (`libs/vss_plugin_host`, `device_point.hpp`) keeps them.

### 7.12 Chosen files

A confined plugin cannot open a file that the user picks. The host reads and writes it for the plugin (`file.*`), and only
a path that came from the user: the value of a `path` control or of a `path` question that Studio's own window sent in a
`panel.event`. What the plugin shows in a control does not count until the user gives it. This is how `fs.read` and
`fs.write` are carried out.

A file is written beside its target and takes its place when it is whole, so a backup that fails leaves no half file
under the name of a good one.

## 8. Trust, signing and verification

### 8.1 Trust levels, with what is checked

| Level | Condition | The user sees | Loads |
|---|---|---|---|
| Official | The signature verifies with a key that the **official key list** names for plugins (section 8.9) | The Virtual Serial Studio badge and "Signed by Iain Chesworth Labs" | Yes (if the licence permits) |
| Third-party signed | The signature verifies with a key that is not official, and the user has trusted that key | The author's name from the key's record and the label "Not verified by Virtual Serial Studio" | After the user trusts the key and the plugin |
| Third-party unsigned | No signature | "Unofficial plugin. It can do anything Studio can." | After an explicit confirmation, and only in a sandbox of at least `partial` unless that is overridden (section 9.2) |
| Signed, key unknown | A signature that names a key found nowhere on this computer. It **cannot be checked**: a signature names its key by id only, and the key itself is not in the file | Treated as unsigned for the decision, with the key's id shown: "Signed by an author you have not trusted" | As unsigned, or after the key is trusted |

A signature **proves who signed it and that the files were not changed afterwards**. It does not prove that the plugin
is safe. The interface never says that a plugin is verified. The word appears in one place only, the label of a
plugin that someone else signed: "Not verified by Virtual Serial Studio" (decided by the owner).

### 8.2 Files and the signature

```
plugin.json        the manifest, readable as it is
plugin.sig         a vss::signed_file envelope, purpose "plugin"
<other files>      listed in the manifest with their hashes
```

The signature is **not a second scheme**. `docs/licensing.md` proposes one envelope for every signed file,
`vss::signed_file` (`{format, purpose, key_id, payload, signature}`, Ed25519, the signed message being
`"VSS-SIGNED-FILE-1" 0x00 <purpose> 0x00 <payload>`), with a trust list whose entries carry a key id, a purpose,
a public key and a validity window. A plugin signature is that envelope with the purpose `plugin`:

```json
payload = { "plugin_id": "com.example.modbus-fixture",
            "version": "1.2.0",
            "manifest_sha512": "<hex of the exact bytes of plugin.json>" }
```

- The payload names the manifest by the hash of **its exact bytes**, so there is no canonical form to get wrong,
  and `plugin.json` stays a plain file a person can read. The verifier hashes the manifest bytes it holds and
  compares, then checks `plugin_id` and `version` against the parsed manifest.
- The purpose is inside the signed message, so a licence signature can never pass as a plugin signature, nor a
  plugin signature as a revocation list (purpose `plugin-revocations`).
- The manifest lists every file as `{path, size, sha512}`. The verifier checks each, and that no other file is in
  the directory.
- The public key comes from the official key list (section 8.9), from the administrator's `allow_keys` or from
  the user's approved keys, never from `plugin.sig` and never from the operating system's certificate store. A key of another purpose does not verify a plugin, even if it is official.
- Delegation (an official key signing an author's key) is not in the first version.

This makes `libs/vss_plugin` depend on the `vss::signed_file` part of `libs/vss_license`, which the licensing work
builds. If that part is not merged when slice 1 starts, slice 1 begins with the manifest parser and the hashing,
and the signature check follows (section 18).

**Algorithm choice.** Ed25519, as `docs/licensing.md` proposes, and whichever implementation the owner picks there
(question 5 of that page; a vendored Monocypher is its recommendation and this page's). The reasoning, for the
record:

| Option | Cost |
|---|---|
| A small vendored implementation (Monocypher, about 3000 lines in two files, public domain or BSD-2-Clause) | A new third-party file in `THIRD_PARTY_NOTICES.md`, and the licence audit that is already decided covers it. Same code on every platform, no `#if`. **Recommended** |
| The operating system's cryptography (CNG, CryptoKit, OpenSSL) | Three code paths, and OpenSSL as a dependency on Linux. Against the rule to pick files in CMake and not to use `#if` |
| Qt's `QCryptographicHash` for hashing | SHA-512 only; no signatures |

**Decided (decision 6): the vendored Monocypher.** Signatures as X.509 certificate chains from the owner's own
certificate authority, checked by each operating system's code, were weighed in the review and not taken: Linux
has no such service of its own, three implementations would have to agree, and licence files would have had to
follow or use a second scheme. The envelope carries a `format`, so a second kind of signature can be added for
third parties later without changing how official plugins are checked.

### 8.3 The hash that a decision is tied to

`plugin_hash` is **SHA-512 over the sorted list of `path NUL size NUL sha512-of-file NL` for every file**, computed by
the verifier, for every plugin, signed or not. For a signed plugin the manifest's own list must equal it exactly.
The user sees the first 16 hex characters. A trust decision is stored for `(plugin_id, plugin_hash)`, so any change
to any file, a rename, an added file or a different manifest is a different hash and asks again.

Because the executable may itself load more files (an interpreter's libraries), the manifest says what it runs
(`runtime`), and a plugin that needs an interpreter lists the **interpreter in `requires.runtime`** by name and the
host reports it but does not hash the system's copy. A plugin should ship what it runs. This is stated on the Plugins
page ("Uses the Python on this computer. Its libraries are not covered by the signature.") because it is a real hole
in what a signature proves, and hiding it would make the badge a lie.

### 8.4 Trust decisions

The store is `trust.json` in the agent's private directory (mode 0600 / per-user ACL), written atomically (write,
flush, rename).

| Record | Content |
|---|---|
| `keys` | `key_id`, the public key, the name the user saw, when and by whom it was trusted |
| `plugins` | `plugin_id`, `plugin_hash`, trust level at the time, `enabled`, the permissions the user **granted** (a subset of the declared), the date, the sandbox level required |
| `ledger` | `revocation_serial`, the clock high-water mark (section 8.5) |

- The decision dialog lists what the plugin declares: the extension points, **every permission with a plain sentence**,
  the signer, the hash, and the sandbox level this computer can give. The user can untick permissions the plugin lists
  as optional; a plugin that was refused a required permission cannot be enabled.
- **A changed plugin asks again.** New hash, same id: the old record stays (for "last trusted version") and a new
  decision is asked. A change that only **adds a declared permission** is called out ("This version asks for more
  than the last one: network access").
- Trusting an author key is a decision about *future* plugins by the same key. It is shown separately and can be
  undone, and undoing it moves their plugins back to `untrusted`.
- No decision is ever taken by a plugin, a file in a plugin directory or the agent's protocol. Only the Studio
  window's prompt writes to the store, and `vss_cli plugin trust` after an interactive confirmation.

### 8.5 Revocation, expiry and the clock

The framework has no network code of its own, so:

- **The revocation list** is a signed file, `revocations.json`, shipped inside each release (and importable by the
  user from a file: Plugins > Import revocations). It holds a `serial` (increasing integer), `issued_at`, and lists of
  revoked `key_id`s, revoked `plugin_hash`es and revoked `plugin_id` + `max_version`. It is signed with an **official
  key** and the envelope has its own purpose, `plugin-revocations`. The verifier accepts a list only with a
  higher `serial` than any it has seen, and stores the highest in the trust ledger. A list that fails to verify is
  ignored and reported; a list with a lower serial is ignored silently.
- A revoked plugin or key is `rejected: revoked` at the next check. A running plugin is stopped within a second of
  the list being applied.
- **Expiry.** The manifest has `not_after` (a date; official plugins get a bounded lifetime, and the owner's signing job
  chooses it). **How long is not settled.** The owner's first thought was 28 days. This page recommends against
  a period that short: an expired official plugin does not run and has no "Run anyway", and the framework fetches
  nothing itself, so every official plugin, the ones that come with Studio included, would stop 28 days after it
  was signed until a new copy was installed, every month, and a computer that is kept offline would lose them for
  good. The recommendation is that `not_after` runs to the signing key's `valid_to` (two
  years in the example of section 8.9), that a plugin signed with a mistake is stopped by the revocation list,
  and that anything meant to lapse monthly is the licence's period (`docs/licensing.md`), which has a grace
  period and a renewal path built for it. An expired plugin is `rejected: expired`. There is a grace choice: the page offers "Run anyway for this
  session" only for **unsigned and third-party** plugins, never for an official one, since an official plugin has an
  update path and a user can always take it.
- **The clock.** The wall clock is only trusted to go forward. The ledger keeps the highest time seen (from the
  system, from a revocation list's `issued_at`, from a signature date). An expiry is checked against
  `max(system now, high-water mark)`. Setting the clock back does not revive an expired plugin. This is a
  **deterrent**, as for licences in `editions.md`: a user who deletes their own ledger defeats it, and the page says
  nothing stronger.
- **Keys** come and go by the official key list of section 8.9. A signing key that is replaced is taken out of
  that list, which revokes it. The first version has no date inside a signature, so there is no "signed before
  the key ended" case to judge.

### 8.6 Administrator policy

A policy file `policy.json` in the machine configuration directory (`%ProgramData%\Virtual Serial Studio\`,
`/etc/virtual-serial-studio/`, `/Library/Application Support/Virtual Serial Studio/`):

```json
{
  "policy_version": 1,
  "allow": "official_only",         // official_only | signed | any (default: any)
  "allow_keys": [                   // with "signed": these third-party keys are pre-trusted
    { "key_id": "<key id>", "public_key": "<64 hex characters>", "name": "<author>" }
  ],
  "deny_plugins": ["<plugin_id>"],
  "min_sandbox": "partial",         // none | partial | full (default: partial)
  "allow_no_sandbox": false,        // may a user override the minimum for one plugin (section 9.2)
  "user_plugins": true,             // is the per-user plugin directory searched (section 5.2)
  "on_timeout": null,               // "fail_open" | "fail_closed" | null (do not force)
  "permissions_denied": ["net.outbound"],
  "update_check": true,             // may Studio check for updates (default true; false turns it off)
  "machine_plugin_folder": "<absolute path>"  // where plugins for everyone are (default: the folder in section 5.2)
}
```

- Read at start and when the file changes, on every platform with the same code.
- The file must be owned by an administrator and not writable by the user (Windows: owner `Administrators` or
  `SYSTEM` and no write for `Users`; elsewhere: owned by root, no group or other write bit). **A policy file that
  fails that test, or does not parse, is treated as `official_only`**: fail closed, with a banner: "A policy file was
  found and could not be trusted, so only official plugins will run." A missing file is the default.
- `allow_keys` is how an organisation adds its own signing keys: the administrator lists them here, each with
  its public key, because a signature names its key by id only and the key has to be on the computer already.
  A key id, here and everywhere, is 1 to 64 lower-case letters, digits and hyphens: what a signed file can carry.
  A user who
  controls their own computer approves a key in their own trust store (section 8.4). Neither looks in the
  operating system's certificate store, which trusts every public web authority and would let in far more than
  is meant.
- **`update_check`** is a boolean, `true` when the key is left out. `false` turns off the update check of Studio
  ([Online updates](updates.md)): no check on the timer and no check by hand, and the menu item and the button are
  disabled with "Update checks are turned off by your administrator." It is not a plugin rule, and it does not turn
  the check on: the user's own setting still decides whether the timer check runs (it is off until the user turns it
  on).
- **`machine_plugin_folder`** is an absolute path in UTF-8, at most 1024 bytes, with no control character. It
  replaces the machine plugin folder of section 5.2. The policy file does not move. A policy that is not read
  (missing, not trusted, or not valid) moves nothing. Studio uses the folder only when nobody but an administrator
  can change it (`who_can_write`; when the folder is not there, the nearest folder above it that is). Otherwise
  the machine folder is left out of the search, and `vss_cli plugin list` says why. Installing with
  `--for-everyone` uses the same folder and the same rule. The Windows plugin installer takes the folder with
  `/PLUGINDIR=`; the Linux packages cannot be moved.
- **The update check does not fail closed.** A policy file that fails the ownership test above, or does not parse,
  is treated as `official_only` for plugins. The update check ignores such a file and follows the user's setting,
  because the worst an attacker gains by forcing a check is one request for a public file
  ([Online updates](updates.md), section 6.3).
- A policy narrows what the user can do. It never grants beyond what the user decides. A user cannot widen it from
  Studio, and the page says "Set by your administrator" with the reason.

### 8.7 Licence and edition

The host asks the licensing work's one question, as `docs/licensing.md` has it (built as `vss::plugin::check_licence` in
`libs/vss_plugin/src/licence.cpp`, which the plugin host calls at every scan of the plugin folders):

```
entitlement licence_service::check(feature) ->
    { granted: bool, reason: reason_code, licence_id, days_left }
```

with the feature names `plugins.official` and `plugins.<plugin id>`. The plugin framework owns the plugin ids.
The host calls it when verifying an official plugin, and again when the licence state changes. A plugin that is not
granted is `disabled: not_licensed`; the reason code is the licence service's and the screens show its sentence
unchanged. Verification never looks inside a licence, and the licence code never sees a plugin's files.

Points taken from that page, so the two stay in step:

- **An official plugin checks the licence itself as well**, with the same library, because Studio is GPL and can be
  patched. The host's check is for telling the user the truth; the plugin's own check is the enforcement.
- **A plugin that is running when the grace period ends keeps running until it is stopped** (decision 8 of that
  page). The host does not kill on a licence change; it refuses the next start.
- **The version window** (`updates_until`) needs a release date in the signed manifest. The manifest gains an
  optional `released` date for it (section 13).
- A third-party or unsigned plugin is never asked about a licence.
- **The plugin gets the file through the host.** With the engine capability `licence_file`, an official plugin (or one
  that was granted the permission `licence.read`) sends `licence.get` and is answered with `licence.file`; it tells the host what it found
  with `licence.report`. The host does not act on the report. [The plugin API reference](plugin-api-reference.md)
  has the members and limits.

### 8.8 The verifier's interface

A library with no Qt and no I/O of its own beyond reading the bytes it is given (`libs/vss_plugin`, namespace
`vss::plugin`), so that tests drive it with memory and a fake clock. The outline, not final code:

```cpp
struct public_key { std::array<std::uint8_t, 32> bytes; };
struct key_id { std::array<std::uint8_t, 8> bytes; };

enum class trust_level { official, third_party_signed, unsigned_, signed_unknown_key };

struct verify_input
{
    std::span<const std::byte> manifest_bytes;
    std::optional<std::span<const std::byte>> signature_bytes;   // plugin.sig
    std::span<const file_digest> files;                          // measured by the caller
    std::span<const public_key> official_keys;
    std::span<const public_key> trusted_keys;                    // user-trusted
    const revocation_list* revocations;                          // may be null
    std::chrono::sys_seconds now;                                // already max(system, high-water)
};

struct verify_result
{
    plugin_manifest manifest;
    trust_level level;
    plugin_hash hash;
    std::optional<key_id> signer;
};

// Pure: same input, same output. Each failure is a vss::result error with a reason
// from `plugin_errc`, listed in section 12.
vss::result<verify_result> verify(const verify_input&);

// Reading, hashing and trust-store operations:
vss::result<manifest> parse_manifest(std::span<const std::byte>);
vss::result<revocation_list> parse_revocations(std::span<const std::byte>,
                                               std::span<const public_key> official);
class trust_store;   // load, save (atomic), find(plugin_id, hash), add_key, add_decision, ledger
```

`verify` is pure so it can be fuzzed and tested on vectors. The file reading and hashing that produce
`file_digest` are a separate function, so the same function can be run on the open handles at start (section 5.4).

**Keys and the signing job.** The verifier takes public keys as input. The set of official public keys is compiled in
from a file in the repository containing **public keys only**, which the owner places. Nothing in this work creates,
stores or handles a private key, a signing token or a certificate. A signing tool (`vss_plugin_sign`) may exist as a
library function used by the owner's signing job; the repository will not contain a private key, and the tests use
**throwaway keys generated in the test process from a fixed documented test seed, marked TEST ONLY**. The owner is
asked to confirm that fixed test seeds are acceptable (decision 7), since they are test vectors, not secrets.

### 8.9 Keys: the root, the key list and the owner's procedure

Decision 8. Official signatures use plain Ed25519 keys under a key list that a root key signs. It is the shape of a
certificate authority with the certificate replaced by one line of a signed list.

| | What it is | Where it lives | When it is used |
|---|---|---|---|
| **Root key** | An Ed25519 key pair | The private half offline, with the owner, kept as the owner's root certificate authority is. The public half is compiled into Studio (a current one and a next one, so the root itself can be replaced by a release) | Only to sign a new key list |
| **Signing keys** | Ed25519 key pairs | The private half in the secret store of the owner's signing job, or on a hardware token | To sign an official plugin or a revocation list |
| **The official key list** | A `vss::signed_file` envelope with the purpose `key-list`, signed by the root | Public. The first list is `libs/vss_plugin/keys/official-keys.json` in the repository, signed on 14 November 2026. **It is built into `libs/vss_plugin`** (`CMakeLists.txt` reads the file into the library), so every build that checks a plugin has it. Importing a newer list from a file, as a revocation list can be, is not built | Read by the verifier |

So there are two secrets, and neither is ever on a computer that runs Studio or in this repository.

```json
{ "key_list_version": 1, "serial": 4, "issued": "2026-11-13",
  "keys": [
    { "key_id": "plugins-2026", "public_key": "<64 hex characters>", "purpose": "plugin",
      "name": "Virtual Serial Studio plugins", "valid_from": "2026-11-01", "valid_to": "2028-11-01" },
    { "key_id": "revocations-2026", "public_key": "<64 hex characters>", "purpose": "plugin-revocations",
      "name": "Virtual Serial Studio revocations", "valid_from": "2026-11-01", "valid_to": "2028-11-01" }
  ],
  "revoked": [] }
```

- **Checking a plugin.** The verifier checks the root's signature on the list, finds the signature's `key_id` in
  it, checks that the key's purpose is `plugin`, that today is inside its dates and that it is not in `revoked`,
  and then checks the plugin's signature with that key.
- **The newest list wins.** The verifier keeps the list with the highest `serial` it has seen, in the ledger of
  section 8.4, so an old list cannot be put back to bring a revoked key to life.
- **How a new list reaches a computer.** The framework has no network code, so the design has three routes: inside a
  Studio release, beside a plugin (a plugin folder may hold a newer `official-keys.json`), or as a file an
  administrator or a user imports. Delivering a list over the update feed is left out of the first version
  ([Online updates](updates.md), section 10). **Only the first, a list inside the release, is built**, and it is the list
  that was signed on 14 November 2026. A key list beside a plugin would today be refused
  as `unlisted_file`, for a plugin that lists its files, and nothing reads a key list from there or imports one
  outside the tests.
- **Replacing a signing key:** add its line, sign a list with the next serial. **Revoking one:** move its id to
  `revoked`, sign a list with the next serial. **A lost root:** a new root needs a new Studio release, which is why
  a next root is compiled in beside the current one.
- **A key's dates cover what it signs.** The signing job refuses to sign a plugin whose `not_after` is later than
  its key's `valid_to`.
- **Licence keys are not in this list.** The owner decided on 13 November 2026 that licence files do not use
  the plugin key list. The list holds the purposes `plugin` and `plugin-revocations` only, and the verifier
  refuses a line with any other purpose. How a licence key is trusted is for `docs/licensing.md` to say, and
  nothing here changes that page. The two share only the `vss::signed_file` envelope, whose purpose string keeps
  a signature of one kind from passing as the other.

**The owner's procedure, in outline.** The owner runs these; nothing in this work holds a key. OpenSSL 3 makes and
uses Ed25519 keys. `tools/plugin_sign.py keygen` calls OpenSSL to make a key and writes the key file safely. **The
owner's keys should be protected with a passphrase.** Without one, anyone who can read the key file can sign as that
key.

```
# Once, on the offline computer: the root key, then one key for each signing key.
python3 tools/plugin_sign.py keygen --out root.key --key-id root-2026 --passphrase-file root.pass
python3 tools/plugin_sign.py keygen --out plugins-2026.key --key-id plugins-2026 --passphrase-prompt

# Sign with a key. The same passphrase option is given to every command that takes --key.
python3 tools/plugin_sign.py key-list --key root.key --key-id root-2026 --passphrase-file root.pass \
    --payload official-keys.payload.json --out official-keys.json
```

- `keygen` prints the public key as 64 hex characters, which is the text for the key list, and then the key id when
  `--key-id` is given. `public-key --key plugins-2026.key` prints the same text again.
- `keygen` makes the file itself, and refuses a file that exists. The file can be read by its owner only: mode 0600
  on Linux and macOS, and on Windows only the current user (`icacls`). It is removed if anything fails afterwards.
  The private key is never printed.
- With a passphrase the key file is encrypted (PKCS#8, AES-256). The passphrase comes from one of three options, and
  at most one may be given: `--passphrase-file PATH` (the first line of the file), `--passphrase-env NAME` (the
  value of the environment variable `NAME`) or `--passphrase-prompt` (asked on the terminal, twice for `keygen`).
  There is no option that takes the passphrase itself, because a command line is kept in the process list and in
  the shell history, and the passphrase is never read from standard input. The script passes it to OpenSSL in the
  environment of that one process. Keep a passphrase file on the offline computer only, outside the repository.
- A key file with a passphrase is refused when no passphrase option is given. The script never waits for a prompt
  from OpenSSL.

The raw OpenSSL commands do the same work and stay as the alternative. They write a key file without a passphrase
unless `-aes-256-cbc` is added, and `-out` makes the file with the default permissions, so restrict it first (`umask
077` on Linux and macOS).

```
openssl genpkey -algorithm ed25519 -aes-256-cbc -out plugins-2026.key
openssl pkey -in plugins-2026.key -pubout -out plugins-2026.pub

# The 32 bytes of a public key as hex, for the key list or for Studio's source.
openssl pkey -pubin -in plugins-2026.pub -outform DER | tail -c 32 | xxd -p -c 32

# Sign the bytes of a message (the envelope's signed message, section 8.2).
openssl pkeyutl -sign -inkey root.key -rawin -in message.bin -out signature.bin
```

`tools/plugin_sign.py` builds the message and the envelope around the last step. It is given the path of a key and
calls OpenSSL; it stores nothing. The root public key and the first key list are placed in the repository by the
owner, as public files.

**Other people's keys.** A third-party author makes an Ed25519 key in the same way, with `keygen` or with OpenSSL,
and signs with it. No root is involved: the key is trusted by a user in their own store, or by an administrator in
`allow_keys`. **Such a key can never make a plugin official.** Only a key in the official key list, which a root
key has signed, does that. A key on a hardware token works where the token can sign with Ed25519.

**How a user gets an author's public key** (decided by the owner). `plugin.sig` carries no public key, on
purpose: a key taken from the file being checked proves nothing. The author publishes a small **public key
file**, and the user imports it on the Plugins page.

```json
{ "key_file_version": 1,
  "key_id": "acme-2026",
  "public_key": "<64 hex characters>",
  "name": "Acme Ltd" }
```

- The file holds a key id, the 32 bytes of the Ed25519 public key as 64 lower-case hex characters, and the
  author's name. Nothing in it is secret. It is read as strictly as every other file here: an unknown key, a key
  given twice or a wrong type is an error.
- **Import, then compare, then approve.** The user chooses the file on the Plugins page. Studio shows the key
  id, the name and the key's **fingerprint** (the first 16 hex characters of the SHA-512 of the 32 key bytes, in
  groups of four). The user compares the fingerprint with the one the author published somewhere the user
  trusts: the author's site, a download page, a message from the author. Only when the user confirms is the key
  stored in the trust store (section 8.4), and only from then on does a signature made with it count.
- **The file may be bundled.** An author may ship the key file next to the plugin, or inside its folder, so that
  the user has it to hand. That is a convenience for the import and nothing more: **Studio never approves a key
  because it lies in the plugin's own folder**, never imports one by itself, and never ticks the confirmation
  for the user. Whoever changed the plugin could have changed a key beside it, so the comparison with what the
  author published elsewhere is the step that counts. Studio says so in the import dialog when the file comes
  from inside a plugin folder.
- A key id that an official key or an administrator's key already has cannot be imported. A key id the user
  already approved with a different key is refused as well: an id never silently changes its key.
- Until the key is imported, a plugin signed with it is treated as unsigned, with the key's id shown, and can
  be run only by the decision an unsigned plugin gets.
- An administrator does the same for everyone with `allow_keys` in the policy (section 8.6).

**What exists.** The root public keys are in `libs/vss_plugin/src/official_roots.cpp` (`root-2026` and
`root-next`). The first key list, as the text that is signed, is `libs/vss_plugin/keys/official-keys.payload.json`;
the README beside it has the owner's command to sign it. `tools/plugin_sign.py` builds the three signed files
around an OpenSSL call, and `keygen` makes a key file.

## 9. Permissions and sandboxing

### 9.1 Permissions

A manifest declares what the plugin asks for; the user grants some or all; the host grants nothing else. Each is a
name and, for some, a scope.

| Permission | Allows | Notes |
|---|---|---|
| `ports.read` | List ports, links, counters and state | Default for most |
| `traffic.tap` | Copies of traffic of the ports and links named by an instance | Bounded queue; drops are counted |
| `ports.write` | Write bytes to the ports of its own instances | |
| `topology.modify` | Create, remove and connect ports and links through the proxy | Audit recorded |
| `modifier.inline` | Hold bytes of a link in the path | Needed for T1 |
| `faults` | Inject faults, set rules | |
| `serial.devices` | Enumerate devices on the computer | |
| `serial.session` | Have a serial device to itself: send, receive, change the speed, DTR and RTS | Section 7.11 |
| `fs.read` / `fs.write` | Read/write below a named directory chosen by the user (a parameter of type `path`) | Scoped; never `/` or a drive |
| `data.private` | Read and write its own data directory | Always granted |
| `bundle.section` | Add a section to a support bundle | The user sees the section, its preview and its tick box in Studio's own dialog (section 19) |
| `licence.read` | Read the licence file of this computer | May read your licence file, which holds your name. The host sends the file and the plugin checks it with the licence library (section 8.7) |
| `net.listen` | Listen on a declared address and port | Loopback unless stated; shown |
| `net.outbound` | Connect to declared hosts | Shown. Not granted by default. A plugin never uses Studio's own connection, which is the update check only, and the policy can deny |
| `process.spawn` | Start child programs | Child processes are inside the same sandbox and job |
| `clipboard`, `ui` | **Never**. There is no such permission: a plugin has no window |

A permission is **required** or **optional** in the manifest. A plugin refused a required one cannot start; one refused
an optional one starts and is told, in `hello_ack`, what it got.

### 9.2 What each operating system can do

The launcher applies the strongest it can and reports the level it reached (`full`, `partial`, `none`) with the list of
what was **not** applied. Studio shows that, never the level asked for.

| | Windows | Linux | macOS |
|---|---|---|---|
| Process containment | **Job object**: kill on close, active process limit, memory limit, UI restrictions (no desktop, clipboard, handles to others), CPU rate | **Process group**, `PR_SET_PDEATHSIG`, `no_new_privs`, cgroup v2 limits where the user session has a delegated cgroup | **Process group**, `setrlimit` limits, `posix_spawn` with `POSIX_SPAWN_SETSID` |
| Filesystem | **AppContainer** (or a restricted token plus low integrity where AppContainer fails). The plugin directory gets a read ACE, and the data directory a write ACE, for the container's SID | **Landlock** (kernel 5.13 and later) for read-only plugin directory and a read/write data directory; **mount namespace** with an empty root where user namespaces are enabled | **Seatbelt profile** by `sandbox_init`, generated from the grant: plugin directory and data directory only |
| Network | AppContainer without the `internetClient` and `privateNetworkClientServer` capabilities: none; the capability is given only for `net.*` grants | A **network namespace** with no interfaces where user namespaces are enabled; otherwise seccomp denies `socket(AF_INET...)` and `AF_INET6` when the grant is absent | The profile denies `network*` unless granted |
| System calls | AppContainer plus the job restrictions; `ProcessSystemCallDisablePolicy` (Win32k) | **seccomp-bpf** deny-list of dangerous calls (`ptrace`, `mount`, `bpf`, `keyctl`, `kexec_*`, `perf_event_open`, `userfaultfd`), allow the rest | The profile |
| Other processes | AppContainer cannot open processes outside; the job has no access to others | A PID namespace where available; otherwise `ptrace` is denied by seccomp, and `/proc` is not readable beyond itself | The profile denies `process-info*` and `signal` to others |
| What does **not** work | Python or Java runtimes outside the AppContainer-readable area (the host adds an ACE where the user installs one, and says so); a drive under a user profile may not be readable by the container | Distributions with user namespaces disabled (some hardened ones) lose the network and mount isolation; the level is `partial`; kernels before 5.13 lose Landlock | `sandbox_init` is deprecated (but works and is what the system's own tools use); an unsigned binary on Apple Silicon must still be signed ad hoc by the author |

**How the level is worked out.** The launcher reports each part it applied: containment, file system, network,
other processes, system calls, user interface and limits. The level follows from the parts by one rule on every
system. `full`: all of them. `partial`: the file system is closed to the plugin and it cannot escape the host's
kill, and one or more of the others is missing. `none`: anything less. Limits on memory or on the number of
processes alone are not a sandbox, because a plugin that can read the user's files is not kept apart. A start
names the least level it will take; when this computer cannot apply that much, nothing is started
(`sandbox_insufficient`).

**What is built** (`libs/vss_plugin_host`; Studio and `vss_cli plugin run` use it):

- **Windows: all parts, level `full`.** A job object (kill on close, a memory limit, a limit on the number of
  processes, a cap on processor time, no desktop, clipboard or window handles) and an AppContainer made for the
  plugin, whose name is a hash of the plugin's id. Windows starts a process in a container only when the
  container is registered for the user, so the first start of a plugin registers it (it appears under
  `%LOCALAPPDATA%\Packages`), and removing the plugin should remove it. The plugin's directory gets a read
  entry for the container and the data directory a change entry; a plugin installed for everyone needs that
  entry set when it is installed, because a user cannot change the access list of a machine folder. The
  window system's calls are switched off for the process, so **a plugin on Windows cannot load `user32` or
  `gdi32`**. Windows insists on `LOCALAPPDATA`, `APPDATA`, `USERPROFILE`, `TEMP` and `TMP` in the environment of
  a container process; the host sets them to the plugin's data directory. The project is built against the
  Windows 7 interface, so the container functions are looked up when needed; on a Windows without them the
  level is `none`. Windows has no limit on open files for a job. A plugin granted `net.listen` cannot be
  reached from this computer itself until Windows is told to allow it (a loopback exemption, which needs an
  administrator).
- **Linux and macOS: nothing yet, level `none`.** The process group ends with the host's kill, but a child
  that makes a session of its own leaves it, so not even containment is claimed. Official plugins run there without
  confinement and say so; any other plugin runs there only when the user chooses to run that one without isolation.

The sandbox is **defence in depth, not the trust boundary**. The boundary is the three trust levels and the user's
decision. The unofficial warning in `editions.md` ("It can do anything Studio can") stays as written because the
level on a given machine may be `partial`, or `none` on an old kernel. The more specific information is shown
beside the warning: "Sandbox: full" or "Sandbox: partial (no network isolation)".

**The minimum (decision 9).** `min_sandbox` is `partial` unless a policy sets it. A plugin whose level on this
computer is below the minimum is `disabled: sandbox_insufficient` and does not run.

| Plugin | Below the minimum |
|---|---|
| Official | Runs. Its trust is the owner's signature. The level is still shown |
| Third-party signed, key approved | Does not run, unless overridden as below |
| Unsigned, or signed with a key that is not approved | Does not run, unless overridden as below |

**The override** is one user's decision about one plugin: "run this one without isolation". It is asked in its
own dialog, apart from the decision to run the plugin, it is stored for that plugin's hash only, and a changed
plugin asks again. Whether it is offered depends on the install:

- Studio installed for everyone: only when the administrator's policy has `allow_no_sandbox: true`. With no
  policy file it is not offered. A plugin a user installed for themselves does not get free rein on a computer
  someone else administers.
- Studio installed for one user (section 5.2 says how Studio tells): offered, because that user already
  controls everything Studio is, unless a policy file is there and says `allow_no_sandbox: false`.

An administrator can raise the minimum to `full`, and can lower it to `none` for everyone, which is the old
behaviour and is their choice to make.

### 9.3 Resource limits

Applied by the launcher: memory (default 512 MiB), processes (default 8), open files (256), CPU time share (a job
rate on Windows; cgroup `cpu.max` or `RLIMIT_CPU` and a niceness elsewhere), core dumps disabled and no
crash dumps of a plugin written outside its data directory. Limits are in the manifest, bounded by host maximums.

### 9.4 The data directory

`<agent private dir>/plugins/<plugin_id>/data/`, created by the host, mode 0700 / ACL for the container. It is the
plugin's `HOME`. It has a quota (default 64 MiB; the sandbox is not a quota system, so the host checks the size when
the plugin exits and at start and refuses to start above it). It is **not** removed when the plugin is removed unless
the user chooses to ("Also delete its data"). Nothing there is ever read by Studio except the instance state of
section 7.8, which the agent writes itself.

### 9.5 Why a launcher

`agent.md` records that the agent's pseudo-terminal descriptors are not close-on-exec and says: *"The agent must not
start other programs while this holds."* This design needs the agent to start programs. Two ways to resolve that:

1. **A launcher started before any port exists**, like a zygote: `vss_agent` starts `vss_plugin_launcher` at the very
   start, before it makes a port, so the launcher inherits no port descriptors, and talks to it over a channel. All
   later plugin starts go through the launcher. It also is the one place where the sandbox is applied, by the one
   small, reviewable program. **Recommended.**
2. Make every descriptor the agent opens close-on-exec (a change in `virtual_port_posix.cpp` and in the transports).
   This is the better long-term fix and is needed anyway if the agent ever starts anything else, but it changes
   engine code that this design should not touch unasked.

**Decided (decision 4): the launcher.** A test checks that **no descriptor other than the channel reaches a
plugin** (section 16). The launcher is always the one from the same install as the agent that starts it, and is
never looked for in a plugin directory.

The launcher is a separate executable listed in the installers (`agent.md` says each installer holds a fixed list of
programs). It does not link Qt or the engine.

**Built so far.** The plugin host runs inside Studio's own process, not in the agent, so it starts the plugin process
itself and applies the sandbox itself (`libs/vss_plugin_host/src/process.cpp` and `sandbox.cpp`); a start passes nothing
to the plugin but the channel. The separate launcher stays the design for when the agent owns the host.

## 10. Failure modes and what the user sees

The exact strings, the Plugins dialog, the decision dialog, the toolbox rule and what a setup shows when its plugin
is not available are in `docs/gui-design/docs/screens/10-plugins.md`, which is the copy to build from. The table
below is the host's side: what it does for each failure. Where its words differ from the screen spec, the screen
spec is right. Plugin-provided text is shown as plain text and quoted, never mixed into a sentence that could be
mistaken for Studio's own.

The GUI groups the reason codes of section 12 into ten states: Available, Starting, Off, Needs your decision,
Blocked by your administrator, Needs a licence, Stopped after failing, Needs a newer Studio, Can't be used and Not
installed. Each has a reason and, where there is one, an action.

| Failure | Host action | What the user sees |
|---|---|---|
| Manifest invalid | `rejected: manifest_invalid` | The plugin is listed greyed, with "Can't be used: the manifest is not valid" and the first error with its position. A **Show details** line |
| Signature bad | `rejected: signature_invalid` | "Can't be used: the signature does not match its files. They may have been changed." No way to run anyway |
| Hash mismatch at start | `rejected: changed` | "This plugin changed since you approved it." Asks again |
| Revoked | `rejected: revoked` | "This plugin was withdrawn by Virtual Serial Studio." Stopped within a second if it was running |
| Expired | `rejected: expired` | "This plugin has expired. Look for an update." |
| Unsigned or third party, no decision | `untrusted` | The trust dialog (section 8.4). Nothing runs until answered |
| Policy forbids | `disabled: policy` | "Set by your administrator." |
| Not licensed | `disabled: not_licensed` | The reason and the renew link of the licence page |
| API or capability missing | `disabled: api_incompatible` / `capability_missing` | "This plugin needs a newer Studio" or "Not available in this build" with the missing name |
| Won't start (no `hello`, exits at once) | Back-off | Status "Starting again in 4 s (attempt 3 of 5)" and the last stderr lines, plain text |
| Crash loop | `quarantined` | "Stopped after 5 failures in 10 minutes." Start button, **Show log** |
| Not responding | Kill, back-off | "Not responding. Restarted." |
| Over a budget | Throttle, then kill | "Plugin X is sending too much (limit: frames per second)." |
| Inline modifier timeout | Fail rule, circuit breaker | On the link: an indicator "Plugin X did not answer in time: traffic is passing unchanged" (fail-open) or "…traffic is being dropped" (fail-closed), with **Reset** and **Disable plugin** |
| A fixture's plugin dead | Engine rules keep answering; anything dynamic stops | "Plugin X stopped. Fixed replies continue." |
| Sandbox weaker than needed | `degraded` or `disabled: sandbox_insufficient` | "Sandbox: partial. No network isolation on this computer." |
| Plugin refuses a parameter | The form keeps the old value | The plugin's reason beside the field |
| A rule set refused | The old set stays | "Rules refused at rule 3: reply is longer than 4096 bytes" |
| Agent starts with plugin not found | `unbound` instances | "Plugin X is not installed. Its settings are kept." |

These states also reach `vss_cli plugin list` with the same reason codes, for rigs with no window.

**An instance on a link or a port is never silent about its plugin.** The Advanced canvas shows a plugin glyph (from
`IconProvider`) on a link or a port with an active instance, with an accessible name, and the Inspector says which
plugin and its state.

## 11. Threading rules

These follow `AGENTS.md` and `architecture.md`, and apply to every line of the host.

1. **The GUI thread never calls into, or waits for, a plugin, a verification, a hash, a sandbox call or the host.**
   Studio sees plugin state as cached views from the agent, updated by batches marshalled with queued connections
   and coalesced, as `agent.md` section 7 describes. Trust prompts show data the agent already computed.
2. **The hub's strands are never blocked by a plugin.** The hub's event sink copies an event into a bounded per-plugin
   queue under a short lock and returns. It does no I/O and never waits.
3. **Sinks capture a `shared_ptr` to the queue, never a stack local.** `unsubscribe` cannot recall a running delivery,
   and a plugin that has gone away must not leave a sink writing into freed memory. Each plugin's sink owns its queue
   by `shared_ptr`, and the queue's `closed` flag makes late deliveries harmless.
4. **One strand for each plugin** carries its channel's reads and writes, its timers (heartbeat, timeouts, back-off)
   and its state. The supervisor has one strand for the set of plugins. Neither runs on a hub strand.
5. **A modifier's hop is asynchronous.** The route stage hands a batch to the plugin's strand and returns; the
   result comes back as a completion on the instance's strand, which gives the bytes back to the stage. A
   deadline timer on the instance's strand enforces `budget_us`. Nothing waits on a future, and no hub strand
   waits for a plugin.
6. **Hashing and verification run on a worker pool of 2 threads**, never on a plugin strand, a hub strand or the GUI
   thread. The result is posted back to the supervisor's strand.
7. **State of a plugin is changed only on its strand.** Other threads read an immutable snapshot (`shared_ptr<const>`),
   as the backend adapter does for ports.
8. **Shutdown is bounded** (section 5.6), and no join waits for a plugin.
9. **Clocks are injected.** The supervisor and the trust code take a clock object, so tests step time and nothing
   sleeps.

Rules 2 and 3 are implemented in `libs/vss_plugin_host/include/vss/plugin/host/traffic_tap.hpp`: one tap for each plugin, with a sink that holds a `shared_ptr` to the queue, a `closed` flag, drops that are counted, and a notification posted to an executor the host gives, never run on a hub strand.

## 12. Reason codes

A plugin's state always carries one of these, as `vss::plugin_errc` (an `error_category` named `vss.plugin`),
and `vss_cli plugin list --json` prints the ones that discovery can find. Discovery reads the manifest and the
files and never checks a signature, so the command prints the manifest and layout reasons, `shadowed`, `too_many` and
the file reasons (`file_missing`, `unlisted_file` for a plugin that lists its files, and `signature_invalid` for a
listed file whose size or hash is not the manifest's), and never `signature_missing`, `key_unknown`, a
`signature_invalid` for a bad signature, `changed`, `revoked`, `expired`, `policy`, `not_licensed`, `reserved_id` or
any reason about a running plugin. It searches the
per-user folder whatever the policy says about `user_plugins`. The reasons are:

`manifest_invalid`, `manifest_too_large`, `too_many`, `shadowed`, `reserved_id`, `layout_invalid`, `file_missing`, `unlisted_file`,
`signature_missing`, `signature_invalid`, `key_unknown`, `changed`, `revoked`, `expired`, `policy`, `not_licensed`,
`api_incompatible`, `capability_missing`, `sandbox_insufficient`, `permission_denied`, `no_hello`, `bad_hello`,
`unresponsive`, `misbehaving` (with the limit's name), `crashed`, `exited`, `start_failed`, `quarantined`.
The manifest reader adds `manifest_unsupported_version`, for a manifest newer than the reader.

## 13. Manifest

### 13.1 Schema

One JSON file, `plugin.json`, UTF-8, at most 256 KiB, depth at most 8. **Unknown keys are errors** (as in the topology
parser), so a misspelling is found. Duplicate keys are errors. Strings have length limits.

```json
{
  "manifest_version": 1,
  "id": "com.example.modbus-fixture",
  "name": "Modbus RTU fixture",
  "version": "1.2.0",
  "author": { "name": "Example Ltd", "url": "https://example.com" },
  "description": "Simulates a Modbus RTU slave.",
  "license": "Apache-2.0",
  "theme": "simulate",
  "not_after": "2027-12-31",

  "requires": {
    "api": { "min": "1.4", "max": "1.x" },
    "capabilities": ["engine_rules"],
    "edition": "pro",
    "runtime": []
  },

  "run": {
    "executable": "bin/modbus-fixture",
    "args": ["--stdio-channel"],
    "platforms": ["windows-x64", "linux-x64", "macos-arm64"]
  },

  "permissions": [
    { "name": "ports.read", "required": true,  "reason": "Needs to see its port." },
    { "name": "faults",     "required": false, "reason": "To inject CRC errors." }
  ],

  "extension_points": [
    {
      "kind": "fixture",
      "id": "modbus-slave",
      "name": "Modbus slave",
      "timing": { "class": "rules" },
      "max_instances": 8,
      "parameters": [
        { "id": "address", "type": "int", "min": 1, "max": 247, "default": 1, "label": { "en": "Slave address" } },
        { "id": "delay",   "type": "duration", "min": "0us", "max": "1s", "default": "3ms", "label": { "en": "Reply delay" } }
      ]
    }
  ],

  "files": [
    { "path": "bin/modbus-fixture", "size": 123456, "sha512": "<hex>" }
  ]
}
```

| Key | Rule |
|---|---|
| `manifest_version` | Integer. This design is 1. A higher number is `manifest_invalid: unsupported_version`, as the reader cannot know what it means. A change that only adds an optional key keeps the number; any other change raises it |
| `id` | Reverse-domain, lower case, `[a-z0-9.-]`, 3 to 128 characters. Identity for trust and state |
| `version` | Semantic version. Compared only for display and the "newer than trusted" note. Build metadata may follow a plus sign (`0.1.0+57.g7ffbece`, 1 to 64 letters, digits, hyphens and dots, none of the dot-separated words empty). It is kept and shown, and it takes no part in the order, as Semantic Versioning says: two builds of one version are equal. See 13.3 |
| `theme` | Optional, API 1.4. What the plugin is for: `decode`, `analyse`, `record`, `simulate` or `remote`. Studio groups the Plugins page by it. The decoders of an `analyse` plugin look at a whole port or link: Studio does not offer them in "Decode as..." and gives each a switch in the plugin's panel, in the Inspector and in the menu of a port. A plugin that says nothing is placed by what it provides |
| `summary` | Optional, API 1.4, at most 80 characters. What the plugin does, in a few words. Studio shows it on the plugin's card. An extension point can have one too, as text or a map by language. Studio shows that one beside the switch of an `analyse` tool and in the menu of a port |
| `not_after` | A date. Optional for third party, required for official |
| `released` | A date. Optional. Used by the licence's version window (`updates_until`, section 8.7) |
| `contributes.bundle_sections` | Optional. Sections the plugin can add to a support bundle (section 19) |
| `contributes.panels` | Optional. Tabs that Studio draws for the plugin (section 7.10). An extension point can name one with `panel` |
| `requires.api`, `capabilities`, `edition`, `runtime` | Section 7.2, 6.6, 8.7, 8.3 |
| `run` | One executable, a fixed argument list, the platforms it supports. No shell string. A missing platform means the plugin is not offered on this one |
| `permissions` | Section 9.1; unknown names are errors |
| `extension_points` | One or more. `kind` is one of `generator`, `fixture`, `modifier`, `adapter`, and `decoder` (section 20.6; `async` only). `timing` as in 6.4 (`modifier` requires `class` of `inline` or `async`; others default to `async`, `rules` allowed for `generator` and `fixture`). `panel` (optional) is the `id` of a panel of the same manifest that manages the type, and the manifest is refused when it names none (section 7.10) |
| `parameters` | Section 7.8. Ids unique within the extension point. Defaults must satisfy the constraints |
| `files` | Required for signed plugins; ignored for unsigned (the verifier measures) |
| `labels`, `description` | Plain text; per-language maps |

### 13.2 Versioning of the manifest

`manifest_version` is for the *format*. A host reads the versions it knows and refuses the others with
`unsupported_version`; it never guesses. An older plugin with `manifest_version: 1` keeps loading in a host that also
reads 2, because each host version keeps its readers; the policy is to keep the readers for every version shipped.
The plugin API range (`requires.api`) is separate: a plugin may keep an old manifest and require a newer API.

### 13.3 The version of a build

A plugin's `version` is the version its author gives it. The build of it says which commit it was made from, in
build metadata, so that a user and a bug report can tell one build of `0.1.0` from another: `0.1.0+57.g7ffbece` is
the 57th commit of the plugin's repository, `g7ffbece` is that commit (the short form git writes), and `.dirty` follows
it when the tree differed from the commit. Studio's own version has the same form, `0.1.0-rc.5+18.g7d42b4e`, where the
number is the commits after the release tag (`docs/building.md`, "The version a build reports"). Studio shows the whole
string in the Plugins list, in the detail, in "Copy details" and in `vss_cli plugin list`. The packaging step of a
plugin writes it into `plugin.json` before the files are hashed and signed, so a signed build says what it is and a
changed string is a changed plugin. The `hello` of a plugin names its version, and the host compares it with the
manifest's without the build metadata: a plugin whose manifest says `0.1.0+57.g7ffbece` may say `0.1.0` in its `hello`,
because which files make the plugin is a question for the hash. The numbers and the pre-release must be the same.

## 14. Code layout

| Library | Content | Depends on |
|---|---|---|
| `libs/vss_plugin` (built, used by Studio and `vss_cli`) | The manifest reader and the parameter model, the hash and the measurer of a plugin folder, discovery, signatures and the official key list, revocation, the policy file, the trust store, the licence question, the access check, `verify`, the message codec (`protocol.cpp`), the session and the lifecycle state machine with the back-off logic. It does I/O: it reads plugin folders and the policy file, reads and writes the trust store, and asks the operating system who may write a file. It starts no process | `vss_core`, `vss_agent_proto` (the frame), `vss::signed_file` and the licence check from `libs/vss_license`, Boost.JSON. Not `vss_config` |
| `libs/vss_plugin_host` (built, used by Studio and `vss_cli plugin run`) | The supervisor, the channel, process start, the sandbox on Windows, the handling of the API messages of generators, fixtures, decoders, capture, replay, panels, bundle sections, the licence file, secrets and the control relay, the engine operations (faults, lines, writes, slots and rule sets), what an adapter listens on (`adapter.state`), the messages of the other computer of a seat for the official Remote plugin (`remote.call`, `remote.result`, `remote.event`), and the instances. It starts the process itself: there is no separate launcher. Not built: modifiers, adapters other than capture. Uses `vss_agent_proto` framing | `vss_plugin`, `vss_agent_proto`, `vss_studio` |
| `apps/vss_plugin_launcher` (not built) | The sandbox application and the exec. Platform files chosen **in CMake**, no `#if`. The host applies the sandbox itself today (`libs/vss_plugin_host/src/sandbox.cpp`) | none |
| `apps/vss_agent` (not built for plugins) | Starts the launcher first; owns the host. Studio's own process owns the host today | |
| `apps/vss_gui` (built) | The Plugins page, the trust dialog, the settings form from parameters, the link/port indicators | |
| `tests/…` | In the project's own framework | |

The parameter model is in `vss_plugin`, so that Studio can render and validate without the host. The rule-set model
is `libs/vss_rules`, which `docs/response-timing.md` describes. Everything uses `vss::result`.

## 15. Threat model

### 15.1 Assets

The user's files and secrets; the integrity of the user's account; the traffic passing through Studio (which may
contain credentials of a device); the topology and ports; the reliability of Studio and of the user's test runs; the
reputation of the owner's signing key; the truth of what Studio tells the user.

### 15.2 Actors

| Actor | Capability |
|---|---|
| Malicious third-party plugin author | Ships a plugin that does harm, possibly signed with a throwaway key |
| Careless plugin author | Ships a plugin that crashes, hangs or floods |
| Supply-chain attacker | Replaces an official plugin's files in a download, or compromises a plugin author's key |
| Malware under the user's account | Writes into the user's plugin directory or trust store |
| Other local users | Cannot reach the agent (`agent.md` section 3), but may be able to write to a world-writable plugin location |
| Network attacker | Present on the update check ([Online updates](updates.md), section 11) and for adapters that listen; not on any other path of the GUI |
| Hostile device or program on a port | Sends adversarial bytes, which reach plugins as traffic |
| A user who is tricked | Clicks through a prompt |

**Not defended:** a process of the *same user* that attacks the agent directly is not stopped by this design, as
`agent.md` already states, because the agent is not a boundary inside one account. Kernel and hypervisor exploits.
A compromise of the owner's signing key beyond what a revocation list and rotation can contain. A user who edits their
own trust ledger or system clock (the clock is a deterrent).

### 15.3 Trust boundaries

1. Plugin process | agent (the plugin API channel). Everything from a plugin is untrusted input.
2. Plugin files | verifier (files are untrusted until hashed and signed-checked, then pinned).
3. Agent | Studio (the existing boundary of the agent protocol).
4. Plugin | operating system (the sandbox, enforcement by the kernel).
5. Policy and trust store | user (files with ownership checked).
6. Adapters | the outside world (owned by the remote-control work).

### 15.4 Threats and mitigations

| # | Threat | Mitigation | Residual |
|---|---|---|---|
| T1 | A plugin sends malformed, oversize or deeply nested frames to crash or exhaust the host | The agent's decoder (limits checked before buffering, fuzzed), per-plugin rate and size limits, kill on repeat | A parser bug; the fuzzing and sanitiser legs are the guard |
| T2 | A plugin floods requests or traffic to starve the agent or other plugins | Per-plugin rate limits and back-pressure, bounded queues, a strand for each plugin, the hub never waits | One plugin can use its own share of CPU; the sandbox CPU limit bounds it |
| T3 | A plugin asks for more than it was granted | Every operation checked at call time against the granted set; no ambient authority; proxied operations only | A logic error in a check; every operation has a test that a missing grant is refused |
| T4 | A plugin reads or writes the user's files, or the trust store, or the agent's state | Sandbox filesystem scope; the trust store and agent state are outside any granted path; only the agent writes them | The sandbox is `partial` or `none` on some systems and says so; the user was warned |
| T5 | A plugin exfiltrates traffic or files over the network | No network unless `net.*` granted; network isolation per OS where available; the grant is shown with its hosts | `partial`: where isolation is missing the page says "No network isolation on this computer" |
| T6 | A plugin spawns children that outlive it or escape | Job object, process group, kill on stop; `process.spawn` is a permission; children in the same sandbox | Daemonising Unix children that call `setsid` and escape a process group: killed with a PID namespace or cgroup where present, else with a scan of the tree before stop |
| T7 | A plugin impersonates another (claims a different id or signer) | The id is checked against the verified manifest; the channel is the identity; one channel per process | None known |
| T8 | A plugin is changed after the user approved it | Hash-pinned decisions; files opened and held read-only during the run; a hash through the handle at start | A file the plugin itself loads from outside its directory (an interpreter): disclosed on the page |
| T9 | Time-of-check to time-of-use between verify and exec | Section 5.4: hold handles, hash through them, exec from the handle where possible | On Windows and macOS the exec is by path; the directory is held closed to writers by an ACL and a held handle; a residual window exists where an administrator or the system can change it |
| T10 | A manifest uses path tricks (`..`, drive letters, links, device names, case folding, alternate streams) | The layout rules in 5.3; paths normalised and checked; links not followed | |
| T11 | A manifest string or a log line is used for injection into the GUI (markup, format strings, control characters, bidi override to spoof a name) | All plugin text is plain text, length-limited, with control and bidi characters removed or shown escaped; never a format string; the signer's name comes from the key record, not the plugin | A long name that looks like another: the id and the hash are always shown |
| T12 | A confusing trust prompt leads the user to approve | One decision per hash, permissions in plain sentences, an increase in permissions called out, **no "trust everything"**, no default-enabled button on unofficial plugins, the warning wording as in `editions.md` | A determined click-through is the user's choice |
| T13 | A revoked key or plugin keeps working | A signed revocation list with a rising serial, applied at once; an expiry on every official plugin; rotation | A list travels only inside a release, so a user who never updates Studio never gets a new list. Expiry bounds that, and the page says when the last list was installed |
| T14 | The revocation list is rolled back or forged | Signed by an official key under its own purpose; only a higher serial accepted; the highest serial stored | A user who deletes their ledger |
| T15 | The clock is set back to revive an expired plugin | High-water mark | A deterrent only, said so |
| T16 | A compromised or hostile plugin directory (world-writable machine root) | Ownership and ACL checks; a machine root that fails is not searched, reported | |
| T17 | A modifier hangs the link, silently | Budgets, fail-open default, circuit breaker, visible state and counters | A user who selects fail-closed gets a failed link and is told |
| T18 | Crash loop consumes resources or hides the cause | Back-off with jitter, quarantine at five, logs kept | |
| T19 | An adapter becomes a remote-control hole | Capability groups, attribution, declared address; the remote-control work owns the network side | Depends on that work |
| T20 | A plugin response is huge or amplifying (a result larger than the input; a delay beyond bounds) | Result bounds in 7.6; rule limits; delay maximum | |
| T21 | A signing-key compromise lets an attacker sign a malicious "official" plugin | The key is never in the repository or logs; a signing job the owner approves; a rotation path; the revocation list; expiry | A compromise is serious; the response is rotate, revoke, release |
| T22 | A malicious archive when installing (zip slip) | There is no installer in the first version: a plugin is a directory the user puts in place. Any future installer extracts with the layout rules of 5.3 | |
| T23 | A plugin deliberately misreports its own state to the user | The state shown is the host's. Plugin `status` text is labelled as from the plugin | |
| T24 | Privilege escalation through the agent (an elevated agent doing work for a plugin) | The agent refuses to run elevated (`agent.md`); the launcher drops privileges and never runs elevated; no setuid/AppContainer SID broadening beyond the plugin's directories | |
| T25 | A hostile device uses a plugin as a way in: crafted bytes on a port parse badly in a plugin | The plugin is in a sandbox with the user's grants; the bytes cross as opaque blobs; the host never interprets them | Plugin bugs are the author's; the sandbox limits the result |

## 16. Test strategy

Everything uses `vss_unit_tests`, the system test framework in `tests/` and the fuzz setup in `docs/fuzzing.md`. No
other framework. Waits are for a condition with a time limit, never a fixed sleep; time is injected where it matters.

### 16.1 Layers

| Layer | What | How |
|---|---|---|
| Manifest parser | Valid and invalid manifests: every key, every limit, unknown and duplicate keys, bad types, depth and size, path tricks, unicode tricks | Unit tests with a table of cases, each with the exact reason code and position; **fuzz** `fuzz_plugin_manifest` (accept or reject without a crash; accepted text writes and reads back the same) |
| Verifier | Pure function with vectors: good, wrong key, flipped bit in manifest, flipped bit in a file, extra file, missing file, expired, revoked key, revoked hash, rolled-back list, policy cases, downgraded trust level, domain separation (a plugin signature used on a revocation list and the reverse) | Unit tests with in-memory test keys (section 8.8) and a fake clock |
| Recording and bundle sections | The index and the lines of a recording, a section's file list: limits, a higher format number, path tricks, a hash that does not match | Unit tests + **fuzz** `fuzz_recording` |
| Revocation and policy | Parse, serial rules, malformed lists, policy ownership failures (a fake file-status provider), fail-closed behaviour | Unit tests + **fuzz** `fuzz_revocations`, `fuzz_policy` |
| Trust store | Atomic write (a crash between steps leaves the old file or the new one, never half), corrupt file, concurrent writers, hash change asks again | Unit tests with a failing-file-system double |
| State machine and back-off | Every transition, every failure sequence, the window count, the reset after five minutes, the user pressing Start, quarantine | Unit tests with the injected clock; a **property test** that no sequence reaches an undefined state |
| API codec | Every message there and back; every limit; unknown optional fields; unknown op; ids | Unit tests, the agent frame fuzz harness reused for framing; **fuzz** `fuzz_plugin_message` |
| Host with a fake plugin | The host and a fake plugin in one process over an in-memory channel | Unit tests: handshake and failures, permissions, credit, batches, timeouts, circuit breaker |
| Host with real processes | `vss_test_plugin`, a small executable that does what it is told by arguments | System tests, section 16.2 |
| Sandbox | A plugin that tries to read a file outside, connect to a socket, open another process, spawn a program, allocate over its limit, and write outside its data directory | System tests on each platform leg; asserts the attempt **fails**; skipped with a printed reason where the kernel lacks the facility, never silently |
| GUI | The Plugins page, the trust dialog, the form from parameters: accessible names, keyboard, both themes, 200 percent text | The GUI test suite, offscreen, against a fake backend |
| Timing | Rules fire at their times within a tolerance stated per platform, the same seed gives the same sequence, a modifier's p99 latency is measured and reported | System tests; a measurement, not a hard bound, on shared runners |

### 16.2 The hostile plugin: `vss_test_plugin`

One executable with a flag for each behaviour, so each test names the misbehaviour it checks:

`--exit-at=<stage>`, `--crash-at=<stage>` (null write, abort, stack overflow), `--hang-at=<stage>`,
`--no-hello`, `--bad-hello` (wrong id, wrong api), `--hello-twice`, `--slow-reply=<ms>`, `--never-reply`,
`--reply-out-of-order`, `--reply-wrong-id`, `--duplicate-reply`, `--reply-oversize`, `--reply-too-many-actions`,
`--frame-garbage`, `--frame-truncate`, `--frame-oversize`, `--frame-lie-size`, `--deep-json`, `--flood-frames`,
`--flood-bytes`, `--flood-log`, `--flood-stderr`, `--credit-overrun`, `--use-ungranted=<permission>`,
`--claim-other-id`, `--spawn-children`, `--fork-bomb` (against the limit), `--leak-memory`, `--busy-loop`,
`--read-file=<path>`, `--connect=<addr>`, `--write-outside=<path>`, `--ignore-shutdown`, `--ignore-sigterm`,
`--double-fork-escape`, `--list-descriptors` (to check nothing but the channel is inherited), `--stdout-markup`
(control characters and bidi in text), `--params-reject`.

Test expectations are about the **host**: it stays alive, other plugins and ports are unaffected, the right reason
code appears, the right state results, resources are released (no handle, thread or process left), and the time to
recovery is bounded.

### 16.3 Crash loops and long runs

- A crash-loop test with the fake clock: 5 failures in 10 minutes quarantine; a plugin that runs 5 minutes resets; a
  failure at the edge of the window.
- A **soak** test in the nightly leg: 100 plugin starts and kills, an inline modifier under traffic with a plugin that
  crashes every second, a count of handles, threads and memory before and after. TSan and ASan/UBSan at `-O1` (the
  sanitiser standard) run the unit and system tests.
- **Fault injection in the host**: a failing `CreateProcess`/`fork`, a channel that fails mid-frame, a full disk
  during a trust write, a clock that jumps, a hash that is slow. Each is a double behind an interface the host takes.

### 16.4 What cannot be covered, said plainly

- The behaviour of a sandbox on every kernel and Windows build. The CI legs cover the images they run; others report
  their level.
- Two-user and elevation cases (a world-writable plugin directory owned by another user): VM guest tests as in
  `docs/vm-testing.md`.
- The signing job and the real official key. The verifier is tested with test keys; the job is the owner's.
- Real timing on loaded machines.

## 17. Decisions

The owner went through these on 13 November 2026. Each line says what was decided and where it is written.

| | Decision | Outcome |
|---|---|---|
| 1 | Where the host lives | In `vss_agent`, with the library usable in `vss_gui` and `vss_cli` until the agent is in use |
| 2 | The timing proposal (section 6) | Three tiers, rules before round trips |
| 3 | The default for a modifier that does not answer | `fail_open`, with an override for each instance and a policy that can force either |
| 4 | Starting programs from the agent | The launcher, started before any port (section 9.5). **Added in review:** plugins for everyone and plugins for one user are both listed and managed, and Studio installed for one user is to be investigated (section 5.2) |
| 5 | How a modifier sits in the path | **Changed in review:** a route hook in `hub` in the first version, and no inserted endpoints. The owner asked for the change to `vss_core`. It is the one route stage that `docs/response-timing.md` adds (section 7.6) |
| 6 | Signature algorithm and library | Ed25519 with SHA-512 through a vendored Monocypher. X.509 chains were weighed and not taken (section 8.2) |
| 7 | Test keys | Throwaway keys from a fixed seed, marked TEST ONLY, used only by tests |
| 8 | The official keys | A root key kept offline signs a key list; signing keys live in the signing job (section 8.9). Decided "for now": a second kind of signature for third parties can be added later |
| 9 | The sandbox minimum | **Changed in review:** `partial` by default. Running without a sandbox is an override for one plugin, by the user, and on an install for everyone only where the administrator allows it (section 9.2) |
| 10 | Plugin fixtures in the Advanced toolbox | Yes, only while the plugin is installed and on, marked with its name and trust level. A plugin the user switched on that cannot run now keeps its tiles, disabled with the reason; every other unavailable plugin's tiles are hidden |
| 11 | "Run anyway" for an expired plugin | Offered for a plugin that is not official, until Studio closes |
| 12 | In-process plugins | Not in the first version. Left open for later; it needs a licence position from the owner first |
| 13 | Where a setup records its plugins | An optional list on a port or a link in the topology file (section 7.8). The owner asked for this schema change. It is additive and the file's version does not change. No UUID: the manifest id is the identifier |
| 14 | Recording inside the agent | Yes, with `vss::capture`, on a plugin's request, and capture gains nanosecond times |
| 15 | Bundle sections | Yes: `contributes.bundle_sections` and the `bundle.section` permission |
| 16 | Who can open a recording | Anyone can read a bundle and look at its traffic with the public reader. Replaying it is the Pro plugin |
| 17 | Decoders as a fifth kind of extension point | Yes: `kind: decoder`, always `async`, needing `traffic.tap` (section 20.6) |
| 18 | The decode stream in the agent | Yes (section 20.4), with the `bus_fault` value, link and time added to the agent protocol's event record |
| 19 | Triggers | Yes (section 20.7): the agent's own record, not a `vss_core` event kind. Engine actions on a trigger are off unless the user turns them on |
| 20 | The protocol description format | Public, in this repository, with a conformance corpus and `vss_cli protocol check` |
| 21 | Community and Pro for decoding | Community keeps bytes, text and times and gains a basic framing view. Descriptions, decoders, anomaly detection, triggers and harness delivery are Pro. The formats are public in both |

**Still open:**

1. **How long an official plugin's `not_after` runs.** The owner's first thought was 28 days; this page
   recommends the signing key's `valid_to` and gives the reasons (section 8.5). The first key list gives the
   signing keys two years, 14 November 2026 to 14 November 2028. To be confirmed.

**Closed since the review:**

- **The first official key list**: signed with the root key `root-2026` on 14 November 2026
  (`libs/vss_plugin/keys/official-keys.json`; section 8.9). It is built into `libs/vss_plugin`, and so into every build.
- **Studio installed for one user**: investigated (section 5.2). No installer gets a second mode; Studio tells
  the kind of install from its folder; the agent's `hello` has to say which copy it is.
- **Licence files and the key list**: the owner decided that licence files do not use it (section 8.9).
- **How a user gets an unknown author's public key**: the author publishes a small public key file, the user
  imports it on the Plugins page and compares its fingerprint, and only then is it approved. The file may be
  bundled with the plugin, and a key is never trusted because it lies in the plugin's own folder (section 8.9).
- **The order of a rule set and modifiers on one route stage**: the rule set first, agreed by the owner and
  written in both pages (section 7.6). The stage itself is not built yet; it is slice 4 of
  `docs/response-timing.md`.
- **The screens for decoding and triggers**: written, `screens/11-decoding-and-triggers.md` (section 20.9).

## 18. Order of work after review

Small vertical slices, each with its tests, each a pull request:

1. **`vss_plugin`: the manifest parser and the verification library** (parse, verify, hash, revocation, policy,
   trust store, reason codes), with unit tests and the fuzz harnesses. No processes. This is the security
   foundation and is written by the author of this design.
2. **The supervisor**: the state machine, back-off with an injected clock, the channel and the API codec with a fake
   plugin in memory, then real processes through `vss_test_plugin` without a sandbox, then the launcher and one
   platform's sandbox at a time.
3. **The first extension point: generators.** They have the simplest contract (credit flow, one direction, no byte
   path), and they exercise the instance lifecycle, parameters, permissions, the Plugins page and the failure
   states. The replay half of the worked example of section 19 is a generator, so it is the first real plugin to
   run against the API. Fixtures with engine rules follow, then modifiers (on the route stage, so after the slice of
   `docs/response-timing.md` that adds it), then adapters. The decode stream,
   decoders and triggers of section 20 come after the capture in the agent, which they share a path with, and
   after the event times of `docs/response-timing.md`.

Slice 1 takes its signature check from `vss::signed_file` (section 8.2). If the licensing work has not merged that
part, slice 1 is the manifest parser, the layout checks, the hashing, the trust store and the policy, and the
signature check is its own small pull request afterwards.

Simple, well specified parts of these slices (the parameter model and its form, the `vss_test_plugin` flags, table
tests of the parser) can be handed to subagents. The verifier, the supervisor, the protocol, the concurrency and the
sandbox stay with the author of this design.

## 19. Worked example: the Diagnostics and replay plugin

The owner chose this as the first plugin to frame the API with. It is an official Pro plugin. This section says
what it does, derives what the API must offer, and lists what the earlier sections lacked. It designs the plugin
only as far as the API needs.

**What the plugin has today.** The plugin is in the Pro release 1.0.0-beta.9. It records the places the user chooses,
and it plays a recording with the timing of the recording or a scaled timing. It has a bundle section for traffic and
one for notes, and the support bundle dialog of Studio offers both.
The plugin also has the `recorded-device` fixture. Studio runs a fixture of a plugin at a mock port (section 7.5), and a
`timeline.load` of a fixture instance plays through the fixture's own write, so a program on that port reads the bytes
as if the device sent them. The rest of this section is the design.

### 19.1 What it does

1. **Record.** A Pro user with a problem records it in their own Studio: the bytes in and out at every port and
   link they choose, every line change and fault, on one clock, with the setup and their own notes.
2. **Pack.** The recording goes into one bundle file, after the user has chosen what goes in, seen it and removed
   what they do not want to share.
3. **Replay.** Another Studio opens the bundle and plays the same traffic with the same timing, or scaled, so that
   support sees what the user saw.
4. **Test.** The same bundle is test data: a harness replays it into a setup and checks the results.

**Consent.** The user chooses what is recorded and what is packed, sees a preview of exactly what the file will
hold, can redact, and sends the file themselves. Nothing is sent by Studio or by the plugin. The plugin asks for no
network permission, so on a computer with network isolation it cannot send anything even if it tried. Support uses
only what is in the file the user sent.

### 19.2 The boundary with the support bundle

`docs/licensing.md` and `screens/09-licence-and-support.md` own the **support bundle**: one zip with a
`manifest.json` of sections (version, driver state, setup, log, counters, serial ports, licence), a checklist, a
preview built by the function that writes the file, and **never any traffic**. It is in the Community application.
That work reserved the section id `traffic` and the folder `traffic/` for this plugin.

So there is one bundle and one dialog, and the split is:

| | Support bundle (Studio, Community) | Diagnostics and replay (plugin, Pro) |
|---|---|---|
| Version, driver and engine state, setup, log, counters, real serial port list | Yes, its own sections | Not repeated. A replay reads them from the same bundle |
| Bytes on the wire, line changes and faults with times | Never | The `traffic` section |
| The user's notes | No | The `notes` section |
| The dialog, the checklist, the preview, the save | Studio's | Adds rows to it; draws nothing |
| Redaction of names, paths and secrets in Studio's files | Studio's | Not involved |
| Redaction of traffic | No traffic to redact | By port, by time range and by byte pattern, in the plugin's section settings |
| Opening a bundle to replay it | No | Yes |

A bundle made without the plugin is a plain support bundle. A bundle made with it is the same file with two more
sections, and a reader that does not know them ignores them, as the bundle format already says.

### 19.3 What stays in the engine

The plugin decides **what** to record and replay. The engine and the agent do the recording and the replaying.

| Stays in the engine or the agent | Why |
|---|---|
| **The recording itself.** The agent writes it with `vss::capture`, to a file in the plugin's data directory, on the plugin's request | A copy sent to a plugin through a queue can drop under load (`agent.md`, section 4), and a recording with holes cannot be replayed. `agent.md` already plans capture inside the agent for this reason |
| **Every timestamp**, on the run's one clock | A plugin's clock is not the engine's |
| **The replay schedule.** A recording is a timeline that the engine's rule scheduler plays (`docs/response-timing.md`, "Replaying a recording"): never early, with reported lateness, with `time_scale` | A plugin that writes bytes at recorded times would add its own scheduling error to every one |
| **Determinism**: the seed, the rule sets that were installed, the hand-moved clock for exact repeats | The same reason, and it keeps a replay comparable with its recording item by item (`source_ns`) |
| **The preview and the write of the bundle** | Studio's function writes what it showed. The plugin hands over files; it does not write the zip |
| **Limits**: recording size and length, disk space | The agent enforces them even if the plugin does not |

### 19.4 What the API must offer

| Need | API | Kind | Permission | In this design |
|---|---|---|---|---|
| Know the ports, links and their state | `agent.call` (`list`, `snapshot`) | Proxy call | `ports.read` | Section 7.7, written for adapters only. **Change:** the read operations of the proxy are open to every plugin kind that holds the permission |
| Follow events with times: opens, closes, line changes, faults, rule firings, counters | `agent.subscribe` without `data` | Proxy call | `ports.read` | The same change. Read-only: this plugin never holds `topology.modify` while recording |
| A live view of the bytes while recording, so the user sees that it works | `agent.subscribe` with `data` (a tap; it may drop, and says how much) | Proxy call | `traffic.tap` | Section 7.7 |
| **A complete recording** of chosen ports and links | `capture.start {places, name, limit_bytes, limit_seconds, ring}`, `capture.stop`, `capture.status`, answered with the recording's path and size; the agent writes the file | **New** engine-side operation | `traffic.tap` | **New.** Decision 14. `ring` keeps only the last N minutes, so a user can leave it on and pack what just happened |
| The setup, the driver and engine state, the real serial ports | None: they are the support bundle's own sections | | | The plugin does not need `serial.devices` |
| Add its sections to the bundle, with a preview | `contributes.bundle_sections` in the manifest; `bundle.prepare {section, settings}` from the host, answered with a list of files in the data directory | **New** contribution | `bundle.section` | **New.** Decision 15. Section 19.5 |
| Redaction choices | The section's declared parameters, drawn by Studio's form in the bundle dialog | Parameters | none | Section 7.8, reused |
| Open a bundle the user chose | A `path` parameter, read access to that one file | Parameter | `fs.read` | Sections 7.8 and 9.1 |
| Rebuild the setup for a replay | `agent.call apply`, after Studio has asked the user | Proxy call | `topology.modify` (optional) | Section 7.7. Without it the user opens the setup themselves |
| **Replay onto a port** with original or scaled timing | Generator type "Replay a recording": `timeline.load {recording, place, time_scale, seed}`; the engine plays it. When the replay ends by itself, the host sends `timeline.done {instance, outcome}` (`finished` or `failed`). A host from before that message sends none, so the plugin keeps a fallback | **Generator** (extension point), timing class `rules` | `ports.write` | `generator.pattern` of section 7.4 was the nearest thing. **Change:** a generator may hand the engine a timeline, as `docs/response-timing.md` defines it |
| **Stand in for a device** that is not on the replaying computer | Fixture type "Recorded device": the recorded bytes of that port as a `station` timeline | **Fixture type** (extension point), timing class `rules` | `ports.write` | Section 7.5 with the same change. It appears in the Advanced toolbox with the plugin mark |
| Repeat exactly | The seed and rule sets kept in the recording; `time_scale`; the hand-moved clock | Engine | none | `docs/response-timing.md` |
| Tell a harness what happened | Rule and data events with `when`, `source_ns` and the item's index | Proxy events | `ports.read` | For tests the harness adapter reads them; this plugin shows a summary |
| Stay inside limits | Recording limits; a data directory quota the manifest asks for and the user sees | Host | none | **Change** to section 9.4: the quota is declared (`limits.data_bytes`), shown in the decision dialog when it is over 64 MiB, and capped by the host |

**Permissions of this plugin**, as the user sees them in the decision dialog:

| Sentence | Needed | Note |
|---|---|---|
| "See your ports and links, their state and their counters." | Yes | |
| **"Read the data that passes through the ports and links you use it on."** | Yes | The read-traffic permission. An amber row, never granted silently, not even to an official plugin |
| "Add a section to a support bundle. You see it and choose whether to include it." | Yes | |
| "Read files in a folder you choose." | Yes | To open a bundle |
| "Send data from the ports you use it on." | Yes | To replay |
| "Add, remove and connect ports and links." | Optional | To rebuild the setup of a bundle |

It asks for no network permission, no `faults` and no `modifier.inline`.

`traffic.tap` is scoped: it covers the places the user picked for this recording, and the host refuses a
`capture.start` or a tap for any other. While a recording runs, Studio shows it: a "Recording" chip in the status
bar that names the plugin and opens it, so traffic is never read without a sign on the screen.

### 19.5 Bundle sections

A plugin declares the sections it can add:

```json
"contributes": {
  "bundle_sections": [
    { "id": "traffic", "title": { "en": "Recorded traffic" }, "sensitive": true,
      "parameters": [ { "id": "ports", "type": "port" }, { "id": "blank", "type": "bytes" } ] },
    { "id": "notes", "title": { "en": "Your notes" }, "sensitive": false,
      "parameters": [ { "id": "text", "type": "string", "max_length": 8000 } ] }
  ]
}
```

- Studio's bundle dialog shows each as a row, marked "Added by <plugin name>". A `sensitive` section is an amber
  row and is **off by default**, every time.
- When the user ticks a row or changes its settings, the host sends `bundle.prepare`. The plugin writes the
  section's files into a new folder of its data directory and answers with their names and sizes. Studio reads
  them, shows them in its preview and, on Save, writes exactly those bytes under `<section id>/` in the zip. What
  was previewed is what is saved, because Studio does both from the same files.
- The plugin never learns where the bundle was saved, and is not told whether it was.
- Limits: 16 files and 256 MiB for a section (the host's maximum), a `bundle.prepare` answer within 30 s of the request or of the last `bundle.progress`, at
  most 10 minutes in all, and cancel (`bundle.cancel`), and section ids that are the plugin's own or reserved for it (`traffic` and `notes` for
  this plugin; a third-party plugin's ids are prefixed with its plugin id).
- A plugin that fails or is stopped during `bundle.prepare` loses its rows for that bundle, with the reason shown.
  The rest of the bundle is unaffected.

The strings of these rows belong to the bundle dialog, which `screens/09-licence-and-support.md` owns; that page
already has "Added by <plugin name>".

### 19.6 The `traffic` section: an open format

Third parties must be able to read a bundle, so the format is documented in this repository and uses formats the
project already has.

```
traffic/recording.json     the index
traffic/<n>.jsonl          one file for each recorded place: JSON Lines, the line format below
notes/notes.txt            UTF-8 text
```

`recording.json`:

```json
{
  "recording_format": 1,
  "origin_utc": "2026-11-13T09:41:07Z",
  "time_unit": "ns",
  "duration_ns": 184000000000,
  "seed": 7,
  "places": [ { "file": "1.jsonl", "kind": "port", "name": "COM7", "settings": "19200 8N1",
                "bytes": 48213, "sha256": "<hex>" } ],
  "rule_sets": [],
  "redactions": [ { "place": "COM7", "from_ns": 1200000000, "to_ns": 1900000000, "how": "blanked" } ],
  "dropped": 0,
  "made_by": { "plugin": "com.virtualserialstudio.diagnostics", "version": "1.0.0" }
}
```

- **Versioned.** `recording_format` rises only for a change an old reader cannot ignore, the same rule as the
  bundle's `bundle_format`. A reader refuses a higher number and says so. Format 2 adds the line kind `break`. The
  writer writes format 2 only for a recording that has a `break` line, so every other recording stays format 1 and
  every reader reads it. A format 1 recording with a `break` line is refused.
- **Times** are whole nanoseconds since the recording's origin, on the recording Studio's one clock. The capture
  formats of today hold milliseconds, so capture gains a version with nanoseconds (part of decision 14, and a
  change in `vss_studio`, not in `vss_core`).
- **`rule_sets`** holds the text and generation of each rule set that was installed, so the recording alone is
  enough to run it again.
- **Integrity.** Each file's SHA-256 is in the index, so a damaged or edited file is found. That is a check against
  accidents, not a proof of origin.
- **Optional signature.** A lab that wants to show a recording is theirs can sign the index as a
  `vss::signed_file` envelope with the purpose `recording`, with its own key. Studio shows "Signed by <name>" only
  for a key the user has approved, and never treats an unsigned recording as worse than "not signed".
- **Redaction is honest.** A redacted span keeps its length and its times and has its bytes replaced with a filler,
  so the timing still replays; the index lists every span. A place the user left out has no file and no entry.
  `dropped` says how many bytes the recording lost, which should be zero.
- **Sizes.** A recording stops at its limit and says so. Defaults: 64 MiB or 10 minutes; ring mode keeps the last
  10 minutes. The maximum is the section limit above.

**The index in detail.** The host's writer and reader (`vss/plugin/host/recording.hpp`) take section 19.6 as follows,
and a reader refuses an index that does not fit it:

- The members are written in the order of the example, with no spaces and a line feed at the end. A reader ignores a
  member it does not know and refuses a key that is given twice in one object. The index is at most 1 MiB.
- `origin_utc` is exactly `YYYY-MM-DDThh:mm:ssZ`, a time that exists, in the years 1970 to 9999. `time_unit` is `"ns"`.
  `duration_ns`, `seed`, `dropped` and every other whole number are 0 to 2^53 - 1, the largest whole number every JSON
  reader keeps exactly. No line has a `t_ns` above `duration_ns`.
- `places` holds 1 to 15 places, so that the index and the places are within the 16 files of a section. `file` is a
  plain file name in the recording's folder, by the path rules of the manifest (section 5.3): no separator, no `..`, no
  reserved device name, no name that ends in a dot or a space. It is not the index and is not listed twice, however the
  letters are cased. `kind` is `port` or `link`. `name` is 1 to 256 bytes of plain text and is different for every
  place. `settings` is at most 256 bytes of plain text. `bytes` is the sum of `bytes` over the file's `data` lines, not
  the size of the file. `sha256` is the SHA-256 of the file's bytes as they are on disk, as 64 lower-case hex digits.
- Each of `rule_sets` is `{"generation": <whole number>, "text": "<plain text>"}`. Its text may hold line feeds,
  carriage returns and tabs.
- Each of `redactions` is `{"place": <the name of a place>, "from_ns": ..., "to_ns": ..., "how": "blanked"}`, with
  `from_ns` not above `to_ns` and `to_ns` not above `duration_ns`. `"blanked"` is the one way there is.
- `dropped` is the sum of `bytes` over the `dropped` lines of all the places.
- `made_by.plugin` is a plugin id and `made_by.version` a version, as in a manifest.
- The folder holds the index and the place files the index lists, and nothing else. A link of any kind (a symbolic link,
  a junction, a file with a second name), a subfolder and an unlisted file are refused.

**The place file.** Each place file is UTF-8 JSON Lines: one JSON object on each line, each line ended by one line feed
(never a carriage return, the last line too), no blank line and no byte-order mark. A line is at most 16,384 bytes, not
counting its line feed. Every line has `t_ns`, whole nanoseconds since `origin_utc` (0 to 2^53 - 1), and `kind`, which
says what else it holds. Lines are in non-decreasing `t_ns`.

| `kind` | Members after `t_ns` and `kind`, in this order | Meaning |
|---|---|---|
| `data` | `direction`: `"R"` or `"W"`. `bytes`: 1 to 4096. `hex`: exactly 2 x `bytes` lower-case hex digits, no spaces, no prefix | `R` is bytes the place received, bytes that came in from whatever is attached to it. `W` is bytes written to the place, bytes the hub sent out to what is attached. They are the engine's `rx` and `tx` and the `R` and `W` of the capture of `vss_studio`. A chunk of more than 4096 bytes is several lines with the same `t_ns` |
| `line` | `lines`: an object with exactly the six members `dtr`, `rts`, `cts`, `dsr`, `dcd` and `ri`, each `true` or `false`. `changed`: a list of 1 to 6 of those names, none twice | The state of the six control lines after a change, and which of them changed. The break signal is not recorded |
| `fault` | `fault`: 1 to 64 bytes of plain text | A fault on the place, such as `overrun` or `parity` |
| `dropped` | `bytes`: 1 or more | How many bytes of traffic were lost at this point |
| `break` | `direction`: `"R"` or `"W"`. `duration_ns`: 0 to 2^53 - 1. `measured`: `true` or `false`. Format 2 only | A serial break at the place. `t_ns` is when it began, `duration_ns` is how long it lasted, and `measured` is false when the length is one character time because a device does not report one. `R` is a break the place received and `W` is one that was sent out through it. A break holds no bytes |

An example, one line of each kind:

```
{"t_ns":1000,"kind":"data","direction":"R","bytes":2,"hex":"4869"}
{"t_ns":2000,"kind":"line","lines":{"dtr":true,"rts":true,"cts":false,"dsr":false,"dcd":false,"ri":false},"changed":["dtr","rts"]}
{"t_ns":3000,"kind":"fault","fault":"parity"}
{"t_ns":4000,"kind":"dropped","bytes":16}
```

A writer writes the members in the order above with no spaces, so the same events always give the same bytes. A reader
accepts any order and white space, ignores a member it does not know, and refuses a `kind` it does not know, a line over
16,384 bytes, a line that is not an object, a key given twice in one line, a `t_ns` lower than the line before, a `t_ns`
that is not a whole number, a line with no final line feed, a carriage return, a blank line and a byte-order mark. It
reads a place file one line at a time, never the whole file.

**Limits and a ring.** A writer given `limit_bytes` stops when the `bytes` of all the `data` lines together reach it:
the chunk that reaches it is cut at the limit, and nothing more is written. A writer given `limit_seconds` writes a line
at exactly that time and stops at the first line after it. A recording that stopped at a limit says so to the program
that made it; the format has no member for it. In ring mode the writer keeps one file for each minute of each place and
removes the oldest when a newer one starts, so about the last N minutes are kept. When the recording ends the minutes
that are left are joined, in order, into the one place file, and its SHA-256 is that of the joined file. A ring has no
`limit_bytes` or `limit_seconds`.

A replay never trusts a bundle. It is a file from someone else: the index and every line are parsed with limits,
paths inside the zip follow the layout rules of section 5.3, and the reader has a fuzz harness (section 16).

### 19.7 What this example changed in the design

| Gap | Where it is now |
|---|---|
| The proxy's read operations were for adapters only | Open to any plugin kind with `ports.read` (19.4) |
| No way to record without loss | `capture.start` in the agent (decision 14) |
| Nothing let a plugin add to the support bundle | `contributes.bundle_sections` and `bundle.section` (decision 15) |
| A generator or fixture could only repeat a fixed pattern | It can hand the engine a timeline, defined by `docs/response-timing.md` |
| The data directory quota was fixed at 64 MiB | Declared, shown and capped |
| A setup did not say which plugin its parts came from | Section 7.8 and decision 13: a replayed setup with a "Recorded device" must open on a computer without the plugin |
| Who may open a recording | Decision 16 |

The four extension points were otherwise enough: the plugin is a generator, a fixture type and two bundle sections,
with read-only proxy calls. It needs no behaviour modifier and is never in the path of the data.

## 20. Worked example: the Protocol decoding and triggers plugin

The owner chose this as the second plugin to frame the API with. It is an official Pro plugin for people who use
Studio as automated test equipment. As in section 19, this section says what the plugin does, derives what the API
must offer, and lists what the earlier sections lacked.

**What the plugin has today.** The plugin is in the Pro release 1.0.0-beta.9. It has decoders for Modbus RTU, Modbus
ASCII, NMEA 0183, MIDI, LIN and DMX512, a decoder that reads a protocol description file, and a decoder for Jandy
AquaLink. The MIDI, LIN and DMX512 decoders are not checked against a device, and the AquaLink decoder is not checked
against a controller. It reads the trigger rules file of section 20.8, and it has a bundle section for triggers
that the support bundle dialog of Studio offers. The description reader does not carry out `framing.length` and refuses the
field type `bits`. **From Pro 1.0.0** the MIDI and DMX512 decoders are in the plugin Stage and lighting, the NMEA 0183
decoder is in Navigation and drones and the LIN decoder is in Vehicle buses. That release also carries out
`framing.length` with `"counts": "frame"` and `framing.fixed_length` (section 20.5). The corpus of a description and `vss_cli protocol check` are not built. The rest of this section is
the design.

### 20.1 What it does

1. **Describe.** The user writes down their serial protocol as data: how a frame starts and ends, where its length
   is, what its fields are, which message types exist and how the check value is worked out (section 20.5).
2. **Decode.** The plugin reads the traffic of a link or a port and turns the bytes into frames and fields. It only
   reads. Nothing is held, changed or delayed, so the devices talk as they always do and run their own recovery.
3. **Detect.** The plugin compares what it decoded with the description and reports what does not fit:

   | Anomaly | Found by | From what |
   |---|---|---|
   | Framing error | Plugin | A start with no end, a frame over its longest length, bytes between frames. Also a line error (parity, framing, overrun, break) that the engine reported at that time |
   | Unknown message type, unknown field value | Plugin | A type the description does not list; a value outside a field's listed values or range |
   | Check value mismatch | Plugin | The check value worked out over the described range against the one in the frame. Reported with the field, the range covered, and the expected and actual values |
   | Length mismatch | Plugin | The length field against the bytes that arrived before the end marker, the gap or the next start |
   | Timeout, missing reply | Plugin, on the engine's time | A request whose described reply did not start within its time (section 20.3) |
   | Out of sequence | Plugin | A reply with no request, a second request before a reply, a sequence counter that skipped or repeated |
   | Bus contention | **Engine** | The half-duplex bus's `bus_fault` event: `overlap`, `too_soon`, `line_held`, `transmitter_off`, `overrun`. The plugin adds the frames that were on the wire |

4. **Trigger.** Each detection becomes a trigger: one event with a time on the run's one clock and the decoded
   context. What a trigger then does is the user's choice (section 20.8): it is logged, it reaches the test
   harness, it can keep a recording of the traffic around it, and it can make the engine do something.

A check value mismatch says which field holds the check value and what it should have been. It cannot say which
data byte is wrong, because a check value does not say that. When a `bus_fault` covers the same bytes, the trigger
says so (`cause`), and that is the only case where the damaged bytes are known.

### 20.2 Community and Pro

Proposed split. The Community user is the hobbyist who is working out what a device says. The Pro user tests a
device against a protocol they already know.

| | Community (Studio itself) | Pro (this plugin) |
|---|---|---|
| Bytes as hex and as text, direction, timestamps, search | Yes, as today | The same view |
| The engine's own events in the log: line changes, line errors, `bus_fault` | Yes, as today | Also joined to the frames they touched |
| **A basic framing view**: the traffic view starts a new row at a silence the user sets, at a byte the user sets (for example `0A`), or every n bytes | Yes. It is a way of showing bytes. It marks nothing as right or wrong | The description's framing replaces it for a place that has one |
| Protocol descriptions: fields, message types, check values | No | Yes |
| Decoders for protocols a description cannot express | No | Yes; Modbus RTU, Modbus ASCII, NMEA 0183, MIDI, LIN and DMX512 come with the plugin. From Pro 1.0.0, the last four are in the plugins of their field |
| Anomaly detection | No | Yes |
| Triggers, delivery to a harness, a recording kept on a trigger, an engine action on a trigger | No | Yes |
| The description format, the corpus format and the trigger format | Public and documented | The same formats |

The formats are public in both editions, so that anyone can write a description, share it and build tools on it.
What is Pro is the program that decodes with them inside Studio. The basic framing view is drawn by Studio and
needs no plugin, no permission and no engine change beyond the chunk times of section 20.3.

### 20.3 What runs in the engine, and what in the plugin

The rule is: **what needs the clock is the engine's; what needs only the bytes is the plugin's.**

| Part | Where | Why |
|---|---|---|
| The time of every chunk, line change and fault, on the run's one clock | Engine | `docs/response-timing.md`, "One clock": the read time is taken once, before routing. A plugin's clock is not the engine's |
| First and last byte times of a chunk on a half-duplex bus | Engine | Only the bus has a line rate, so only it has byte times (`bus_line`) |
| Contention | Engine | The bus already decides it and publishes `bus_fault`. The plugin never works out an overlap from timestamps |
| Keeping chunks apart and in order, and saying when some were lost | Agent | Section 20.4, the decode stream |
| Splitting the bytes into frames by markers, a length field or a delimiter | Plugin | It needs only the bytes |
| **Splitting by a time gap, to observe** | Plugin, from the engine's chunk times | Each chunk arrives with its time and is never joined to another, so the silence between two chunks is a subtraction of two engine times. The plugin's own speed does not enter into it |
| **Splitting by a time gap, to act within the turn-around** | Engine, as a rule | A reaction that must come inside a frame gap cannot wait for a plugin. It is a rule with `gap_us` (`docs/response-timing.md`, "What a rule matches"), which the engine matches and times. Section 20.8 |
| Fields, message types, check values, lengths, sequence | Plugin | Bytes only, and the list of check values a protocol may need is longer than the engine's closed list |
| Deciding a timeout | Plugin, on engine time | The decode stream carries the engine's time forward when nothing happens (a `time` item at least every 10 ms while a decoder waits for a reply). The trigger's `when_ns` is the request's end plus the allowed time, which is exact. It is published up to one `time` item later |
| Stamping, limiting and storing triggers; delivering them | Agent | Section 20.7 |
| Keeping the traffic around a trigger | Agent | The capture ring of section 19 |
| Any action on the traffic | Engine, by the existing operations and rules | Section 20.8 |

Said plainly, two limits:

- **A gap the program did not make cannot be seen.** A virtual port hands over a whole write at once. Two frames
  that a program wrote in one write have no silence between them, whatever the baud rate says, and on a real UART
  they would have had none either. Gap framing on a virtual port shows the program's writes; on a half-duplex bus
  with a line rate it shows wire times.
- **Detection is after the fact.** A trigger is published after the bytes have been delivered, later by the decode
  stream's delay and the plugin's own work: milliseconds, not microseconds. Its `when_ns` is still the engine's
  time of the bytes it is about.

So no new framing code is asked of the engine for this plugin. It needs the chunk times that
`docs/response-timing.md` already plans, and the decode stream below.

### 20.4 What the API must offer

| Need | API | Kind | Permission | In this design |
|---|---|---|---|---|
| **Read the traffic of chosen places, in order, with times, without ever slowing it** | The decode stream: `decoder.data` items (below) | **New** stream from the agent | `traffic.tap` | **New.** The tap of section 7.7 may drop without saying where and joins chunks; a decoder would report anomalies that are not there |
| Line changes, line errors, `bus_fault`, rule firings, in the same order as the bytes | Items of the same stream | The same | `traffic.tap` (it already implies the events of its places) | **New** |
| The engine's time while nothing happens | `time` items | The same | none | **New** |
| A protocol description the user chose | A `path` parameter, read access to that one file | Parameter | `fs.read` | Sections 7.8 and 9.1 |
| **Decoders that are code**, from this plugin or another | Extension point kind `decoder` (section 20.6) | **New** extension point | `traffic.tap` | **New.** Decision 17 |
| Show decoded frames in the traffic view | `decoder.frame`: a summary and fields, drawn by Studio | Plugin message | none beyond the above | **New.** The plugin draws nothing |
| **Publish a trigger** | `trigger.publish` (section 20.7) | Plugin message | none beyond the above: a decoder may always report | **New.** Decision 19 |
| **Deliver triggers to a harness** | Triggers are records in the agent's event stream; `triggers.query` and `trigger_stats` for a harness that asks afterwards | Agent operations, through the proxy for an adapter | `ports.read` for the trigger, `traffic.tap` to see its bytes | **New** |
| Keep the traffic around a trigger | `capture.start {ring, snapshot_on, before_s, after_s}`: the agent cuts the ring itself when a trigger passes | Engine-side operation | `traffic.tap` | **Change** to section 19.4: `snapshot_on`. No plugin talks to another plugin |
| Act on a trigger | The existing operations: `fault`, `lines`, a write, `rules.set`, a slot | Proxy calls, rules | `faults`, `ports.write` (both optional) | Sections 7.5 and 7.7. Section 20.8 |
| React inside the turn-around | A rule set made from the description | Rules | `faults` or `ports.write` | `docs/response-timing.md`. Section 20.8 |
| Add the triggers of a run to a support bundle | A bundle section `triggers` | Bundle section | `bundle.section` | Section 19.5, reused |

**The decode stream.** It is the tap made exact. For each place the decoder was given, the agent sends items in the
order the engine saw them:

| Item | Carries |
|---|---|
| `data` | `place`, `direction`, `offset` (the count of bytes at that place and direction before this chunk), `t_ns`, `end_ns` (on a half-duplex bus: when the last byte left the wire), the bytes. One engine chunk is one item; chunks are never joined |
| `line` | `place`, `t_ns`, the lines and which changed |
| `line_error` | `place`, `t_ns`, the kind |
| `bus_fault` | `place` (the link), the sender, `t_ns`, the `bus_fault` value, `event` (its id, which a trigger's `cause` names), the `offset` and length of the sender's chunk |
| `rule` | A rule fired at the place: its event as `docs/response-timing.md` defines it |
| `time` | `t_ns`: the engine's time now |
| `lost` | `place`, `direction`, `from_offset`, `bytes`, `from_ns`, `to_ns`: the decoder was too slow and this much was not sent |
| `break` | `place`, `direction`, `offset` (the bytes before it at that place and direction), `t_ns` (when it began), `end_ns`, `duration_ns`, `measured`: a serial break, in order with the `data` items. One item is one break. A break that a device reported has no measured length: `measured` is false and `duration_ns` is one character time. API 1.2, the capability `events_break`; a decoder that does not need it gets a `line_error` of kind `break` |

- **It never slows the traffic.** The agent keeps what the plugin has not yet taken in a queue of fixed size (4 MiB
  by default for an instance). When it is full, the oldest items are dropped and one `lost` item takes their place.
  There is no back-pressure on a port.
- **Loss is in the stream, at the place it happened.** A decoder that reads a `lost` item forgets the frame it was
  in, starts again at the next frame start, and publishes a `decoder_lost` trigger. It must not report a framing,
  length or timeout anomaly across a loss. A harness can therefore tell a clean run from one where detection had a
  hole, as a run whose harness died is marked incomplete.
- **Offsets tie everything together.** A frame is `place`, `direction`, `offset` and `length`, so a trigger points
  at exact bytes of a recording made by the capture of section 19, without matching by content.
- **Flow.** The plugin acknowledges items (`decoder.ack {seq}`), and the host sends at most 256 KiB that is not
  acknowledged.
- The traffic chip of `screens/10-plugins.md` ("Reading data") shows for as long as a decoder reads.

**Two gaps in what exists today**, to be closed by the agent work and not by `vss_core`:

- The agent protocol's `event_record` has the kind `bus_fault` and the engine's sentence, but not the `fault` value,
  the link or a time. The decode stream needs all three. This is an addition to `vss_agent_proto`; `vss_core`'s
  event already has them. Until the agent carries them the capability `events_bus_fault_detail` is absent, and a
  contention trigger then has the kind `contention`, the engine's sentence and no sub-kind. It says "detail not
  available in this build" and is never guessed from the bytes.
- Events have no time in the agent protocol at all. `docs/response-timing.md` ("One clock") gives every event a
  time since the run's origin; the decode stream depends on that and adds nothing of its own.

### 20.5 The protocol description: an open format

A description is one JSON file. It is data and not code, so it needs no signature and no sandbox to share. It is
still a file from someone else: it is read with limits, unknown keys are errors, and its reader has a fuzz harness
(section 16).

```json
{
  "protocol_format": 1,
  "id": "com.example.meter-bus",
  "name": "Meter bus",
  "version": "1.2.0",
  "byte_order": "big",
  "framing": {
    "start": "02", "end": "03",
    "length": { "at": 2, "size": 1, "counts": "payload", "add": 0 },
    "gap_us": 1750, "max_length": 260
  },
  "check": { "algorithm": "crc16", "poly": "8005", "init": "FFFF", "reflect": true, "xor_out": "0000",
             "covers": [1, -4], "at": -3, "byte_order": "little" },
  "header": [
    { "name": "address", "type": "u8", "range": [1, 247] },
    { "name": "length", "type": "u8" },
    { "name": "type", "type": "u8" },
    { "name": "counter", "type": "u8" }
  ],
  "type_field": "type",
  "sequence": { "field": "counter", "step": 1, "wraps_after": 255, "per": "address" },
  "messages": [
    { "name": "read request", "type": 3, "from": "controller",
      "fields": [ { "name": "register", "type": "u16" }, { "name": "count", "type": "u16", "range": [1, 125] } ],
      "reply": { "one_of": ["read reply", "error reply"], "within_us": 100000, "same": ["address", "counter"] } },
    { "name": "read reply", "type": 3, "from": "device",
      "fields": [ { "name": "size", "type": "u8" }, { "name": "values", "type": "bytes", "length": "size" } ] },
    { "name": "error reply", "type": 131, "from": "device",
      "fields": [ { "name": "code", "type": "u8",
                    "values": { "1": "bad function", "2": "bad address", "3": "bad value" }, "strict": true } ] }
  ],
  "unknown_type": "anomaly"
}
```

| Part | What it can say |
|---|---|
| `framing` | Any of: a start marker, an end marker, an escape byte for markers inside the data, a length field (where, how wide, what it counts, a constant to add), a delimiter, a fixed length, a silence (`gap_us`) before a frame or after it. `max_length` is required. The forms of a length are below |
| `check` | A named value (`crc16_modbus`, `crc16_ccitt`, `sum8`, `xor8`, `lrc`: the names `docs/response-timing.md` uses, with the same results) or a CRC by its parameters (width 8, 16 or 32, polynomial, start value, reflection, final xor); the range it covers; where it is; its byte order. For a text protocol: the value as two or four hex characters |
| Fields | `u8` to `u64`, `i8` to `i64`, `f32`, `f64`, `bcd`, `ascii`, `bytes`, and `bits` (named parts of one integer). A length is a number, another field, or `rest`. A field may list `values` with names, a `range`, and `strict` (a value outside them is an anomaly) |
| `messages` | A name, how it is recognised (the type field's value, and who sends it where the protocol has a controller), its fields, and the reply it expects: which messages, within how long, and which fields must be the same |
| `sequence` | A counter field, its step and where it wraps, counted for each address or for the whole place |
| `unknown_type` | `anomaly` or `ignore` |

**A length in `framing`**, as the Pro plugin reads it from Pro 1.0.0:

| Key | Meaning |
|---|---|
| `length` with `"counts": "frame"` | The value of the field plus `add` is the length of the whole frame, with its markers and its check value. `at` and `size` say where the field is |
| `fixed_length` | Every frame has this many bytes, with its markers |

Both need a start marker or a silence, so that the first frame can be found. `"counts": "payload"` in the example above
is not carried out, because this section does not say yet which bytes it counts. `type_field` can be left out when there is one
message, which then has no `type`, and `header` can be left out too.

What it cannot say, on purpose: loops, arithmetic, conditions on field values beyond the message type, or state
beyond request and reply and one counter. The reader builds tables from it, and decoding a frame takes a number of
steps fixed by the frame's length. A protocol that needs more is a decoder in code (section 20.6). Limits: 256 KiB
of JSON, depth 16, 256 messages, 64 fields in a message, a frame of at most 64 KiB.

- **Versioned.** `protocol_format` rises only for a change an old reader cannot ignore. A reader refuses a higher
  number and says so. `version` is the author's own, for people.
- **A test corpus travels with it.** Beside `protocol.json`, a folder `corpus/` holds cases. A case is a recording
  in the format of section 19.6 and an `expected.jsonl`: the frames and the triggers a correct reader produces from
  it, one JSON object on a line, in order. `vss_cli protocol check <folder>` runs every case and prints the first
  difference. So a description can be reviewed, shared and changed with evidence, and a second implementation of
  the format can be held to the first.
- **The format has its own corpus**, in this repository: descriptions that must be refused with a given reason,
  and cases for each framing kind, each field type and each check value. It is the conformance test for any reader.
- **Decoding a recording is the same as decoding live.** A decoder is a function of its stream, and the stream of a
  recording is the recording. The corpus check, a harness that looks at a finished run, and support reading a
  bundle all use that. Nothing is opened and no port exists.

### 20.6 Decoders in code

Some protocols do not fit a description: Modbus RTU (frames told apart only by silence and by what the function
code implies), Modbus ASCII and NMEA 0183 (text with a check value in hex and optional parts), and many in-house
binary protocols. For them a plugin contributes a **decoder**, a fifth kind of extension point.

```json
{ "kind": "decoder", "id": "modbus-rtu", "name": { "en": "Modbus RTU" },
  "timing": { "class": "async" },
  "parameters": [ { "id": "silence", "type": "duration", "default": "1750us" } ] }
```

| Message | From | Content |
|---|---|---|
| `decoder.create` | host | `instance`, the places and their settings (rate, format, whether a bus), `params` |
| `decoder.data` | host | `instance`, `seq` and a list of the items of section 20.4, with the bytes as one blob |
| `decoder.ack` | plugin | `instance`, `seq` |
| `decoder.frame` | plugin | `place`, `direction`, `offset`, `length`, `t_start_ns`, `t_end_ns`, a message name, a summary of at most 200 characters, and up to 64 fields as `{name, offset, length, value}`. Optional, rate limited, and dropped first when the plugin is over its limits |
| `trigger.publish` | plugin | Section 20.7 |
| `decoder.stop` | host | |

Rules:

- A decoder's timing class is `async` and nothing else. It is never in the path of the data and the engine never
  waits for it.
- It needs `traffic.tap`, on the places the user gave it and no others.
- A decoder that crashes or is stopped costs the decoding and nothing else: the traffic is untouched, the traffic
  view falls back to bytes, a `decoder_lost` trigger is published by the host, and the instance shows its state.
- **What a decoder says about traffic is untrusted twice**: the plugin wrote it, and the device under test chose
  the bytes. Names and summaries are plain text with the manifest's text rules (no control characters, no direction
  marks, a length limit). Studio draws field values from their bytes where the type is known. Nothing is markup.
- The declarative reader of section 20.5 is itself a decoder of the official plugin, with one parameter: the
  description file. So descriptions and coded decoders produce the same frames and the same triggers, and the rest
  of Studio does not know which one is running.

### 20.7 The trigger

A trigger is one record. The format is public and versioned with the plugin API.

```json
{
  "id": 4127,
  "kind": "check",
  "when_ns": 18204113250,
  "place": "bus-1", "direction": "rx", "sender": "meter-17",
  "protocol": { "id": "com.example.meter-bus", "version": "1.2.0" },
  "frame": { "offset": 48213, "length": 10, "t_start_ns": 18203200000, "t_end_ns": 18204113250,
             "message": "read reply" },
  "field": { "name": "check", "offset": 7, "length": 2 },
  "expected": "3A91", "actual": "3A90",
  "covers": [1, 6],
  "cause": { "fault": "overlap", "event": 9912 },
  "request": { "offset": 48205, "length": 8, "t_end_ns": 18201000000 },
  "text": "Check value is 3A90, expected 3A91.",
  "from": { "plugin": "com.virtualserialstudio.protocol", "instance": 3 }
}
```

- `kind` is from a closed list: `framing`, `unknown_type`, `unknown_value`, `check`, `length`, `timeout`,
  `sequence`, `contention`, `line_error`, `decoder_lost`, and `custom` with a `code` the manifest declared.
- **The host stamps it.** `id` (a count for the run), `from`, and the time it was published are the agent's. A
  `when_ns` later than the engine's time now, or a frame at an offset the place has not reached, is refused. A
  plugin cannot publish a trigger for a place it was not given.
- **The bytes are not in it.** A trigger names its frame by offset. A subscriber with `traffic.tap` may ask for the
  bytes (`triggers.query` with `bytes`), up to 4 KiB a frame, for as long as the agent's ring has them; a
  subscriber with only `ports.read` gets the record without `expected`, `actual` or bytes. So "which tests failed"
  can be read by a tool that may not read traffic.
- **Limits.** 200 triggers a second for an instance, as a budget that refills. Over it the agent counts them
  (`suppressed`) and publishes one `trigger_storm` record a second. The agent keeps the last 10 000 triggers of a
  run. `trigger_stats` gives the count for each kind and place at any time, exact whatever was dropped, as
  `rule_stats` does for rules.
- **They are the agent's records, not `vss_core` events.** A trigger is made outside the hub, so it travels in the
  agent protocol's event stream as its own record and `vss::event_kind` does not change.

### 20.8 What a trigger does

The user or the harness chooses, for each kind of trigger. The plugin does not choose for them.

| | What happens | Who does it | Timing |
|---|---|---|---|
| **(a) Log** | Always. The trigger is in the event log, in the run's log and in any capture that is running, at its `when_ns` | Agent | |
| **(b) Reach the harness** | A harness adapter, or a client of the control API, subscribes to triggers or asks afterwards (`triggers.query {since, kinds, places}`, `trigger_stats`). A test asserts "no triggers", "exactly one `timeout` on bus-1", or waits for one with a time limit | Agent, through the proxy of section 7.7. How the control API is reached from outside is the remote-control work | Batched like every event; the times inside are exact |
| **(c) Keep the traffic** | A capture ring is running (`capture.start` with `ring`, section 19.4). With `snapshot_on: {kinds, places}`, `before_s` and `after_s`, the agent cuts that span out of the ring into a kept recording when a matching trigger passes, and names the trigger in the recording's index. That recording is what the Diagnostics and replay plugin packs and replays | Agent. The two plugins never talk to each other; either may start the ring | The span is exact because the ring was already recording |
| **(d) An engine action** | Off unless the user turns it on. Two forms, below | Engine | Below |

**(d) in two forms**, which is the boundary with `docs/response-timing.md`. That page owns the rules, their clock
and their guarantees, and nothing here changes it.

1. **After the fact.** On a trigger the plugin calls an existing operation: raise a fault, set a line, write
   bytes, fill a slot, switch a rule on or off (`update_rules`). This is tier T2 of section 6: the action comes
   after the trigger was decided, milliseconds after the bytes, and that delay is the plugin's and is not promised.
   It suits "after the first bad check value, drop the device's carrier" and does not suit "answer this frame".
2. **Armed.** For a reaction that must be exact, the plugin does not react; it prepares. It installs a rule set
   made from the description (the fixed start of a message as `bytes`, the frame's silence as `gap_us`, the action
   with its delay), switched off. A trigger switches it on, and the **next** matching frame is matched and
   answered by the engine, with the engine's timing and its lateness reported. This is "staying one step ahead"
   of that page, used for faults. What the description can express and a fixed-length pattern cannot (a length
   inside the frame) stays detection only, until that page's rule language has bounded variable-length patterns,
   which is its decision 6.

Either form needs `faults` or `ports.write`, which this plugin asks for as optional. Without them it is read-only
and (d) is not offered.

**A trigger must not feed itself.** An action that damages traffic causes anomalies, which cause triggers. So
actions from triggers have a budget of their own (10 a second for an instance; over it the actions stop, the
detection goes on and the instance says so), and a trigger whose frame overlaps a fault the same instance asked
for carries `cause: {"own_action": id}`, so that a rule of the user's can leave it out.

**Permissions of this plugin**, as the user sees them in the decision dialog:

| Sentence | Needed | Note |
|---|---|---|
| "See your ports and links, their state and their counters." | Yes | |
| **"Read the data that passes through the ports and links you use it on."** | Yes | The read-traffic permission. An amber row, never granted silently |
| "Read files in a folder you choose." | Yes | The description file and its corpus |
| "Add a section to a support bundle. You see it and choose whether to include it." | Optional | The `triggers` section |
| "Raise faults on the ports you use it on." | Optional | For (d) |
| "Send data from the ports you use it on." | Optional | For (d) |

It asks for no network permission and no `modifier.inline`. It is never in the path of the data.

### 20.9 What this example changed in the design

| Gap | Where it is now |
|---|---|
| The tap could drop without saying where, and joined chunks | The decode stream: one item for each chunk, engine times, offsets, `lost` in place (20.4). Decision 18 |
| Nothing let a plugin interpret traffic for Studio | The `decoder` extension point (20.6). Decision 17 |
| A plugin could report only a status and a log line | The trigger record, with limits, storage and counters in the agent (20.7). Decision 19 |
| A recording could not be kept because of something that happened | `snapshot_on` in `capture.start` (20.8) |
| The agent's `bus_fault` event had no value, link or time | An addition to `vss_agent_proto`, behind `events_bus_fault_detail` (20.4) |
| A plugin had no time source but its own clock | `time` items on the engine's clock (20.3) |
| No shared way to write a protocol down | The description format and its corpus (20.5). Decision 20 |
| What Community gets | The basic framing view, in Studio (20.2). Decision 21 |

The screens are in `docs/gui-design/docs/screens/11-decoding-and-triggers.md`, which is the copy to build from:
the basic framing view as "Rows" in the Monitor, the dialog that starts a decoding, frames and their fields in the
Monitor, the Triggers tab with the name and sentence of every kind, and the choices of section 20.8.
