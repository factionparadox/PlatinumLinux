# Platinum Linux

A source-based Linux distribution that you compile for your own machine.
Linux From Scratch underneath, its own init, boot loader and package
manager, a CachyOS kernel cut down to your hardware, and a Mac OS 9
Platinum desktop. Out of the box it's tuned for the **Framework Laptop 13
Pro** (Core Ultra 300); a few settings retune it for any x86-64 computer
(see [Making it yours](#making-it-yours)).

- **Linux From Scratch 13.1** for the base, and its companion book (BLFS)
  for the desktop's programs: every one compiled from its original source
  as a **port** (a recipe in `ports/`), for your computer's CPU
  (`-march=x86-64-v3 -mtune=pantherlake` for the 13 Pro). No distribution's package server
  anywhere: only each program's own tarball, checked against a checksum.
  Firefox, Vesktop and the Intel firmware come ready-made from Mozilla,
  Vesktop's developers and kernel.org.
- **USE flags**: one line in `/etc/platinum/use` turns features on (word)
  or off (-word) for every program; `/etc/platinum/use.d/<program>` for
  one. A changed flag recompiles only what uses it.
- **Discovery** (ours, `discovery/`) is a file manager after the Mac OS 9
  Finder: one card holding a desktop, with spatial folder windows that
  remember where they were, icon and list views, drag to move (copy to
  another disk, or with Alt), Copy, Cut and Paste (shared with Thunar and
  GTK programs), copies with a progress window and a Stop button, drag and
  drop to and from other programs (XDND), rename in place, Get Info, and
  the shared freedesktop.org Trash with Put Away. Still growing; Thunar
  stays the default until it can do everything Thunar does for you.
- **platina** (ours, `platina/`) is the terminal: xterm-compatible
  (256 colours and truecolour, mouse, the alternate screen, bracketed
  paste), 10,000 lines of scrollback behind a Mac OS 9 scroll bar, select
  with the mouse (double-click a word, triple-click a line), Ctrl+Shift+A,
  C and V to select all, copy and paste, and a right-click menu for Copy, Paste, Clear
  Scrollback and text size. Box-drawing and block characters are drawn
  rather than taken from the font, so lines meet and half-block pictures
  have no seams. suckless st stays installed as a spare.
- **platinum-desktop** (ours, `desktop-picture/`) puts a PNG or JPEG behind
  the cards and on Discovery's desktop: fit (the whole picture, its edges
  carried out to a screen of another shape), fill, centre or tile.
  `platinum wallpaper <picture>`, or Use as Desktop Picture in Discovery.
  The default is "A peek into the system" by diinki, from Linux Retroism
  (MIT licence, in /usr/share/licenses/linux-retroism).
- **Spring-loaded cards**: drag anything (a file, a picture from Firefox)
  up onto the menu bar and hold it there: platinum-wm brings up the next
  card, then the next, every second and a half. Move down onto the card you
  want and drop.
- **ptpkg** (ours) is the package manager. It works out what a program
  needs, compiles that first, in order, and keeps track of what's
  installed and why. Each Pkgfile's first line says what it needs
  (`# Depends on: glib libx11`); `ptpkg install mpv` compiles whatever mpv
  needs that's missing, then mpv. `ptpkg remove` won't take away something
  another program needs, and `ptpkg orphans` lists what nothing needs any
  more. Underneath, **pkgmk** (ours) compiles a port into a package, and
  pkgadd, pkgrm and pkginfo (CRUX's pkgutils) unpack, remove and list the
  files.
- **platinum-init**: our own init in C. It runs one boot script, keeps the
  desktop running on the first console, and shuts down cleanly. No systemd,
  no OpenRC; udev is taken from systemd's source on its own.
- **linux-cachyos**: the CachyOS kernel (BORE scheduler) carrying only the
  drivers in `kernel/modules.list`, the hardware you actually have. No initramfs on the installed system.
- **Startup**: our own boot loader (`boot/`), a UEFI program in C. A
  Platinum window lists the kernels in `\EFI\platinum\startup.conf`, counts
  down, and says what it does: which file, how big, which options it hands
  to Linux. E edits the options for one start, F opens the firmware's
  settings. The firmware also keeps a "Platinum (no boot loader)" entry that
  starts the kernel directly, in case Startup itself breaks.
- **Battery first**: the CPU leans towards saving power, idle devices sleep
  (PCI, USB, sound), compressed swap in memory (zram), few services.
- **X11, no compositor.** Nothing redraws when nothing changes.
- **platinum-wm**: our own window manager in C. Every window is a **card**,
  each workspace is a **stack**, one card on screen at a time under a
  Platinum menu bar, like HyperCard.
- **App Nap.** Cards you aren't looking at move to a low-priority group on
  the efficiency cores.
- **Home card**: Midnight Commander in a Platinum skin, inside tmux.
- **platinummenu**: our menu and search, reworked from suckless dmenu.
- **platinum-lock**: an OS 9-style password dialog, also the first thing
  you see after switching on (the disks aren't encrypted, so the screen is
  locked instead).
- **`platinum`**: everyday jobs in plain words (`platinum help`); each one
  prints the command it runs.
- **Manual pages** for everything of Platinum's own: start with
  `man platinum-linux` (the overview) and `man platinum-packages` (every
  way to get software on), then platina, ptpkg, pkgmk, platinum-wm,
  discovery, platinummenu, platinum-desktop, platinum-lock, startup,
  platinum-init and platinum-install.

## Building the ISO

On any Linux computer with an x86-64 CPU that has AVX2, and about 40 GB
free (on Arch-based systems the build offers to install what it needs):

    git clone https://github.com/factionparadox/PlatinumLinux && cd PlatinumLinux && sudo ./build

It writes only inside the repo's `work/` and `out/` folders; no disk,
partition or boot entry of that computer is touched. The ISO lands in
`out/`. It takes hours (everything is compiled), and stops at anything
that fails with the end of its log; run it again and it carries on from
there. Stages, each skipped once done:

1. **host**: checks the computer doing the build.
2. **sources**: LFS's tarballs, checked against LFS's checksums (`lfs/sources`).
3. **toolchain**: LFS chapters 5–6, as an ordinary user, not root.
4. **temptools**: LFS chapter 7 in the image, then the packaging tools.
5. **core**: LFS chapter 8 as ports (`ports/core`).
6. **desktop**: X, Mesa, GTK, sound, networking, disks, Firefox, and the everyday programs: Thunar (files), Mousepad (text), Ristretto (pictures) and MuPDF (PDF and e-books) (`ports/desktop`).
7. **platinum**: the kernel, the init, the desktop and the look (`ports/platinum`).
8. **configure**: settings, the live USB's user, the recipes for `platinum update`.
9. **live**, **iso**: the squashed image, its start-up, and a UEFI ISO that
   starts with Startup.

`sudo ./build again` redoes the tiers and the ISO after a `git pull`
(only changed recipes compile), `sudo ./build desktop mesa` rebuilds one
port, `sudo ./build chroot` opens a shell inside the image,
`sudo ./build status` shows what's done.

## Making it yours

Everything machine-specific is a setting, so the same repo builds a
Platinum tuned for whatever you run it on. Put your changes in
`build.local` at the top of the repo (same syntax as `build.d/config`;
git ignores it, so `git pull` never clashes with it):

    # build.local: a desktop with a Ryzen 7 7700
    PLATINUM_CFLAGS="-O2 -march=znver4 -pipe"
    PLATINUM_KEYMAP="us"
    PLATINUM_XKB_LAYOUT="us"
    PLATINUM_TIMEZONE="America/New_York"
    PLATINUM_LOCALE="en_US.UTF-8"

- **CPU**: `PLATINUM_CFLAGS`, its family by name or `-march=native`. The
  build runs what it compiles, so build on the computer Platinum is for
  (or one whose CPU can do everything that one can), and it needs AVX2
  (x86-64-v3) at least.
- **Features**: `PLATINUM_USE`, a word to turn one on, `-word` to turn it
  off; each Pkgfile's `flags=(...)` lists the ones it understands.
- **Drivers**: `kernel/modules.list` is `lsmod` from the 13 Pro, and the
  kernel also takes every driver loaded on the computer doing the build.
  Building on the machine Platinum is for covers it; otherwise add `lsmod`
  from that machine (under any Linux, with everything you use plugged in)
  to the list. `kernel/platinum.config` is what's built in regardless.
- **Firmware**: `ports/desktop/linux-firmware` keeps only Intel's
  (graphics, Wi-Fi, Bluetooth, sound). For AMD graphics, or Wi-Fi from
  Realtek, MediaTek or Qualcomm, copy their folders in that recipe the way
  it copies Intel's.
- **Language, keyboard and clock**: `PLATINUM_LOCALE`, `PLATINUM_KEYMAP`,
  `PLATINUM_XKB_LAYOUT`, `PLATINUM_TIMEZONE`.
- **Keys, colours, fonts**: each of Platinum's own programs keeps them in
  its `config.h` (`wm/`, `platina/`, `discovery/`, `menu/`).

Then `sudo ./build` (or `sudo ./build again` after changes).

## Installing

Write the ISO to a USB stick, start the laptop from it (F12 at power-on)
and you're in Platinum, running from the stick, with the installer open on
a card of its own. It installs over a system you already have:

- you pick the partition that becomes Platinum (it's erased)
- you pick the partition with your home folders: it's kept exactly as it
  is, and Platinum uses your folder in it as the same user who owns it now.
  It refuses to erase a partition that has home folders on it.
- an existing swap partition, or a swap file it makes, for hibernation
- "Platinum" (Startup) goes first in the boot order, with "Platinum (no
  boot loader)" after it, which starts the kernel directly if Startup
  ever breaks

If something won't start, Platinum says why. **`fault`**, the fault
locator, checks the machine in the order it starts (the USB stick, the
boot, disks, graphics, Wi-Fi, X, the session, sound, power) and gives each
fault a code that always means the same thing (`G-04`: graphics firmware
missing). It runs by itself when the live USB can't find its stick or the
desktop doesn't start, and from the boot menu's "fault locator" entry; it
saves its report to the USB stick as `FAULTS.TXT`, so any other computer
can read it. `man fault` lists every code and what to do about it.

## Keeping it up to date

`platinum update` fetches Platinum's latest recipes into
`/usr/src/platinum` and compiles whatever changed on the laptop itself;
`platinum changes` shows what that would be. `platinum flags` shows the USE
flags, `platinum flags edit` changes them.

Some recipes aren't installed to begin with, for when you want them:
`powertop`, `go` (compiled from source all the way up from Go 1.4, the
last Go written in C), `fzf`, `ani-cli`, and `steam`. Steam is 32-bit, so
`platinum add steam` first compiles the **lib32** tier (`ports/lib32`): a
32-bit compiler of its own, then the 32-bit C library, X libraries and
Mesa, all in `/usr/lib32`, leaving the 64-bit system alone. Steam itself
is Valve's closed program; the rest of it downloads into
`~/.local/share/Steam` the first time it runs.

## What's where

| Path | What |
|---|---|
| `build`, `build.d/` | the builder and its stages; `build.d/config` has the compiler and USE flag defaults |
| `lfs/` | LFS's source list and the toolchain steps |
| `tools/pkgmk` | Platinum's package maker |
| `ports/core`, `ports/desktop`, `ports/platinum` | the recipes, each tier built in the order in its `ORDER` |
| `init/` | platinum-init and its boot, console and shutdown scripts |
| `system/` | Platinum's scripts and settings, installed by the platinum-base port |
| `system/usr/bin/platinum-install` | the installer |
| `kernel/` | what the kernel must have built in, and its driver list |
| `initramfs/` | the live USB's start-up |
| `wm/`, `menu/`, `lock/`, `platina/`, `discovery/`, `desktop-picture/`, `theme/`, `sound/` | the desktop |

## Keys

| Keys | Action |
|---|---|
| Super+1–9 | go to stack 1–9 |
| Super+Shift+1–9 | move this card to stack 1–9 |
| Ctrl+Super+1 / 2 / 3 / 4 | first / previous / next / last card (HyperCard's Go menu) |
| Ctrl+Super+← / → | previous / next card |
| Super+Tab, Ctrl+Super+\` | Back: the card you were on before |
| Super+E, Ctrl+Super+H | Home card |
| Super+Space | search apps and files |
| Super+T / W / V | terminal / Firefox / mpv |
| Super+F | Discovery, Platinum's own Finder (F for Finder) |
| Super+D | Vesktop (Discord) |
| Ctrl+Super+N | Wi-Fi |
| Ctrl+Super+M | mount or unmount a USB stick |
| Super+Q | close card (or the dialog on top) |
| Super+X / Super+Z | lock / sleep |
| Super+Shift+Z | hibernate (saves to swap, powers off) |
| Super+Shift+S | screenshot a region |
| Ctrl+Super+Shift+Esc | log out |

Thunar has no key of its own: find it with Super+Space.

In platina:

| Keys | Action |
|---|---|
| Ctrl+Shift+A / C / V | select all / copy / paste |
| Shift+Insert, middle click | paste the selection |
| Shift+PgUp / PgDn | scroll back / forward a page |
| Shift+Home / End | top / bottom of the scrollback |
| Ctrl+Shift+Plus / Minus / 0 | bigger / smaller / actual-size text |
| right click | Copy, Paste, Select All, Clear Scrollback, Reset, text size |

Change any of these in `wm/config.h`, then `sudo ./build platinum platinum-wm` and `sudo ./build again` for a new ISO (or `platinum rebuild platinum-wm` on the laptop).

## Theme

Mac OS 9 Platinum:

- **ChicagoFLF** (public domain, Robin Casady) for the bar, menus and GTK
- **Fira Mono** (SIL OFL) in the terminal
- **Azur**, Platinum's penguin, as fastfetch shows him: a little blue
  penguin chick, the smallest kind, with platinum-blue eyes, drawn in
  Platinum's greys and lavender (`theme/fastfetch-penguin.py`)
- **ClassicPlatinumStreamlined** GTK theme and **RetroismIcons** from
  [linux-retroism](https://github.com/diinki/linux-retroism) (MIT), for GTK 3 and GTK 4
- **The classic Mac cursors** (arrow, wristwatch, counting hand, I-beam) from
  [classic-mac-cursors](https://github.com/zenwheel/classic-mac-cursors), drawn at
  twice their 16-pixel size
- **Mac OS 8/9 sounds** from the [Bondi](https://github.com/garrisonr/omarchy-bondi-theme)
  sound theme: the startup chime when the desktop starts, and Wild Eep for every
  X bell (a terminal's beep, a wrong password at the lock screen, the volume keys).
  `platinum-sound` plays the others (Sosumi, Quack, Droplet, Indigo);
  `touch ~/.config/platinum/quiet` silences them all.

Every part is pinned to a commit. The cursor pictures and the sounds are
Apple's: `./build` downloads them for your own machine, and this repository
doesn't carry them. Don't pass on an ISO that includes them.

## Status

The full from-source build runs end to end and makes a 1.2 GB ISO. On the
laptop, the USB stick starts: Startup, the kernel, and the live USB's
start-up finding the stick and its image. The rest is next to be tried on
the real hardware: the desktop on Panther Lake's graphics, Wi-Fi, sound,
the touchpad, sleep and hibernate, brightness, and installing to the disk.
The fingerprint reader isn't supported yet.
