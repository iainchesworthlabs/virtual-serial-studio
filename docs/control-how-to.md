# Controlling Studio from a script

This page shows how to drive the ports of Virtual Serial Studio from the command line or from a Python test script, on
one computer. It covers these topics:

- How to start the control gateway.
- How to make ports.
- How to send bytes and wait for bytes.
- How to watch what happens.
- How to keep a test report.
- How to let another program in with a token.
- How to let an assistant read the ports.

The design, the threat model and the full table of operations are in [remote-control.md](remote-control.md). The agent
that owns the ports is described in [agent.md](agent.md).

## What you get, and what you do not

- **Community edition.** The control gateway on this computer, its tokens, the Python client and the JUnit report need
  no licence.
- **One computer.** The gateway listens on a pipe or socket that only your user account can open. If you ask, it also
  listens on TCP at `127.0.0.1` and `::1`. It cannot listen on any other address. A Pro plugin, Remote control and
  monitoring, carries the same API to one paired computer over TLS ([remote-control.md](remote-control.md)). It is in the
  Pro 1.0.0 release candidate. In Studio, **Tools, Remote computer...** uses it. This page does not cover it.
- **Loopback ports only.** A port that you make through the gateway is an in-process loopback port in the agent.
  Another program cannot open it, and the agent cannot attach a serial device to it yet. Use it to test a script or a
  protocol against bytes that you send yourself. The ports that you make in Studio's window are not the agent's, so
  the gateway does not see them.
- **In the packages from 1.0.0.** Each installer and package holds `vss_agent`, `vss_gate` and the Python client. Nothing
  starts the two programs for you.

## Start the two programs

The agent owns the ports. The gateway serves the control API to your programs. Start both programs and let them run:

```bash
vss_agent &
vss_gate --local-role=control &
```

Without `--local-role=control`, your programs can look but cannot change anything. Then check that the gateway answers:

```bash
vss_cli control ping
vss_cli control status
```

`status` says who you are to the gateway, what you can do, whether the agent runs and which edition is in force.
`vss_gate` reads the licence folders of this computer when it starts and then one time each minute, so the edition line
agrees with `vss_cli licence`. It only reads them, and no command of the gateway needs a licence. An exit code of 3
from any `control` command means that no gateway runs.

To stop the gateway, press Ctrl-C in its terminal or run `vss_cli control stop`. This does not close a port, because
the ports are in the agent.

## What you may do: roles and scopes

Every operation needs a scope. A role is a set of scopes.

| Role | Scopes | Lets a program |
|---|---|---|
| `monitor` | `monitor` | Read ports, links and counters, read the event stream without the bytes, keep a test run |
| `control` | `monitor`, `monitor.data`, `control.ports`, `control.data`, `control.faults`, `record` | Also read the bytes, make, remove and link ports, and send bytes. `control.faults` and `record` allow nothing yet |

Your own programs get the role that you gave `vss_gate` with `--local-role`. A token gets the role or the scopes that
you gave it when you made it. A command that needs a scope that you do not have ends with `(forbidden)`. The table in
[section 9 of remote-control.md](remote-control.md#operations-and-scopes) lists the scope of each operation.

## Make ports, link them and send bytes

```bash
vss_cli control port create a          # prints the id of the new port, such as p_1
vss_cli control port create b          # p_2
vss_cli control link p_1 p_2           # joins them both ways and prints the link's id, such as l_1
vss_cli control send p_1 --hex=68690d0a
```

Ids are `p_<number>` for a port and `l_<number>` for a link. They stay the same for the life of the port or link.
`send` takes the bytes as hex digits, two for each byte and no spaces. It sends 64 KiB at most. `link` with
`--one-way` joins the first port to the second only.

Look at what exists:

```bash
vss_cli control port show p_1
vss_cli control links
vss_cli control link show l_1
```

Remove a port when you finish. The links of the port are also removed:

```bash
vss_cli control port remove p_1
```

When the engine refuses something, the line ends with the name of its error, as in `(engine.not_found)`.

## Wait for bytes

`expect` waits for a pattern to arrive on a port. A test step sends a request and checks that the answer comes in
time. `expect` does this.

```bash
vss_cli control expect p_2 --pattern=4f4b0d0a --timeout=2000 --send-to=p_1 --send=41540d0a4f4b0d0a
```

That command listens on `p_2`. Then it sends `AT\r\nOK\r\n` to `p_1`. It waits up to 2 seconds for `OK\r\n` to arrive
on `p_2`. The gateway starts to listen before it sends, so it cannot miss a fast reply.

- The pattern is 1 to 256 bytes. The timeout is 1 to 60000 ms. If you leave it out, the timeout is 1000 ms.
- When the pattern arrives, the command prints `matched`. It also prints the number of bytes that arrived before the
  pattern. It prints the time in nanoseconds on the steady clock of the computer, and the number of events that were
  lost.
- When the pattern does not arrive, the line ends with `(timeout)` and the exit code is 1.
- `--tx` waits for the bytes that the port sent, not the bytes that it received.
- It needs the scope `monitor.data`. To send, it also needs `control.data`.

## Watch what happens

```bash
vss_cli control watch --count=20           # 20 events, without the bytes
vss_cli control watch --data --seconds=10  # with the bytes, for ten seconds
```

Each line is one event. It has the batch number, time, kind, port id, direction and size. With `--data`, it also has
the bytes in hex. `--ports=p_1,p_2` limits the output to those ports. `--data` needs the scope `monitor.data`.

A line that starts with `#` says how many events were lost before a batch. This happens when a program reads more
slowly than the ports send data.

## Keep a test report

A run collects the checks of a test and gives them back as JUnit XML. A CI system can read this.

```bash
vss_cli control run begin smoke
vss_cli control expect p_2 --pattern=4f4b --send-to=p_1 --send=4f4b --label="the device answers"
vss_cli control run record "front panel" --outcome=skipped --message="nobody looked"
vss_cli control run end
vss_cli control run report --out=smoke.xml
```

While a run is open, the run notes each `expect` that you make, with how it ended. `--label` is the name of the check
in the report. `run record` adds a check that you made yourself, with the outcome `passed`, `failed`, `error` or
`skipped`. `run end` prints the counts.

A user or a token can have one open run at a time. The run stays open across commands. Only the user or token that
opened the run can read its report. The gateway keeps the eight newest runs in memory, with up to 1000 checks each. It
loses them when it stops.

## From Python

The client needs Python 3.9 or later and no other package. Each installer and package holds it as a wheel. Give the
wheel to `pip`:

| Package | Command |
|---|---|
| Linux | `python3 -m pip install /opt/virtual-serial-studio/share/virtual_serial_studio/python/vss_control-*.whl` |
| Windows, in PowerShell | `py -m pip install (Get-Item "$env:ProgramFiles\Virtual Serial Studio\share\virtual_serial_studio\python\*.whl")` |
| macOS, with the image open | `python3 -m pip install "/Volumes/Virtual Serial Studio/share/virtual_serial_studio/python/"*.whl` |

Some systems let `pip` install only in a virtual environment. Make one first with `python3 -m venv`. From the source
tree, use `pip install ./adapters/python`.

```python
from vss_control import Client, ControlError

with Client.connect() as c:
    a = c.create_port("a")
    b = c.create_port("b")
    c.connect_ports(a, b, one_way=True)
    run = c.begin_run("smoke test")
    c.expect_bytes(port=b, pattern=b"OK\r\n", timeout_ms=2000,
                   send_port=a, send=b"AT\r\nOK\r\n", label="the device answers")
    try:
        c.expect_bytes(port=b, pattern=b"never", timeout_ms=200, label="nothing else comes")
    except ControlError as error:
        print(error.code)            # timeout; the connection is still usable
    c.end_run()
    with open("smoke.xml", "w", encoding="utf-8") as report:
        report.write(c.report_junit(run["run"]))
    c.remove_port(a)
    c.remove_port(b)
```

Before the client sends anything, it checks that your own user account serves the pipe or socket. It refuses to
connect when it cannot check. An error from the gateway is a `ControlError` with the code that the gateway gave. It is
an `EngineError` when the code starts with `engine.`.
[The README of the client](https://github.com/iainchesworthlabs/virtual-serial-studio/blob/develop/adapters/python/README.md)
lists the calls.

## Let another program in with a token

By default, only programs that run as you can connect. To the gateway, they are you. A token lets a program connect as
something else, with only the scopes that you choose.

```bash
vss_cli control token create --label=rig --role=monitor --out=rig.token
vss_cli control status --token-file=rig.token
vss_cli control token list
vss_cli control token revoke <id>
```

- The gateway shows a token one time, on the screen or in the `--out` file. It keeps only a public key, which cannot
  be used to connect. Keep the file like a password.
- A token is valid for 30 days unless you give `--days` (1 to 365).
- Never give a token on a command line, because other programs can read it. Commands take `--token-file`.
- `revoke` ends the token and closes its sessions.

## Let an assistant read the ports (MCP)

Assistants and code editors that speak the [Model Context Protocol](https://modelcontextprotocol.io) can use the gateway
through `vss_cli mcp`. The assistant starts the command itself and talks to it on standard input and output. Start
`vss_agent` and `vss_gate` first. Then make a token that can look and read the bytes, and nothing more:

```bash
vss_cli control token create --label=assistant --scope=monitor,monitor.data --out=assistant.token
```

Add the server to the settings of the assistant. Many programs take this form. Give the full path of the token file:

```json
{
  "mcpServers": {
    "serial-ports": {
      "command": "vss_cli",
      "args": ["mcp", "--token-file=/home/me/assistant.token"]
    }
  }
}
```

The assistant gets these tools:

| Tool | What it does | Scope | Needs `--allow-changes` |
|---|---|---|---|
| `list_ports` | Lists the ports, the links and the counters | `monitor` | No |
| `watch_port` | Listens to a port for 30 seconds at most, and gives the bytes that went by | `monitor.data` | No |
| `send_bytes` | Sends bytes, and can listen for the reply | `control.data`, and `monitor.data` to listen | Yes |
| `create_port`, `remove_port` | Makes or removes a loopback port | `control.ports` | Yes |
| `connect_ports`, `disconnect_link` | Links two ports or removes a link | `control.ports` | Yes |

- **Two locks protect the ports.** Without `--allow-changes`, the assistant has no tool that sends or changes anything.
  The gateway also refuses what the token does not allow.
- **What the assistant reads leaves this program.** An assistant can send the bytes of your ports to the service that
  runs its model. Do not let it watch a port that carries secrets.
- **Bytes from a device can hold text that looks like an instruction.** The server tells the assistant to treat them as
  data, but it cannot make the assistant obey. Read what the assistant proposes before you allow a change.
- **It sees only the ports of the agent.** The ports of the Studio window are not among them.
- **One call at a time.** The server answers calls in order. To see the reply to bytes that the assistant sends, it uses
  `listen_port` of `send_bytes`.

Without a token, the assistant has the role that you gave `vss_gate`. The command serves revision 2026-07-28 of the
protocol and the revisions back to 2024-11-05.

## Use TCP on this computer

Some test tools cannot open a named pipe or a Unix socket. For those, the gateway can also listen on TCP, on this
computer only:

```bash
vss_gate --local-role=control --loopback-port=5800 &
vss_cli control token create --label=rig --role=control --transport=loopback --out=rig.token
vss_cli control status --loopback-port=5800 --token-file=rig.token
```

- It is off unless you give `--loopback-port`. It listens at `127.0.0.1` and `::1` and nowhere else.
- The system does not say who is at the other end of a TCP connection, so every TCP connection needs a token. You must
  make the token with `--transport=loopback`. The gateway refuses a token that you made for the pipe or socket over
  TCP. It also refuses a TCP token over the pipe or socket. To make a token that is valid on both, give `--transport`
  twice.
- The token does not cross the connection. The program proves that it has the token. The commands and the bytes of the
  ports cross in clear text, which is the reason that you cannot put this listener on a network.
- If you reach the port through a tunnel, such as `ssh -L`, use the same port number at both ends. The proof is for one
  port only.
- Any other user of the computer can connect to the port. Without a token, they get nothing. The gateway slows down
  repeated wrong tokens.
- You cannot use the token commands, `sessions`, `kick` and `stop` over TCP.

In Python: `Client.connect(loopback_port=5800, token_file="rig.token")`.

## See who is connected

```bash
vss_cli control sessions      # one line for each session
vss_cli control kick 4        # close session number 4
```

The gateway also writes an audit log. The log has every connection, every refusal and every change to a port, with who
made it. It never has the bytes or a token. `vss_gate --audit-dir=<path>` puts the log in a directory that you choose.

## When something does not work

| What you see | What it means |
|---|---|
| Exit code 3 | No gateway runs for your user. Start `vss_gate` |
| `(unavailable)` | The gateway runs and the agent does not. Start `vss_agent` |
| `(forbidden)` | You do not have the scope that the command needs. Start `vss_gate` with `--local-role=control`, or make a token with the role or scope |
| `(unauthenticated)` | The token is wrong, expired, revoked, or was made for the other transport |
| `(not_found)` | No port or link has that id. `vss_cli control links` and `port show` say what exists |
| `(timeout)` from `expect` | The pattern did not arrive in time |
| `(engine.<name>)` | The engine refused. The name is its error, such as `engine.not_found` or `engine.unsupported` |
| `(busy)` | The gateway has as many sessions as it can take. Close one with `kick` |
