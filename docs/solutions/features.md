---
template: marketing.html
title: What Studio can do
title_tag: "What Studio can do: Virtual Serial Studio"
description: "Every feature of Virtual Serial Studio in one list: virtual ports, sharing, timing, fault injection, recording and playback, scripted devices and automated tests, and what is not built yet."
---
<section class="vss-head"><div class="icl-wrap">
<p class="icl-crumb"><a href="../">Solutions</a> / What Studio can do</p>
<h1>What Studio can do</h1>
<p class="icl-lead">Everything that is built today, in one list. Each group links to the guide for the steps.</p>
</div></section>

<section class="icl-section"><div class="icl-wrap"><div class="vss-text">
<h2>Make ports</h2>
<ul>
<li>A virtual serial port for your program, or two ports joined like a null-modem cable. <a href="../develop-and-test-without-hardware/">Develop and test without hardware</a></li>
<li>On Windows, a <code>COM</code> port with the number you choose, made by the Studio driver. On Linux and macOS, a pseudo terminal with a stable name.</li>
<li>A real serial device, opened one time by Studio, so your programs open Studio's ports and never the device.</li>
</ul>

<h2>Share and connect</h2>
<ul>
<li>One device shared by up to 32 programs. Every program hears the device. <a href="../sharing-and-bridging-ports/">Share a device and put it on the network</a></li>
<li>Programs that send to a device one at a time, or several senders joined into one receiver.</li>
<li>Several programs on one shared line, like stations on an RS-485 bus, with a listener that only hears.</li>
<li>A device put on the network as <code>tcp</code>, <code>udp</code> or RFC 2217, with a list of the computers that are allowed to connect. Nothing a network port carries is encrypted.</li>
<li>A <code>tcp</code> or RFC 2217 client that connects again by itself when the connection is lost. <a href="../../guide/network/#when-a-connection-is-lost">When a connection is lost</a></li>
<li>A shared device that follows the speed, DTR and RTS of the program that uses it, so an upload tool can restart a board. <a href="../../guide/sharing-a-device/">Sharing a device in the guide</a></li>
</ul>

<h2>Make the line slow</h2>
<ul>
<li><strong>Delay</strong> and <strong>Jitter</strong> on any link, up to 60 seconds, to try a reply that is early, late or only just in time.</li>
<li><strong>Wire timing</strong>, so a long write takes as long as it does on a real wire. It is for protocols that depend on gaps, such as Modbus RTU.</li>
<li>A shared line with a line rate that reports when two stations send at the same time. It can also spoil both messages, so a checksum fails.</li>
</ul>

<h2>Make it fail</h2>
<ul>
<li>A <strong>Mock fixture</strong> that raises a parity error, framing error, overrun, break, hang-up or disconnect from <strong>Open line matrix and faults</strong>. On Windows the same buttons raise the fault at the program that has a driver port open.</li>
<li>DTR and RTS switches, a <strong>Break</strong> button, and chips for CTS, DSR, DCD and RI. A line matrix says which output drives which input.</li>
<li>Fault injection from a script or a test. <span class="vss-chip vss-chip--plan">Planned</span></li>
</ul>

<h2>Answer like a device</h2>
<ul>
<li>A mock fixture that echoes, or sends a text line, a pattern, a counter or random bytes at a rate you choose.</li>
<li><code>vss_cli respond</code> runs a script of rules that say what to send when certain bytes arrive, after a delay and jitter. It also runs a poll list that makes a port act as a master.</li>
<li>A setup can hold the script of a port. The port then answers in the window and with <code>vss_cli run</code>.</li>
<li>Response timing rules that a test can reach. <span class="vss-chip vss-chip--plan">Planned</span></li>
</ul>

<h2>Watch, record and play back</h2>
<ul>
<li>The <strong>Monitor</strong> shows every transfer with its time, port, direction and bytes, as ASCII or hex. It has filters, search and pause. <a href="../capture-and-analysis/">Watch and record traffic</a></li>
<li><strong>Watch traffic</strong>, a read-only copy of a port that never drives its control lines.</li>
<li><strong>Export capture</strong> and <code>vss_cli capture</code> save every byte with its time, as <code>.cap</code>, <code>.csv</code> or <code>.jsonl</code>.</li>
<li><code>vss_cli play</code> sends a recording back into a port at the times that it was made. It can do this once or in a loop, at a speed that you set.</li>
<li><strong>Open capture</strong>, which shows a <code>.cap</code> or <code>.jsonl</code> file in a window of its own, with the filters and search of the Monitor.</li>
<li>A <strong>Plot</strong> pane that draws the numbers that a device sends as text. <a href="../../guide/monitor-and-capture/#plotting-numbers">Plotting numbers</a></li>
<li>A decoder for a protocol, from the official plugin Protocol decoding and triggers. Six more Pro plugins have decoders for lighting, navigation, modems, meters, vehicles and door readers. They are in the Pro 1.0.0 release candidate, which is a pre-release. <a href="../../products/plugins/#official-plugins">Official plugins</a>. <a href="../../pro/more-plugins/">Nine more plugins</a></li>
</ul>

<h2>Automate</h2>
<ul>
<li>Setups saved as files, and run with no window by <code>vss_cli run</code>. <a href="../test-automation-and-ci/">Automate tests in a lab</a></li>
<li><strong>Export as command</strong>, which shows the command that builds the setup that you have open.</li>
<li>A test script that makes ports, sends bytes, waits for a reply and keeps a JUnit report, in Python or from the command line.</li>
<li>An assistant that speaks the Model Context Protocol can list the ports and read their bytes. It can change nothing unless you allow it. <a href="../../products/agent-gateway/">Agent and gateway</a></li>
<li>TLS for network ports, and client libraries other than Python. <span class="vss-chip vss-chip--plan">Planned</span></li>
</ul>

<h2>More</h2>
<ul class="vss-links">
<li><a href="../../guide/">The guide</a></li>
<li><a href="../../guide/limits/">What this build cannot do</a></li>
<li><a href="../../products/studio/">Studio</a></li>
</ul>
</div></div></section>
