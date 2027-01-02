---
template: marketing.html
title: Remote control and monitoring
title_tag: "Remote control and monitoring, a Pro plugin: Virtual Serial Studio"
description: "Pair one other computer with this one over TLS 1.3 and watch or control its ports from Studio. The owner of the ports approves each session. A Pro plugin."
---
<!-- OWNER DECISION: the facts on this page come from plugins/remote/README.md and plugin.json of the Pro repository (plugin com.virtualserialstudio.remote 1.0.0, in the Pro release 1.0.0-beta.9) and from docs/user-guide/plugins.md ("Controlling another computer"). That README says that two real computers on a real network, the firewall behaviour of Windows, and a long run are not tested yet, so this page says so under "Where it stands". Recording on the other computer is Planned, as the Pricing page says. -->
<section class="vss-head"><div class="icl-wrap">
<p class="icl-crumb"><a href="../">Pro</a> / Remote control and monitoring</p>
<h1>Remote control and monitoring</h1>
<p class="icl-lead">Pair one other computer with this one, and watch or control its ports from Studio. The connection is TLS 1.3, each computer checks the key of the other, and the owner of the ports approves each session.</p>
<p><span class="vss-chip vss-chip--ok">In the Pro 1.0.0 release candidate</span> <span class="vss-chip">Pro and Enterprise</span></p>
<div class="icl-actions"><a class="icl-button" href="../../support/#talk-to-us">Contact sales</a><a class="icl-button icl-button--ghost" href="../../pricing/">See pricing</a></div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-text">
<h2>One seat, two computers</h2>
<p>A bench has ports, and you are not always at the bench. One Pro licence is one seat. A seat is two computers: the one that you work at, and one other that you watch or control from it. The direction can go either way.</p>
<p>Open <strong>Tools, Remote computer...</strong> and choose <strong>Connect</strong>. The window shows the version, the edition and the licence of the other Studio, and lists its ports. It lists what the other computer reports as it happens.</p>
</div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-intro">
<h2>Pair once, with a code that works once</h2>
<p>You pair the two computers one time. After that, each one holds only a hash of the key of the other.</p>
</div>
<ol class="vss-steps">
<li><h3>Open a pairing</h3><p>On the computer that you watch, set the role <strong>This computer is controlled or watched</strong>, and turn on <strong>Open a pairing</strong>. Set a listen address that the other computer can reach. The default is this computer only.</p></li>
<li><h3>Read the code</h3><p>Studio shows the pairing code one time, in its own dialog. It works for five minutes, and it works once. Studio keeps it nowhere.</p></li>
<li><h3>Enter the code</h3><p>On your computer, set the role <strong>This computer controls or watches the other</strong>. Paste the code in <strong>Pairing code from the other computer</strong>.</p></li>
<li><h3>Connect</h3><p>Choose <strong>Tools, Remote computer...</strong> and then <strong>Connect</strong>.</p></li>
</ol>
<div class="vss-row">
<div>
<p>The code appears in a dialog of its own, with a count-down of the time that is left. <strong>Copy</strong> is the only way the code reaches the clipboard. The code is not in the log, on the Plugins page or in a file.</p>
</div>
<figure class="vss-shot"><picture><source srcset="../../images/site/pro-remote-pairing-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/site/pro-remote-pairing-light.png" width="700" height="520" alt="The dialog Code from a plugin. It says that Remote control and monitoring asks you to read a pairing code. The code box starts with vsspair1, and grey bars hide the rest of the code. Under it, the dialog says how long the code is good for, and that Studio does not keep the code. The buttons are Copy and Close."></picture><figcaption>The pairing dialog of a test computer. The picture hides the code. A code works once, and for five minutes.</figcaption></figure>
</div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-two">
<div>
<h2>The other computer decides</h2>
<p>The owner of the ports sets <strong>What the other computer may do</strong>. The choices are to watch the state without the traffic bytes (the default), to watch with the traffic bytes, or to watch and control.</p>
<p>When a session asks to start, Studio shows <strong>Allow remote control?</strong> It says which computer asks and why. It lists what the session can do, one sentence for each thing, and how long the session will last. The question starts on <strong>Refuse</strong>. Studio asks again each time.</p>
<p>A control session can show the bytes of the traffic, send bytes to a port, make and remove ports, and link two ports. When the other computer refuses a request, the window says so.</p>
</div>
<div>
<h2>What an attacker meets</h2>
<ul class="vss-ticks">
<li><strong>TLS 1.3 only.</strong> There is no plain listener, and no switch for one. A browser cannot finish the handshake.</li>
<li><strong>Keys, not names.</strong> Each computer makes its own key pair. A computer accepts only the key that it paired with. A stranger's key is refused in the handshake, before any byte of the protocol.</li>
<li><strong>No secret to steal.</strong> The pairing code never crosses the wire. Only a proof does.</li>
<li><strong>Limits.</strong> Eight connections before sign-in, five seconds each, with back-off after failed attempts.</li>
<li><strong>Nothing is on by default.</strong> The role starts as <strong>Off</strong>. It listens on this computer only, until you set an address.</li>
</ul>
</div>
</div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-two">
<div>
<h2>You stay in charge</h2>
<p>The plugin runs as a program of its own, and on Windows in a sandbox. It asks to read your ports and to keep its key in its own folder. The permissions to listen, to connect, to read the traffic, to send and to change ports are optional. The listen permission covers one address. The connect permission covers the paired computer. The other three apply only when the pairing allows them.</p>
<p>The plugin sends a request on only if both agree: the setting of the pairing, and what you allowed this plugin to do. The smaller of the two applies.</p>
</div>
<div>
<h2>What it does not protect against</h2>
<p>It does not protect against an administrator of either computer. It does not protect against a malicious program that runs as the same user. That program can read the key in the data folder of the plugin. The plugin says so in its own documentation.</p>
</div>
</div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<h2>Where it stands</h2>
<ul class="vss-ticks">
<li>The pairing, the encrypted connection and the relay are tested on one computer, with a simulated Studio and over loopback. Two real computers on a real network, the firewall of Windows, and a long run are not tested yet.</li>
<li>Recording on the other computer is not available. The button is off. <span class="vss-chip vss-chip--plan">Planned</span></li>
<li>The Pro release has files for Windows and Linux on x86-64. A file for macOS is not built.</li>
<li>The code is not fuzzed yet. The readers are small, and tables of good and hostile input cover them.</li>
</ul>
<p>A plugin that opens a port on your network needs a plain account of what is tested. If you plan to use it between two computers on a network, tell us before you buy.</p>
<ul class="vss-links"><li><a href="../../guide/plugins/#controlling-another-computer">Controlling another computer in the guide</a></li><li><a href="../../guide/plugins/#when-a-plugin-asks-you-something">When a plugin asks you something</a></li><li><a href="../../security/">Security</a></li></ul>
</div></section>

<section class="icl-section icl-section--tint icl-cta"><div class="icl-wrap">
<h2>Reach the bench from your desk</h2>
<p class="icl-lead">Pro costs $49.99 USD per seat, and you pay once. You get a year of support and new versions. A seat is two computers.</p>
<div class="icl-actions"><a class="icl-button" href="../../support/#talk-to-us">Contact sales</a><a href="../">What else Pro adds</a></div>
</div></section>
