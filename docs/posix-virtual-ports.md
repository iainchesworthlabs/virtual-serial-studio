# Virtual ports on Linux and macOS

A virtual port on Linux and macOS is a pseudo terminal (PTY). The studio owns
the master side and holds the slave open, so the port exists before any program
connects. The slave is `/dev/pts/N` on Linux and `/dev/ttysNNN` on macOS.

## Stable names

`N` changes on every run, so a script cannot name the port. A stable link is a
symbolic link in a private directory that points at the current slave:

```bash
vss_cli vport --name=ttyVSS0,ttyVSS1 --link=ttyVSS0:ttyVSS1
```

```text
/run/user/1000/vss/ttyVSS0 -> /dev/pts/3
/run/user/1000/vss/ttyVSS1 -> /dev/pts/4
linked ttyVSS0:ttyVSS1
```

- `vport` runs until Ctrl-C or SIGTERM and removes its links when it stops.
  `--seconds=N` stops it after N seconds. `vss_cli virtual` also runs until
  you stop it, because the port ends when the process ends.
- `--link=a:b` joins two ports as a null-modem cable does. Bytes that you write
  to one port come out of the other port. Separate several links with commas.
- A name is one path component of letters, digits, `.`, `_` and `-`. It has 64
  characters at most. Another character in a port name becomes `-` in its link.
- Only `vport` makes stable links. The GUI and `vss_cli virtual` show the
  `/dev/pts/N` path.

### Where the links go

Studio uses the first directory that applies, in this order:

- `$VSS_VPORT_DIR`
- `$XDG_RUNTIME_DIR/vss`
- `/run/vss` and `/tmp/vss` on Linux, or `/tmp/vss` on macOS

`--stable-dir=<dir>` names the directory directly.

Studio creates the directory with mode 0700. Studio refuses to use the directory
if it belongs to someone else, is open to the group or to others, or is a link. A
directory that an option or an environment variable names has no fallback.

### If a process dies

A process that is killed cannot remove its links. The next start with the same
name replaces a link whose target is gone or is no longer a character device.
It refuses a link whose target is a device that exists. It also refuses anything
in the directory that is not a link.

The check looks at the target, not at the process that made the link. The
system gives the number of a closed pseudo terminal to the next pseudo terminal
that opens. A link that a killed process left can then point at a terminal that
now belongs to another program (a terminal window, another port). Such a link
counts as held. The name is refused until you remove the link by hand
(`rm <directory>/<name>`). In the meantime, the port list shows the link.

## What programs see

- A program that takes a typed or configured path works. Examples are picocom,
  minicom, screen, socat, Boost.Asio, `serial.Serial(path)` in pyserial and
  `QSerialPort::setPortName`.
- A program that offers a list of detected ports does not list a PTY or a link
  to one. pyserial reads `/proc/tty/drivers`. Qt reads udev (Linux) or IOKit
  (macOS). None of these sources has an entry for a PTY.
- The modem lines (DTR, RTS, CTS, DSR) do not reach a program on a Linux PTY,
  because the kernel's PTY has no modem control. The studio shows its own
  state for them.
- The studio's own port list (`vss_cli devices` and the GUI) does include the links
  in the link directory. It marks them as virtual ports, for as long as each link
  points at a character device. Normally this is until the process behind the
  link ends. For the other case, see "If a process dies".

## What the studio sees

- The studio reads back the baud rate and the framing that a program sets with
  `tcsetattr` through the master. The slave starts raw at 38400 baud, 8N1. The
  studio cannot tell a program that sets exactly that from a program that sets
  nothing. Linux forces 8N1 on the slave, so on Linux the studio reports only the
  baud rate. The last setting stays after the program closes the port, because
  the studio keeps the slave open.
- On Linux the studio can tell whether another program has the slave open. It
  reads the descriptors of the other processes that it is allowed to inspect. On
  macOS it cannot do this yet, and the answer is "unknown".

## Windows

Windows has no stable-link layer. The driver owns the `COMn` names, and
`vss_cli vport` says so and exits with code 2.

## Not planned

- A kernel module such as `tty0tty`, or `dummy_hcd` with `g_serial`, can make a
  port that every program lists. They need root and a matching kernel. They
  cannot be shipped.
- A macOS SerialDriverKit driver. It needs an Apple entitlement and a Mac.
