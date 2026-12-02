# Platinum Linux

A personal OS for one machine: the **Framework Laptop 13 Pro** (Core Ultra 5
325). CRUX underneath, its own init, a CachyOS kernel cut down to this
laptop's hardware, and a Mac OS 9 Platinum desktop.

- **CRUX 3.8**, a small source-based distribution: programs are built on the
  laptop from short recipes ("ports"). The compiler, LLVM, Firefox and the
  rest of the base come ready-built from CRUX's install image.
- **platinum-init**: our own init in C. It runs one boot script, keeps the
  console login alive, and shuts down cleanly. No systemd, no service manager.
- **linux-cachyos**: the CachyOS kernel (BORE scheduler), configured from
  CachyOS's own settings but carrying only the drivers this laptop loads.
  `platinum kernel` rebuilds it to include whatever is plugged in.
- **X11, no compositor.** Nothing redraws when nothing changes.
- **platinum-wm**: our own window manager in C. Every window is a **card**, each
  workspace is a **stack**, one card on screen at a time under a Platinum menu
  bar, like HyperCard.
- **App Nap.** Cards you aren't looking at move to a low-priority cgroup on the
  efficiency cores.
- **Home card**: Midnight Commander in a Platinum skin, inside tmux.
- **platinummenu**: our menu, reworked from suckless dmenu, with a password
  mode used by the Wi-Fi picker.
- **Encrypted**: swap and /home are LUKS2. One password at power-on unlocks
  both (or resumes from hibernation), then you're logged straight in. The same
  password is used for doas and the lock screen.
- **platinum-lock**: an OS 9-style lock dialog.
- **`platinum`**: everyday jobs in plain words (`platinum help`); each one
  prints the CRUX command it runs.

## Install next to another Linux

From the other system (the installer finds the tools it needs with apt):

    sudo tools/make-room 300      # once: shrink a btrfs /home to free 300 GB
    sudo tools/install-crux

It asks one y/n and one password, then runs unattended: downloads CRUX,
installs its ready-built packages, compiles the kernel and the desktop, adds
a boot entry called "Platinum" **after** the ones you have (your other system
stays the default; F12 at power-on picks Platinum), and last compiles sound,
the video player and Intel's graphics driver. If it stops, run it again and
it carries on. `sudo tools/remove-platinum` takes it all off again.

Disk layout: `platinum-root` 80 GB ext4, `platinum-swap` 32 GB and
`platinum-home` with the rest, both encrypted. The EFI partition is shared.

## What's where

| Path | What |
|---|---|
| `crux/init/` | platinum-init and its boot, console and shutdown scripts |
| `crux/ports/` | Platinum's ports: init, kernel, desktop, fonts, video driver |
| `crux/base/` | settings and scripts laid over `rootfs/` for the platinum-base port |
| `crux/mkports` | assembles the ports folder from the repo |
| `kernel/platinum.config`, `crux/kernel/extra.config` | what the kernel must have built in |
| `lib/crux-install.sh`, `lib/crux-setup.sh` | the installer's steps, shared with the VM test |
| `wm/`, `menu/`, `lock/`, `theme/` | the desktop |

`build.sh`, `install.sh`, `stages/`, `portage/`, `overlay/`, `normal/`,
`initramfs/` and `star` belong to the earlier Gentoo version and aren't used.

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

Change any of these in `wm/config.h`, then `doas prt-get update -fr platinum-wm`.

## Theme

Mac OS 9 Platinum, from free parts only:

- **ChicagoFLF** (public domain, Robin Casady) for the bar, menus and GTK
- **Fira Mono** (SIL OFL) in the terminal
- **ClassicPlatinumStreamlined** GTK theme and **RetroismIcons** from
  [linux-retroism](https://github.com/diinki/linux-retroism) (MIT), pinned to a commit

No Apple fonts, icons or sounds are included.

## Status

Tested end to end in a virtual machine: the installer run from another
system, encryption, the firmware boot entry, first start, the desktop,
restart and power-off. Not testable there, so unproven until it runs on the
laptop: Wi-Fi, sound output, the touchpad, sleep and hibernate, screen
brightness, and Intel's graphics and video-decode drivers on Panther Lake.
The fingerprint reader isn't supported yet (CRUX has no fprintd port).
