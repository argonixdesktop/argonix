<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/pictures/logo-white.svg">
  <img src="docs/pictures/logo-black.svg" width="96" alt="Argonix logo">
</picture>

# Argonix

**A Linux desktop and distribution that feels calm, polished and finished,<br>from the startup picture to the last dialog.**

[What it has](#what-it-has) · [Get it](#get-it) · [Documentation](#documentation) · [Help and ideas](#help-and-ideas)

<img src="docs/pictures/calendar.jpg" width="900" alt="The Argonix desktop with Calendar open">

</div>

Argonix is built on CachyOS and Arch Linux, with a desktop of its own: PureDarwin's Argon, brought to Linux as native programs.
It aims to be light enough for older computers and quick on new ones, from a single image.

> [!NOTE]
> Argonix is young. It is used every day by the people who make it, but on few kinds of computers so far. Try it from a USB stick first, and keep a backup.

## What it has

| | |
|---|---|
| <img src="docs/pictures/launcher.jpg" width="430" alt="The app launcher"> | <img src="docs/pictures/mail.jpg" width="430" alt="Mail"> |
| **Everything in one place.** Menu bar, Dock, full-screen launcher, search, window snapping. | **Its own apps.** Files, Mail, Calendar, Terminal, Settings, System Monitor and more. |
| <img src="docs/pictures/dark.jpg" width="430" alt="Settings and Control Center in dark mode"> | <img src="docs/pictures/login.jpg" width="430" alt="The login screen"> |
| **Light and dark,** with Control Center and notifications to match. | **One look throughout,** from startup to login to desktop. |

- **Your Linux programs:** Wayland and X11 programs show up in the Dock, search and the Applications folder.
- **Your browser:** choose Chrome or Firefox while installing. It comes straight from Google or Mozilla.
- **Games:** Steam, a choice of graphics card per program, and tearing control for full-screen games.
- **An assistant, if you want one:** by voice or typing, with the AI you choose, including one on your own server. It asks before anything risky.
- **A way back:** the system is saved before every update, and an older state can be started from the startup picker.
- **Safe by default:** a firewall that is on, signed packages, and disk encryption if you want it.

## Get it

You build the image yourself, with one command. On CachyOS or Argonix:

```sh
git clone https://github.com/argonixdesktop/argonix.git
cd argonix
./build-iso.sh
```

It installs nothing on your computer and needs no administrator. You need about 20 GB of room and an internet connection.
The image is in `build/iso` at the end. Write it to a USB stick, or copy it onto a [Ventoy](https://www.ventoy.net) stick.
[The build guide](docs/BUILD.md) has the details and what to do when a step fails.

**Your computer needs** a 64-bit Intel or AMD processor and UEFI, with Secure Boot off. One image serves old and new
computers: the installer picks the packages that suit the processor.

## Documentation

- [Building the image](docs/BUILD.md)
- [Installing](docs/INSTALL.md)
- [How it is put together](docs/ARCHITECTURE.md)
- [Working on Argonix](CONTRIBUTING.md)

## Help and ideas

Something broken, an idea, or news about how it runs on your computer? [Open an issue](https://github.com/argonixdesktop/argonix/issues/new/choose),
there is a short form for each. Issues are public, so leave out anything personal.

## Thanks

To [PureDarwin](https://www.puredarwin.org), whose Argon desktop this grew from, and to the people behind neuswc, CachyOS,
Arch Linux, Wayland, PipeWire and the many other projects Argonix stands on. Their licences and credits stay with their code,
[LICENSE](LICENSE) has an overview.

Argonix is an independent project. It is not affiliated with or endorsed by Apple, CachyOS, Arch Linux or PureDarwin.
