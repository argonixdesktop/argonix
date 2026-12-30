# Architecture

Argon is PureDarwin's desktop. This project builds its source as native Linux programs; there is no Darwin emulation.

| Layer | Source | Linux side |
|---|---|---|
| Apps: Finder, Dock, MenuBar, Settings, Terminal, Calculator, System Information, pddecor | `src/Userspace/Argon` | with `linux/` beside it |
| Frameworks: AppKit, QuartzCore, CoreGraphics, Onyx2D, CoreText, Foundation, CoreFoundation and others | `src/Frameworks` | GNUstep libobjc2, libdispatch, FreeType, fontconfig, HarfBuzz, ICU |
| Darwin calls | `linux/objc-compat` | statx, mountinfo, xattrs, /proc; `/System`, `/Library`, `/Applications` map under `ARGON_ROOT` |
| Hardware and services | `linux/iokit`, `linux/coreaudio`, `linux/pd*.c` | sysfs, kernel uevents, PipeWire (libpulse), NetworkManager (nmcli), timedatectl, UDisks |
| Compositor: neuswc + neuwld, policy in pdwm | `src/ThirdParty`, `Argon/pdwm` | DRM/KMS, libinput, XWayland; drawn with EGL/GL into GBM buffers or with pixman into dumb ones. `libswc/gpu.c` picks the GPU and replaces one that fails |
| Accounts and administrator rights | `Settings`, `loginwindow/SecurityAgent.m` | `linux/accounts`: AccountsService, `passwd`, and a polkit agent that shows SecurityAgent |
| Notifications | menu bar clock, `CalendarMenu.m` | `linux/notifications`: `org.freedesktop.Notifications` on the session bus, a program of its own; tells the menu bar its state through notify(3) |
| Login screen | `loginwindow/main.m`'s view | `linux/login`: greetd runs `argon-login` as the user `greeter`, a compositor with loginwindow alone. loginwindow passes the password to greetd, which asks PAM and starts `argon-session`. The Dock then brings the desktop up from black |
| Startup picture | - | `linux/login/plymouth`, a Plymouth theme. `plymouth-quit.conf` lets it fade before the login screen |
| Lock screen | loginwindow's look | `linux/lock`, a program of its own, always running. The compositor locks (ext-session-lock-v1, `libswc/session_lock.c`); `ARGON_LOCK_FILE` exists while it is locked, so a compositor started again after a crash starts locked |
| Volume and brightness keys | - | the compositor posts them through notify(3), `linux/keys` in the menu bar does them: sound, or logind's `SetBrightness` |
| Programs on a second GPU | `linux/gpu` | sysfs, NVIDIA's PRIME variables or Mesa's `DRI_PRIME`; `argon-gpu` on the command line |

IPC that used Mach ports runs over Unix sockets: CFMessagePort (menus) and OpenItems (files handed to a running app,
checked with SO_PEERCRED).

Repository: `src/` grew from PureDarwin (commit 00839fa2) and holds only what Argonix uses, `src/ThirdParty` has the compositor,
GNUstep's libobjc2 (dd9128ad) and lzfse (88e2d278), `build/` is generated. Licences: PureDarwin MPL-2.0 OR BSD-2-Clause, neuswc/neuwld MIT, lzfse BSD-3.

## Displays

All coordinates are points. A display's size is its mode divided by its scale, turned if it is rotated; the main one is at 0,0 and
two at the same place mirror. `libswc/displays.c` keeps each set of connected displays in `~/.config/argon/displays`. Programs
draw at the scale rounded up (AppKit) or at the exact one (fractional-scale-v1), the compositor fits that to the display.
Settings and `argon-displays` change it over wlr-output-management.

## Games

Explicit sync (`libswc/syncobj.c`, linux-drm-syncobj-v1): a commit whose buffer is not drawn yet waits in its surface's queue in
`surface.c` and is applied, in order, when the kernel says its point is reached. A buffer that was drawn from is released with a
fence of the compositor's GL work. A synchronized subsurface whose buffer is late appears after its parent's commit, not with it.

Tearing (`libswc/tearing.c`, wp-tearing-control-v1): when the view in front covers its screen and asks for it, the page flip is
asynchronous. A driver that refuses gets an ordinary flip and is not asked again before the next mode. Settings > Games turns it
off through bit 3 of the window style state.

A full screen window with the focus is in the overlay layer, above the bars: `update_covering` in `window.c`, and `xwm.c` for X11.

Steam is an add-on (`linux/addons/steam`). The 32-bit libraries it needs are part of the image, in the versions of the drivers there.

## Glass

A program marks what is blurred behind its window with `ext-background-effect-v1`. That region holds whole units, so its
round corners would be stairs. AppKit therefore sends the plain rectangle and its corner radius (`set_blur_radius` in
`pd-window-position-v1`, version 5). The compositor blends the blur through a mask made in the display's own pixels and cuts the
same shape out of the window's shadow. The blur is made before the shadow, and damage near glass is widened by the blur's reach,
so neither this frame's shadow nor the last one's gets into it. Other compositors get the stepped region as before.
