# When the operating system asks, or says no

Windows, Linux and macOS each protect the computer in ways that can stop a
serial program or a network listener. Studio looks at these for you in **Tools →
Setup check**. It says what it found and tells you the smallest thing to do. It
follows three rules:

- **It tells you before anything happens.** Studio shows you exactly what it will
  do. It never raises its own rights, never changes a firewall rule and never
  changes a system setting without a button that you press.
- **It says "Not checked yet" when it cannot tell.** It does not guess.
- **It never turns a protection off.** The fix is always a narrow permission or a
  command that you run yourself.

## Windows

**The driver and its helper service.** A COM port that other programs can open
needs a driver. The Setup check row *Virtual port driver* says which driver
Windows has. It is the Virtual Serial Studio driver (with its version) or com0com.

When Studio lacks a piece of its own set-up, it names the problem in three
places. They are the row, the start page and the error message for a port that
Studio cannot make. The messages are:

- "The Virtual Serial Studio driver is not installed"
- "The Virtual Serial Studio helper is not installed"
- "The Virtual Serial Studio helper is not running"
- "The Virtual Serial Studio helper is out of date"
- "Your account cannot use the Virtual Serial Studio helper"
- "The Virtual Serial Studio driver on this PC needs updating"

Each message has one button, **Set up Virtual Serial Studio**. If the driver is
older than the one that comes with this copy of Studio, the button is **Update
the driver**.

The button opens the *Set up Virtual Serial Studio* dialog. The dialog installs
or repairs the driver and the helper service through one Windows permission
prompt. The prompt names the program and its publisher. Studio itself keeps
running without administrator rights.

Nothing is downloaded. The files come from this copy of Studio. Studio checks the
signatures first. If Windows does not trust the signatures, Studio installs
nothing and says so. This occurs on most PCs, because the driver is
[test-signed](windows.md#the-signature-on-the-windows-files).

The helper restarts. This closes the ports that are open, and Studio offers to
make them again. An update can also ask for a Windows restart before the new
driver is used.

The dialog shows the same set-up as a command. You can run the command in a
terminal that you open as administrator. **Copy details** copies what the check
found, for a request for help.

If neither driver is installed, the row offers **Install com0com** instead. It
shows the steps and a link to the project page. Studio installs nothing for you
there.

Studio reads three driver versions. They are the version in the Windows driver
store, the version that comes with this copy, and the version that the running
ports use. The Setup check, the About tab of **Help → About** and the set-up
dialog say in words which version is older, the same or newer. Nothing needs an
update when the installed version is the same or newer.

**Administrator rights.** Studio and its command line run as you. None of them
asks for administrator rights when it starts. A step that needs administrator
rights asks Windows for permission when you press its button. Examples of such
steps are a new com0com pair, the set-up of the driver and a firewall rule.

Windows shows its own **User Account Control** window. That window is the
permission.

The Setup check row *Administrator rights* reads one of three ways:

- If the Virtual Serial Studio driver is installed, the row says that the driver
  makes ports without administrator rights.
- If Studio already runs as administrator, the row says that Studio can create
  linked pairs.
- In all other cases, the row says that a new linked pair needs administrator
  rights once for each pair. It also says what Windows will ask. If your account
  is an administrator, Windows asks you only to confirm. If it is not, Windows
  asks you to type an administrator's password. The row offers **Restart as
  administrator**.

**Restart as administrator** restarts the whole program with those rights. The
new Studio starts the same ports. If you decline the prompt, Studio keeps running
as before and says so.

**Windows Firewall.** Nothing is asked while Studio listens on this PC only
(`127.0.0.1`). When a network endpoint waits for other computers on `0.0.0.0` or a
network address, Windows Firewall blocks them until a rule allows the connection.
The *Network endpoint* dialog then shows **Check Windows Firewall for this port**.
The Setup check shows a *Windows Firewall* row. The button and the row open a
dialog that says:

- What Windows Firewall will do to this port, from its rules. Studio only reads
  the rules.
- The one rule that Studio can add. The rule is for this program, one protocol and
  one port. It is for computers on your local network only. It is for the network
  that you are on now (private, domain or public) and no other network. When the
  PC is on all three at once, the rule is for the private network, because a rule
  never covers every network.
- The same rule as a `netsh` command, if you prefer to run it yourself.

**Allow in Windows Firewall** starts a small helper (`vss_cli`, the command line
beside the program) through the Windows permission prompt. The helper does that
one thing and refuses any program that is not Studio. Studio never changes a rule
that blocks the program. Studio also never changes the *Block all incoming
connections* setting. The dialog says where to change them.

The Setup check row shows the same facts. Its buttons are **Allow through the
firewall** (or **How to allow it** when this build cannot add the rule) and **How
to change it**. The row looks at ports that listen with `tcp-listen://`,
`udp-listen://` and `rfc2217-listen://`, including addresses that end with
`?allow=`.

The rule is named for the program, protocol and port, for example `Virtual Serial
Studio vss_gui.exe TCP 4001`. Remove it in Windows Defender Firewall (the name
starts with *Virtual Serial Studio*), or with `netsh advfirewall firewall delete
rule name="<the name>"`. The dialog shows the command that adds the rule, not the
command that removes it.

The same check is available from a terminal and changes nothing:

```
vss_cli permissions check --listen=tcp-listen://0.0.0.0:4001
```

## Linux

**Serial devices.** The group that owns a device decides who can open it. For
`/dev/ttyUSB0`, the group is `dialout` on Debian, Ubuntu and Fedora and `uucp` on
Arch. The Setup check has three rows for this:

- *Pseudo terminals* shows whether `/dev/ptmx` exists. New virtual ports need it.
- *Serial port group membership* shows whether your account is in the `dialout`
  group. **How to add me** shows `sudo usermod -aG dialout $USER`.
- *Real serial devices*

If Studio finds serial devices, the row *Serial device access* reads the owner and
mode of each device. The row says which of four things is true:

- You can open the device.
- Your account is not in the group. The dialog shows
  `sudo usermod -aG dialout <you>`. If `pkexec` (polkit) is installed, the row's
  button is **Add me to the group**. The dialog then has **Add me to the dialout
  group** (it names the group of the device). This button asks your desktop for
  your password and runs that one command. Without `pkexec`, the button is **How
  to add me**. Sign out and back in afterwards.
- Your account is in the group, but this login does not know yet. Sign out and
  sign in again, or run `newgrp dialout` in one terminal.
- The group cannot read and write the device. The dialog
  shows the `ls -l` command. Studio does not change device permissions, because
  that is a system setting.

**When the file permissions allow it and it is still refused.** AppArmor, SELinux,
Flatpak and Snap can refuse a device. They can also refuse the folder where Studio
keeps its link names. That folder is `$XDG_RUNTIME_DIR/vss` when that variable is
set, as it is in a desktop login. Otherwise Studio tries `/run/vss` first and then
`/tmp/vss`. `VSS_VPORT_DIR` names another folder.

Studio recognises this when the system refuses a device that the permissions
allow. The *Confinement* row shows only when something confines the program. The
row gives the fix for the confinement that applies:

| Confinement | What Studio shows |
|---|---|
| Flatpak | `flatpak override --user --device=all <application id>` |
| Snap | `snap connections <snap>`. A serial device needs the `serial-port` interface connected. |
| AppArmor | the lines to add to `/etc/apparmor.d/local/<profile>` (devices, pseudo terminals, link folder) and `sudo apparmor_parser -r /etc/apparmor.d/<profile>` |
| SELinux | `sudo ausearch -m AVC,USER_AVC -ts recent`, then `audit2allow -M vss_studio` and `semodule -i`. Read what `audit2allow` proposes before you install it. |

SELinux in enforcing mode is normal on Fedora and Red Hat systems, so it is
information and not a problem. Studio never edits a profile or a policy.

**Firewall.** Studio cannot read `ufw` or `firewalld` rules without administrator
rights. When a listener is open to other computers and `ufw` or `firewalld` is on,
the *Firewall* row shows the command that opens the port. For `ufw`, the command
is `sudo ufw allow
4001/tcp`. For `firewalld`, the command is `sudo firewall-cmd --permanent --add-port=4001/tcp` and a reload.
If neither is on, the row says "Not checked yet", because `nftables` or `iptables`
can still filter.

`vss_cli permissions check --device=/dev/ttyUSB0 --listen=tcp-listen://0.0.0.0:4001`
prints the same facts.

## macOS

**Application Firewall.** Nothing is asked while Studio listens on this Mac only
(`127.0.0.1`). When a network endpoint waits for other computers and the firewall
is on, macOS shows its own question the first time one of them connects. The
question is *Do you want the application to accept incoming network connections?*
Choose **Allow**. macOS remembers the answer for each program.

The Setup check row *macOS firewall* says which case you are in. If you chose
*Don't Allow* by mistake, the row shows the two `socketfilterfw` commands that fix
it. You can also set the program to *Allow incoming connections* in **System
Settings → Network → Firewall → Options**. *Block all incoming connections*
overrides every program, so the row asks you to turn that setting off. Studio only
reads the firewall state. It never changes the firewall.

**Local Network.** From macOS 15, an app needs your permission to find and connect
to devices on your local network. macOS asks once. Studio cannot read the answer,
so the row *Local Network access* is information. The row says where the switch is
(**System Settings → Privacy & Security → Local Network**). Use it if you chose
*Don't Allow* and other computers cannot connect.

**Serial devices.** `/dev/cu.*` devices are ordinary files. An ordinary user can
open them. For this reason, the *Serial device access* row mostly says "You may
open the serial devices Studio found."

The row *Serial port access* has no group check on macOS and reads "Not checked
yet". If a device cannot be opened, look at its permissions in `/dev`.

If a USB serial adapter does not appear at all on a Mac with Apple silicon, macOS
can ask you to allow the accessory. The setting is **System Settings → Privacy &
Security → Allow accessories to connect**. Studio cannot read that prompt either.

**The App Sandbox.** The release runs without the sandbox. A sandboxed build needs
the entitlements `com.apple.security.device.serial`, `network.client` and
`network.server`. The *Confinement* row names them if the sandbox confines Studio.

**Downloaded builds.** The macOS release is a disk image for Apple silicon. Open
it. Drag `vss_gui.app` onto the `Applications` link. Eject the image. The file
`bin/vss_cli` is in the image beside the app.

Gatekeeper refuses to open the app the first time, until a release is signed and
notarised (see [Releasing](../releasing.md)). It says "cannot be opened because the
developer cannot be verified". Try to open the app once. Open **System Settings →
Privacy & Security**. Choose **Open Anyway** beside the message about `vss_gui`.

On macOS 14 and earlier, Control-click the app. Choose **Open**, then choose
**Open** again. You can also remove the quarantine flag with
`xattr -dr com.apple.quarantine /Applications/vss_gui.app`.
