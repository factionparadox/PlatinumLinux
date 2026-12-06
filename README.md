# Platinum Linux

A personal OS for one machine: the **Framework Laptop 13 Pro** (Core Ultra
300). NuTyX underneath, its own init, a CachyOS kernel cut down to this
laptop, and a Mac OS 9 Platinum desktop.

- **NuTyX** for the base: ready-built programs through its package
  manager, `cards`. Platinum's own parts are ports (recipes) compiled with
  NuTyX's `pkgmk`.
- **platinum-init**: our own init in C. It runs one boot script, keeps the
  desktop running on the first console, and shuts down cleanly. systemd is
  there only as libraries, `udevd`, `tmpfiles` and `sysusers`, liberated
  (no birthDate field); its PID-1 programs never land on the disk.
- **linux-cachyos**: the CachyOS kernel (BORE scheduler) from CachyOS's own
  settings, carrying only the drivers in `kernel/modules.list` (the laptop,
  what plugs into it, every filesystem, virtual machines). Started by the
  firmware directly, no initramfs. NuTyX's kernel stays installed as a
  fallback, with its own boot entry.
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
  prints the `cards` command it runs.

## Building the ISO

On any Linux computer (x86-64 from the last ten years or so) with `git`,
`curl`, `bsdtar` and about 30 GB free:

    git clone https://github.com/factionparadox/PlatinumLinux && cd PlatinumLinux && sudo ./build

It writes only inside the repo's `work/` and `out/` folders; no disk,
partition or boot entry of that computer is touched. The ISO lands in
`out/`. Stages, each skipped once done:

1. **bootstrap**: NuTyX's own `install-nutyx` lays down the base.
2. **packages**: ready-built programs from NuTyX (`build.d/config`).
3. **ports**: Platinum's ports (`ports/ORDER`), compiled in the image for
   the laptop's CPU. The kernel is the long one.
4. **platinum**: settings, and the live USB's user.
5. **live**: the squashed image and a live initramfs for each kernel.
6. **iso**: a UEFI ISO with a GRUB menu in the Platinum look.

`sudo ./build again` redoes everything after the base (after a `git pull`),
`sudo ./build ports platinum-wm` rebuilds one port, `sudo ./build chroot`
opens a shell inside the image, `sudo ./build status` shows what's done.

## Installing

Write the ISO to a USB stick, start the laptop from it (F12 at power-on)
and you're in Platinum, running from the stick, with the installer open on
a card of its own. It installs over a system you already have:

- you pick the partition that becomes Platinum (it's erased)
- you pick the partition with your home folders: it's kept exactly as it
  is, and Platinum uses your folder in it as the same user who owns it now.
  It refuses to erase a partition that has home folders on it.
- an existing swap partition, or a swap file it makes, for hibernation
- "Platinum" goes first in the boot order, with "Platinum (NuTyX kernel)"
  after it

## What's where

| Path | What |
|---|---|
| `build`, `build.d/` | the ISO builder and its stages; `build.d/config` lists NuTyX's packages |
| `ports/` | Platinum's ports, built in the order in `ports/ORDER` |
| `init/` | platinum-init and its boot, console and shutdown scripts |
| `system/` | Platinum's scripts and settings, installed by the platinum-base port |
| `system/usr/bin/platinum-install` | the installer |
| `kernel/` | what the kernel must have built in, and its driver list |
| `initramfs/` | the live USB's start-up, made from NuTyX's |
| `wm/`, `menu/`, `lock/`, `theme/` | the desktop |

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
| Ctrl+Super+N | Wi-Fi |
| Ctrl+Super+M | mount or unmount a USB stick |
| Super+Q | close card (or the dialog on top) |
| Super+X / Super+Z | lock / sleep |
| Super+Shift+Z | hibernate (saves to swap, powers off) |
| Super+Shift+S | screenshot a region |
| Ctrl+Super+Shift+Esc | log out |

Change any of these in `wm/config.h`, then `sudo ./build ports platinum-wm` and `sudo ./build again` for a new ISO.

## Theme

Mac OS 9 Platinum:

- **ChicagoFLF** (public domain, Robin Casady) for the bar, menus and GTK
- **Fira Mono** (SIL OFL) in the terminal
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

Tested in a virtual machine (with NuTyX's kernel standing in for the BORE
kernel, which is only compiled on the computer doing the build): building
the image and ISO, the live USB with the installer on top, installing over
another system while its btrfs home partition (an @home subvolume) is kept
byte for byte, starting through the firmware's boot entry, the lock screen
at start-up, the desktop, doas, Firefox, locking, restart and power-off.

Not testable there, so unproven until it runs on the laptop: the BORE
kernel booting the real hardware (the "Platinum (NuTyX kernel)" entry is
there if it doesn't), Wi-Fi, sound, the touchpad, sleep and hibernate,
brightness, and Intel's graphics and video drivers on Panther Lake. The
fingerprint reader isn't supported yet.
