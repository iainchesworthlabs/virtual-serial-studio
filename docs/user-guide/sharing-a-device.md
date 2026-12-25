# Sharing a device

## Sharing one device with several programs

**Topology → Share a device** opens a wizard with three steps. The steps are
**Device**, **Programs** and **Ready**.

1. **Which device?** Choose the device to share.
2. **How many programs?** Set the number of programs, from 1 to 32.
3. Choose **Share device**.

In step 1, Studio shows a summary of the settings of the device under **Device
settings**, with **Change**. You can change the settings of the device, or
choose **A network device instead**.

In step 2, the table lists the port that each program will open. It also says
whether other programs can open the port. What the table shows depends on the
platform:

- On Windows with the Virtual Serial Studio driver, Studio makes a port for each
  program when you share. It does not count free pairs. The wizard warns only if
  you ask for more ports than one user can hold (16). For example, the wizard
  warns "Only 16 of the 17 programs can open their port".
- On Windows with only com0com, each outside program needs its own com0com
  pair. If there are not enough free pairs, the wizard shows a warning, for
  example "Only 2 of the 3 programs can open their port". It offers **Create
  another pair** (administrator permission) or **Keep the third as Studio
  only**.
- On Linux and macOS, every port is a pseudo terminal.

In step 3, Studio builds the ports and the split link. The wizard ends on a
summary of the port that each program must open. The summary has **Copy**,
**Open monitor** and **Done**. If a step fails, the wizard removes what it
created.

**Add another program** on the summary adds one more port (up to 32). Studio
makes the port and adds it to the link that exists. The link keeps its identity,
and the other programs keep their ports. No bytes are lost for them.

Studio copies everything that the device receives to all of the ports. Whatever
a program writes goes back to the device. To add a port to a share later, select
any port or link of the share and choose **Topology → Add a program port**. In
Advanced, **Share a device** is also on the toolbar.

The three steps of the wizard, on Windows. The second picture shows the case
where no driver pair is free, so the ports work only inside Studio.

<picture><source srcset="../../images/share-device-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/share-device-light.png" width="760" height="700" alt="Share step 1. The device is COM3, and its settings are shown for review."></picture>

<picture><source srcset="../../images/share-programs-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/share-programs-light.png" width="760" height="760" alt="Share step 2. Three programs are listed with the port that each will open. A warning offers Create another pair."></picture>

<picture><source srcset="../../images/share-ready-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/share-ready-light.png" width="760" height="640" alt="Share step 3. The program terminal is on COM7, the program test-tool is on COM8, and the program logger is Studio only."></picture>

## Uploading to an ESP32 or Arduino board through Studio

An upload tool restarts the board with DTR and RTS, and it can change the speed.
Usually Studio does not pass these on to a real device, so the upload does not
start. To pass them on:

1. Share the board with one program.
2. Open **Settings** for the port of the board.
3. Choose **Let the program that uses the device set its speed, DTR and RTS**.
4. In the upload tool, choose the port that Studio made.

Some chips have a USB port of their own, such as the ESP32-C3, ESP32-C6 and
ESP32-S3. They need another reset, which `esptool` cannot choose by itself
through Studio. Add `--before usb-reset`.

These rules apply:

- Only one program can control the board. If a second program port can write to
  it, the board keeps its speed, DTR and RTS, and the log says so.
- On Windows, this needs a port of the Studio driver. On Linux and macOS, a
  pseudo terminal has no DTR or RTS. Use an RFC 2217 server there. For example,
  `esptool` can open `rfc2217://127.0.0.1:4000`.
- CTS, DSR, DCD and RI of the board do not go to the program.
- When RTS is high and DTR is low, the board is in reset. If the program then
  sets DTR high, Studio waits up to 250 ms for RTS to go low. The board then
  gets both in one step. Studio also waits when a program connects and sets
  only DTR low, so that the board does not restart.
- DTR and RTS can move before all the bytes that the program sent are on the
  wire. Do not use this to switch an RS-485 transmitter.

[Network ports](network.md) has the other rules of this choice.

## One master, several programs and a silent listener

Some serial protocols put one master and several devices on a single two-wire
line. Modbus RTU does this over RS-485. The master asks, the addressed device
answers, and every station hears every byte. A shared bus gives each program its
own port. It makes the ports behave like that one line. You can try a master
against several device programs, and watch the line, without hardware.

1. Choose **Add a port** for each program. The programs are the master, device 1
   and device 2.
2. Choose **Topology → Connect ports…**.
3. Choose **Shared bus**.
4. Tick the three ports.
5. Choose **Connect**. The sentence reads "Each of master, device 1 and device 2
   hears what the others write, and none hears itself."
6. In each program, open one port. The dialog that opens when Studio makes a
   port shows which port to open. Its title is, for example, **COM7 is ready**.
7. To listen but stay off the line, add one more port. Call it *listener*.
8. Choose **Join many ports into one**.
9. Tick the three bus ports as the ports that send.
10. Tick *listener* as the target.
11. Open an analyser on *listener*.

The analyser hears what each of the three ports writes. Nothing that *listener*
writes reaches the bus, because a join is one way and *listener* is not on the
bus.

The same setup as a topology file, for `vss_cli run` or **File → Open**:

```json
{
  "version": 1,
  "name": "polled-bus",
  "ports": [
    { "name": "master",   "kind": "virtual" },
    { "name": "device-1", "kind": "virtual" },
    { "name": "device-2", "kind": "virtual" },
    { "name": "listener", "kind": "virtual" }
  ],
  "links": [
    { "mode": "bus", "members": ["master", "device-1", "device-2"] },
    { "mode": "join", "sources": ["master", "device-1", "device-2"],
      "targets": ["listener"], "emulate_modem_lines": false }
  ]
}
```

A topology file must have `"version": 1`. A member that Studio does not know is
an error. For this reason, Studio finds a misspelt name when it opens the file.

On the command line, `vss_cli bus --virtual=3 --tap=virtual` makes the three
bus ports and the listener. It prints the port that each program must open.

What to expect:

- **No echo.** A port never hears its own bytes. A program that reads back what
  it sent, as an RS-485 transceiver does in a loop, sees nothing of its own.
  Studio mixes bytes from different ports in the order that they arrive. Nothing
  arbitrates when two programs talk at once. The bytes are interleaved, not
  corrupted. A master that polls and waits for the answer is not affected.
- **No modem lines.** A program that toggles RTS to switch its transceiver still
  runs. The line goes nowhere. Do not use a bus to carry DTR or RTS.
- **One bus per port.** A route must not run from the bus out to another port
  and back in to the bus. Studio refuses that with "That link would create a
  loop".
- **Ports on other computers.** A TCP, UDP or RFC 2217 port can be a member too.
  A device on another machine can be on the same bus.

## Who is on the other side of a port

Next to the name of a port, the list and the inspector can show what Studio
learns about the program or the computer behind it. The text can be one of these
items:

- **The speed a program set.** "Program set 19200 7E2" gives the baud rate, data
  bits, parity and stop bits that the program chose. The program sets them with
  `SetCommState` (Windows driver ports) or `tcsetattr` (pseudo terminals).
  Studio does not guess. A port that nobody configured, a TCP or UDP pipe and a
  mock fixture say nothing. On a Linux pseudo terminal, the kernel forces the
  slave to 8N1, whatever a program asks for. For this reason only the baud rate
  is known, and the row says "Program set 19200" with no framing. macOS keeps
  the framing. Studio asks the system which of these cases applies. Studio
  cannot tell apart a program that sets exactly 38400 8N1 on a pseudo terminal
  and a program that set nothing. The last setting stays after the program
  closes the port.
- **Clients of a listener.** A `tcp-listen`, `udp-listen` or `rfc2217-listen`
  port says "Clients connected: 2". It says "No remote connected" if no client
  is connected. A device that dropped off a bus is as silent as an unplugged
  device. This item shows it.
- **A speed mismatch.** If the ports of one link do not run at the same baud
  rate and framing, Studio marks the port in the warning colour. The text is
  "Differs from *name* in baud rate or framing". In the same case, `vss_cli run`
  prints `warning: link 3: members run at different baud rates or framing: ...`.
  For a real serial port and an RFC 2217 client, Studio uses the speed at which
  they were opened. For a device that follows its program, it is the speed that
  the device runs at now. For an RFC 2217 server it uses the speed that its last
  client set, or the speed that you gave it. Studio still carries the bytes across a mismatch. A program
  that is set to 19200 on a 9600 line works in Studio. It fails on a real wire,
  and this warning tells you. The comparison leaves out a port whose speed is not
  known. An unknown speed is never a warning.

`vss_cli run` also prints "program set", "connected" and "last data N s ago"
under each port. The last activity is the time when a port last moved a byte.
The engine already keeps this time for each port
(`endpoint_info::stats.last_activity`). The window does not show it.
