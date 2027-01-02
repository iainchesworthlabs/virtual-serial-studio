# Releasing

A release is a `vMAJOR.MINOR.PATCH` tag on a `develop` commit, such as `v1.0.0`
or `v1.0.0-beta.1`. A tag with a suffix is a pre-release. The standard that this
follows is section 13 of `docs/standard.md` in `icl-common-infra`.

## What a release holds

`.github/workflows/release.yml` builds one package for each system and the
shared publish workflow adds the checks.

| Package | Built on | Holds |
|---|---|---|
| `virtual-serial-studio-<tag>-linux-x86_64.tar.gz` | Ubuntu 24.04 | `bin/vss_gui`, `bin/vss_cli`, `bin/vss_agent`, `bin/vss_gate`, the Python client, the Qt libraries in `lib/` and `plugins/`, the licence texts. Needs glibc 2.38 or newer |
| `virtual-serial-studio_<version>-1_amd64.deb` | Ubuntu 24.04 | The same programs and Qt libraries in `/opt/virtual-serial-studio`, links in `/usr/bin`, a launcher entry, an icon, the licence texts in `/usr/share/doc/virtual-serial-studio`. For Debian and Ubuntu; see [Linux packages](#linux-packages) |
| `virtual-serial-studio-<version>-<release>.x86_64.rpm` | Ubuntu 24.04 | The same files, for Fedora and Red Hat |
| `virtual-serial-studio-<tag>-macos-arm64.tar.gz` | macOS 26 | `vss_gui.app`, `bin/vss_cli`, `bin/vss_agent`, `bin/vss_gate`, the Python client, the licence texts |
| `virtual-serial-studio-<tag>-macos-arm64.dmg` | macOS 26 | A disk image with `vss_gui.app`, an `Applications` link to drag it onto, the programs in `bin`, the Python client and the licence texts. The same files as the tar.gz, made by CPack (below) |
| `virtual-serial-studio-<tag>-windows-x86_64.zip` | Windows 2025 | `bin/vss_gui.exe`, `bin/vss_cli.exe`, `bin/vss_agent.exe`, `bin/vss_gate.exe`, the Python client, the Qt DLLs, the licence texts, and in `bin/driver` the user-mode COM port driver, its helper service and the set-up scripts |
| `virtual-serial-studio-<tag>-windows-x86_64.exe` | Windows 2025 | The same files as the zip, as an NSIS installer that also sets up the driver and the helper service ([below](#the-windows-installer)) |

The release also has `SHA512SUMS`, a detached GPG signature (`.asc`) for every
file, an SPDX software bill of materials (`sbom.spdx.json`) and a build provenance
attestation for every package. `SHA512SUMS` lists every file but the signatures,
the SBOM included. The libraries and headers (the `development` install component)
are not in the packages.

**The SBOM.** `tools/ci/release_sbom.py` writes it from `third_party.json` and the
files that pin each version (Qt in `.github/toolchain-versions.json`, Boost in
`tools/fetch_boost.py`, Boost.VirtualSerial in `cmake/VssVirtualSerial.cmake`,
Monocypher in `third_party/monocypher/README.md`). It lists the program and what the
packages hold: Qt, Boost, Boost.VirtualSerial, Monocypher and the bundled fonts. A
component that only a profiling build has (Tracy) is not in it, because the packages
do not contain it. A scan of the source tree, which the shared workflow does when it is
not told otherwise, would list the GitHub Actions the workflows use and miss Qt and
Boost, so `release.yml` turns that scan off (`generate-sbom: false`) and gives the
shared workflow this file (`pre-release-script`, `spdx-sbom`). The workflow writes it
before the sums, so the sums, the signatures and the attestations cover it. A
component added to `third_party.json` stops the script until `COMPONENT_SOURCES` in
it says where the version is pinned. It does not list the system libraries that the
Linux packages depend on, the Windows runtime, or the GUI's platform plug-ins as
separate components: they come with Qt or with the system.

**Checks before the release is created.** The workflow runs
`tools/ci/release_verify.sh` (`verify-script`) on the signed files. It fails when a
file name has a character outside letters, digits, `.`, `_` and `-`, because GitHub
changes such a character in the name of a release asset (a `~` becomes a `.`) and
`sha512sum -c SHA512SUMS` would then not find the file; when `SHA512SUMS` lacks a
file, names one that is not there or has a wrong sum; when a file has no `.asc`; or
when there is no SBOM. For the same reason the deb of a pre-release is named
`virtual-serial-studio_1.0.0.beta.1-1_amd64.deb`, with a `.` where the package version
`1.0.0~beta.1-1` has the tilde.

## Signing

| System | State |
|---|---|
| Windows | The `SIGN_WINDOWS` repository variable chooses: `false` (the default) leaves the files unsigned and names the package `-unsigned`, `test` signs with a leaf certificate from the owner's own certificate authority (`-testsigned`), and `production` is reserved for a signing service, which is a later goal: none has been chosen, and 1.0.0 ships in `test` mode. `vss_gui.exe`, `vss_cli.exe` and any `vss_*.dll` are signed before the zip and the installer are made, as are the driver files in `bin/driver` (`vsscom_um.dll`, its catalog and `vsscom_helper.exe`, signed by the same action the `driver` job of `ci.yml` uses). The installer is built from those signed files, and then the installer `.exe` itself is signed. Every signature is verified; a run without the secrets leaves them all unsigned and says so in the job summary. So are the uninstaller and the helper DLLs that NSIS puts in the installer, and any other program or DLL that its maker left unsigned; the Qt and Microsoft files keep the signatures of their makers. A signed run unpacks the installer and fails if anything in it is unsigned ([the installer](#the-windows-installer)) |
| macOS | Not signed or notarised yet, so the `.dmg` and the tar.gz are unsigned and Gatekeeper asks the user to allow the app (see "Installing on macOS"). The `SIGN_MACOS` repository variable turns signing on once the owner has added the certificate and notary secrets (below); until then the job summary says the package is unsigned |
| Linux | Not signed beyond the GPG signature on the file |

A test-signed Windows package is trusted only on a machine that has the owner's
certificate authority installed. Anywhere else Windows warns about the installer, and
the driver is not installed. The user guide says what a user sees and can do
([The signature on the Windows files](user-guide/windows.md#the-signature-on-the-windows-files)),
and the notes of every test-signed release say so too ([The release notes](#the-release-notes)).

## Before you tag

`python3 tools/release_preflight.py --tag v1.0.0-beta.1` reads these conditions from
GitHub and the working tree and lists the ones that are not met. It judges the commit at
the tip of `develop`; `--commit <sha>` names another. It changes nothing
and exits with 1 until all are met, so run it again after each fix.

| Condition | How it is checked |
|---|---|
| The tag matches `CMakeLists.txt` and `vcpkg.json` | `tools/check_release_version.py` |
| No open code-scanning alert in first-party paths | `gh api "repos/{owner}/{repo}/code-scanning/alerts?state=open&ref=refs/heads/develop"`; paths under `.cache/`, `build/`, `_deps/` and `vcpkg_installed/` are third-party code and do not count |
| No open issue labelled `nightly-analysis` | `gh issue list --label nightly-analysis` |
| CI, Docs and the Release dry run are green on the commit to release | The newest completed run of each on `develop` that ran on that very commit, which is the tip of `develop` unless `--commit` names another. A green run of an older commit does not count: `gh workflow run ci.yml --ref develop` and `gh workflow run release.yml --ref develop` make one now. The push to `develop` that follows a merge makes the CI and Docs runs; a burst of merges is checked as one batch, so wait for the last |
| The scheduled analyses are green and recent | The newest completed run on `develop` of Nightly, Platform matrix, Static analysis, CodeQL, MSVC analysis and the nightly Fuzz (only its scheduled runs; a push run is a 60-second run) is a success, is no more than two days old, and ran on the commit to release or an ancestor of it. A run that timed out or was cancelled is not a success. Only a scheduled fuzz run clears the Fuzz condition: a run started by hand (`gh workflow run fuzz.yml -f mode=nightly`) is not told apart from a 60-second push run, so after a failed night, fix it and wait for the next one |
| `docs/signing-key.asc` and `SECURITY.md` are in the repository | The publish job fails after signing when the key is missing |
| The signing secrets exist | `REPO_GPG_PRIVATE_KEY`, `REPO_GPG_PASSPHRASE`, `RELEASE_BOT_APP_ID` and `RELEASE_BOT_PRIVATE_KEY`, plus the two `WIN_TESTSIGN_*` secrets while `SIGN_WINDOWS` is `test` |
| The `release` environment exists and accepts `v*` tags only | The publish and feed jobs run in it. It has no required reviewer: pushing the tag is the decision to release. The tag rule keeps a run on a branch away from its secret |

The dry run takes about an hour and builds the tip of `develop` as it is when it starts. A
merge in that hour moves the tip, and the three conditions about the commit start again. So
note the commit the dry run built (the run page shows it), pass it as
`--commit <sha>` to the preflight, and tag that commit, not the tip. A `workflow_dispatch`
run cannot name a commit, so a commit whose CI push run was replaced while it waited (a
burst of merges keeps one waiting run) cannot meet the CI condition: merge or push
something after it, or tag a later commit.

Make the first release of a new version a pre-release, such as `v1.0.0-beta.1`. It runs
the whole publish path (checksums, signing, attestation, the GitHub Release) as a
pre-release, takes its notes from the new fragments, needs no change to
`CHANGELOG.md` and does not move `main`. The `1.0.0` line goes `v1.0.0-beta.1`, then
release candidates (`v1.0.0-rc.1`), then `v1.0.0`. Tag the final release after the last
pre-release has been unpacked and tried on each system. The private Pro repository
releases the plugins as a numbered release that names the public tag it was built
against (`PUBLISHING.md` there), so tag the public release first.

## The road to 1.0.0

The order is `v1.0.0-beta.9`, then `v1.0.0-rc.1`, then `v1.0.0`. Each tag is a
pre-release except the last. The Pro release of the same number is made after the
public tag (`PUBLISHING.md` in the private repository). A release candidate moves
`site` and never `main`; `v1.0.0` moves both.

Tag `v1.0.0-rc.1` when these are true:

- Every pull request that is meant for 1.0.0 is merged, and `develop` is green on every
  leg of CI.
- The Platform matrix has been run by hand on the tip of `develop` (`gh workflow run
  platform-matrix.yml --ref develop`) and every cell, macOS included, is green.
- No nightly analysis issue is open.
- A person has tried the things that CI cannot: the Protocol decoding plugin in the
  Inspector, a Pro plugin that stands in for a device, the bus menus, the Network dialog,
  the update check from the Studio window, a USB serial adapter break, and Remote between
  two computers. Each one that was tried or not tried is named in the release notes.

Tag `v1.0.0` when `v1.0.0-rc.1` has been installed and tried on each system, and these are
also true:

- The Windows programs, the driver and the installer are signed, and the release says how.
  The test authority is enough: the owner decided on 25 December 2026 that 1.0.0 ships
  test-signed, because there is no production signing service. `SIGN_WINDOWS` is `test`, so
  the Windows files are named `-testsigned` (never `-unsigned`), and the release notes have
  the paragraph on the test signature ([The release notes](#the-release-notes)). Production
  signing stays a goal for a later release and holds nothing back.
- `main` can be moved to the tag. `main` holds the history that `develop` had in
  November, which shares no commit with `develop` today, so the publish job cannot
  fast-forward it. The owner replaces `main` once with the tip of `develop`, under the
  `main-release-only` ruleset, and keeps the old tip (`0c871f3a`) under another name.
- Translations that a machine drafted are not a condition. They are listed by catalogue
  for review after the release.

## Making a release

1. Raise the version in `CMakeLists.txt` (`project(VERSION)`) and `vcpkg.json`
   in a pull request. `tools/check_release_version.py` fails the release when
   the tag and these two disagree.
2. Run `python3 tools/changelog.py --release <version>` to fold the fragments
   in `changelog.d/` into `CHANGELOG.md` for a final release, in the same pull
   request. A pre-release takes its notes from the pending fragments that the
   release before it did not have.
3. Tag the merged commit on `develop` and push the tag. The `package` jobs
   build, and the `publish` job, which runs in the `release` environment without
   waiting for anyone, signs, attests and publishes. For a final release it then moves `main` to
   the tag. After the update feed is attached, the `site` job moves the branch
   `site` to the tag, which publishes the site (see [The site](#the-site)).

## Trying it first

`gh workflow run release.yml --ref develop` builds every package and keeps them
as workflow artifacts without publishing. The same run happens every Monday and
on a pull request that changes the workflow, so a change to the install rules
cannot go unseen for long. The Monday run is on `develop`, so it is the status of
the packaging jobs for that branch. Unpack each package on its system and run
`vss_cli selftest`; start `vss_gui` on a machine with a display.

Each package is an artifact of its own and downloads under its file name; the Windows zip
comes inside a second zip, whose name ends in `-no-installer`. In place of the
tag, the name has the release that the build comes after and the number of the run, such as
`virtual-serial-studio-v1.0.0-rc.8.test.255-windows-x86_64-testsigned.exe`
(`tools/ci/package_label.py`). The installers have that version too. It is newer than the
release candidate and older than the next release.

## The site

The live site (at the address `site_url` gives in `mkdocs.yml`) describes the latest published release, a release candidate
included. The company stack trusts a push to the branch `site` of this repository, and to no other branch, to deploy it. The `site` job
of `release.yml` moves `site` to the tagged commit (the `version` job has already checked that the commit is on `develop`). It runs after
the `feed` job, so the site is built with the signed update feed that the release carries, and it uses the release bot's App token because
a push made with `GITHUB_TOKEN` does not start workflows. The Docs workflow then builds and deploys ([Continuous integration](ci.md#publishing)).
A release candidate moves `site` but never `main`.

The move is always a fast-forward. Between releases the site can be published without a release
([Publishing the site between releases](ci.md#publishing-the-site-between-releases)), which puts commits on `site` that the tag does not
have. The job asks the compare API how the tag stands to `site`:

- The branch does not exist: it is created at the tagged commit.
- `ahead` or `identical`: nothing was published in between, and `site` moves to the tagged commit.
- Anything else, which is `diverged` after a site-only update: the job makes a merge commit through the API with the tree of the tagged
  commit and with the current `site` and the tagged commit as its parents, the message "Publish the site from <tag>", and moves `site` to
  it with `force=false`. The live site is then the release, as it was before, and the history of `site` keeps the site-only commits.
- `behind`: `site` is already past the tag, as a re-run of an old release would find it. The job leaves `site` alone and says so.

The Docs workflow accepts that merge commit because its tree is the tree of a `v*` tag. The shared publish workflow moves `main` only for
a final release and has no way to move another branch for a release candidate, so the move is in this repository. The branch is created by
the owner, who also allows the release bot to push to it in the rulesets.

## Where `main` fits

All work happens on `develop`. `main` holds only released code: it does not move
until a final release, when the publish job fast-forwards it to the tag, so
`main` always names the latest release. A release candidate (a tag with a
suffix) never moves it. Nobody commits or opens a pull request into `main`, and a
fresh branch or session starts from `develop`, not `main`.

## The release notes

The page of a release has the layout of the established releases of the other
projects in this organisation, so a reader sees the same thing every time:

1. **A heading and a summary.** `## What's Changed since v<previous>` (leave out
   "since" for the first release), then two or three sentences that say what the
   release is for in the user's words: the biggest things first, what is new, what
   changed, what a user should know before installing.
2. **The changelog section**, as `### Added`, `### Changed`, `### Fixed` and
   `### Security` lists: the section of `CHANGELOG.md` for a final release, and for
   a pre-release the fragments that the release before it did not have. Each entry
   is a bold headline and a plain-language explanation (`changelog.d/README.md`).
   Relative links are rewritten to the tagged files.
3. **`## Install`**: a table of the file for each system and how to install it
   (the installer, then the archive), what is signed and what is not, the
   machine requirements (glibc 2.38 on Linux; the Windows driver and what to do
   when it is not trusted; Gatekeeper on macOS), and how to check a download
   (`SHA512SUMS`, the `.asc` signatures and `gh attestation verify`, with a link to
   `SECURITY.md`). While `SIGN_WINDOWS` is `test`, a final release included, this section
   has the paragraph below.
4. **`**Full Changelog**: …/compare/v<previous>...v<this>`** (leave out for the first
   release).
5. **For a pre-release, a closing block quote** that says what has been tested on
   which system and what has not, and asks for reports.

The paragraph for a test-signed Windows build:

```markdown
**The Windows build is test-signed.** The installer, the programs and the COM port driver carry a
test certificate of Iain Chesworth Labs, which Windows does not know. Windows can show "Windows
protected your PC" (check the download, then choose **More info**, **Run anyway**) and an unknown
publisher. Smart App Control, where it is on, can block Studio. Studio installs and runs on an
ordinary PC, but **the virtual COM port driver does not install there**: Windows must first trust the
test certificate. [What this means and what you can
do](SITE_URL/guide/windows/#the-signature-on-the-windows-files).
```

Put the address that `site_url` gives in `mkdocs.yml` in place of `SITE_URL`.

The publish job writes item 2 with `tools/ci/release_notes.py`, and for a
pre-release the heading of item 1. GitHub takes at most 125,000 characters in a
release page, so the script cuts longer notes between two entries and links to
the whole list. Writing the summary, the install section and the closing note is a
step of the release, done after the publish job has run and before the release is
announced:

```bash
gh release view v0.1.0 --json body --jq .body > notes.md   # edit: add 1, 3, 4, 5
gh release edit v0.1.0 --notes-file notes.md
```

Read the page the way a user does before you tell anyone about it. Anything a
user would not recognise (a work-package name, a CI job, a test count) belongs in
a pull request, not in the notes.

## What the owner provides

These are not in the repository and an agent does not create them.

- `docs/signing-key.asc`, the public GPG key whose private half is the
  organisation secret `REPO_GPG_PRIVATE_KEY`, and its fingerprint in
  `SECURITY.md` with the commands to verify a download. Both are in the
  repository now and hold the organisation's release key (the same file as in
  the other repositories). The publish job checks every signature against it, so
  if the secret is ever a different key the run fails; the owner then updates both.
- The organisation secrets `REPO_GPG_PASSPHRASE`, `RELEASE_BOT_APP_ID` and
  `RELEASE_BOT_PRIVATE_KEY`.
- The `release` environment, with a deployment rule that accepts tags that match `v*` and nothing else. It has no
  required reviewer.
- For a test-signed Windows package: `SIGN_WINDOWS=test` and the secrets
  `WIN_TESTSIGN_PFX_BASE64` and `WIN_TESTSIGN_PFX_PASSWORD`.
- For a signed and notarised macOS package: the Developer ID certificate, a notary API key,
  and the variables and secrets listed under "macOS signing and notarisation".
- For the plugins in the packages: the `plugin-signing` environment, with a deployment rule that accepts tags that
  match `v*` and the branch `develop`, and its secrets `PLUGIN_SIGNING_KEY` (the text of the PEM key file) and, if the
  key has a passphrase, `PLUGIN_SIGNING_PASSPHRASE`. It is the key that
  `libs/vss_plugin/keys/official-keys.payload.json` names first for plugins. Without it a tag stops before the packages
  are made ([The plugins in the packages](#the-plugins-in-the-packages)).
- For the update feed: the two feed keys, their public halves in
  `libs/vss_update/src/trusted_keys_release.cpp` and the private half of the first as the secret
  `UPDATE_FEED_PRIVATE_KEY` of the `release` environment (next section). Without them a release
  is made as before and no feed is signed.

## The plugins in the packages

The packages contain the Boards plugin (`plugins/boards`). Studio finds it in `studio-plugins` in the install folder,
and on macOS in `vss_gui.app/Contents/studio-plugins`. Its id is `com.virtualserialstudio.boards`, which Studio accepts
only with the official signature. The signature is for the exact files, so `release.yml` makes them in this order:

1. The `plugins` job builds the program for each system with `VSS_OFFICIAL_PLUGINS=ON`, strips it on Linux and signs it
   for Windows as `SIGN_WINDOWS` says.
2. The `sign-plugins` job (`tools/ci/sign_studio_plugins.sh`) completes each manifest with the list of files and with
   `not_after`, writes `plugin.sig` in each folder and examines it with the public key that Studio trusts. It is the only job that gets the key, and it builds nothing. It runs on a tag and on
   `develop`. If there is no key, a tag stops with an error, and a run on `develop` continues with a warning.
3. The `package` job gives the folder to CMake (`VSS_STUDIO_PLUGINS_DIR`), which puts it in each package with no change.
   The job compares the files in each package with the signed ones and runs `vss_cli plugin verify`.

`not_after` is the last day of the signing key (`valid_to` in `libs/vss_plugin/keys/official-keys.payload.json`). The
plugin does not run after that day, so make a release with a new key before it.

A pull request, and a run on a different branch, do not sign. Their packages contain the plugin without a signature, and
Studio refuses it. To try the plugin from such a build, use a local build ([its README](../plugins/boards/README.md)).

When `SIGN_MACOS` is on, sign the program of the plugin in the `plugins` job too, before `plugin.sig` is made. Apple does
not notarise an application that contains a program without a Developer ID signature.

## The update feed

Studio will learn which release is the newest from one small signed file, the update feed
([Online updates](updates.md)). The `feed` job of `release.yml` makes it. It runs after the
publish job, on a tag only, in the `release` environment. A pull request never starts it and never reaches the secret.

The job does this:

1. It asks `tools/update_feed.py keys` which feed keys this build trusts. When
   `trusted_keys_release.cpp` lists none, or the secret `UPDATE_FEED_PRIVATE_KEY` is empty, it
   writes "No update feed was signed: ..." in the job summary and ends with success. Nothing is
   signed and nothing is attached.
2. It lists the releases of the repository (`collect`), takes the newest final release and the
   newest pre-release by the version in the tag, and writes the payload (`payload`). The serial is
   the number of published releases, so it rises with every release.
   The summary that Studio shows is the release's notes as plain text, without the Markdown
   marks, cut to 2000 bytes. The job starts as soon as the publish job ends, so write the notes
   before the tag is pushed.
3. It signs the payload with the secret and the first key in `trusted_keys_release.cpp` (`sign`).
   The key is written to a file that no other user can read, in the runner's temporary folder, and
   the last step removes it whatever happens. No step prints it.
4. It checks the signed file with the public keys in `trusted_keys_release.cpp`, as Studio will
   (`verify --keys-from`). A secret that is not the private half of a listed key fails the run
   here, before anything is attached to the release.
5. It attaches `update-feed.json` to the release of the tag.

**What the owner does, once.**

- Make the keys `upd-<year>-a` and `upd-<year>-b` on your own computer with
  `tools/plugin_sign.py keygen`, which writes the PEM file that `update_feed.py` signs with:

  ```
  python3 tools/plugin_sign.py keygen --out upd-2026-a.key --key-id upd-2026-a
  python3 tools/plugin_sign.py keygen --out upd-2026-b.key --key-id upd-2026-b --passphrase-prompt
  ```

  Each prints the public half as 64 hex characters. The first file has no passphrase, because the release job
  cannot type one. The second has one and stays offline. A key from `vss_license keygen` does not work here: it
  is in another format.
- Add the two public halves to `libs/vss_update/src/trusted_keys_release.cpp`, with the first
  key first, in the form that the comment in that file describes. `update_feed.py` reads the file
  as text and refuses one that it cannot read exactly. A key with a window (`not_after`,
  `revoked_from`) cannot be read yet, so rotating a key needs the tool taught about windows first.
- Add the private half of the first key as the secret `UPDATE_FEED_PRIVATE_KEY` of the `release`
  environment.

**The site.** Studio reads the feed from `https://virtual-serial-studio.com/updates/v1/feed.json`.
The Docs workflow, on a push to `site`, downloads `update-feed.json` of the newest release that has
one into `tools/docs/release/` (`tools/docs/refresh_release.py`), the site build copies it unchanged
to `updates/v1/feed.json`, and `tools/ci/check_release_data.py` verifies the copy with the keys in
`trusted_keys_release.cpp` ([Continuous integration](ci.md#release-data-and-the-update-feed)). The
`site` job moves the `site` branch after the `feed` job has attached the file, so the Docs workflow
that it starts sees the feed, for a final release and for a pre-release. Studio sees the new feed only
when the site has been published.

**Publishing a feed again between releases** (a summary corrected, a file withdrawn). There is no
manual run of the job, because the private key is kept by the owner and a run in the `release`
environment is a run of the whole workflow. Do it on your own computer, with the private key file:

```
gh release download <newest tag> --pattern update-feed.json --dir old
python3 tools/update_feed.py verify --keys-from libs/vss_update/src/trusted_keys_release.cpp old/update-feed.json
python3 tools/update_feed.py collect --repo iainchesworthlabs/virtual-serial-studio --out feed-input
python3 tools/update_feed.py payload --serial <the serial above plus 1> --issued-at <now, as 2026-12-01T03:40:00Z> \
  --stable feed-input/stable [--preview feed-input/preview] --out feed.payload.json
python3 tools/update_feed.py sign --key <private key file> --key-id upd-2026-a --payload feed.payload.json --out update-feed.json
python3 tools/update_feed.py verify --keys-from libs/vss_update/src/trusted_keys_release.cpp update-feed.json
gh release upload <newest tag> update-feed.json --clobber
```

The first `verify` prints the serial of the feed that is published. The new one must be higher,
because Studio refuses a lower serial than it has accepted. To change a summary, edit
`feed-input/stable/summary.txt` (or `preview`) before `payload`. To withdraw a release, leave its
folder out of `payload`, so that the feed no longer names it ([Online updates](updates.md),
section 10). The site has the new feed at the next release. To publish it sooner, re-run the Docs workflow run of the last push to
`site` (a re-run of a push run is still a push, so the deploy role accepts it).

## Linux packages

`cmake/packaging/VssPackage-linux.cmake` sets up CPack (`-DVSS_PACKAGE=ON`; the
shared settings are in `cmake/VssPackage.cmake`) and the release workflow runs it
after the archive step. The package is named `virtual-serial-studio` and takes its
version from `project(VERSION)`. The tag decides the rest:

| Tag | deb version | rpm version and release |
|---|---|---|
| `v1.0.0` | `1.0.0-1` | `1.0.0-1` |
| `v1.0.0-beta.1` | `1.0.0~beta.1-1` | `1.0.0-0.beta.1` |

A tilde sorts before everything, so `1.0.0~beta.1` upgrades to `1.0.0`; an rpm release
that starts with 0 sorts before the 1 of the final release. The workflow passes the
label as `-DVSS_PACKAGE_PRERELEASE=beta.1`. The deb's file name has a `.` where the
version has the `~` (`virtual-serial-studio_1.0.0.beta.1-1_amd64.deb`), because GitHub
would make that change to the name of a release asset and `SHA512SUMS` would name
a file that is not there.

**Where the files go.** The programs, the Qt libraries and the Qt plug-ins are the
`runtime` install component, in `/opt/virtual-serial-studio` exactly as in the
`.tar.gz`, and `vss_gui`, `vss_cli`, `vss_agent` and `vss_gate` in `/usr/bin` are links to them. A tree
under `/usr` would put `libQt6*.so*` in `/usr/lib`, where it would clash with the
distribution's own Qt packages and shadow them for other programs. The packages
carry the tree the release job has already run, with the run path
`$ORIGIN/../lib`, which the loader resolves from the real file, so the links work.
The launcher entry, the icon and the licence texts are the `integration` component.

**Qt is bundled, not a dependency.** `vss_gui` is built and tested with the Qt kit
pinned in `.github/toolchain-versions.json`, which is newer than the Qt in the
distributions the packages are for. Depending on the distribution's Qt would run
something the release job did not test. The cost is size, and that a Qt fix reaches
users with a new Studio package, not with the distribution's update.

**Dependencies.** The packages depend on what they do not carry: glibc 2.38 or newer
(the same floor as the `check-glibc-floor` step), `libstdc++` from GCC 13.2, and the
system libraries that Qt, its `xcb` plug-in and its image and font code load, with
the xcb libraries listed under Known gaps. `pkexec` (Debian: `pkexec`, Red Hat:
`polkit`) is recommended: Studio uses it to offer to add the user to the serial group.

**Drivers and system integration: nothing is installed beyond the files.** Windows needs
a driver; Linux does not, and the packages add no kernel module, DKMS source, udev rule,
`tmpfiles.d` entry, polkit action, group change or maintainer script, so there is nothing
to remove on uninstall or purge beyond the files the package owns. Each part was checked
in the code:

| Part | Conclusion |
|---|---|
| Virtual ports | A pseudo terminal from `/dev/ptmx`, which any user may open. No kernel module |
| Link directory (`stable_link.cpp`) | `$VSS_VPORT_DIR`, then `$XDG_RUNTIME_DIR/vss` (the normal case in a session), then `/run/vss`, then `/tmp/vss`. Studio makes the directory itself with mode 0700 and refuses one that another user owns, so a root-owned `/run/vss` from a `tmpfiles.d` entry would be refused and is not shipped. A user without a session runtime directory gets `/tmp/vss` |
| Serial devices | Opened with the group that already owns the device (`dialout` on Debian, Ubuntu and Fedora, `uucp` on Arch). The distributions ship the udev rules that give a device that group, so Studio adds none |
| The group step | The Setup check shows `sudo usermod -aG dialout <user>` and, when `pkexec` and `usermod` exist, a button that runs it through `pkexec`, which uses polkit's own `exec` action, so Studio ships no action file. The packages recommend `pkexec` (deb) or suggest `polkit` (rpm) |
| A post-install hint about the group | Not added. The script runs as root, without knowing which user will run Studio, and a package manager prints it to nobody; the Setup check names the exact command for the person who needs it |
| AppArmor and SELinux | The Setup check prints the lines to add when a profile blocks Studio. The packages ship no profile or policy. A Fedora system with SELinux enforcing was not tried: the container checks run without it, so the labels files under `/opt` get by default are unchecked |

**What the workflow checks.** `tools/ci/check_linux_packages.sh` prints the metadata,
checks that no file name has a character GitHub would change, checks the version against the tag, then installs the deb in Ubuntu 24.04, Debian 13 and Ubuntu 26.04 containers
and the rpm in a Fedora 44 container. Ubuntu 24.04 is the oldest system that the packages claim. In each, it runs `vss_cli selftest`, runs `ldd` on the programs,
the Qt libraries and the plug-ins Studio uses to find a missing dependency, validates the launcher
entry, starts `vss_gui --version` under Xvfb (which loads the `xcb` plug-in), runs
`vss_gui --check-tls` (which loads Qt's TLS plug-in and the system's OpenSSL 3, as the check
for updates does, and makes no connection), and removes the package. Run it on a machine with docker:

```
tools/ci/check_linux_packages.sh <directory with the .deb and .rpm> v1.0.0-beta.1
```

## Known gaps

- The Linux package needs glibc 2.38 or newer and libstdc++ from GCC 13.2 or newer.
  Ubuntu 24.04, Debian 13 and later systems have them. The release job builds on Ubuntu
  24.04 with the GCC 13 of that system. A program runs only where both libraries
  are at least as new as on the machine that built it. A build on Ubuntu 26.04 needs
  glibc 2.42, because Boost.Asio's serial port code calls `cfsetspeed` and glibc 2.42
  gave that function a new version. The pull request legs still use the pinned GCC 16
  and Clang 23. The `ubuntu-24.04` cell of the platform matrix runs the whole suite with
  the compiler that the packages use.
- The Linux package carries the `xcb` Qt platform plugin only, and that plugin needs
  `libxcb-cursor0` and the other xcb libraries from the system. On Ubuntu:
  `sudo apt install libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1
  libxcb-render-util0 libxcb-shape0 libxcb-xinerama0 libxcb-xkb1 libxkbcommon-x11-0`.
  Without them `vss_gui` stops at start with "Could not load the Qt platform plugin
  xcb". There is no Wayland plugin.
  The platform matrix (T9) found this on a machine without them.
  The deb and rpm depend on these libraries, so installing the package installs
  them; the command above is for the `.tar.gz` only.
- On Windows `vss_gui.exe` belongs to the Windows subsystem, so it opens no console window. Started from a
  terminal it attaches to that terminal and prints `--version`, `--help` and `--selftest` there. `cmd` and
  PowerShell do not wait for such a program: use `start /wait` or `Start-Process -Wait` when the exit code
  matters. The `gui_subsystem` test checks the subsystem of the built program.
- The macOS disk image is unsigned until the owner supplies the certificate and the notary credentials. Gatekeeper
  blocks an unsigned app that was downloaded; "Installing on macOS" says how to allow it.
- The macOS image is arm64 only. There is no Intel build.

## Installing on macOS

Open the `.dmg`, drag `vss_gui.app` onto the `Applications` link in the window and eject
the image. The image also holds the command line tool, `bin/vss_cli`, with `bin/vss_agent` and `bin/vss_gate`. They are not inside the
app on purpose: macdeployqt seals the app bundle (and the signing script seals it again),
and a file added afterwards breaks the seal, which stops the app opening on Apple silicon.
To put the tool on `PATH`, copy it out of the mounted image:

```bash
sudo install -m 755 "/Volumes/Virtual Serial Studio/bin/vss_cli" /usr/local/bin/vss_cli
```

A second drag target would have meant a loose, unsigned executable the user has to find, and
an installer package (`.pkg`) would have needed its own Developer ID Installer certificate
and a second notarisation. The tar.gz holds the same files for a user who prefers it.

**The image is not signed yet.** Until it is, macOS treats the app as from an unidentified
developer. The first time, Gatekeeper refuses to open it ("cannot be opened because the
developer cannot be verified"). Try to open it once, then open System Settings, Privacy &
Security, and choose Open Anyway beside the message about `vss_gui` (on macOS 14 and earlier,
Control-click the app, choose Open, then Open again). Removing the quarantine flag also works:

```bash
xattr -dr com.apple.quarantine /Applications/vss_gui.app
```

The Release workflow builds the image on a macOS 26 runner with CPack's DragNDrop
generator. The settings are in `cmake/packaging/VssPackage-darwin.cmake`, chosen by
`cmake/VssPackage.cmake` from the system name (each system has its own
`cmake/packaging/VssPackage-<system>.cmake`). A developer can make one from a macOS build directory with
`cpack --config build/macos-release-gui/CPackConfig.cmake -G DragNDrop`. The job then mounts
the image with `hdiutil attach`, runs `vss_cli selftest`, `vss_gui --version` and
`vss_gui --check-tls` from the mounted volume and detaches it, and uploads the image with the other packages.

### What macOS needs besides the app

Nothing. The image installs no driver, kernel extension, system extension, launch daemon
or privileged helper, so there is nothing to uninstall: drag `vss_gui.app` (and `vss_cli`,
if it was copied) to the Bin. The Windows package differs because Windows has a COM port
driver; the reasons for each item on macOS are:

| Item | Needed? | Why |
|---|---|---|
| Virtual ports | No driver | They are pseudo terminals (`/dev/ttysNNN`) opened with `openpty`, which any user process may do. A SerialDriverKit driver would make ports that programs listing ports through IOKit could see, but it needs an Apple entitlement and is not planned (`posix-virtual-ports.md`) |
| Stable links, `/tmp/vss` | No installer step | `vss_cli vport` creates the directory when it runs, with mode 0700, owned by the user. macOS empties `/tmp` at restart, and the links go with the process anyway |
| Serial devices, `/dev/cu.*` | No installer step | The notarised, non-sandboxed app opens them as the user does, with no prompt. Only a sandboxed build needs the serial and USB entitlements in `vss_gui.sandbox.entitlements`, and the release is not sandboxed |
| Local Network | Already covered | `NSLocalNetworkUsageDescription` is in `Info.plist.in`. macOS 15 and later asks once, the first time a network endpoint is used. The Application Firewall asks once about incoming connections for a listener |
| `vss_cli` on `PATH` | Optional, by hand | The image does not change `PATH`. The `install` command under "Installing on macOS" puts the tool in `/usr/local/bin` |

This comes from reading the code and `docs/platforms.md`; it has not been tried on a Mac.
A third-party program that offers a list of ports will not list a virtual one; one given
the path (`/dev/ttysNNN` or a link in `/tmp/vss`) works.

## The Windows installer

`cmake/packaging/VssPackage-windows.cmake` configures CPack's NSIS generator, and
`cmake/packaging/windows/driver.nsh` is the part that handles the driver. The installer
holds Studio, the command line tool and the virtual COM port driver with its helper
service.

**How it is made.** In the Windows leg of `release.yml`:

1. The programs are built and installed into `stage`.
2. `.github/actions/build-windows-driver` builds and signs the user-mode driver
   (`vsscom_um.dll`, then its catalog, then `vsscom_helper.exe`), the same action the
   `driver` job of `ci.yml` uses, in the same `SIGN_WINDOWS` mode.
3. `drivers/windows/stage-package.ps1` puts the driver package and its scripts in
   `stage/bin/driver`, where Studio's "Set up Virtual Serial Studio" looks for them
   (`setup-driver.ps1`, `remove-driver.ps1`, `driver/`, `helper/`, `trust/`). They are in
   the zip as well.
4. The programs are signed, and `cpack -G NSIS` packs that signed tree
   (`CPACK_INSTALLED_DIRECTORIES` names it, and an empty `CPACK_INSTALL_CMAKE_PROJECTS`
   stops CPack installing unsigned copies over it). When the run signs, `cpack` runs twice:
   the first run writes the uninstaller out, which is then signed, and the second packs the
   signed file (`cmake/packaging/windows/nsis-signing.cmake`). The installer `.exe` is then
   signed and verified, and `tools/ci/check-installer-contents.ps1` unpacks it and fails if a
   program, DLL or catalog in it is unsigned.
5. On the runner the installer is run silently twice (the first with `/ADDTOPATH=1`), the
   second time as an upgrade, then
   `vss_cli selftest`, `vss_gui --version` and `vss_gui --check-tls` run from `%ProgramFiles%\Virtual Serial Studio`,
   and a silent uninstall must leave no folder, Apps & features entry, Start menu folder,
   helper service or driver package, and must give the machine PATH back as it was. The
   check also requires the folder on the PATH exactly once after the upgrade. Before the
   upgrade and before the uninstall it starts `vss_cli virtual` from the installed folder
   and requires that the installer closed it, and before the uninstall it makes a start at
   sign-in entry and a running setup for the runner's user and requires the entry gone and
   the setup marked as stopped afterwards. After the upgrade it also runs two uninstalls from
   the install folder and installs again after each: `Uninstall.exe /S _?=<folder>` must leave
   no PATH entry, helper service, driver package or start at sign-in entry, and
   `Uninstall.exe /S /VSSUPGRADE=1 _?=<folder>` must keep the PATH entry and leave the scripts
   in `undo-upgrade`, which, run as the installer runs them, must leave a clean machine. A
   cancelled upgrade with the wizard on screen is not run on the runner; it is a guest step.

NSIS comes from Chocolatey through the `setup-toolchain` action, at the version in
`.github/toolchain-versions.json`.

**What it does.**

- Installs for all users into `%ProgramFiles%\Virtual Serial Studio` and asks for
  administrator rights once, when it starts. There is **no per-user mode**: CPack's NSIS
  template cannot offer both, the Start menu and PATH entries would differ between them,
  and the driver is per machine. The zip is the way to run Studio without administrator
  rights.
- Shows the GPL text on the licence page, adds a Start menu folder with **Virtual Serial
  Studio** and **Uninstall**, and registers an uninstaller under Apps & features. The entry
  is in the 32-bit registry view (`HKLM\Software\WOW6432Node\...\Uninstall\VirtualSerialStudio`)
  because the NSIS program is a 32-bit one.
- Removes an earlier version before it installs: the registry key and the folder carry no
  version, so any version finds any other.
- Offers, on a page whose box is not ticked, to put `bin` on the system PATH so that
  `vss_cli` runs from any terminal. `bin` also holds the Qt DLLs, which is why it is not
  the default. A silent install (`/S`) adds nothing unless it is given `/ADDTOPATH=1`, and
  `/D=<folder>` installs elsewhere. CPack's own PATH code is switched off
  (`CPACK_NSIS_MODIFY_PATH OFF`): it keeps the PATH in an NSIS string of at most 1024
  characters, refuses a longer PATH with "PATH too long installer unable to modify PATH!"
  and, on the way out, can cut a long PATH short. `bin\edit-path.ps1` edits the registry
  value itself instead, so any length works, every other entry stays as written, a folder
  already there is not added twice, and a PATH that would pass Windows' 32767-character limit
  is left alone and reported. The uninstaller takes the folder out again (an upgrade leaves
  it). `tools/test_edit_path.py` tests the script against a scratch registry key; it needs
  Windows PowerShell and skips without it, so the `Tool tests (Windows)` job of `ci.yml`
  runs it on a Windows runner and fails when it was skipped.
- Has a page for the plugins that come with Studio, with all boxes ticked (`cmake/packaging/windows/plugins.nsh`).
  The installer deletes the folder of a plugin that is not selected. In a silent install, `/BOARDS=0` leaves the Boards
  plugin out. The selection stays in the registry (`HKLM\Software\WOW6432Node\Virtual Serial Studio\Installer`), so an
  upgrade keeps it. An uninstall removes it.
- Has a page for the driver. What it offers depends on the driver package already in the
  driver store, which the page reads with `setup-driver.ps1 -Query` (the installer carries
  the script, and the version of its own driver from `drivers/windows/vsscom_um/vsscom_um.inf`):
  nothing installed gives the ticked box **Install the virtual COM port driver and its helper
  service**; an older driver gives a ticked **Update the virtual COM port driver and its helper
  service** and says that open ports are closed; the same version says so, leaves the driver as
  it is and has an unticked **Install the driver again (repair)**; a newer one says so and leaves
  it alone, with no box. The helper service is brought up to date in every case, as it is a
  program of this Studio. A silent install installs when there is no driver, updates when this
  installer's is newer, and otherwise leaves the driver as it is; `/DRIVER=0` leaves the driver
  and the helper service alone and `/REPAIRDRIVER=1` installs the driver again. Windows decides
  which of two packages is newer by the date first and the four-part version second, and
  `setup-driver.ps1` makes the same decision, so Studio's own set-up never puts an older driver
  over a newer one. The uninstaller deletes every `vsscom_um` package, the older ones that updates
  left behind included, and the removal log names them.

**Which driver, and why the user-mode one.** The installer ships `vsscom_um`, the user-mode
driver, with `vsscom_helper`. The kernel-mode driver needs a Microsoft signature to load
without test signing and nothing signs it yet, so shipping it would be an installer that
cannot work on an ordinary machine. The user-mode driver needs only a catalog signed by a
publisher the machine trusts, no kernel-mode signature and no test signing, and it is the
one Studio's own set-up flow and its helper service are built for. The kernel-mode package
is still built and uploaded by the `driver` job of `ci.yml` for the guests.

**What the driver step does.** After the files are copied the installer runs
`bin\driver\setup-driver.ps1` (the script behind "Set up Virtual Serial Studio") with its
output in `<install folder>\driver-setup.log`, and records the result in the Apps &
features key as the value `VssDriver`:

| `VssDriver` | Meaning |
|---|---|
| `installed` | The driver package is in the driver store and the helper service runs |
| `installed-restart-needed` | The same, and Windows asks for a restart (the installer sets the restart flag) |
| `skipped` | The box was cleared, or `/DRIVER=0` was given |
| `not-trusted` | Windows does not trust the signature on the driver files (script exit 6). Nothing was changed: no package, no service |
| `failed-<code>` | The script failed with that exit code; the log has the reason |

The installer **does not add certificates and does not turn test signing on**, and it has
no option that does. When the state is `not-trusted` it installs Studio anyway and shows
a message saying that the driver was not installed, why, what to do (run
`bin\driver\trust\install-trust.ps1` with the public certificates of the authority that
signed the build, then choose **Set up Virtual Serial Studio**) and where the log is. Test
signing mode does not help: `setup-driver.ps1` wants the signer in Trusted Publishers in
that mode too. A silent install shows nothing, exits 0 and leaves
the log and the `VssDriver` value; automation reads the value. A package signed by
Microsoft's hardware publisher installs with no step by hand, and so does one whose
signer is in Trusted Publishers (`trust/install-trust.ps1 -Package` puts it there); a
valid signature alone is not enough.

**Upgrade and uninstall.** An upgrade runs the old uninstaller first, and the new installer
tells it so: it starts it with `/VSSUPGRADE=1` (CPack's NSIS template has one line for this,
and `cmake/packaging/windows/nsis-template.cmake` writes the copy of it that is used; the
configure step stops if a CMake release moves that line). Only an uninstaller started with
that switch keeps the driver package, the helper service, the PATH entry and the per-user
entries. The switch is for the installer's own use. Where the uninstaller runs from does not
matter: `Uninstall.exe /S _?=<folder>`, which is how an unattended uninstall is made to wait,
removes the driver, the helper service, the PATH entry and the per-user entries, and
removes Studio, but leaves `Uninstall.exe` and the install folder, because an uninstaller
started that way cannot delete itself; a deployment tool has to delete the folder. Passed
by hand to an ordinary uninstall, `/VSSUPGRADE=1` keeps the driver, the helper service and
the PATH entry, removes Studio and its uninstaller, and leaves the scripts that finish the
job in `undo-upgrade` in the install folder (see below).

An upgrade leaves the driver and the ports' COM numbers alone, replaces the files, and runs
the set-up again, which stops the helper before it replaces `vsscom_helper.exe`. Because the
old version is gone before the new installer's first page, the old uninstaller also leaves the
scripts that take those things away in `undo-upgrade` in the install folder. If the person
cancels, or the install fails (also a silent one, which exits with 2), the new installer
runs them and takes away the driver, the helper service, the PATH entry and the start at
sign-in entries, deletes `Uninstall.exe` and `undo-upgrade`, and removes the folder if it is
empty. So a cancelled or failed upgrade also removes the PATH entry, and an install run
again without `/ADDTOPATH=1` does not put it back. A finished install deletes `undo-upgrade`.
This clean-up applies when the version being replaced already has this change, because
that version's uninstaller makes the scripts. A cancelled upgrade from an older version
leaves the helper service, the driver and the PATH entry, as it did before. If an installer
is killed after the old version was removed, `undo-upgrade` stays and Apps & features has no
entry, so the next install runs no uninstaller; it takes `undo-upgrade` as an unfinished
upgrade, so that if it is cancelled or fails it runs the clean-up from it, and if it
finishes it deletes the folder.

A real uninstall runs `bin\driver\remove-driver.ps1`: it stops and deletes the helper service
(the ports it made go with it), removes the port devices `SWD\VSSCOMUM\*`, absent ones
included, and then deletes the `vsscom_um` package from the driver store, checks that none
is left and removes the helper's folder. It touches no certificate and no setting, and no
other driver. A step that fails does not stop the ones after it, so the package is deleted
even when the helper service or a device stays; the script then ends with exit code 7 (a
port device or the package stays) or 8 (the helper service stays), and 7 when both. If it
fails, the uninstaller says so (whatever the code, except 0 and 10) and keeps
`driver-remove.log`, and the rest of the uninstall goes on. If it
cannot take the folder out of the PATH, it says so and keeps `path-setup.log` in the install
folder, which stays with it; a silent uninstall shows no message, so the log is where to
look. Where the install folder is under Program Files (the default) only administrators can
change what is in it; a folder chosen somewhere else has the access list of its parent, as
it already does for the other scripts there.

**A Studio that is running.** Windows cannot replace or delete a program that runs, so
before an upgrade copies the files and before an uninstall deletes them the installer
closes `vss_gui.exe`, `vss_cli.exe`, `vss_agent.exe` and `vss_gate.exe`, in every session, when they run from the install
folder (`bin\stop-studio.ps1`; a Studio from the zip or a build tree is not touched). The
programs are ended, not asked: an elevated installer has no way to ask the Studio of
another user to quit. Studio writes what runs to the user's `running-setup.json` a second
after every change, so the ports start again the next time it is opened; nothing opens it
again after an upgrade. A person who runs the uninstaller is asked first ("Virtual Serial
Studio is running. Uninstalling closes it, and that stops its ports."); an upgrade and a
silent uninstall ask nobody, because the old version is uninstalled before the new
installer shows its first page.

**What an uninstall takes from each user.** Studio keeps two things outside the install
folder that matter after it is gone, and a real uninstall (not an upgrade) deals with both:

- The **Start when I sign in** entry, a value under
  `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`. It is deleted for every user whose
  registry hive is loaded (the users who are signed in), and only when it starts the
  program in this install folder. An entry of a user who is not signed in stays; it starts
  nothing, because the program is gone, and Windows says nothing about it.
- `running-setup.json` in each profile's `AppData\Roaming\iainchesworthlabs\Virtual
  Serial Studio`. It is **not deleted**, because it can be the only copy of a setup nobody
  saved. The uninstaller records in it that the ports were stopped, which is what File,
  Quit does, so a Studio that is installed again shows "Last time, ..." with
  **Start again** and does not start old ports by itself.

The uninstaller runs as an administrator and these files are in folders that ordinary
users own, so it never deletes there, skips a folder or file that is a link, and writes a
file only when it holds the exact text `"stopped": false`. Settings in
`HKCU\Software\iainchesworthlabs\Virtual Serial Studio` and saved setups are left, as before.
`tools/test_stop_studio.py` tests the script against scratch folders and a scratch
registry key; the `Tool tests (Windows)` job of `ci.yml` runs it, and fails when it was
skipped (`tools/ci/run_tool_tests.py`).

**What was tried.** The Windows 11 guest (`VSS - Windows 11`, from its `clean` snapshot),
with a package signed by a throwaway certificate, built by
`drivers/windows/build.ps1`, never on the development machine:

- Test signing on and the signer trusted (the certificate in Trusted Root and Trusted
  Publishers, as `trust/install-trust.ps1` does for the owner's authority): `/S /DRIVER=0`
  installs Studio only; a silent upgrade over it installs the driver, the helper runs and
  the package is in the store; a second upgrade keeps both and does not call
  `remove-driver.ps1`; a silent uninstall leaves no folder, entry, Start menu folder,
  service, package or device.
- Test signing off and the signer not trusted: the same steps, with the driver step
  ending in `not-trusted`, no service, no package, the log naming the reason, and
  test signing still off.
- The pages and the message were looked at on the guest's screen.
- **The driver update was tried on the Windows 11 guest on 2026-11-18** with
  `tools/vm/driver-update-cell.ps1` (two builds of the user-mode driver, revisions 1.5.1.0 and 1.5.2.0, signed
  in the guest): `setup-driver.ps1` replaced the older package (a second `oem<N>.inf` appeared, exit 0, no restart),
  the helper-made port device that existed was rebound to the new package at once (it had been using the old one,
  and Windows moved it), ports made afterwards used the new package, running the same version again and an
  older one installed nothing, `-ReinstallDriver` added the package again, and `remove-driver.ps1` deleted every
  package. The question of the installer's driver page, run elevated from a throwaway installer built from
  `driver.nsh` (`tools/vm/driver-query.nsi`), said `none`, `same`, then `newer` at the right steps. **The wizard page
  itself was not looked at.** To try it, on a guest from its `clean` snapshot with a signed package (see above),
  install Studio **A**, then run the installer of Studio **B** by double-clicking it, each time
  from the snapshot with A installed:
  1. *Install:* no driver on the guest. The driver page offers the ticked install box. Finish; the log
     says the driver was installed; `Get-WindowsDriver -Online | ? OriginalFileName -like '*vsscom_um.inf'`
     shows one package.
  2. *Upgrade to a newer driver* (B carries a higher revision, `tools/ci/check_driver_version.py --bump`
     before building it): the page says version A is installed and B is newer, with **Update** ticked.
     Leave it ticked and finish: a second package appears, the log says "updating it to version", ports
     that were open are closed and Studio offers them again. Run it again with the box cleared: the
     driver stays at A, and the helper service is still replaced.
  3. *Same version* (build B with no driver change): the page says the same version is installed and the
     driver is left as it is; **Install the driver again (repair)** is not ticked. Finish: no new package,
     open ports stay open. Run it once more with the box ticked: the package is added again and the ports close.
  4. *Downgrade* (run the installer of an older Studio over a newer one): the page says the installed
     driver is newer and is left alone, with no box; after the install the newest package is still
     the installed one and `VssDriver` is `installed`.
  5. *Silent:* `Installer.exe /S` over each of the above does what the page's defaults do (installs, updates,
     leaves it, leaves it); add `/REPAIRDRIVER=1` to install again, `/DRIVER=0` to leave the driver and the helper alone.
  6. *Uninstall:* with two packages in the store (after step 2 without clearing them) the removal
     log lists both `oem<N>.inf (version ...)` and afterwards `Get-WindowsDriver -Online -All` shows none.
- Closing a running Studio and the per-user clean-up were added later and have **not** been
  tried on the guest: the script has its own tests and the hosted runner checks one user
  (the runner's own). Two signed-in users, a user who is not signed in, a Studio in the
  notification area with driver ports, and the question the uninstaller asks are still to
  be looked at there.

The `driver` job and the installer steps of `release.yml` are not a driver test: a hosted
runner trusts neither an unsigned nor a test-signed package, so there the outcome is
`not-trusted` and the checks are that Studio installed, nothing of the driver did, the log
says why, and the uninstall is clean. They do run the real driver build and signing.
`tools/ci/check-windows-installer.ps1` makes those checks, and it runs by hand in a guest
too. Every program it starts has a time limit; one that runs out is stopped and the process
tree, the driver state and the installer logs are printed.

**The signed path, and why a pull request run was not enough.** A run that signs
(`SIGN_WINDOWS=test`, a tag, a manual run, the Monday run) hung once in the install step for
the whole job limit. The hosted Windows runner has **test signing on**. With unsigned driver
files `setup-driver.ps1` stops before it asks Windows anything (no signature), which is the
path every pull request run takes. With signed files, and test signing on, it used to accept
the package and call `pnputil /add-driver`, and for a signer that is not in Trusted
Publishers `pnputil` asks "Would you like to install this device software?" on the desktop,
where nobody can answer, and waits for ever. A guest reached through `vmrun` has no such
desktop and `pnputil` refused at once, which is why it was not seen there. Now:

- `setup-driver.ps1` accepts a package only when its catalog is signed by Microsoft's
  hardware publisher (the name, and a chain that ends in a Microsoft root) or its signer is
  in Trusted Publishers (`trust/install-trust.ps1` puts it there), whatever the status of
  the signature and whether test signing is on, and otherwise ends in
  exit 6, `not-trusted`, before it calls `pnputil`. A refusal from `pnputil` for a trust
  error (`0x800B0109` and its neighbours) is exit 6 as well.
- Every `pnputil` call has a limit (180 seconds to add, 300 to delete), and the whole of
  `setup-driver.ps1` and `remove-driver.ps1` ends with exit code 124 after fifteen and ten
  minutes. The install and uninstall steps of the workflow have their own `timeout-minutes`.
- A pull request run also **rehearses the signed path**
  (`tools/ci/rehearse-signed-windows-installer.ps1`): the driver files in a copy of the
  stage tree are signed with a throwaway certificate that nothing trusts, a second
  installer is built from the copy, and it is installed, upgraded and uninstalled with the
  same check. The set-up refuses the driver as not trusted before it calls `pnputil`, so the
  rehearsal does not reach `pnputil`; it checks that the refusal still comes first and that
  the installer and uninstaller cope with it. A signed run does not need it, because its
  own installer takes that path.

**What is left**

- The release has a signed driver only as far as `SIGN_WINDOWS` signs it: `test` gives the
  owner's own certificate authority, which a machine trusts once `install-trust.ps1` has
  run, and `production` waits for the signing service. Until then, 1.0.0 included, an
  ordinary machine ends in `not-trusted`, which is as honest as the installer can be.
- The public certificates that `install-trust.ps1` needs are not in the package, in this
  repository or on the site. Only someone who has them from the owner can install the driver.
- The kernel-mode driver is not shipped. It needs the Microsoft signature (an EV
  certificate and attestation signing, in `docs/windows-com-driver.md`).
- ARM64: the release builds x64 only. `stage-package.ps1 -Platform ARM64` and the CPack
  file know the name, and the installer is untried on ARM64.
- The PowerShell scripts in the package are not signed. Studio and the installer start them
  with an execution policy that does not ask for a signature.
- The installer does not offer to trust the certificate authority. That would need the
  authority's public certificates in the package and a page that explains what trusting a
  root means; the existing script does it, with its checks, from the command line.
- The Qt deploy step puts `vc_redist.x64.exe` in `bin`; the installer carries it (about
  25 MB) but does not run it.
- The installer and the uninstaller use `apps/vss_gui/assets/icon/vss_gui.ico` (the cache variable
  `VSS_WINDOWS_ICON` in the CPack file repoints it). The icon of the Start menu entry and of the
  Apps & features entry is the one in `vss_gui.exe`, which comes from the resource file that
  gives the program its icon.

## macOS signing and notarisation

Gatekeeper opens a download without a warning only when the app is signed with a
Developer ID Application certificate, built with the hardened runtime, notarised by
Apple and stapled. The pieces are in the repository; the identity is not.

- `apps/vss_gui/macos/vss_gui.entitlements`: the entitlements of the notarised,
  non-sandboxed release. It is empty on purpose (Studio needs no hardened-runtime
  exception). Add a key only with a reason beside it.
- `apps/vss_gui/macos/vss_gui.sandbox.entitlements`: the starting point for a
  sandboxed build (serial devices, USB, network client and server, files the user
  picks). The release does not use it.
- `apps/vss_gui/macos/Info.plist.in`: the bundle's property list, with
  `NSLocalNetworkUsageDescription` so macOS 15 can ask for the Local Network
  permission.
- `tools/macos/sign-and-notarize.sh --app vss_gui.app --cli bin/vss_cli`, with one more
  `--cli` for each other program: signs every nested library, plug-in and framework, then the app, with `--options runtime` and a
  timestamp; checks the signature; sends a zip to `xcrun notarytool`; staples the
  ticket; asks `spctl` to assess the app. `--dry-run` prints the commands and runs
  none.

The script reads `VSS_SIGN_IDENTITY` (the certificate name in the keychain) and
`VSS_NOTARY_PROFILE` (a profile saved once with `xcrun notarytool
store-credentials`). Neither is in the repository, a workflow does not hold them
yet, and an agent does not create them. 
The Release workflow is wired to call the script, and stays off until the owner turns it on.
`tools/macos/ci-signing.sh` runs in the macOS leg of every run. If the repository variable
`SIGN_MACOS` is not `true`, or any value below is missing, it writes "unsigned" to the job
summary, warns, and succeeds. Otherwise it imports the certificate into a temporary
keychain, stores the notary credentials, and signs and notarises the staged app and programs (the
tar.gz) and, through the environment, the copy that CPack stages for the disk image
(`cmake/packaging/VssPackage-darwin-sign.cmake`). A pull request never signs. None of this has run yet:
it was written without the certificate, so the first signed run needs watching.

The owner adds:

| Name | Kind | Holds |
|---|---|---|
| `SIGN_MACOS` | variable | `true` to sign; absent or anything else leaves the package unsigned |
| `MACOS_SIGN_IDENTITY` | variable | The certificate name, `Developer ID Application: ... (TEAMID)` |
| `MACOS_SIGN_CERT_BASE64` | secret | The certificate and private key as a `.p12` file, base64 encoded |
| `MACOS_SIGN_CERT_PASSWORD` | secret | The `.p12` password |
| `MACOS_NOTARY_KEY_BASE64` | secret | An App Store Connect API key (`.p8`), base64 encoded |
| `MACOS_NOTARY_KEY_ID`, `MACOS_NOTARY_ISSUER` | secrets | The key id and the issuer id of that key |

The script notarises and staples the app. The disk image itself is not signed or notarised;
its contents are, which is what Gatekeeper checks when the app is opened.
