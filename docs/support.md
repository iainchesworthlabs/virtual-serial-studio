---
template: marketing.html
layout: prose
title: Support
title_tag: "Support: Virtual Serial Studio"
description: "How to get help with Virtual Serial Studio, report a problem or a security issue, ask about Pro and Enterprise, and what support each edition includes."
---
<!-- OWNER DECISION: the support channel, hours and response times for Pro and Enterprise, the supported versions, the update policy, and the sales channel. They are not decided, so the table below says "details on request". -->
<!-- OWNER DECISION: where mail to the support address goes. The zone of virtual-serial-studio.com has MX records to iCloud Mail (read on 20 November), so mail to the address can arrive; the owner confirms that support@ is an address or alias of that mailbox before the page is published. The address is shown as plain text and not as a link, as the plan says. The form below posts to the company site's contact endpoint, which emails the owner of the company site and keeps a copy for 30 days; it works once the company stack has been redeployed with the source virtual-serial-studio, and a pull request preview cannot send it. -->

# Support

How to get help, how to report a problem, and how to talk to us about Pro or Enterprise.

## Get help

- The [guide](user-guide/index.md) is organised by what you want to do. [Troubleshooting](user-guide/troubleshooting.md#troubleshooting) lists what Studio shows when something is wrong and what to check. The list starts with the most common problem.
- The [FAQ](faq.md) answers the questions that come up first.
- [What this build cannot do](user-guide/limits.md) lists the known gaps, so you can tell whether your problem is one of them.

In Studio, **Help, Why is nothing arriving?** shows the steps to check a port that is open and silent. **Tools, Setup check** lists what your computer lacks for ports that other programs can open.

## Report a problem

Open an issue on the project's [GitHub issues](https://github.com/iainchesworthlabs/virtual-serial-studio/issues) page. In the issue, include:

- The version, which **Help, About** shows, and your system.
- What happened and what you expected.
- The steps to repeat it.
- The text of any message.

The smallest setup or command that shows the problem helps most. **File, Support bundle** saves a ZIP with the version, the driver state, your setup, the event log and the serial ports on your computer. It does not hold the bytes your ports sent or received, unless you tick a part from a plugin that holds them. You can read each file before you save it. Studio sends nothing. You attach it yourself if you want to.

**Do not attach a capture or any data taken from a customer's equipment, or from equipment that is not yours.** Make a small one that shows the problem.

One person maintains Studio, so there is no promised response time and no promised schedule for a fix.

## Report a security problem

Report it privately, not as a public issue. Use [GitHub's private vulnerability reporting](https://github.com/iainchesworthlabs/virtual-serial-studio/security/advisories/new). If you cannot, open an issue that says only that you have a security matter. Put no details in it. The maintainer will arrange a private channel. [Security](security.md) says what is a security problem and what the program sends over a network.

## Talk to us { #talk-to-us }

For Pro, Enterprise, a trial, plugins or anything that is not a fault in the program, use the form below or write to support@virtual-serial-studio.com. Tell us what you want to do and which edition you ask about. Tell us how many people and computers will use it and which systems you run.

The form goes to one person and to no one else. Nothing you write is published. There is no automatic reply. We answer by email from our own address.

Put nothing confidential in the form. Do not send a capture or any data from a customer's equipment. <a href="/privacy/#contact-form">What the form keeps, and for how long</a>.

<form id="contact-form" class="vss-form" method="post" action="/api/contact">
<input type="hidden" name="source" value="virtual-serial-studio">
<p class="vss-form__help">Every field is needed except the organisation.</p>
<div>
<label for="cf-name">Your name</label>
<input id="cf-name" name="name" type="text" autocomplete="name" maxlength="100" required>
</div>
<div>
<label for="cf-organisation">Organisation <span class="vss-form__opt">(optional)</span></label>
<input id="cf-organisation" name="organisation" type="text" autocomplete="organization" maxlength="150">
</div>
<div>
<label for="cf-email">Your email address</label>
<input id="cf-email" name="email" type="email" autocomplete="email" maxlength="254" required aria-describedby="cf-email-help">
<p id="cf-email-help" class="vss-form__help">This is where we reply. Give one address.</p>
</div>
<div>
<label for="cf-topic">What are you asking about?</label>
<select id="cf-topic" name="topic" required>
<option value="">Choose one</option>
<option value="pro">The Pro edition</option>
<option value="enterprise">The Enterprise edition</option>
<option value="trial">A trial</option>
<option value="plugins">Plugins</option>
<option value="other">Something else</option>
</select>
</div>
<div>
<label for="cf-message">Your message</label>
<textarea id="cf-message" name="message" rows="7" minlength="10" maxlength="4000" required aria-describedby="cf-message-help"></textarea>
<p id="cf-message-help" class="vss-form__help">At least 10 characters and at most 4,000, with no more than two web addresses.</p>
</div>
<div class="vss-form__trap" aria-hidden="true">
<label for="cf-ref">Leave this field empty</label>
<input id="cf-ref" name="ref_code" type="text" tabindex="-1" autocomplete="off">
</div>
<div class="vss-form__consent">
<input id="cf-consent" name="consent" type="checkbox" value="yes" required>
<label for="cf-consent">I agree that Iain Chesworth Labs can use what I send here to answer me. <a href="/privacy/#contact-form">What is kept, and for how long</a>.</label>
</div>
<button class="icl-button" type="submit">Send message</button>
</form>

## What support each edition includes { #support-by-edition }

| Edition | Support |
| --- | --- |
| Community | Help from the community on the GitHub issues page. There is no promised response time and no promised schedule for a fix. Only the newest release receives fixes. |
| Pro | Details on request. |
| Enterprise | Details on request. |

[Pricing](pricing.md) compares the editions.
