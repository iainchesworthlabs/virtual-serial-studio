# Getting started

## Simple and Advanced

The window has a **Simple** level and an **Advanced** level. Simple is the
default level. It is built for this job: "I need a serial port, now". It is a
list of your setups and a page of jobs.

Advanced is a diagram that you build on, with the panes that an integrator or a
diagnostician needs. Both levels show the same studio. When you switch, nothing
that you built changes. A setup that you make at one level opens at the other
level.

| | Simple | Advanced |
|---|---|---|
| Main area | **Your setups** (a list) and a page: the jobs, a job form, or the page of one setup | The topology diagram with a toolbox, and the Ports, Inspector, Send and Monitor panes |
| Add a virtual port, a linked pair or a real device | Jobs on the job grid | The launcher, the **Ports** menu and the toolbox |
| Connect ports, share a device, watch traffic | Jobs (and the Topology menu) | The **Topology** menu, the toolbox, and the diagram itself |
| Send text and see traffic | **Type to** and **Data going through** on a setup's page | The Send panel and the Monitor |
| Control lines, Break, line wiring, faults, owner, benchmark, Export as command, Plot, Log, Topology JSON | Hidden | Shown |
| Network endpoint and mock fixture | Hidden | Shown |
| Dialogs | Guided, with defaults | Editable addresses and More options |

To switch levels, use one of these:

- **View → Advanced mode** (`Ctrl+Shift+A`).
- The **Simple | Advanced** switch at the right end of the menu bar.
- **Settings**.
- The **Turn on Advanced mode** and **Advanced mode** links in the launcher and the dialogs.

Studio remembers the choice. The choice applies to every document. A command
that Simple hides still appears in the command palette, under "Needs Advanced
mode". The entry has a button that turns Advanced mode on.

## The window at a glance

### Simple

```
┌──────────────────────────────────────────────────────────────────────┐
│ File Edit Ports Topology Tools View Help  [Search] [Simple|Advanced] │
├───────────────────┬──────────────────────────────────────────────────┤
│ Your setups       │ What do you want to do?                          │
│ COM7 shared (2)   │  My program needs a serial port                  │
│   COM8 (PuTTY)    │  I have a serial device                          │
│                   │  Several programs or devices at once             │
│ Save... Open...   │  Look and check                                  │
│       Remove all  │                                                  │
├───────────────────┴──────────────────────────────────────────────────┤
│ Ports 2  Links 1  RX  TX  Engine running                 Setup ready │
└──────────────────────────────────────────────────────────────────────┘
```

- **Your setups** (left): one row for each setup. A setup is the ports that were
  built together and the links between them. Under each row are the ports that
  the setup holds. A device that you unplug reads **waiting for device** until
  it is back. If you make a setup at the Advanced level and no job
  describes it, the setup has the title "Made in Advanced mode". **New** goes
  back to the jobs. **Save…**, **Open…** and **Remove all** are below the list.
- **The page** (right) is one of three things: the job grid, a job form, or the
  page of the setup that you selected (see [Jobs](#jobs-simple)).
- The status bar shows the port and link counts and the receive and transmit
  rates. It shows the engine state, "Engine running" or "Engine stopped". It
  also shows a readiness chip that opens the setup check. If there are no ports,
  the left side says "No ports yet" and nothing else. A short message, such as
  "Copied COM7.", takes the place of the counts for a few seconds. After that,
  the counts come back. The chips on the right stay in place.

### Advanced

```
┌──────────────────────────────────────────────────────────────────────┐
│ File Edit Ports Topology Tools View Help  [Search] [Simple|Advanced] │
├───────────────┬──────────────────────────────────────┬───────────────┤
│ Ports         │ Attach Connect|Mock Share Fit        │Inspector|Send │
│ port  state   │ +----+ [port A]---[port B]           │ state, path   │
│ RX TX Dropped │ |Tool|                               │ traffic       │
│               │ |box |                               │ decoding      │
│               │ +----+  owner bar                    │ links, lines  │
│               │                                      │               │
├───────────────┴──────────────────────────────────────┴───────────────┤
│ Monitor | Log | Topology JSON                                        │
├──────────────────────────────────────────────────────────────────────┤
│ Ports 2  Links 1  RX  TX  Engine running                 Setup ready │
└──────────────────────────────────────────────────────────────────────┘
```

- **Ports** (left): one card for each port. A card shows the name of the port, its
  state, its path or address, and what decodes it. Point at a card to get a button
  that copies the path. The path is what your other program opens. Select a port
  here, in the topology or in the monitor, and the other two follow. With 6 ports
  or more, **Filter ports** narrows the list, and `Esc` clears the filter. Make the
  pane wider to get a table with the state, RX, TX and Dropped. To sort the table,
  click a column heading. Click again to reverse the order. Click a third time to go back to
  the order that Studio keeps. `Ctrl+Alt+S` does the same from the keyboard.
  Drag a heading to move the column. Drag its divider to resize the column, or
  press `Ctrl+Alt+Left` and `Ctrl+Alt+Right`. To choose the columns, right-click
  a heading or press `Ctrl+Alt+M`. You can add these columns: Kind, Address,
  Settings, Baud rate, Data bits, Parity, Stop bits, Flow control, Errors
  and Longest delay.
  **Reset columns** puts the columns back. Studio keeps the order, the columns
  and their widths for the next start.
- **Topology** (centre): one box for each port and one line for each link. Click
  a box to inspect it. Click a line to select the link. The row of buttons above
  it has **Attach real device**, **Connect ports**, **Mock fixture**, **Share a
  device**, **Fit**, **Remove port** and **Remove setup**. Use the toolbox on its
  left to build on the diagram (see [Building on the diagram](connecting-ports.md#building-on-the-diagram-advanced)).
  **View → Panes → Show links as a list** gives the same links as a list that a
  screen reader can read.
- **Inspector** (right): the selected port. At the top are its state, its path and
  buttons to pause it, stop it and send to it. **More** opens the menu of the port. If
  something is wrong, a note says what. **Try now** connects again, and **Find the
  cause** helps you. Then
  comes the traffic of the last minute, with the longest delay in Studio. Below it are sections that you can open and
  close, such as **Decoding**, **Analyse**, **Port settings**, **Links** and **Control
  lines**. A closed section still shows its state in
  a few words. If no program has the port open, the Inspector links to "Why is
  nothing arriving?".
- **Send** (right): the tab beside the Inspector. Use it to write bytes into an open
  port. To see both at the same time, drag its tab under the Inspector.
- **Monitor** (bottom): traffic rows with time, port, direction, bytes and a
  preview. **Log** and **Topology JSON** are panes of their own that start in
  the same tabs at the bottom. The **Plot** opens there too, from **View → Panes
  → Plot** (see [Plotting numbers](monitor-and-capture.md#plotting-numbers)). Show or hide each one from **View → Panes**. The
  **Log** has a port picker, an **Events** menu (**Errors**, **Started**,
  **Stopped** and **Other**), a search box and **Clear**. When the JSON has an
  error, the editor names the line and marks it. **Go to line** moves to that
  line. The editor finds these errors: syntax mistakes, bad names, bad kinds,
  bad modes, bad links and invalid serial settings.
- **Status bar**: port and link counts and receive and transmit rates. It also
  shows the engine state ("Engine running" or "Engine stopped"). If bytes are
  dropped, a chip counts them. A readiness chip opens the setup check. While a
  plugin reads data or records, a chip reads **Reading data** or **Recording**
  (see [Plugins](plugins.md)). The bar also has the edition chip (see
  [Licences](licences.md)). When a check finds an update, an **Update available**
  chip appears (see [Updates](updates.md)). While profiling is on, the bar shows
  the address of the profiling. A short message takes the place of the counts on
  the left until it goes. After that, the counts come back. The chips on the
  right stay in place.

### Moving the panes

**Ports**, **Inspector**, **Send**, **Monitor**, **Plot**, **Log**, **Topology
JSON** and the links list are panes that you can move. The topology stays in the middle.
Each pane has a title bar with a menu and a close button.

To move a pane with the pointer, drag the title bar or a tab. Drop guides appear:

- The centre square puts the pane in the same tabs as the pane under the pointer.
- The four squares around it put the pane left, right, above or below that pane.
- Squares at the edges of the window dock the pane there.

A shaded area shows where the pane will land. A pane that you drop outside the
window floats.

To move a pane from the keyboard, open the menu of the pane. Then choose one of these:

- **Float** (or **Dock**).
- **Move to the window edge** (**Left**, **Right**, **Top**, **Bottom**).
- **Beside** another pane (**Tab with**, **Left of**, **Right of**, **Above**, **Below**).

**View → Panes** lists every pane with a check mark for each pane that is open.
A pane that you closed comes back from there. **Next pane** and **Previous
pane** (`Ctrl+Tab` and `Ctrl+Shift+Tab`) move between the panes. Studio keeps
the arrangement between runs. **View → Reset layout** puts the panes back where
they start.

To rename a port, select it and press `F2`, or use **Ports → Rename port** or
the node's context menu. Links and the saved setup use the new name. A
pseudo terminal on Linux or macOS moves its stable path to the new name. A
program that opened it by that path needs the new one. The path of every
other kind stays as it was made.

The window opens at 1280 by 800 and works at sizes down to 960 by 640. Studio
remembers the pane sizes. **View → Reset layout** puts them back. **Theme**
(follow the system, light or dark) and **Density** (comfortable or compact) are
also under **View**.

## Jobs (Simple)

At the Simple level, the page on the right starts as the job grid. At the top is
a strip that says if this PC is ready to create ports that other programs can
open. The strip offers **Details**, or **Open setup check** when this PC lacks
something. Below the strip are the jobs in four groups:

| Group | Job | What Studio builds |
|---|---|---|
| My program needs a serial port | **Give my program a serial port** | One virtual port. |
| | **Connect two programs to each other** | Two virtual ports linked two-way, like a null-modem cable. |
| I have a serial device | **Use my device through a new port** | The device and one virtual port for your program. |
| | **Share my device with several programs** | The device and a virtual port for each program. |
| | **Try my device from this window** | The device alone, to type to and read from here. |
| | **Let other computers use my device** | The device bridged to a network port (default 4001). |
| Several programs or devices at once | **Put several on one line** | A [shared bus](connecting-ports.md#connecting-ports), like an RS-485 line. |
| | **Send several into one** | A join: everything the senders write reaches one receiver. |
| | **Let programs take turns sending to a device** | A split from the device to the programs, with an owner. One program sends at a time, and all programs get the device's replies. |
| Look and check | **See the data on a port** | Nothing new. It opens **Data going through** on a setup that you already have. That view only looks. |
| | **Check this PC is ready** | Opens the setup check. |

If the engine has no bus, **Put several on one line** is disabled with "Not
available in this build". If the engine has no network endpoints, **Let other
computers use my device** is disabled in the same way. Below the jobs, **Open a
saved setup…** opens the file chooser, and **Start from an example…** opens the
[templates](setups.md#saving-opening-and-templates).

A job opens a form. The parts of the form depend on the job:

- **The device**: **Plugged into this PC** (a list with **Refresh**) or **On
  the network** (an address, a port and TCP or RFC 2217).
- **The programs**: a row for each program, with a port name and an optional
  program name. A program name such as PuTTY is only a label. **Add a program**
  adds a row, up to 32 rows (64 rows for **Put several on one line**). **Add a
  device** adds a device where a device can take part. These are the jobs **Put
  several on one line** and **Send several into one**. With the Studio driver on
  Windows, the port name is a list of the next free COM numbers. On other
  systems, Studio picks the name.
- **On the other end** (give my program a port): the choice is **I'll type to it
  from this window** or **Send everything straight back**. The second choice
  makes a mock fixture that echoes.
- **Device speed (baud rate)** and **Other device settings**.
- **Name (optional)**. The setup file keeps the name and the tick boxes below.
- Tick boxes such as **Let me type to the device from this window** and **Show
  me the data going through**.

A sentence at the bottom says what Studio will build. **Create** builds it. If a
step fails, Studio removes what it made. On Windows, each new port can take up
to 1 minute to install. While Studio builds, the button reads **Creating**
(**Applying** when you change a setup). The rest of the form is off, and the
window stays responsive.

The page of a setup says what to do next:

- **What to do now**: for each program, a line such as "In PuTTY, open **COM7**
  at 115200 baud". A reminder says not to open the device itself.
- **Ports**: each port with its name, a copy button and a chip. The chip reads
  **No program yet** until a program opens the port. After that, it reads **Open
  in a program**, or **Open** only where Studio cannot see that. A device row
  shows **Open at 115200 baud**, or **Waiting for device** while the device is
  unplugged. A network listener shows how many computers are
  connected. If a program sets a baud rate that is different from the baud rate
  of the device, a note says so. **Add a program** adds a port and does not
  interrupt the other ports. The minus button closes one port.
- For programs that take turns, each row has a **Let this one send** button. The
  program that has the turn shows **Sending now**. The other programs only
  listen. If you close the program that has the turn, the first program that is
  left gets the turn.
- **Type to** a port: a box where you type and a view of what comes back.
  **Enter adds a line ending** is a switch.
- **Data going through**: **Show me the data going through** starts a live list
  of the data that goes each way. The list has **Pause**, **Clear**, **Show as
  hex** and **Hide**. It only looks.
- **Change…** opens the job form for the setup again. **Remove setup** closes
  the setup and names the ports that it closes. A setup that you made at the
  Advanced level has **Change in Advanced mode** instead. The page of that setup
  ends with **See it on the canvas (Advanced mode)**.

## The launcher (Advanced)

At the Advanced level, an empty studio shows the empty diagram and its toolbox.
**View → Show launcher** and **File → New** show the launcher. The launcher is a
page like the job grid, with four jobs:

- **Give my program a serial port.** It creates a virtual port and tells you the name to open.
- **Connect two programs.** It creates a linked pair, like a null-modem cable.
- **Share one device with several programs.** It opens the share wizard.
- **Watch traffic.** It starts a read-only copy of the traffic of a port.

At the top of the launcher is a strip that says if this PC is ready to create
ports that other programs can open. Below the cards, **Saved setups** shows your
most recent file with **Open** and **Browse**. When the first port exists, the
launcher disappears.

<picture><source srcset="../../images/launcher-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/launcher-light.png" width="1280" height="800" alt="The launcher at the Advanced level on Windows. It shows a setup warning strip, four job cards and the Saved setups row. The Simple | Advanced switch is beside Search actions."></picture>

The launcher in the compact density at the smallest window size, 960 by 640:

<picture><source srcset="../../images/launcher-compact-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/launcher-compact-light.png" width="960" height="640" alt="The launcher in the compact density at 960 by 640. The Search actions box and the Simple | Advanced switch are at the right of the menu bar."></picture>

## Quick start

1. Choose **Give my program a serial port**. At the Advanced level, choose **Ports → Add port** (`Ctrl+Shift+N`) instead.
2. Optional: give the port a name.
3. Optional: on Windows with the Studio driver, pick a COM number.
4. Press **Create**. At the Advanced level, press **Create port**. A dialog opens instead of a setup page.
5. Read the name that Studio shows, for example `COM7` on Windows or `/dev/pts/3` on Linux.
   At the Advanced level, the title of the dialog is the name to open.
   The title is **COM7 is ready**, or the path itself on Linux and macOS.
6. Press the copy button. At the Advanced level, press **Copy name** in the dialog.
7. In the other program, choose that port.
8. Find what the program writes in the **Type to** view of the setup, or in the monitor.

To try the port without another program, do these steps:

1. When you create the port, choose **I'll type to it from this window**.
2. Type in **Type to**.

At the Advanced level, use the **Send** panel instead:

1. Pick the port.
2. Type text.
3. Press **Send**.
4. Watch the monitor.

On Linux, the title of that dialog is the path. The dialog looks like this:

<picture><source srcset="../../images/port-ready-linux-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/port-ready-linux-light.png" width="760" height="720" alt="The Port ready dialog on Linux, with /dev/pts/1 in large type and a Copy name button"></picture>
