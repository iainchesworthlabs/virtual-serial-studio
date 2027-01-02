# Building

The requirements are:

- CMake 3.21+
- A **C++23** compiler
- Boost 1.88+ headers
- git
- Python 3 (for the scripts under `tools/`)

CI builds with the versions that `.github/toolchain-versions.json` pins. These are GCC 16,
Clang 23, MSVC 19.51 (toolset 14.51) and Qt 6.12. The Linux release packages are built with the GCC 13 of
Ubuntu 24.04, so that they run there.
CMake fetches [Boost.VirtualSerial](https://github.com/iainchesworthlabs/virtual-serial) at a release tag.

Qt 6 is optional. Only the GUI needs it. CMake looks for Qt first through the config package of Qt.
Then it looks in `VSS_QT_ROOT`, `ICL_QT_ROOT`, `QT_ROOT_DIR`, `QTDIR` and the usual install locations.
If CMake cannot find Qt, the `*-gui` presets stop with an error. They do not build the CLI alone without a message.

The GUI needs Qt 6.11 or newer with Widgets, Svg, Network, Qt Canvas Painter and the Linguist
tools. The GUI test programs also need Qt Test.

```bash
# Boost headers, if you do not already have them
python tools/fetch_boost.py --dest .cache/boost-root

cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DVSS_BOOST_ROOT="$PWD/.cache/boost-root" \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/6.12.1/msvc2022_64   # optional; Qt is auto-detected

cmake --build build
ctest --test-dir build --output-on-failure
```

On Windows, configure and build from a Visual Studio developer prompt
(`vcvars64.bat`), so that CMake can find `cl.exe`. CMake finds the Boost headers in this order:
`VSS_BOOST_ROOT`, then the `BOOST_ROOT` and `BOOST_INCLUDEDIR` environment
variables, then an installed Boost. To build against a local checkout
of the library, set `VSS_VIRTUAL_SERIAL_DIR` to it, for example in a
`CMakeUserPresets.json` (Git ignores that file). `VSS_FETCH_VIRTUAL_SERIAL`,
`VSS_VIRTUAL_SERIAL_GIT_REPO` and `VSS_VIRTUAL_SERIAL_GIT_TAG` control the
fetched release.

The options are:

- `VSS_BUILD_TESTS`
- `VSS_BUILD_GUI`
- `VSS_GUI_REQUIRED`
- `VSS_BUILD_TOOLS`
- `VSS_BUILD_PERF`
- `VSS_BUILD_PLUGINS` (the plugins in `plugins/`; on when the tests are)
- `VSS_OFFICIAL_PLUGINS` (off; gives the plugins the ids that need the official signature, for a release)
- `VSS_STUDIO_PLUGINS_DIR` (a folder of finished plugins to put in the packages; empty)
- `VSS_TRACY`
- `VSS_COVERAGE`
- `VSS_INSTALL`
- `VSS_PACKAGE`
- `VSS_PACKAGE_PRERELEASE`
- `VSS_UI_PRO_JOURNEYS` (the UI journeys of the Pro plugins; they trust the test key, see `docs/testing.md`)
- `ICL_SANITIZERS` (a `-fsanitize=` list such as `address,undefined` or `thread`)
- `ICL_ENABLE_FUZZING`

CMake stops with an error if you combine `ICL_SANITIZERS` with `VSS_COVERAGE` or `VSS_TRACY`. It also stops if you
combine `ICL_ENABLE_FUZZING` with any of the three, or `VSS_UI_PRO_JOURNEYS` with `VSS_PACKAGE`. Use a separate build directory for
each. The presets below set the options.

`CMakePresets.json` provides:

| Preset | What it builds |
|---|---|
| `linux-debug`, `linux-release`, `macos-debug`, `macos-release`, `windows-msvc-debug`, `windows-msvc-release` | Tests and tools, no GUI. The release presets also build the performance suite |
| the same names with `-gui` | The same plus the GUI. The preset **fails** if CMake cannot find Qt |
| `linux-coverage`, `macos-coverage`, `windows-llvm-coverage` | Instrumented libraries (Clang, LLVM profiles), no GUI |
| `linux-coverage-gui`, `windows-llvm-coverage-gui` | The same plus the GUI, for the GUI coverage measurement. The preset **fails** if CMake cannot find Qt. See [GUI coverage](testing.md#gui-coverage) |
| `linux-asan-ubsan`, `linux-tsan`, `windows-msvc-asan` | AddressSanitizer and UBSan, ThreadSanitizer, or MSVC AddressSanitizer, at -O1 (`ICL_SANITIZERS`). No GUI. MSVC has no UBSan or TSan |
| the same three with `-gui` | The same plus the GUI, so the GUI test suites also run under the sanitizer. The preset **fails** if CMake cannot find Qt. The pull request gate and the nightly run use these presets. See [Sanitizers](testing.md#sanitizers) |
| `linux-fuzz` | The libFuzzer targets with AddressSanitizer and UBSan at -O1 (Clang). No CLI. See [Fuzzing](fuzzing.md) |
| `windows-msvc-analysis` | The Debug GUI build with MSVC `/analyze` (PREfast). See [Static analysis](testing.md#static-analysis) |
| `linux-tracy`, `windows-msvc-tracy` | Release with Tracy compiled in but dormant. It builds only the performance suite, with no GUI, CLI or tests. It needs `VCPKG_ROOT` |
| `linux-tracy-gui`, `windows-msvc-tracy-gui` | The same plus the GUI, CLI and tests. It needs `VCPKG_ROOT` and Qt |

A preset exists only on the operating system that it names. Each preset builds in `build/<preset>`. The compiler is the
one in `CC` and `CXX`, or the platform default.

Every configure preset has a build preset of the same name. Test presets of the
same name exist for the debug, release, non-GUI coverage, sanitizer and fuzz
presets. The `*-gui-ui` test presets (`linux-debug-gui-ui`,
`windows-msvc-release-gui-ui` and so on) run only the UI journeys. See
[the UI suite](testing.md#the-ui-suite).

Set `VSS_QT_ROOT` (or `-DCMAKE_PREFIX_PATH=...`) only when the automatic search
picks the wrong kit. Otherwise you need no environment variable. `ICL_QT_ROOT`
is the per-machine setting that the other projects of the organisation share:

```bash
# Linux example
export VSS_QT_ROOT=$HOME/Qt/6.12.1/gcc_64
cmake --preset linux-release-gui
cmake --build --preset linux-release-gui
ctest --preset linux-release-gui

# Windows (from a vcvars64 prompt)
set VSS_QT_ROOT=C:\Qt\6.12.1\msvc2022_64
cmake --preset windows-msvc-release-gui
cmake --build --preset windows-msvc-release-gui
```

`VSS_QT_ROOT` is the directory that contains `lib/cmake/Qt6`. If it is unset and
Qt is not on `CMAKE_PREFIX_PATH`, the `*-gui` presets stop with an error that explains the problem.
`-DVSS_GUI_REQUIRED=OFF` restores the old "build the CLI only"
behaviour.

`VSS_TRACY` is on by default in Debug builds that you configure through the vcpkg
toolchain. It is off in Release. To profile a release binary, pass `-DVSS_TRACY=ON` (or use a `*-tracy*`
preset) to a Release build. Tracy comes from vcpkg, so the configure step needs the vcpkg toolchain file.
The `*-tracy*` presets take it from `VCPKG_ROOT`. [Profiling](profiling.md#building-it) explains how to switch
profiling on, what it costs and how to capture a trace.

## The version a build reports

About and `vss_gui --version` show one string, for example
`v1.0.0-beta.1+18.g7d42b4e.build.6083`. The string has these parts:

- The semantic version of the nearest release tag.
- The number of commits after that tag.
- `g` and the short commit.
- The CI run number.
- `.dirty`, when the tree was modified.

The string is what `git describe --long --dirty` says, written so that it is still a valid Semantic
Version. Everything after the plus sign is build metadata and does not change the order. So that
build is "1.0.0-beta.1" to anything that compares versions. `+18.g7d42b4e` separates two builds of that version.

`cmake/VssBuildStamp.cmake` calculates the string before every build. `cmake/VssVersion.cmake` writes
the string, and a generated source file carries it. A new commit shows without a reconfigure, and
no preprocessor definition is involved. The window, `vss_cli --version`, the diagnostic information
(`environment.txt` in a support bundle) and the manifests of the plugins all use this one form. The `manifest.json`
of the bundle keeps the plain semantic version in `studio_version`. A replay compares that field.

| Example | Means |
|---|---|
| `v1.0.0-beta.1+0.g1a2b3c4.build.6112` | The build is on the tag `v1.0.0-beta.1` |
| `v1.0.0-beta.1+18.g7d42b4e` | 18 commits after the tag, built outside CI |
| `v1.0.0-beta.1+18.g7d42b4e.dirty` | The same, and the tree differed from the commit |
| `v1.0.0-dev+g7d42b4e` | No tag was visible (a shallow CI clone), so the number of commits is not known. The string leaves it out |

| Part | Where it comes from |
|---|---|
| Version and tag | The tag of a tag build in GitHub Actions. If there is none, the nearest `v*` tag that git can see. If there is none, `<project version>-dev` (a shallow CI clone has no tags) |
| Commits after the tag | `git rev-list --count <tag>..HEAD`. None without a tag, or when the tag is not a version |
| Build number | `-DVSS_BUILD_NUMBER=`. If it is not set, the GitHub Actions run number. If there is none, no number |
| Commit | `GITHUB_SHA`. If it is not set, git `HEAD` (a pull request build is the merge commit) |
| Branch | The head branch of the pull request. If there is none, the branch that Actions built. If there is none, the checked-out branch. On a detached `HEAD`, the tag, or a branch that points at the commit |
| Time | UTC, refreshed only when one of the above changes |

`-DVSS_VERSION_TAG=v1.2.3` takes the version from a tag when git is not available. A job that builds
a package from a branch needs the tags, so it checks out with `fetch-depth: 0`. Without the tags, the
version is `<project version>-dev`. `ctest -R version_stamp` checks the string against a temporary
git history.

## Language standard

The application targets **C++23** (`std::span`, `std::string_view`, defaulted
comparisons, designated initialisers, concepts, `std::to_underlying`). It builds
with MSVC `/std:c++latest` and clang-cl `-std=c++23`, with warnings as
errors.

C23 is the *C* standard. It does not apply to a C++/Boost.Asio application.
C++23 is the newest standard that this project targets. Boost.VirtualSerial
itself keeps a C++14 baseline with C++20 concepts. A
C++23 translation unit can use it, and it is strictly compatible. The build never asks the library to
compile as a newer standard than it already supports.

The project has two deliberate deviations from what a new C++23 codebase usually does:

* `vss::result<T>` is `boost::system::result`, not `std::expected`. The serial
  library, Boost.Asio and the OS all use `boost::system::error_code`. `std::expected`
  needs a conversion at every boundary and loses the
  `error_code` category messages. `boost::system::result` is the usual
  choice inside the Boost ecosystem. It already offers `and_then`/`transform`.
* The event sink is type-erased behind `std::function` at the API boundary
  (the `vss::EventSink` concept constrains it). It is not a template through
  the hub. One indirection for each event gives a stable, non-template `hub` type. It also gives
  a dispatcher that the build does not recompile for every callable.

## Packages and the Windows driver

`.github/workflows/release.yml` builds the release packages. See
[Releasing](releasing.md). `VSS_INSTALL` provides the install rules that the packages use. Through
`cmake/VssPackage.cmake`, it also provides the CPack settings of each system (`cmake/packaging/VssPackage-<system>.cmake`).

`VSS_PACKAGE=ON` configures the Linux `.deb` and `.rpm`. `VSS_PACKAGE_PRERELEASE` names the pre-release
part of the version, such as `beta.1`. The steps are in [Releasing](releasing.md).

Build the Windows virtual COM port driver separately with
`drivers/windows/build.ps1`. See [the driver page](windows-com-driver.md).

## Building these pages

```bash
python -m pip install -r requirements/docs.txt
python -m mkdocs build --strict
python tools/check_docs.py
```

`mkdocs build --strict` fails on a broken link or anchor and writes the site to
`build/docs`. `check_docs.py` has two checks. Every preset that a page names must exist in
`CMakePresets.json`. Every README badge must name a workflow that exists. CI
also runs the checks of the site on the files that the build wrote. They are in
[Continuous integration](ci.md#documentation-site).
