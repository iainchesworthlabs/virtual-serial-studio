# Network addresses

Under the choices in the dialogs, every endpoint is an address. The engine
accepts these forms, and you can type them in Advanced and in `vss_cli`:

| Address | Meaning |
|---|---|
| `serial://COM3?baud=115200` | A real serial device with framing options. |
| `tcp://host:port` | A TCP client. Studio connects to a server. |
| `udp://host:port` | UDP datagrams sent to and received from one address. |
| `tcp-listen://host:port` | A TCP server. Studio waits for other computers. Up to 32 can connect. What you send goes to all of them. |
| `udp-listen://host:port` | UDP datagrams from any sender. Replies go to the senders that Studio heard from recently. |
| `rfc2217://host:port` | RFC 2217 serial-over-network. Studio connects to an access server. |
| `rfc2217-listen://host:port` | An RFC 2217 access server. Studio waits for serial-over-network clients, for example pySerial's `rfc2217://`. |

An in-process loopback port reports its path as `loopback:<name>`.

An RFC 2217 server speaks Telnet with the COM-PORT option, so a client opens
it as a serial port. Data passes through as it does for TCP. The client's
DTR and RTS are the endpoint's output lines, so a linked port sees them as
DSR, CTS and DCD. The CTS, DSR, DCD and RI that reach the endpoint are
sent to the client as modem state.

An RFC 2217 server has a speed and framing. A client that asks for them is told
what the port has. A client that sets them changes them. If you give the port
settings in **Settings** for the port, it starts with those.

A port that is linked to the server is told the speed of the server. An example
is an RFC 2217 client in front of a device. The device then runs at the speed
that the program on the other side expects. This is the speed that the last
client set, or the speed that you gave the port.

When you change the settings of a server, Studio closes it and opens it again
on the same address. The clients connect again.

The **Network endpoint** dialog can bridge a real device. Its **Device
settings** give the baud rate and framing that Studio opens the device with.
The default is 115200 baud. Choose **Change** and set the speed of the device,
for example 9600 baud.

A program that connects to an RFC 2217 server can set the speed, DTR and RTS of
a real device. The choice is **Let the program that connects set the speed, DTR
and RTS of the device** in the dialog. It is on for a new RFC 2217 server in front of a device.
For a device that is in Studio already, open **Settings** for its port. Choose
**Let the program that uses the device set its speed, DTR and RTS**. These rules
apply:

- The device takes the baud rate, data bits, parity and stop bits. It does not
  take the flow control.
- The device starts with its own settings. It keeps them until a program sets
  others.
- DTR and RTS of the device go high and low as the program sets them. While no
  program is connected, both are high.
- If more than one port can write to the device, it keeps its speed, DTR and RTS,
  and the log says so. If the ports share it with one owner at a time, the owner
  sets them.
- All the clients of one server count as one port. The last client that sets a
  speed or a line wins.
- If the device refuses a speed, it goes back to the speed before, and the log
  says why. Studio cannot set mark or space parity this way.
- The setup file keeps the choice, and the speed that the device starts with.

## An RFC 2217 client

`rfc2217://host:port` is Studio's own RFC 2217 client. It makes the connection
when the port is made. It reports an address that cannot be reached when
you add the port. The settings go in the address after the port, as in
`rfc2217://lab:7001?baud=115200&data=8&parity=none&stop=1&flow=none`. Studio asks
the server to use the COM-PORT option. When the server agrees, these rules apply:

- The settings of the server's port belong to the server. If the address has no
  settings, Studio asks the server for its speed, data bits, parity, stop bits
  and flow control. Studio uses the answer. So a device on a bus that runs at
  9600 is not set to 115200. Studio sets the settings on the server if the
  address has `baud`, `data`, `parity`, `stop` or `flow`, or has `settings=own`.
  Studio sends them again when the settings of the port change.
  `settings=device` asks for the server's own settings. A speed or framing that a
  program sets on the other side of the link is still sent to the server.
- DTR and RTS follow the port's. CTS, DSR, DCD and RI that the server reports
  are the port's inputs.
- A break that arrives at the port is sent as break on, a wait for the length of
  the break, and break off. The length on the wire is only as accurate as the
  network, so a short break can arrive longer or shorter. Do not use this method
  for a device that times a break closely. The log says this the first time.
- A server that reports a break (the break bit of the line state) gives a break
  in the stream. The break is in order with the bytes around it. RFC 2217 has no
  length for a break, so the break is one character time. It is marked as not
  measured.

A server that does not offer RFC 2217 is used as a plain byte stream, and the
log says so.

A framing, parity or overrun error that the server reports for a byte that it
received badly does not end the connection. The error is counted in the port's
error total and written to the log (at most once a second). The port stays open.

A serial chip reports a framing error, and sometimes a parity error, together
with a break. Studio counts the break only. The first time the server reports a
line state with an error in it, the log shows that state as the server sent it.
The client also takes part in the Telnet binary and suppress-go-ahead options
that serial servers expect.

To let other computers connect, allow the port through the host firewall and
listen on an interface that they can reach (`0.0.0.0` for all interfaces). Try
`127.0.0.1` first. Studio does not use the network unless you add an endpoint
like these. The exception is the check for updates, which is off until you turn
it on (see [Updates](updates.md#updates)).

## Who may connect

A listening address can carry a list of the computers that are allowed to
connect. The list goes after the port. It is `?allow=` and then addresses or
ranges, separated by commas.

```text
rfc2217-listen://192.168.1.10:7001?allow=192.168.1.0/24,10.0.0.5
tcp-listen://0.0.0.0:4001?allow=fd00::/8
```

A computer that is not on the list is disconnected as soon as it connects,
before it can send or receive a byte. A UDP datagram from such a computer is
ignored. An address alone means that computer. `a.b.c.d/n` is every address that
shares the first `n` bits. IPv4 and IPv6 both work. An IPv4 address that arrives
written as IPv6 counts as the IPv4 address.

The list is not a password and does not encrypt anything. An address can be
forged, and the data crosses the network as it is. The list keeps strangers on
the same network away from a port.

To use the list in the network dialog, turn on Advanced and edit the address.
Nothing in a saved setup changes, because the list is part of the address.

An RFC 2217 server has no password at all. The network dialog and `vss_cli
bridge` warn when such a server can be reached from another computer and has no
`allow=` list. Listen on `127.0.0.1` when the other program is on this computer.

Studio sets every connection that it accepts to send what it writes at once. So
a short reply is not delayed to wait for more data. An example is a reply to a
poll on a serial bus.

## Clients that do not keep up

A `tcp-listen` or `rfc2217-listen` port keeps what it has to send to each
client separately. While every client is more than 1 MiB behind, the port
slows the device or program that sends to it. The port does the same for one
slow reader.

When one client catches up to within 1 MiB, any client still further behind
is disconnected. A client that takes no data for 30 seconds is also
disconnected. In Studio, the port's log says which address and why.

A client that sends RFC 2217 requests and does not read the replies is
disconnected when the replies that wait for it pass 1 MiB. The other clients and
the device are not slowed. A write counts as done when the port accepts it for
the clients. So what is still waiting is lost when the port closes.

A port takes up to 32 clients at once. The next client is closed as soon as it
connects. The log says so, at most once every 10 seconds.

If the computer cannot accept a connection, the port waits 100 ms before it tries
again. It then waits longer, up to 5 seconds. The port says so in the log. This
happens, for example, when the program uses all the open connections and files
that the system allows it.

## When a connection is lost

A `tcp://` or `rfc2217://` client whose connection drops shows **Retrying** and
keeps its links. Studio waits 1 second and opens the address again. After each
failure it waits twice as long, up to 30 seconds. **Stop** ends the tries.

A serial server that loses its power or its network cable does not close the
connection. Studio asks a quiet server for a sign of life, and treats the
connection as lost about 30 seconds after the server stops answering. On Linux,
Studio also does this for a server that takes no data for 30 seconds.

A `tcp-listen` or `rfc2217-listen` port that is linked to such a client stays
open. Its clients stay connected and new ones can connect. They get no data
until the device is back, and then it continues on the same connection. A
program that must notice the gap needs a time limit of its own for data.

If another program has the address of a server when you open a setup, the rest of
the setup opens. Studio tries the address again in the same steps until it is
free. The log says so.

## A device on another computer

A device program on another computer can be one member of a bus. The window's
**Network endpoint** dialog bridges a real device. It does not make a port to put
on a bus.

Write the port in a setup file, or paste it into **Topology JSON** and press
**Apply**. The port is an `rfc2217` port whose address is `rfc2217-listen://`.
List it as a member of the bus. A complete file is in
[scenarios](../scenarios.md#put-a-device-from-another-computer-on-the-bus). On the
other computer, open the port with a serial-over-network client, for example
pySerial's `rfc2217://host:port`. What to expect:

- **The member is there with or without the other computer.** If nobody is
  connected, what the bus sends to the member is dropped without an error, and
  nothing comes from the member. This is what an unplugged device looks like. The
  port's row in the ports list says "Clients connected: 2", or "No remote
  connected" if nobody is connected.
- **Time is Studio's.** Bytes are stamped once, when they pass through Studio, with
  Studio's clock. The other computer's clock is not used, so a capture shows its
  device on the same time axis as the others.
- **The network is part of the reply window.** A master that waits 200 ms for an
  answer also waits for the network hop. On one computer the hop is under 1 ms.
  Across a network, add its round trip to the device's own time. Use a
  [delay on the link](timing-and-control-lines.md#delay-and-jitter-on-a-link) to
  test it. Studio sets every connection that it accepts to send at once, so a
  short reply is not delayed for more data.

## Keeping it safe

An RFC 2217 server has no password, and nothing that it carries is encrypted. The
[allow list](#who-may-connect) keeps strangers on the same network away. An
address can be forged, and the data crosses the network as it is. Choose the
least open way that does the job:

1. **The same computer.** Listen on `127.0.0.1`. Nothing else can reach it.
2. **An SSH tunnel.** Listen on `127.0.0.1` on the Studio computer. On the other
   computer, forward a port to that listener. Then open `rfc2217://127.0.0.1:7001`
   there:

   ```bash
   ssh -N -L 7001:127.0.0.1:7001 user@studio-computer
   ```

   SSH encrypts and authenticates the traffic. Studio sees only a connection from
   itself.
3. **A VPN.** Listen on the address that the VPN gives the Studio computer. Do not
   listen on `0.0.0.0`. Add `?allow=` with the VPN's range, for example
   `rfc2217-listen://10.8.0.1:7001?allow=10.8.0.0/24`. Only members of the VPN can
   reach the port.
4. **A network you control.** Listen on the interface that the other computers can
   reach. Add `?allow=` with the computers that need to connect. Allow only that
   port through the firewall. Use this only on a network whose other users you
   trust.

Do not listen on `0.0.0.0` on a network that you do not control, and do not make
the port reachable from the Internet. The network dialog and `vss_cli bridge` warn
when a server can be reached from another computer and has no `allow=` list.
