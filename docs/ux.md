# User experience design

This page records who the window is for, how the two levels differ, and the
human-factors reasoning behind the layout. The task-by-task instructions are
in [the user guide](user-guide/index.md). The screen-by-screen specifications are in
[the screen specifications](https://github.com/iainchesworthlabs/virtual-serial-studio/blob/develop/docs/gui-design/docs/00-product-brief.md).

## Who it is for

Three classes of user share the same engine but not the same vocabulary.

### The operator

"I have a program that needs a serial port and the machine has none."

- Knows the port name that the program expects, not link modes or URIs.
- Cares that the port exists, is stable and can be opened.
- Works at the **Simple** level and, ideally, never sees the word
  *topology*.

### The integrator

"I need several programs to share one device, or to feed one program from
several sources."

- Understands split, join and redirection conceptually, but not the library's
  `link_mode` enum.
- Often runs against a test rig and repeats the same setup.
- Uses **Simple** for the routine work. Uses **Advanced** to wire network
  endpoints or owner policies.

### The diagnostician

"Why does nothing arrive, and which build is this?"

- Reads counters, control lines and the traffic log.
- Wants raw addresses, fixtures, the topology JSON and reproducible commands.
- Uses **Advanced** plus `vss_cli --verbose`, the support bundle and the
  Tracy profiling build.

The two levels are two vocabularies for the same operations. They are not a basic
and a pro feature set. Every port and link that you create at the Simple level is
an ordinary studio object. When you change the level, what you built does not
change.

## Principles

1. **Start from the job, not the mechanism.** The Simple level is a list of
   your setups and a grid of jobs. The jobs are: give my program a port, connect
   two programs, use or share a device. Two more jobs are: put several programs
   on one line, and see the data. At the end, each job says what to open in the
   other program.
2. **Recognition over recall.** Operations are menu items, toolbar buttons or
   dialogs that list the actual ports by name. For the everyday jobs, you do not
   type an address. The command palette (`Ctrl+K`) finds any action by its words.
3. **Progressive disclosure.** Simple shows the everyday jobs. Advanced adds
   the diagram, the panes and the options. A "More options" row in a dialog
   says what is there and how to turn it on.
4. **Plain language first.** The words in the window are "two-way", "one-way",
   "split", "join", "watch" and "linked pair". Internal names stay in the code.
5. **Say what will happen.** Before you press the button, every dialog prints a
   sentence that describes the result. The real names are in bold.
6. **Prevent rather than report.** Dialogs refuse self-links, loops and too few
   targets before they create anything. The add-port dialog adds unique
   suffixes without a message.
7. **Fail visibly and locally.** Errors name the operation. The engine's message
   is behind "Copy details". Errors do not close the window or discard the
   setup. A wizard that fails part-way removes what it created.
8. **Degrade, never pretend.** When the engine cannot do something, the window
   shows the control disabled with "Not available in this build". In some cases,
   the window shows the simpler variant instead. The list is in
   [08-engine-gaps.md](https://github.com/iainchesworthlabs/virtual-serial-studio/blob/develop/docs/gui-design/docs/08-engine-gaps.md).
9. **Everything works from the keyboard.** Every action has a menu item. The
   shortcut list comes from the same action registry as the menus.
10. **Accessibility.** Every control has a name, a role and a visible focus
    ring. Targets are 24 pixels or more. The window works in both themes and at
    200 percent text. A test that walks every dialog checks this.
11. **Unsaved work.** A prompt protects unsaved work on exit. You can turn the
    prompt off for scripted sessions.

## The two levels

| Surface | Simple | Advanced |
|---|---|---|
| Menus | Same menus, with some items hidden | Adds Network endpoint, Mock fixture, Export as command, Link wiring, Owner, Add port/fixture/pair, Tidy layout, Fit, Duplicate, Benchmark, Toolbox, Log, Topology JSON |
| Main area | **Your setups** list and a page: the job grid, a job form, or the page of one setup | The topology diagram with a toolbox and a row of buttons (Attach, Connect, Mock, Share, Fit, Remove) |
| Panes | None: the setup's page holds what to open, **Type to** and **Data going through** | Ports, Inspector, Send and Monitor |
| Ports | A row per port on the setup's page, with a copy button and a chip | A table with name, role and path, state, RX, TX, Dropped and a filter |
| Inspector | Not shown | State, path, what is wrong and the traffic of the last minute. Sections for decoding, analysis, connection, port settings, links, control lines (DTR and RTS switches, Break) and fixture behaviour |
| Send and Monitor | A text box and a live data list per setup | Send (Repeat, Saved sends) and Monitor (filters, search, ASCII or Hex, Export) with Log and Topology JSON tabs |
| Dialogs | Guided, with a read-only address and collapsed settings | Address editable, settings open, More options |
| Status bar | Counts, rates, hub state, readiness chip | Adds a chip when bytes were dropped |

At Simple, the window does not show the Ports, Inspector, Send and Monitor panes
or the diagram. The page of a setup carries the feedback that a beginner needs.
This is which port to open, whether a program opened the port, and what data
arrives. Advanced brings the panes and the diagram back. It also adds a canvas
to build on.

You can switch the level in four ways:

- The checkable menu item (**View → Advanced mode**, `Ctrl+Shift+A`).
- The segmented switch at the right of the menu bar.
- A switch in Settings.
- The links in the launcher and the dialogs.

The setting is global and Studio saves it. The window always shows the current
level, so a screenshot shows which level it is.

### Screen map

Simple:

```
Menu: File Edit Ports Topology Tools View Help     [Search actions] [Simple|Advanced]
┌──────────────────┐  ┌──────────────────────────────────────────────┐
│ Your setups      │  │ Job grid, a job form, or the page of a setup │
│  (list)          │  │                                              │
│ Save… Open…      │  │                                              │
│        Remove all│  │                                              │
└──────────────────┘  └──────────────────────────────────────────────┘
Status: Ports Links RX TX Hub                          Setup ready
```

Advanced:

```
Menu: File Edit Ports Topology Tools View Help     [Search actions] [Simple|Advanced]
┌───────────────┐  ┌──────────────────────┐  ┌──────────────────┐
│ Ports         │  │ Buttons              │  │ Inspector | Send │
│               │  │ Toolbox | Topology   │  │                  │
│               │  │          Owner bar   │  │                  │
└───────────────┘  └──────────────────────┘  └──────────────────┘
Monitor | Log | Topology JSON
Status: Ports Links RX TX Hub  [dropped]               Setup ready
```

At the Advanced level with no ports, the diagram is empty and the window shows
the toolbox. **View → Show launcher** opens a page with the four first jobs. At
the minimum window size of 960 by 640, the toolbar shows icons only and the panes
are shorter.

## Task flows

### Give my program a port (operator)

At Simple, choose the **Give my program a serial port** job and then **Create**.
The page of the setup then says which port to open. At Advanced, or from the Ports
menu, choose **Ports → Add port** and then **Create port**. The **Port ready**
dialog shows the name to open in large type, with **Copy name**. The disclosure
below it holds the saved-setup entry and the equivalent `vss_cli` command.

Design notes:

- The name field is pre-filled and the suffix is automatic.
- The dialog explains the three kinds in one sentence each.
- The result sentence changes with the count.
- When there is no driver, the dialog says so ("port-1 is ready inside Studio").

### Connect two programs (operator)

**Connect two programs** makes a linked pair like a null-modem cable. The
dialog shows both ports as large names under "Program A opens" and "Program B
opens". It also says which control lines are wired.

### Wire existing ports (integrator)

**Topology → Connect ports** lets you choose a relationship in plain words
(two-way, one-way, monitor, split, join, shared bus). It lists only ports that
exist and updates its summary sentence as you change the choice. It validates the
choice before it closes. After a failure, the data in the dialog stays. At
Advanced, you can also draw the same links on the diagram, from one box to
another.

### Share a device (integrator)

**Share a device** is a three-step wizard:

1. Choose the device.
2. Say how many programs, and see which port each program will open.
3. Read a summary of what to open in each program.

When there are too few driver pairs, the wizard says so. It offers to create
another pair or to keep the extras inside Studio. The wizard is one rollback unit.
A failure removes what it created. You can add a program to a share or remove a
program from a share later. This does not disturb the other programs.

### Watch traffic (diagnostician)

**Watch traffic** adds a read-only copy of a port as a Studio-only port, so you
can remove the watcher when you finish. It never drives modem lines.

### Diagnose (diagnostician)

Select a port. The Inspector then shows state, counters and control lines. These
items help you to diagnose a problem:

- **Help → Why is nothing arriving?** leads you through the steps from device to
  program.
- **Tools → Setup check** reports what the PC needs.
- **File → Support bundle** gathers the setup, the log and the environment. It
  never holds the bytes that the ports carried.
- **About → Environment** gives the build.

## Human factors decisions

- **The job grid is a page, not a wizard.** It names the jobs in the user's
  words and says what each job produces. Each job is one short form with a
  sentence that says what Studio will build. The finished setup stays in the list
  on the left. At Advanced, a launcher page with four jobs is available from
  **View → Show launcher** and **File → New**.
- **Readiness is always visible.** The job grid and the launcher show a strip, and
  the status bar shows a chip. They say whether other programs can open the ports
  that Studio creates. The most common failure is that the port exists but no
  program can see it.
- **Say only what Studio can see.** Studio can tell when a program opened a port
  in two cases. These are a pseudo terminal on Linux and a port of the Studio
  driver on Windows. In these cases, the port reads *Waiting for program* and then
  *Program connected*. In all other cases, a healthy port reads *Open*. The
  troubleshooting list says "Not checked yet" for the last steps. Studio does not
  guess.
- **The log is Advanced.** The log is useful when you diagnose a problem and is
  noise for everyone else. The monitor carries the everyday feedback.
- **Simple shows setups, not wiring.** The page of a setup says which port
  to open in which program. It hides the boxes and lines. A beginner must not need
  to read a diagram to use a port. **See it on the canvas (Advanced
  mode)** shows the diagram, where the boxes are the mental model. At Advanced,
  **View** also has a list of links, for screen readers and for people who prefer
  a list.
- **Level is global, not per document.** A user works as an operator or as a
  diagnostician. A user does not switch from file to file.
- **Refresh is adjustable.** The default is 250 ms, and it gives a live view. The
  Monitor takes its rows five times in that interval, so they do not jump. A busy
  machine can use a slower refresh. This does not change what the studio does.
- **Theme and density follow the user.** The theme follows the desktop by
  default. You can force a theme, because lab machines and screenshots often need
  a fixed light or dark surface. Density is comfortable or compact.
- **Almost all text uses the platform font.** The window uses the platform UI
  font. Text metrics, scripts and accessibility settings then match the rest of the
  desktop. Studio embeds three open-licence fonts for two jobs only. IBM Plex
  Mono is for the hex, byte and monitor columns. Noto Sans Hebrew and Noto Sans
  Arabic are for the letters that the system font cannot draw
  (`THIRD_PARTY_NOTICES.md`, "Bundled fonts"). Studio includes no Chinese or
  Japanese font.
- **English and eight translations, with right-to-left languages.** The
  translations are French, Spanish, German, Hebrew, Yiddish, Japanese,
  Simplified Chinese and Arabic. Hebrew, Yiddish and Arabic mirror the whole
  layout. See [i18n.md](i18n.md).

## Accessibility

- Every control has an accessible name and role.
- Colour is never the only signal. The table and the inspector print states as
  text, and the topology labels its links.
- Shortcuts are standard where the platform has a standard, and the Help menu
  lists them all.
- Dialogs are keyboard-navigable, validate on accept, and keep the user's input
  when validation fails.
- `vss_gui --selftest` walks the main window and every dialog in both themes,
  and a second CTest entry repeats the walk at 200 percent scale. The test fails
  on an unnamed focusable control, a target under 24 by 24, a control that cannot
  take keyboard focus, or clipped text.
- `VSS_HIGH_CONTRAST=1` drops the custom stylesheet and uses the system
  palette. `VSS_REDUCE_MOTION=1` makes every transition zero-duration.

## Open design questions

- Does the Connect dialog need to remember the last relationship for each user?
- Which engine capabilities are worth building next? Two are disabled. The first
  is undo for the add and remove of ports. The second is a check of whether a
  program opened a port. It applies to macOS and to a Windows port that is not from
  the Studio driver. Each is a row in
  [08-engine-gaps.md](https://github.com/iainchesworthlabs/virtual-serial-studio/blob/develop/docs/gui-design/docs/08-engine-gaps.md).

## Roadmap

1. Undo and redo for ports that you add or remove with the menus and dialogs.
   This waits until the engine can restore endpoint identities exactly. You can
   now undo link, owner and name changes. You can also undo edits on the Advanced
   diagram.
2. Save the line wiring in the setup file. The matrix and the fault
   injection are done.
3. Show whether another program opened a port on macOS. Do the same for a
   Windows port that is not from the Studio driver. Linux pseudo terminals and
   Studio driver ports show the *Waiting for program* and *Program connected*
   states now.
4. Reconnect for a port that failed, with the note and button that the design
   specifies. The **Recreate ports** banner covers Windows driver ports that a
   restart removed.
5. Real-device templates that open the attach dialog.
6. Apply the baud rate and the framing that an RFC 2217 client asks for to a real
   device. The server is linked to that device.
