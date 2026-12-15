**A plugin can now have its own tab, and a recorded device can be placed from
the toolbox.** A plugin that declares a panel, such as Diagnostics and replay with
its Recorder, gets a tab beside the Monitor. The plugin fills the tab with
controls, lists, notes and buttons, and Studio draws them in its own style, in
both themes and at large text sizes. Open the tab from **View → Panes**, from the
**Open** button on the plugin's page in Plugins, or from an entry that the panel
adds to the menu of a port or a link (**Advanced** mode). While a plugin records
or plays for a panel, the status bar shows **Recording** or **Playing**, and
pressing the chip opens the panel. Studio shows the plugin's name beside the
title and shows every word of the plugin as plain text. A panel is an Advanced
tab, so opening one from Simple mode switches to Advanced. Plugins no longer
lists in **Add...** what a panel makes; it shows those instances with **Stop**,
and they are not saved with the setup.

The question of **Add...** now takes a file or a folder (with **Browse...**) and
a list of ports to tick. A fixture type that needs a port and other settings, such
as a recording to play, a timing choice and a speed, can be placed from the
toolbox: the Add sheet asks the other settings, Studio keeps them in the setup,
and opening the setup asks the plugin for the same instance. If the file is
missing later, the port stays and says which file.

Not done yet: a panel cannot draw a chart or a picture, and a plugin cannot open
its own panel. A setting that is a secret still cannot be asked from Studio.
