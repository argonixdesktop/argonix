<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/pictures/logo-white.svg">
  <img src="docs/pictures/logo-black.svg" width="110" alt="Argonix logo">
</picture>

# Argonix

**A Linux desktop and distribution that feels calm, polished and finished,<br>from the startup picture to the last dialog.**

![Built on CachyOS](https://img.shields.io/badge/built_on-CachyOS-2b6cb0) ![Desktop: Wayland](https://img.shields.io/badge/desktop-Wayland-2b6cb0) ![Computers: x86_64](https://img.shields.io/badge/computers-x86__64-2b6cb0)

[Tour](docs/FEATURES.md) · [Intelligence](#argonix-intelligence) · [Android](#android-apps-beside-all-the-others) · [Get it](#get-it) · [Documentation](#documentation) · [Help and ideas](#help-and-ideas)

<img src="docs/pictures/calendar.jpg" width="900" alt="The Argonix desktop in dark mode with Calendar open">

</div>

Argonix is a whole system: its own desktop and apps, brought from PureDarwin's Argon to Linux as native programs, on top of
CachyOS and Arch Linux. It aims to be light enough for older computers and quick on new ones, from a single image.

> [!NOTE]
> Argonix is young. It is used every day by the people who make it, but on few kinds of computers so far. Try it from a USB stick first, and keep a backup.

## Argonix Intelligence

<img src="docs/pictures/assistant.jpg" alt="Argonix Intelligence answering a question, beside its settings">

An assistant that is part of the desktop. Say "Hey Argonix", or click its icon and type.

- **It does things:** opens programs, finds files, writes mail, plans your calendar, sets timers, changes settings.
- **You choose what it thinks with:** Claude, ChatGPT, Grok or Gemini, with the plan you already have or an API key. Or a server of your own.
- **Connected with one click:** Argonix installs what is needed and opens the sign-in page.
- **It asks first** before it sends, changes or deletes anything, and shows exactly what will happen.
- **It is off** until you turn it on.

[How it works and what it can do](docs/FEATURES.md#argonix-intelligence)

## A look around

<table>
<tr>
<td width="50%" valign="top"><img src="docs/pictures/mail.jpg" alt="Mail"><p><b>Mail and Calendar</b><br>Gmail, iCloud and other providers, several accounts at once.</p></td>
<td width="50%" valign="top"><img src="docs/pictures/launcher.jpg" alt="Launchpad"><p><b>Launchpad</b><br>Every program on one screen, in folders if you like. Type to find one.</p></td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/pictures/settings.jpg" alt="Settings and Control Center"><p><b>Settings and Control Center</b><br>The whole computer in one place, light or dark.</p></td>
<td width="50%" valign="top"><img src="docs/pictures/files.jpg" alt="Files and Calculator"><p><b>Files</b><br>Folders, USB drives, other disks and network places.</p></td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/pictures/chooser.jpg" alt="The startup chooser"><p><b>Startup chooser</b><br>Your systems as pictures, and earlier states of Argonix if an update goes wrong.</p></td>
<td width="50%" valign="top"><img src="docs/pictures/login.jpg" alt="The lock screen"><p><b>Lock screen</b><br>It follows your wallpaper.</p></td>
</tr>
</table>

[Take the whole tour](docs/FEATURES.md)

## Android apps, beside all the others

One switch in Settings loads Android with the Play Store ([Waydroid](https://waydro.id)) and leads you through the sign-in with Google.
This part is new, so expect a rough edge here and there.

- **Windows like any other:** a title bar, a Dock icon, a place in Launchpad, and <kbd>F11</kbd> for the whole screen.
- **Notifications** arrive with those of your other programs.
- **Apps from a file:** double-click an .apk, .apks, .apkm or .xapk. Apps made only for phone processors do not run, and Argonix says so.
- **If Android hangs,** Argonix notices and starts it again.

## What else it brings

**Every day**

| | |
|---|---|
| **Your Linux programs** | Wayland and X11 programs show up in the Dock, search and Launchpad |
| **Your browser** | Chrome or Firefox, chosen while installing, straight from Google or Mozilla |
| **Launchpad and Dock, your way** | drag programs into place, make folders, and put the Dock at the bottom, left or right |
| **Pictures and films of the screen** | press <kbd>Print</kbd> for a display or an area, or record a film with sound |
| **Printing and scanning** | finds the printers around you, shows what is printing, scans pages into one PDF with text you can search |
| **Folder sharing** | right-click a folder to share it on your network, and choose who may open or change it |

**Your computer**

| | |
|---|---|
| **Several displays** | line them up with one click, and choose the display a program always opens on |
| **Fans** | automatic, quiet, full speed, or a curve you draw, for the fans of the computer and its graphics cards |
| **Disks** | check, repair, erase and partition, make an image of a drive and put it back |
| **Games** | Steam, a choice of graphics card per program, tearing control for full-screen games |
| **Touch and tablets** | with the keyboard off, one on the screen, a picture that turns with the tablet, and a held finger for the right click |
| **Old and new computers** | the installer picks the packages that suit the processor |

**Peace of mind**

| | |
|---|---|
| **Earlier versions of your files** | right-click a file to get back how it was |
| **Updates by themselves** | if you like: in the background, and nothing restarts without you |
| **A way back** | the system is saved before every update |
| **Safety** | a firewall that is on, signed packages, disk encryption if you want it |
| **Your say** | report a problem or an idea from the menu at the top left |

## Get it

For now you build the image yourself, with one command on CachyOS or Argonix:

```sh
git clone https://github.com/argonixdesktop/argonix.git
cd argonix
./build-iso.sh
```

It installs nothing on your computer and needs no administrator. You need about 20 GB of room and an internet connection.
The image is in `build/iso` at the end. Write it to a USB stick, or copy it onto a [Ventoy](https://www.ventoy.net) stick.

<table>
<tr>
<td width="50%"><img src="docs/pictures/install-disk.jpg" alt="The installer asks where Argonix should go"></td>
<td width="50%"><img src="docs/pictures/install-browser.jpg" alt="The installer asks for a browser"></td>
</tr>
</table>

**Your computer needs** a 64-bit Intel or AMD processor and UEFI, with Secure Boot off.

## Documentation

| | |
|---|---|
| [Tour](docs/FEATURES.md) | everything Argonix has, with pictures |
| [Installing](docs/INSTALL.md) | from the USB stick to the first login |
| [Building the image](docs/BUILD.md) | the steps, your own key, and help when one fails |
| [How it is put together](docs/ARCHITECTURE.md) | for the curious |
| [Working on Argonix](CONTRIBUTING.md) | changing it and sending your changes |

## Known issues

- **Some X11 programs come up far too large on laptops.** Argonix does not tell X11 programs a scale yet, so some work one out from
  the size of the display. Wayland programs are not affected. If the program has a setting for the size of its interface, turn that
  down. For programs built with winit, starting them with `WINIT_X11_SCALE_FACTOR=1` in the environment helps too.
- **Programs built on Chromium, other than Google Chrome, can flicker on old Radeon graphics cards,** such as those in iMacs from 2011.
  For those that take Chromium's options, `--ozone-platform=x11` may help. Google Chrome itself is fixed.

## Help and ideas

Something broken, an idea, or news about how it runs on your computer? [Open an issue](https://github.com/argonixdesktop/argonix/issues/new/choose),
there is a short form for each. Issues are public, so leave out anything personal.

## Thanks

To [PureDarwin](https://www.puredarwin.org), whose Argon desktop this grew from, and to the people behind neuswc, CachyOS,
Arch Linux, Limine, Wayland, PipeWire and the many other projects Argonix stands on. Their licences and credits stay with their
code, [LICENSE](LICENSE) has an overview.

Argonix is an independent project. It is not affiliated with or endorsed by Apple, CachyOS, Arch Linux or PureDarwin.
