# Links between ports

## Building on the diagram (Advanced)

At the Advanced level you can build straight on the topology. Everything here
makes the same ports and links as the dialogs. Use the method that you prefer.

- **The toolbox** on the left of the diagram lists tiles. The **Ports** tiles
  are **Port**, **Fixture**, **Loopback**, **Device** and **Network**. The
  **Bundles** tiles are **Pair**, **Split**, **Join**, **Bus**, **Switch**,
  **Redirect**, **Monitor**, **Share** and **Bench**. A **Switch** is for
  several programs that send to one port, one owner at a time. A **Bench** is
  several fixtures, and each fixture is paired with its own port. Use **View →
  Show toolbox** (`Ctrl+Shift+B`) to hide or show the toolbox. Drag the edge
  between the toolbox and the diagram to make the toolbox wider. The tiles then
  go into two or more columns. Hold the pointer over a tile to see its full name
  and what it does.
- **Add a tile.** Drag the tile onto the diagram, or select it and press
  `Enter`. A small **Add** sheet opens. The sheet asks for a name and for each
  end. An end can be a new port, a new fixture, a loopback or a port that you
  already have. For a bundle with a count, the sheet asks **How many**. Under
  **More settings** it asks for the baud rate and framing. On Windows the sheet
  for a **Port** also has a **COM number** field. The field is set to
  *Automatic*, and its list has the free numbers. Studio refuses a number that
  is in use. A message beside the field says what holds the number. For a
  **Monitor**, if you choose an existing port as the watched end, the sheet
  shows the baud rate and framing of that port. The monitor uses them. **Add**
  makes the ports and the link in one step. If a step fails, it removes what it
  made. **Device**, **Network** and **Share** open their own dialogs.
  **Topology → Add port**, **Add fixture** and **Add pair** do the same from the
  menu.
- **Link two boxes.** Drag from the round handle on the edge of one box onto
  another box. Then choose **Two-way**, **One way, from A to B** or **Monitor A
  on B**. If you drop on empty space, Studio offers **New port here**, **New
  fixture here** and **New loopback here**. For these, the ways to link are
  **Two-way**, **One way, to the new port** and **Monitor on the new port**.
  Studio also offers **Share <port> over the network...** and **Connect <port>
  to a server...**. These two open the network dialog. If you drop on a port
  that is on a shared bus, Studio offers **Add <port> to the bus with <port>**.
  If you drop on a port that is not on a bus, it offers **Shared bus for <port>
  and <port>**. If a drop closes a loop, Studio refuses it with "That link would
  create a loop". If you select several boxes, **Link selected** in the box's
  menu builds a split, a join, a bus or a switch. From the keyboard, **Connect
  from here** (`Ctrl+L`) asks for the other port.
- **Right-click a box** to see its menu. It has **Inspect**, **Rename**,
  **Duplicate** (`Ctrl+D`), **Connect from here**, **Copy name** and
  **Delete**. **Duplicate** is not available for a real device or a network
  client. Each of these can be opened only one time. **Settings...** shows the
  baud rate, data bits, parity, stop bits, flow control and timeouts. It shows
  only the settings that the kind of port has. The port actions are **Send
  bytes**, **Start repeat** and **Open in monitor**. **Decode as...** is also
  there when a plugin that decodes is on. It has a check mark and the name of the
  protocol while the port is decoded. **Analyse** is there when a plugin such as
  Bus health is on. It switches each tool on or off for the port (see [Tools that
  look at a whole line](plugins.md#tools-that-look-at-a-whole-line)). In Advanced,
  **Answer with a script...** makes the port act as a device. For a fixture it is
  under **Simulate**, with **Start generator** and **Echo received bytes**.
  **Share over the network...**,
  **Connect to a server...** and **Make a bus with...** are also in the menu. A
  port that is on no bus also has **Add to a bus**, which lists the buses it can
  join. A network port has no such item; it joins a bus from the bus's own menu.
  A real device or a network port also has **Pause** and **Stop** (see
  [Stopping and pausing a
  port](adding-ports.md#stopping-and-pausing-a-port-advanced)).
  **Right-click a line** to see its menu. It has **Settings...** (see [Delay and
  jitter](timing-and-control-lines.md#delay-and-jitter-on-a-link)), **Reverse
  direction** and **Delete**. **Reverse direction** is for a one-way link. A bus
  of three or more ports has **Take <port> off the bus** for each port on it. It
  also has **Add <port> to the bus** for each port that is on no bus. A port that
  is on such a bus has the same item in its own menu. A bus of two ports has no
  port to spare, so neither menu offers that one. Right-click empty space to add
  a port, a fixture, a loopback or a bundle, or to choose **Select all**.
- Drag a box, or select it and press the arrow keys, to move it. The setup file
  keeps where you put the boxes.
- **Topology → Tidy layout** arranges the boxes again. **Fit** (`Ctrl+0`) fits them
  in the pane.
- **Zoom.** A small bar in the bottom-right corner of the diagram has **Zoom
  out**, the current zoom and **Zoom in**. Press the current zoom to go back to
  100 percent. Hold `Ctrl` and turn the mouse wheel to zoom around the pointer.
  A pinch on a trackpad does the same. Press `Ctrl+Plus` or `Ctrl+Minus` to zoom
  in or out. Press `Ctrl+1` to return to 100 percent. Press `Ctrl+0` to fit
  everything. The zoom runs from 25 to 400 percent.
- **Double-click** a box to open its **Settings...** (a network port opens its
  network settings). Double-click a line to open the settings of the link. A
  monitor line has no delay to set. If you double-click a monitor line, it opens
  the port that it watches in the monitor.

You can undo most of these steps. See [What this build cannot do](limits.md#what-this-build-cannot-do).

## Connecting ports

Use **Topology → Connect ports…** (`Ctrl+L`) to create a link. The item is
enabled when two ports exist. The table shows the ways to link ports.

| Relationship | Use it when | What the target sees |
|---|---|---|
| **Two-way** | You want two ports to behave like a null-modem cable. | Everything, both directions. |
| **One-way redirect** | Data must flow from A to B only. | Writes from A; B cannot reply. |
| **Monitor** | You want to watch without disturbing. | A one-way copy that never drives modem lines. |
| **Split one port to many** | Several programs must see the same device. | Each target receives a copy of the source. |
| **Join many ports into one** | Several publishers feed one program. | The target receives every publisher's data. |
| **Shared bus** | Several programs share one wire, like stations on an RS-485 line. | Every other port's data; never its own. |

A monitor can copy only what the port's program writes (**Transmit only**), or
only what is written into the port (**Receive only**). The default is to copy
both (**Both directions**). Choose the direction under **Direction** in
**Settings...** for the monitor line. You can also choose it in the Inspector of
the port at the copy end.

In a topology file, the setting is `"direction"` on a monitor link. Its value
is `"both"`, `"transmit"` or `"receive"`. A file without it means `"both"`.
Studio refuses any other value.

The dialog has these rules:

- It lists only ports that exist.
- It refuses a port that is linked to itself.
- It needs at least two targets for a split, two publishers for a join and two
  ports for a bus.
- It prints a sentence that describes the result before you make the link.

If you ask for a link that makes a loop, Studio refuses it. Its message names
the pair, and nothing changes.

<picture><source srcset="../../images/connect-ports-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/connect-ports-light.png" width="920" height="700" alt="The Connect ports dialog. The six ways to link ports are on the left, and Shared bus is the last of them. The From and To ports are on the right."></picture>

A join has **Choose one owner at a time** under **More options** (Advanced).
Only the owner's bytes reach the target. Studio counts the bytes of the other
ports as dropped.

On a two-way link or a split, the owner is one of the targets. Only the bytes
of the owner reach the source. Studio counts the bytes of the other targets as
dropped. What the source sends reaches every target. The owner bar under the
diagram shows who the owner is. It has **Give to** and **Release owner**.

A shared bus carries no modem lines and has no owner. A port can be on only one
bus. A bus has at most 64 members.

At the Advanced level the bus page has
**Half-duplex line**. It gives the bus a line rate and reports two ports that
send at the same time. See [RS-485 is half-duplex, and a bus can
be](timing-and-control-lines.md#rs-485-is-half-duplex-and-a-bus-can-be). If the
engine has no bus (see **What this build cannot do**), Studio disables the
choice with "Not available in this build".

To remove a link, select its line and press `Delete`, or use **Topology →
Remove link**.

When you remove a port, Studio asks first. It also removes the links of the
port. If the port belongs to something that Studio built together, such as a
share, the question has two choices. They are **Remove only** that port and
**Remove the whole setup**. The menu item **Ports → Remove setup** also removes
the whole setup.

If you remove the port of one program from a share, the other programs keep
sharing. If you remove a port on a shared bus, the port leaves the bus. The bus
goes when fewer than two ports remain. If you remove one publisher of a join,
the other publishers keep sending to the target.

To take a port off a bus and keep the port, right-click the bus in the diagram
and choose **Take <port> off the bus**. The same item is in the menu of a port
that is on the bus. The other ports stay on the bus, and the bus keeps its
delay, its jitter and its counters; **Undo** puts the port back. Studio offers
this only for a bus of three or more ports, because a bus of two has no port to
spare. Remove the bus when two stations are no longer wanted.

To put a port on a bus that is there already, right-click a port on no bus and
choose **Add to a bus**. Then choose the bus to join. With one bus in the setup
there is nothing to choose: the item reads **Add to the bus with <port>**. The
menu of a bus says the same the other way: **Add <port> to the bus** for every
port on no bus. Or drag a wire to a port on the bus. The chooser then offers
**Add <port> to the bus with <port>**.

To see the traffic on a bus, right-click the bus, or a port on it, and choose
**Add a monitor to the bus...**. Studio opens **Watch traffic** with the bus
chosen. See [Watching traffic](monitor-and-capture.md#watching-traffic). The
monitor is not a member of the bus, so it does not use one of the 64 places.

Either way the bus keeps its id, its delay, its jitter and its counters. The
ports already on it are not disturbed, and **Undo** takes the new member off
again. One bus holds at most 64 ports. A full bus keeps the item in the menu and
says so, instead of doing nothing.

## Link wiring and ownership (Advanced)

- **Topology → Link wiring** opens the line matrix and faults dialog for the
  selected port (see [Mock
  fixture](adding-ports.md#mock-fixture-advanced)). If no port is selected, it
  opens the dialog for the first fixture. The dialog sets which signals the port
  drives on the port at the other end of its two-way link.
- **Topology → Owner** goes to the owner bar under the diagram for a join or a
  split that uses an owner policy. You can release the owner or give it to
  another port. On a join, the new owner is one of the sources. On a split, it is
  one of the targets, never the device that the targets share. A link with one
  target has no choice to make, so it has no bar.
- **Tools → Benchmark** sends data from one port and counts what arrives on
  another port. You can use it to measure a cable or a driver pair. Choose the
  two ports, the amount (1, 10 or 100 MB) and the chunk size. Then choose
  **Run**. The bar shows the progress, and **Cancel** stops the run. The result
  is *Passed* if every byte arrived. It is *Failed* if some bytes did not
  arrive, and it shows the number lost. **Copy result** puts the figures on the
  clipboard. Do not link the two ports in Studio, because the data must travel
  through the cable or the driver pair. The measurement is the same as
  `vss_cli bench`. The dialog shows the matching command.

Some of these depend on what the engine can do. See
[what this build cannot do](limits.md#what-this-build-cannot-do).

## Data passes through a port

When a link writes bytes into a port, Studio sends them on along the other links
of that port.

In this example, port 1 has a two-way link to port 4. Port 4 has a two-way link
to a network server. Port 4 is also on a bus. The bytes from port 1 reach the
server and the other ports on the bus. The bytes from the server reach port 1
and the bus.

- A port never gets the same bytes twice. Bytes never go back to the port that
  they came from. For this reason, a two-way link or a bus does not echo.
- A one-way link passes bytes on in its own direction only.
- A monitor on a port shows what the port reads and what is written into it,
  each once.
- The listeners of a split still do not hear each other.
- A delay on a link is added to the delay of the next link.

## Ports under running programs

A port of the Studio driver tells Studio when a program opens it. On Linux, a
pseudo terminal does the same. The Ports list and the Inspector show **Waiting
for program** until something opens the port. After that, they show **Program
connected**. With several programs to start, you can see which port still shows
**Waiting for program**.

Studio's ports disappear with Studio. A program that holds a port loses it if
you remove the port, start a new setup or close the window. A program that lost
its port can stop or show a bare error.

Before you do any of these, Studio names the ports that programs hold and asks
you to confirm. Studio asks nothing if no known program holds a port. For a port
that Studio cannot observe (a hardware port, com0com, or anything on macOS),
Studio does not guess. It does not warn either.

## When a program will not let go of a port (Advanced)

Windows frees a port at once when its program ends, so this problem is rare. It
happens when a program that still runs holds the port. A second program cannot
open the port.

1. Turn on **Advanced**.
2. Select the port (it shows **Program connected**).
3. Press **Release port...** in the Inspector.

The dialog names the program and its process. It also says how long ago data
last passed on the port. This is only a fact. Studio cannot tell a stuck program
from a quiet one, so it never says that the program is stuck.

Choose one of these ways. Then press the button.

- **Take the port back** (try this first). The program keeps running, but its
  connection to the port stops working. Another program can then open the port
  at once with the same COM number. The Studio driver does this. Studio does not
  touch the program.
- **End the program.** Windows closes the program at once, as *End task* in Task
  Manager does. The program cannot save anything. Studio ends only your own
  programs. To end the program of another user, run Studio as administrator
  (**Restart as administrator** in **Tools → Setup check**). Until then, this
  choice is off and says why.
