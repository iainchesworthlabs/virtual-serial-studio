<!--
SPDX-License-Identifier: GPL-3.0-or-later
-->

# Overlay ports

`tracy/` is the upstream vcpkg `tracy` port 0.15.1, port-version 0 (vcpkg commit
`42b4d1e68`), with two extra features and one fixed option. It is newer than the port at the baseline
in `vcpkg.json`; the overlay takes precedence, so the version here is the one
that is built.

| Feature | Tracy option | Why |
|---|---|---|
| `manual-lifetime` | `TRACY_MANUAL_LIFETIME` | Nothing starts at load time. The profiler thread and its socket come into existence when the application calls `tracy::StartupProfiler`, which is how a release build stays dormant until someone asks for a profile. |
| `no-broadcast` | `TRACY_NO_BROADCAST` | The client never announces itself on the network. A profiler connects by address. |

The port always sets `TRACY_NO_CODE_TRANSFER`. Without it, a connected profiler can
read any file that the program can open and that is older than the program.

Nothing else differs. `vcpkg-configuration.json` at the root of the repository
points vcpkg at this directory. To move to another Tracy release, or when the
baseline passes the version here, copy the upstream port again and re-apply the
two features and the option.
