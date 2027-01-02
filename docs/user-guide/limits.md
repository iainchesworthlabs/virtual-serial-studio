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
- **A driver port that a restart took away.** Network clients and unplugged
  devices open again by themselves (see [network ports](network.md#when-a-connection-is-lost)).
  A Windows driver port does not. Choose **Recreate ports** in the banner (see
  *When the ports are taken away*).
- **A server that you start by hand while its address is taken.** **Start** gives
  the error and the port stays stopped. Only a setup that opens waits for the
  address.
- **"In use" for a device.** The window shows this only if the engine can prove
  it. The engine cannot prove it, so a busy device fails when you attach it.
- **Real-device templates.** They need the attach dialog to open from a
  template.
- **"Waiting for a program" and "Program connected" on macOS, and for any
  Windows port that is not from the Studio driver.** Studio can see if a program
  opens a port for a pseudo terminal on Linux or a port of the Studio driver on
  Windows. Studio also logs each time, with the process. Everywhere else a port
  reads **Open** and no more.
- **Flow control sent by an RFC 2217 client.** The server accepts and reports it
  but does not apply it to a real device linked to it. The baud rate, data bits,
  parity and stop bits can go to the device (see [network ports](network.md)).
  DTR and RTS can go to the device by the same choice. Break from the client goes
  to the device as a break.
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

## What does not exist yet

These are not built in this version. Pages and the licence table can name some
of these as things that a licence adds.

- **Parts of the official plugins.** The plugin host, the **Plugins** page and
  `vss_cli plugin run` work. They run any plugin you add. The Pro release
  1.0.0-rc.8 has thirteen official plugins (see [Installing the official
  plugins](plugins.md#installing-the-official-plugins)). Some parts of them do
  not work yet:
    - **Tools → Remote computer...** cannot record on the other computer.
    - Some Windows drivers for serial adapters cannot report a break. The log of
      such a port says "this port's driver does not report breaks". The LIN and
      DMX512 decoders find no frames on it. The driver of a CH343 adapter
      (2.1.2025.7) also reports no breaks, but the log does not say so. A
      Prolific PL2303 adapter reports them.
    - There are no official plugin files for macOS.
    - On Linux, the plugins do not start on Ubuntu 24.04 or Debian 13. They need a
      newer C++ library (see [Installing the official
      plugins](plugins.md#installing-the-official-plugins)).
- **A signature that Windows trusts.** The Windows installer, programs and driver
  are test-signed. Windows warns about the installer. It accepts the driver only on
  a PC that trusts the test certificate. The installer says so when it leaves the
  driver out. See [The signature on the Windows
  files](windows.md#the-signature-on-the-windows-files). The installer carries the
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
  Python module, which each package holds. There is no other client.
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
- **The agent and the control gateway in a package.** `vss_agent` and `vss_gate`
  are built from source. No installer or package holds them. Studio uses the
  agent only when you turn that on.
- **Everything in Studio with the ports in the agent.** Plugins, the benchmark
  and debug access do not work while the background agent runs your ports.

The reasons and the plan for each are in
[gui-design/docs/08-engine-gaps.md](https://github.com/iainchesworthlabs/virtual-serial-studio/blob/develop/docs/gui-design/docs/08-engine-gaps.md).
