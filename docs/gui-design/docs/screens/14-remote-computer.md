# Screens 14: remote computer

No mockups. This is the window **Tools, Remote computer...** (`support/remote_dialog`). It is the Studio side of the
official Remote control and monitoring plugin (`com.virtualserialstudio.remote`, Pro). Dialog anatomy, components and
voice are as in screens 01 and `07-copy-deck.md`. Every string is wrapped in `tr()`. It is not the **Remote control**
window of screen 13, which lists the programs connected to this computer.

The words: the other computer of a seat is **the other computer**. This computer is **this computer**. A thing the
other computer refuses is **not allowed**; it is never "denied" or "blocked". Pairing and the plugin's settings are on
the Plugins page, and the window says so and offers **Plugins...**.

## Where the state comes from
`PluginBackend` (`backend/plugin_backend.hpp`): `remote_supported()`, `remote_ready()`, `remote_call(call, args, data,
timeout)` with the answer `remote_answered`, and `remote_events` for what the other computer sends by itself. The
window never opens a connection and holds no credential. The messages are in `docs/plugin-api-reference.md`, "The other
computer". `FakePluginBackend` plays the plugin for the tests.

## Layout (width 960)
| Part | Content |
|---|---|
| Note | "Watch or control Studio on the other computer of your seat. Pair the two computers with the Remote plugin first. What you may do there is decided on that computer." |
| This computer | One line from the Plugins snapshot: "Remote plugin: <state>." then, if the plugin said so (`adapter.state`), "This computer waits for the other one at <address>." or "This computer is not waiting for the other one.", then "The plugin says: “<status>”" and, if it is not running, "It is not running, so this window cannot reach the other computer. Switch it on in Plugins." Button **Plugins...** |
| Other computer | "Not connected." or "Connecting..." or the status line: "Studio <version>, Pro edition, licence in force, up 2 h 3 min, sessions: 2". Button **Connect**, which becomes **Disconnect** |
| Result | One line for the last request: "Sent 2 bytes to “Lab A”.", "Made the port “Bench”.", "Removed “Lab B”.", "Linked “Lab A” and “Lab B”.", or the sentence of a failure |
| Ports | A table: Port, Kind, State, Received, Sent. Several rows can be selected |
| Control | A field for hex bytes (placeholder "48 65 6C 6C 6F") and **Send**, which needs one port selected. A field "Name of a new port" and **Make port**. **Remove port** (one selected, with a confirmation "Remove <name> on the other computer? Anything linked to it stops."). **Link ports** (exactly two selected) |
| Record | **Record on the other computer**, always off, tooltip "Not available in this build" |
| Traffic | The check box "Show the bytes of the traffic" |
| Log | A table: Time, Event, Port, What. At most 1000 rows. Under it, "<n> reports were left out to keep up." when the window or the other computer dropped any |

Connect asks `status`, then `ports.list` and `events.subscribe`. A change of the revision in a report asks `ports.list`
again, after a quarter of a second. Disconnect asks `events.unsubscribe` (and `traffic.unsubscribe` if it was on).

## Failures, in Studio's own words
The other computer's words are never shown as a sentence. The code decides the sentence:

| Code | Sentence |
|---|---|
| `forbidden` | "The other computer does not allow this. Change what it allows in the Remote plugin on that computer." |
| `unauthenticated` | "The other computer does not know this computer. Pair them again." |
| `unavailable` | "Studio on the other computer is not running." |
| `plugin_unavailable` | "The Remote plugin is not running on this computer." |
| `timeout` | "The other computer did not answer in time." |
| `refused` | "This computer is not paired to connect. Pair it with the other computer in the Remote plugin." |
| `unsupported` | "The other computer, or the plugin, does not do this." |
| `busy` | "Too many requests are waiting. Try again in a moment." |
| `not_found` | "The other computer has no such port or link any more." |
| `invalid_argument`, `bad_request` | "The other computer did not accept the request." |
| `conflict` | "The other computer already has something with that name." |
| `limit_exceeded` | "The other computer is at a limit and refused the request." |
| any other | "The request failed." |

## Degrading
| Missing | Then |
|---|---|
| The build cannot relay (`remote_supported()` is false) | "Not available in this build." Every button is off, Connect with the tooltip "Not available in this build" |
| The Remote plugin is not installed | "The Remote plugin is not installed. It is part of the Pro edition." Connect is off |
| The plugin is off or stopped | The state is named and Connect is off. A connection that was open drops back to "Not connected." |
| The other computer does not allow traffic bytes | The check box goes back to off and the result line says "does not allow this" |
| Recording | Not built in the gateway. The button is always off |

## Accessibility
Every control has an accessible name, a field has its own, the tables have names, the result line announces a change of
its text, every target is at least 28 px high, and the window works at 200 percent text and in both themes.

## Not in this spec
Recording on the other computer (the gateway has no `record.*` operations), removing a link, and a list of the links
(the reply has them and the window does not show them yet).
