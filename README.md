# Platinum Linux

A personal OS for one machine: the **Framework Laptop 13 Pro** (Core Ultra 5 325H).
Think of it as what macOS is to a MacBook: built from Gentoo, compiled for this
laptop only, sealed as a read-only image, with a Mac OS 9 Platinum desktop.

- **Sealed system.** The OS is one read-only EROFS image. Updates write a new
  image to the spare slot (A/B); if it doesn't boot, the old one is still there.
- **Built from source** on the Framework, tuned with `-march=native`. Firefox and
  Rust come prebuilt (`firefox-bin`, `rust-bin`); Mesa is built without LLVM, so
  LLVM and Clang never get built.
- **No systemd.** OpenRC, with Gentoo's standalone udev for now.
- **X11, no compositor.** Nothing redraws when nothing changes.
- **platinum-wm**: our own window manager in C. Every window is a **card**, each
  workspace is a **stack**, one card on screen at a time under a Platinum menu
  bar, like HyperCard.
- **App Nap.** Cards you aren't looking at move to a low-priority cgroup on the
  efficiency cores.
- **Home card**: Midnight Commander in a Platinum skin, inside tmux.

## Build

On the Framework, from any Linux with working hardware (needs ~40 GB in /var/tmp):

```sh
git clone https://github.com/factionparadox/PlatinumLinux && cd PlatinumLinux && sudo ./build.sh
```

That runs five stages and picks up where it left off if interrupted:

| Stage | What it does |
|---|---|
| `stage3` | downloads and verifies (GPG + SHA512) the Gentoo OpenRC stage3 |
| `portage` | installs Platinum's Portage settings, fetches the signed package tree |
| `world` | compiles everything (the long one, several hours) |
| `kernel` | builds a kernel from the drivers this laptop is using right now |
| `image` | assembles the sealed image from the binary packages; asks for your password once |

Re-run one stage with `sudo ./build.sh image`; see progress with `sudo ./build.sh list`.
Settings (username, keyboard, DPI) are in `build.conf`.

Rebuilds are incremental: every compiled package is kept, so only what changed
gets compiled again.

## Disk layout

`install.sh` needs four GPT partitions on the SSD. It finds them by name, and it
never creates or resizes partitions itself:

| Name (PARTLABEL) | Size | Purpose |
|---|---|---|
| your existing EFI partition | – | kernels go in `EFI/Platinum/` |
| `platinum-a` | 12 GB | system slot A |
| `platinum-b` | 12 GB | system slot B |
| `platinum-data` | the rest | /home, settings, logs (formatted on first install) |

## Install

```sh
sudo ./install.sh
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
- The whole of `linux-firmware` is in the image; it'll be trimmed to the files
  this laptop uses.
- Panther Lake is new, so graphics and video decoding depend on recent kernel,
  Mesa and Intel media driver versions. The kernel and firmware use Gentoo's
  testing branch for that reason.
