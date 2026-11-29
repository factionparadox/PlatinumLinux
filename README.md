# Platinum Linux

> **Now a normal Gentoo install.** The sealed read-only image and A/B slots
> are gone: `sudo tools/make-normal` (from your other system) turns an
> installed Platinum into an ordinary writable Gentoo root, keeping your
> encrypted swap and /home, and updates download Gentoo's ready-built
> packages (`doas emerge-webrsync && doas emerge -uDNav @world`).


A personal OS for one machine: the **Framework Laptop 13 Pro** (Core Ultra 5 325H).
Think of it as what macOS is to a MacBook: built from Gentoo, compiled for this
laptop only, sealed as a read-only image, with a Mac OS 9 Platinum desktop.

- **Sealed system.** The OS is one read-only EROFS image. Updates write a new
  image to the spare slot (A/B); if it doesn't boot, the old one is still there.
- **Built from source** on the Framework, tuned with `-march=native`. The big
  ones come prebuilt: Firefox (`firefox-bin`), Rust (`rust-bin`), and LLVM and
  Clang (Gentoo's signed x86-64-v3 binary packages; Mesa's Intel driver needs
  them for its shader compiler).
- **No systemd.** OpenRC, with Gentoo's standalone udev for now.
- **X11, no compositor.** Nothing redraws when nothing changes.
- **platinum-wm**: our own window manager in C. Every window is a **card**, each
  workspace is a **stack**, one card on screen at a time under a Platinum menu
  bar, like HyperCard.
- **App Nap.** Cards you aren't looking at move to a low-priority cgroup on the
  efficiency cores.
- **Home card**: Midnight Commander in a Platinum skin, inside tmux.
- **platinummenu**: our menu, reworked from suckless dmenu. Platinum colours and
  ChicagoFLF built in, lists open as a centred dialog, and `-P` password mode
  (used by the Wi-Fi picker).
- **Encrypted**: swap, settings and /home are LUKS2. One password at power-on
  unlocks all three (or resumes from hibernation), then you're logged straight in.
- **platinum-lock**: an OS 9-style lock dialog that takes your password or
  your fingerprint. The fingerprint also works for doas.
- **Live USB** with an offline installer: boots the same sealed image, Wi-Fi
  works from boot, and nothing is downloaded during install.

## Build

On the Framework, from any Linux with working hardware (needs ~40 GB in /var/tmp):

```sh
git clone https://github.com/factionparadox/PlatinumLinux && cd PlatinumLinux && ./star build
```

That runs six stages and picks up where it left off if interrupted:

| Stage | What it does |
|---|---|
| `stage3` | downloads and verifies (GPG + SHA512) the Gentoo OpenRC stage3 |
| `portage` | installs Platinum's Portage settings, fetches the signed package tree |
| `world` | compiles everything (the long one, several hours) |
| `kernel` | builds a kernel from the drivers this laptop is using right now |
| `image` | assembles the sealed image from the binary packages; asks for your password once |
| `live` | builds the live USB image, `out/platinum-live.img` |

Re-run one stage with `./build.sh image` as root; see progress with `./star status`.
Settings (username, keyboard, DPI) are in `build.conf`.

Rebuilds are incremental: every compiled package is kept, so only what changed
gets compiled again.

## star

`star` is Platinum's package manager: Portage underneath, plain words on top.
Run it from the repo folder. It asks for root itself, with doas on Platinum
(sudo on other systems, such as the one you first build on).

| Command | Does |
|---|---|
| `./star build` | build everything that isn't built yet |
| `./star update` | refresh packages, rebuild what changed, remake the image |
| `./star ora` | `update`, with feeling |
| `./star add htop` | add a package to Platinum and build it |
| `./star remove htop` | take a package out |
| `./star search word` | find packages |
| `./star info htop` | what it is and which options it builds with |
| `./star list` | Platinum's packages on top of the base system |
| `./star image` | remake the sealed image and live USB |
| `./star install` | put the latest image on the spare A/B slot |
| `./star clean` | remove packages nothing needs |
| `./star status` | which build stages are done |
| `./star stop` | **Time Stop**: the full update ceremony (below) |
| `./star records` | list Time Stop's before/after records |

**Time Stop** (`star stop`, also `star za-warudo`) is Platinum's full rebuild.
It says "ZA WARUDO! Toki wo tomare!", records the build (every package and
version, Platinum's list, the repo commit, kernel config and image version),
then recompiles everything from scratch, kernel included, and makes a new image
and live USB. The new build is recorded again, and the record plus a list of
what changed is committed to `records/` in this repo, so every image has a
history. If anything fails, nothing is touched and time simply resumes. Add
`--install` to put the new image on the spare slot at the end. For quick
updates that only rebuild what changed, use `star update`.

Because the system is sealed, packages are added at build time and arrive with
the next image, the same way a macOS update replaces the whole system.

## Disk layout

`install.sh` needs six GPT partitions on the SSD. It finds them by name, and it
never creates or resizes partitions itself:

| Name (PARTLABEL) | Size | Purpose |
|---|---|---|
| your existing EFI partition | – | kernels go in `EFI/Platinum/` |
| `platinum-a` | 20 GB | system slot A |
| `platinum-b` | 20 GB | system slot B |
| `platinum-swap` | 32 GB | encrypted swap, and where hibernation saves memory |
| `platinum-data` | 8 GB | encrypted system settings and logs (/etc and /var changes) |
| `platinum-home` | the rest | encrypted /home. Never touched by updates or reinstalls |

Empty partitions are encrypted and formatted on first install, after you type
FORMAT and choose the disk password.

## Booting and unlocking

There's no bootloader: the firmware starts the kernel directly (pick Platinum
A or B with F12). A tiny initramfs built into the kernel asks for your disk
password once, unlocks swap, settings and /home, then either resumes from
hibernation or starts the system and logs you in. The system image itself
isn't encrypted; it's only the OS, and everything personal is on the
encrypted partitions.

A fingerprint can't unlock the disk (the reader only answers "match" or "no
match", so there's no key to decrypt with), so it's used after boot instead:
search for **Set Up Fingerprint** to enrol, then touch the reader to unlock
the lock screen or approve doas.

## Before installing: Secure Boot

The kernel and the USB's boot menu aren't signed, so turn **Secure Boot off**
in the Framework's BIOS setup (F2 at power-on) first.

## Install from the live USB

Flash it from any Linux:

```sh
sudo dd if=out/platinum-live.img of=/dev/sdX bs=4M conv=fsync status=progress
```

Boot it with F12, then search (Super+Space) for **Install Platinum Linux**. It
asks which disk to use, then either erases it and lays out the partitions, or
reinstalls into an existing Platinum layout. /home is never touched, and you can
optionally reset system settings at the same time. Everything it
needs is already on the stick.

The live system runs entirely in RAM, so nothing you do there touches the disk
until you install.

## Install alongside your current Linux

```sh
./star install
```

It writes the image to the spare slot, copies the kernel to the EFI partition,
and adds **Platinum A/B** to the firmware boot menu. The kernel boots straight
from the firmware, with no bootloader and no initramfs. Your old OS stays in the
boot menu (F12 at power-on).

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
| Super+Shift+Z | hibernate (saves to encrypted swap, powers off) |
| Super+Shift+S | screenshot a region |
| Ctrl+Super+Shift+Esc | log out |

Change any of these in `wm/config.h` and rebuild the image.

## Theme

Mac OS 9 Platinum, from free parts only:

- **ChicagoFLF** (public domain, Robin Casady) for the bar, menus and GTK
- **Fira Mono** (SIL OFL) in the terminal
- **ClassicPlatinumStreamlined** GTK theme and **RetroismIcons** from
  [linux-retroism](https://github.com/diinki/linux-retroism) (MIT), pinned to a commit

No Apple fonts, icons or sounds are included.

## Status

First version, not yet booted on real hardware. Known limits for now:

- Graphics, Wi-Fi and audio drivers are modules loaded by udev, because they
  need firmware from the disk. Next step: build them in with the firmware
  embedded, then swap udev for libudev-zero.
- The fingerprint reader on the 13 Pro hasn't been confirmed with libfprint
  yet; the 13's Goodix reader is supported. Without a reader, platinum-lock
  and doas simply ask for the password.
- The whole of `linux-firmware` is in the image; it'll be trimmed to the files
  this laptop uses.
- Panther Lake is new, so graphics and video decoding depend on recent kernel,
  Mesa and Intel media driver versions. The kernel and firmware use Gentoo's
  testing branch for that reason.
