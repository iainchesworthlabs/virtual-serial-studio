# Third-party notices

Virtual Serial Studio itself is licensed under the **GNU General Public
License, version 3 or later** (see [LICENSE](LICENSE)). The components below
keep their own licences. Every licence listed here is compatible with
redistributing the combined application under the GPL, version 3. Qt Canvas
Painter is GPL-3.0-only, so a binary that contains it is conveyed under
version 3 (see below).

## Linked or built against

| Component | Version | Licence | How it is used |
|---|---|---|---|
| [Boost.VirtualSerial](https://github.com/iainchesworthlabs/virtual-serial) | v0.1.0-beta.3 | Boost Software License 1.0 | Header-only; the serial transport, backends and mock fixture behind every endpoint |
| [Boost](https://boost.org) | 1.92 headers | Boost Software License 1.0 | Asio, System, JSON |
| [Qt](https://qt.io) | 6.12.1 | LGPL-3.0-only OR GPL-3.0-only OR commercial | The GUI; linked dynamically. The release packages carry the Qt libraries |
| [Qt Canvas Painter](https://doc.qt.io/qt-6.12/qtcanvaspainter-index.html) | 6.12.1 | GPL-3.0-only OR commercial | The Qt library that draws the canvas (`Qt6CanvasPainter`); linked dynamically and carried in the release packages with the other Qt libraries |
| [Monocypher](https://monocypher.org) | 4.0.2 | BSD-2-Clause OR CC0-1.0 | Vendored unchanged in `third_party/monocypher` and compiled into the program; the Ed25519 signature check behind licence files (`libs/vss_license`) |
| [esp-serial-flasher](https://github.com/espressif/esp-serial-flasher) | commit 00a147df784c | Apache-2.0; the helper programs it loads into a chip are Apache-2.0 or MIT | Downloaded by a build with `VSS_BUILD_PLUGINS` and compiled into `sdk/board-flasher`, which the plugin in `plugins/boards` uses. The release packages contain that plugin |
| [Tracy](https://github.com/wolfpld/tracy) | 0.15.1 (vcpkg) | BSD-3-Clause | Optional profiling client, compiled in when the build finds the vcpkg package (`VSS_TRACY`, on by default in vcpkg builds; the release packages are not built with vcpkg, so they do not contain it), built from an overlay of the vcpkg port (`cmake/vcpkg-ports/tracy`, MIT, adds the manual-lifetime and no-broadcast features); the capture and CSV tools are built from source in CI |

BSL-1.0 is a permissive licence whose only requirement is to keep the
copyright notice; it may be combined with GPLv3 code. Qt is linked dynamically,
so the LGPL relinking requirement is satisfied by the dynamic link, and a
GPL-3.0-or-later application is one of the uses Qt's own GPLv3 option permits.

Qt Canvas Painter is not offered under the LGPL. Qt's documentation for 6.12
(<https://doc.qt.io/qt-6.12/qtcanvaspainter-index.html>) says it is available
under commercial licences from The Qt Company and under the GNU General Public
License, version 3. Studio uses it under the GPL, version 3, which Studio's own
licence allows. A program that contains it can be conveyed under version 3 of the
GPL, not "or any later version". The same page says Qt Canvas Painter 6.12.1 may
contain NanoVG (version f93799c) under the zlib License.

## Bundled fonts

Three fonts are embedded in `vss_gui` (Qt resources) and registered at start-up. Each is licensed under the SIL Open
Font License, version 1.1; the licence text of each sits beside its files in `apps/vss_gui/assets/fonts/` and is
installed with the other licences. `third_party.json` lists them and the **About, Fonts** tab shows them.

| Font | Version | Licence | How it is used |
|---|---|---|---|
| [IBM Plex Mono](https://github.com/IBM/plex) | 2.005 | OFL-1.1 | The fixed font: hex, bytes and monitor columns |
| [Noto Sans Arabic](https://github.com/notofonts/arabic) | 2.012 | OFL-1.1 | Arabic glyphs the system font lacks; static regular and bold, cut from the variable font and subset |
| [Noto Sans Hebrew](https://github.com/notofonts/hebrew) | 3.001 | OFL-1.1 | Hebrew and Yiddish glyphs the system font lacks; static regular and semi-bold |

## Optional external components

| Component | Licence | How it is used |
|---|---|---|
| [com0com](https://sourceforge.net/projects/com0com/) | GPL (as distributed by the project) | An optional Windows kernel driver. The application detects installed pairs, opens their COM ports, and may invoke `setupc.exe` (with elevation) to create a pair. Nothing from com0com is linked into this application. |
| [Project Wycheproof](https://github.com/C2SP/wycheproof) test vectors | Apache-2.0 | `tests/data/wycheproof/ed25519_test.json`, unchanged. Read by the unit tests only; not distributed with the application. |
| CMake, Ninja, LLVM/Clang | BSD-3-Clause, Apache-2.0, Apache-2.0 with LLVM exception | Build and coverage tooling only; not distributed with the application. |

## Files derived from the Boost.VirtualSerial repository

These files were taken from the library repository and remain under the Boost
Software License 1.0. They carry their own SPDX identifiers and are **not**
relicensed by this project:

| File | Licence |
|---|---|
| `tools/fetch_boost.py` | BSL-1.0 |
| `tools/changelog.py` | BSL-1.0 |
| `tools/test_changelog.py` | BSL-1.0 |
| `tools/pty_loopback.py` | BSL-1.0 |
| `changelog.d/README.md` | BSL-1.0 |

The table above is the component list of the program. `third_party.json` holds the same list in
machine-readable form and is what the **About, Licences** tab shows (Tracy only in a build that has the
profiler); a unit test fails when the two disagree or when a vcpkg dependency is missing. A component that is
not in the package does not belong in that table; it goes under "Optional external components".

The BSL-1.0 text is kept at [LICENSES/BSL-1.0.txt](LICENSES/BSL-1.0.txt).

## Notes on GPL compliance

* Each source file starts with an SPDX licence line naming GPL-3.0-or-later,
  except the derived files listed above and the machine-readable configuration
  files where a comment is not possible.
* The GUI's **Help → About** box and `vss_cli --help` display the copyright,
  the licence and the absence of warranty, as section 5(d) expects of
  interactive interfaces.
* If you convey binaries, section 6 requires you to offer the Corresponding
  Source. Building from this repository produces it.
