# Windows

## Old programs on Windows

Many programs that talk to serial equipment were written long ago. They are
often 32-bit, they open one fixed port, and they have habits that a port made by
Studio has to meet. This is what to set up, and what to expect.

### 32-bit programs

The driver is 64-bit (x64 and ARM64). There is no 32-bit Windows driver, and the
Windows release is for x86-64. A 32-bit program on 64-bit Windows reaches the
driver as it reaches any COM port. Windows passes the serial requests through
unchanged, because they carry no pointers.

A small 32-bit test program and a script run it against the driver. The tests
pass in the project's Windows 10 and Windows 11 test machines, on both drivers.
The tests are W1 to W5 and T1 to T7 in
[drivers/windows/README.md](https://github.com/iainchesworthlabs/virtual-serial-studio/blob/develop/drivers/windows/README.md).
T7 restarts the helper service while a program is attached, and is for the
user-mode driver only.

There is no 32-bit Windows test machine. The 32-bit program runs under the
32-bit layer of 64-bit Windows. An old program does the same on a current PC.
Your program can do something that these tests do not do, so try it.

### The name a program opens

A program opens a port by name, and there are two spellings:

- `COM3`, and the other names up to `COM9`, work in every program.
- `\\.\COM12` is the form that works for every number. A program that builds the
  name as `"COM%d"`, and not as the C string `"\\\\.\\COM%d"`, cannot open
  `COM10` or above. Windows reads the short form only up to 9.

For an old program, choose a number from 1 to 9 and keep it. Pick it in **Add
port** (the **COM number** field) or with `vss_cli virtual --com=3`. See [Choosing a
COM number (Windows)](#choosing-a-com-number-windows).

A program can keep its port in a setting file, for example `CommPort=3`. It then
finds the same port in every run. A program that lists only `COM1` to `COM4`
needs a number in that range. You can give it a number in that range if the real
ports on the PC leave one free.

Make the ports with the numbers that the program expects, before you start the
program. Many old programs fill their list of ports one time, when they start. A
port that is made later, or that comes back later, is not in the list until you
start the program again.

### Programs that try every port

Some programs look for their equipment when they start. They open `COM1`,
`COM2` and so on up to `COM16`, one after the other. Studio's driver ports
behave like real ports here:

- **One program has a port at a time.** A second open of a port that a program
  holds fails with "access denied". The same happens on real hardware. A probe
  that meets a port held by another program moves on to the next port.
- **A probe that finds your port can keep it.** If the first program to start
  probes all 16 ports and keeps what it finds, it can take a port for another
  program. Start the programs one at a time, in the order in which they must
  claim their ports. Watch the Ports list. **Waiting for program** becomes
  **Program connected** when a program opens the port.
- **Fixed numbers give the same result each time.** If the ports are at `COM3`,
  `COM4` and `COM5`, a program that probes finds them where it expects them. It
  finds them in the same order in every run.

### What stops when Studio does

Studio's driver ports belong to Studio. Studio removes them when it quits, or if
it stops without warning. A running program loses its port at that moment. The
program can stop or show an error. If you close the window, Studio does not
quit. See [When the window is closed](setups.md#when-the-window-is-closed).

If the helper service or the driver restarts, it removes the ports that your
programs had open. Studio then shows a banner. **Recreate ports** makes the
ports again with the COM numbers that they asked for. A program must open its
port again. The banner says "Some COM ports were lost. The helper service or the
driver was restarted and removed the ports your programs had open."

## Choosing a COM number (Windows)

Many older programs open one fixed port, for example `COM3`. Some keep the port
in a setting file. Some list only `COM1` to `COM4`. You can give a port from the
Studio driver the number that you choose, as in Device Manager's *Advanced > COM
Port Number*. The program then always finds the port.

From the command line:

```
vss_cli virtual --kind=windows-driver --com=3
```

or in a saved topology, as an optional field on a virtual port (1 to 255):

```json
{ "name": "master", "kind": "virtual", "virtual_kind": "windows-driver", "com_number": 3 }
```

Studio also remembers the number that it was asked for and saves it with the
topology. If you make a port from the command line or a setup file with no
`com_number`, the port gets the number that Windows gives it. This is the lowest
number that is free in the COM name database of Windows. The same slot keeps its
number from one run to the next. A different order of creation can give a
different number.

The window's *Automatic* in **Add port** chooses differently. It prefers a number
that Windows keeps and that nothing uses. See
[Virtual port](adding-ports.md#virtual-port).

In the window, choose the number in **Add port** (the **COM number** field,
*Automatic* by default). You can also select a driver port and press **Change...**
beside its **COM number** in the Inspector. The change restarts the port. If a
program has the port open, the window tells you and refuses until the program
lets go. If the program will not let go, use
[Release port](connecting-ports.md#when-a-program-will-not-let-go-of-a-port-advanced).
The library does the same (`set_driver_com_number`, `studio::set_com_number`).

What to know:

- **The helper service is needed.** A COM number is held in Windows' COM name
  database, which only an administrator can change. The service
  `vsscom_helper` does what Device Manager does for you. The Windows installer
  and **Set up Virtual Serial Studio** (see [Installing and removing Studio on
  Windows](#installing-and-removing-studio-on-windows)) install it. Without the
  service, a port without a number is made as before. A request for a number
  fails with a message that says so.
- **A number that another device has is refused.** The number of a real port, a
  com0com port or an unplugged device of another kind is "taken". Such a device
  keeps its number for when it comes back. A number that only a removed Studio
  port used is free again. Studio clears the number when you ask for it. If a
  number is refused, Studio makes no port and says which number it refused. The
  number stays free.
- **Automatic takes a number that the computer had before.** A new port on
  *Automatic* takes the lowest COM number that Windows kept and that no port uses.
  It never takes a number below `COM3`. If you delete `COM17` and make a port
  again, the port gets `COM17`. Windows makes a number that it had before in a
  fraction of a second. A number that it never had takes about 30 seconds, while
  Windows installs a device for it. The window shows that Studio is busy. Right
  after you delete a port, Windows counts its number as taken for about 45
  seconds.
- **To change the number of a port that exists, first close the program that uses
  it.** The port restarts. This takes a second or two. For that time the port
  loops back. Bytes that wait continue afterwards. If a program opens the port at
  that instant, Windows will not restart the port again until the port is removed
  and made again.
- Programs that open ports by name must write names above `COM9` as `\\.\COM12`.
  Most programs do not do this. A program that opens `"COM%d"` fails above 9. For
  such a program, choose a number from 1 to 9.

## Installing and removing Studio on Windows

### The signature on the Windows files

The Windows build is test-signed. The installer, the uninstaller, the programs and the
virtual COM port driver carry a certificate from a test certificate authority of Iain
Chesworth Labs. Windows does not know this authority. The names of the files end
with `-testsigned`. A signature that Windows trusts on every PC is planned.

On a PC that does not trust the authority, this is what occurs:

- **The installer starts after a warning.** Windows can show "Windows protected
  your PC". First [check the download](../downloads.md#verify). Then choose
  **More info** and **Run anyway**. The policy of an organisation can remove this
  choice.
- **The permission prompt shows an unknown publisher.** This also applies to the
  prompts that Studio opens later.
- **Smart App Control can block Studio.** This is a Windows 11 feature. It has no
  exception for one program. If it is on and it blocks Studio, Studio does not
  run on that PC. We do not recommend that you turn it off for Studio.
- **Studio installs, but the driver does not.** Studio cannot make a `COM` port
  that other programs can open. Real serial ports and network ports work without
  the driver. If com0com is on the PC, Studio can use its ports.

To install the driver, the PC must trust the test authority. The script
`bin\driver\trust\install-trust.ps1` does this, and it needs the two public
certificates of the authority. The download does not contain them, and they are
not published.

If you trust an authority, Windows accepts every program that the authority
signs. Do this only on a PC that you own.

Windows test signing mode is not a solution. The driver setup refuses the driver
in that mode also.

### The installer and the zip

The Windows release has an installer, `virtual-serial-studio-<tag>-windows-x86_64.exe`,
and a `.zip` with the same files. The zip is the way to run Studio without
administrator rights. It also carries the driver files in `bin\driver`, so
**Set up Virtual Serial Studio** works from it.

The installer puts Studio and `vss_cli` in `Program Files\Virtual Serial Studio`
for all users. It asks Windows one time for administrator rights, when it starts.
It adds a Start menu entry and an uninstaller in Apps & features. If you install
over an earlier version, the installer replaces the earlier version.

If Studio or `vss_cli` runs from the install folder, the installer closes the
program first. This stops the ports of the program. The ports start again the
next time you open Studio. If the installer cannot close the program, it says so
and stops.

- **PATH.** One page offers to add the folder of `vss_cli.exe` to the system PATH.
  Then `vss_cli` runs from any terminal that you open afterwards. The box is not
  ticked. In a silent install, `/S /ADDTOPATH=1` adds the folder. This works for a
  PATH of any length. The uninstaller takes the folder out again.
- **Plugins.** One page shows the plugins that come with Studio. The box of each
  plugin is ticked. Clear the box of a plugin that you do not want. An upgrade keeps
  your selection. In a silent install, `/BOARDS=0` leaves the Boards plugin out and
  `/BOARDS=1` installs it.
- **The driver.** Another page, with its box ticked, installs the user-mode virtual
  COM port driver and its helper service. If a Virtual Serial Studio driver is
  already installed, the page says which version. The page offers to update an
  older driver. It leaves a driver of the same version as it is, with an unticked
  box, *Install the driver again (repair)*. It leaves a newer driver alone. An
  update restarts the helper, so ports that are open are closed. Windows can ask
  for a restart. In a silent install, `/S` updates the driver only when the driver
  in the installer is newer. `/DRIVER=0` leaves the driver and the helper alone.
  `/REPAIRDRIVER=1` installs the driver again.
- **When Windows does not trust the driver files.** The installer installs Studio
  anyway. The driver is not installed, and the installer says why. The installer
  adds no certificate and does not turn on test signing. See [The signature on the
  Windows files](#the-signature-on-the-windows-files). When the PC trusts the
  certificate, choose **Set up Virtual Serial Studio** in Studio. The file
  `driver-setup.log` in the install folder says what happened.

To remove Studio, use Apps & features or `Uninstall.exe`. If Studio runs, the
uninstaller asks first, because closing Studio stops its ports. A silent
uninstall (`Uninstall.exe /S`) returns at once and goes on in the background
for a few minutes. To wait for it to finish, as a script must, start it
as `Uninstall.exe /S _?=<install folder>`. The uninstaller
removes these items:

- the programs
- the helper service
- the COM ports that Studio made
- every Virtual Serial Studio driver package in the driver store, older versions
  included
- the PATH entry

The uninstaller also removes the **Start when I sign in** entry of every
signed-in user. It notes in the running setup of each user that the ports were
stopped. A Studio that you install again then offers the ports with **Start
again** and does not start them by itself.

If the uninstaller cannot remove the helper service, it still removes the rest.
It says that the helper stays, and `driver-remove.log` stays in the install
folder. An uninstall that you run as `Uninstall.exe /S _?=<folder>` removes the
same things but leaves `Uninstall.exe` and the folder.
