# Setups

## Saving, opening and templates

A setup is a JSON document that lists the ports and links.

- **File → Save** (`Ctrl+S`) and **Save as** (`Ctrl+Shift+S`) write the current
  setup. **File → Open** (`Ctrl+O`) applies a saved setup. **Open recent** opens
  the latest setup.
- The title bar shows `*` while there are unsaved changes. Studio asks first if
  you close, or use **New** or **Open**. You can turn this off in Settings.
- **File → Setups and templates** opens **Setups**. **Setups** has a
  **Templates** tab, a **Recent** tab and **Save current setup as template**.
  There are four templates. They are a test bench with no hardware and a device
  shared with three programs. The others are a device on the network and two
  programs that share one device, one at a time. A template that needs a real
  device says "Needs a real device". You cannot use it yet. **Use template**
  opens a template that does not need a real device.

<picture><source srcset="../../images/templates-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/templates-light.png" width="920" height="700" alt="The Setups dialog with four templates. Two templates say Needs a real device."></picture>

- **File → Export as command** (Advanced) shows the `vss_cli` command that
  builds the current setup.

<picture><source srcset="../../images/export-command-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/export-command-light.png" width="640" height="320" alt="The Export as command dialog. It shows the command vss_cli run setup.json --seconds=60."></picture>

A setup file must have `"version": 1`. A member of the wrong type is refused. A
member that Studio does not know is also refused, for example `"port"` for
`"ports"` or `"delay"` for `"delay_ms"`. So Studio finds a misspelt name when it
opens the file.

The window and `vss_cli` say that Studio cannot open the file. They do not yet
say which member is wrong. A file over 16 MiB is refused.

When you save, Studio writes the setup to a new file beside your file. It checks
the new file and puts it in place of the old file in one step. So a full disk or
a stopped Studio leaves your file as it was. A file that you made read-only is
not replaced.

Studio does not force the data to the disk. So a power cut during or just after a
save can still leave the file empty or part written.

A setup keeps its name, its description and the order of its ports when you open
it and save it again. It also keeps these items:

- The line wiring of each link.
- The place of each box on the diagram, after you move one.
- The name and the tick boxes of each job that you made in Simple.

The file has a wiring, a place or a name only if you changed it. Studio 1.0.0
release candidate 2 and earlier cannot open a file that has one of them.

You can replay the same file without the window:

```bash
vss_cli run topology.json --seconds=60
```

### A script in a setup file

A port in a setup file can have an object named `script`. The port then answers
by itself in the window and with `vss_cli run`. The object is the same as in a
script file for [`vss_cli
respond`](command-line.md#scripted-devices-with-vss_cli-respond), up to 1 MiB
and 8 levels.

```json
{ "version": 1, "name": "scripted meter",
  "ports": [
    { "name": "meter", "kind": "mock",
      "script": {
        "rules": [
          { "match": "02 31", "reply": "02 31 41 03", "delay_ms": 50 }
        ] } }
  ] }
```

You can also write the script in the window. See [Answer with a
script](adding-ports.md#answer-with-a-script-advanced). A script that cannot run
is an error, and Studio does not open the setup. The message says which rule is
wrong. Version 1.0.0-rc.2 and earlier do not open a setup with a script.

### Plugins in a setup file

A port or a link in a setup file can have a list named `plugins`. The list
records what a plugin provides there. Someone that you send the file to can then
see which plugins the setup needs and where to get them. The list is optional. A
setup without plugins has no such list and is written exactly as before. The
`version` of the file is still 1.

```json
{ "name": "meter-17", "kind": "mock",
  "plugins": [
    { "id": "com.example.modbus-fixture", "kind": "fixture", "type": "meter",
      "name": "Modbus fixture", "publisher": "Example Ltd",
      "key_id": "9f2c41d07a6be835", "version": "1.2.0",
      "get_it_from": "https://example.com/plugins",
      "params": { "address": 17 } }
  ] }
```

| Member | Meaning |
|---|---|
| `id` | The plugin's identifier: lower-case names of letters and digits joined by `.` or `-`, with at least one dot. Needed |
| `kind` | What the plugin provides here. `fixture` and `generator` belong on a port, and a port has at most one of them. `modifier` belongs on a link. `decoder` can be on either. Needed |
| `type` | Which of the plugin's types. Needed |
| `name`, `publisher`, `version` | For a person who opens the setup without the plugin. Plain text |
| `key_id` | The key that a signed plugin was signed with, so that a different plugin with the same `id` is noticed |
| `get_it_from` | Where to get the plugin. It is shown as text. Studio never opens it |
| `on_timeout` | For a `modifier`: `fail_open` or `fail_closed` |
| `params` | The plugin's settings, as one JSON object of at most 64 KiB and 8 levels |

A port or a link can have up to 16 entries. On a link the order of the list is
the order in which `modifier` entries are applied.

Studio never needs the plugin to read a setup. Studio reads an entry for a plugin
that is not installed, and writes the entry back as it is. It does the same for a
`kind` from a newer version of Studio. An entry that is malformed is an error,
like any other mistake in the file. An entry is malformed if it has no `id`, if
its `name` has a control character, or if `params` is not an object.

A setup that names a plugin does not start the plugin. You switch plugins on in
**Tools → Plugins...**. The page of each plugin shows where the setup uses it.
Studio checks the list when it reads a setup and keeps the list with the port or
the link. So a setup that you open and save again, from the window or from the
command line, still has the list.

The list goes with its port or link. If you remove the link and make it again,
the new link has no list. A version of Studio from before this change opens such
a file and ignores the list. It leaves the list out when it saves.

## When the window is closed

Your ports run on this computer until you quit Studio or open another setup. You
use the window only to set up the ports and to watch them.

- **If you close the window while ports run, they keep running.** Studio stays in
  the notification area (the menu bar on macOS). To bring the window back with
  everything live, click the icon of Studio, or start Studio again from the Start
  menu. There is only one Studio at a time. If there are no ports, Studio quits
  when you close the window.
- **To quit,** use **File → Quit**, `Ctrl+Q`, or **Stop the ports and quit** in
  the icon's menu. This stops every port and link. Studio asks first.
- **The running setup** is kept by itself, 1 second after each change. After a
  restart, a sign-out or a crash, the same ports start again the next time Studio
  starts. The status bar then shows a message for a few seconds, in place of the
  port and link counts. It says "Started the ports that were running before: 3
  ports, 2 links." The numbers in the message are the numbers of your setup.
  After you quit, the ports do not start by themselves. A banner offers **Start
  again**.
- **Start when I sign in** (in the icon's menu, or **Settings → Running**)
  starts Studio hidden when you sign in. The ports are then back after a restart,
  and you do not open anything. It is off until you turn it on. It is not
  available on macOS yet.
- **Saved setups** are unchanged. **File → Open**, a template from **File →
  Setups and templates**, and **Apply changes** in **Topology JSON** replace what
  runs with the setup that you chose. That setup then runs until you quit or open
  another setup. You can change it and save it again.

    A port that is the same in both setups (same name and settings) is not touched.
    The port keeps its COM number. A program that has the port open keeps its
    handle. The port keeps running. A link between two such ports that is the same
    in both setups is not touched either.

    Every other link is removed and made again. Data that a port sends on the link
    during this time is lost. This can take some time if Windows has to install a
    new port. A port that is not the same is removed and made again. If the port
    needs a COM number that Windows still holds, Studio waits for the number.

    A setup in which two driver ports ask for the same COM number is refused before
    anything changes. If Studio cannot make the new setup, it puts back the ports
    that ran before, as far as possible. A port that comes back is a new port. The
    rules, echo and the owner of its links are not restored.

    While Studio applies a setup from **Topology JSON**, these do nothing:
    **File → Open**, **File → New**, **File → Setups and templates**, Quit and the
    close button. They work again when Studio finishes.

### When Studio stops unexpectedly

If Studio stops without a Quit, its ports stop with it. They start again the next
time that Studio starts. A program that had a port open must open it again.

To keep the ports running, use **Settings → Running** and turn on **Run the
ports in the background agent**. Then quit Studio and start it again. The ports
now run in `vss_agent`, a small program beside Studio. If the window stops, the
ports and their links keep running. Start Studio again to see them.

- **Quit** still stops every port and link.
- If the agent itself stops, Studio starts it again with the same ports. If the
  agent stops three times in two minutes, Studio offers **Start again**
  instead.
- Plugins, the benchmark and debug access are not available in this mode.
- If the agent cannot start, a banner says so. The ports then run in the window.

The switch is off until you turn it on. It is not available on macOS yet.
- **Settings → Running → When I close the window** can make Studio quit when you
  close the window, as before.
- On a desktop with no notification area, Studio asks if you want to minimise the
  window instead when you close it while ports run.

`vss_cli run setup.json --seconds=60` runs a setup without a window, in its own
process. It exits after the time that you give. Studio cannot see those ports.

## When the ports are taken away

A port of the Windows driver exists as long as the helper service or the driver
that made the port. If the helper service stops, or the driver is restarted,
every port that it made is removed while programs have the ports open. Windows
starts the helper service again after 5 seconds.

Studio sees the ports stop. It keeps them in the setup with their links and COM
numbers. It shows a banner above the diagram:

> Some COM ports were lost. The helper service or the driver was restarted and
> removed the ports your programs had open.

**Recreate ports** makes each port again with the COM number that it asked for.
It puts the port back under the same name and links, so you do not need to
connect anything again.

A port without a requested number can come back under a different COM name,
because Windows gives the lowest free number. If a program opens a fixed name,
ask for a number (see *Choosing a COM number*).

A program that had the old port open must open the port again. Studio cannot do
that for the program. If Studio cannot make a port, the banner stays and the
status bar says why.

Connections that Studio makes itself can be retried. `vss_cli run
topology.json --reconnect` opens a `tcp://` or `rfc2217://` client again when
its connection drops. It waits 1 second before the first try. It then waits twice
as long each time, up to 30 seconds. It logs each try as an event. Listeners are
not retried.

With `--reconnect`, `vss_cli run` also waits for an unplugged serial device. It
opens the device again when the device is back. The window always does this. See
[When the device is unplugged](adding-ports.md#when-the-device-is-unplugged).

In the window, a network client tries again in the same way and shows
**Retrying**. This is for a client that you make with **Create anyway and keep
trying**. It is also for a client that you open again with **Start** while the
other computer refuses. A setup with such a client still opens if the server is
not there. The client tries again.

In the engine, `studio::set_reconnect_policy` sets the delays and the maximum
number of tries. `studio::reopen` opens again, by hand, any port that has an
address.
