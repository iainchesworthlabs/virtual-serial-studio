# The plugin API: every message of the extension points

This page lists the messages that a plugin and the host send to each other. They are for parameters and instances, the
five extension points (generator, fixture, modifier, adapter, decoder), and recordings and bundle sections. This page is
for people who write plugins. [The plugin framework design](plugins.md) says why. This page says exactly what is on the
wire.

The definition in code is `libs/vss_plugin/include/vss/plugin/api_*.hpp`. A test checks that every message of the code
has a row here. If this page and the code differ, the code is correct and this page has a mistake.

The API version is 1.5. Version 1.5 added the messages of the sections "Device session" and "Chosen files", and the
permission `serial.session`. A plugin that needs them writes `"min": "1.5"` in its manifest and lists the engine
capabilities `device_session` and `chosen_files`.

Version 1.4 added the manifest key `theme`, which says where Studio shows the plugin ([plugins.md](plugins.md), section
13.1). It added no message. A plugin that has the key writes `"min": "1.4"` in its
manifest and says 1.4 in its `hello`. Version 1.3 added these:

- the messages of the section "Panels";
- the manifest keys `contributes.panels` and `panel` of an extension point;
- the member `source_place` of `timeline.load`;
- the message `timeline.done`.

A plugin that needs them writes `"min": "1.3"` in its manifest. A host from before `timeline.done` was added sends none.
A plugin must not depend on it for correctness without a fallback, such as a timer that ends the replay in the plugin's
own view.

Version 1.1 added the three messages of the section "Licence" and the permission `licence.read`.
A plugin that needs them writes `"min": "1.1"` in its manifest. Version 1.2 added the `break` item of `decoder.data`,
the message `fixture.break` and the engine capability `events_break`. A decoder that needs the `break` item writes
`"min": "1.2"` and lists `events_break` under the capabilities that it needs in its manifest.

Every plugin uses the messages `hello`, `hello_ack`, `ping`, `pong`, `status`, `log`, `shutdown`, `bye`, `ok` and
`error`. They are in `protocol.hpp` and in section 7.3 of the design. This page does not repeat them.

**What Studio sends and receives.** The plugin host (`libs/vss_plugin_host`) sends and answers some messages. The Plugins
page and `vss_cli plugin run` use the host. The host sends and answers the messages of these groups:

- instances and parameters (`instance.*`, `params.changed`)
- generators (`generator.*`). The host refuses `generator.pattern`, because patterns are not made yet.
- fixtures (`fixture.create`, `fixture.data`, `fixture.line`, `fixture.reply`, `fixture.line.set`, `fixture.fault`,
  `fixture.break`) and the rule set a fixture stands as (`rules.set` with `"role": "station"`)
- capture (`capture.*`)
- replay (`timeline.load`)
- panels (`panel.*`)
- bundle sections (`bundle.prepare`)
- engine operations (`engine.*`, `modifier.inject`, `modifier.fault`) and rule sets (`rules.set`)
- decoders and triggers (`decoder.*`, `trigger.publish`)
- the licence file (`licence.*`)
- device sessions (`device.*`) and chosen files (`file.*`)
- codes shown to the user (`secret.show`)
- the control session (`control.*`)
- what an adapter listens on (`adapter.state`)
- the other computer of a seat (`remote.call`, `remote.result`, `remote.event`). Only the official Remote plugin has
  these.

The host has no handler for the messages of modifiers (`modifier.create`, `modifier.batch`, `modifier.result`,
`modifier.stop`), the agent messages of automation adapters (`agent.*`) and `rules.event`. The codec reads and writes
them, and the tests cover them. If a plugin sends one, the host answers as for a message that it does not know. The
support bundle dialog asks each running plugin that holds `bundle.section` for its sections, one `bundle.prepare` for
each row that the user ticks.

## How a message looks

- A message is one frame of the agent's framing. The frame has a JSON object (the header) and a blob. The header has at
  most 64 KiB and nests at most 8 deep. A frame has at most 1 MiB. A message is written only when its header is inside
  that limit. Every list and name limit below is set so that a message at all of its limits is inside the header limit.
- The header has `op` (the name of the message, as in the tables), and `id` or `re` where the table says so.
- **Kind.** A *request* has an `id` (a whole number from 1 to 9007199254740991) and no `re`. An *answer* has a `re` that
  repeats the `id` of the request, and no `id`. A *notification* has neither, and is never answered, so nothing can be
  refused or answered with `busy` for it. A receiver refuses a message that does not fit its kind.
- **Answered by.** Every request is answered with `ok`, with an `error`, or with the message that the column names. The
  `error` answers are those of section 7.3. They are `not_granted`, `not_declared`, `unsupported`, `refused` and the
  others.
- **From.** `host` means that the host sends the message to the plugin. `plugin` means that the plugin sends it to the
  host. A receiver refuses a message that comes from the wrong side.
- **Bytes** are in the blob and never in JSON. A message that has bytes says so, and the tables name the blob. Every
  other message must have an empty blob. The table gives the limit on the size of the blob.
- **Whole numbers** are JSON integers. An instance, a sequence number and a time are from 0 or 1 up to 9007199254740991
  (2^53 - 1), as the table says. Times with `_ns` are nanoseconds on the host's clock. Times with `_us` are
  microseconds.
- **Places.** The hub gives each port, link and endpoint a name. A message always names it by that name, as text, in a
  member called `place` (or a list called `places`). A name is plain text of 1 to 128 bytes. A list of places never
  holds a name twice. No message uses a number for a port or a link.
- **Paths.** A path of a recording or of a file of a bundle section is inside the plugin's data directory. It follows
  the rules of a path in a manifest (no `..`, no drive, no reserved device name, at most 240 bytes). Two paths of one
  list never differ only in case.
- **Text** is UTF-8 with no control character and no mark that changes the direction of text. It has the length limit
  that the table gives, in bytes. Text is never markup and never a format string. A *token* is lower-case letters,
  digits, dots, hyphens and underscores.
- **Lists** have the limit that the table gives. The reader checks the limit before it reads any entry.
- **A JSON object** (`params`, `args`, `settings`, `result`) is written compactly, as one JSON object inside the header.
  A number with a fraction in it is written the way the JSON writer writes it (0.5 is `5E-1`). A number that does not
  read back as the same value is refused. The `value` of a `panel.event` is written in the same way, so a field that
  holds 0.5 sends `5E-1`.
- **A member that the reader does not know** is ignored. This lets a later minor version add optional members (section
  7.2 of the design). A member that is known but wrong (the wrong type, out of range, too long, missing when required)
  makes the whole message `bad_request`. Two members with the same key in one object are refused before the message is
  read.
- **A message is written only as it is read.** What is written is read back. The writer does not write a message that
  reads back as something else. Two examples are a member that its kind does not use and a JSON object with spaces in
  it.
- **Defaults.** A member marked optional, or with a default, can be left out.
- The permissions that the user granted and what the manifest declares decide if a message is allowed at all. A host
  also keeps rates, credit and numbers of its own. The reader does not make these checks when it reads a frame.

## Instances and parameters

Design: 7.3, 7.8. `instance` is a whole number from 1 to 9007199254740991. The host gives the number to an instance when
it makes the instance. Each kind has its own message that makes an instance (`generator.start`, `fixture.create`,
`modifier.create`, `decoder.create`). `instance.create` is the generic form that section 7.3 names.

A plugin refuses a parameter with the common `error` answer to `params.changed`. The answer has the value `refused` and
a message that says why. There is no message to save or restore the state of an instance. The plugin keeps its own files
in its data directory.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `instance.create` | host | request | `ok` | `instance`. `kind` (`generator`, `fixture`, `modifier`, `adapter` or `decoder`). `type` (token of 1 to 64 bytes, the `id` of the extension point in the manifest). `params` (JSON object, default `{}`). | 7.3 |
| `instance.stop` | host | request | `ok` | `instance` | 7.3 |
| `params.changed` | host | request | `ok`, or `error` with a reason | `instance`. `params` (JSON object of the parameters that changed, already checked against the manifest). | 7.3, 7.8 |

A setting of an extension point can be a `port`, `link` or `place` with `"multiple": true` (section 7.8 of the design).
Its value in `params` of `instance.create` and `params.changed` is then a JSON array of text, such as
`{"places":["COM3","COM4"]}`. The array has 1 to `max_items` names (at most 128), and no name is given twice. Each name is
plain text of 1 to 100 bytes. A setting that says `"required": false` can have an empty array, or no value at all. A
name that has a comma in it stays whole.

## Generators

Design: 7.4. The host makes an instance in two steps, for every kind and not only for a generator. First the host sends
`instance.create` with the `kind`, the `type` and the parameters. The `type` is the `id` of the extension point in the
manifest of the plugin. The plugin answers `ok`.

The host sends `generator.start` for that `instance` only after the plugin answers `ok`. For the other kinds, the host
sends `fixture.create`, `modifier.create` or `decoder.create`. This is how a plugin learns which of its own types an
instance is. An adapter has no start message of its own, so `instance.create` is all that it gets.

The host starts with up to 64 KiB of credit. It adds more credit as the engine takes bytes. A `generator.write` is a
notification, so the host does not answer a write without credit. The host drops the bytes and counts them. It ends a
plugin that continues to write without credit.

The timing class of a generator (`rules` or `async`) is in the manifest. The host answers a `generator.pattern` from an
instance that did not declare `rules` with `not_declared`.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `generator.start` | host | request | `ok` | `instance`. `place` (the port, a name). `params` (JSON object, default `{}`). | 7.4 |
| `generator.write` | plugin | notification | none | `instance`. The bytes are in the blob, 1 to 65536 bytes. | 7.4 |
| `generator.credit` | host | notification | none | `instance`. `bytes` (1 to 65536). | 7.4 |
| `generator.pattern` | plugin | request | `ok` | `instance`. The bytes of the pattern are in the blob, 1 to 1024 bytes. `repeat` (0 to 4294967295, default 1, and 0 is without end). `period_us` (0 to 60000000, default 0). `burst` (1 to 4096, default 1). `jitter` (microseconds, 0 to 60000000, default 0). | 7.4 |
| `generator.stop` | host | request | `ok` | `instance` | 7.4 |
| `generator.done` | plugin | notification | none | `instance`. `reason` (plain text of 1 to 200 bytes). | 7.4 |

## Fixtures and rule sets

Design: 6.3, 6.4, 7.5, 7.9, and [response timing](response-timing.md) for the rule set. A rule set is the blob of
`rules.set`. It is a JSON document that does not fit the header. The reader checks only that the blob is one JSON object
of valid UTF-8 that nests at most 16 deep and has no key twice. The host checks what the rule set means with the rule
compiler. It answers with `rules.result`.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `fixture.create` | host | request | `ok` | `instance`. `place` (the port, a name). `params` (JSON object, default `{}`). | 7.5 |
| `fixture.data` | host | notification | none | `instance`. `ts_ns`. The bytes are in the blob, 1 to 8192 bytes. | 7.5 |
| `fixture.line` | host | notification | none | `instance`. `ts_ns`. `dtr` (true or false). `rts` (true or false). | 7.5 |
| `fixture.reply` | plugin | notification | none | `instance`. The bytes are in the blob, 1 to 4096 bytes. `after_us` (optional, 0 to 60000000). The engine holds the bytes for that long. | 7.5, 6.3 |
| `fixture.line.set` | plugin | notification | none | `instance`. `dtr` (optional, true or false). `rts` (optional, true or false). Give at least one of the two. `after_us` (optional, 0 to 60000000). | 7.5 |
| `fixture.fault` | plugin | notification | none | `instance`. `fault` (`parity`, `framing`, `overrun`, `break`, `hang_up` or `disconnect`). The fault `break` is a break of one character time. | 7.5, 6.3 |
| `fixture.break` | plugin | notification | none | `instance`. `duration_us` (1 to 10000000, the length of the break). `after_us` (optional, 0 to 60000000). The engine holds the break for that long. It is in order with the `fixture.reply` messages of the same instance: a reply, a break and a reply go out in that order. Version 1.2. | 7.5, 6.3 |
| `rules.set` | plugin | request | `rules.result` | `instance`. The rule set is in the blob, 1 to 262144 bytes. | 7.5, 6.3 |
| `rules.result` | host | answer | none | `accepted` (true or false). If the rule set is not accepted, the answer has these members. `rule` (optional, 0 to 255, the number of the rule that holds the first problem, counted from 0). `path` (optional text of 0 to 256 bytes, such as `rules[2].do[0].delay`). `reason` (plain text of 1 to 200 bytes). If the rule set is accepted, the answer has none of the three. | 7.5 |
| `rules.event` | host | notification | none | `instance`. `ts_ns`. `rule` (plain text of 1 to 64 bytes, its name). `action` (plain text of 1 to 64 bytes, the kind of the action). Response timing names the kinds, such as `reply`, `lines`, `mark` or `drop`. | 7.5 |

`rules.set` replaces the rule set of the instance. If the answer says that the rule set was not accepted, the old set
stays.

What the host does with the messages of a fixture is the capability `fixture`, listed under "Engine capabilities".

- A fixture is an endpoint of the program's, not of the plugin's. When a fixture of a plugin is put on a port, the host
  sends `fixture.create`. Its `place` is the name the hub gives that port. When the instance stops, the fixture is let go.
  A setup can make the plugin ready before it makes the port. The host asks again each time the ports change, and sends
  `fixture.create` when the port is there. A setup that names a fixture at a port with an instance of that type makes
  no second instance.
- Studio can put such a type on the canvas. It makes a mock port for the type, and asks for the instance with the port's
  name in the setting that names the port. This needs a type with one place to name and nothing else to type. A type with
  more to set is added in Plugins, where Studio asks for the settings.
- The bytes that arrive at the port are sent as `fixture.data`. They are gathered into one message: up to 8 KiB, or 1 ms
  of arrivals. The lines the program set are sent as `fixture.line`. Both go only to a plugin that holds the permission
  `ports.read`.
- `fixture.reply` writes bytes at the port, for the program on it to read. `fixture.line.set` sets DTR and RTS.
  `fixture.fault` raises a fault. `fixture.break` puts a break of `duration_us` out of the port. A reply needs the
  permission `ports.write`. The other three need `faults`.
- A `fixture.reply` or `fixture.line.set` with `after_us` is not done when it arrives. It goes on the timeline of the
  rule set of the instance, and that set goes on the port again. The engine's scheduler then writes it at its time. The
  delay is the engine's, not the plugin's, as section 6.2 asks.
- A `fixture.break` with `after_us` is not done, and is counted. The rule language has one break, of one character time:
  `fixture.fault` with `break`. A break of a chosen length has no rule, so its delay cannot be the engine's.
- A `rules.set` for an instance of kind fixture is answered here. The set must stand as the fixture: `"role": "station"`,
  and `port` the fixture's own port. A place holds one set, so this handler holds the set of a fixture's port alone. It
  puts the actions that are due later on that same set. A `rules.set` for any other instance is answered as "Engine
  operations" says, and needs `"role": "peer"`.
- The instance must be one the host made, that the plugin holds and runs, and of kind fixture. The owner must allow the
  fixture to act on that port. A plugin does at most 100 fixture actions in one second. These messages are notifications:
  a refused one is counted, not answered. For a `rules.set` the answer says `busy`.
- When the instance stops, or the plugin goes, the rule set the host put on the fixture's port is taken off.

## Behaviour modifiers

Design: 7.6, 7.9. `seq` matches a batch to its result. A batch and its result are notifications. A lost result is
therefore a timeout of the host. The host drops a late result for an old `seq`.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `modifier.create` | host | request | `ok` | `instance`. `place` (the link, a name). `direction` (`a_to_b` or `b_to_a`). `params` (JSON object, default `{}`). `budget_us` (1 to 1000000). `max_batch_bytes` (1 to 65536). `max_batch_us` (1 to 1000000). `on_timeout` (`fail_open` or `fail_closed`). `flush_on` (optional, 0 to 255, a byte that ends a batch). | 7.6 |
| `modifier.batch` | host | notification | none | `instance`. `seq` (from 1). `ts_ns` (the time of the first chunk). `chunks` (list of 1 to 256), each with `offset` (from 0), `length` (1 to 65536) and `ts_ns`. The bytes of all the chunks are in the blob, 1 to 65536 bytes. | 7.6 |
| `modifier.result` | plugin | notification | none | `instance`. `seq`. `actions` (list of 1 to 256, one for each chunk, in order, each as below). The bytes that the actions refer to are in the blob, 0 to 263168 bytes. | 7.6 |
| `modifier.stop` | host | request | `ok` | `instance` | 7.6 |

The chunks of a batch lie inside the blob and in order, and they do not overlap. Their times do not decrease. The first
time is the `ts_ns` of the message. An action is an object with a text `action` and the members of its kind. A member of
another kind is not written, and the reader ignores it.

| `action` | Other members | Effect |
|---|---|---|
| `pass` | none | The chunk goes on unchanged |
| `drop` | none | The chunk is dropped |
| `replace` | `offset`, `length` (0 or more), a range of the result blob | The range replaces the chunk |
| `delay_us` | `us` (1 to 60000000) | The engine holds the chunk for that long |
| `split` | `parts` (2 to 16), `gap_us` (0 to 60000000) | The chunk goes on in that many parts with that gap between them |
| `insert_before`, `insert_after` | `offset`, `length` (1 or more), a range of the result blob | The range is sent before or after the chunk |
| `fault` | `fault` (as for `fixture.fault`) | The fault is raised as the chunk passes |

The host limits the bytes that the actions of a result can send on. These bytes are the batch itself and the length of
every `replace` and insert. The host counts each length, whether or not the ranges are the same range of the blob. The
total can be at most 4 times the batch and 1 KiB. The delays and the gaps of splits can be at most 1 minute in all. A
result outside the bounds fails the whole batch.

## Engine operations

Design: 7.5, 7.6, 7.7, 20.8 (d). A fixture has an endpoint of its own. So `fixture.fault`, `fixture.line.set` and
`fixture.reply` act on that endpoint. A decoder, an async modifier or an adapter has none.

When one of them acts after the fact, it names a port. The host then does what Studio does for that port. An example is
"after the first bad check value, drop the device's carrier" (section 20.8, form 1). The action comes after the plugin
decided. Its time is the plugin's, and it is not promised. A reply that must be exact is a rule set that the plugin
installed before (`rules.set`).

Each operation is a request. The host answers `engine.done` with the number of the action, from 1, for each plugin. The
plugin can write that number as `cause.own_action` of a trigger that its action causes (section 20.8). The `error`
answers are these:

| `error` value | When |
|---|---|
| `bad_request` | The message is not written as the table says |
| `refused` | The instance does not run, or it is not allowed to act on that port, or the engine said no (the text says why) |
| `not_granted` | The plugin was not granted the permission that the table names |
| `unsupported` | This engine cannot do it. The capability that the table names is not in `hello_ack.capabilities` |
| `busy` | The plugin did more than 100 of these in one second |

An instance can act on the ports that the user set up for it. It can also act on the ports of a link that is one of them.
A port that the user did not give to the instance is `refused`, whatever name the plugin writes.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `engine.fault` | plugin | request | `engine.done` | `instance`. `place` (the port, a name). `fault` (`parity`, `framing`, `overrun`, `break`, `hang_up` or `disconnect`). Permission `faults`. Capability `engine_fault`. | 20.8 |
| `engine.lines` | plugin | request | `engine.done` | `instance`. `place`. `cts`, `dsr`, `dcd`, `ri` (each optional, true or false). Give at least one. These are the lines that a device drives, and the program on the port reads. Permission `faults`. Capability `engine_lines`. | 20.8 |
| `engine.write` | plugin | request | `engine.done` | `instance`. `place`. The bytes are in the blob, 1 to 4096 bytes. The program on the port reads them as if the device sent them. Permission `ports.write`. Capability `engine_write`. | 20.8 |
| `engine.slot` | plugin | request | `engine.done` | `instance`. `place`. `slot` (the name of a slot of the rule set that this instance installed on the port, 1 to 64 bytes). The new bytes are in the blob, 0 to 4096 bytes. A reply that the set builds after the call has the new bytes. A reply built before has the old bytes. Permission `ports.write`. Capability `engine_slot`. | 7.5, 20.8 |
| `update_rules` | plugin | request | `engine.done` | `instance`. `place`. `rules` (a list of 1 to 64, no name twice). Each entry has `rule` and `enabled` (true or false). `rule` names a rule of the set that this instance installed on the port (1 to 64 bytes). Permission `faults` or `ports.write`. Capability `rules_update`. | 20.8 |
| `engine.done` | host | answer | none | `action` (1 to 9007199254740991). | 20.8 |
| `modifier.inject` | plugin | request | `engine.done` | `instance` (of an async modifier). `direction` (`a_to_b` or `b_to_a`). The bytes are in the blob, 1 to 4096 bytes. They go into that direction of the link as if the sender wrote them. Permission `ports.write`. Capability `modifier_inject`. | 7.6 |
| `modifier.fault` | plugin | request | `engine.done` | `instance` (of an async modifier). `direction`. `fault` (as for `engine.fault`). Permission `faults`. Capability `modifier_fault`. | 7.6 |

**Rule sets.** `rules.set` (in "Fixtures and rule sets") also serves an instance that is not a fixture. The port of the
set is the `attach.port` of the document, and the instance must be allowed to act on it. The host checks the set with the
rule compiler and answers `rules.result`. Then it puts the set on the port, as `vss_cli` does for a rule set file. These
rules hold for a set of a plugin:

- The set needs `faults` when one of its rules raises a line error or sets a line, and `ports.write` when one replies.
  Without it the answer is `not_granted`.
- Only a set for a port (`"role": "peer"`) is installed. Another role is `accepted` false, with the reason.
- A port that has a rule set that this instance did not install keeps it. The answer is `accepted` false, with the path
  `attach.port`. The user's set, and the set of another plugin, are never replaced.
- A set that this instance installed is replaced in one step, without a missed or repeated byte, as
  `docs/response-timing.md` says. If the new set is not accepted, the old one stays.
- When the instance stops or the plugin ends, the host removes the sets that it installed.
- The engine must have the capability `engine_rules`. Without it the answer is `unsupported`.
- The host does not send `rules.event` yet.

## Automation adapters

Design: 7.7, 9.1. If a plugin does not run, the host answers a request for it with the `error` value
`plugin_unavailable`.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `agent.call` | plugin | request | `agent.result` | `agent_op` (token of 1 to 64 bytes, the operation of the agent). `args` (JSON object, default `{}`). Optional bytes are in the blob, 0 to 262144 bytes. | 7.7 |
| `agent.result` | host | answer | none | `result` (JSON object, default `{}`). Optional bytes are in the blob, 0 to 262144 bytes. | 7.7 |
| `agent.subscribe` | plugin | request | `ok`. Events follow as `agent.event`. | `data` (true or false, default false). The events carry bytes if `data` is true. This needs `traffic.tap`. `places` (list of 0 to 128 names, none twice). A list with no name means every place that the grant covers. | 7.7, 19.4 |
| `agent.event` | host | notification | none | `subscription` (the `id` of the `agent.subscribe`). `kind` (token of 1 to 64 bytes). `place` (a name). `t_ns`. The bytes of the event are in the blob, 0 to 65536 bytes. | 7.7 |
| `adapter.state` | plugin | notification | none | `listening` (true or false). `address` (plain text of 1 to 256 bytes, given only if `listening` is true). `protocol` (plain text of 1 to 64 bytes). | 7.7 |

Studio keeps the last `adapter.state` of each plugin for the Plugins page and for the Remote computer window, and acts
on nothing in it. The address and the protocol are the plugin's own words, so Studio shows them as plain text. A plugin
that starts again has no state until it sends one. A plugin that sends `adapter.state` as a request is answered
`bad_request`.

## Recordings, timelines and bundle sections

Design: 19.4, 19.5, 19.6, 20.8. The host names a recording. `capture.start` can give a `name`. `capture.result` says the
path of the file that the host writes and how large it is so far.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `capture.start` | plugin | request | `ok` | `places` (list of 1 to 128 names, none twice). `name` (optional, the stem of the name of the file, 1 to 64 bytes, no slash, by the rules of a manifest path name). If `name` is left out, the host chooses one. `limit_bytes` (1 to 268435456, default 67108864). `limit_seconds` (1 to 3600, default 600). `ring` (whole minutes, 0 to 60, default 0, and 0 is not a ring). `snapshot_on` (optional object with `kinds` and `places`). `kinds` is a list of 1 to 16 of `framing`, `unknown_type`, `unknown_value`, `check`, `length`, `timeout`, `sequence`, `contention`, `line_error`, `decoder_lost` and `custom`, none twice. `places` is a list of 0 to 128 names, none twice. `before_s` and `after_s` (0 to 600, default 0). The host refuses `snapshot_on`, `before_s` and `after_s` when `ring` is 0. | 19.4, 20.8 |
| `capture.stop` | plugin | request | `ok` | none | 19.4 |
| `capture.status` | plugin | request | `capture.result` | none | 19.4 |
| `capture.result` | host | answer | none | `running` (true or false). `bytes`, `seconds`, `dropped` (0 or more). `ring` (true or false). `recording` (a path inside the data directory, 1 to 240 bytes). `size` (0 or more, the bytes of the recording on disk so far). `failed` (optional, true when a write failure ended the recording, such as a full disk). In that case what the recording holds can be incomplete. | 19.4, 19.6 |
| `timeline.load` | plugin | request | `ok` | `instance`. `recording` (a path inside the data directory, 1 to 240 bytes). `place` (a name, the port that plays). `source_place` (optional, a name, 1 to 128 bytes, the place of the recording to play). `time_scale` (0.01 to 100, default 1). The host refuses a number that does not read back as itself. `seed` (optional, 0 or more). `include_sent` (optional, default false, whether the bytes that the recorded place sent are also played). | 19.4 |
| `timeline.done` | host | notification | none | `instance` (the instance of the `timeline.load`, 1 or more). `outcome` (`finished` when the last chunk was played. `failed` when the replay ended early, because the host cannot read the recording any further. The host plays what it read before that). The host sends one for each replay, when the replay ends by itself. It sends none when the instance was stopped or removed, or the plugin went away. A host from before this message sends none. | 19.4 |
| `bundle.prepare` | host | request | `bundle.result` | `section` (token of 1 to 128 bytes). `settings` (JSON object, default `{}`). | 19.5 |
| `bundle.progress` | plugin | notification | none | `section` (as in `bundle.prepare`). `done` and `total` (whole numbers, `total` from 1, `done` from 0 to `total`, in units of the plugin's choice). The host shows `done` over `total` and starts its wait again. | 19.5 |
| `bundle.cancel` | host | notification | none | `section`. The user cancelled the section, or the host gave up on it. The plugin stops and removes what it began. It can answer the `bundle.prepare` with any answer. The host drops it. | 19.5 |
| `bundle.result` | plugin | answer | none | `files` (list of 0 to 16). Each file has `name` (a path inside the folder of the section, by the rules of a manifest path, 1 to 128 bytes). Each file also has `size` (0 to 268435456). The sizes add up to at most 268435456 bytes. | 19.5 |

The host waits 30 seconds for the answer to `bundle.prepare`, counted from the request and from each `bundle.progress`.
A request takes 10 minutes at most, with all its progress. The host gives up on a plugin that is quiet for 30 seconds.

Then it sends `bundle.cancel` and leaves the section out of the bundle, with the reason. It drops a late `bundle.result`.
The user can cancel a section while the plugin prepares it. The host sends `bundle.cancel` then too. A plugin that does
not send `bundle.progress` has the 30 seconds.

**The place of the recording.** `source_place` names the place of the recording to play (version 1.3). The host refuses
the request with `refused` when the recording has no such place. Without it, the place that is named like `place`
plays. If there is none, the only place of the recording plays.

**An instance of a fixture.** The host plays it through the fixture's own write. The bytes arrive at the port of the
fixture, as if the device sent them. A recorded break becomes a `fixture.break`. The host does not play the control
lines that the recorded device drove, and it counts them as skipped.

`place` must be the port of the fixture. The host refuses `include_sent` for a fixture with `refused`. The bytes of the
program are not the device's to play.

A recording that the user starts in Studio needs no message of its own. A recorder is an `adapter` instance. Studio makes
it with `instance.create` (the places and the ring in `params`), and the plugin sends `capture.start`. To change the
places, Studio sends `params.changed`. To stop, it sends `instance.stop`.

By convention, the folder of a section is `bundles/<section id>/` under the plugin's data directory. The plugin writes the
files of a section there before it answers `bundle.prepare`. Each `name` of `bundle.result` is a path inside that
folder. The host reads the files from there. The host does not tell the plugin where it saves the bundle.

## Panels

Design: 7.10. A panel is a tab that Studio draws for a plugin. The plugin declares the panel in its manifest under
`contributes.panels`. While the panel is open, the plugin sends its whole view with `panel.state`. Studio draws the
view and sends each change of the user back as `panel.event`. The plugin never draws anything itself.

The host sends no message about a panel that the plugin did not declare. A plugin that sends `panel.state`
for a panel that it did not declare is answered as for a message that the host does not know. The host drops a
`panel.state` that arrives more than five times in one second for one panel, and it counts the drops in the log.

An extension point that has the key `panel` is managed by that panel. Studio does not offer it in the Add menu of the
Plugins page. The plugin makes and stops its instances with `panel.instance`. Such an instance is not saved in the
setup. It ends when the plugin ends.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `panel.open` | host | notification | none | `panel` (token of 1 to 64 bytes, the `id` of a panel of the manifest). The user opened the panel, or Studio opened it. The plugin sends `panel.state` after it. A panel that was open when the plugin started again is opened again. | 7.10 |
| `panel.close` | host | notification | none | `panel`. The user closed the panel. Instances that the panel made keep running. | 7.10 |
| `panel.state` | plugin | notification | none | `panel`. `view` (JSON object, at most 65536 bytes, described below). The view replaces the whole of the earlier one. | 7.10 |
| `panel.event` | host | notification | none | `panel`. `kind` (`change`, `action`, `select` or `place`). `item` (token of 1 to 64 bytes: the `id` of the control, list, action or menu entry). The member is not called `id`, because `id` of a header is the number of a request. `value` (optional, a JSON boolean, number, text or list of text, at most 4096 bytes). `row` (optional, text of 1 to 128 bytes). | 7.10 |
| `panel.instance` | plugin | request | `ok`, or `error` with a reason | `panel`. `action` (`create` or `stop`). For `create`: `type` (the `id` of an extension point whose `panel` is this panel) and `params` (JSON object, default `{}`). For `stop`: `type` and, optionally, `instance` (the number that `instance.create` gave). | 7.10 |

**Events.** `kind` says what the user did:

- `change`: the user changed the control `item` to `value`.
- `action`: the user pressed the action `item`. If the action asks a question, `value` holds the answer.
- `select`: the user chose the row `row` of the list `item`.
- `place`: the user chose the entry `item` that the panel adds to the menu of a port or a link. `value` is a list that
  holds the name of the place.

**The answer to `panel.instance`.** The host answers `ok` when the instance is made or stopped. For `create`, the
instance is then in the host's list, and the host begins to send `instance.create` for it, as for any instance. The
plugin learns the number of the instance from that message. Otherwise the host answers `error` with one of these
values:

- `not_declared`: the panel or the type is not declared, or this panel does not manage the type.
- `busy`: the type has no room for another instance. `max_instances` of the manifest counts every instance of the type,
  the user's and the panel's.
- `refused`: a parameter is not allowed. The answer is also `refused` for `create` when the panel is closed. It is
  `refused` for `stop` when `instance` is not one that this panel made.
- `not_granted`: the plugin lacks the permission that the extension point needs. A decoder needs `traffic.tap`, and an
  `inline` modifier needs `modifier.inline`.
- `unsupported`: the program has no way to make such an instance.

The host checks the parameters against the extension point, as the Add dialog does. An instance that a panel made is in
the list of the plugin's instances. It has a number that the host gives it, and it is not in the setup. `stop` without
`instance` stops every instance of the type that this panel made. It is `ok` when there is none.

**The view.** A view is a JSON object. Each list has a limit. A member that is not listed here is refused, and the host
drops the whole view.

| Member | Type and limit |
|---|---|
| `status` | Optional text of at most 200 bytes. One line that Studio shows under the controls. |
| `badge` | Optional text of at most 40 bytes, API 1.4. A few words that Studio puts after the title of the panel's tab, such as `1 finding`. |
| `activity` | Optional. `idle` (default), `recording` or `playing`. Studio shows `recording` in the status bar and keeps it there until the next view. |
| `progress` | Optional number from 0 to 1. Studio draws a bar. |
| `controls` | List of at most 64 controls. |
| `lists` | List of at most 4 lists. |
| `notes` | List of at most 4 notes. |
| `actions` | List of at most 32 actions. |

Every item has an `id` and a `label`. The `id` is a token of 1 to 64 bytes, and it is unique in the view for every kind of
item. The `label` is text of 1 to 100 bytes. An item can have a `group` (text of 1 to 100 bytes). Studio draws the items that share a group
together, under the group name, in the order of their first appearance. Studio draws text as plain text.

The code has the limits in `libs/vss_plugin/include/vss/plugin/panel_view.hpp`. A view that breaks one is dropped whole. The view
before it stays, and the panel tells the user the reason. Do not send an empty text for `group`: leave the member out.
These rules apply to every view:

- A member that is not listed is refused. A member that does not belong to the `type` of a control is refused too.
- Text is plain text, with no control character and no mark that changes the direction of text. Only the `text` of a
  note can also hold line feeds and tabs.
- `help` has at most 500 bytes and `unit` at most 32. A cell of a row, `empty` and `confirm` have at most 200 bytes.
- The value of a `text` control has at most `max_length` bytes (1 to 4096, default 4096). A `path` has at most 1024.
- The value of a `choice` or a `place`, the value of an option and the `id` of a row have at most 128 bytes. They are
  also the `row` of an event.
- The value of a `choice` is the value of one of its options. A `choice` has 1 to 64 options, and no value is given twice.
- A `place` value can be empty. A `places` value has up to 128 names, none twice.
- A value of `int` is a whole number within 2^53. A value is inside `min` and `max` when the control gives them.
- A list has 1 to 12 columns. Each column has an `id`, unique in the list, and a `label`. Each row has one cell for each
  column.
- `selected` names a row of its list. The `row` of an action names a list of the view.
- `ask` has a `type` and a `label`. Its `value` has at most 4096 bytes, or 1024 for a `path`.

| Item | Members |
|---|---|
| Control | `type`: `bool`, `int`, `number`, `text`, `choice`, `place`, `places` or `path`. `value`: a boolean for `bool`. A number for `int` and `number`. Text for `text`, `choice`, `place` and `path`. A list of at most 128 names for `places`. `enabled` (optional, default true). `help` (optional text of at most 500 bytes). `min`, `max`, `step` and `unit` for `int` and `number`. `max_length` for `text`. `options` for `choice`: a list of at most 64 objects, each with `value` and `label`. `kinds` for `place` and `places`: `port`, `link` or `any` (default). `kind` and `access` for `path`: `file` or `directory`, and `read` or `write`. |
| List | `columns`: a list of 1 to 12 objects, each with `id` and `label`, and optionally `number` (API 1.4, `true` when the cells are numbers). `rows`: a list of at most 500 objects, each with `id` and `cells` (a list of text, one for each column). `attention` of a row (optional, API 1.4) is `true` for a row to look at first. `selected` (optional, the `id` of a row). `empty` (optional text that Studio shows when there is no row). |
| Note | `text` (text of at most 4096 bytes, with line breaks). `mono` (optional, true to draw it in a fixed-width font). `finding` (optional, API 1.4: true for what the panel concludes. The `label` says it in one line, and `text` gives the reasons. Studio draws it as a card beside the lists that have no group). |
| Action | `role` (optional: `primary`, `quiet` or `danger`). `enabled` (optional, default true). `row` (optional, the `id` of a list: the action works on the selected row and is off when no row is selected). `confirm` (optional text: Studio asks the user to confirm with this text before it sends the event). `ask` (optional object: Studio asks one question before it sends the event, and the answer is the `value` of the event). The members of `ask` are `type` (`text` or `path`), `label`, `value` (optional, the start of the answer), and for `path` the members `kind` and `access`. |

The event of an action that works on a row has the `id` of the action in `item`. It has the `id` of the row in `row`.

**Menu entries for ports and links.** A panel can declare `place_actions` in the manifest. Studio adds each entry to the
menu of a port or a link. When the user chooses it, Studio opens the panel and sends `panel.event` with the kind `place`.

## Decoders, the decode stream and triggers

Design: 20.3 to 20.7. The host does not wait for a decoder. `decoder.data` carries items in the order that the engine saw
them. A decoder acknowledges what it took, so that the host sends at most 256 KiB that is not acknowledged. Loss is in
the stream, as a `lost` item.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `decoder.create` | host | request | `ok` | `instance`. `places` (list of 1 to 64, no `place` twice). Each entry has `place` (a name). It also has `rate` (optional, 1 to 100000000 bits per second). It also has `format` (optional, 1 to 16 bytes, such as `8N1`) and `bus` (optional, default false). `params` (JSON object, default `{}`). | 20.6 |
| `decoder.data` | host | notification | none | `instance`. `seq` (from 1). `items` (list of 1 to 128, each as below). The bytes of all `data` items together are in the blob, 0 to 262144 bytes. The `length` values of the `data` items add up to the size of the blob. | 20.4, 20.6 |
| `decoder.ack` | plugin | notification | none | `instance`. `seq`. | 20.4, 20.6 |
| `decoder.frame` | plugin | notification | none | `instance`. `place`. `direction` (`rx` or `tx`). `offset`. `length` (1 to 65536). `t_start_ns`. `t_end_ns` (not before `t_start_ns`). `message` (plain text of 1 to 64 bytes). `summary` (optional, plain text of 0 to 200 bytes). `fields` (optional list of 0 to 64). Each field has `name` (1 to 64 bytes) and `value` (plain text of 0 to 200 bytes). It also has `offset` (from the start of the frame) and `length` (0 to 65536). A field lies inside the frame. | 20.6 |
| `trigger.publish` | plugin | notification | none | `instance`. `kind` (`framing`, `unknown_type`, `unknown_value`, `check`, `length`, `timeout`, `sequence`, `contention`, `line_error`, `decoder_lost` or `custom`). `code` (token of 1 to 64 bytes, given exactly when `kind` is `custom`). `when_ns`. `place`. `direction`. `sender` (optional name). `protocol` (optional, with `id`, 1 to 128 bytes, and `version`, 1 to 64 bytes). `frame` (optional) has `offset`, `length` (1 to 65536), `t_start_ns`, `t_end_ns` (not before `t_start_ns`) and `message` (0 to 64 bytes). `field` (optional) has `name` (1 to 64 bytes), `offset` and `length` (0 to 65536, from the start of the frame). `expected` and `actual` (optional, both or neither, 1 to 128 bytes). `covers` (optional, two whole numbers, the first and the last byte, from the start of the frame). `cause` (optional, one of `fault` (a bus fault name) with its `event`, or `own_action`). `request` (optional, with `offset`, `length` (1 to 65536) and `t_end_ns`). `text` (plain text of 1 to 200 bytes). `field` and `covers` need a `frame` and lie inside it. The host stamps `id`, `from` and the time of publication, so they are not members. | 20.6, 20.7 |
| `decoder.stop` | host | request | `ok` | `instance` | 20.6 |

The items of `decoder.data` are objects with a text `item`. The text is one of the values below. The reader refuses any
other value.

| `item` | Members |
|---|---|
| `data` | `place`. `direction` (`rx` or `tx`). `offset` (the bytes at that place and direction before this chunk). `t_ns`. `end_ns` (optional, not before `t_ns`). `length` (1 to 65536). |
| `line` | `place`. `t_ns`. `lines` (an object of optional true or false for `dtr`, `rts`, `cts`, `dsr`, `dcd` and `ri`). `changed` (list of 0 to 6 of those names, none twice, each given in `lines`). |
| `line_error` | `place`. `t_ns`. `kind` (`parity`, `framing`, `overrun` or `break`). Studio sends `kind` `break` only to a decoder that does not need `events_break`. It has no length. |
| `bus_fault` | `place` (the link). `sender` (a name). `t_ns`. `fault` (`overlap`, `too_soon`, `line_held`, `transmitter_off` or `overrun`). `event` (its id, which `cause.event` of a trigger names). `offset`. `length` (1 to 65536). |
| `rule` | `place`. `t_ns`. `rule` and `action` (plain text of 1 to 64 bytes each). |
| `time` | `t_ns` |
| `lost` | `place`. `direction`. `from_offset`. `bytes` (1 or more). `from_ns`. `to_ns` (not before `from_ns`). |
| `break` | `place`. `direction` (`rx` or `tx`). `offset` (the bytes at that place and direction before the break). `t_ns` (when the break began). `end_ns` (optional, not before `t_ns`, when it ended). `duration_ns` (0 or more, how long it lasted). `measured` (true or false). Version 1.2. |

**The `break` item.** A serial break has no bytes, so it is an item of its own. It is in the stream in order with the
`data` items of the same place. The bytes that came before it are before it, and `offset` says how many.

- One item is one break. A decoder does not pair a start with an end.
- Studio sends the item when the break is over, so `end_ns` is always there in what Studio sends.
- `direction` is `rx` for a break that the place received, from a device or a client.
- `direction` is `tx` for a break that was sent out through the place.
- A decoder that starts a frame at a break (DMX512, LIN) starts the frame at this item.

`measured` is false when a device reported the break and not its length. Then `duration_ns` is one character time of the
format of the place, and the break is at least that long. A decoder must not check a length against a length that was
not measured. The lengths are 88 microseconds for DMX512 and 13 bit times for LIN.

A break that a program made with `SetCommBreak` and `ClearCommBreak` has a measured length. A break that a remote client
made with two commands of RFC 2217 has a measured length too. That length includes the delay of the network.

Studio sends the `break` item only to a decoder whose manifest needs the capability `events_break`. The reader of a
decoder that came with version 1.1 refuses an item that it does not know. So Studio sends such a decoder the item
`line_error` with the kind `break`, with the time at which the break began and no length. Studio offers `events_break`
when it can show a decoder the traffic of the ports.

## Triggers that the host has kept

Design: 20.4, 20.8 (b). A harness adapter asks afterwards what happened ("no triggers", "exactly one `timeout` on
bus-1"), as a client of the control API does. The host takes every trigger that a decoder publishes into one log. It gives
each a number of its own (`id`), from 1. The numbers follow the order that the host took the triggers, over all the
decoders of all the plugins of this run.

The log keeps the last 10000 triggers, or 8 MiB of them. What it drops is counted, and `gap` says so.

The plugin needs the permission `ports.read`, or the answer is `not_granted`. A plugin without `traffic.tap` is sent each
trigger without `expected`, `actual` and `text`, because they can show bytes of the traffic. A plugin can ask at most 20
times a second. The rest are answered `busy`. A host that keeps no log answers `unsupported`.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `triggers.query` | plugin | request | `triggers.result` | `since` (optional, 0 or more, default 0: the triggers with an `id` after it). `kinds` (optional list of 0 to 11 kinds, none twice, as for `trigger.publish`: none means all). `places` (optional list of 0 to 128 names, none twice: none means all). `limit` (optional, 1 to 32, default 16). | 20.4, 20.8 |
| `triggers.result` | host | answer | none | `triggers` (a list of 0 to 32, oldest first). Each entry has `id` (from 1, rising) and `from` (the id of the plugin, 1 to 128 bytes). It has `received_ns` (the host's time when it took the trigger). It also has the members of `trigger.publish` in the same object. These are `instance` (the plugin's own number of the decoder), `kind`, `code`, `when_ns`, `place`, `direction` and the optional ones. Here `text`, `expected` and `actual` are optional. `last` (the `id` of the newest trigger ever taken, 0 for none, not before the last one listed). `gap` (true when triggers after `since` were dropped). `more` (true when more triggers match than are listed). The host lists fewer than 32 when the list does not fit one message. | 20.4, 20.8 |
| `trigger_stats` | plugin | request | `trigger_stats.result` | None. | 20.4, 20.8 |
| `trigger_stats.result` | host | answer | none | `total` (the triggers taken since the host started), `dropped` (those not kept any more), `last` (as above). `kinds` (list of 0 to 11, each with `kind` and `count`, in the order of the kinds, only kinds that have a count). `places` (list of 0 to 64, each with `place` and `count`, the places with the most triggers, most first). `other_places` (the count of triggers at places that are not listed). | 20.4, 20.8 |

A reader that wants every trigger of a run asks with `since` 0. Then it asks with `since` set to the `id` of the last
trigger it got, until `more` is false. A `gap` tells it that it missed some.

## Control sessions

Design: 7.7, and `docs/remote-control.md` for the protocol of the gateway itself. A plugin never holds a token for the
control gateway. It never opens a connection to the gateway.

The plugin asks the host for a session. Studio asks the owner, and the owner must allow the session each time. The host
then makes a token that lasts 24 hours. The host speaks to the gateway itself and passes frames both ways unchanged. The
host never gives `admin`.

A plugin that has a session must read the frames that the host sends. The host ends a plugin that lets more than 4 MiB
wait.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `control.session.request` | plugin | request | `control.session.opened` | `scopes` (list of 1 to 16 scope names of the control API, each 1 to 64 bytes, never `admin`). `peer` (optional text of 0 to 64 bytes). It says who the plugin claims is behind the session. Studio shows it to the owner as the claim of the plugin. `reason` (optional text of 0 to 256 bytes). Studio shows it as the own words of the plugin. The host accepts one request at a time and at most 4 sessions. The errors are `bad_request`, `not_granted`, `busy` and `plugin_unavailable`. `not_granted` means that the owner refused, `admin` was asked for, or the program has nobody to ask. `plugin_unavailable` means that no gateway runs, or it did not answer in time. | 7.7 |
| `control.session.opened` | host | answer | none | `session` (1 or more, names the session from here on). `scopes` (the scopes that the session has). `expires_ms` (when it ends, in milliseconds since 1970-01-01 UTC). | 7.7 |
| `control.frame` | plugin | notification | none | `session`. `frame` (one request header of the gateway's protocol as a JSON object, with the `id` of the plugin). The bytes of the request are in the blob. A frame that says `hello` ends the session. A frame that is not a header of the gateway ends the session. A frame for a session that is not open ends the session. | 7.7 |
| `control.frame` | host | notification | none | `session`. `frame` (one reply or event batch of the gateway, unchanged). The bytes of the gateway frame are in the blob. | 7.7 |
| `control.session.close` | plugin | notification | none | `session` | 7.7 |
| `control.session.closed` | host | notification | none | `session`. `code` (`revoked`, `expired`, `gateway_closed`, `refused_frame` or `host_stopped`). `reason` (one plain line for a log, at most 256 bytes). A plugin acts on the code and never on the words. | 7.7 |

## Secrets shown to the user

A plugin has no window. The host keeps the status text and the log lines of a plugin. A secret such as a pairing code
must therefore never travel in them. The plugin gives the secret to the host. The host shows it one time in a dialog of
its own and keeps it nowhere.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `secret.show` | plugin | request | `ok` | `label` (what the secret is, plain text of 1 to 64 bytes, such as `Pairing code`). `text` (the secret, 1 to 512 printable characters of ASCII, space to tilde). `expires_s` (how long it is valid, 1 to 3600). The host answers `ok` after the user sees it. The errors are `bad_request`, `not_granted` and `busy`. `not_granted` means that the user closed the dialog and did not look at it, or that the program cannot show it. `busy` means one at a time for each plugin. | 7.7 |

## The other computer

Design: `editions.md` (Seats) and `remote-control.md`. One Pro licence is one seat, and a seat is two computers. The
official Remote plugin (`com.virtualserialstudio.remote`) reaches the other one over TLS 1.3.

Studio on the computer that watches or controls uses these messages. It asks the plugin to send one request of the
control API to the other computer. The plugin hands back the reply, and what the other computer sends on its own. The
computer that is watched needs none of these. It uses the control session of the section "Control sessions".

Only the Remote plugin has these messages, and only a copy signed with an official key. For any other plugin the host
does not make them. It answers `remote.event` as for a message that it does not know. A host that makes them offers the
capability `remote_relay`. The plugin checks the list in `hello_ack.capabilities`. Without the capability, the plugin
says that it cannot show the other computer.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `remote.call` | host | request | `remote.result` | `call` (token of 1 to 64 bytes, starting with a letter: the operation of the control API, such as `status`, `ports.list` or `ports.send`; never `hello`). `args` (JSON object, default `{}`: the other members of the request, without `id` and `op`). `timeout_ms` (100 to 120000, default 10000: how long the plugin waits for the other computer). The bytes of the request are in the blob, 0 to 65536 bytes. The host has at most 16 of these open at once. | remote-control 9 |
| `remote.result` | plugin | answer | none | `result` (JSON object, default `{}`: the reply of the other computer, its header unchanged). The bytes of the reply are in the blob, 0 to 1047552 bytes. | remote-control 9 |
| `remote.event` | plugin | notification | none | `event` (JSON object: one frame that the other computer sent on its own, such as an event batch, its header unchanged). The bytes of the frame are in the blob, 0 to 1047552 bytes. | remote-control 10 |

**Errors.** The plugin answers a `remote.call` that it cannot carry out with `error`. When the other computer or the
connection to it is the cause, the category is `vss.remote`. The value is one of the codes of the control API, such as
`unauthenticated`, `forbidden`, `unavailable` or `timeout`. Section 9 of `remote-control.md` has the others.

In every other case the category is `vss.plugin.api`. The value is `refused` when this computer is not paired to connect.
It is `unsupported` when the plugin does not carry that operation. It can also be `bad_request` or `busy`.

The host has its own answers for its caller. It answers `plugin_unavailable` when the plugin does not run or is not
ready. It answers `timeout` when the plugin does not answer within `timeout_ms` and 3 seconds. It answers `busy` when 16
calls wait.

**What the host checks.** The host refuses a `call` that is not a token or that says `hello`. It refuses `args` that is
not an object, a `timeout_ms` out of range, and a blob over 65536 bytes. It does not look at the operation. The plugin
keeps the list of operations that it carries. The other computer decides what its scopes allow.

The words in `result`, in `event` and in an `error` come from the other computer and the plugin. Studio shows them as
plain text. It reads no member beyond the ones of the control API that it uses. A `remote.event` that has an `id` is
answered `bad_request`. A `remote.event` whose `event` is not an object is dropped.

**Back-pressure.** Studio keeps at most 512 events and 4 MiB of event bytes for its window. When the window does not
keep up, the oldest go. Studio counts them, and the window says how many. The plugin keeps its own queue towards the
host and counts what it drops.

**Recordings.** The operations `record.start`, `record.stop` and `record.fetch` are not served. The gateway does not have
them (section 9 of `remote-control.md`, "Not built"). The plugin's relay answers `unsupported` for them. Studio shows
recording as not available in this build.

## Licence

Design: `plugins.md` 8.7 and `licensing.md`. An official plugin checks the licence itself and never trusts the host. The
host gives it the bytes of the licence file, and the plugin tells the host what it found. These messages need the engine
capability `licence_file`.

The host always answers an official plugin. The host answers a plugin from anyone else only if the plugin declared the
permission `licence.read` and the user granted it. This is because the file holds the user's name. Without the
permission, the answer is the `error` value `not_granted`. A host that names the capability never answers
`unsupported`. Version 1.1 of the API added these messages.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `licence.get` | plugin | request | `licence.file` | None. No blob. | 8.7 |
| `licence.file` | host | answer | none | `present` (true or false, required). The blob holds the bytes of the licence file, exactly as on disk. It has 1 to 65536 bytes when `present` is true, and none when `present` is false. | 8.7 |
| `licence.report` | plugin | notification | none | `reason` (required, one of `ok`, `no_licence`, `expired`, `not_yet_valid`, `clock_suspect`, `malformed`, `newer_version`, `bad_signature`, `revoked`, `wrong_computer` or `not_in_licence`, the reasons of the licence library). `licence_id` (optional, plain text of 1 to 64 bytes). | 8.7 |

**A plugin can assume nothing about the bytes.** They are untrusted until the plugin verifies them with the licence
library. The host does not judge them for the plugin. The plugin sends a reason by its name and no text of its own.
Studio shows its own sentence for the reason.

The host does not act on a report. It asked its own question (section 8.7), and a report changes nothing in it.

## Device session

Design: `plugins.md` 7.11. A plugin has a serial device of this computer to itself for a while, with its speed and its DTR
and RTS lines. These messages need the engine capability `device_session`. Version 1.5 of the API added them.

`session` is a whole number that the host picked. Every request is answered with the message in the table, or with an
`error`. A session that is over, or that was never there, is `refused`.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `device.list` | plugin | request | `device.list_result` | None. Needs `serial.devices`. | 7.11 |
| `device.list_result` | host | answer | none | `devices` (required, at most 128). Each has `path` (required, 1 to 1024 bytes). It also has `description`, `identity`, `serial` and `held_by` (optional, at most 256 bytes each). It also has `vid` and `pid` (optional, 0 to 65535) and `virtual` (optional, true or false). `held_by` names the port of Studio that uses the device. | 7.11 |
| `device.open` | plugin | request | `device.opened` | `path` (required, a path of `device.list_result`). `identity` (optional: the device must be this one). `baud` (required, 1 to 20000000). `dtr` and `rts` (optional). `take_over` (optional: stop the port that uses the device, and start it again at the end). Needs `serial.session`. | 7.11 |
| `device.opened` | host | answer | none | `session` (required), `path` (required), `identity` (optional), `took_over` (optional, the port that was stopped) | 7.11 |
| `device.write` | plugin | request | `ok` | `session`. The blob has 1 to 65536 bytes. The `ok` comes when the operating system took them all, so it is the flow control. | 7.11 |
| `device.data` | host | notification | none | `session`. `t_ns` (when the first byte arrived, in nanoseconds since the session began). `line_error` (optional: the driver reported a framing or parity error, an overrun or a break). The blob has 1 to 65536 bytes. With `line_error` it can be empty. | 7.11 |
| `device.ack` | plugin | notification | none | `session`, `bytes` (1 to 262144): the plugin is done with this many bytes. The host stops reading the device while 262144 bytes are not acknowledged. | 7.11 |
| `device.set` | plugin | request | `ok` | `session`, `baud`, `dtr`, `rts` (optional), `discard` (optional: drop what arrived and was not sent yet). What comes after the `ok` arrived after the change. | 7.11 |
| `device.steps` | plugin | request | `ok` | `session`, `steps` (1 to 32). Each step can have `baud`, `dtr`, `rts` and then `wait_ms`, 10000 ms in all. The `ok` comes after the last step. `device.write` goes on meanwhile; a second `device.steps` is `busy`. | 7.11 |
| `device.reopen` | plugin | request | `device.opened` | `session`, `timeout_ms` (1 to 60000). Waits until the same device is there, and opens it again under the path it has then. `timeout` ends the session. | 7.11 |
| `device.close` | plugin | request | `ok` | `session` | 7.11 |
| `device.closed` | host | notification | none | `session`, `code` (`unplugged`, `taken_back`, `failed` or `host_stopped`), `reason` (optional, at most 256 bytes). The session ended without the plugin asking. | 7.11 |

A plugin has at most 16 sessions. A board with a USB port of its own goes away when it restarts. So the
host waits two seconds for `device.reopen` before it sends `device.closed`. In that time `device.write` is
`refused`.

## Chosen files

Design: `plugins.md` 7.12. The host reads and writes the files that the user picks in a panel of the plugin. The user
picks a file in a `path` control or in the `path` question of an action. These messages need the engine capability `chosen_files`. Version 1.5
of the API added them.

| Message (op) | From | Kind | Answered by | Members (type, limit) | Design section |
|---|---|---|---|---|---|
| `file.open` | plugin | request | `file.opened` | `path` (required, 1 to 1024 bytes, exactly as in the `panel.event`). `name` (optional: a file in the folder that the user picked, at most 200 bytes, no separator). `access` (required, `read` or `write`). Needs `fs.read` or `fs.write`. | 7.12 |
| `file.opened` | host | answer | none | `file` (a number that the host picked), `size` (in bytes, 0 for a file to write) | 7.12 |
| `file.read` | plugin | request | `file.data` | `file`, `offset`, `size` (1 to 524288) | 7.12 |
| `file.data` | host | answer | none | The blob has the bytes: fewer than asked at the end of the file, none after it. | 7.12 |
| `file.write` | plugin | request | `ok` | `file`. The blob has 1 to 524288 bytes, which are added at the end. | 7.12 |
| `file.close` | plugin | request | `ok` | `file`, `commit` (optional, true when absent). A written file takes the place of the old one only with `commit`. | 7.12 |

A path counts for the access that the control or the question had, until the plugin stops. At most 32 files are open, of
at most 256 MiB each.

## The clock

`hello_ack` has a member `clock`, an object with `epoch_ns`. It is the host's monotonic clock in nanoseconds, at the
instant that is time zero of this run of Studio. JSON must have it exactly, so the host keeps only its low 53 bits. Every
plugin that Studio starts in one run gets the same number. A plugin that starts again gets it again.

A plugin does not tell the host what time it is. A message that carries a time says which base it counts from, and this
page says so for each.

The times of `decoder.*` and `trigger.publish` count from the start of the decoder instance. The
times of a recording count from its start. `epoch_ns` does not change what these mean. It names the run, so that two
plugins and the log can say that they speak of the same host clock. A host that gives no clock leaves `clock` out. A
plugin must accept that.

## Engine capabilities

`hello_ack.capabilities` lists, by name, what this build of the engine can do. A plugin checks the list for what it
needs. It does not use a capability that is not in the list. An operation that needs a missing capability is answered
with an `error` whose value is `unsupported`. These are the names:

| Capability | What it says | Design section |
|---|---|---|
| `engine_rules` | The engine runs rule sets for a port (`rules.set`) | 6.6 |
| `engine_fault` | `engine.fault` | 20.8 |
| `engine_lines` | `engine.lines` | 20.8 |
| `engine_write` | `engine.write` | 20.8 |
| `engine_slot` | `engine.slot` | 7.5, 20.8 |
| `fixture` | The host runs a fixture at a port of its own and answers its `fixture.reply`, `fixture.line.set`, `fixture.fault`, `fixture.break` and `rules.set` | 7.5 |
| `rules_update` | `update_rules` | 20.8 |
| `modifier_inject` | `modifier.inject` | 7.6 |
| `modifier_fault` | `modifier.fault` | 7.6 |
| `rules_link` | Rule sets can be put on a link | 6.6 |
| `rules_microseconds` | Delays in rule sets are exact to the microsecond | 6.6 |
| `route_hook` | The engine has the stage on a route that a modifier uses | 7.6 |
| `events_bus_fault_detail` | A bus fault event has its value, link and time | 20.4 |
| `timeline` | The engine plays a recording as a timeline (`timeline.load`) | 19.4 |
| `licence_file` | The host sends the licence file to an official plugin, or to one that has the permission `licence.read`, when it asks (`licence.get`) | 8.7 |
| `device_session` | The host gives a plugin a serial device to itself for a while (`device.*`). Version 1.5 | 7.11 |
| `chosen_files` | The host reads and writes the files that the user picks in the plugin's panels (`file.*`). Version 1.5 | 7.12 |
| `events_break` | The host sends a serial break to a decoder that needs this capability. It is the item `break` of `decoder.data`, with its start, its length and whether the length was measured. Version 1.2 | 20.4 |
| `remote_relay` | The host sends `remote.call` to the official Remote plugin and takes its `remote.result` and `remote.event` | Seats |

Studio offers `engine_rules`, `engine_fault`, `engine_lines`, `engine_write` and `engine_slot` when it can do them for a
port. It does not offer `rules_update`. The engine has no way to switch a rule of a running set, so `update_rules` is
answered `unsupported`. A plugin that arms a rule (section 20.8, form 2) installs the whole set again with `rules.set`,
with the rule on or off. That replaces the set in one step, without a missed or repeated byte. The name `fixture` comes
from the handler that answers the fixture messages of section 7.5.

Studio does not offer `modifier_inject` and `modifier_fault` either. The engine has no operation that writes into one
direction of a link, or raises a fault on it, for a modifier. The two messages are defined, so that a plugin can be
written against them. The host answers them `unsupported`.

A plugin that acts on a trigger checks the capability before it asks. If it is not there, the plugin shows that it cannot
do the action, and goes on with the detection.

Studio offers `timeline` from release candidate 7. A host without it answers `timeline.load` with an `error` whose value
is `unsupported`. A plugin that replays a recording checks for the capability. If the capability is not there, the plugin
shows that it cannot replay.

What Studio does with `timeline.load`:

- It needs `ports.write` and an instance of kind generator or fixture that the plugin holds and runs.
- It checks the recording whole, as the open format of section 19.6 says. Then it reads the recording as it plays, a
  block ahead, so a recording of any size plays.
- It plays the `data` lines that the recorded place received (`R`) onto the port named by `place`. It makes one write
  for each line, so the chunk boundaries and times of the recording are kept.
- Each write is at its recorded time multiplied by `time_scale`, counted from the `ok`. It is never early. The host
  counts the latest lateness.
- Where the port follows control lines, it also sets CTS, DSR, DCD and RI as the recording has them after each recorded
  line change.
- The recorded place is the one with the same name as the port, or the only place of a recording that has one.
- It answers `refused` for a recording that does not exist, breaks the format or has no fitting place. It also answers
  `refused` for a port that the plugin is not allowed to write to. It answers `busy` while the instance plays another.
- It plays a `break` line of the recorded place as a break. The break starts on the port at the time of the line. It
  ends after the recorded length. Both times are multiplied by `time_scale`, and the end is never early.
- A break that was not measured lasts at least one character time of the format of the port.
- A port that cannot show a break to its program logs that one time. The host counts the break as not played.
- A break that the place sent is played only when `include_sent` is true, like the bytes that it sent.
- It does not play faults. It does not play line changes on a port that does not follow control lines. The host counts
  them.
- The bytes that the recorded place sent (`W`) are the program's, not the device's. The host counts them and does not
  play them, unless the request has `include_sent` true. If `include_sent` is true, the host plays them too, in recorded
  order.
- A read that fails part way ends the replay after what was read.
- When the replay ends by itself, the host sends the notification `timeline.done` with the `instance` and an `outcome`.
  The outcome is `finished` after the last chunk, and `failed` after a read that failed part way. The host sends one
  for each replay. It sends none when the instance was stopped or removed, or when the plugin went away, because the
  plugin knows that already. A host from before this message sends none, so a plugin does not depend on it for
  correctness without a fallback.
- `seed` has no effect, because a replay has no random choice.
