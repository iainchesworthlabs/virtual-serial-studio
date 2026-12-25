# Platforms and the test matrix

Virtual Serial Studio is built and tested on three operating systems. A test that cannot run reports `not_run`, never
`pass`. This page lists:

- The cells that are tested.
- What each test proves.
- How to run a cell.
- The last result of each cell.

## Cells

| Cell | Kind | Runs |
|---|---|---|
| `ubuntu-24.04`, `ubuntu-26.04` | hosted runner | every night, on request, and on a pull request that changes the matrix |
| `windows-2025` | hosted runner | the same |
| `macos-15`, `macos-26` (Apple silicon), `macos-15-intel`, `macos-26-intel` | hosted runner | the same |
| `VSS - Windows 10`, `VSS - Windows 11` | VMware guest on the owner's machine | on request, with the driver |
| `VSS - Ubuntu 26.04` | VMware guest on the owner's machine | on request |
| `wsl-debian` | WSL2 Debian on the owner's machine | during development |

The build uses the toolchains that `.github/toolchain-versions.json` pins. These are GCC 16 on Linux, except for the
`ubuntu-24.04` cell, which uses the GCC 13 of that system as the release packages do. They are MSVC (toolset
14.51) on Windows and Qt 6.12.0 for the GUI. The build on macOS uses the Apple Clang that the runner carries.
[Continuous integration](ci.md) describes the pull request gate and the other legs of `ci.yml`.

The workflow `.github/workflows/platform-matrix.yml` runs the hosted cells. [`vm-testing.md`](vm-testing.md) describes
the guests. A hosted macOS or Windows cell proves the build and the tests on a real installation of that system. It
does not prove that anyone saw the program on a real display.

## Tests

| Id | What it proves |
|---|---|
| T1 | The `ctest` suites (unit, system, GUI) pass. On Linux and macOS the system tests use a pseudo terminal pair from `tools/pty_loopback.py`. |
| T2 | A separate process opens two virtual ports and exchanges 4 KB each way, in order, through the hub. |
| T3 | Studio loads a split topology (one device, two listeners) and a join topology (two publishers, one device) from JSON. Both route every byte, and the bytes of each publisher stay in order. |
| T4 | `vss_cli selftest` passes. |
| T5 | `vss_gui --selftest` passes on the offscreen platform. |
| T6 | The main window renders in the light and the dark theme (`vss_gui --screenshot`). The images are artifacts for a person to look at. The project never commits them. |
| T7 | What the system and common tools show for a virtual port: the device node and its mode, `stty`, `/proc/tty/drivers` or `ioreg`, and pyserial's port list. These are recorded observations. |
| T8 | `vss_cli vport` makes two stable links that carry 1 KB each way. A second `vport` is refused the names that a running one holds. Links that a killed process left are replaced. On SIGTERM, `vport` removes the links and exits 0. |
| T9 | The test unpacks a release archive (`--package`) with no build environment. `vss_cli selftest` and `vss_gui --version` run from it. On Linux, the system must find every library that the GUI links to. The GUI starts under Xvfb when the machine has no display. A cell with no package skips T9. |
| T10 | `vss_cli bench` moves 4 MB over a pseudo terminal pair. The throughput is recorded. The floor is set after three runs agree. |
| T11 | An experiment with a kernel serial gadget in the Ubuntu guest. |

Windows cells skip T2, T3, T7, T8 and T10, which need pseudo terminals. The Windows guests run them against the driver
when it exists.

## Running a cell

```bash
cmake --preset linux-release-gui && cmake --build --preset linux-release-gui
ctest --preset linux-release-gui
python3 tools/matrix/run_cell.py --cell my-machine --build-dir build/linux-release-gui --out out
python3 tools/matrix/merge_results.py out --check
```

`run_cell.py` writes `result-<cell>.json` and one log per test into `out`. The JSON has one record for each test with
`pass`, `fail`, `skip` or `not_run`. It also has an `observations` object with what T7 and T10 measured.
`merge_results.py` prints the table below. With `--check`, it exits with 1 when any applicable test failed or did not
run.

## Last results

The last run recorded on this page is [run 42024525324](https://github.com/iainchesworthlabs/virtual-serial-studio/actions/runs/42024525324), on commit `f249d31` of the guest-cell pull request, on 2026-11-05. Every cell passed every applicable test, including T8 and T9. The macOS cells ran T5 and T6 again. The GUI changed to an application bundle. The runner did not find it until that run.

The table below is that run, with the guest cells of the same day. Nobody updated the table after that day.

The run list of the workflow for `develop` shows 19 runs from 2026-11-05 to 2026-11-19 (read on 2026-11-20). Six succeeded: a scheduled run and a manual run on each of 9, 12 and 15 November. Thirteen failed, among them the scheduled runs of 16, 17, 18 and 19 November. This page does not say why they failed. The run list of `platform-matrix.yml` has the current state and the logs.

| Cell | System | T1 | T2 | T3 | T4 | T5 | T6 | T7 | T8 | T9 | T10 | T11 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| `ubuntu-24.04` | Linux 7.0 (Azure), glibc | pass | pass | pass | pass | pass | pass | pass | pass | pass | 76.9 MB/s | skip |
| `ubuntu-26.04` | Linux 7.0 (Azure), glibc | pass | pass | pass | pass | pass | pass | pass | pass | pass | 76.9 MB/s | skip |
| `windows-2025` | Windows Server 2025 (10.0.26100) | pass | skip | skip | pass | pass | pass | skip | skip | pass | skip | skip |
| `macos-15` | macOS 15.8, Apple silicon | pass | pass | pass | pass | pass | pass | pass | pass | pass | 5.4 MB/s | skip |
| `macos-26` | macOS 26.6, Apple silicon | pass | pass | pass | pass | pass | pass | pass | pass | pass | 4.9 MB/s | skip |
| `macos-15-intel` | macOS 15.7, Intel | pass | pass | pass | pass | pass | pass | pass | pass | pass | 2.4 MB/s | skip |
| `macos-26-intel` | macOS 26.6, Intel | pass | pass | pass | pass | pass | pass | pass | pass | pass | 2.9 MB/s | skip |
| `VSS - Ubuntu 26.04` (guest) | Ubuntu 26.04, Linux 7.0.0-42-generic | pass | pass | pass | pass | pass | pass | pass | pass | pass | 27.2 MB/s | pass |
| `VSS - Windows 11` (guest) | Windows 11 Pro 10.0.26200 | pass | skip | skip | pass | pass | pass | skip | skip | pass | skip | skip |
| `VSS - Windows 10` (guest) | Windows 10 Pro 10.0.19045 | pass | skip | skip | pass | pass | pass | skip | skip | pass | skip | skip |

What these runs showed:

- T9 found that the Linux package carries only the `xcb` Qt plugin. That plugin needs `libxcb-cursor0` and other xcb libraries from the system. On a machine without them, `vss_gui` stops at start. `releasing.md` lists the libraries.
- The macOS GUI is an application bundle (`vss_gui.app`), and the runner now looks inside it.
- macOS refuses 921600 baud on a pseudo terminal, so T10 asks for 115200.
- Studio takes line rates up to 12000000 baud. The system and the device decide what is possible. For example, macOS refuses 921600 on a pseudo terminal, and a USB serial adapter or an RFC 2217 server can stop at a lower rate. Studio reports a refused rate when it applies the rate.
- On macOS, while a studio pseudo terminal exists, `ls /dev/cu.* /dev/tty.*` finds nothing and `ioreg -c IOSerialBSDClient` is empty. Also pyserial lists no port. Programs that list ports through IOKit do not see the pseudo terminal. On Linux, pyserial lists the 32 `ttyS` nodes of the runner, and it does not list the studio pseudo terminal. A kernel serial port (T11, `ttyACM0`) is in the list of pyserial.
- Pseudo terminal throughput on the Intel macOS runners is 2 to 4 times lower than on Apple silicon. For this reason, T10 records the rate and sets no floor yet.

## The guest cells

The guest rows ran on 2026-11-05 on `develop` at `dbf0c75`, with the changes of the guest-cell pull request. Each row ran from the `clean` snapshot, and the tests ran inside the guest. `tools/vm/guest-cell.ps1` ran them. [`vm-testing.md`](vm-testing.md) says how.

The programs were built outside the guests. The Linux program was built in WSL Debian with GCC 13. The Windows program was built on the owner's machine with MSVC and Qt 6.12.0. Both were copied in with their Qt libraries. A guest cell therefore proves that the build runs and passes on that system. It does not prove that the guest can build it.

T9 ran the unsigned package from the dry run of the Release workflow (run 41937590004) for that system. All 26 `ctest` suites passed on the Windows guests, and all 21 passed on Ubuntu (which has no `vm_*` tests).

- **T11 runs on the Ubuntu guest.** The stock kernel has no `dummy_hcd`. It has `usbip-vudc`, a virtual USB device controller, and `vhci-hcd`. With `g_serial` and `usbipd --device`, they give a kernel serial pair. The pair is `/dev/ttyACM0` on the host side and `/dev/ttyGS0` on the gadget side. The test checks 1 KB each way, and `vss_cli bench` moves 1 MB between them at 3.8 MB/s. pyserial lists `ttyACM0`. It does not list a studio pseudo terminal.
- **The driver tests are not a matrix cell.** `drivers/windows/test` runs on the same guests through `guest-cell.ps1 -DriverBundle`. [`drivers/windows/README.md`](https://github.com/iainchesworthlabs/virtual-serial-studio/blob/develop/drivers/windows/README.md) has the state of each driver test.
- A guest needs more than the program. The Ubuntu guest needed `cmake` for `ctest`, the OpenGL, EGL and fontconfig libraries for Qt, and Xvfb with the xcb libraries for T9. The Windows guests needed the `offscreen` platform plugin (`windeployqt` ships only `windows`) and PowerShell 7 for the `vm_*` suites. They also needed the build drive path, because some GUI tests read source files through the absolute path that they were built with.
- On the Windows guests, the cell also takes a screenshot of the program on the desktop of the guest. A scheduled task starts the program in the session of the logged-on user. It runs on both guests. On the 1024 by 768 screen of the guests, the main window is taller than the screen. The status bar and the Simple and Advanced switch are below the edge of the screen. The toolbar shows icons without their text labels. The 1280 by 800 offscreen images do not show these effects.
- Some GUI tests wait a fixed few milliseconds for an event. They can miss the event on a slow guest. Windows 10 (two virtual CPUs) failed `gui_dialogs`, `gui_backend` and a timed-out `matrix_tools` on different runs while the host was busy. It passed on a quiet host. The guest scripts and the hosted matrix cells rerun a failed suite once. The T1 detail names the suites each pass found, and the run summary says when a cell passed only on the second attempt. A suite that fails twice still fails the cell.
- Each guest cell returns the GUI test gallery (every window and dialog, in both themes and at the compact size). The gallery is for review and for the user guide. The project does not commit it.

## macOS

Only GitHub-hosted macOS runners compile and test the macOS build (macOS 15 and 26, Apple silicon and Intel). These items are not done:

- Nobody ran the build on a Mac that anyone looks at.
- Nobody saw the graphical interface on a real display.
- The application bundle is not signed or notarised (`SIGN_MACOS` is `false`, and nobody ran `tools/macos/sign-and-notarize.sh` on a Mac).
- Nobody checked the behaviour of Gatekeeper.
- Nobody tried a third-party serial program against a macOS virtual port.

Virtual ports on macOS are pseudo terminals (`/dev/ttysNNN`). Programs that list ports through IOKit do not show them.

## Windows

Virtual ports on Windows need a driver: `vsscom` (kernel mode) or `vsscom_um` (user mode, with its helper service). Until you install one, `auto` falls back to com0com if it is present. Otherwise it falls back to an in-process loopback device. Studio checks the setup and offers to install the driver. See [`windows-com-driver.md`](windows-com-driver.md).

### Prompts Windows shows that the program did not ask for

A UAC window that appears while the tests run is not a request from the tests for
administrator rights. Windows Firewall shows the prompt when a program starts to listen
on every network address and has no rule yet. When you press **Allow access**, Windows
needs administrator approval. That approval is the UAC window.

The system tests and the performance suite listen on the loopback address only. The
firewall never asks about that address. A test must keep to that. Bind a test server to
`127.0.0.1`, never to the wildcard address.

Every program that the project builds on Windows carries an application manifest with
`requestedExecutionLevel asInvoker` (`cmake/windows/vss.manifest`, which
`cmake/VssWindowsResources.cmake` attaches). Without a manifest, Windows decides from the file
name and the version strings whether to treat a program as an installer. With the
manifest, Windows does not guess. The unit tests read the manifest of the test
program itself.

The earlier prompts left firewall rules behind, one for each build folder and
protocol, with the name of the program. The rules are harmless, but a machine that ran the
tests from many build folders has dozens of them. To remove them, use one of these ways:

- Use the Windows Defender Firewall with Advanced Security console. Open **Inbound Rules**, sort by name and delete the
  `vss_system_tests` rules.
- Use an administrator PowerShell. The command is below.

```powershell
Get-NetFirewallRule -DisplayName vss_system_tests | Remove-NetFirewallRule
```

Check the list first with `Get-NetFirewallRule -DisplayName vss_system_tests`.
Studio never adds, changes or removes a firewall rule by itself.

### Elevation and Windows Firewall

The GUI and `vss_cli permissions` share the permissions layer (`libs/vss_ports`, `vss/ports/permissions.hpp`).
`observe()` reads the host: the process token with
`GetTokenInformation`, and Windows Firewall through `INetFwPolicy2` (read only).
`evaluate()` turns that into facts with reason codes. It is plain code, so the
tests inject observations and check every outcome on every system. A platform that
cannot be asked answers `unknown`, and the Setup check shows "Not checked yet".

- **Administrator.** Three cases are different facts: an elevated account, an
  administrator account that did not elevate (a filtered token), and a standard
  user. Windows asks for consent in the second case and for a password in the third.
- **One privileged step, in its own process.** Studio never runs elevated to do
  one thing. `vss_cli permissions firewall-allow` makes the firewall rule. Studio
  starts it with the `runas` verb, so Windows shows its own prompt. The helper
  validates its arguments: one port, one protocol, and the local subnet unless the caller
  said otherwise, never every network. It refuses a program that is not `vss_gui.exe`,
  `vss_cli.exe` or `vss_agent.exe` in its own folder. It replaces only a rule with its own name.
  The prompt shows the name and the publisher of the helper. A release that is signed in `test` mode, as 1.0.0 is,
  reads "Unknown publisher" on some machines. These machines do not trust the CA of the owner (see
  [the Windows driver notes](windows-com-driver.md#signing-the-studios-windows-programs)).
- **Reading the rules.** An inbound rule decides a listener when it meets four
  conditions. It is enabled. It names the program (or no program). It covers the
  protocol and the port. It applies to a network that the computer is on now. A block
  rule wins. "Block all incoming connections" overrides every rule, and Studio reports
  it as such. Studio skips rules for a service.
- **Capability.** `capabilities::firewall_rule` is true where the platform has the
  step. Without it, or without `vss_cli` beside the program, the dialog explains
  the problem and shows the command. The button then reads "Not available in this build".

These items are not run on a real machine:

- The add and the remove of the rule in a Windows guest.
- The UAC prompt for a standard user.
- A machine that is joined to a domain with policy-managed rules.

A check never changes the firewall of the machine that the tests run on. Unit tests
of the rule text, the argument round trip and the refusals of the helper cover the step
itself.

### Serial access, confinement and the firewall on Linux

The same permissions layer reads what an ordinary user can read:

- The groups of the process.
- `stat` and `access(2)` of each serial device.
- `/proc/self/attr/current` (an AppArmor profile or an SELinux context).
- `/sys/fs/selinux/enforce`.
- `FLATPAK_ID` and `SNAP_NAME`.
- `/etc/ufw/ufw.conf`.
- The presence of `/run/firewalld.pid`.

`access(2)` answers for the file mode only. This makes a policy denial recognisable.
If the mode allows a device and an open was refused, the cause is AppArmor, SELinux or a
sandbox. The fact says so, with the fix for the one that is in force.

- **One privileged step.** To put the user in the serial group, Studio runs
  `pkexec usermod -aG <group> <user>`. Studio starts it with `posix_spawn` after the user
  presses the button. polkit's agent shows the command that it is asked to run. The step
  names only the current user and only `dialout`, `uucp`, `tty` or `lock`.
- **Limits.** A bare label such as `kernel` (WSL) is not an AppArmor profile.
  Firewall rules need root, so without `ufw` or `firewalld` the fact is `unknown`.
  Studio cannot ask in advance whether a polkit agent runs. It reports a declined or
  missing prompt afterwards.
- **Capability.** `capabilities::serial_group_step` is true where `pkexec` and
  `usermod` are installed. Otherwise the dialog only explains the problem and shows the command.

These items ran so far:

- The Linux part of the library, compiled with GCC 14 and
  `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`.
- The unit tests of that part.
- A read-only probe in a Debian WSL distribution. It found `/dev/ttyS0` owned by
  `dialout` with the user outside the group, and it printed the exact command.

These items did not run:

- The polkit prompt and the group change (they change the account).
- AppArmor and SELinux denials on real profiles.
- A Flatpak or Snap build.

These items need the Ubuntu guest of [Testing in the VSS guests](vm-testing.md) and a Fedora guest.

### The Application Firewall, Local Network and the sandbox on macOS

The permissions layer reads these items:

- `stat` and `access(2)` of each serial device.
- The `APP_SANDBOX_CONTAINER_ID` that the App Sandbox sets.
- The Darwin release from `uname` (24 is macOS 15, where the Local Network permission starts).
- Only when a listener is open to other computers: `socketfilterfw --getglobalstate` and
  `--getblockall`. Studio runs them with a small fixed environment and a limit of 3 seconds
  (`capture_command` in `src/platform/posix/permissions_posix.hpp`).

`parse_alf_global_state` and `parse_alf_block_all` parse the output. They leave a state
unknown when the text is not what macOS prints.

- **No step.** The firewall answer is in the prompt that macOS shows. The fix for
  "Don't Allow" is two `sudo socketfilterfw` commands that the user runs. Studio
  does not run them, so there is no capability flag to gate.
- **Local Network** has no query. Studio reports it as information from macOS 15 only,
  and only when a listener is open to other computers. The `Info.plist` of the bundle
  (`apps/vss_gui/macos/Info.plist.in`) carries `NSLocalNetworkUsageDescription`.
  Without it, macOS refuses the request without a prompt.
- **Release.** `apps/vss_gui/macos/vss_gui.entitlements` is the hardened-runtime
  entitlements file for the notarised release. It is empty on purpose, because Studio needs
  no exception (no JIT, no unsigned memory, no foreign libraries). A sandboxed build
  starts from `vss_gui.sandbox.entitlements`. `tools/macos/sign-and-notarize.sh` signs
  the inner parts first and the outer parts last, notarises and staples. See [Releasing](releasing.md).

Nothing ran on a Mac. These checks ran elsewhere:

- GCC 14 compiled the macOS file against a stand-in for `mach-o/dyld.h`.
- Tests ran the parsing with the text that macOS prints.
- Tests ran the shared command runner on Linux.
- CMake expanded the `Info.plist` template, and the test read it back as a property list.

The Application Firewall query, the prompts, signing and notarisation need a Mac with an Apple Developer ID.
