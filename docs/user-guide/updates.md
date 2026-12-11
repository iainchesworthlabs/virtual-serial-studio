# Updates

Studio can ask whether a newer version is published. It tells you, and it
downloads the version when you say yes. This is the only thing that Studio asks
the network for by itself. Studio always asks you first. It never installs an
update with nobody watching.

The automatic check is off in a new install. Studio makes no request for an
update until you say yes, or until you check by hand.

A build that has no update key cannot check at all, by hand or by itself. See
[A build with no update key](#a-build-with-no-update-key).

## The question at first start

The first time Studio starts for you, a banner in the window asks a question. The
banner says "Check for updates automatically? Once a day Studio would ask
virtual-serial-studio.com for the newest version. Nothing about you or this
computer is sent." The buttons are **Turn on** and **No thanks**.

A short message then says what Studio will do. It says "Studio will check for
updates once a day." or "Studio will not check for updates. You can change this
in Settings."

Studio keeps either answer. It does not ask again, also after Studio itself is
updated. The banner takes no focus and blocks nothing. It stays until you answer
it. Studio does not show the banner in a developer build or in a build that
cannot check for updates. It also does not show the banner when your
administrator turns update checks off.

## Checking by hand

**Help → Check for updates...** opens **Help → About** on the **Updates** tab and
starts a check. The same action is in the command palette (`Ctrl+K`).
The tab shows:

| Row | What it says |
|---|---|
| This version | The version and, after a check, the kind of install. The kind is "installed for everyone on this computer", "unpacked from an archive" or "copied from the disk image". |
| Newest version | One of the messages in the list below the table. |
| Last checked | The date and time, or "Never". |

The *Newest version* row shows one of these messages:

- "Not checked yet."
- "Checking..."
- "`<version>` is the newest version."
- "`<version>` is available."
- "`<version>` is available. Download it from virtual-serial-studio.com." Studio
  shows this message when there is no package for the way that this copy was
  installed.

The tab has no row for plugin updates. Under the rows it has the *Check for
updates automatically* check box and a note. The note says "Once a day Studio asks
virtual-serial-studio.com for the newest version. Nothing about you or this
computer is sent."

**Check now** asks again. When something is available, **Update...** opens the
update dialog (it closes About first). A check by hand works whether or not the
automatic check is on.

If the check fails, Studio changes nothing on your computer. The sentence says
why. It is "Studio could not reach the update server. Check the connection and try
again." or "The update information could not be trusted, so nothing was changed."

A developer build says "This is a developer build. The newest release is
`<version>`." and offers no install.

## When an update is found

A check that runs by itself never opens a window. It shows a banner with
**Details** and **Later**. The banner says "Virtual Serial Studio `<version>` is
available." It also puts an **Update available** chip in the status bar. **Later**
hides the banner until Studio is next started. The chip stays.

**Details**, the chip and **Update...** in About open the update dialog. Its title
is "Update Virtual Serial Studio". The dialog says "Version `<new version>` is
available. You have `<this version>`." and shows:

- **What is new**, the summary from the update information as plain text, and a
  **Release notes** link that opens in your browser.
- The file, with its name and size, such as `virtual-serial-studio-v0.3.0-windows-x86_64.exe, 48 MB`.
- A note, when ports run and the install closes Studio (the Windows installer and
  the macOS disk image). The note says "3 ports are running. Installing stops
  them."

The buttons are **Download and install**, **Skip this version** and **Not now**.
After you choose **Skip this version**, the automatic check does not mention that
version again. The check mentions a later version, and a check by hand still shows
the skipped version. Studio says "Studio will not mention `<version>` again."
**Not now** closes the dialog.

If there is no file for the way that this copy was installed, the dialog says
"There is no package for this kind of install. Download one from
virtual-serial-studio.com." The main button is **Open the downloads page**.

## Download and install

**Download and install** shows "Downloading `<file>`..." with a progress bar and
**Cancel**. **Cancel** (or `Esc`) deletes what arrived and goes back to the first
page. When the file arrives, the page reads "Checking the download..." and Studio
compares the file with the SHA-512 in the signed update information. It uses the
file only when the two match.

The address of the file is in the signed update information. It must be an `https`
address. The project's releases are on GitHub, so the file comes from there. A
download follows a redirect only to another `https` address.

What happens next depends on how this copy of Studio was installed:

| This copy of Studio | After the download is checked |
|---|---|
| Installed with the Windows installer | "The update is ready. Studio will close and the installer will start. Windows asks for an administrator." **Install now** starts the installer. Studio then closes as Quit does. This stops the running ports. If you say no to the Windows prompt, nothing changes and Studio stays open. The installer shows its own pages. It updates in place, so the driver, the helper service and your COM numbers are kept. |
| Copied from the macOS disk image | "The update is ready. Quit Studio, then drag Virtual Serial Studio onto Applications in the window that opens." **Open the disk image** opens it. Studio does not replace itself. |
| Installed from a `.deb` or `.rpm` package on Linux | The dialog shows the command, `sudo apt install <file>` or `sudo dnf install <file>`, with a copy button. Where `pkexec` exists, **Install** runs it, and the system asks for an administrator. **Show in folder** shows the file. If the install does not work, the dialog says "The package could not be installed. Use the command above." If the install works, the dialog says "Restart Studio to use the new version." |
| Unpacked from a zip or another archive (Windows, macOS or Linux) | After Studio checks the download, it puts the file in your Downloads folder. The dialog says "The download is in `<folder>`. This copy of Studio was unpacked from an archive, so unpack the new one in its place." **Show in folder** shows the file. |

**Not now** keeps the checked file for this run. **Update...** in About then goes
directly to this page. When Studio next starts, it deletes what an earlier run
left in its download folder. Studio never raises its own rights. Every step that
needs an administrator is a prompt from the system, for a program that the system
starts.

If a download fails, the dialog has the title "Could not download the update". It
names what failed and offers **Try again** and **Close**. It says one of three
messages:

- "Studio could not reach the update server. Check the connection and try again."
- "The download was not the file that was published, so it was deleted."
- "Studio could not save the download."

Nothing is installed, and Studio is as it was.

If Studio cannot start the installer or the disk image, the dialog has the title
"Could not start the installer". It says "Studio could not start `<file>`. It is
in `<folder>`." It also offers **Show in folder**.

## Turning the check on or off

- In **Tools → Settings**, the **Updates** group is at the foot of the **General**
  page. It has *Check for updates automatically* and *Include pre-release
  versions*. The check box in the Updates tab of About is the same setting as the
  first one. Both apply at once. The description of *Include pre-release versions*
  is "Offers release candidates as well as finished releases."
- When the automatic check is on, Studio looks at the clock every 30 seconds. It
  makes a check when it started at least 60 seconds ago and the last check was at
  least a day ago. A developer build makes no check by itself. A check that fails
  by itself is silent. Studio tries it again an hour later, up to three times.
  After the third retry fails, Studio waits until a day after the first failure.
- If it is off, Studio checks only when you use **Check for updates...** or
  **Check now**.
- An administrator turns the check off for everyone on a computer with
  `"update_check": false` in the policy file. See [Where Studio looks for
  plugins](plugins.md#where-studio-looks-for-plugins) for where the file is. See
  [the plugin framework](../plugins.md), section 8.6, for the place of the key.
  Studio then makes no check by itself and none by hand. **Check for updates...**
  and **Check now** are disabled. The Settings check boxes are disabled with "Set
  by your administrator." The sentence in About reads "Update checks are turned off
  by your administrator."
- The update check ignores a policy file that cannot be trusted. It then follows
  your setting.
- `vss_cli` makes no update check. A computer that runs without a window is
  updated by whoever sets it up.

## A build with no update key

Studio checks the signature of the update information against keys that are
built into the program. The releases of Studio have such a key. A program that
somebody built with an empty list of keys cannot check for updates, and it makes
no request to check. In such a build:

- **Help → Check for updates...** is disabled, and its tooltip says "This build
  cannot check for updates."
- The Updates tab of About shows "This build cannot check for updates." as the
  newest version and "Never" as the last check. **Check now** and the *Check for
  updates automatically* check box are disabled, and there is no **Update...**
  button.
- In **Tools → Settings**, both check boxes in the **Updates** group are
  disabled, with the note "This build cannot check for updates."
- The first-start banner is never shown, so the question is not asked and no
  answer is stored. Nothing runs on the timer.
- No request is made, so nothing is sent to anyone.

A build that has a key behaves as the rest of this page says. If
your administrator also turns update checks off, the sentence is "Update
checks are turned off by your administrator." in place of this one.

## What is sent

A check is one HTTPS request for one file,
`https://virtual-serial-studio.com/updates/v1/feed.json`. It has no query string,
no cookie and no body. Its `User-Agent` is the fixed text `VirtualSerialStudio`.
The text has no version and no system in it. Studio downloads the whole file and
chooses for itself, so the site is never told which version you have.

The server sees what any web server sees. This is the address that the request
came from, and the time. Studio uses your system's proxy settings. It never
ignores a certificate error. A file larger than 64 kB is cut off and refused.

`vss_gui --check-tls` says whether this copy can make the secure connection that
the check needs. It prints "TLS is available." and exits with 0. Otherwise it
prints "TLS is not available." and exits with 1. It makes no connection.

An Ed25519 key signs the file. Studio checks the signature with a key that is
built into it. It refuses a file that does not verify. A build with no key cannot
verify any file, so it makes no request. Studio also refuses a file that is older
than one that it accepted before. An update is always newer than the version that
you run.

A download is made only after you say yes. It comes from the address in the
signed update information. This address is the project's releases on GitHub, and
GitHub sees the request as it sees any download.

Studio sends nothing about you, your computer or how you use Studio. No
licence is sent, because there is no activation server and no licence check
over the network. There is no usage data, no crash report and no account. See
the [privacy page](https://virtual-serial-studio.com/privacy.html) for the
same statement.
