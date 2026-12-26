# Troubleshooting

**No COM ports appear on Windows.** A virtual COM port needs a driver. The driver
is the Virtual Serial Studio driver or com0com. Open **Tools → Setup check**.

With neither, *Best available* falls back to an in-process loopback. Its path is
`loopback:<name>`, and other applications cannot open it. Pseudo terminals do
not exist on Windows.

**Windows would not make the port.** The message names the missing part. The
part is one of these:

- The driver.
- The helper service, if it is not installed, not running, out of date, or closed to your account.
- A driver older than the one that comes with this copy of Studio. The message
  is "The Virtual Serial Studio driver on this PC needs updating".

**Set up Virtual Serial Studio** in the dialog installs or repairs the part. For
an old driver, the button is **Update the driver**. **Copy details** copies what
the check found, for a request for help. See **Tools → Setup check** and [The driver
and its helper service](when-the-system-asks.md#windows).

**Windows does not trust the signature on the driver files.** The driver is
test-signed, so Windows accepts it only on a PC that trusts the test certificate.
Studio works without the driver, but it cannot make a `COM` port for other
programs. See [The signature on the Windows
files](windows.md#the-signature-on-the-windows-files).

**A COM number was refused.** Each message has its own meaning:

- `COM7 already belongs to another device on this PC` means that a real port,
  com0com or a removed port that keeps the name has this number. Pick another
  number, or remove the old device in Device Manager (*View > Show hidden
  devices*).
- `Choosing a COM number needs the Virtual Serial Studio helper service` means
  that the helper service, `vsscom_helper`, is not installed or is too old.
  **Set up Virtual Serial Studio** installs or updates it. Or leave the number on
  *Automatic*.
- `Choose a number from 1 to 255.` means that the number is outside that range.
- `A program has this port open` means that a program has the port open. Close
  the program, or use Release port in Advanced mode. Then ask again.
- `No more ports can be made` means that you hold 16 driver ports (or the driver
  holds 32 in all). Remove one.

A number that a Studio port once had and that you removed can be used again.

**A pseudo terminal path is shown but another program cannot open it.** On
Linux the path is `/dev/pts/N`. It exists only while Studio runs. Check the
permissions of the user who runs the program.

**A real device cannot be opened.** Another program can hold it, or it was
unplugged. Close the other program and try again. On Linux, add your user to
`dialout` and log in again. The setup check shows the command.

**Network peers cannot connect.** Check these items:

- Check the firewall. On Windows, the Setup check row and the dialog behind it in
  the Network endpoint dialog read the rules and show the missing rules. On Linux
  and macOS, the Setup check has a *Firewall* or *macOS firewall* row.
- Check that you listened on an address that the peer can reach.
- Check that the port number matches.

Test locally with `127.0.0.1` first. See [When the operating system asks, or says
no](when-the-system-asks.md).

**The counters do not move.** Check the state in the Ports pane (Advanced) or on
the setup's page. A port that is *Failed* or *Closed* does not carry traffic. Use
**Help → Why is nothing arriving?** In Advanced, also use the **Log** tab. It
records state changes and errors.

**Replies come too late.** Select the port (Advanced) and read **Longest delay in
the last minute** in the Inspector. It is the longest time that data for the port
waited inside Studio. A delay that you set on a link does not count. To compare the
ports, add the **Longest delay** column to the Ports table.

- **Under a few milliseconds:** Studio is not the cause. Look at the network, the
  adapter and the device.
- **Tens of milliseconds or more:** look for a program that keeps this computer busy.

**A port failed while running.** The row shows *Failed*, and Studio keeps the
links to it. Fix the cause. Then choose
**Stop** and **Start** in the port's menu on the diagram or in the Inspector
(Advanced). The port opens again.

**A device's port shows Waiting for device.** The device was unplugged, or it
stopped. Plug it back in. The port opens again by itself. If it does not, the
adapter can have no serial number. Plug it into the same USB socket.

A network client that you made with **Create anyway and keep trying** shows
**Retrying**. It connects automatically when the other computer answers. A port
you stopped shows **Stopped** and is not *Failed*. **Start** opens it. If the
device does not open, attach it again.

**Some COM ports were lost.** On Windows the banner says "Some COM ports were
lost. The helper service or the driver was restarted and removed the ports your
programs had open."

**Recreate ports** makes them again with the COM numbers that they asked for. A
program that had one open must open it again.

**The window stops answering, or the canvas is drawn badly.** When the window
does not answer for two seconds, Studio writes a line to `stalls.log` in its
local data folder. The line names the work that Studio did at that time. The
file stays on your computer. It is useful in a request for help.

If the canvas is drawn badly, choose **Software (CPU)** under **Tools → Settings →
Performance → Rendering**. Then restart Studio. Or start Studio one time with
`vss_gui --render=software`.

**The update check says "This build cannot check for updates."** The build has no
update key, so it makes no request. See [A build with no update
key](updates.md#a-build-with-no-update-key).
