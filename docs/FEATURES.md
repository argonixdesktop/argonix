# What Argonix has

A tour of the parts. Every picture was taken on the real thing.

## Starting up

<img src="pictures/chooser.jpg" width="800" alt="The startup chooser with Argonix and Repair">

Press a key while the logo shows, and the chooser opens. It lists what is on the computer: Argonix, Windows or another
Linux if they are there, and Repair. **Press the down arrow on Argonix to pick an earlier state of the system.**

<img src="pictures/earlier.jpg" width="800" alt="Earlier states in the startup chooser">

The system saves such a state before every update, and you can make one in Settings. If an update goes wrong, start the state
from before it. The chooser is built on the Limine boot loader.

## Argonix Intelligence

<img src="pictures/assistant.jpg" width="800" alt="Argonix Intelligence answering a question">

An assistant that is part of the desktop. Say "Hey Argonix", or click its icon
in the menu bar and type.

- **It does things:** opens programs, finds files, writes mail, looks at your calendar, sets timers and changes settings.
- **It asks first** before it sends mail, changes or deletes something, runs a command or shuts down. You see exactly what will happen.
- **It knows your voice.** Say its name a few times in Settings and it answers to you.
- **It is off** until you turn it on.

<img src="pictures/asks.jpg" width="800" alt="Argonix Intelligence asking before it deletes a file">

**You choose what it thinks with,** in Settings > Argonix. Click Connect, and Argonix installs what is needed and opens the sign-in page:

| With | How |
|---|---|
| Claude | your plan through Claude Code, or an API key |
| ChatGPT | your plan through Codex, or an API key |
| Grok | your plan through Grok Build, or an API key |
| Gemini | your plan through Antigravity, or an API key |
| Your own server | Ollama, llama.cpp, LM Studio, vLLM and others that speak the same language |

With a plan, the AI's own program is signed in and does the talking: Argonix never sees your password or its sign-in. Keys are
kept encrypted. What you ask, and the files or mail it needs to answer, go to the AI you chose. With your own server they stay with you.

## The desktop

<img src="pictures/calendar.jpg" width="800" alt="The desktop with Calendar">

- **Menu bar and Dock,** with the menus of the program in front. The Dock sits at the bottom, left or right, and can hide by itself.
- **Launchpad:** every program on one screen, type to find one. Drag programs into place, or onto each other for a folder.
- **Search:** <kbd>Super</kbd> + <kbd>Space</kbd> finds programs, files and settings.
- **Windows** snap to sides and corners. <kbd>F11</kbd> puts any program over the whole screen.
- **Several displays:** line them up with one click. Right-click a program in the Dock and choose Open On to give it a display of its own.
- **Control Center:** Wi-Fi, Bluetooth, sound, brightness and more. You choose what is in it.
- **Screenshots and films:** <kbd>Print</kbd>, or <kbd>Super</kbd> + <kbd>Shift</kbd> + <kbd>S</kbd>. Take a display or an area, or record a film with sound.
- **Light, dark or by the time of day,** with accent colours and twelve wallpapers.

## The apps

| | |
|---|---|
| **Files** | folders, USB drives, other disks and network places; earlier versions of a file, and folders shared on your network, with a right click |
| **Mail** | Gmail, iCloud and other providers, several accounts |
| **Calendar** | the same accounts, invitations and reminders |
| **System Monitor** | what runs, what it uses, and the services behind it |
| **Disks** | drives and volumes: check and repair, erase, add, resize and delete volumes, mount and eject, make an image of a drive and put it back |
| **Logs** | what the kernel, the system and your programs report, live, with errors and crashes by themselves |
| **Text Editor, Image Viewer** | text files and pictures |
| **Terminal, Calculator, Screenshot, System Information** | what the names say |
| **Settings** | all of the computer in one place, from displays to fans |

## Android apps

A switch in Settings loads Android with the Play Store ([Waydroid](https://waydro.id)). Google wants to know each Android once:
Argonix copies the number, opens Google's page for it and tells you when you can sign in.

- **They behave like all others:** windows of their own, Dock icons, a place in Launchpad, <kbd>F11</kbd>, notifications and Force Quit.
- **Files** ending in .apk, .apks, .apkm and .xapk install with a double click. Apps made only for phone processors do not run.
- **A hung Android** is noticed and restarted. Settings has a button for it too.
- **One lock is enough.** Google may ask for a PIN or a pattern. Android keeps it, but its lock screen stays away: Argonix has its own.

## Printers and scanners

- **Printing** works from every program: Settings finds the printers around you, one click adds them. The queue can be paused, resumed and cancelled.
- **Scanning** is in Settings > Printers & Scanners. Several pages become one PDF, with text you can search if you want it.

## Fans

Settings > Fans has every fan the computer lets anybody set: those on a desktop's board, of NVIDIA and AMD graphics cards, and a Mac's.
Leave one on Automatic, set its speed, or draw a curve. Save profiles and switch between them in Control Center. When something gets
hot, the fans speed up whatever you set.

## Touch and tablets

- **With the keyboard off,** a button brings one on the screen, and the picture turns with the tablet.
- **Hold a finger still** for a right click.
- **Every computer** can have the on-screen keyboard: Settings > Accessibility.

## Keeping it safe

- **Firewall:** on from the start. Remote login is off, and when on it answers only nearby computers and Tailscale.
- **Software Update** brings CachyOS, Arch and browser updates together, saves the system first, and asks for a restart only when one is needed. It can install updates by itself, and never restarts by itself.
- **Earlier versions of files** are kept as you work. Settings decides how often and how long.
- **Encryption** of the whole disk is offered while installing.
- **After a crash** of the desktop, your programs come back, all but the one that caused it.
- **Report a Problem or Idea** is in the menu at the top left. Reports are public on GitHub.

## Games

Steam runs as usual. Choose a graphics card for each program in Settings > Games, and allow tearing for full-screen games.
