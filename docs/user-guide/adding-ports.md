# Adding a port

**Ports → Add port** (`Ctrl+Shift+N`) asks what you want to make:

- **Virtual port**: a port that other programs can open.
- **Linked pair**: two ports wired together like a null-modem cable.
- **Real device**: a serial device plugged into this PC, so you can share it.
- In Advanced, the cards **Network endpoint** and **Mock fixture** also appear.
  They do not make anything yet, and **Create port** stays off. Use **Ports →
  Network endpoint** and **Ports → Mock fixture** instead (see below).

<picture><source srcset="../../images/add-port-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/add-port-light.png" width="760" height="840" alt="The Add a port dialog with five choices and the Virtual port settings below"></picture>

## Virtual port

- **Name**: Studio adds a unique suffix if the name is taken. If **How many** is
  above 1, the names are `port-1`, `port-2` and so on. **How many** must be 1
  to 32.
- **COM number**: this field is for Windows with the Studio driver and its
  helper service, and only for *Best available*. *Automatic* takes the lowest
  COM number that Windows keeps for a port that is gone and that nothing uses.
  It never takes COM1 or COM2. For example, if you delete COM17 and make a port
  again, the new port gets COM17. A port with a number that the computer used
  before is made in less than 1 second. A port with a number that the computer
  never used before takes about 30 seconds. For about 45 seconds after you
  delete a port, Windows still counts its number as taken. Studio waits for this
  time to pass and does not take another number. If Windows keeps no such number,
  Studio takes a number above the ports that this PC already has. Or type the
  number that a program expects, 1 to 255. The field names one port, so it is
  off when **How many** is above 1. A number that is refused is explained under
  the field, and nothing is made. See [Choosing a COM number
  (Windows)](windows.md#choosing-a-com-number-windows).
- **Kind**: the choices are *Best available (recommended)*, *Pseudo terminal*
  and *In-process loopback*. *Best available (recommended)* uses the Virtual
  Serial Studio driver on Windows when the driver is installed. If it is not
  installed, Studio uses com0com. On Linux and macOS, *Best available
  (recommended)* uses a pseudo terminal. The port of *In-process loopback* is a
  port that only Studio can open. It sends back everything it receives, except
  on a shared bus and as a watcher, where it only listens. On Windows there are no pseudo terminals, so
  *Pseudo terminal* is disabled there.

A sentence under the form says what Studio will create. When you press **Create
port**, a dialog opens. The dialog has the path in large type, **Copy name** and
a note on how to use the port. It also has the buttons **Connect COM7 to
something**, **Create another** and **Done**. The title reads, for example,
**COM7 is ready**. On Linux and macOS, the title is the path.

On Windows, the button reads **Creating** while Studio makes the port. This can
take up to 1 minute for a COM number that this computer never had before. The
window stays responsive. **Show details** gives the saved-setup entry and the
equivalent `vss_cli` command.

If there is no driver on Windows, the title reads "port-1 is ready inside
Studio". The dialog warns that other programs cannot open the port. It has a
button for the setup check. If a driver is installed and the port is one that
only Studio can open (an in-process loopback), the note says so. The note does
not ask you to install a driver.

## Linked pair

**Connect two programs** creates two ports that talk to each other. Choose the
pair name.

With the Virtual Serial Studio driver on Windows, Studio makes both ports when
you press **Create pair**. Windows chooses their COM numbers. The port fields
read "Chosen when you create the pair", and no free pairs are needed.

With only com0com on Windows, the two names are shown for you to read. They come
from the free com0com pairs. The dialog uses a pair that already exists and
never creates one. On Linux and macOS, the names are paths such as `/dev/pts/3`.
DTR is wired to DSR and RTS to CTS, as on a standard null-modem cable. Neither
the driver nor com0com asks for administrator permission.

With com0com, if there are not enough free driver pairs, the button is disabled
and the dialog points to the setup check. The share wizard can create another
pair. In Advanced, **More options** shows **Line wiring** and **Port kind**.
Only *Standard null-modem* and *Best available* can be chosen in this build. The
other wirings and kinds are disabled with "Not available in this build".

The picture shows a Windows PC with no free com0com pairs. **Create pair** is
off, and the dialog points to the setup check.

<picture><source srcset="../../images/linked-pair-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/linked-pair-light.png" width="760" height="700" alt="The Connect two programs dialog with Create pair disabled and a warning that there are not enough free driver pairs"></picture>

## Real device

**Attach a real device** lists the serial devices when the dialog opens. Press
**Refresh** after you plug in a device. A com0com pair end is listed as
*Virtual* and cannot be chosen, because it is a port and not a device. A port
that the Virtual Serial Studio driver made is listed in the same way. Studio
cannot tell in advance that another program holds a device. If a program holds
it, opening fails with a message that offers **Try again** and **Choose
another**.

If the device is not listed, **Enter a path instead** takes `COM3` or
`/dev/ttyUSB0`. When you choose *Real device* in the Add port dialog and press
**Next**, this dialog opens. **Attach device** opens the device.

In Simple, the settings (baud rate, data bits, parity, stop bits, flow control)
are collapsed with a one-line summary. In Advanced, they are expanded. **Use
common defaults** sets 115200 8N1. The baud rate lists go up to 12000000. You
can type a rate from 50 to 12000000.

Whether a rate works still depends on the system and the device. Studio reports
a refusal when it applies the rate.

Keep **Capture traffic in the monitor** ticked to record the traffic. The dialog
shows the address that it will use, for example `serial://COM3?baud=115200`. In
Advanced, you can edit the address. The address that you edit takes priority
over the fields.

Studio opens the device one time and keeps it open. Your programs open the port
that Studio creates, not the device.

### When the device is unplugged

If you unplug the device, its port shows **Waiting for device**. The links stay,
and your programs keep their ports open. Studio looks for the device one time
each second. When the device is back, Studio opens it again with the same
settings.

Studio identifies a USB adapter by its serial number, not only by its name. If
the system gives the adapter a new name, Studio finds it. The port then uses the
new name, for example `COM7` in place of `COM3`. Save the setup to keep the new
name. If a different adapter takes the old name, Studio does not open it.

Some adapters have no serial number. On Windows and Linux, plug such an adapter
into the same USB socket. If two adapters have the same serial number, Studio
opens a device only under its old name. On macOS, the name of the port
identifies the device.

Studio does not wait for a port that you stop or pause. It also does not wait
for a device that was not there when you attached it.

<picture><source srcset="../../images/attach-device-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/attach-device-light.png" width="760" height="960" alt="The Attach a real device dialog lists COM3 as available. The address is serial://COM3?baud=115200."></picture>

## Network endpoint (Advanced)

**Ports → Network endpoint** (**Put a device on the network**) bridges a real
serial device to a network address, as `vss_cli bridge` does. In the dialog,
choose these items:

- The **Port to share**: a device, a port that is already in Studio, or **A new port in Studio**.
- The transport under **Share it using**: TCP, UDP or RFC 2217.
- The role of Studio: **Connect to a server (client)** or **Wait for other computers to connect (server)**.
- The address and the port.

Waiting works for TCP, UDP and RFC 2217. **Start bridge** links the port and the
address both ways. You can put the network port on a port that is in Studio
already. Studio then links the two ports and does not open the device again.

**Test from this PC first** picks the server role on `127.0.0.1`. **Edit
address** lets you type the address yourself (see [network addresses](network.md#network-addresses)).
The dialog shows the equivalent `vss_cli bridge` command.

If a client cannot connect because the other computer refuses at that moment,
the error offers **Create anyway and keep trying**. Studio makes the port now.
The port waits and connects when the other computer answers.

Two network ports cannot listen on the same address and port. TCP and RFC 2217
share one set of port numbers. UDP has its own set. An address that covers every
interface overlaps any other address on that port. Studio says so before it
makes anything. It does this if the other port is in the setup, and also if
another program holds the address.

You can put a network port on a [shared bus](connecting-ports.md#connecting-ports)
and not bridge a device to it. For this, write the port in a setup file or in
**Topology JSON**. See [A device on another computer](network.md#a-device-on-another-computer).

<picture><source srcset="../../images/network-endpoint-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/network-endpoint-light.png" width="760" height="900" alt="The Put a device on the network dialog with TCP chosen, a server address and the equivalent vss_cli bridge command"></picture>

You can change a network port after Studio makes it. Choose **Settings...** on
the port. Use its context menu at the Advanced level, or double-click the port.
In the **Network port settings** dialog, you can change the role (server or
client), the address, the port to bind and the allow list. **Apply** keeps the
name and the links of the port.

## Stopping and pausing a port (Advanced)

You can close a port and keep it in the setup. This applies to a port that you
made from an address. These ports are real devices and network ports.

To close a port, choose **Stop** in the menu of the port on the diagram, or
press the **Stop** button in the Inspector. The effect depends on the port:

- A network client disconnects from the other computer and does not try again.
- A server releases its address and disconnects its clients.
- A serial device is closed, so another program can use it.

The port keeps its name and its links. It shows a **Stopped** chip. **Start**
opens the port again. If the other computer of a client refuses, the client keeps
trying.

**Pause** and **Resume** close and open the port in the same way. But a paused
port is saved in the setup file as `"paused": true`, so the setup opens with the
port still paused. A stopped port is not saved.

Studio does not hold the data that is sent to a stopped or paused port. The data
is lost. A virtual port and a mock fixture have none of these buttons. A stopped
port is not *Failed*. A *Failed* port is a port that stopped by itself.

## A network client's state (Advanced)

The ports list and the Inspector show one of these states for a network client:
**Connecting**, **Connected**, **Failed** or **Retrying**. A sentence names the
target and, for a failure, the reason.

For example, a failure shows: "Could not connect to tcp://192.168.1.50:4001: Connection refused. Trying again."

On the diagram, the client's tile shows the address that it connects to. The
Inspector also lists these items:

- The remote address and port.
- The time when the connection came up.
- The last error, with its code.
- The time of the next try.
- What the client received and sent since the connection came up.
- How many times the client reconnected.
- The last 10 events, with their times.

The Inspector does not report the local address and port. It says so.

## Mock fixture (Advanced)

**Ports → Mock fixture** adds a scripted pretend device for tests without
hardware. Give the fixture a name and a baud rate. Choose a port to link it to
two-way, or *Nothing yet*. When you choose a port that exists, the sheet starts
at the baud rate of that port. In **Settings...** for a port, a box offers to use
the same settings for the ports that are linked to it. Linked ports then keep one
speed.

A plugin's fixture type also stands at a mock port. The Add sheet of that type's
tile makes one, and names the plugin on the port. A setup that names such a part
asks the plugin for the instance when it is read. It asks only while the
plugin has room for one more. Plugins is where the rest are added. See
[Plugins](plugins.md), "Plugins in the rest of the window".

A plugin fixture on a shared bus sends its data to every port on that bus. The
Inspector warns you while that includes a real device or a network port, because
the data can go over the replies of other devices.

<picture><source srcset="../../images/mock-fixture-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/mock-fixture-light.png" width="760" height="620" alt="The Add a mock fixture dialog with a name, baud rate and the port to link it to"></picture>

A fixture can do two things by itself. In the Inspector, or in the context menu
of the port, **Echo received bytes** sends every byte that is written to the
fixture straight back. Do not use it on a shared bus with a real device: the
echo goes out on the wire of the device, over the replies. Studio warns you when
an echo gets to a real device or a network port over a bus. The **Generator** sends **Text line**, **Fixed pattern**
(hex), **Counter** or **Random bytes** at a chosen rate. It sends until you press
**Stop generator**.

To inject a fault, select the fixture and choose **Open line matrix and faults** in the Inspector (or **Topology → Link wiring**).
You can inject a parity error, a framing error, an overrun, a break, a hang-up or
a disconnect. Each fault is reported as an error event on the port. The fixture
then stops and shows *Failed*, as a real device does after a fault. To inject a
fault again, add another fixture. **Injected so far** lists every fault that you
inject.

Faults work on fixtures and, on Windows, on a port of the Studio driver. On a
driver port, all six faults are raised at the program that has the port open.
The program is told of a parity error, a framing error, an overrun or a break, as
it is on a wire. **Hang-up** drops DCD and DSR. **Disconnect** takes the port
back from the program.

On a driver port, the port itself keeps running and does not show *Failed*.
Studio shows no error event. The buttons are off, with the reason, until a
program has the driver port open. For any other port, the buttons are off.

The same dialog has the **line matrix** for the link between the fixture and the
port that it is linked to. The rows are the outputs DTR and RTS. The columns are
the inputs DSR, CTS, DCD and RI. To make an output drive an input on the other
port, tick the box where they meet. You can also pick a preset. A change applies
at once, including to the inputs that the other port already shows.

The default is the null-modem cable (DTR to DSR and DCD, RTS to CTS). One wiring
serves both directions of the link. The setup file keeps the wiring. A
port whose driver cannot set RI shows it in Studio only.

<picture><source srcset="../../images/fixture-faults-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/fixture-faults-light.png" width="1100" height="760" alt="The line matrix and faults dialog for a fixture. It shows six Inject buttons, the Injected so far list and the control line state."></picture>

### Answer with a script (Advanced)

A port can act as a device with no program behind it. Choose **Answer with a
script...** in the context menu of the port. Write the script, or open a script
file, and press **Apply**. The dialog starts with a short example, and it says
what is wrong while you type.

- On a fixture, the script is the device at the end of the links of the port. It
  answers what the links deliver.
- On a virtual port, the script answers the program that opens the port.
- On a real device or a network port, the script answers what arrives from the
  other side.

A script waits for fixed bytes and sends fixed bytes, after a delay. It can also
send a list on a schedule. [Scripted
devices](command-line.md#scripted-devices-with-vss_cli-respond) describes the
format. The Inspector shows how many requests the script matched and how many
replies it sent.

The setup keeps the script, so it answers again when you open the setup. **Remove
the script** ends it. A fixture cannot echo and have a script at the same time.
