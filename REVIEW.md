# BSCopy: overall review (written before any change)

This document was written before anything else in this repository. It sets
out the goal, the platform choices, the screens, the plan, the risks and how
the result is tested. Later commits implement this plan.

## 1. Goal

BSCopy is a small, single-purpose operating system for the **Raspberry Pi 3
Model B**. It boots straight into a fullscreen touch app that copies files
from one storage device to another:

- plug in two USB drives (or card readers);
- the screen shows **FROM** (source) on the left and **TO** (destination) on
  the right, each with its contents;
- tick files and folders on the left, open the target folder on the right,
  tap **Copy here**;
- watch the progress, then eject both drives safely.

No desktop, no login, no network, no PC needed.

## 2. Platform choices

| Area | Choice |
|---|---|
| Build system | Buildroot 2024.02.10 with a `br2-external` tree, `build.sh` (configure / build / package / docker), Docker build image |
| Board | Raspberry Pi 3 Model B only, Raspberry Pi kernel **6.18.66** (`rpi-6.18.y`, pinned commit `c9052a63`) |
| Boot | Pi firmware → 32-bit zImage → BusyBox init → `rcS` → app respawned by `inittab` |
| Root filesystem | read-only squashfs (zstd), RAM `/tmp`, small ext4 `/data` partition for settings |
| Hotplug | `mdev` daemon + `automount` script, every USB partition mounted **read-only** at `/media/<LABEL>` |
| File systems | FAT32, exFAT, NTFS (ntfs3), ext4 built in and writable; HFS+ as a read-only module |
| Display | DRM/KMS dumb buffer with fbdev fallback; HDMI, DSI and SPI touch screens (`config.txt` documents each) |
| Touch / input | evdev with hotplug, multitouch, mouse, keyboard; 8 touch orientations |
| UI code | plain C, FreeType + DejaVu, software drawing; no toolkit, no X11/Wayland |
| Reliability | hardware watchdog, panic reboot, crash respawn, log in RAM, journaled `/data` |
| Tests / CI | host build, copy tests and screenshots on every push; image, QEMU boot test and release on `v*` tags |

## 3. Decisions

1. **One board, new kernel only.** BSCopy has a single board folder,
   `board/rpi3b`: the Raspberry Pi kernel `rpi-6.18.y` at a pinned commit,
   device trees from `arch/arm/boot/dts/broadcom/`, C library against 6.6
   headers. No older kernel and no board variants.
2. **Nothing that copying does not need**: no sound output, video codecs,
   Bluetooth, Wi-Fi, Ethernet, DHCP/NTP, Python or other scripting
   language, and `gpu_mem=32`. The image stays small and boots fast.
3. **Storage drivers built in** (`=y`), so copying never depends on module
   loading: USB mass storage + UAS, SCSI disk, MMC, FAT/VFAT, exFAT, ntfs3,
   ext4. Modules are not compressed (BusyBox `modprobe` cannot read `.ko.xz`).
4. **Safety model for drives**
   - every drive is mounted **read-only** when plugged in:
     unplugging a drive that is only being browsed can never damage it;
   - when a copy starts, only the **destination** is remounted read-write;
     after the copy it is synced and remounted read-only again;
   - each file is written to a temporary name, `fsync`ed, then renamed, so a
     power cut or unplug leaves no half-written file under the real name;
   - **Eject** unmounts the drive and powers its USB port down where the
     kernel allows (`/sys/block/sdX/device/delete`);
   - an NTFS drive that Windows did not close cleanly cannot be made
     writable by ntfs3: the app says so instead of failing silently.
5. **Copy engine in its own thread**, reporting progress through an
   `eventfd` to the UI loop: bytes, files, current file, speed, time left.
   Cancel stops after the current block and removes the temporary file.
6. **Checks before copying**: free space on the destination, FAT32's 4 GiB
   file-size limit, copying a folder into itself, read-only destination.
7. **When a file already exists**: *Keep both* (default, `name (2).ext`),
   *Replace*, or *Skip*; chosen in the confirm dialog, default in Settings.
8. **Optional verification**: read each copied file back and compare a
   64-bit hash with the source (off by default, it doubles the time).
9. **Settings on `/data/bscopy/settings.conf`**: touch orientation, conflict
   default, verify on/off. Power off and reboot buttons in Settings, because
   pulling the power while a drive is writable is the one unsafe action.
10. **Names**: OS and app `BSCopy`, binary `bscopy`, Buildroot external
    `BSCOPY`, partitions `BSCBOOT` / `BSCDATA`, hostname `bscopy`.

## 4. Target architecture

```
Raspberry Pi firmware ─► Linux 6.18 (Raspberry Pi kernel, 32-bit, custom fragment)
   ─► BusyBox init ─► rcS (mdev, /data, watchdog, automount)
   ─► bscopy (C, DRM/KMS + evdev touch, FreeType text)
         ├─ storage.c  devices under /media, free space, rw/ro, eject (/proc/self/mounts watch)
         ├─ browse.c   directory listing, natural sort, folders first
         ├─ copy.c     worker thread: plan, copy, verify, conflicts, progress
         ├─ ui.c       drawing + hit areas, scales from 480p to 1080p
         └─ main.c     state, touch gestures (tap, drag-scroll), dialogs, settings
```

### SD card

| Part | Type | Label | Size | Content |
|---|---|---|---|---|
| p1 | FAT32 | BSCBOOT | 48 MiB | firmware, `config.txt`, `cmdline.txt`, kernel, DTBs, overlays |
| p2 | squashfs | – | ~20 MiB | read-only root filesystem |
| p3 | ext4 | BSCDATA | 16 MiB | settings, last copy report |

The rest of the card stays unused (no first-boot partitioning step).

## 5. Screen mockups

Drawn for a 7" 800x480 or 1024x600 touch screen in landscape; the same
layout scales up to 1920x1080 on HDMI. Touch targets are at least 48 px high
at 480p. Dark theme: dark background, green accent for actions, red for
danger and errors, yellow for warnings.

### 5.1 Home: two panes, FROM and TO

The main screen and almost the only one. Left = source, right = destination.
Tap a device chip to change drives, tap a folder to open it, tap the box at
the left of a row to select it, drag up/down to scroll, tap **‹** to go up.

```
┌──────────────────────────────────────────────────────────────────────────────┐
│ ▣ BSCopy                                              [⇄ Swap]   [⚙]         │
├───────────────────────────────────────┬──────────────────────────────────────┤
│ FROM [SANDISK ▾]  exFAT · 35.6 GB free│ TO [BACKUP_HDD ▾]  NTFS · 388 GB free│
│ ‹  /Photos/2024                       │ ‹  /Backups                          │
├───────────────────────────────────────┼──────────────────────────────────────┤
│ [✓] ▸ January            142 items    │  ▸ 2022                              │
│ [ ] ▸ February            98 items    │  ▸ 2023                              │
│ [✓] ▸ March              210 items    │  ▸ Phone                             │
│ [ ]   IMG_0412.jpg          3.2 MB    │    notes.txt                 2 KB    │
│ [✓]   VID_0413.mp4        812.0 MB    │    (files are shown, not selectable) │
│ [ ]   IMG_0414.jpg          2.9 MB    │                                      │
│                              ░ ▐      │                                      │
├───────────────────────────────────────┴──────────────────────────────────────┤
│ 2 folders, 1 file (812 MB) selected  [Select all] [Clear] [Copy here ▶]      │
└──────────────────────────────────────────────────────────────────────────────┘
```

- Each drive chip shows the file system and the free space.
- The bottom bar always shows what will happen: what is selected (folder
  sizes are counted when the copy starts); **Copy here** copies into the
  folder open on the right.
- **Copy here** is greyed out when nothing is selected, when both panes show
  the same folder, or when no destination drive is connected.
- **⇄ Swap** exchanges the two sides (copy back the other way).
- The same drive can be on both sides (copy between its folders).

### 5.2 Picking a drive (tap a device chip)

```
┌───────────────────────────────────────┐
│ Choose the source drive               │
├───────────────────────────────────────┤
│ ● SANDISK        exFAT   28.4 / 64 GB │
│                  ███████░░░░░░  [⏏]   │
│ ○ BACKUP_HDD     NTFS   612 GB / 1 TB │
│                  ████████████░  [⏏]   │
│ ○ CARD_READER    FAT32   1.1 / 32 GB  │
│                  █░░░░░░░░░░░░  [⏏]   │
├───────────────────────────────────────┤
│                              [Close]  │
└───────────────────────────────────────┘
```

Each drive shows label, file system, used / total space, and an **⏏ Eject**
button. A drive plugged in while this list is open appears at once.

### 5.3 Confirm the copy

```
┌──────────────────────────────────────────────────────────┐
│ Copy 3 items (1.46 GB, 353 files)?                       │
│                                                          │
│ From  SANDISK:/Photos/2024                               │
│ To    BACKUP_HDD:/Backups                                │
│ Free after copying: 386.2 GB                             │
│                                                          │
│ If a file already exists:                                │
│   ( Keep both )  ( Replace )  ( Skip )                   │
│                                                          │
│ [ ] Verify copies (read back and compare, slower)        │
│                                                          │
│                         [ Cancel ]   [ Start copy ▶ ]    │
└──────────────────────────────────────────────────────────┘
```

Warnings appear in red in this dialog and **Start copy** is disabled for
blocking ones:

```
│ ✖ Not enough space: needs 1.46 GB, 0.80 GB free.          │   (blocks)
│ ✖ Cannot copy a folder into itself.                       │   (blocks)
│ ⚠ 1 file is larger than 4 GB: FAT32 cannot store it.      │   (it is skipped)
│ ✖ This NTFS drive was not safely removed in Windows.      │   (blocks)
```

### 5.4 Copying

```
┌──────────────────────────────────────────────────────────────────────────────┐
│ ▣ BSCopy                     Copying…                                        │
├──────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│                                  62 %                                        │
│      ████████████████████████████████████░░░░░░░░░░░░░░░░░░░░░░░░            │
│                                                                              │
│      0.91 GB of 1.46 GB          219 of 353 files                            │
│      21.4 MB/s                   about 26 s left                             │
│                                                                              │
│      Now: March/IMG_2210.jpg                                                 │
│      SANDISK:/Photos/2024  ──►  BACKUP_HDD:/Backups                          │
│                                                                              │
│                                                       [ ✖ Cancel ]           │
└──────────────────────────────────────────────────────────────────────────────┘
```

Cancel asks once ("Stop copying? Files copied so far are kept.") and stops
after the current block; the half-written file is removed. With
*Verify copies* on, a second phase line shows "Verifying 120 of 353".

### 5.5 Done

```
┌──────────────────────────────────────────────────────────┐
│ ✔ Copy finished                                          │
│                                                          │
│ 351 files copied (1.46 GB) in 1 min 9 s                  │
│ 2 skipped (already there)                                │
│ 0 errors                                                 │
│                                                          │
│ [ Show details ]   [ ⏏ Eject BACKUP_HDD ]   [ OK ]       │
└──────────────────────────────────────────────────────────┘
```

With errors the title turns red ("✖ Copy stopped" / "Finished with 3
errors") and **Show details** lists each file with its reason (disk full,
drive removed, read error, name not allowed on FAT32, file too large).

### 5.6 No drive connected

```
┌──────────────────────────────────────────────────────────────────────────────┐
│ ▣ BSCopy                                                          [⚙]        │
├──────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│                              ┌───────┐                                       │
│                              │  USB  │                                       │
│                              └───┬───┘                                       │
│                                                                              │
│                    Plug in the drive to copy FROM                            │
│              and the drive to copy TO (or one drive for both).               │
│                                                                              │
│        FAT32, exFAT, NTFS and ext4 drives and card readers work.             │
└──────────────────────────────────────────────────────────────────────────────┘
```

With one drive, it opens on the left and the right pane says "Plug in a
second drive, or tap the chip to copy within SANDISK".

### 5.7 Settings

```
┌──────────────────────────────────────────────────────────────────────────────┐
│ ‹ Settings                                                                   │
├──────────────────────────────────────────────────────────────────────────────┤
│ If a file already exists      ( Keep both )  ( Replace )  ( Skip )           │
│ Verify copies                 [ Off ]                                        │
│ Touch orientation             [ Normal ▾ ]   (tap test: 12 taps seen)        │
│ Show hidden files             [ Off ]                                        │
├──────────────────────────────────────────────────────────────────────────────┤
│ BSCopy 1.0.0 · Raspberry Pi 3 Model B · Linux 6.18.66                        │
│ Screen 1024x600 (DRM/KMS) · Touch: Goodix capacitive                         │
├──────────────────────────────────────────────────────────────────────────────┤
│               [ ⏻ Power off ]              [ ↻ Restart ]                     │
└──────────────────────────────────────────────────────────────────────────────┘
```

**Power off** first ejects every drive, so it is always safe to unplug
the Pi afterwards. It is greyed out while a copy runs.

### 5.8 Graphic mockups and real screenshots

An HTML version of these screens, in colour and at real sizes, is kept in
[`docs/mockup/index.html`](docs/mockup/index.html). The app also draws
every screen into PNG files on each CI run (`--render-test`, artifact
`ui-screenshots`); the 800x480 set is kept in
[`docs/screenshots/`](docs/screenshots/):

| | |
|---|---|
| ![Home](docs/screenshots/1-home.png) | ![Choose drive](docs/screenshots/2-pick-drive.png) |
| ![Confirm](docs/screenshots/3-confirm.png) | ![Copying](docs/screenshots/4-copying.png) |
| ![Done](docs/screenshots/5-done.png) | ![Settings](docs/screenshots/6-settings.png) |
| ![No drive](docs/screenshots/0-no-drive.png) | ![Message](docs/screenshots/8-message.png) |

## 6. Repository layout after the change

```
REVIEW.md                 this review
PROMPT.md                 the prompt to (re)build BSCopy with an AI agent
README.md, CHANGELOG.md, VERSION
build.sh, Dockerfile      Buildroot driver script and build container
br2-external/             Buildroot external tree (BSCOPY)
  configs/bscopy.fragment
  board/common/           rcS, rcK, mdev.conf, fstab, automount, storage helper, post-build.sh
  board/rpi3b/            board.conf, buildroot.fragment, linux.fragment, config.txt, cmdline.txt, post-image.sh, inittab
  package/bscopy/         Buildroot package of the app
src/bscopy/               the app
tests/host-test.sh        host build, copy test, UI screenshots
tests/qemu-smoke.sh       emulated boot test
docs/mockup/              interactive HTML mockup of every screen
.github/workflows/        CI: host tests on every push, image + release on v* tags
```

## 7. Risks and open points

| Risk | Mitigation |
|---|---|
| No C compiler on the development PC: code cannot be compiled locally | GitHub Actions compiles and runs the host tests on every push |
| Real-hardware behaviour (touch, display, USB power) is untested until flashed | Kernel, firmware, display and touch options are kept close to the Raspberry Pi defaults; touch orientation and screen overlays are configurable without rebuilding |
| Pi 3B USB 2.0 (shared with Ethernet) limits speed to ~20–30 MB/s | Expected; speed and time left are shown honestly |
| Two bus-powered hard disks can exceed the Pi's USB power budget | README recommends a powered hub or a 2.5 A+ supply |
| NTFS drives not safely removed in Windows mount read-only only | Clear message; the drive can still be a source |
| Raspberry Pi has no clock and no network: file times would be 1970 | Copied files keep the **source** modification times |
| exFAT/NTFS/FAT do not keep Unix permissions | Permissions are not copied; only data and times |
| Pulling the destination during a copy | Temporary file + rename; the error is reported and the copy stops |

## 8. Testing plan

1. **Host tests (CI, every push)**: build `bscopy` natively; `--copy-test`
   copies a generated tree (nested folders, empty files, a 50 MB file,
   Unicode names), then checks it with `diff -r`, a second run checks *Skip*
   and *Keep both*; `--render-test` draws every screen at 800x480,
   1024x600 and 1920x1080 and uploads them as screenshots.
2. **Image build (CI, `v*` tags or manual run)**: full Buildroot image,
   kernel option check, size report, QEMU boot smoke test.
3. **On hardware** (manual): touch on the target screen, hotplug of two
   drives, copy FAT32 → exFAT and NTFS → FAT32, cancel mid-copy, eject, power
   off from Settings.
