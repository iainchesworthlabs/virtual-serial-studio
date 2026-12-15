# Timing and control lines

## Delay and jitter on a link

A real wire is not instant, and a network hop adds more time. A link can hold
what it carries for a set time. You can use this to try a program that waits a
fixed time for a reply. The reply can come early, late or just at the limit of
the wait.

In a topology file, add `delay_ms` (0 to 60000) to any link. Add `jitter_ms` to
vary each chunk by up to that much on either side of the delay. In the window at
the Advanced level, right-click the link and choose **Settings...**. **Delay**
and **Jitter** are the same two numbers.

When you apply a change, Studio changes the link in place. The link keeps its
ports, its owner and its counters. The link discards the bytes that it still
holds for its delay when the delay changes. A new delay applies to what follows.
A monitor link takes no delay or jitter. Its **Settings...** have **Direction**
instead (see [Connecting
ports](connecting-ports.md#connecting-ports)).

```json
{ "mode": "bus", "members": ["master", "device-1", "device-2"],
  "delay_ms": 190, "jitter_ms": 10 }
```

Here every byte takes between 180 and 200 ms to reach each other member.

- **Jitter cannot exceed the delay.** For this reason, a byte is never due
  before it is sent. Studio refuses a file with a jitter that is more than the
  delay. It also refuses a file with `jitter_ms` alone.
- **Order is kept.** A chunk never overtakes the chunk before it on the same
  route, whatever the delays are. The extra wait can add up behind a slow chunk.
  The stream is never reordered.
- **Both ways.** On a duplex link, each direction waits the full delay. A round
  trip takes twice `delay_ms`. On a bus, the delay is the time from the moment a
  member sends to the moment each other member hears it.
- **Only the link is slowed.** The delay does not slow the ports at either end.
  It does not slow any other link that the ports are on.
- **If you remove the link, it drops what is still in transit.**
- The delay is a timer in Studio. It is not a model of baud rate. It adds to the
  time that the ports themselves take. The timer is accurate to a few
  milliseconds. A busy machine can make a byte late but never early. On Windows,
  while a setup runs, Studio asks Windows for a 1 ms timer period. For this
  reason, a delay is late by about 1 ms or less. Windows 11 can ignore the
  request while every Studio window is minimised or covered.

## Wire timing on a link

Without wire timing, a link passes on what it reads as soon as it can. Ten bytes
written at once arrive at once. A real wire takes a few milliseconds for them.

Some protocols depend on that time. Modbus RTU ends a frame with 3.5 characters
of silence. DMX512 needs a gap after a break. LIN needs a space before the
answer.

Turn on **Wire timing** in the link's **Settings...** (right-click the link at
the Advanced level). You can also add `wire_timing` to the link in a topology
file:

```json
{ "mode": "duplex", "sources": ["master"], "targets": ["device"],
  "wire_timing": { "bit_rate": 115200, "framing": "8N1" } }
```

- **Each character takes its real bits.** These are a start bit, 5 to 8 data
  bits, a parity bit if there is one, and 1, 1.5 or 2 stop bits. At 9600 bit/s,
  a byte of 8N1 takes about 1.04 ms. A byte of 8E2 takes about 1.35 ms.
- **Studio spreads a long write over the time that it takes.** It sends the
  write in short pieces. The next write waits until the write before it
  finishes. A break holds back what follows it for the length of the break. When
  the length is not known, the break lasts one character.
- **Whose rate.** Studio uses the rate of the sending port. If a program set a
  rate on the port (a Windows driver port), Studio uses that rate. Next, it uses
  the setting of the port itself, for a real serial port. Last, it uses the
  **Bit rate** and **Framing** on the link. If there is no rate, the link is not
  paced. The Log then says "no rate for this link" one time. To use the first
  two, leave **Bit rate** at "From the port".
- Wire timing is off unless you turn it on. Studio does not save it when it is
  off. A bus does not have wire timing, because a half-duplex bus already has a
  wire of its own.
- A version of Studio from before wire timing will not open a file that has wire
  timing.
- **Accuracy.** On Windows 10 (version 1803) and later, Studio keeps a pace to
  about 0.5 ms. On other systems, the pace is a little better than that. For a
  gap under 1 ms, Studio waits on the processor for the last part of the gap.
  This uses at most 10 percent of one processor core. Above that limit, Studio
  makes the release from the timer, and the release can be late. The link counts
  how many releases were late. Over RFC 2217, the gaps that a client sees are not
  reliable, because TCP can join and split what it sends.

## RS-232, RS-422 and RS-485

A Studio port has no electrical mode. A program cannot see the wiring. A label
of RS-232, RS-422 or RS-485 on a port changes nothing that the program can
notice. Such a label also promises behaviour that Studio does not have.

For a program, the standards differ in how many stations share the wire and in
who hears whom. Links model these two things. The table shows how.

| Wiring | In Studio | Who hears whom |
|---|---|---|
| RS-232, one device | A **two-way** link (a null-modem cable) | Each end hears the other. |
| RS-422, or RS-485 with four wires. A master transmits to many devices. The devices answer on a pair that only the master hears | A **split** from the master's port to the device ports, with modem lines off | A device hears the master. The master hears every device. The devices do not hear each other. |
| RS-485 with two wires, with every station on one pair | A **shared bus**, as a half-duplex line if you want collisions reported | Every station hears every other, and none hears itself. |

To make the four-wire case, use **Topology → Connect ports…** and choose
**Split one port to many**. You can also use
`{ "mode": "split", "sources": ["master"], "targets": ["device-1",
"device-2"], "emulate_modem_lines": false }`. A split already carries the
answers of the devices back to the master.

Do not add a one-way join from the devices back to the master's port to make it
complete. That makes a loop, and Studio refuses it. The window says "That link
would create a loop". The message from `vss_cli` is "link would create a cycle".

To listen but not take part, give a listener a **monitor** or a **join** from
the ports. See [One master, several programs and a silent
listener](sharing-a-device.md#one-master-several-programs-and-a-silent-listener).

### RS-485 is half-duplex, and a bus can be

On a real two-wire RS-485 line, one station talks at a time. A station switches
its transmitter on, sends, and switches it off. This happens in hardware
(automatic direction) or when the program raises and drops RTS.

A shared bus gives the same hearing. A master that waits for the answer to each
poll works as it does on the wire. A bus that you make in the plain way does not
enforce the one-at-a-time rule. If two programs send at once, both are heard,
whole, in the order that their bytes arrived.

You can make a bus a **half-duplex line** instead. The bus then has a line rate.
Studio tells you when two stations were on the line together. It also tells you
when one station answered too soon. To make the bus a half-duplex line, tick
**Half-duplex line** on the **Shared bus** page of **Topology → Connect
ports…** (Advanced). You can also tick it in **Settings for** the bus, or write
it in the topology file:

```json
{ "mode": "bus", "members": ["master", "device-1", "device-2"],
  "half_duplex": { "bit_rate": 9600, "turnaround_ms": 2,
                   "collisions": "garble", "rts_gating": false } }
```

You can leave out every member of `half_duplex`. The setting `"half_duplex": {}`
is a line at 9600 bit/s that reports and changes nothing. A bus without
`half_duplex` is the plain bus, as before. Studio writes nothing for it.

- **The line rate.** In the topology file, the setting is `bit_rate` (50 to
  12000000 bit/s). In the window, it is **Line rate**. A byte takes 10 bits, as
  at 8N1. A message of `n` bytes is on the line for `10 × n ÷ bit_rate` seconds
  from the moment its program sent it. **The other stations hear it when its last
  byte leaves the line**, not before. For example, 8 bytes at 9600 bit/s arrive
  8.3 ms after they were sent. If a program sends two messages one after the
  other, the second follows the first. Set the rate that your equipment uses. The
  rate belongs to the bus itself. It does not read or change the baud rate of any
  port.
- **Overlap is reported.** A message that starts while the message of another
  station is still on the line collides with it. The Monitor and the Log show a
  line such as "device-2 sent 6 bytes while device-1 was sending". The bus counts
  it (**collisions**).
- **What the stations hear of a collision.** In the topology file, the setting
  is `collisions`. In the window, it is **If two send at once**. With `report`,
  both messages arrive as they were sent. Your programs carry on, and you read
  what happened in the log. With `garble`, every byte of both messages arrives
  inverted (`41` arrives as `BE`), as a receiver on a real line reads corrupt
  data. A checksum fails, and a master that retries sends the message again. The
  bus counts the bytes that it spoilt (**garbled**). A capture still shows what
  was sent. Studio spoils the whole of each message that it received, not only
  the part that overlapped, because it does not know where a frame ends. A
  collision never loses a byte.
- **Turn-around.** In the topology file, the setting is `turnaround_ms` (0 to
  60000). In the window, it is **Turn-around**. The line stays taken for this
  time after the last byte of a station. During this time, its transmitter
  releases the line. Another station that starts inside that time answers too
  soon. Studio reports it ("device-1 sent 5 bytes inside the turn-around time
  after master") and counts it as a collision. With `garble`, only the hasty
  answer is spoilt. The turn-around does not delay any byte. To make a device
  answer *later*, use a delay in a [scripted
  device](command-line.md#scripted-devices-with-vss_cli-respond). Studio adds a
  delay on the bus itself (`delay_ms`) after the line time. It applies to every
  station in the same way.
- **RTS.** In the topology file, the setting is `rts_gating`. In the window, it
  is **Send only while RTS is high**. A station sends only while its RTS is high.
  It holds the line for as long as RTS is high. Studio does not carry what the
  station sends with RTS low. It reports this and counts it as **dropped**. If
  another station sends while the first station holds RTS high, the two collide.
  **In this build this applies to loopback ports only**, where you set RTS
  yourself in the Inspector. Every other kind of port always sends, as a station
  with an adapter that switches by itself does. Studio never mutes such a port.
  The reason is in the next list.
- **Too far ahead.** A program that writes faster than the line for a long time
  can fill the memory. Studio drops a message that cannot start within 1 minute
  of the time when it was sent. It reports the message and counts it as
  **dropped**.

What a half-duplex line still does not do:

- **It does not follow a program's RTS.** A program on a port raises RTS,
  writes and drops RTS within microseconds. Studio does not learn of the RTS in
  step with the bytes. A Windows driver port reports RTS only when Studio asks.
  A pseudo terminal has no modem lines. The RTS of a real serial port is
  Studio's own output to the device. An RTS that Studio reads too late can mute
  a program that did everything right. For this reason, Studio does not use it.
  For the same reason, Studio does not notice when a program drops RTS before the
  last byte leaves. On real hardware, this cuts a frame short.
- **No echo.** A port never hears its own bytes. A transceiver that echoes what
  its station sends is not modelled. Some adapters do this. For this reason, a
  program that expects to read its own transmission back will not read it.
- **No electrical mode.** A port still has no RS-232, RS-422 or RS-485 label.
  The line belongs to the bus.
- **Real devices bring their own time.** Bytes from a real serial port or from
  another computer already used their time on a real wire or a network before
  Studio reads them. Studio adds the line rate in addition. Two real devices that
  overlapped before the bytes reached Studio are not seen as a collision.
- **Timing is the PC's.** Nothing arrives before its time on the line is over. A
  busy machine can make it later.

## Control lines

Select a port to see its control lines in the **Inspector**. **DTR** and **RTS**
are switches, and **Break** is a button. CTS, DSR, DCD and RI are chips ("CTS on"
or "CTS off"). A port that cannot drive lines says so. Virtual ports accept the
operations and report their own state, but they have no physical wires. The
Inspector is an Advanced pane.

A Studio mock port, such as a plugin's fixture, holds DTR and RTS too. What it
sets crosses its link, as the lines of a device do. The program on the port at
the other end sees DSR, DCD and CTS move.

A mock port has no wire to hold down for a break. The **Break** button there sets
the port's own level, and the program on the link hears nothing. For a break the
program can read, use a break in **Send**, or inject the **Break** fault on the
fixture. See [Mock fixture](adding-ports.md#mock-fixture-advanced).
