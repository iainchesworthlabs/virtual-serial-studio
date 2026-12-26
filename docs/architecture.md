# Architecture

This note explains how the pieces fit together. It also explains why some pieces look odd. Each of the threading rules
and the shutdown order was written after a failure.

## Layers

```
apps/vss_cli   apps/vss_gui
        \         /
         vss_studio        scenarios, persistence, advertised paths
        /     |      \
 vss_config  vss_ports  (both depend on) vss_core
```

`vss_core` knows nothing about serial hardware. It defines:

* `vss::transport`, the smallest useful abstraction. It has `async_read_some`, `async_write_some`, `close`, and
  optional control lines.
* `vss::endpoint`, one transport plus a strand, a write queue, counters and a control-line model.
* `vss::hub`, which owns the `io_context`, the endpoint registry, the routing table and the event dispatcher.

`vss_ports` implements transports and the operating-system side of a port:

* `serial_transport`, which carries a real serial port, an RFC 2217 client, a raw TCP or UDP connection and the
  scripted mock device through `boost::virtual_serial::any_serial_port`. The URI scheme chooses which one.
* `listen_transport`, an endpoint that waits for others (`tcp-listen://`, `udp-listen://` and `rfc2217-listen://`).
  The RFC 2217 protocol is in `rfc2217.hpp`.
  On Windows and Linux, TCP connections acknowledge received data at once (`src/platform/prompt_ack_platform.hpp`).
  A serial server that sends a message in parts then does not wait.
* `loopback_transport`, an in-memory device that echoes what it is sent.
* `create_virtual_port`, which makes a pseudo terminal on Linux and macOS and a driver port on Windows
  (`vcom_driver.hpp`).
* `stable_link`, the symbolic links that give a pseudo terminal a fixed name.
* the native control-line calls, serial device enumeration, com0com detection, the permission and firewall checks,
  and the probe of the Windows driver setup.

`vss_config` is pure data. It reads, checks and writes the JSON topology file.

`vss_studio` composes all three into the operations a user actually asked for. It also holds the pieces that act on a
running hub. These are capture and replay, scripted devices and masters (`responder`), reconnection, the
line-format check and the benchmark.

`vss_testkit` is a small library for tests. It depends on `vss_core` and `vss_ports`.

The GUI reaches the studio through a backend interface in `apps/vss_gui/src/backend`. The interface has a fake for
tests.

The dependency direction matters. A completely different kind of byte transport can reuse `vss_core`. No serial code
comes with it.

## Threading

Each endpoint has its own `asio::strand`. Its transport is constructed on the hub's executor. Two rules keep the reads
and writes of the endpoint in order:

1. A transport takes its completion handler as a `std::function` (`transport::io_handler`). This function carries no
   executor. If the endpoint binds the handler to the strand, the binding is lost on the way down. The endpoint's own
   handler posts the completion into the strand (`endpoint::do_read` and the write path). The reads, the writes and the
   close inside `shutdown()` and `reopen()` run there. The control-line calls (`set_line`, `set_peer_inputs`,
   `refresh_lines`), `info()` and `endpoint::close()` call the transport from the caller's thread. The endpoint guards
   its state with mutexes and an atomic generation. The control-line calls of one endpoint run one at a time.
2. A completion is dropped if it belongs to a transport that `reopen()` replaced. The handler carries the endpoint's
   generation. The strand checks it before it acts.

A transport completes its handler on an executor that it chooses. For example, the loopback transport posts to the
executor that it was built with, which is the hub's executor. So a completion can arrive on any hub thread. This is
why rule 1 posts into the strand first.

A transport must tolerate `close()` from another thread while an operation waits to complete. A transport must also
complete every handler that waits exactly once, with `operation_aborted` (`transport.hpp`).

The hub's own event dispatcher runs on one thread of its own. Therefore sinks never run inline with the operation
that published the event, and get one event after another. They also never run on a thread that moves bytes, so a slow
sink delays the events after it and no bytes.

### Thread priority

On Windows the hub's worker threads run above normal priority (`hub_options::prompt_io`, on by default). If a
compiler or a virtual machine keeps every processor busy, the bytes of a link do not wait for a turn. A serial protocol
often allows only some tens of milliseconds for a reply.

The dispatcher thread has normal priority. If 1024 events
wait for it, it gets the priority of the worker threads until none wait. So a flood of data on a busy computer does not
fill the memory with events.

The hub also asks Windows not to slow the process down when its window is hidden
(`timer_period_windows.cpp`). On Linux and macOS the hub asks for nothing.

`traffic_log` holds shared records, so a snapshot copies only pointers while it holds the lock that `publish` needs.
Hold the locks on the path of the bytes only for a short time. The worker threads wait for a thread of normal priority
that holds one.

`tests/bench/relay_bench.cpp` (`vss_relay_bench`) measures the delay of a relayed frame, with and without load.

### The longest delay of a port

`endpoint_stats::worst_delay` is the longest delay of the last minute. It is the larger of two times:

* The time from the read at one port until the bytes go to the system at the port they are for. A delay line and a bus
  hold bytes on purpose, so what they release is not measured.
* The time that work waits for a worker thread (`hub::worst_wait`). The engine cannot see how long bytes were there
  before it read them. So the dispatcher posts an empty task to the worker threads every 50 ms and measures how long it
  takes to start. It does this only while a port reads data.

`delay_window` keeps the longest delay of each five seconds, so the amount of memory is fixed.

### Subscriber lifetime

`unsubscribe` stops future deliveries. It cannot recall a delivery that already runs. A sink must capture state that
outlives the hub. This state is a `shared_ptr`, or a variable declared before the hub in the same scope. If a sink
captures a stack local of the scope that created the subscription, a use-after-free can happen. The system tests
demonstrate the correct shape.

### Shutdown

`hub::stop()` does not close transports from the thread that calls it. It asks every endpoint to shut down on its own
strand and counts the completions. The last completion stops the `io_context`. Two properties follow:

* A `close()` cannot race a completion handler.
* A transport that never completes its final operation cannot hang shutdown.

`hub::join()` only joins the worker threads and the dispatcher thread. It is safe to call `stop()` and `join()` twice. A stopped hub can start
again (`io_context::restart`).

## Routing

The router looks at the routes that start at a source endpoint. It copies each chunk to the write queue of every
target. Routes come from links:

| Link | Routes |
|---|---|
| `connect(a, b)` | a→b and b→a |
| `split(a, [b, c])` | a→b, a→c, b→a, c→a |
| `join([a, b], c)` | a→c and b→c |
| `redirect(a, b)` | a→b |
| `monitor(a, b)` | a→b with modem emulation disabled |
| `bus([a, b, c])` | every ordered pair (a→b, a→c, b→a, b→c, c→a, c→b) |

The hub refuses to add a link that closes a cycle in the graph. A cycle in the routing table is an infinite loop. A
cycle through *hardware* (the two ends of a cable) cannot be detected. It is a user error, and the documentation says
so.

### The owner policy

`interleave` links forward everything. A `merge_policy::owner` link keeps an atomic owner. It arbitrates the routes
that *meet at one endpoint*, and no others. Those are the routes where bytes from several publishers can mix:

| Link | Arbitrated routes | Never arbitrated | The owner is |
|---|---|---|---|
| `join([a, b], c)` | a→c, b→c | (none) | one of the sources |
| `redirect(a, b)` | a→b | (none) | the source, so nothing is ever dropped |
| `split(a, [b, c])` | b→a, c→a | a→b, a→c | one of the targets |
| `connect(a, b)` | b→a | a→b | the target, so nothing is ever dropped |
| `bus(...)` | refused (a bus takes `interleave` only) | | |

On an arbitrated route, a publisher that does not own the link has its bytes counted in `link_stats.dropped`. The
route does not forward them.

On the other routes of the link, the policy does nothing. The single source of a split reaches every target, whoever
owns the link. Its bytes are never counted as dropped. It never becomes the owner. So a split with the owner policy
lets several programs take turns to send to one device. All of them hear its replies.

A link has no owner when it is new, or after `release_owner` is called. While a link has no owner, the first publisher
on an arbitrated route takes it with a compare-exchange.

`set_owner` accepts only an endpoint that publishes on an
arbitrated route (the fourth column). It fails with `invalid_argument` for any other endpoint. It fails with
`unsupported` for a bus.

The hub decides whether a route is arbitrated when it makes the route. It stores the answer in
the route. So the router does not work it out for each chunk.

Before this rule, the hub checked the policy on every route of a link. On a split, this dropped every reply of the
targets once the source owned the link. It also let a target that sent first take the link. This shut the source out of
the link.

### Changing a link in place

Three pairs of calls change a link that exists without making it again. The link keeps its id, options, owner and
counters. The calls do not touch its other routes:

* `hub::add_target(link, endpoint)` and `hub::remove_target(link, endpoint)` add or remove one target of a duplex link
  (`connect` or `split`).
* `hub::add_source(link, endpoint)` and `hub::remove_source(link, endpoint)` add or remove one source of a one-way link
  (`join`, `redirect` or `monitor`).
* `hub::add_member(link, endpoint)` and `hub::remove_member(link, endpoint)` add or remove one member of a bus.

These are the rules for each kind of link:

| Link | `add_target` / `remove_target` | `add_source` / `remove_source` | `add_member` / `remove_member` |
|---|---|---|---|
| `connect`, `split` | adds source→target and target→source, or removes both | `unsupported` | `unsupported` |
| `join`, `redirect`, `monitor` | `unsupported` | adds source→target, or removes it | `unsupported` |
| `bus` | `unsupported` | `unsupported` | adds the `2 * n` routes between the member and the `n` others, or removes them |

Each kind of link varies in one list only, so a call on a link of the wrong kind is refused. A duplex link has one
source by construction (`connect` and `split` make no other). So what varies is its targets.

The saved topology has no shape for one source that feeds several targets one way. (`redirect` and `monitor` are one to
one. `join` is many to one.) So what varies on a one-way link is its sources.

A bus has no sources or targets. A member is both ends of `n - 1` routes. The topology records it as the one bus that
the endpoint is on. The cycle check treats the whole bus as one node. So a bus has its own pair of calls.

A `monitor` takes a source. The saved topology writes a one-way link with several sources as a `join`. It does this
whether or not the link carries modem lines (a tap on a bus is such a join). So a monitor with 2 sources is a valid `join` with
`emulate_modem_lines` false. With one source again, the topology saves it as a `monitor` (or as a `redirect` if it
carries lines).

A `redirect` is a `join` from the second source on. It is a `redirect` again at the first source. The
file format and the JSON schema are unchanged.

These are the refusals. None of them changes anything:

* `not_found` for an unknown link or endpoint.
* `not_found` for a call to remove an endpoint that is not a target, source or member of the link. (The target of a
  one-way link is not one of its sources.)
* `unsupported` for a link of the wrong kind, as the table shows.
* `invalid_argument` for any of these cases:
    * An attempt to add the link's own source as a target (a self-link), or its target as a source.
    * An attempt to remove the last target or the last source. A link has at least one of each, so use `disconnect` on
      the link.
    * An attempt to add a member to a bus of 64 (`max_bus_members`).
    * An attempt to remove a member of a bus of 2. A bus has at least 2 members, so use `disconnect` on the link. To
      remove an *endpoint* from the hub is different. It removes the bus when fewer than 2 members remain.
* `already_exists` for an endpoint that is already a target or source of the link.
* `already_exists` for a member of this bus or of another bus. (An endpoint is on one bus at most.)
* `cycle_detected` when a new route closes a loop through other links or through a bus. For a bus member, the endpoint
  becomes part of the bus node. This closes a loop exactly when a route leaves the endpoint and reaches the bus, or
  leaves the bus and reaches the endpoint. The route can be direct, or it can go through other links or buses. Either
  case delivers the same bytes twice or sends them in a circle. The check is `reaches(endpoint, {bus})` or
  `reaches(bus, {endpoint})` on the table as it is before the change. The graph has no cycle now, so no other cycle
  can pass through the merged node. Two routes that reach the same listen-only tap, one from the endpoint and one from
  the members, are not a path between them. They are not a loop.

The hub makes every check before the first change. It reserves the space for every route, and makes every delay line,
before it stores any route. So a refused or failed call leaves no half of a link behind.

What a change does to traffic and state:

* **Bytes on the way.** `route_data` collects its deliveries under the shared lock, as shared pointers to the target
  endpoints and delay lines. It writes after it releases the lock. The six calls change the table under the exclusive
  lock. So a chunk that the router routes while a call removes an end either reaches that end or does not. The endpoint
  that receives the write is alive, because the delivery holds it. A chunk routed when an end is added sees either all
  of the new routes or none. For a member, the `2 * n` routes are stored, `sources` is extended and `bus_of_` is updated
  under one exclusive lock. So no reader sees a member that can hear but cannot speak, or the reverse. The hub never
  rewrites the entry of a surviving route (its delay line is the same object). The hub routes the chunks of one
  publisher one at a time on its strand. So a surviving end sees them in order and once.
* **Delayed bytes.** The hub closes the delay lines of the removed routes before the call returns, after it releases
  the lock. When the hub closes a line, the line discards what it holds. It refuses a chunk that is still on its way
  in. It waits for a write to the target that is in progress. The line's timer and strand go when the last reference to
  the line is released. Its handlers hold it weakly, so nothing runs on a freed line. An end that is added again gets
  new, empty lines. The old lines cannot overtake the new lines. A new route has the delay and jitter of the link.
* **Counters.** They belong to the link, not to a route. `bytes` and `messages` count deliveries handed to a route when
  they were routed. `dropped` counts bytes that the owner policy refused. All three keep what a removed route added.
  Bytes discarded from a delay line were counted in `bytes` when they went in. The same is true for bytes that the hub
  discards when it removes a delayed link.
* **The owner.** If the hub removes the target (of a duplex link) or the source (of a one-way link) that owns the link,
  it releases the link. The next endpoint to send takes it. A new end owns nothing until a call gives it the link, or
  until it sends first on a link that has no owner. The hub decides whether a route is arbitrated when it makes the
  route. A route is arbitrated if its sender is one of the owner candidates of the link. The owner candidates are the
  targets of a duplex link and the sources of a one-way link. So the hub puts a new end in the list *before* it makes
  the routes of that end. The route of a new source is arbitrated. Its bytes are dropped and counted until it owns the
  link. The reply route of a new target is arbitrated. Its forward route is not. A bus has no owner.
* **Control lines.** On a link with `emulate_modem_lines`, a new target gets the output lines of the source at once,
  through the wiring of the link. The inputs of the source follow the new target from the next line change of that
  target, as on a link that is new. A new *source* changes no input of the target. The target follows it from its next
  line change, as it follows any source of a join. A removed target loses the inputs that the link drove, as when a
  cable is pulled. If another link still drives that endpoint, its inputs show the sender of that link instead. Then the
  hub sets the inputs of the source from the targets that remain, in list order. So they never show a port that is not
  on the link any more. After a removed *source*, the hub sets the inputs of the target from the sources that remain,
  in list order. With several sources, the last of them shows. So the inputs never show a port that is gone. A bus
  carries no lines.
* **The saved topology.** `link_info`, `studio::snapshot()` and the JSON follow the lists. The topology saves a duplex
  link with one target as `duplex`, and with several targets as `split`. It saves a one-way link with several sources
  as `join`, and with one source as `redirect` (`monitor` without modem lines). A bus lists its members in order. The
  file format is unchanged. A snapshot after any sequence of the calls is valid and reads back as the same links.

### Changing the options of a link

`hub::set_link_options(link, options)` changes the delay, jitter, merge policy, `emulate_modem_lines`, wiring and
half-duplex line of a link that exists, in place. The link keeps its id, its sources, its targets and its counters. The
other links are not touched. Before this call, the GUI made the link again with a new id for any of these options.

| Option | What a change does |
|---|---|
| `delay_ms`, `jitter_ms`, `wire_timing` | Every route gets a new delay line. A route gets none when the delay, the jitter and the wire timing are all off. The old lines are closed, so the bytes that they still hold are **discarded**, as when a target is removed. If none of the three changed, the lines are the same objects and keep their bytes. |
| `policy` | Each route's `arbitrated` flag is worked out again. When the policy changes to `owner`, the link has no owner until a publisher on an arbitrated route sends first or `set_owner` names one. When the policy changes from `owner`, the stored owner is cleared. A change from `owner` to `owner` leaves the owner as it is. |
| `emulate_modem_lines` on, or `wiring` while on | The hub pushes the current outputs of every sender along the link through the new wiring, as `set_link_wiring` does. So the inputs of the receivers follow at once. |
| `emulate_modem_lines` off | Each endpoint that the link drove loses the inputs that it drove, as when a cable is pulled, unless another link still drives it. Then it shows the sender of that link, as after `remove_target`. |
| `half_duplex` (a bus only) | The bus gets a new `bus_line` and a new `bus_wire` if a value changes while the option is on. It also gets them when the option is turned on or off. The bus gets no new wire when the option is now off. The hub closes the old wire, so what it still carries is **discarded**. The new line starts free. The hub reads the RTS of each member again. `link_stats::collisions` and `garbled` start again from zero, because they belong to the line. If none of the values changed, the line and the wire are the same objects. |

These are the rules for each kind of link:

| Link | Rule |
|---|---|
| `connect`, `split`, `join`, `redirect` | Every option can change. |
| `monitor` | Every option can change. A `monitor` is a one-way link with `emulate_modem_lines` false. The saved topology tells it from a `redirect` by that flag. So if the lines are turned on, the topology saves it as a `redirect`. If they are turned off again, it saves it as a `monitor`. The file takes a delay and a policy on every link, so no combination is refused for being unsaveable. The options that you read back from the saved file are the ones that you set. The wiring is the one option that the file does not store. `direction` (`both`, `transmit` or `receive`) says which bytes of the monitored port the monitor copies. These are what its program writes, what links write into it, or both. `direction` can change while the monitor carries traffic. Any value but `both` is `unsupported` on a link that is not a monitor. It is also `unsupported` on a monitor whose lines are turned on. |
| `bus` | Delay, jitter and the half-duplex line can change. `emulate_modem_lines` is stored as false whatever value is passed, as on creation. Any policy but `interleave` is `unsupported`. The wiring is ignored, and the bus keeps the wiring that it has. A bus has no lines, so the wiring means nothing. Only `set_link_wiring` refuses it with `unsupported`. That call is made for the wiring alone. |

These are the refusals. None of them changes anything:

* `invalid_argument` for a delay over 1 minute, for a jitter over the delay, or for half-duplex values outside their
  limits (checked first, as on creation).
* `not_found` for an unknown link.
* `unsupported` for a bus and the owner policy.
* `unsupported` for `half_duplex.enabled` on a link that is not a bus.

The hub makes the new delay lines, and the new line and wire of a half-duplex bus, before the first stored change. So a
failed call leaves the link as it was. While the hub closes the old wire, the `retiming` count of the link is above
zero. It is also above zero while the hub closes old delay lines. So no chunk takes the new wire and passes a chunk
that the old wire still delivers.

What a change does to traffic:

* **Which fields are read.** `route_data` reads the `link`, `to`, `delay` and `arbitrated` fields of the route under the
  shared lock. It also reads the `owner`, the counters and the `retiming` count of the link. `route_lines` reads the
  `link` and `to` fields of the route and the `emulate_modem_lines` and `wiring` fields of the link.
  `set_link_options` writes every one of them under the exclusive lock. So no reader sees a link half changed. A reader
  sees the options, the lines and the flags from before, or all of them from after.
* **Bytes on the way.** A chunk routed before the call, on a delayed link, is either delivered or discarded. The hub
  closes the old line after it releases the lock, and a chunk that reaches a closed line is dropped. On an undelayed
  link, the chunk is delivered. A chunk routed after the call returns is delivered, in order, through the new lines.
  The hub routes the chunks of one publisher one at a time on its strand, and it closes the old lines before the call
  returns. So bytes can be lost at a change but are never reordered or repeated.
* **The gate.** When the hub closes a line, it waits for a write in progress. This happens after the hub releases the
  lock. Without a gate, a chunk routed in between takes the new route. It can pass a chunk that an old line still
  writes (a delayed link made undelayed). So when the hub replaces lines, it raises the `retiming` count of the link
  under the exclusive lock. It lowers the count when the old lines are closed. `route_data` skips a link while the count
  is above zero. So a chunk routed in that short time is discarded and counts nothing. A count, and not a flag, lets two
  overlapping calls on one link keep the gate closed until both close their lines.
* **Counters and owner.** The counters belong to the link and go on counting. A discarded chunk was counted in `bytes`
  when it went into its line. The owner is kept unless the policy changes from `owner`.
* **A line change in transit.** A line change in transit when the lines are switched off can still reach its receiver
  just after the call. This is the same as with `remove_target` and `set_link_wiring`. The next change corrects it.

### The hub's clock, the read time and the read stage

The hub has one clock, `hub::now()`. It is the steady clock unless `hub_options::clock` replaces it. The hub reads every
time that it reports, and every time that it acts on, from this clock. These are an event's `when`, a link's delay and
a half-duplex bus. The `stats().last_activity` of an endpoint is from the steady clock, as before.

An endpoint reads the clock once for each chunk that it reads, before the chunk is routed. That **read time** is the
chunk's time for the half-duplex line, for a `bus_fault` event and for the data event's `when`. So the three agree, and
none of them includes the time that routing took.

`endpoint::set_read_stage` puts a `read_stage` on an endpoint. It is called on the endpoint's strand for each chunk the
endpoint reads, and for each chunk the hub writes into it. Each call carries the chunk and its time on the hub's clock.
The read call comes before the chunk is routed and before its event is published. It is the place where response rules
watch a port, and it is a plain member that only the strand uses. An endpoint with no stage pays one test of a null
pointer for each read.

A stage is replaced on the strand too, which is between two chunks and between two writes. The old stage sees
everything before the change, and the new stage sees everything after it. No chunk is lost and none is shown twice. A
stage must not block, because it delays every byte of the port for as long as it blocks.

A delay line reads the hub's clock as well. On the steady clock, it waits for the exact time with a timer. A timer
cannot wait on a clock that a test moves by hand. So a line that holds something looks at the clock every millisecond,
as the wire of a half-duplex bus does.

### Response timing rules

`vss_rules` holds what a rule set is and how it runs. It knows nothing of the hub. It has the model, the reader for the
JSON document, the compiler that checks a set and resolves its names, the matcher and the scheduler. The matcher takes
in bytes, silence, line changes and signals, and gives out the firings that it decided. The format is in
docs/response-timing.md. That document also says what is built.

The tests and the plugin host call `studio::install_rules` and the calls beside it. A plugin that stands in for a
device installs its set through the host. The fuzz targets reach `vss_rules` alone. The window, `vss_cli`, the agent,
the control gateway and the setup file have no way to install a set yet. The owner decided
that a setup file will get a way to install a set (a port names a rule-set file). That is
not built yet, and the release for it is not named.

A set is installed on a port with `studio::install_rules` and removed with `remove_rules`. This build installs a `peer`
set and a `station` one, whose rules match `bytes`, `quiet_us` or a signal. A `station` set stands as the device at a
fixture port. The build refuses each of these with `unsupported`:

* an `inline` role
* a `station` set on a port that is not a fixture
* a `station` set on a fixture that echoes what its links deliver
* a rule on `lines` or `port`
* a `lines` action of a `station` set on a line other than DTR and RTS
* a `lines` action of a `station` set on a port that drives no control line
* an `ask`
* a `line_error` on a port that takes none
* a line that a device does not drive

The problems say where. A port has one set at most. Removing the port removes its set. A studio holds at most 256 sets
and 16 MiB of compiled sets. One more is refused with `queue_full`.

The scheduler is the port's read stage. It matches each chunk on the endpoint's strand, under a short lock, and does no
I/O there. The scheduler queues what a rule does by due time. A timer on the scheduler's own strand carries it out when
the hub's clock reaches that time, never before.

A `station` set takes the other half of the stage. It is shown what the links deliver to the fixture, and not what the
fixture reads for itself. Its reply is spoken by the fixture, as `studio::inject_data` speaks it, and its line error is
raised on the fixture. Its `lines` action drives the fixture's own DTR and RTS with `endpoint::set_line`. The hub carries
those two across the fixture's links, so the program on the port at the other end sees DSR, DCD and CTS move. So such a
set answers as the device, and it never answers the device.

At most 1024 actions wait at a port. The scheduler counts more actions as `overrun` and does not do them.
`remove_rules` returns only when the set does nothing more. By then, an action in progress is finished. The set
discards and counts what waited. Nothing starts after.

A set has a budget of firings. The default is 20 000 a second. The budget refills at that rate from the times that the
scheduler is given. It never holds more than 1 second's worth. The timeline does not use it.

The firing that finds the budget spent suspends the set. That firing is not scheduled. The set discards and counts what
waited, and it matches nothing until `resume_rules`. The traffic is not touched. `suspend_rules` does the same when
asked.

A set that is resumed has a full budget and no memory of the stream. So a frame that was in progress is not matched, and
silence is counted from the next byte. The set keeps its states, slots and counts. `rule_stats` says whether a set is
suspended and why.

`raise_signal` fires the first rule that matches a signal that the set declares, with up to 256 bytes. The actions of
the rule use these bytes as they use the bytes of a match. It takes the time of the event that the signal answers. This
time must be on the hub's clock, not in the future and not more than 1 minute old. A signal uses the budget like any
firing.

`replace_rules` puts a new set in the place of the one that a port has. The hub checks the new set first. A set that is
refused changes nothing.

The new scheduler takes over under the lock of the old one. From that instant, the old
scheduler matches nothing and hands every chunk that it is shown to the new one. So it does not matter which of the two
the endpoint shows a chunk to before its stage is changed at its next turn. No chunk is missed and none is matched
twice.

The bytes that the old set saw and did not match count as the start of a pattern for the new set. So the new rules
match a frame that straddles the change once. Nothing fires for a pattern that is already complete inside those bytes.
Offsets continue, and silence is counted from the last byte that the old set saw.

The old set still carries out what its rules scheduled, unless the call says to discard it. The old set discards what is
left of its timeline in either case. The state, the slots and the counts of the rules carry over by name when the call
asks. The new set has a new generation and a full budget. It is not suspended, even if the old set was.

The hub closes a set that was
replaced when the set of its port is removed. It can also close it at a later replace, once it has nothing left to do.

### Link delay

`connect`, `split`, `join`, `redirect` and `bus` take `link_options` with `delay_ms` and `jitter_ms`. These options
rehearse a slow wire or a network hop. Each route of such a link has its own `delay_line`. This is a first-in,
first-out queue with one timer on a strand of its own.

The delay of each chunk is drawn uniformly within the jitter on
either side of `delay_ms`. The hub writes the chunk to the target when its delay ends. Due times never go backwards, so
jitter cannot reorder the bytes of a route.

The delay is at most 1 minute (`max_link_delay_ms`), and the jitter is at most the delay. Otherwise the call fails with
`invalid_argument`. `monitor` takes no options and has no delay. If the hub removes a route, the route drops whatever
its line still holds. A change of the delay of the link does the same (see *Changing the options of a link*).

A chunk is never written before its delay ends. How long after depends on the timers of the system. Windows looks at
its timers once in 15.6 ms unless a process asks for more. This made a `delay_ms` of 1 take about 15 ms. A hub
therefore asks for a 1 ms timer period from `start()` to `join()` (`hub_options::fine_timers`, on by default).

A delay is then late by about 1 ms or less. Linux and macOS need no request. Windows 11 can ignore the request for a
program whose windows are all minimised or covered. So a delay in Studio's own window can go back to the 15.6 ms tick
while the window cannot be seen. The agent has no window, so this does not affect it.

### Data passes through a port

A chunk that a link writes into an endpoint is carried on along that endpoint's other links, as if the endpoint read it.
For example, `client <-> p4` and `p4 <-> server` are links, and `p4` is on a bus. The bytes of the client reach the
server and the other members of the bus. The bytes of the server reach the client and the bus.

* **One delivery for each endpoint.** The hub passes a set of visited endpoints along with the chunk. The set holds the
  endpoint that the chunk was read from. It also holds every endpoint that the hub wrote the chunk to, including every
  member of a bus that it crossed. A route into an endpoint in the set is not taken. A chunk is therefore written to an endpoint once,
  never goes back to where it came from, and cannot go round a loop. The cycle rules refuse a loop of links when it is
  made. So the set is what keeps the two-way links and the buses, which are loops of 2 routes, from sending a chunk
  back. The set also holds the links that the chunk crossed. A chunk does not leave over a link that it arrived by. So
  the listeners of a split still do not hear each other.
* **Directions are kept.** A route is taken only in its own direction. So a one-way link (`redirect`, `monitor`, a
  split's targets) passes data on from its target, but never against it. An owner link still forwards only for its
  owner. A half-duplex bus still judges the chunk as sent by the member that it came through.
* **A monitor can pick a direction.** A monitor's `direction` is one of three values. `both` is the default. `transmit`
  copies only what the port's program writes. `receive` copies only what links write into the port. In the saved file,
  it is `"direction"` on a link with `"mode": "monitor"`. The file leaves it out when it is `both`, so older files mean
  `both`.
* **Each hop is counted once.** Every link that the chunk crosses counts its bytes and messages. A monitor on a port
  copies what that port reads and what is written into it. The endpoints count their own bytes. If an endpoint refuses
  a write because its queue is full, the endpoint counts it in its `dropped`, as before.
* **Delays add up.** A link with a delay holds the chunk for its delay and then carries it on. So the second link's
  delay starts when the first link delivers the chunk.
* **No cost without a second link.** The hub makes the set only when an endpoint that the chunk reaches has routes of
  its own. So a plain two-way link or a split does what it did before, with no extra allocation.

### The write queue

Each endpoint has one write queue for its transport. A write waits in it until the transport takes all of it. A break
waits in its place between the bytes before it and after it.

The queue is bounded by bytes. `endpoint_options::max_write_queue_bytes` sets the bound, 8 MiB by default. Each queued
break counts as `break_queue_cost` (64) bytes. So a stream of breaks behind a write that never ends
is bounded too. This matters when the far side stops taking bytes. Examples are a serial device with flow control held
off, a TCP peer that does not read, and a driver port that no program reads.

* **A full queue drops the newest.** The write or break that does not fit is refused. The endpoint adds its bytes to
  `dropped`. A break that ends counts as one. The handler of the write gets `queue_full`. The log says so once each
  time the queue fills, and not once for each refused write. The bytes already queued stay in order. When the transport
  takes them again, the queue drains and later writes go through. Nothing is dropped without a trace. The count shows
  in the Dropped column of the port and in the status bar. `write_queue` of the debug snapshot shows
  the queue.
* **A transport with nothing attached drops at once.** A transport can say that nothing is there to take what is
  written (`transport::discards_writes`). The endpoint then drops the data writes at the head of the queue and counts
  them in `dropped`. It calls their handlers with `not_open` and says so once in the log. A port with its receiver off
  loses the bytes in the same way.
* **A Windows driver port says this while no program has it open.** The driver keeps up to 64 KB for a port that nobody
  has open. After that it holds every later write. Without this rule, the queue of an idle port grew with the traffic
  of the bus for as long as the port stayed idle. A break is still written, because the driver drops it when no
  program has the port open. When a program opens the port, the transport stops saying it and writes go to the driver.

### The shared bus

A bus is the one link that is a broadcast domain, and not a set of directions. `hub::bus(members)` puts 2 to 64
endpoints on one multi-drop wire, as an RS-485 pair does. A chunk read from any member is copied to every other member
and never back to the member that it came from.

The routes are the `n * (n - 1)` ordered pairs, so routing needs nothing new. The limit of 64 stops a saved file from
asking for millions of routes. The hub stores the link with `link_mode::bus`, its members in `sources` and no
`targets`. A plain cycle check refuses routes that run both ways between every pair. The rules below keep the check
sound for a bus.

* **A bus is one node of the cycle graph.** The check treats all members as a single node. The routes between members
  are not loops. A path that leaves the bus and comes back to it is a loop. For example, take a bus of `a`, `b` and
  `c`. `redirect(a, x)` is allowed, and `redirect(x, b)` is then refused, however long the way round. The hub refuses to
  create a bus (`cycle_detected`) when an existing route already runs from one member to another. The route can be direct
  or go through other ports. The hub refuses this because the bytes arrive twice. A route between two members of the same bus is refused for the same reason.
* **An endpoint is on at most one bus** (`already_exists`). Two buses that share a member are really one bus, so the hub
  does not pretend otherwise. A member can still be in a split, a join or a redirect. Those links see it as the one
  endpoint that it is. The cycle rule above covers the combination.
* **A listen-only tap is not a member.** Nothing was added for it. A `join` from every member to the tap (or a
  `monitor` from one member) copies the bytes of each member to it. The tap sends nothing back, because a join is one
  way and the tap is not on the bus. A member that "must not transmit" is a program that does not write. The hub cannot
  enforce this, and a tap does not need it.
* **No modem lines.** A multi-drop wire pair carries none. With several members, "the peer's inputs" has no meaning. So
  `emulate_modem_lines` is stored as `false` whatever the caller passes, and the wiring cannot be edited
  (`unsupported`). A program that toggles RTS to switch an RS-485 transceiver still works. The line goes nowhere.
* **Only `interleave`.** `merge_policy::owner` names one publisher per link. On a bus, this silences the replies that a
  polled protocol needs, so the hub refuses it (`unsupported`). The hub also refuses `set_owner`. Bytes from different
  members are mixed in the order that the hub sees them. Nothing arbitrates a collision unless the bus is a half-duplex
  line (below). Chunks from one member keep their order.
* **Counting.** The link counts each delivery, as a split does. So a chunk of `n` bytes from one member of a bus of 5
  adds `4n` bytes and 4 messages to the link. The traffic ring shows it once as received on the sender and once as sent
  on each receiver.
* **Removal and membership.** If the hub removes the link, its members are free. If the hub removes an endpoint from the
  hub, it takes the endpoint out of the bus and leaves the others on it. The bus goes when fewer than 2 members remain.
  `add_member` and `remove_member` change the membership of a bus that stays (see *Changing a link in place*).
  `remove_member` refuses to go below 2 members, because `disconnect` does that.

Any endpoint kind can be a member:

* a driver port
* a pseudo terminal
* a loopback port
* a real serial port
* a TCP, UDP or RFC 2217 port

So a port on another computer can sit on the same bus.

### Wire timing

`link_options::wire_timing` makes a link carry its traffic at the speed of a serial wire. It does not carry traffic as
fast as the program wrote it. The option is off by default. It is `unsupported` on a bus, which has a wire of its own.
The plan and the reasons are in [`wire-timing-plan.md`](wire-timing-plan.md). This section says what is built.

**Wire time.** `wire_time(bit_rate, framing, bytes)` in `vss/core/wire_time.hpp` is
`bytes * bits_per_character / bit_rate`. A character is a start bit, 5 to 8 data bits, an optional parity bit and 1,
1.5 or 2 stop bits. The function counts in half bits so that 1.5 stop bits stay whole.

 8N1 is 20 half bits, 8E1 and 8N2
are 22, and 5N1.5 is 15. `bus_line::wire_time` is this function, with 8N1 as the default framing. So a bus that knows
no framing gives the numbers that it always gave.

**Pacing.** `wire_pacer` (`vss/core/wire_pacer.hpp`) is the model, with no clock. Every call is given the release time of
the item before the pacer changes it. One pacer belongs to the delay line of each route. The pacer releases an item
at this time:

    release = max(source_time + delay + jitter, previous_release + previous_wire_time)

A long chunk delays the next item for as long as it takes on the wire. A break delays it for its own length. If the
length of a break was not measured, the break delays it for one character at the sender's rate. A `begin` holds
nothing. The `end` or `complete` holds.

Items keep their order, so the line is still a queue. A route with the option
off has no pacer and pays nothing. A link with the option on but no delay still gets a delay line, with a delay of
zero.

**Runs.** A chunk whose wire time is within the accuracy of the timer is one release. A longer chunk is split at
character boundaries into runs. A run is at most the larger of the accuracy and one character. The hub releases each
run when its first character starts on the wire. So a 513-slot DMX512 frame (8N2 at 250000 bit/s, 22.5 ms) is 47
releases at 500 us accuracy, and not 513.

Each run is copied once into the queue. A chunk that is one run is moved.

**The rate.** The rate is the rate of the sender. The hub takes it from the first of these that it knows, in this order:

1. The format that the program set on the port of the sender (`peer_format`, a driver port).
2. The setting of the sender, when it is a real line (`physical` and `rfc2217`). A virtual port's setting is a
   default and not a choice for the wire. So it does not count.
3. `wire_timing.bit_rate` and `framing` of the link. The framing is 8N1 when it is not given.

When none is known, the link is not paced for that item. A `log_message` event says "no rate for this link" once for
the route. The rate of the far port is never used. A rate difference between the ends stays a warning, as before.

**The file.** A link with the option on is saved with the object `wire_timing`. Inside it, `bit_rate` and `framing`
(`8N1`, `7E2`, `5N1.5`) are saved only when given. A link with the option off is saved without the member. So every
file from before reads as off, and the schema version is still 1. `to_json` of a setup that never used the option is byte
for byte what it was.

A Studio from before the option refuses a file that has it ("is not a member of a setup"). It refuses any member that it
does not know in the same way. It does not read the link as unpaced.

**Changing it.** It is one of the options that `set_link_options` changes in place. A change of `wire_timing` makes
every route a new delay line and closes the old lines. So what they still hold is discarded, as for a changed delay.

**Counters.** `link_stats` has `paced_releases` (items released through the pacer), `late_releases` (more than 250 us
after the time that the pacer gave), `max_late_us` and `spin_refused` (see below). The routes of the link share them.
`hub::find_link` shows them. They are zero for a link that is not paced. A release is late against the time that the
wire gave it, not against when the program wrote.

#### A device that follows its program

`serial_settings::follow_program` lets a real serial port run at the format that the port on the other side reports
(`transport::peer_format`). An RFC 2217 listener reports what its last client set. The option is off by default.

**Who decides.** One port decides, or none. `hub::sole_writer` finds the ports whose bytes can reach the device now. A
route that the owner policy blocks does not count. With exactly one such port, the device gets its format. With more,
the device keeps what it has, and a `log_message` event says so.

**When.** The hub works this out again when a format, a link or an owner changes (`hub::settle_formats`). It also does so
when the device opens again. The change runs on the strand of the device, before the bytes that follow it. A port that
takes a link with its first bytes sets the speed before those bytes.

**What the device reports.** Its own `peer_format` is then the format that it runs at. So the format check, the wire
timing and the window use the real speed. `endpoint_info::serial` stays what the port opens with. The setup file has the
member `follow_program` only when the option is on.

**DTR and RTS.** The same option passes on the DTR and RTS of the program (`transport::program_lines`). The Windows
driver reports them while a program has the port open. An RFC 2217 listener reports the ones that its last client
commanded, until the last client leaves. A pseudo terminal reports none. `hub::settle_lines` gives them to the device
under the same rule of one port, over a link that has `emulate_modem_lines` on.

* With no program, both are high, as when the device opens.
* `endpoint::follow_lines` moves one line at a time. RTS alone holds an ESP32 in reset. So the two lines pass through
  that state only when the program asks for it.
* A tool ends that reset with DTR high and then RTS low. Over RFC 2217, 50 to 100 ms can pass between the two, and the
  board then starts its own program. So a device in reset gets DTR when RTS moves, when bytes are written to it, or
  after 250 ms.
* A tool that connects can turn DTR off first and RTS off after it. In between, the board is in reset. So the first
  move of a new program waits in the same way.
* The ports linked to the device see its DTR and RTS as high (`endpoint::lines_for_peers`). So the program does not read
  its own lines back as DSR and CTS.

#### Timer accuracy, spinning and what each platform gives

A normal timer is no better than about 1 ms (15 ms on Windows without the 1 ms timer period). 3.5 characters at 115200
baud is 330 us. So a paced line does three things:

1. **The timer.** On Windows, a paced route waits on a high resolution waitable timer through asio's `object_handle`.
   The timer is `CreateWaitableTimerExW` with `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`. It needs Windows 10 version 1803
   or later. Its accuracy is about 0.5 ms. If the system refuses to make one, the route keeps asio's steady timer. This
   timer is as good as the multimedia timer period that the hub asks for (`hub_options::fine_timers`), about 1 ms.
   Linux and macOS use the steady timer, which is already within about 0.2 ms (`platform::timer_accuracy`). The
   platform code is `src/platform/<windows|posix>/precise_timer_*.cpp`. CMake picks the file.
2. **The spin.** The timer is set for the release time minus the accuracy of the timer. When it fires early, the line
   spins on the clock for the rest of the time. It never spins for more than 1 ms for one release. All paced routes of
   a hub share one allowance of 100 ms of spin each second. This is one tenth of a core (`spin_budget`). A release that
   wants to spin when the allowance is used up is refused. The hub counts it in `spin_refused` and makes it from the
   timer at its own time. So it is late by the accuracy of the timer. The hub counts it in `late_releases` if that is
   over 250 us. The line never claims a time that it did not keep. A route on a hub clock that a test moves does not
   spin. It polls every millisecond, as every delay line does.
3. **The count.** The hub compares every release with its time. So the cost of the platform is a number on the link, not
   a belief.

The measured lateness on this repository's Windows 11 machine is in [`wire-timing-lateness.md`](wire-timing-lateness.md).
The lateness of Linux and macOS is not measured. `tests/bench` has the run that does it.

### The half-duplex line

A bus made as above lets every member hear the others, as on a 2-wire RS-485 pair. It has none of the discipline of such
a pair. `link_options::half_duplex` adds the discipline. It is off by default, and `unsupported` on any link but a bus.

With the option, one member sends at a time. The bus reports it when 2 members send at the same time. A bus without the
option takes none of the paths below. Its routing, its counters, its events and its saved file are what they were.

**What "the line is busy" means.** The bus has a line rate, `bit_rate`, in bits per second (50 to 12,000,000). A chunk of
`n` bytes that the hub reads from a member at time `t` occupies the wire from `t` until `t + n * bits / bit_rate`. Here
`bits` is what one character of the sender takes (see *Wire timing*). It is 10 for 8N1, 11 for 8E1 or 8N2, and 10.5 for
8N1.5.

The framing is the one that the program set on the port of the sender, when the transport can tell (`peer_format`). It
is 8N1 when the transport cannot tell. A second chunk from the same member waits for the first, as bytes leave a UART one after another.
The other members hear a chunk when its last byte leaves the wire, and not when the hub read it.

That last rule is not a choice. A port that Studio makes hands over a whole frame in an instant. A device answers within
microseconds of hearing it. Suppose the hub delivers the poll at once, while the model still holds the wire for its 8
milliseconds. Then the hub reports every fast answer as a collision that no real line has. The hub holds the bytes for
their time on the wire, and this keeps the report true.

These alternatives were considered and rejected:

* *A fixed hold for each chunk* has no meaning that a user can check against their equipment. A chunk is not a frame,
  so the hold changes with the way a program splits its writes.
* *Busy while the RTS of a member is high* works only for members with an RTS that the hub can follow. Most members have
  none (see below).
* *No duration, overlap by arrival order* cannot tell an answer that came after the poll from one that came during it.

**What overlap does.** A chunk whose time on the wire meets the time on the wire of another member's chunk collides with
it (`bus_fault::overlap`). The hub always counts it (`link_stats::collisions`) and always publishes it. The receivers
get what `on_collision` says:

* `report` delivers the bytes as they were sent.
* `garble` delivers every byte of each chunk that collided inverted (`~byte`). The hub counts these bytes in
  `link_stats::garbled` once for each receiving member, as it counts `bytes`.

The inversion is deterministic and changes every byte. A capture shows what the bytes were. Both chunks are spoilt, the
one that was on the wire and the one that ran into it. A chunk is held until its end, so the first chunk is still held
when the second arrives. The hub spoils the whole chunk, not the part that overlapped, because Studio does not know where a
frame ends. A collision drops nothing.

**Turn-around.** `turnaround_ms` is how long the line stays taken after the last byte of a member, while its transmitter
lets go. A chunk from *another* member that starts inside it comes too soon (`bus_fault::too_soon`). The hub counts and
publishes it like an overlap. With `garble`, it alone is delivered inverted, because the bytes before it already left
the wire whole. The turn-around delays nothing.

`delay_ms` and `jitter_ms` are still the only delay. The hub applies them to each route after the chunk leaves the wire,
so a member hears a chunk `10n / bit_rate + delay_ms` after it was sent. One thing holds the bytes for the time of a slow
wire (the link delay). One holds them for the time of the bits (the line rate). The turn-around only judges.

**RTS.** With `rts_gating`, a member sends only while its RTS is high. It holds the line for as long as its RTS is high.
Bytes that it sends with RTS low never reach the wire (`bus_fault::transmitter_off`). The hub counts them in `dropped`
and publishes them. A chunk from another member while it holds RTS high collides with it (`bus_fault::line_held`).

This is true to a real line only when the hub knows the RTS at the moment that it reads the bytes. So it applies to a
member only when its transport says so (`transport::reports_peer_rts`). The hub takes a member whose transport does not
say so to switch its transmitter by itself, as an adapter with automatic direction control does. Such a member always
sends and never holds the line. That is every port that a program opens today:

| Member | The hub's RTS for it | Gated |
|---|---|---|
| Loopback port | Set through Studio (`endpoint::set_line`), in sync with the bytes | Yes |
| Windows driver port | The program's, but read only when asked. The hub does not see a change in sync with the bytes. | No |
| Pseudo terminal | None. A pty has no modem lines. The model holds RTS high. | No |
| Real serial port | Studio's own output to the device, not the device's transmitter | No |
| `rfc2217-listen://` | The client's. A change that arrives with bytes is seen after them. Several changes together are seen as one. | No |
| TCP, UDP, RFC 2217 client, mock | None | No |

A program that raises RTS, writes and drops RTS does all three within microseconds on a virtual port. A hub that samples
RTS beside the bytes sees it low for most well-behaved programs, and so mutes them. This is the opposite of the truth.
To gate a driver port, the driver must hand the hub the RTS in sync with the bytes. Until it does, the member is not
gated.

For the same reason, the model does not include a drop of RTS before the last byte leaves the wire. On real
hardware, this cuts a frame short.

**Too far ahead.** A program can write faster than the line for ever. A chunk that cannot start within 1 minute of when
the hub read it (`max_bus_backlog_ms`) is dropped. The hub counts it in `dropped` and publishes it
(`bus_fault::overrun`).

**Where the state is.** Each half-duplex bus has a `bus_line` and a `bus_wire`. The `bus_line` is the model. It records
who holds the wire until when, and the RTS of each member. The `bus_wire` holds the chunks on the wire, with one timer on
a strand of its own.

`route_data` asks the line for a verdict once for each chunk, under the hub's shared lock and the
line's own mutex. This mutex guards a few comparisons and is held for nothing else. No write, no event and no other lock
is taken under it.

The hub mutex is released before the chunk is pushed to the wire. The wire writes to the members from its own strand,
outside its mutex. A link that is not a half-duplex bus pays one test of a null pointer for each route. The line is per
bus, so two buses, or a bus and any other link, never wait for each other. The bus has one wire for the whole bus, and not a queue
for each route. This makes every member hear the chunks in the order that they left the wire.

**Time.** `bus_line` has no clock. Every call is given the time, so a test of the model uses times that the test writes.
The hub reads the time from `hub_options::clock` (the steady clock when empty), so a test of the hub moves the time by
hand. A timer cannot wait for such a clock, so a wire on one looks at it every millisecond while it holds something. A
wire on the steady clock waits for the exact time.

What still depends on the wall clock is when a chunk is delivered. The hub never delivers a chunk before its time on the
wire is over. How late the delivery is after that depends on how busy the machine is.

**Reporting.** A chunk that was not a clean transmission publishes one `event_kind::bus_fault` for its sender, with
`fault`, the `link` and a sentence in `message`. The event goes through the dispatcher thread like every other event.
The hub posts it after it releases the hub lock. `link_stats` gains `collisions` and `garbled`.

**Removal.** A member that is removed stops holding the line at once. What it still had on the wire is discarded with
its routes (as a link's delay line is). What the others had on the wire is no longer delivered to it. `remove_member`
does the same for a member that stays in the hub.

**Joining.** `add_member` puts an endpoint on a half-duplex bus under the exclusive lock. In one step, the line is told
its RTS and its routes are added. The endpoint hears the chunks routed after that. So a chunk already on the wire when
it joined does not reach it, and it never hears part of one.

**The saved file.** A half-duplex bus that comes back as a plain bus after save and open silently changes what a test
rig does. So the option is saved. It is one optional object, `half_duplex`, on a bus link. The file leaves it out when
the option is off.

**The wiring in the file.** A link whose wiring is not the null-modem cable is saved with the object `wiring`. Its
lists `dtr` and `rts` name the inputs that each output drives. A list that is left out drives nothing.

**What only the window shows.** The object `window` holds the places of the tiles (`diagram`) and the choices of each
job in Simple mode (`jobs`). Each entry names a port. The studio keeps them with the ports and uses none of them.
`studio::set_window_notes` changes them. The file leaves the object out when there is nothing in it.

## Control lines

`control_lines` is a bit set split into outputs (DTR, RTS, BREAK) and inputs (CTS, DSR, DCD, RI). When an endpoint's
outputs change, the hub computes the peer's inputs from the `modem_wiring` of the link. It pushes them to every linked
endpoint.

The default wiring is a straight-through null-modem cable. DTR drives DSR and DCD, and RTS drives CTS. A link can be
rewired. A link made with `emulate_modem_lines` off (a `monitor`, a bus) carries no lines at all.

```cpp
control_lines peer = link.options.wiring.apply(local);
target->set_peer_inputs(peer);   // replaces the whole input set
```

The hub replaces the inputs and does not merge them, so the result does not depend on which line moved last. Transports
that can drive the device apply the change. The other transports keep the model and report it through events.

## Breaks

A serial break is not a control line. It is an item of the stream, a `line_break`. The `line_break` has a `break_phase`
(`begin`, `end` or `complete`), a start time, a length and `measured`. `measured` says whether the length was measured.
If it was not, the length is one character time, and a real device's break is at least that long.

`hub::route_chunk` takes a `stream_item`, which is bytes or a break. So one path applies the loop checks, the monitor
direction, the owner policy, the delay line, the bus wire and the counters to both. A break never overtakes the bytes
before it.

* **Into the engine.** A transport reports a break with `transport::set_break_sink`. It reports it in the same task as
  the read completion that carries the bytes before the break, and before it calls that completion. The endpoint holds
  the break until the completion arrives, then takes the bytes and after them the break, in one task of its strand. So
  the bytes of the next read cannot get in between, whichever thread runs it. A report made after the completion can
  race with that next read. `endpoint::receive_break` takes a break from a test or a tool, with no read to wait for.
  The endpoint counts the break (`breaks_rx`). It does not count a `begin`, so it counts a break once. The endpoint
  routes the break and publishes an `rx` `line_break` event.
* **Out of the engine.** A break written to an endpoint is queued with the bytes (`endpoint::write_break`). It is shown
  to the transport in its turn with `transport::async_write_break`. A transport that cannot show one
  (`can_deliver_break()` false, the default) is not asked. The endpoint logs "break not delivered" once for the port and
  counts it in `dropped`. The loopback transport and the scripted fixture take a break and say nothing. A real serial
  port holds its line low. A `begin` sets the break, and an `end` clears it. A `complete` item holds it for its
  length. The length is as accurate as the system timer (about 1 ms on Windows). An RFC 2217 listener tells a client
  that asked for it (SET-LINESTATE-MASK with bit 0x10). It sends one NOTIFY-LINESTATE when a break ends, after the
  bytes sent before it. The notice has no length, because RFC 2217 has no field for one. The Windows driver and a
  POSIX pseudo terminal do not deliver one yet.
* **From a real device.** The serial library reports a break from a device or an RFC 2217 server as the read fault
  `break_detected`. The endpoint still counts the fault. It also makes one `complete` break, in order with the bytes it
  read before. The length is one character time of the port's format, and it is not measured. The library does not
  report a break from the serial ports of the operating system, so `serial_transport` finds those itself. It asks the
  device to mark them in the data (`native::mark_breaks`): `PARMRK` on Linux and macOS, and
  `IOCTL_SERIAL_LSRMST_INSERT` on Windows. `break_mark_decoder` takes the marks out, drops the zero byte that arrives
  with a break, and completes a read with `break_detected` where each break was. A Windows driver that refuses the
  request makes no break, and the port's log says so.
* **Links.** A delay line holds a break for the link's delay with the bytes. A link counts breaks in
  `link_stats::breaks`, once for each port that receives one. Breaks add nothing to `bytes` or `messages`. A `monitor`
  copies a break by its `direction`, with modem lines on or off.
* **Half-duplex bus.** A break is a transmission of its length. It holds the line while it lasts (one character at the
  bus rate when it was not measured). Another member's chunk inside it is an `overlap`. Members hear it when it leaves
  the wire. A bus acts on a break when it ends, so the bus does not carry the `begin` of a break that is in progress.
* **RFC 2217.** A client's SET-CONTROL 5 and 6 are a `begin` and an `end`, in order with its bytes. The time between the
  2 commands is the length. It includes the delay of the network. A client that goes with its break on ends it.

## The ninth data bit

A program sends a ninth data bit as mark or space parity. A chunk has that bit beside its bytes, as one `ninth_bit` for
the whole chunk. `transport::read_ninth_bit` gives it and `transport::async_write_ninth` shows it. A transport that
cannot show it (`carries_ninth_bit()` false, the default) gets the bytes alone. See [9-bit serial](nine-bit-serial.md).

## Why loopback devices echo

A loopback transport is a loopback *plug*. What you write comes back on the receive side. That makes it a useful demo
device and a good test double. It also means that two loopback devices wired duplex send each other's data back and
forth. This is a property of the device, not a routing bug. Use a one-way link (`redirect` or `monitor`) when the point
is observation, and not full duplex.

The hub turns the echo off (`transport::set_echo`) in three cases:

* a monitor copies to the port
* the port is on a bus
* the bytes of the port can get to a bus over other links

An echo on a bus delivers every message twice. A real device on the bus also sends it out on its wire again.
The echo comes back when the links that caused this are gone.

## Events and capture

`endpoint::on_read` routes data on the I/O thread and then publishes an event. The router does not wait for the
dispatcher, so the fast path stays on one thread and copies once. Events carry a `shared_ptr<const byte_buffer>`, so
fan-out to many monitors is cheap. The hub keeps a bounded ring buffer for late subscribers. Endpoints can opt out of
data events entirely for throughput.

## Extending it

* To add a new transport, implement `vss::transport`. Follow the associated-executor and `close()` contracts. Add the
  transport to `vss_ports`.
* For a new backend, the serial library already selects the backend by URI. `serial_transport` classifies the scheme for
  the label.
* To add a new scenario, compose `studio` primitives. Then save the result through `studio::snapshot()`, so that you can
  replay and test it.
