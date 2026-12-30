# Licences

A licence is one signed file with the extension `.vsslic`. Studio checks it on
this computer and never contacts a server. With no licence, Studio is the
Community edition, which is the whole application and is free. A Pro or Enterprise licence adds official plugins, the
Microsoft-signed driver and support. A licence never limits ports, setups,
capture or files.

## Help → Licence

**Help → Licence...** shows which edition this is and what the licence
includes. The page shows these items:

- Who the licence was issued to.
- The number of the licence.
- The term of the licence.
- The state of the licence: Valid, Ends soon, Ended, Not started, Check the date or Not valid. With no licence it reads Community.
- The seats (**Site licence** when there is no count).
- The computers that the licence names, if it names any.

A seat is two computers. One is the computer you work at. The other is a computer
that you control or monitor from the first one. The serial device can be on
either computer.

The state reads Ended during the grace period too. The line under it then says
until when official plugins keep working. A table lists what the edition
includes: official plugins, the Microsoft-signed driver and support. For each
item, the table says if it is available. If it is not available, the table says
why.

The edition chip at the right of the status bar opens the same page. It reads
Community, Pro, Pro trial or Enterprise. When a licence is about to end, the
chip also counts the days left, as in Pro, 12 days left. In the grace period it
reads, for example, Pro, licence ended.

## Importing a licence

Choose **Import licence...** on the Licence page and pick the file, or drop the
`.vsslic` file on the page. Studio checks the signature. Studio copies the file
to your licence folder only if all of these are true:

- The signature is good.
- The file was not withdrawn.
- The file does not name other computers.

The file you chose stays where it was.

If a file is not valid, Studio refuses it in **Could not import the licence**.
The dialog gives the reason and **Choose another file**, and nothing changes. If
a file is the same as one that is already installed, Studio does not copy it
again. Studio says **That licence is already installed.**

An import takes effect at once, with no restart. An import never replaces or
deletes an older file. The new file gets a name of its own. Studio copies a
licence that ended in the past. The page says that the licence does not turn
anything on. If a licence starts later, the page says when it starts.

## Where licences are kept

| Folder | Where | Used for |
|---|---|---|
| Your licence folder, Windows | `%LOCALAPPDATA%\Virtual Serial Studio\licences` | Where **Import licence...** copies files |
| Your licence folder, Linux | `$XDG_DATA_HOME/virtual-serial-studio/licences`, or `~/.local/share/virtual-serial-studio/licences` when `XDG_DATA_HOME` is not set | The same |
| Your licence folder, macOS | `~/Library/Application Support/Virtual Serial Studio/licences` | The same |
| The per-machine folder, Windows | `%ProgramData%\Virtual Serial Studio\licences` | A licence an administrator puts there for every user of the computer |
| The per-machine folder, Linux | `/etc/virtual-serial-studio/licences` | The same |
| The per-machine folder, macOS | `/Library/Application Support/Virtual Serial Studio/licences` | The same |

Studio reads every `.vsslic` file in both folders and uses the one that gives
the most. It ranks the files in this order:

- A valid licence ranks before a licence in its grace period.
- A licence in its grace period ranks before a licence that ended.
- If the state is the same, Enterprise ranks before Pro.
- If the edition is also the same, the licence that ends last ranks first.

The Licence page lists the other files. Studio only reads the per-machine
folder. It never writes to it, and **Remove** does not touch a file there.

## From the command line

`vss_cli licence` prints what Studio sees on this computer. It prints one line
for each fact. These lines are always present:

- `Edition:` (`community`, `pro` or `enterprise`)
- `State:` (`none`, `valid`, `expiring`, `grace`, `expired`, `not_yet_valid`, `clock_suspect` or `invalid`)
- `Reason:` when the licence is not in force

When there is a licence, the command also prints these lines:

- `Licence:` (the number of the licence)
- `Kind:` (`trial`, `annual` or `enterprise`)
- `Licensed to:`
- `Term:` (two dates)
- `Days left:` (when the licence is in force)
- `Seats:` (a number, or `site licence`)

The last part is `Files:`. It is `none`, or it has a line for each licence file
found in the two folders. Each line gives the state of the file, and `machine`
or `user`. It gives `in use` for the file that Studio uses.

The edition and state words are the same words that the status of the control
gateway uses. The command reads files and sends nothing. Its exit status is 0
whatever it finds. It takes no options.

`vss_cli licence import <file>` checks a licence file as Studio does and copies
it to your licence folder. It prints one sentence. The exit code is:

- 0 when the licence is installed.
- 0 when the same file is already installed and nothing was copied.
- 1 when the file is refused, cannot be read or cannot be copied.

The file you give it stays where it was. Any other arguments give exit code 2
and the usage text.

## When a licence ends

In the last 30 days of a term (3 days for a trial), the chip counts the days
left. A notice at the top of the window also says when the licence ends.
**Dismiss** hides the notice until 7 days before the end. In the last 7 days,
**Dismiss** hides it until the last day. **Licence**, on the notice, opens the
Licence page.

An annual or Enterprise licence can then have a grace period. Official plugins
keep working, and the notice says how many days are left. You cannot dismiss it for good. **Remind me tomorrow** brings it back the next
day. A trial has no grace period.

After that Studio is the Community edition, and a notice says so once. Your
ports, setups and files are not lost or locked, and they open and save as
before.

A licence can also carry a date for new releases (a version window). After such
a licence ends, an official plugin whose release date is on or before that date
keeps working. A plugin that is released later needs a current licence. A
licence without the date ends as described above. A Pro licence that you buy has
the date, and it is the last day of your year. A trial does not have it.

## Renewing

To renew a licence, install a new licence file. Import it as above. It takes
effect at once. Studio opens no web page and sends nothing.

**How to renew** is on the Licence and Support pages. It opens **Renew your
licence**, a small window with two buttons. **Copy address** copies the address
to write to. **Copy licence number** copies your licence number. Quote this
number when you write.

## Removing a licence

**Remove licence** on the Licence page asks first. Then it takes the licence out
of your licence folder. Studio returns to the Community edition. Studio does not
touch the file that you imported from, so you can import it again. The button
shows only when a licence from your own folder is in use.

When more than one file is installed, each one in the list of other licences has
its own **Remove**. A licence the administrator installed has none, and the list
marks it **Installed by an administrator**.

## When the date looks wrong

Studio keeps the latest time that it saw. It also knows when it was built and
when the licence was issued. If the date on this computer is more than 48 hours
before the latest of those times, the state is Check the date. A notice says so,
and official plugins are off until the date is right. **Dismiss** on the notice
hides it until the next day.

The 48 hours allow for time zones, for daylight saving and for a computer that
keeps local time. If you set the date right, the warning stops. If the date is
already right, create a support bundle (**File → Support bundle**) and contact
support. Support can send a new licence file that sets Studio's record of the
time right.
