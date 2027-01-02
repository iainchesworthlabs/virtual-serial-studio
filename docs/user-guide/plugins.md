# Plugins

**Tools → Plugins...** lists the plugins installed on this computer. A plugin
adds fixtures, generators, link behaviours or connections to other tools. Each
plugin runs as its own program, apart from Studio. Studio never downloads a
plugin. A plugin is a folder that you or your administrator put in a plugin
folder.

Studio runs a plugin that you switch on as a program of its own, apart from
Studio. Studio stops the plugin when you switch it off or close Studio. If the
plugin stops unexpectedly, Studio starts it again after a short wait. The waits
are 1, 2, 4 and then 8 seconds. After 5 failures in 10 minutes, Studio does not
start the plugin again and says so. **Start again** tries one more time.

Studio shows for each plugin how far this computer can keep the plugin apart
from your files and other programs (**Isolation**). On Windows, Studio runs a
plugin in its own sandbox. On Linux and macOS, Studio does not keep a plugin
apart yet. An official plugin runs without that, and the page says so. If this
computer cannot keep a plugin that is not official apart, the plugin does not run.
You can allow it for that version with **Run without isolation...**.

## The list and the detail

The page shows a card for each plugin, under what the plugin is for. A box at the
top filters the cards by name (**Filter plugins**). Click a card, or press Enter on
it, to see its detail. **All plugins** or Escape goes back to the cards.

A card shows these items:

- The plugin's name.
- A line that says what the plugin does, or how many protocols it has. A plugin that
  is not official also has a line with who stands behind it, for example "Signed by
  Example Ltd".
- A switch that is on or off.

A card has a state under the name only when the state is neither On nor Off,
such as Needs your decision or Stopped. A card with a state is one to read. The
cards that need attention (Needs your decision, Stopped and Can't be used) are
first, and the others follow by name.

A copy of a plugin that is Not used sits beside the other copy of the same plugin.
The other copy runs. The Not used copy has a state and no switch.

A chip at the top says how many plugins are on (for example **3 on**). When any
plugin needs attention, the chip says that instead (**1 needs attention**, **2
need attention**).

Under the cards, **Add a plugin...** adds a plugin. **More options** has **Import a
key...**, **Open the plugin folder** and **Check again**. **Check again** looks
through the plugin folders again and says how many plugins it found. If no plugin
is installed, the list says **No plugins are installed** and has **Open the plugin
folder**. Under that is the machine plugin folder, with a button that copies its
path. The detail has **Remove plugin...** and **Copy details** at the bottom.

**Copy details** copies these items about the plugin:

- The id, the version and the state.
- The reason code and the fingerprint.
- The signing key id.
- Who the plugin is installed for.
- The isolation and the host's own message.

It copies nothing of the files or the settings of the plugin.

A note can appear at the top of the window. Only one note appears at a time. The
notes are:

- **A policy file was found on this computer and could not be trusted, so only
  official plugins will run.** (with **Copy details**)
- **Your administrator allows only official plugins on this computer.**
- **Your administrator installs the plugins on this computer. Plugins in your own
  plugin folder are not used.**
- **Official plugins need a Pro licence.** (with **Licence**)

A line on the card or in the detail says who stands behind the plugin:

| Line | Meaning |
|---|---|
| Official | Signed by Virtual Serial Studio. Only these plugins show the Virtual Serial Studio badge |
| Signed by *name* | Signed with a key that you or your administrator accepted. Not verified by Virtual Serial Studio |
| Signed by an author you have not approved | Signed with a key that is not on this computer, so Studio cannot check the signature |
| Unsigned | Nobody signed it. Studio cannot tell who made it or whether it was changed |

A signature shows who made a plugin and that its files are unchanged. It does
not show that the plugin is safe. A plugin says things about itself, such as its
name, its description and its messages. Studio shows these things as plain text.
Studio never uses them to decide what it shows about the plugin.

A plugin has one of these states:

- On
- Starting
- Off
- Needs your decision
- Blocked
- Not isolated
- Not used
- Needs a licence
- Stopped
- Not compatible
- Can't be used
- Not installed

## What the detail shows

The detail starts with the plugin's name and its state. Under that, a note says
why the plugin is in that state and what to do about it. The next step is a
normal button under the note. Examples are **Start now**, **Review and decide**,
**Show the copy that is used**, **Licence** and **Start again**. **Copy details**,
**Show log** and **Run without isolation...** are quiet buttons.

If the licence
check of a plugin failed, the detail says so under the note. It says **This plugin
did not accept the licence** and what the plugin reported.

The detail then shows these parts, from the top:

- **What it adds** shows a fixture, a generator, a decoder, an analysis tool, a link
  behaviour or a connection.
- **Description**, **Version** and **Made by**.
- **Status** shows what the running plugin says about itself, if it says anything.
- **Signature** says who stands behind the plugin and that a signature does not
  show the plugin is safe. Only an official plugin has a **Virtual Serial Studio**
  badge next to the sentence. If Studio does not have the key that signed the
  plugin, **Import the author's key...** is under the sentence.
- **Signing key** is for a plugin signed by an author whose key you accepted. It
  shows the key's id and the day you accepted it, with **Remove this key...**.
- **What it may do** lists what the plugin asks to be allowed to do. It has one
  sentence for each permission. If the plugin gave a reason, the sentence has the
  reason of the plugin in quotes. The permissions that give a plugin the most have
  a warning. A permission that you turned down is marked **Not allowed**. **Change
  what it may do...** opens the question again. It is disabled for a plugin that
  your administrator installed (**Set by your administrator**).
- **What it runs** lists what Studio runs of the plugin, such as one generator or
  one decoder. Each entry has a state and **Remove**. The state reads Not running,
  Waiting, Starting, Running, Stopping or Refused. If nothing is set up, it says
  **Nothing is set up yet.** If a panel of the plugin makes what it runs, it says
  **Open** and the title of the panel **to set it up.** An entry that a panel made
  has **Stop** and the line **Started from the panel**. A refused entry says why
  and shows the words of the plugin as plain text. **Add...** has a menu with an
  entry for each thing the plugin adds, except what a panel makes. An entry is
  disabled in two cases. The plugin allows no more of that kind, or the plugin
  needs a secret, which Studio cannot ask for yet. The tool tip of the entry gives
  the reason. If an entry needs a port, a name or a file, Studio asks for it
  first. The question is called **Add** and the name of the entry. A file or a
  folder has the button **Browse...**. A setting for several ports is a list with
  a check box on each port. **Add** stays disabled until every field has a value.
  Studio keeps the list for the next start. The instances that a panel made are
  not kept.
- **Panels** has the button **Open** and the title of the panel, for each panel of
  the plugin. The button is disabled when the plugin is off or it stopped. Pressing it
  closes the page and opens the panel.
- **What it found** appears under a decoder. It is a table of the newest frames
  and problems with **Time**, **Place**, **Direction**, **What** and **Kind**. The
  words in it come from the plugin.
- **Used in this setup** lists the parts of the open setup that use the plugin,
  each with **Show**, or says **Not used in this setup.**
- **Technical details** come last, because they matter less. **Fingerprint** has
  a button that copies it. **Expires** appears for a plugin that has an end date.
  **Licence** says whether your licence includes an official plugin and, if it does
  not, why. **Timing** reads **Timed by Studio**, **In the path of the data** or
  **Beside the data**. A line under it explains the value. For **Timed by Studio**,
  Studio carries out the rules of the plugin itself. For **In the path of the
  data**, data on a link waits for the plugin, for up to a number of microseconds
  each time. For **Beside the data**, the plugin watches and acts, and data never
  waits for it. **Isolation** reads **Full**, **Partial** with the parts that are
  not in place or **None on this computer**. For a plugin that you allowed to run
  without isolation, it reads **None. You allowed this on** and a date, with
  **Undo**.
  **Installed for** reads **Everyone on this computer**, **You only** or **Came
  with Studio**. **Folder** has the path, **Show in folder** and a button that
  copies the path.
- **Recent messages** and a number shows the lines that the plugin wrote to its
  log, with **Copy**. The lines come from the plugin and are shown as plain text.

## Deciding about a plugin

A plugin that is new to Studio, or whose files changed since you allowed it,
needs your decision before it can run. Switch it on, or choose **Review and
decide**. The question has one of these names:

- **Switch on** *name*? for an official plugin.
- **Run a plugin from** *author*? for a plugin signed by an author whose key you
  accepted.
- **Run an unofficial plugin?** for a plugin that is unsigned or signed with a key
  that is not on this computer.

The question says who stands behind the plugin. For an unofficial plugin, it says
that the plugin can do anything that Studio can do. It also says that Studio
cannot tell who made the plugin or whether it was changed. It lists the plugin's
name, version and fingerprint, what it adds and, under **It asks to:**, each
permission it asks for.

A permission that the plugin needs is a row marked **Needed**. A permission that
the plugin marks as optional has a check box, ticked, that you can untick. The
permissions that give a plugin the most have a warning. The last line says how
far Studio can keep the plugin apart on this computer.

The dialog starts on **Cancel**, and Enter alone cancels. The button that says yes
reads:

- **Switch on** for an official plugin.
- **Run this plugin** for a plugin signed by an author whose key you accepted.
- **Run anyway** for a plugin that is unsigned or signed with a key that is not on
  this computer.

If Studio does not have the key that signed the plugin, **Import the author's
key...** is also in the question. If this computer cannot keep a plugin that is
not official apart, the button reads **Decide anyway**. The plugin still does not
run until you choose **Run without isolation...**. This works only where your
administrator allows it.

Studio keeps your answer for that version of the plugin only. If the files of the
plugin change, Studio asks again.

Studio says that you allowed an earlier version
(**You allowed an earlier version of this plugin. Look at what changed before you
allow this one.**). It also lists what the new version asks for beyond the version
that you allowed (**It asks for more than before:**). **Change what it may do...**
in the detail of a plugin asks again for the permissions. It is disabled for a
plugin that your administrator installed.

## Accepting an author's key

An author of plugins publishes a small public key file. The name of the file ends
in `.vsskey.json`. To accept the key of an author:

1. Choose **More options**, then **Import a key...**.
2. Pick the file in the picker called **Choose an author's public key file**.

    Studio asks **Approve the key of** *author*? It shows the author's name, the
    key's id, its fingerprint in groups of four and where the file is.

3. Compare the fingerprint with the one that the author published on their website or sent you.
4. Tick **The fingerprint is the one the author published**.
5. Choose **Approve this key**.

**Approve this key** stays disabled until you tick the box.

Studio warns you if the key file is inside the folder of a plugin. The warning
says that anyone who can change the plugin can change the key file. So compare the
fingerprint with one from another source. Studio refuses a file that is not a
plugin key file and says **That file is not a plugin key file.** Studio also
refuses a key whose id is already on this computer and says so.

Studio never looks for key files in the folder of a plugin. When you accept a
key, no plugin switches on. Each plugin still needs its own decision.

**Remove this key...** in the detail of a plugin first asks **Remove the key of**
*author*? The question says **Plugins signed with this key stop running and ask
again.** Then **Remove key** takes the key back. The plugins signed with it stop
running and ask again.

## Running a plugin without isolation

Studio runs a plugin apart from your files and other programs when this computer
can. When it cannot, Studio shows a plugin that is not official as Not isolated.
Where your administrator allows it, **Run without isolation...** lets you run that
version of that plugin. The plugin then has your own access to your files, the
network and other programs.

The question stays on **Cancel**. The button **Run without isolation** works only
after you tick **I understand that Studio is not keeping this plugin apart**.
**Undo** in the Isolation row takes that permission back.

## Plugins in the rest of the window

- **Toolbox (Advanced).** A **Plugins** group under Ports and Bundles has a tile for each fixture type of a plugin that is switched on. A plugin that is in the state Starting, that needs a licence or that stopped keeps its tile. The tile is disabled and says why. A plugin that is switched off, is blocked, is not isolated or is not used has no tile. A plugin that needs your decision, is not compatible or cannot be used also has no tile. The tool tip of a disabled tile gives the reason. A tile's top right corner has the plugin mark, and its menu has **Show in Plugins**.
- **A fixture type on the canvas.** The tile of a type opens the Add sheet for that type. Press Enter or Space on the tile, or double-click it, to add the port at a free spot. Drag the tile onto the canvas to add it where you drop it. A tile that is disabled cannot be dragged. Studio makes a mock port named for the type, and asks the plugin for one instance there. The port then says whose type stands at it, on the canvas and in the Inspector. If the type has more settings than the port, the sheet asks for them under **Settings**. An example is a recording to play. A setting that has no value yet must get one before **Add** works. A path has the button **Browse...**. Studio keeps the settings with the setup. When you open the setup, Studio asks the plugin for the same instance. If the file that the type needs is not there, the port stays. The canvas marks the port **File missing**, and the Inspector says which file. A type that has no room for one more instance opens Plugins instead. That is where such an instance is added. Undoing the placement takes the port, the part and the plugin's instance back. Redo makes the port again and asks for one instance again. If the type cannot be placed when you drop the tile, Studio says so and adds nothing. Deleting the port takes the plugin's instance away with it, and Undo brings both back.
- **Ports.** A port that a plugin provides says so in the Inspector (**Provided by**). While its plugin is not available, the port stays open and sends nothing. The canvas marks the port **Plugin not available**. The Inspector says why. It also offers the action that helps: **Switch on**, **Review and decide**, **Licence**, **Start again** or **Show in Plugins**. Studio keeps the settings of the port.
- **Notices.** One notice at a time appears at the top of the window. A notice appears when:
    - A new plugin is found (**Review and decide**).
    - A plugin changed since you decided about it and was stopped (**Review and decide**).
    - A plugin that your setup uses stopped (**Plugins** and **Start again**).
    - A plugin was withdrawn (**Plugins**).

    A notice never takes the focus. **Dismiss** hides the notice.
- **Panels.** A plugin can have a panel. A panel is a tab beside the Monitor. The plugin fills the tab, and Studio draws it. For example, Diagnostics and replay has the panel **Recorder**. A panel has a tab while it has something to show. For example, the tab **Bus health** comes when you switch Bus health on for a port. It goes when you switch it off for the last one. The tab opens beside the Monitor, and the Monitor stays in front. A tab that you look at does not go by itself. To open any other panel, press **Panels** after the last tab. The menu lists every panel by what it is for, with a check mark for those that have a tab. You can also choose a panel in **View → Panes**, or press **Open** on the page of the plugin in Plugins. A panel that you open stays open, and a panel that you close stays closed, also after Studio starts again. **Reset layout** shows only the panels that have something to show. A panel can add an entry to the menu of a port or a link, and that entry opens the panel too. A panel is an Advanced tab. If you are in Simple mode, Studio goes to Advanced mode when you open one. A panel is there only while its plugin is on and running. The panel starts with one line. It has the name of the plugin, what the panel is for, and **Configure**. **Configure** opens the page of the plugin in Plugins. In a wide tab, the groups of the panel stand side by side. In a narrow tab, they are one under another. Everything in a panel comes from the plugin. Studio shows it as plain text. When a plugin sends something that Studio cannot show, the panel keeps what it had and says so. When you change a control, Studio tells the plugin, and the plugin sends the new content. A panel can make instances of its own, such as a recording. They are not in the setup file, and they end when the plugin ends. Plugins lists them, and **Stop** ends one. An instance that a panel manages is not in the **Add...** menu.
- **Status bar.** While a plugin reads the data of ports or links, a chip shows **Reading data**. The chip is to the left of the edition chip. When a plugin records, the chip reads **Recording**. When a plugin plays a recording, the chip reads **Playing**. If the chip comes from a panel, it opens the panel. Otherwise it opens Plugins. Studio also puts a short message in the status bar when you switch a plugin on or off or start it again. An example is "*name* is on." A message in the status bar takes the place of the counts on the left until the message goes. The counts are ports, links, receive and transmit rates, and the engine. Then the counts come back. The chips on the right stay.
- **Licence.** The row of the official plugins on the Licence page has a **Plugins** link.

## Decoding traffic

In the Advanced view, the menu of a port has **Decode as...** while a plugin that
has a decoder is switched on. The menu of a monitor link also has it. The entry is
disabled while no decoder can be used. Its tool tip gives the reason.

The entry opens **Decode** and the name of the port. It has three parts:

- On the left, the families of protocols. Each plugin with decoders is a family.
- In the middle, the protocols of the family, with a line about each. Type in
  **Find a protocol, device or standard** to see only the protocols that fit. The
  protocols that you used before are at the top.
- On the right, the protocol that you chose and its **Settings**. The plugin that
  it comes from is at the bottom. A setting that you do not change keeps the value of the plugin. A
  setting without a value must get one, for example the file of a protocol
  description.

If you do not know the protocol, choose **Protocol not known? Work it out from the
traffic**. It is there while the plugin Protocol detective is on. It switches that
plugin on for the port and opens its panel.

The decoder goes with the port. It goes on when you change the address or the name
of the port, and it is there again when Studio starts with that port.

When you delete the port, the decoder goes with it. Undo brings both back. A new
port with the same name has no decoder. When you only close a saved setup, the
decoders of its ports stay for the next time that you open it.

A decoder can read a port only once. If it already reads the port, the list shows it
as disabled and says so. You can start a different decoder on the same port.

**Decode as** and the name of the protocol starts the decoder. The decoder only
reads. It never changes or delays the data. In the menu of the port, a check mark
and the name of the protocol show that the port is decoded.

The Monitor then changes to its **Decoded** view. The **Preview** column shows
each frame and its values, and **Bytes** shows the length of the frame. The view
does not show the raw reads of a port that has frames. Breaks and other ports
stay in the table. The time of a frame is the time at which the Monitor got it.

The choice is next to **ASCII** and **Hex** (in the Simple view, the **Decoded**
box). It is there while a decoder runs. **Export capture** always saves the raw
bytes.

The Inspector of a port or a network port has a **Decoding** section. It shows
which decoder reads the port, how many messages it found, how many of them have a
problem, and the last message. If the plugin does not run, the section says so.
**show them** beside the problems opens the decoded traffic.

- **Change...** opens the same question as **Decode as...**. When you start the new
  decoder, the decoder that read the port stops.
- **Settings...** changes the settings of the decoder. The decoder starts again with
  them.
- **Stop decoding** stops the decoder. The port goes on. The section does not need
  you to select the port again. It changes when a decoder starts or stops, also when you do that in
  **Plugins**.
- When no decoder reads the port, the section has **Decode as...** in the
  Advanced view. It is disabled while no decoder can be used, and its tool tip
  gives the same reason as the menu of the port. In the Simple view the section
  shows only a decoder that is already reading the port.

The section **Analyse** below it has a switch for each tool that looks at the whole
line, such as Bus health. While a tool is on, the line under its name says what it
found, and **Open** goes to its results.

**Tools → Decoded traffic...** is also in the Advanced view. It opens a window
with what the decoders found, newest first. The window has a table with **Time**,
**Place**, **Direction** (Received or Sent), **Type** (Frame or Trigger),
**Message** and **What**. **Triggers only** hides the frames. The window keeps at
most 5000 rows. The words in the table come from the plugin.

If you allowed it, a plugin can also record the data of ports and links that you
name into its own folder. It can also play a recording of its own onto a port of
your setup. While a plugin reads data, the status bar chip says **Reading data**
or **Recording**.

## Tools that look at a whole line

Some plugins do not read messages for you. They look at the traffic of a whole port
or link and tell you something about it. Examples are Bus health, Golden run and
Protocol detective. They are not in **Decode as...**. You switch them on and off:

- In the panel of the tool. Choose the port under **Port or link**, then use the
  switch. The settings beside it change how the tool works on that port. The tool
  starts again when you change one.
- In the menu of a port, under **Analyse**. A check mark shows which tools are on.
  **Open the ... panel** goes to the results.
- In the Inspector of a port, under **Analyse**.

A tool that needs to know the protocol starts with the protocol that the port is
decoded as. You can change it in the panel. A tool only reads. It works beside
a decoder and does not change the **Decoded** view.

## When a plugin asks you something

- **A code.** When a running plugin has a pairing code or a one-time password for you, Studio shows it one time in **Code from a plugin**. The dialog has the plugin's name, a label under **The plugin says**, the code in large type and a countdown. The countdown reads **Good for** and a time. Then it reads **This code is no longer good. Ask the plugin for a new one.** Studio keeps the code nowhere. It is not in the log, not on the Plugins page and not in a file. **Copy** is the only way the code reaches the clipboard. **Close** ends the dialog.
- **A remote control session.** When a plugin asks to use the ports of this computer for another computer, **Allow remote control?** appears. It shows:
    - Which computer the plugin says it is.
    - Why the plugin asks, in the words of the plugin.
    - One sentence for each thing that the session can do.
    - How long the session will last.

    A warning marks the sentences that let the other side see or send data. The dialog also says that Studio asks you again each time. The dialog starts on **Refuse**. If you close the dialog, the answer is Refuse. **Allow** lets the session start. Studio remembers nothing.

## Controlling another computer

**Tools → Remote computer...** watches or controls Studio on the other computer of
your seat. It needs the official plugin Remote control and monitoring on both
computers. Pair the two computers on the Plugins page first.

1. Open **Tools → Remote computer...**.
2. Choose **Connect**. The window shows the version, the edition and the licence
   of the other Studio, and lists its ports.
3. Read the list of events to see what the other computer reports.

The other computer decides what you can do. When it allows it, you can also:

- Show the bytes of the traffic.
- Send bytes to a port.
- Make a port or remove one.
- Link two ports.

When the other computer refuses a request, the window says so. You cannot record
on the other computer yet.

## The plugin that comes with Studio

Studio comes with one plugin, **Boards**. It finds the type of an ESP32 or Beken board, backs up its flash memory, writes a
program to it and shows its log. It does not need a licence.

1. Open **Tools → Plugins...**.
2. Choose **Boards** and switch it on.
3. Read the question **Switch on** *name*? Choose **Switch on** if the permissions are the ones that you expect.

On Windows, the installer has a page on which you can leave the plugin out.
[The instructions of the plugin](https://github.com/iainchesworthlabs/virtual-serial-studio/blob/develop/plugins/boards/README.md)
tell you how to use it.

## Installing the official plugins

The other official plugins are in the Pro release, which has a version number of its own.
The Pro release 1.0.0-rc.9 goes with Studio v1.0.0-rc.9. It is a pre-release. Install
Studio first. The release has fourteen plugins:

- Diagnostics and replay, Protocol decoding and triggers, Remote control and
  monitoring, Advanced fixture, and Board production. [What Pro adds](../pro/index.md) says what they do.
- Nine plugins that read the protocols of one field of work, or that help with any
  protocol. [Nine more plugins](../pro/more-plugins.md) says what they do.

Up to Pro 1.0.0-rc.2, the decoders for DMX512, MIDI, NMEA 0183 and LIN were in Protocol
decoding and triggers. They are now in Stage and lighting, Navigation and drones, and
Vehicle buses. If a port used one of them, choose **Decode as...** on that port again
after the update.

We send the files to Pro customers. They are not on the Downloads page. To ask for
them, use [Support](../support.md#talk-to-us).

The release has these files, for Windows and for Linux on x86-64:

- A zip file for each plugin and each system. It holds the signed plugin folder.
- One Windows installer for all the plugins, with a name that starts with `vss-pro-plugins` and has `-windows-x64-setup` in it. It shows a list of the plugins, and all of them are ticked.
- One `.deb` package and one `.rpm` package for Linux. Each holds all the plugins.

Each file has a second file with the same name and the ending `.sha256`. The second file holds the checksum.
There is no file for macOS yet.

On Linux, the plugins run on Ubuntu 24.04, Debian 13 or later, as Studio does. The plugins
of 1.0.0-rc.8 and earlier do not start on Ubuntu 24.04 or Debian 13. If **Plugins** shows
them as stopped there, install the newer release.

To install and switch on a plugin:

1. Install the plugin. Use the installer, the package or the folder from the zip file.
2. Import your licence file. Choose **Help → Licence...**, then **Import licence...**.
3. Open **Tools → Plugins...**. If the plugin is not in the list, choose **More options**, then **Check again**.
4. Choose the plugin and switch it on.
5. Read the question **Switch on** *name*? Choose **Switch on** if the permissions are the ones that you expect.

The three ways to install a plugin:

- **The Windows installer.** It asks for administrator rights one time. It installs the plugins that you tick for everyone on the computer, in `%ProgramData%\Virtual Serial Studio\plugins`. It can also install your licence file. That page is optional. If the plugins are already there, the installer asks whether to remove them first or to replace only the ones that you tick. Quit Studio before you start, because the installer cannot replace a plugin that runs. To use a different folder, start the installer with `/PLUGINDIR=<folder>`, and set the same folder in the policy file (see [Move the machine folder](#move-the-machine-folder)). Apps and features has the entry "Virtual Serial Studio Pro plugins". It removes the plugin folders that the installer made, and it does not remove the plugins' data. If you installed a plugin before with the installer of that one plugin, this installer takes it over.
- **The package on Linux.** Install the `.deb` or the `.rpm` with the package tool of your system. It installs all the plugins for everyone on the computer, in `/usr/local/share/virtual-serial-studio/plugins`. It replaces the package of a single plugin that you installed before. The package cannot use a different folder. If your administrator moved the machine folder, use `vss_cli plugin install --for-everyone <folder>` instead.
- **The folder from the zip file.** Unzip the file. Run `vss_cli plugin verify <folder>`, then `vss_cli plugin install <folder>`. You can also choose **Add a plugin...** in the window. This installs the plugin for you only. Add `--for-everyone` to the command to install it for everyone. The sections below describe these steps.

You can also import the licence file with `vss_cli licence import <file>`. A plugin
that your licence does not include shows **Needs a licence**. The plugin does not
start until the licence covers it. Studio does not trust a plugin because of its
installer. It checks the signature in the plugin folder when it loads the plugin.

The Windows installers of the plugins are test-signed, as Studio is. Windows can
warn about them and show that the publisher is unknown. See [The signature on the
Windows files](windows.md#the-signature-on-the-windows-files). The plugins do not
need the driver. An installer with a signature that Windows trusts is planned.

On Linux and macOS, Studio does not keep an official plugin apart from your files.
The Plugins page says so.

## Adding and removing a plugin

**Add a plugin...** asks for the folder of a plugin (**Choose a plugin's folder**).
It looks into the folder first. Then a question called **Add** *name*? shows these
items:

- The plugin's version.
- Who made the plugin.
- What its signature says.
- Its signing key.
- Its fingerprint.

The question also says what is wrong with the plugin, or **Nothing is wrong with
it.** It copies nothing until you choose **Add plugin**.

For a folder with no `plugin.json`, Studio says **That folder is not a plugin. A
plugin's folder holds a file named plugin.json.** Studio cannot add a plugin that
cannot be used. It says **Studio cannot add this plugin.** and why.

Studio puts the copy in your own plugin folder, for you only, and selects the new
row. Nothing runs. Studio says **Added for you only. Review it before it runs.**

If you already have a copy that you added for yourself, the folder is another
version of it. See [Upgrading a plugin](#upgrading-a-plugin). If the plugin is
already installed for everyone on this computer, or came with Studio, that copy is
the one that runs. Studio does not add a second copy for you and says so. A copy
that is not used says which copy runs instead.

For any folder that holds a plugin, the same question shows the command to install
the plugin for everyone, as text to copy. The command is `vss_cli plugin install <folder> --for-everyone`. Studio never asks for
administrator rights.

**Remove plugin...** first asks **Remove** *name*? Then it deletes the folder of
the plugin. The folder does not go to the bin. Setups that use the plugin keep
their parts, which stop working until the plugin is installed again. Studio keeps
the saved data of the plugin unless you tick **Also delete its saved data**.

The button is for a plugin that is installed for you only. You cannot remove a
plugin here if your administrator installed it or it came with Studio. For such a
plugin, the button is disabled and its tool tip says **Installed by your
administrator** or **Came with Studio**.

An administrator can also put the folder of a plugin in the machine plugin folder.
The page shows that folder under the list. If your administrator turned your own
plugin folder off, **Add a plugin...** and **Open the plugin folder** are disabled.

If Studio cannot use a plugin because of its `plugin.json`, the question says so
and adds what is wrong, as the check found it.

## Upgrading a plugin

To upgrade a plugin that you added for yourself:

1. Choose **Add a plugin...**.
2. Pick the folder of the new version.

Studio finds that you have a copy of that plugin and asks **Upgrade** *name*? It
lists the new version (**Version**) and the version you have (**Your version**).
Studio replaces your copy only when you choose **Upgrade plugin**.

If the plugin runs, Studio switches it off first and waits until it stops. Then
Studio replaces the folder of the plugin. The settings, the instances and the
saved data of the plugin stay. Studio says "Upgraded *name*. Review it before it
runs."

The new files are a new version, and you did not decide about it. The plugin does
not run until you decide. Its row is in **Needs your decision**.

If you decided
about your old copy before the upgrade, a notice says that the plugin changed and
was stopped. The row says that the plugin changed. It also says that you must
review the plugin again before it runs. **Review and decide** says what changed
since the version that you allowed. You do not have to remove the plugin first.

Studio asks **Replace** *name*? for a folder that has the same version as your
copy but other files. The button is **Replace plugin**. The question says **Your
copy has the same version** and names the version.

For a folder with an older version, Studio asks **Replace** *name* **with an older
version?** The button is the same. The question says **Your copy is version** and
names the version. Then it says **This folder holds an older version.**

Studio shows both questions as a warning. When Studio finishes, it says "Replaced *name*.
Review it before it runs."

Studio refuses a folder that has exactly the files that you have, because there is
nothing to change. The question says that the plugin is already installed for you
with the same files. **Add plugin** stays disabled.

Studio does not replace a plugin from here if your administrator installed it for
everyone or it came with Studio. That copy is the one that runs. The administrator
replaces a copy for everyone with `vss_cli plugin install <folder> --for-everyone --replace`. The question shows that command. For a copy that
came with Studio, the command has no `--replace`.

## Listing plugins with `vss_cli plugin list`

```bash
vss_cli plugin list [--json] [--root <folder>]...
```

`plugin list` shows the plugins that are installed on this computer. It only
reads. It runs no plugin and changes nothing.
For each plugin it also makes the checks that come before a run, the same ones
`plugin verify` makes, and shows what they found.

It starts with whether Studio is installed for everyone on this computer or for
you only. It also reports the administrator's policy file, if there is one. Then
it prints one block for each plugin:

```text
com.example.modbus-fixture  1.2.0  Modbus fixture
  Folder:       C:/Users/me/AppData/Local/Virtual Serial Studio/plugins/modbus-fixture
  Installed for: you only
  Fingerprint:  3f9a1c0d2b7e4a61
  State:        found
  Signature:    Not signed. Studio cannot tell who made it or whether it was changed.
  Trust:        Unsigned
  Key:          none
  May run:      no, sandbox_insufficient: ...
  Licence:      none needed
```

- **Folder** is the plugin's own folder.
- **Installed for** is `everyone on this computer`, `you only` or `came with
  Studio`. The value comes from the folder in which Studio found the plugin.
- **Fingerprint** is the first 16 characters of a hash of all the plugin's
  files. A change to any file gives a different fingerprint.
- **State** is `found` when the plugin's files are in order. It says nothing more.
  Otherwise it is the reason, such as `manifest_invalid`, a colon and what is
  wrong. When two folders hold a plugin with the same id, Studio uses the copy
  that it finds first. The other copy is `shadowed`. A `Not used` line names the
  folder of the copy that Studio uses.
- **Signature**, **Trust**, **Key**, **May run** and **Licence** are what the
  checks found. They are explained under `plugin verify` below. If Studio cannot
  read the manifest of a plugin, the plugin has a `Signature` line only. The line
  says whether there is a `plugin.sig`. The plugin has none of the other lines.

A plugin whose `plugin.json` cannot be read is shown by the name of its folder.
A plugin folder that cannot be looked through is named after the plugins, in a
line that starts `Folder` and ends `was not looked through`. A `Note:` line says
something that the computer has to say, such as a policy file that cannot be
used. The last line says how many plugins were found (`No plugins found.`,
`1 plugin found.` or `N plugins found.`).

Text that comes from a plugin is printed as plain text, and each byte that is not
printable ASCII is shown as `?`. The JSON keeps valid UTF-8 as it is.

`--json` prints one JSON object and nothing else. The object has these members:

- `install` is `for_everyone`, `for_one_user` or `null`.
- `policy` has `file`, `present`, `used` and `detail`.
- `plugins` has one object for each plugin. Each object has `id`, `version`, `name`, `folder`, `scope`, `fingerprint`, `signature`, `state`, `detail` and `shadowed_by`. For a plugin whose manifest was read, the object also has the members that `plugin verify --json` has: `signature_state`, `trust`, `trust_line`, `key_id`, `may_run`, `run_reason`, `run_detail` and `licence`.
- `roots_not_read`.

A value that is not known is `null`.

`--root <folder>` looks in the folders that you give instead of the usual ones.
You can repeat the option. Studio treats each folder as your own plugin folder,
and it does not read the policy file. Use it to look at a folder of plugins by
hand. The `plugin` commands take the value of an option as `--root <folder>` or as
`--root=<folder>`.

The exit code is 0 when the command ran, whatever it found. A plugin with a
problem is a finding, not a failure of the command. The exit code is 2 for a
command line that the program does not understand.

## Checking a plugin with `vss_cli plugin verify`

```bash
vss_cli plugin verify <folder> [--allow-unsigned] [--json]
```

`plugin verify` makes the checks that come before a plugin runs, on a plugin
folder, and says what it found. It only reads. It runs nothing.

```text
com.example.modbus-fixture  1.2.0  Modbus fixture
  Folder:       C:/Downloads/modbus-fixture
  Fingerprint:  3f9a1c0d2b7e4a61
  Signature:    Signed by Example Ltd. Not verified by Virtual Serial Studio.
  Trust:        Signed by Example Ltd
  Key:          example-2026
  May run:      yes
  Licence:      none needed
  Install:      can be installed
```

- **Signature** says whether the signature holds and who made it. "Official"
  plugins are signed by Virtual Serial Studio. A signature shows who made a
  plugin and that its files are unchanged. It does not show that the plugin is
  safe.
- **Trust** is `Official`, `Signed by <author>`, `Unsigned` or `Signed by an
  author you have not approved`. The last is a plugin signed with a key that is
  not on this computer, so the command cannot check the signature.
- **Key** is the id of the signing key, or `none`.
- **May run** is `yes`, or `no` with the reason code and a line about it, such as
  `expired` or `sandbox_insufficient`. It says what Studio will decide. The
  command itself runs nothing. `plugin run` below runs a plugin.
- **Licence** is `none needed`, `covered`, or `not covered` and why. `plugin
  verify`, `plugin list` and `plugin install` read the licence of this computer,
  as `vss_cli licence` and Studio do. So a script can see which plugins a
  licence turns on. See [Licences](licences.md).
- **Install** is `can be installed`, `cannot be installed` and the reason, or
  `cannot be installed unless you give --allow-unsigned`.
- **Problem** is a line that appears only when the folder cannot be used as a
  plugin, such as `manifest_invalid`, with what is wrong. A `Note:` line says
  something the computer has to say, as it does for `plugin list`.

The exit code is 0 when the plugin can be installed and 1 when it cannot. It is 2
for a command line that the program does not understand.

A plugin cannot be installed in these cases:

- Its folder is not a plugin folder.
- A file is not what its manifest lists, or the folder holds a file that the
  manifest does not list.
- Its signature does not hold.
- Its id cannot be the name of a folder (such as `con.example`).
- It can never run, because its id is one that only official plugins can use, or
  because it was withdrawn.

A plugin can be installed if it expired, if this computer cannot isolate it or if
the licence does not cover it. The line `May run` says what is wrong. A plugin
with no signature can be installed only with `--allow-unsigned`. The same is true
for a plugin signed with a key that nobody accepted, because nothing shows who
made it. The `Install` line says which of the two it is.

`--json` prints one JSON object. The object has these members:

- `id`, `version`, `name`, `folder` and `fingerprint`
- `problem` and `detail` (why the folder cannot be used, or `null`)
- `signature_state` (`absent`, `invalid`, `valid` or `unknown_key`)
- `trust` (`official`, `third_party_signed`, `signed_unknown_key`, `unsigned` or
  `null`)
- `trust_line`, `key_id`, `may_run`, `run_reason` and `run_detail`
- `licence` (`checked`, `covered` and `detail`)
- `installable` and `install`

## Installing a plugin with `vss_cli plugin install`

```bash
vss_cli plugin install <folder> [--for-everyone] [--replace] [--allow-unsigned] [--root <folder>]
vss_cli plugin remove <id> [--for-everyone] [--root <folder>]
```

A plugin arrives as a zip file. Studio does not open zip files. To install the
plugin:

1. Unzip the file with the tool of your system into a folder of its own.
2. Look at the folder with `plugin verify`.
3. Install the plugin from that folder.

The folder must hold `plugin.json` and the files it lists, and usually
`plugin.sig`.

`plugin install` makes the same checks as `plugin verify`. If they allow it, it
copies the plugin into your plugin folder, under its id, and prints what it did
and what the checks found. It runs nothing from the plugin. If a check fails, it
says which one and writes nothing.

- The command measures the folder. Then it copies each file and checks the file
  against that measurement as it copies. This includes `plugin.json` and
  `plugin.sig`, which are the files that the command judged. A file that changed
  while the command looked at or copied the plugin stops the install. The command
  checks the copy against the manifest of the plugin again before it puts the copy
  in place.
- A copy keeps the execute permission of the owner from the file that it came
  from. It also keeps the read and execute permissions of the group and others.
  The owner can always read and write the copy. No one else can write it. On Linux
  and macOS, the command makes the program that the manifest names executable for
  its owner.
- The command makes the copy in a folder called `.vss-work` inside the plugin
  folder. It renames the copy into place in one step. So a failure leaves the old
  plugin or the new one, and never half of each. Studio ignores every name that
  starts with a dot in a plugin folder. So Studio does not take anything in
  `.vss-work` for a plugin. The command removes the folder when the install ends.
  If an install is cut off, the next install removes what it left.
- A link, or anything that is not a plain file or folder, in the plugin folder
  stops the install.
- A plugin with the same id that is already installed stops the install unless
  you give `--replace`. With `--replace`, the command puts the old copy aside,
  puts the new one in place and removes the old one. If the command cannot put the
  new one in place, it puts the old one back. If it cannot remove the old one, it
  says so, with the folder that holds the old one, and exits with 1. The new
  plugin is installed.
- `--allow-unsigned` is needed for a plugin that has no signature.
- `--for-everyone` installs into the folder of everyone on this computer. Run the
  command from a prompt that can write there. Studio does not ask for more rights.
  Before the command writes anything, it looks at the folder. If the folder is not
  there, it looks at the nearest folder above it that is there. It stops with a
  message if someone who is not an administrator can change that folder. It also
  stops if it cannot look at that folder. If the check passes, the command makes
  the plugin folder if it is not there. `plugin remove --for-everyone` stops in the
  same way.
- `--root <folder>` installs into the folder you give. The policy file is read
  as it is for `plugin verify`.

The exit code is 0 when the plugin was installed and 1 when it was not. It is 2
for a command line that the program does not understand. `plugin remove` uses the
same codes, and 0 means that the folder of the plugin was removed.

`plugin remove` removes the folder of an installed plugin. It takes the id of the
plugin, such as `com.example.modbus-fixture`. It refuses anything that is not a
plugin id. It also refuses a folder that is not a plugin. It does not touch the
plugin's data. It runs nothing.

## Running a plugin with `vss_cli plugin run`

```bash
vss_cli plugin run <id> [--root <folder>]... [--data <folder>] [--trust <file>] [--seconds <n>] [--json] [--instance <kind>:<type>[=<params>]]...
```

`plugin run` runs one installed plugin the way Studio's plugin host runs it. It
prints what happens. The plugin starts, says hello, is confined and stops.

Use it to see a plugin work, from a script, or from the tests of a plugin of your
own. It runs the plugin until you press `Ctrl-C`, or until the plugin cannot run
any more. With `--seconds <n>`, it stops the plugin after `n` seconds of run time.

It always stops the plugin in this order. First, it asks the plugin to stop. Then
it waits until the plugin is gone. Only then does the command end.

It makes no decision about trust. A plugin runs only when the file given with
`--trust` holds your decision about this exact copy of it, as Studio keeps it. A
plugin that needs your decision is shown as `needs your decision`. The command
then ends with exit code 1. Decide in Studio. The command never writes the trust
file.

```text
state: starting
state: running; process 4120; sandbox partial (not applied: system_calls, user_interface)
output: listening
log info: ready to serve
state: stopping; process 4120; sandbox partial (not applied: system_calls, user_interface)
state: stopped
```

It prints one line each time the state of the plugin changes, and one line for
each new line of the plugin's output or log:

- `state:` is `starting`, `running`, `stopping`, `stopped`, `waiting to start
  again in <n> s (failure <k> of <m>)`, `stopped after failing`, `off`, `needs
  your decision`, `blocked by the administrator`, `needs a licence` or `cannot
  be used`. A plugin that fails is started again after a wait. After `<m>`
  failures, the plugin is not started again. These items come after the state, in
  this order:
    - The `reason` code and the `detail`, when there is one.
    - The `process` id, when the plugin has one.
    - `ended with code <n>` (or `ended abnormally with code <n>`), when the process
      ended.
    - The `sandbox` level and the parts of the sandbox that were not applied.
    - The `status` that the plugin last gave.
- `output:` is a line the plugin wrote to its standard output or standard error.
- `log` and a level, such as `log info:`, is a message the plugin sent to the
  log.
- `note:` is a line the computer has to say, such as a policy file that cannot be
  used.
- `secret from the plugin;` is a code or a one-time password that the plugin
  wants you to read, with its label and how long it is good for. Studio shows
  it in a dialog (see [When a plugin asks you something](#when-a-plugin-asks-you-something)).
  This command prints it one time and keeps it nowhere.

The command prints text that comes from a plugin as plain text. It shows each byte
that is not printable ASCII as `?`. So a plugin cannot move the cursor or change
the colours of your terminal.

- `--json` prints one JSON object on each line instead. The objects are:
    - A change of state has `type` set to `state`. Its members are `plugin`,
      `state`, `reason`, `detail`, `process_id`, `exit_code`, `exit_abnormal`,
      `sandbox`, `status`, `wait_ms`, `failures` and `failure_limit`.
    - The values of `state` are `starting`, `running`, `stopping`, `stopped`,
      `waiting_to_start_again`, `stopped_after_failing`, `off`, `needs_decision`,
      `blocked_by_administrator`, `needs_licence` or `cannot_be_used`.
    - `exit_code` and `exit_abnormal` appear only after the process ends.
    - `sandbox` has `level`, `not_applied` and `failure`. `status` has `level`,
      `text` and `code`.
    - A value that is not known is `null`.
    - A line of output or log has `type` set to `log`. Its members are `plugin`,
      `source` (`output` or `log`), `level` and `text`.
    - A line the computer has to say, such as a policy file that cannot be used,
      has `type` set to `note` and the member `text`.
    - A code for you has `type` set to `secret`. Its members are `plugin`,
      `label`, `text` and `expires_s`.
- `--root <folder>` looks in the folders that you give instead of the usual ones.
  You can repeat the option. Studio treats each folder as your own plugin folder,
  and it does not read the policy file. You can write every option that takes a
  value as `--name value` or `--name=value`.
- `--trust <file>` is the file that holds your decisions about plugins. The
  default is `trust.json` in your Virtual Serial Studio folder, the folder that
  holds your `plugins` folder.
- `--data <folder>` is the folder where plugins keep their data, in a folder of
  their own under it. The default is `plugin-data` in your Virtual Serial Studio
  folder.
- `--seconds <n>` stops the plugin after `n` seconds of run time. The value of
  `n` is from 1 to 2678400. Without `--seconds`, or with 0, the command runs until
  `Ctrl-C`. With `--instance`, the seconds count from when the plugin is in the
  state `running` and each instance is in the state `running` or `refused`.
- `--instance <kind>:<type>[=<params>]` asks the plugin host for an instance of
  an extension point of the plugin. You can repeat it. `<kind>` is `generator`,
  `fixture`, `modifier`, `adapter` or `decoder`. `<type>` is the `id` of the
  extension point in the manifest of the plugin. `<params>` is the text of a JSON
  object of at most 64 KiB. Without `=<params>`, the parameters are `{}`. The
  command checks only that the parameters are a JSON object. The host checks the
  kind and the type against the manifest. The plugin can refuse the parameters.
  The command numbers the instances 1, 2, 3 in the order that you give them. A bad
  `--instance` ends the command with exit code 2 and one line that says what is
  wrong.

The command grants a plugin no engine capabilities and reads no licence files, so
a plugin that needs a licence is shown as `needs a licence`.

### Instances

With `--instance`, the command prints one line each time the state of an
instance changes:

```text
instance 1 adapter:recorder: waiting
instance 1 adapter:recorder: running
instance 2 adapter:nothing: refused; problem capability_missing
instance 3 adapter:recorder: refused; problem misbehaving; reason "refused by the test plugin"
```

After the number and the kind and type comes the state. The state is `waiting`
(the plugin is not ready), `creating`, `running`, `refused` or `stopping`.

A refused instance has the `problem`, a reason code such as:

- `capability_missing` (the manifest has no such extension point)
- `too_many` (the manifest allows no more of the type)
- `misbehaving` (the plugin answered with an error)
- `unresponsive` (the plugin did not answer)

A refused instance also has the `reason` that the plugin gave, as plain text. The
command prints a line again when the problem or the reason changes. The command
does not always print a state that lasts only a moment.

With `--json`, a change of an instance has `type` set to `instance` and these
members:

- `plugin`
- `instance` (the number)
- `kind`, `instance_type` and `state`
- `problem` (the code, or `null`)
- `reason` (the plugin's text, or `null`)
- `params_pending`

The exit code is:

- 0 when the plugin ran until `--seconds` or you stopped it.
- 1 when the plugin never ran, or ran and failed too often.
- 2 for a command line that the program does not understand, or for an id that no
  plugin has.

When you give `--instance` and the command ends because of `--seconds`, the exit
code is 0 only if every instance ran at some time. Otherwise it is 1, and one line
names the first instance that never ran.

## Where Studio looks for plugins

Studio looks in three folders, widest first. When two of them hold a plugin with
the same id, Studio uses the plugin in the first folder.

| | Windows | Linux | macOS |
|---|---|---|---|
| Studio's own | `<program_directory>/../studio-plugins` | the same | the same |
| Machine | `%ProgramData%\Virtual Serial Studio\plugins` | `/usr/local/share/virtual-serial-studio/plugins` | `/Library/Application Support/Virtual Serial Studio/plugins` |
| User | `%LOCALAPPDATA%\Virtual Serial Studio\plugins` | `$XDG_DATA_HOME/virtual-serial-studio/plugins`, or `$HOME/.local/share/virtual-serial-studio/plugins` when `XDG_DATA_HOME` is unset, empty or not an absolute path | `$HOME/Library/Application Support/Virtual Serial Studio/plugins` |
| Policy file | `%ProgramData%\Virtual Serial Studio\policy.json` | `/etc/virtual-serial-studio/policy.json` | `/Library/Application Support/Virtual Serial Studio/policy.json` |

`<program_directory>` is the folder that holds Studio's programs, such as
`<install>/bin`. Studio's own folder is next to it. It is called
`studio-plugins` and not `plugins`, because the Linux package already keeps
Qt's own plug-ins in `<install>/plugins`.

### Move the machine folder

An administrator can put the machine folder in a different place. Add the key
`machine_plugin_folder` to the policy file. The value is an absolute path:

```json
{
  "policy_version": 1,
  "machine_plugin_folder": "D:\\Plugins\\Virtual Serial Studio"
}
```

Studio then looks in that folder in place of the machine folder in the table.
The policy file stays where the table shows it. Studio uses the new folder only
when nobody but an administrator can change it. If the folder is not there yet,
Studio checks the nearest folder above it that is. When the folder is not safe,
Studio does not look in it, and `vss_cli plugin list` says why.
`vss_cli plugin install --for-everyone` installs into the new folder.

Studio uses a value from the environment only when the value is an absolute path.
When Studio cannot find the folder of the user, it leaves the folder out. Studio
skips a folder that is not there.
