# What this build cannot do

A control that the engine cannot back is shown disabled, with the tooltip "Not
available in this build". The window never shows such a control as if it works.
At the moment, these cases apply:

- **Undo of everything.** Undo and Redo cover these actions: connect a link,
  remove a link, change an owner and rename a port. On the Advanced diagram, they
  also cover more actions. These are add from the toolbox, duplicate, delete,
  **Link selected**, change link and port settings, and reverse a link. They do not
  cover these actions: add or remove a port with the menus and dialogs or with a
  wizard, and apply JSON. Any of those actions starts a new history, because a
  port that is made again is a different port.
- **Reconnection from the start.** A port that stops shows *Failed* or *Closed*
  and keeps its links. `vss_cli run --reconnect` opens a `tcp://` or
  `rfc2217://` client again automatically. The window turns reconnection on only
  for a client that waits. It makes such a client when you choose **Create anyway
  and keep trying**, or when a saved setup has a server that is not there. Until
  then, a client that drops stays down. To open a real device or a network port
  again, choose **Stop** and then **Start**. These are in the port's menu on the
  diagram, and in the Inspector. The **Recreate ports** banner is for Windows
  driver ports that a restart took away (see *When the ports are taken away*).
- **"In use" for a device.** The window shows this only if the engine can prove
  it. The engine cannot prove it, so a busy device fails when you attach it.
- **Real-device templates.** They need the attach dialog to open from a
  template.
- **"Waiting for a program" and "Program connected" on macOS, and for any
  Windows port that is not from the Studio driver.** Studio can see if a program
  opens a port for a pseudo terminal on Linux or a port of the Studio driver on
  Windows. Studio also logs each time, with the process. Everywhere else a port
  reads **Open** and no more.
- **Settings sent by an RFC 2217 client.** These settings are baud rate, data
  bits, parity, stop bits and flow control. The server accepts and reports them
  but does not apply them to a real device linked to it. DTR, RTS and break from
  the client are passed on as control lines.
- **A program's RTS on a half-duplex bus.** A bus that you make a half-duplex
  line reports two programs that send at once. It also reports an answer inside
  the turn-around time. But it gates by RTS on loopback ports only, and does not
  echo a station's own bytes.
  See [RS-485 is half-duplex, and a bus can be](timing-and-control-lines.md#rs-485-is-half-duplex-and-a-bus-can-be).
- A **half-duplex line** in a build whose engine has none. The choice in
  **Connect ports** is disabled with "Not available in this build". Studio
  refuses a topology file whose bus has `half_duplex`, with "Half-duplex buses
  are not available in this build".
- A **shared bus** in a build whose engine has no bus link. The choice in
  **Connect ports** is disabled. Studio refuses a topology file with a `bus`
  link, with "Bus links are not available in this build". The star (one port
  split to several, with a join to a listener) still works.
- **Ports that another program made.** Studio lists only the ports it made
  itself. A Windows driver port belongs to the program that made it.
- **The local address of a network client.** The Inspector says "Not
  reported", because the engine's client does not report it.
- **Plugin fixtures that play a recording.** A tile such as **Recorded device**
  is disabled, with the reason, until the engine can play a recording as a
  device.

## What does not exist yet

These are not built in this version. Pages and the licence table can name some
of these as things that a licence adds.

- **Parts of the official plugins.** The plugin host, the **Plugins** page and
  `vss_cli plugin run` work. They run any plugin you add. The Pro release
  1.0.0-beta.1 has three official plugins (see [Installing the official
  plugins](plugins.md#installing-the-official-plugins)). Studio does not run some
  parts of them yet:
    - The support bundle window does not ask a plugin for a section. The bundle
      sections of the Diagnostics and Protocol decoding plugins are not used.
    - Studio does not run the Recorded device fixture of the Diagnostics plugin.
    - Studio has no control yet to control or watch another computer through
      the Remote control and monitoring plugin.
    - There are no official plugin files for macOS.
- **A driver signed by Microsoft.** The Windows driver is not production-signed.
  Windows loads it when test signing is on. Windows also loads it after
  `drivers/windows/trust/install-trust.ps1` makes the computer trust the
  certificate that signs the driver. The installer says so when Windows does not
  trust the certificate. The installer carries the
  user-mode driver only, not the kernel-mode one.
- **Encrypted remote use.** A `tcp-listen://`, `udp-listen://` or
  `rfc2217-listen://` port carries its data as it is and has no password. See
  [Keeping it safe](network.md#keeping-it-safe). The control gateway listens on
  a local pipe or socket. It listens on `127.0.0.1` and `::1` only when it is
  started with `--loopback-port`. Nothing in Studio makes a TLS connection for
  your data. The plugin Remote control and monitoring of the Pro release makes a
  TLS 1.3 connection between two computers for the control endpoint. It does not
  cover a network port.
- **Bindings other than Python.** The client for the control endpoint is a
  Python module (`adapters/python`). There is no other client.
- **Response timing rules, and fault injection from a script.** The rules that
  make a port answer after a distribution of delays are in the library only.
  Neither the window nor `vss_cli` loads one. You can inject faults in the
  window, on a mock fixture or a Windows driver port (see [Mock
  fixture](adding-ports.md#mock-fixture-advanced)). Neither `vss_cli` nor the
  control endpoint can inject one. `vss_cli respond` and a delay on a link are
  built.
- **Features that depend on the licence.** An edition does not turn any control
  of Studio on or off. Studio reads and shows the licence. The plugin host asks
  if the licence covers an official plugin before it starts one.
- **Update checks.** The code to check for an update, and to download and check
  one, is there. A build checks only when a key is built in. The key checks the
  update information. No build has a key yet. So **Help → Check for updates...**
  is disabled with "This build cannot check for updates." The check is never
  made, and nothing is sent. See [Updates](updates.md#a-build-with-no-update-key).
- **The agent and the control gateway in a package.** `vss_agent` and `vss_gate`
  are built from source and started manually. No installer or package holds
  them, and Studio does not use the agent.

The reasons and the plan for each are in
[gui-design/docs/08-engine-gaps.md](https://github.com/iainchesworthlabs/virtual-serial-studio/blob/develop/docs/gui-design/docs/08-engine-gaps.md).
