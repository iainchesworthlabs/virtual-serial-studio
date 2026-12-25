# Testing

The repository has unit, system, GUI, performance and fuzz suites. CTest runs all of them.

```bash
ctest --test-dir build --output-on-failure
./build/bin/vss_unit_tests --filter=hub --verbose
./build/bin/vss_unit_tests --list
```

`vss_unit_tests` and `vss_system_tests` take `--list`, `--verbose`, `--filter=TEXT`, `--exclude=TEXT`, `--repeat=N`,
`--junit=FILE` and `--tracy`. `--filter` and `--exclude` match part of a test's name, and you can give each one more than
once. `--list` prints the name of every selected case.

* **Unit.** These cases test bytes, control lines, serial settings, errors, the traffic log and the loopback. They also
  test the listening transport, RFC 2217 transports, the serial transport, endpoints and their reopening, and topology.
  They also cover events, delay and latency, buses, virtual ports, stable links and enumeration. More cases cover
  com0com parsing, permissions, capture, replay, responders and benchmarks. Others cover JSON documents, the driver
  set-up check, the control of profiling, the studio facade and the portable core of the Windows driver
  (`vsscom_core`). The cases for one operating system are in `tests/unit/platform/<os>/`. They are built only on that
  system.
* **System.** These cases use a real serial pair. On Windows the pair is a com0com pair. On other systems it is
  `VSS_LOOPBACK_A` and `VSS_LOOPBACK_B`. The pair carries data both ways. It survives an integrity transfer (256 KB over
  com0com, 8 KB elsewhere). It shares a port with listeners, drives the native control-line layer and rolls back a
  failed bridge. Live TCP, UDP and RFC 2217 peers exercise the network bridges. On Linux and macOS the `vport:` cases
  start `vss_cli` as a separate process. A case that needs the pair skips cleanly when none exists, unless
  `VSS_REQUIRE_LOOPBACK=1` is set. CI sets it on Linux and macOS, so a missing pair fails the job. Without the setting,
  the job tests less and does not say so. Those jobs create the pair with `tools/pty_loopback.py`. The script prints the
  two device paths. The physical backend therefore runs there.
* **Examples on the pages.** `test_system_doc_examples.cpp` reads the user guide, the scenario recipes and the pages
  they link to for commands. Each `vss_cli` example goes through the command line parser of `vss_cli`, and each option
  of a usage line must be an option of its command. Each command that `vss_cli --help` lists must be on the command
  line page. Each JSON setup and `respond` script goes through the reader that the program uses. A block that holds
  only a port or a link is read in a setup that the test makes around it. No port opens, so the examples that name
  `COM3` or a network address are checked on every system.
* **Half-duplex bus.** `test_bus_line.cpp` tests the model of the line with the times written in each case. The model
  has no clock. `test_hub_half_duplex.cpp` runs the model in a hub whose clock (`hub_options::clock`) the test moves by
  hand. A chunk leaves the wire when the test says. Neither file sleeps or depends on how fast the machine is. The two
  cases that use the steady clock check only that nothing arrives early. One case sends from several threads while a
  member is removed, for the sanitizer legs.
* **Wire timing.** `test_wire_timing.cpp` tests the wire time function, the pacer (`wire_pacer`) and the spin budget.
  Each case writes every time, and the spin budget test passes the time in. The file also tests the link in a hub on
  the steady clock. There it checks only lower bounds (a release is never early). `test_document.cpp` has the file round
  trip with the option absent, on, and refused on a bus. The lateness measurement is a bench case,
  `vss_timing_bench --filter="wire timing"`.
* **Polled bus.** One system case runs the whole bus scenario on every operating system, with no hardware. A recording
  replays a master. Two devices answer from scripts, and one of them is labelled as a real serial device. An RFC 2217
  client over loopback plays a device on another computer. All of them are on one shared bus. The case checks that each
  reply lands inside its window with margin, 200 ms for two devices and 450 ms for one. It also checks that no member
  hears itself. The case repeats a run whose times miss, up to 3 times. Another process that takes the CPU can spoil a
  time. The byte checks run every time.
* **GUI.** `gui_selftest` is the offscreen self-test. It also runs at 200 percent scale. There is one program for each
  area of the GUI: `gui_backend`, `gui_language`, `gui_theme`, `gui_shell`, `gui_simple`, `gui_panes`, `gui_topology`,
  `gui_advanced`, `gui_support`, `gui_dialogs`, `gui_flows` and `gui_updates`. The UI suite is also a GUI test. It is
  described [below](#the-ui-suite). These tests exist only when Qt is found. They run on `QT_QPA_PLATFORM=offscreen`.
  `gui_updates` drives the update service with a fake transport. It tests the real transport against a web server on the
  loopback address. No test asks the update server for anything.
* **Fuzz replays.** `fuzz_topology`, `fuzz_endpoint_uri`, `fuzz_agent_frame`, `fuzz_plugin_manifest`,
  `fuzz_plugin_message`, `fuzz_plugin_parameters`, `fuzz_rule_set`, `fuzz_control_message`, `fuzz_licence` and
  `fuzz_update_feed` replay the corpora once per build. See [Fuzzing](fuzzing.md).
* **Tools.** `headers` checks that every public header compiles on its own. `matrix_tools` tests the Python under
  `tools/matrix`. The `vm_*` tests check the PowerShell scripts of the [guest harness](vm-testing.md) against a stand-in
  for `vmrun`, so no virtual machine is needed. They are added only when PowerShell 7 is installed. On Windows,
  `gui_subsystem` checks that the GUI is a Windows-subsystem program, so it opens no console.
* **Performance.** These tests cover routing, event dispatch, JSON round-trips and mock writes. They are gated against
  `perf/floors.json`. See [Performance](#performance).
* **Profiling.** `VSS_TRACY=ON` instruments the pipeline with Tracy from vcpkg. CI captures a trace of a real socket and
  pseudo-terminal round trip. It exports the trace with `tracy-csvexport` and publishes the per-zone table. See
  [the profiling page](profiling.md).

## Coverage

Coverage uses LLVM profile instrumentation and is gated at **90% statements**
and **80% branches** of the libraries. CI runs it in the `Coverage` job, after a
merge to `develop`:

```bash
export CXX=clang++
cmake --preset linux-coverage
cmake --build --preset linux-coverage
mkdir -p build/linux-coverage/profiles
LLVM_PROFILE_FILE="$PWD/build/linux-coverage/profiles/%p-%m.profraw" \
  ./build/linux-coverage/bin/vss_unit_tests
LLVM_PROFILE_FILE="$PWD/build/linux-coverage/profiles/%p-%m.profraw" \
  ./build/linux-coverage/bin/vss_system_tests
python tools/coverage_report.py --build build/linux-coverage \
  --exclude libs/vss_testkit \
  --gate-exclude libs/vss_ports/src/vcom_driver.cpp \
  --min-lines 90 --min-branches 80
```

The measurement was on Windows 11 with clang-cl 23 and Debug. The result was **90.15% statements** and **82.28%
branches**. The report lists every file and marks the files outside the gated set. `vcom_driver.cpp` is outside the
gated set, because its detection path needs an installed Windows driver for a test.

### GUI coverage

The GUI (`apps/vss_gui`) has its own coverage job, `coverage-gui` in CI. It builds `linux-coverage-gui`. It runs every
instrumented GUI test program (the unit-level suites, `gui_journeys` and the UI suite) and `vss_gui --selftest`. It
reports on `apps/vss_gui` without the tests and the generated moc files.

To do the same by hand, use Windows with LLVM installed and run these commands. The `-B` option keeps the large build
off the repository drive.

```bash
cmake --preset windows-llvm-coverage-gui -B E:/vss-cov
cmake --build E:/vss-cov
mkdir E:/vss-cov/profiles
export LLVM_PROFILE_FILE="E:/vss-cov/profiles/%p-%m.profraw"
export QT_QPA_PLATFORM=offscreen VSS_UI_BUDGET_MS=1000000
for program in E:/vss-cov/bin/vss_gui_*_tests.exe; do "$program"; done
E:/vss-cov/bin/vss_gui.exe --selftest
python tools/coverage_report.py --build E:/vss-cov --include apps/vss_gui/ \
  --exclude tests/ --exclude moc_ --exclude mocs_compilation --exclude qrc_ \
  --objects E:/vss-cov/bin/vss_gui.exe E:/vss-cov/bin/vss_gui_*_tests.exe
```

`clang-cl` stops at `__uuidof` in `permissions_windows.cpp` under `-Werror`. For a local measurement, set
`CCC_OVERRIDE_OPTIONS=x-Werror`.

The standard is **90% of statements and 80% of branches**. The measurement was on Windows 11 with clang-cl and Debug,
for all GUI programs together. The result was **83.5% of statements and 68.9% of branches**. The CI gate is just below
that, at 80% and 65%, so a change cannot lose ground. The gate is raised as journeys are added.

At that measurement the largest gaps, by uncovered lines, were these:

* `shell_window.cpp` (the tray and background paths, drag and drop, window-state restore, rarely used menu paths)
* `topology_view.cpp` (wire-from-keyboard, loop note, rubber band, accessibility navigation)
* `json_validation.cpp`
* `engine_studio_backend.cpp` (driver-only paths)
* `job_form.cpp` (the network and bus variants)
* the setup check and permission dialogs (they act on the machine)
* `elevated_step.cpp` (it needs an elevated process)

## Performance

```bash
vss_perf --output=perf-results.json
python tools/perf_report.py perf-results.json --floors perf/floors.json
```

`vss_relay_bench` measures how long Studio holds a frame that it relays between a network serial server and a network
program. CTest does not run it. `--load=N` keeps the processors busy with N threads. `--viewer` reads the traffic log at
the same time. `--flood` shows how far the event dispatcher falls behind.

The release presets build `vss_perf` (`VSS_BUILD_PERF`). `--quick` skips the slower benchmarks. `vss_perf` runs the four
throughput benchmarks below. It also runs a micro-benchmark for each component and measures the cost of a Tracy zone.
See [Profiling](profiling.md#tests-and-benchmarks).

`perf/floors.json` holds a limit for each benchmark. A `min` is a rate that must not fall below it. A `max` is a cost
that must not rise above it. The floors are conservative, because shared runners are noisy. CI checks the floors in the
`Performance floors` job. The job runs in the merge queue when library code changes.

Indicative results (Windows 11, MSVC 19.51, x64, Release, `vss_perf`):

| Benchmark | Result |
|---|---|
| `hub_route` | ~2.4 GB/s |
| `event_dispatch` | ~1,230,000 events/s |
| `config_roundtrip` | ~2,850 documents/s (23 KB each) |
| `mock_write` | ~359 MB/s |

## Profiling

Tracy is compiled into Debug builds by default. You can also compile it into a Release build (`VSS_TRACY=ON`, or a
`*-tracy*` preset). It is dormant until you tell the program to profile. [The profiling page](profiling.md) has the
options, the zones, how to capture a trace and what CI checks. For the tests, run:

```bash
VSS_PROFILE=1 VSS_PROFILE_WAIT=30 ./build/linux-tracy-gui/bin/vss_unit_tests
```

Every test case runs in a zone with the name of the case. Set `VSS_PROFILE=1` on any test program to get the duration of
each test and the zones that it called. On `vss_unit_tests` and `vss_system_tests`, `--tracy` does the same.

## Sanitizers

Every CTest suite runs under a sanitizer at -O1 (/O1 on MSVC). This includes the GUI suites. The first finding fails the
run.

| Preset | Sanitizers | Runs | Where |
|---|---|---|---|
| `linux-asan-ubsan-gui` | AddressSanitizer, LeakSanitizer, UBSan | Everything: `unit`, `system`, `headers`, every `gui_*` suite, the fuzz replays | Pull request gate (Clang); nightly (GCC) |
| `linux-tsan-gui` | ThreadSanitizer | The same list | Gate when threading code changed, and every merge-queue entry (Clang); nightly |
| `windows-msvc-asan-gui` | AddressSanitizer | The same list | Nightly |

MSVC has no UBSan, ThreadSanitizer or LeakSanitizer. The plain presets (`linux-asan-ubsan`, `linux-tsan`,
`windows-msvc-asan`) build without the GUI and are the quick local check. A new test needs no change here, because the
presets run the whole of CTest. The GUI runs on `QT_QPA_PLATFORM=offscreen`.

```bash
cmake --preset linux-asan-ubsan-gui        # or linux-tsan-gui, windows-msvc-asan-gui
cmake --build --preset linux-asan-ubsan-gui
ASAN_OPTIONS=detect_leaks=1:strict_string_checks=1 UBSAN_OPTIONS=print_stacktrace=1 \
  ctest --preset linux-asan-ubsan-gui
TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1:ignore_noninstrumented_modules=1:suppressions=$PWD/tests/tsan.supp \
  ctest --preset linux-tsan-gui
```

Run the system tests with a serial pair, as CI does on Linux. `tools/pty_loopback.py` prints two device paths. Set
`VSS_LOOPBACK_A` and `VSS_LOOPBACK_B` to those paths, and set `VSS_REQUIRE_LOOPBACK=1`.

Use the pinned Qt (`.github/toolchain-versions.json`). A distribution Qt of another version can differ in what it
compiles. CMake can pick it up instead of the kit in `QT_ROOT_DIR`, unless you pass `-DQt6_DIR=<kit>/lib/cmake/Qt6`.

* **Timeouts.** A sanitizer build runs several times slower. The GUI self-test takes about 10 minutes under MSVC
  AddressSanitizer. `VSS_SANITIZER_TIMEOUT_FACTOR` (default 5) multiplies every test timeout in a sanitizer build. The
  timing tests (`system: a polled bus ...`) measure real replies, so run them on an idle machine.
* **Qt and ThreadSanitizer.** Qt comes as a prebuilt kit that is not instrumented. Its locks and queues use futexes and
  atomics that ThreadSanitizer cannot see. Without help, ThreadSanitizer reports races between Qt's own allocations in
  its thread pool. It also reports races in events that a worker posts to the GUI thread through a queued connection.
  Qt orders these events correctly. `ignore_noninstrumented_modules=1` makes ThreadSanitizer ignore the accesses made
  inside Qt. It keeps checking every access that the code of this project makes. A race between the hub or endpoint
  threads and the GUI thread in our own code is reported. A deliberate race in a small program still fails under the
  same setting.
* **Leak suppression.** `tests/lsan.supp` (passed as `LSAN_OPTIONS` in the ASan jobs) has one entry. The entry is for
  fontconfig. It keeps the bundled fonts that Qt's `addApplicationFont` gives it until exit.
* **Suppressions.** `tests/tsan.supp` (passed as `suppressions=` in the CI jobs) has one entry. It is for the
  constructor of Qt's `QCallableObject` slot object. A worker builds the object for a queued call, and the GUI thread
  runs it. The header template is compiled into our code, so it is instrumented. The queue lock that orders the two is
  inside Qt. The entry matches only that constructor and not the lambda bodies. A race on the data that a queued lambda
  touches is therefore still reported. Add an entry only with a reason that holds for every report that it can match.

## Static analysis

Five analysers read the source and do not run it. Each has one local command, `tools/analyze.py`, that CI runs too, so a
clean local run is a clean job. They cover the libraries, the command line tool, the Qt GUI, the tests and the
workflows.

| Analyser | Looks for | Local command | Runs in CI |
|---|---|---|---|
| clang-tidy | bugprone, concurrency, performance, portability, misc and clang-analyzer defects, and the naming rules | `python tools/analyze.py clang-tidy` | `static-analysis.yml` runs changed files on a pull request and everything nightly |
| cppcheck | warnings, performance and portability | `python tools/analyze.py cppcheck` | `static-analysis.yml`, as clang-tidy |
| MSVC `/analyze` (PREfast) | defects specific to the MSVC build | `python tools/analyze.py msvc` | `msvc-analysis.yml`, nightly |
| zizmor | workflow injection, unpinned actions, excess permissions | `python tools/analyze.py zizmor` | `ci.yml` gates on it. `static-analysis.yml` uploads it |
| CodeQL (C++, Python, Actions) | security and quality queries | not run locally | `codeql.yml`, nightly |

```bash
cmake --preset linux-debug-gui                  # windows-msvc-debug-gui elsewhere
cmake --build --preset linux-debug-gui          # the GUI includes generated headers
python tools/analyze.py clang-tidy cppcheck zizmor
python tools/analyze.py clang-tidy --changed    # only the files changed since origin/develop
python tools/analyze.py msvc                    # Windows; needs Visual Studio
python tools/analyze.py all                     # everything this machine can run
```

`clang-tidy` and `cppcheck` read the `compile_commands.json` of the newest tree under `build/`, or the tree that
`--build` names. Build a `*-gui` preset first, so the GUI and the tests are in it. A tool that is not installed is a SKIP
in `all`. It is a failure when you name it.

Install the tools as follows:

* Install clang-tidy with LLVM.
* Install cppcheck with `winget install Cppcheck.Cppcheck` or `apt install cppcheck`.
* Install zizmor with `python -m pip install -r requirements/zizmor.txt`.

On Windows the script loads the Visual Studio environment itself.

`msvc` configures the `windows-msvc-analysis` preset and builds it. The preset is the Debug GUI build with `/analyze`
and the `NativeRecommendedRules` rule set. `msvc` then reads the `.sarif` file that each compile leaves beside its
object file. Analysis warnings do not stop that build. CI uses Microsoft's `msvc-code-analysis-action` with the same
rule set over the same sources.

Every run writes `build/analysis/<analyser>.sarif`. CI uploads the same files to GitHub code scanning. A finding is then
an alert under Security > Code scanning (tools `clang-tidy`, `cppcheck`, `zizmor`, `PREfast` and `CodeQL`). For a pull
request, a finding is also an annotation on the changed line.

None of these jobs is a required check. Fix a finding, or dismiss it in code scanning with a reason. A nightly failure on
`develop` also opens one `nightly-analysis` issue.

The clang-tidy check set is the `CLANG_TIDY_CHECKS` constant in `tools/analyze.py`, and the naming rules are in
`.clang-tidy`. These five checks are left out on purpose:

* `misc-const-correctness` asks for `const` on almost every local. It is style and not a defect.
* `performance-enum-size` asks for narrower enum bases. The gain is a few bytes.
* `bugprone-unused-return-value` flags the `error_code` out-parameter calls that
  ignore a result on purpose (`non_blocking(true, ignored)`).
* `bugprone-signed-bitwise` flags the POSIX flag macros (`O_RDWR | O_NOCTTY`,
  termios bits) and byte arithmetic that C++ promotes to `int`. Neither can be
  written another way.
* `portability-avoid-pragma-once` asks for include guards. The project standard
  allows `#pragma once` and counts every guard against the ratchet in
  `tools/preprocessor-baseline.json`.

`CLANG_TIDY_CHECKS` also turns off `bugprone-easily-swappable-parameters`,
`concurrency-mt-unsafe`, `misc-include-cleaner`,
`misc-non-private-member-variables-in-classes` and `misc-no-recursion`.

CI pins a newer LLVM than most machines have (`.github/toolchain-versions.json`). CI also builds on Linux. It can report
checks and platform code that a local run does not see, such as `performance-use-std-move` or the POSIX permission code.
The nightly run and the pull request job are the reference.

Fix a finding in the code. A suppression (`// NOLINT(check)` or
`// cppcheck-suppress id`) names the check and carries the reason on the same
line.

## Fuzzing

The topology and endpoint URI parsers and the decoders of the agent's protocol
and of the control API are fuzzed. CTest replays their corpora in every build. See [Fuzzing](fuzzing.md) for the
libFuzzer targets and for where CI runs them.

## The UI suite

The UI suite drives the real main window with simulated input and nothing else. QTest sends mouse clicks, key presses,
drags, context-menu events and drops to the widgets. The suite answers the dialogs that they open in the same way. It
checks what a person sees (the Simple page, the Ports dock, the canvas, the Send and Monitor docks) and what the backend
holds. After each check it removes what it made.

The suite runs offscreen (`QT_QPA_PLATFORM=offscreen`) on the in-memory backend. A separate group runs on the real
engine. The suite uses the framework of the project (`tests/framework`). QTest supplies only the input.

```bash
ctest --preset linux-debug-gui-ui          # every UI test, one at a time
ctest --preset linux-debug-gui -R ui_edge  # one group
ctest --preset linux-debug-gui -LE ui-engine   # all but the real engine
./build/linux-debug-gui/bin/vss_gui_ui_tests --list
./build/linux-debug-gui/bin/vss_gui_ui_tests --verbose --filter="share my device"
```

`--filter` takes part of the name of a journey. You can give it more than once. Presets for the other platforms are
`macos-debug-gui-ui`, `windows-msvc-debug-gui-ui` and the `-release-gui-ui` forms. The older `gui_journeys` test (seven
journeys, named `journey: ...`) runs under the same label.

### The journeys

| Group (CTest, label) | Journeys | What they cover |
|---|---|---|
| `ui_simple`, `ui-simple` | One journey for each job of the Simple page. Give my program a serial port. Connect two programs. Use my device through a new port. Share my device with several programs. Try my device from this window. Let other computers use my device. Put several on one line. Send several into one. Let programs take turns. | Each journey starts at the window and chooses the tile. It fills the form and clicks Create. It checks the ports and links in the backend and on the setup page. It also checks them in the Ports dock and on the canvas, through the View menu. It removes the setup with Remove setup and its confirmation. |
| | Change a setup. Close one program of a shared device. See the data on a port. Check this PC is ready. Start from an example, then remove everything. A cancel leaves nothing behind. | Change and Apply. The Add a program and Close buttons of the setup page. The data box, the setup check and the templates dialog. Remove all, and every Cancel. |
| `ui_advanced`, `ui-advanced` | The toolbox offers every tile. Add a port, a fixture and a loopback. Add every bundle (pair, split, join, bus, switch, redirect, monitor, bench). Drop a tile to add it. Add from the canvas menu. | The toolbox, the Add sheet and its defaults, and the three ways to add |
| | Link and unlink ports when you drag a wire. Link selected ports from the selection menu. Drag nodes, and move them with the keyboard. Use the right-click menu of a node and of a link. | Wire chooser, loop refusal, a click on a line, Split from the selection menu, drag, arrow keys, Fit, zoom, Tidy layout, Reverse, Duplicate, Delete |
| | Send once and repeat from the Send dock. The Monitor shows traffic and can pause and clear. Undo and redo (menu, shortcut, after a delete). | A repeat stays on the port it started on when the selection changes. Pause, Resume, Clear |
| | Save a workspace, start over and reopen it. Attach a real device. Put a device on the network. Share a device with the wizard. Connect ports with the Connect dialog. Rename a port, change its settings and wire it. | File menu with Qt's file dialog, every flow dialog |
| | Every Simple job can be built by hand, and Simple knows it. | The same outcome by hand on the canvas is recognised as that job in Simple mode |
| `ui_edge`, `ui-edge`, and `ui_edge_200` | Cancel every dialog. Empty and duplicate names. A failing backend. Add many items. Links between every pair of port types. Rapid clicks. Small and large windows. Text at 200 percent. Both themes. Remove everything while a repeat runs. A status message does not draw over the counters. | `ui_edge_200` runs the group again with `QT_SCALE_FACTOR=2` |
| `ui_actions`, `ui-actions` | Every menu entry in Simple mode. Every menu entry in Advanced mode. Edit the setup as JSON and apply it. The JSON editor explains each kind of mistake. | The journey walks every enabled entry of every menu. It looks at each dialog that the entry opens. It tries the buttons, check boxes and lists of the dialog, but not those that remove, install or restart. It then closes the dialog. The JSON editor takes pasted text, validates it, formats it, reverts it and applies it. |
| `ui_setup`, `ui-setup` | The first screen names the missing piece and offers the set-up. A port that cannot be made says which piece it lacks. A refusal with nothing wrong in the set-up is in words, with details. A PC that is ready is not asked to set up. | There is one run for each state: no driver, no helper service, a stopped one, an old one, and one that refuses the user. The journey starts the window as a person starts the program. It reads the banner or the error. It chooses "Set up Virtual Serial Studio". The journey reads the dialog and closes it. It never runs the set-up, because the set-up shows a Windows permission prompt. |
| `ui_engine`, `ui-engine` | Link a loopback to a fixture and continue to work. Bytes cross a link and are counted. A repeat keeps the window responsive. Simple mode builds and removes a pair. Save, tear down and reopen a workspace. | These journeys use the real `vss::studio` and `EngineStudioBackend`. The hub threads, the event bridge and the GUI thread run together. Only in-process ports are used, so no driver or device is needed. The Simple journey skips itself when the Studio driver is installed, because it then makes real COM ports. |
| `ui_pro`, `ui-pro` | With no licence every Pro plugin waits for one. Importing a licence starts every Pro plugin without a restart, and importing it again changes nothing. A licence for one plugin starts that plugin only. A tampered licence is refused. | Built only with `VSS_UI_PRO_JOURNEYS=ON`, and skipped unless `VSS_UI_PRO_PLUGINS` names a folder of Pro plugins. The journeys use the real engine and the real plugin host. They copy each plugin and sign the copy with the published RFC 8032 test key. The host gets a key list that names that key as the official one. So the plugins are official to this program only. The licences are signed with the same key. The plugins must be built with `VSSPRO_TRUST_TEST_KEYS=ON` and packaged with `tools/package_plugin.py --allow-test-keys` in the Pro repository. CMake refuses the option in a packaged build. |

### Responsiveness

Every journey is also a responsiveness test. `Probe` (in `ui-tests/ui_harness`) records a beat before and after each
simulated input and from a timer while the event loop runs. A gap in which the GUI thread computed for longer than the
budget is a handler that blocked the window. A gap in which it waited for 10 times the budget is also such a handler.
The journey then fails at its end. It names each slow step with the time and the CPU time of the gap.

The plain budget applies only to computation. On a busy machine every wait grows. The budget judges the work of the
application itself. A long wait still fails. This is how a freeze on a lock shows.

A second thread ends a journey that stays in one step for 30 seconds (`VSS_UI_HANG_MS` changes it). The thread prints
the step. A freeze therefore fails with a name and not at the CTest timeout. A crash, an uncaught exception or a failed
debug assertion prints the journey and its steps in the same way.

Each journey has a budget in `apps/vss_gui/ui-tests/perf_budgets.json`. The default is 150 ms, unless the file lists an
entry for the journey. A journey that runs several cases and names each case after a colon shares the entry of the
journey. The budget is for a release build. CMake multiplies it by 12 for a debug build, by 6 under AddressSanitizer, by
25 under ThreadSanitizer and by 60 for a coverage build (`VSS_UI_BUDGET_SCALE`).

On an Intel Mac CMake multiplies the number by 3 again. The CI runners for it are about twice as slow as the machine
that set the table.

`VSS_UI_BUDGET_MS` replaces the table with one number. `VSS_UI_BUDGETS_FILE` names another table. `VSS_UI_TRACE=1` prints
each step as it starts. `VSS_UI_PERF_REPORT=file.csv` appends a line for each journey (time, steps, worst wall and CPU
time of the GUI thread, budget). CI prints these lines as a table in the job summary.

The table is a ratchet. A journey that is slower than its entry fails. Lower an entry when the application gets faster.
Never raise an entry to make a journey pass.

A step that handles many items at once declares it with `allow_bulk(items)`. An example is a step that deletes 50 ports
or restyles every widget for a theme. The step gets a quarter of the budget more for each item. A step that hands the
thread to the operating system on purpose uses `tolerate(true)`. An example is Qt's file dialog when it lists the
drives.

### When a journey fails

The output lists the steps that the journey took. The harness writes a PNG of the window to `ui-test-failures` in the
build directory (`VSS_UI_FAILURE_DIR` changes it). If a dialog is open on top, the harness writes a PNG of the dialog
too. The PNGs are not committed. CI keeps them as the `ui-test-failures` artifact for 14 days.

Mark a known failure with `expect_failure("reason", body)`. It reports the failure as `[XFAIL]`. It fails the journey on
the day that the known failure stops, so remove the marker with the fix. A test is never disabled.

### Running them

Run GUI tests alone. CTest's `RUN_SERIAL` makes CTest run no other test beside a UI test. A second `ctest` or
an IDE test run next to it is still a second process.

Each test program keeps its `QSettings` in a directory of its own process (`tests/framework/qt_settings.hpp`, used by
every GUI test program). Two programs therefore no longer clear the saved mode and recent files of each other. This
once left a window that waited for the "save changes?" prompt of another test.

Windows still shares the clipboard, the recent places of the file dialogs and the window station. On Windows, run the
tests with no other work on the machine.

CI runs the groups with `ctest --preset linux-release-gui-ui` in the `Qt GUI (offscreen self-test)` job. The sanitizer
jobs run them too. The groups take about 2 to 5 minutes together on a release build. They take more on a busy machine,
and about 10 times that in a debug build. The job summary of the `gui` leg lists every journey.

