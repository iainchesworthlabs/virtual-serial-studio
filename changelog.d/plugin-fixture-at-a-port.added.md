**A plugin can stand in for a device at one of Studio's ports.** Studio gives the fixture of a plugin
the port its instance's settings name, asks the plugin for the fixture, tells it what arrives at that
port and what the program set on the lines, and at that port does what the plugin answers: bytes for
the program on the port to read, DTR and RTS, a fault, a break of the length asked for, and a rule set
for that port. Such a port holds DTR and RTS now: a plugin asked to set one is answered, and what it
sets crosses the link to the program on the other side, where DSR, DCD and CTS move. Studio names the
capability `fixture` only when it can answer those messages, so a plugin that needs them starts only
where they can be answered. While the plugin host takes those messages, the Add sheet offers every
fixture type that can be placed now: one from a running plugin, naming one place, with room for one
more instance. The tile of such a type opens its own Add sheet, titled for the type and naming the
plugin, and Studio makes a mock port named for the type, names the plugin's part on it, and asks the
plugin for the instance with the port's name, the way the Plugins page does. The canvas node, the
Inspector and the setup file all say whose type stands at the port. Undoing the placement takes the
port, its part and the instance back, and redo makes them again and asks for one instance again;
deleting the port leaves the instance, and Plugins is where it is taken back. A setup that names such
a part asks for the instance when it is read, and only while the plugin has room for one more, and a
plugin that is missing or is not running keeps its part on the port and says so, with nothing claimed
for it. A response rule set with `"role": "station"` can stand as the device too: it is shown what its
links deliver rather than what the port reads, what it replies is spoken by the fixture at the time
the rule asked for, and a line error it raises is raised on the fixture as the device's own. Such a
set can now drive the two lines a device drives: a `"lines"` action of DTR or RTS sets them at the
fixture, and the program on the port at the other end of the link sees DSR, DCD and CTS move. A
`station` set that reaches for CTS, DSR, DCD or BREAK is refused there, as is RI in any set, and a
`"lines"` action is refused at a port that drives no control line. Such a set is refused on a port
that is not a fixture and on a fixture that echoes what its links deliver. Rule sets cannot be
installed from the window or a setup file yet, so no running setup was affected.
