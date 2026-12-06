# Using Virtual Serial Studio

This guide is for people who use the desktop application. It covers the two
levels of the window, the everyday jobs, the expert tools, and what to check
when something does not work.

The application is a window over the `vss::studio` engine. The application
creates ports, links them together and shows the data that goes through them.
You can also script most of it with `vss_cli`. The command equivalents are on the
[Command line equivalents](command-line.md) page.

The pictures show Virtual Serial Studio with sample ports. Each picture is in
the light theme and in the dark theme. A page shows the picture that matches the
colour scheme of your browser. Port names such as `COM7` and `/dev/pts/1` are
examples. Your port names will differ.

## Contents by task

The guide has one page for each task. Each line below says what you can do on its page.

- [Getting started](getting-started.md): choose Simple or Advanced, find your way around the window, do a job and make your first port.
- [Adding ports](adding-ports.md): add a virtual port, a linked pair, a real device, a network endpoint or a mock fixture.
- [Links between ports](connecting-ports.md): build on the diagram, connect ports, and let go of a port that a program holds.
- [Sharing a device](sharing-a-device.md): let several programs use one device and keep one master with a silent listener. See who is on the other side of a port.
- [Timing and control lines](timing-and-control-lines.md): add delay and jitter to a link and pace it like a wire. Use RS-232, RS-422 and RS-485. Work with the control lines.
- [Windows](windows.md): run old programs on Windows, choose a COM number, and install or remove Studio.
- [Monitor and capture](monitor-and-capture.md): watch traffic, send bytes into a port and keep capture files.
- [Setups](setups.md): save a setup, open one or start from a template. See what happens when the window closes or the ports are removed.
- [Network addresses](network.md): use the address forms, let other computers connect, use a device on another computer and keep it safe.
- [When the operating system asks, or says no](when-the-system-asks.md): see what Windows, Linux and macOS ask for and what to do when one says no.
- [Settings and help](settings-and-help.md): find things with the command palette, change the settings, run the checks and learn the keyboard shortcuts.
- [Plugins](plugins.md): decide about a plugin, accept an author's key, add and remove plugins, and list, check, install and run them from the command line.
- [Updates](updates.md): check for an update, download and install it, turn the check on or off, and see what is sent.
- [Licences](licences.md): import a licence, renew it or remove it, and see what happens when it ends.
- [What this build cannot do](limits.md): see which controls are not available in this build and what is not built yet.
- [Troubleshooting](troubleshooting.md): find what Studio shows when something does not work and what to check.
- [Command line equivalents](command-line.md): find the `vss_cli` command for a job, record, replay and script a device, and see the other commands.
- [Scenario recipes](../scenarios.md): follow worked recipes that you can build in the window, script or write as a topology.
- [Controlling Studio from a script](../control-how-to.md): drive the ports from the command line or from a Python test script.
- [Virtual ports on Linux and macOS](../posix-virtual-ports.md): see how a virtual port works on those systems and how to give it a stable name.
- [User experience design](../ux.md): read why the window is laid out as it is.

See [User experience design](../ux.md) for the design reasoning, [Scenario recipes](../scenarios.md)
for worked examples and [the screen specifications](https://github.com/iainchesworthlabs/virtual-serial-studio/blob/develop/docs/gui-design/docs/00-product-brief.md).
