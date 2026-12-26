# Settings and help

## Finding things: the command palette

`Ctrl+K`, or the **Search actions** box in the menu bar, opens a list of every
action. Type a few letters, use the arrow keys and press `Enter`. Actions that
need Advanced mode are listed under **Needs Advanced mode**, with the button
**Turn on Advanced mode**.

## Settings

**Tools → Settings** (`Ctrl+,`) has four pages: **General**, **Running**,
**Appearance** and **Performance**. Changes apply immediately. There is no Apply
button.

- **General** has *Advanced mode*, *Default baud rate* and *Ask before discarding
  an unsaved setup*. Studio offers the default baud rate first when you attach a
  device. The **Updates** group is at the foot of the page. It is described below.
- **Running** has *When I close the window*, *Start when I sign in* and *Run the
  ports in the background agent*. *When I
  close the window* offers *Keep the ports running in the background* or *Stop
  the ports and quit*. *Start when I sign in* starts Studio hidden in the
  notification area. It also starts the ports that ran before. See
  [When the window is closed](setups.md#when-the-window-is-closed). Where a build
  cannot start at sign-in, the switch is off and disabled, with the tooltip "Not
  available in this build". *Run the ports in the background agent* is off by
  default. It keeps the ports when Studio itself stops unexpectedly. See
  [When Studio stops unexpectedly](setups.md#when-studio-stops-unexpectedly).
- **Appearance** has *Theme* (follow the system, light or dark), *Density*
  (comfortable or compact) and *Link lines* (curved, the default, or right
  angles with rounded corners). Text size, display scale, high contrast and reduced
  motion follow your operating system. **Open system settings** opens the
  operating system's page for them.
- **Performance** has *Refresh interval*, from 50 to 5000 ms. A shorter interval
  updates the display more often. The Monitor adds its rows five times in each
  interval, at most 30 times a second. A longer interval puts less load on a busy
  machine. *Monitor history* sets how many rows the Monitor keeps. The range is
  1,000 to 1,000,000 and the default is 100,000. It also sets how many megabytes
  of payload the Monitor keeps for **Export capture**. The range is 1 to 1024
  and the default is 32. When either limit is reached, the oldest rows go first.
  The row limit is for the raw rows and, on its own, for the decoded frames of
  the **Decoded** view. A higher limit uses more memory. A lower limit drops the
  oldest rows at once.
  The page has three more groups:
    - *Rendering* chooses how Studio draws the canvas. The choices are
      **Automatic** (the graphics card when there is a usable one),
      **Hardware (GPU)** and **Software (CPU)**. Studio reads the choice when it
      starts, so a change needs a restart. When there is no usable graphics
      device, Studio draws on the processor and says why. For example, it says
      "Software (CPU), because: ...". A line, "Drawing now: ...", says what is in
      use. **About → Environment** has a *Renderer* row that shows the renderer in
      use. For one run, the option `vss_gui --render=auto|hardware|software` (or
      `--render <mode>`) and the environment variable `VSS_RENDER` win over the
      setting. The option wins over the variable. The page says "Restart Studio
      to use this choice." after a change. If the option or the variable is
      set, the page says "VSS_RENDER or --render is set, so it overrides this
      choice."
    - *Profiling* has *Record a performance trace*. It lets a Tracy profiler watch
      where Studio spends its time. This is how you find a slowdown. Studio
      remembers the switch and records again from its next start. It does not
      record if you start it with `--no-profile` or `VSS_PROFILE=0`. The trace
      listens on this computer only. It sends nothing until you connect the
      profiler. The status bar shows the address while the listener is open.
      *Let other computers connect* opens the listener to your network. You can
      choose it only before the listener opens. The option
      `vss_gui --profile-remote` does the same at start. If you turn the trace
      off, recording stops, but the port stays open until Studio quits. Builds
      without the profiler show the switches as unavailable ("Not available in
      this build"). See [profiling](../profiling.md).
    - *Debug access* is described under Help and diagnostics below.

    Studio also writes a line to `stalls.log` in its local data folder. It does
    this when the window stops answering for two seconds. The line names what
    Studio did at that time. Studio writes it independently of these switches. The
    file stays on your computer.

The **Updates** group at the foot of the General page has *Check for updates
automatically* and *Include pre-release versions*. See
[Updates](updates.md#turning-the-check-on-or-off). **Reset to defaults** restores
the other settings and leaves these two as they are.

The settings are stored with `QSettings`. On Windows they are in the registry
under `HKCU\Software\iainchesworthlabs\Virtual Serial Studio`. The saved
running setup is the file `running-setup.json` in `%APPDATA%\iainchesworthlabs\Virtual
Serial Studio`. On Linux and macOS the files are under `iainchesworthlabs/Virtual
Serial Studio` in the same way. On macOS the settings file is
`com.iainchesworthlabs.Virtual Serial Studio.plist`. Studio does not carry over
settings from builds that used an earlier name.

<picture><source srcset="../../images/settings-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/settings-light.png" width="860" height="760" alt="The Settings dialog on the General page. It shows Advanced mode, Default baud rate, the unsaved setup prompt and the Updates group. The pages Running, Appearance and Performance are listed on the left."></picture>

## Help and diagnostics

- **Tools → Setup check** says what this PC needs so other programs can use
  your ports. On Windows it looks for the Virtual Serial Studio driver (and
  names its version) or com0com. It also looks at whether administrator rights
  will be needed, and at the real serial devices. Either driver counts as ready.
  The com0com install guidance appears only when neither driver is found. If
  Studio's own driver or its helper service is absent, out of date or refused,
  the row offers a button. The button is **Set up Virtual Serial Studio** or
  **Update the driver**. See
  [The driver and its helper service](when-the-system-asks.md#windows). The
  *Windows Firewall* row also says whether Windows Firewall lets other computers
  reach a port that you listen on. It reads OK when nothing waits for other
  computers to connect, and it says that the firewall is not involved. On
  Linux and macOS it looks at pseudo terminals and your serial port group. It adds
  rows for the firewall, confinement and local network access when they
  matter. See [When the operating system asks, or says
  no](when-the-system-asks.md). A last row, *Continue without a driver*, has
  **Continue in test mode**. The chip at the top reads "Ready", "Not checked
  yet" or "1 thing to fix" (or "`<n>` things to fix"). **Re-check** asks again.
  On Windows, **Why is a driver needed?** shows how to install com0com. The
  status bar chip shows "Setup ready" or "Setup needs attention" and opens the
  same dialog.

<picture><source srcset="../../images/setup-check-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/setup-check-light.png" width="760" height="720" alt="The Setup check dialog on Windows. It lists the driver, administrator rights, real serial devices and Windows Firewall, each marked OK. A last row is Continue without a driver."></picture>

- **Help → Why is nothing arriving?** has five checks between the device and
  your program. The checks are:
    - *The port exists and is open*
    - *The port is linked to the device*
    - *The device is sending*
    - *A program has opened `<the port>`*
    - *Data reaches the program*

    Each check reads "Passed", "Needs attention" or "Not checked yet". It also has
    a sentence that says what to try. A **Try this** card gives the steps for your
    program. It has **Copy `<port path>`** and **Check again**. **Create support
    bundle** is in the footer.

    On Linux, Studio can see whether a program opened a
    pseudo terminal. On Windows, Studio can see whether a program opened a port of
    the Studio driver. The fourth check says so on those systems. On all other
    systems, Studio cannot see this, and the fourth check reads "Not checked yet".
    The last check always reads "Not checked yet", because Studio cannot see inside
    your program.

<picture><source srcset="../../images/troubleshoot-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/troubleshoot-light.png" width="640" height="760" alt="The Why is nothing arriving dialog. The port is open and has no link. The later checks are not yet run."></picture>

- **File → Support bundle** saves a ZIP named `vss-support-<date>.zip` (the date
  as `yyyy-mm-dd`). The list on the left has a row for each part. A part whose row
  you untick is not in the bundle. The rows are:

    | Row | File |
    |---|---|
    | Version and environment | `environment.txt` |
    | Driver state | `driver.txt` |
    | Setup | `setup.json` |
    | Event log | `log.txt` |
    | Port counters | `counters.csv` |
    | Serial ports on this computer | `serial-ports.txt` |
    | Calls to Windows | `trace.txt` (off until you turn it on) |
    | Licence | `licence.txt` (the licence number, edition, term and state, when a licence is installed) |

    A plugin can add rows of its own. The plugin must run, and you must allow it to
    add to the bundle. Its row reads **Added by** and the name of the plugin.

    The row is off until you tick it. Studio then asks the plugin for the files.
    The row shows the progress and has a **Cancel** button.

    **Calls to Windows** adds each call that failed, from Studio to Windows or to
    its serial library. It adds the code that Windows gave and the calls around
    it. Two more rows are *Licensee name* and *This computer's name*. They are off
    until you turn them on, and they add those names to `licence.txt`.

    The zip starts with `manifest.json`. It lists the parts that you chose. The
    parts that Studio makes never hold the bytes your ports sent and received. A
    part from a plugin can hold them, so read it before you save.

    Studio replaces passwords, tokens and keys with `[redacted]`. It shortens the
    path of your home folder to `~`. It leaves out your computer and user names,
    device serial numbers and the licence file.

    The right side of the dialog shows each file exactly as Studio will save it.
    For a file longer than 256 kB, it shows the first 256 kB. The saved file is
    whole.

    **Save bundle** asks where to save the bundle. Afterwards it offers **Show in folder**. If the save fails, it offers
    **Choose another place** and **Copy details**. Nothing is sent anywhere. You
    choose where to save the file.
- **Settings → Performance → Debug access** lets programs on this computer ask
  a running Studio what its ports and its engine do and what Windows does.
  Use it to find why a port does not open, why Windows refuses a COM number, or
  why a network client does not connect. It is off every time Studio starts.
  While it is on, the status bar shows **Debug access on**, and Advanced mode
  has a **Debug access** tab beside Monitor, Log and Topology JSON. Press the
  status bar chip to go to the tab. The chip never turns debug access off. A
  program that wants to use it asks first. You choose **Don't
  allow**, **Allow once** or **Allow until Studio quits**. Each use is written to
  a log in Studio's data folder. It uses a pipe that only you can open. Nothing
  is sent anywhere. The first switch reads "Let programs on this computer read
  what Studio is doing". The second switch reads "Let them read the bytes of
  traffic for ten minutes". It lets a program read the bytes that your ports
  carry, for ten minutes at most. **Disconnect all programs** ends every
  connection. **Show the Debug access tab** goes to the tab. The tab lists each
  program that waits for your answer, is connected, or you allowed until Studio
  quits. For each one it shows the name and the path. It also shows what you
  allowed it to do and when it connected. It shows how many requests it made and
  the last request. It says whether the program can read the bytes of traffic.
  **Disconnect** ends one connection and forgets that you allowed that program,
  so it asks you again. **Withdraw approval** does the same for a program that is
  not connected now. The tab also has **Turn off debug access**, **Disconnect all
  programs** and the second switch with the time that is left. `vss_cli debug` is the command line client. Its commands include:
    - `vss_cli debug snapshot` shows every port with its state, counters and last
      error.
    - `vss_cli debug trace --follow` shows the calls that Studio makes to Windows
      as they happen. It shows the code that Windows gave for each call that
      fails.
    - `vss_cli debug com` shows which COM numbers Windows keeps and why.

    See [A debug API for a running Studio](../debug-api.md).
- **Help → Support...** says where to get help for your edition and what to write
  before you ask. It has the **Create support bundle** button. It also has a
  **Copy** button for the version, edition, licence number and operating system.
  It copies addresses to the clipboard. It does not open a web page or a mail
  program.

- **Help → Help contents** (`F1`) has four cards, each with **Open**: *Setup
  check*, *Why is nothing arriving?*, *Keyboard shortcuts* and *About Virtual
  Serial Studio*.
- **Help → Keyboard shortcuts** lists every shortcut. It has a *Filter shortcuts*
  box. **Help → Copy diagnostic information** copies the build information and
  the environment for a bug report.
- **Help → About** shows the application icon, the version, the licence and the
  edition at the top, and has six tabs:
    - *About* has the GPLv3 notice and a link to the source code. On Windows, it
      also has a sentence about the driver versions. See [The driver and its helper
      service](when-the-system-asks.md#windows).
    - *Updates*: see [Updates](updates.md#checking-by-hand).
    - *Build information* shows the version, Git tag, Git revision, Short
      revision, Working tree, Branch, Build number, Built, Build type, Compiler,
      Qt built with and Boost.
    - *Environment* shows Operating system, Architecture, Kernel, Qt running,
      Platform plugin, Display, Renderer, Language and Profiling.
    - *Licences* lists the components that this build contains: Qt 6, Qt Canvas
      Painter, Boost, Boost.VirtualSerial, Monocypher and, in a build with
      profiling, Tracy.
    - *Fonts* lists IBM Plex Mono, Noto Sans Arabic and Noto Sans Hebrew, each
      with its version and licence. The fonts are built into the program.

    The version has the form `v1.0.0-beta.1+18.gabc1234.build.123`. It has the
    release, the number of commits after the release, the short commit and the CI
    run number. When the tree was modified, the version ends with `.dirty`. A
    plugin's version is written the same way, so a build of a plugin shows which
    commit it was made from.

    The two data tabs each have a button (**Copy build
    information** and **Copy environment**). The footer has **Create support
    bundle**, **Copy diagnostic information** and **Close**. **Copy diagnostic
    information** copies both tabs.

The application is available in nine languages (English, French, Spanish,
German, Hebrew, Yiddish, Japanese, Simplified Chinese and Arabic). It uses your
system's preferred languages in order and loads the first language that it has.
Any English variety is English, and Chinese is Simplified. There is no language
setting in the window.

Hebrew, Yiddish and Arabic switch the layout to right to left. The translations
are machine translations. No speaker reviewed them. `VSS_LANGUAGE` names one
language to try (for example `VSS_LANGUAGE=de`). `pseudo` or `pseudo-rtl` shows
every text accented and longer. Use them to find text that clips.

**About → Environment** shows the language that Studio chose. Studio has three
fonts built in, so that Hebrew, Arabic and the byte columns look the same on every
system. No Chinese or Japanese font is included. See [i18n.md](../i18n.md).

## Keyboard shortcuts

`Ctrl` is `Cmd` on macOS.

| Shortcut | Action |
|---|---|
| `Ctrl+N` / `Ctrl+O` | New / Open |
| `Ctrl+S` / `Ctrl+Shift+S` | Save / Save as |
| `Ctrl+Q` | Quit (the platform's Quit shortcut) |
| `Ctrl+Shift+N` | Add port |
| `Ctrl+Shift+C` | Copy port name |
| `F2` | Rename the selected port |
| `Delete` | Remove the selected port or link |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo / Redo the last change that can be undone |
| `Ctrl+L` | Connect ports |
| `Ctrl+K` | Search actions |
| `Ctrl+,` | Settings |
| `F5` | Refresh now |
| `Ctrl+Shift+A` | Advanced mode |
| `Ctrl+0` | Fit the topology (Advanced) |
| `Ctrl+D` | Duplicate the selected ports (Advanced) |
| `Ctrl+Shift+B` | Show or hide the toolbox (Advanced) |
| `Ctrl+Tab` / `Ctrl+Shift+Tab` | Next pane / Previous pane (Advanced) |
| `Enter`, `Alt+Enter` | In the topology: inspect the focused port, open Settings for the selected ports (Alt+Enter while editing, Advanced) |
| `F1` | Help contents |
| `Space`, `Ctrl+F` | In the monitor: pause, search (the search box is in Advanced). `Ctrl+F` also searches the log |
| `Ctrl+B`, `F3`, `Shift+F3` | In the monitor: set or remove a bookmark, next bookmark, previous bookmark (Advanced) |
