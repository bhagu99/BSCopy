# BSCopy – build prompt

Give the text below to an AI coding agent (for example Claude Code) in an
empty repository, or in this one to rebuild or extend it. It describes the
whole product: the operating system, the touch app, the tests and CI.

---

## Prompt

You are building **BSCopy**, a minimal single-purpose operating system for
the **Raspberry Pi 3 Model B**. It boots straight into a fullscreen touch
app that copies files from one storage device to another and shows, on the
touch screen, what is on the source and on the destination drive. There is
no desktop, no login, no network.

Work in small, reviewable steps. **Before changing anything, write
`REVIEW.md`**: the goal, the decisions below, the architecture, the SD card
layout, screen mockups (text drawings of every screen), the risks and the
test plan. Commit it on its own. Then implement, commit in logical steps,
and push.

### 1. Hardware and platform

- Raspberry Pi 3 Model B (BCM2837, 1 GB RAM, 4× USB 2.0 sharing one bus).
- 32-bit ARM (`arm_64bit=0`, `zImage`), musl C library.
- Displays: HDMI monitors, the official 7" DSI touch display, Waveshare DSI
  and HDMI touch LCDs, 3.5" SPI LCDs (ILI9486 + ADS7846). Touch arrives as
  evdev (USB HID multitouch, Goodix, FT5x06, ADS7846).
- Build with **Buildroot 2024.02.10** using a `BR2_EXTERNAL` tree named
  `BSCOPY`, starting from Buildroot's `raspberrypi3_defconfig`.
- **Kernel: only the Raspberry Pi kernel `rpi-6.18.y`**, pinned to commit
  `c9052a63bb0e133439573d6eb78cfa98c36f19bf` (6.18.66):
  - `BR2_LINUX_KERNEL_CUSTOM_TARBALL_LOCATION="$(call github,raspberrypi,linux,<commit>)/linux-<commit>.tar.gz"`
  - device trees from `broadcom/` (`bcm2710-rpi-3-b`, `-3-b-plus`, `-cm3`)
  - C library against fixed 6.6 kernel headers (`BR2_KERNEL_HEADERS_6_6=y`)
  - no other kernel version, no board variants.

### 2. Repository layout

```
REVIEW.md  PROMPT.md  README.md  CHANGELOG.md  VERSION (1.0.0)
build.sh   Dockerfile (debian:bookworm-slim with Buildroot host packages)
br2-external/
  external.desc  external.mk  Config.in
  configs/bscopy.fragment               Buildroot options
  board/common/post-build.sh            chmod scripts, drop S?? init scripts, keep 2 fonts, os-release
  board/common/busybox.fragment         mdev, blkid, mount, flock, watchdog; no network daemons
  board/common/rootfs-overlay/etc/      fstab, mdev.conf, init.d/rcS, init.d/rcK
  board/common/rootfs-overlay/usr/bin/bscopy-launch
  board/common/rootfs-overlay/usr/lib/bscopy/  automount, storage, mount-data, disk.sh
  board/rpi3b/  board.conf buildroot.fragment linux.fragment config.txt cmdline.txt post-image.sh
  board/rpi3b/rootfs-overlay/etc/inittab
  package/bscopy/  Config.in bscopy.mk  (local source ../src/bscopy)
src/bscopy/   the C app
tests/host-test.sh  tests/qemu-smoke.sh
docs/mockup/index.html                 colour mockup of every screen
.github/workflows/build.yml
```

`build.sh` commands: `all` (default: configure, build, package), `configure`,
`image`, `package`, `source`, `menuconfig`, `linux-menuconfig`,
`busybox-menuconfig`, `clean`, `docker [cmd]`, `boards`. It downloads
Buildroot into `.cache/`, merges `raspberrypi3_defconfig` + `bscopy.fragment`
+ `board/rpi3b/buildroot.fragment`, checks that required options are set,
builds, checks required kernel options in the built kernel's `.config`, and
packages `output/rpi3b/deploy/BSCopy-<version>-RPi3B.img(.gz)`, SHA-256
sums, a source zip and a size report.

### 3. Operating system

**Packages:** BusyBox (init, mdev), FreeType, DejaVu fonts (only
`DejaVuSans.ttf` and `DejaVuSans-Bold.ttf` kept), e2fsprogs (e2fsck,
mke2fs), util-linux (blkid), the `bscopy` package, Raspberry Pi firmware
with DT overlays. **Not included:** sound, video codecs, Bluetooth, Wi-Fi,
Ethernet, DHCP, NTP, SSH, Python. Root has no password; the only shell is
the serial console.

**Kernel fragment** (applied on `bcm2709_defconfig`), everything below
built in (`=y`):
- squashfs (zstd, xz, lz4, zlib), devtmpfs + automount, tmpfs, inotify;
- MMC (bcm2835, sdhci-iproc), ext4, FAT/VFAT (utf8), exFAT, NTFS3, NLS
  utf8/cp437/iso8859-1, MSDOS + EFI partitions; HFS+ as a module;
- SCSI disk, USB storage, UAS, Realtek USB card readers;
- evdev, HID generic, USB HID, HID multitouch, touchscreen Goodix and
  EDT-FT5x06 (`ADS7846`, `RASPBERRYPI_FW`, `USB_COMPOSITE` as modules),
  I2C (bcm2835), I2C mux pinctrl, backlight;
- DRM + VC4 KMS with fbdev emulation, panels: Raspberry Pi 7" (TC358762
  bridge + ATTINY regulator), Waveshare DSI; tinydrm ILI9486, fbtft
  ILI9486/HX8357D as modules, SPI bcm2835/bcm2835aux;
- the sound core (`SND`, `SND_SOC`) **must stay on**: `DRM_VC4` depends on
  it; turn the audio drivers off (`SND_BCM2835`, `SND_USB`, I2S);
- watchdog (BCM2835), panic reboot after 10 s, cpufreq ondemand;
- `MODULE_COMPRESS_NONE=y` and `MODULE_COMPRESS=n` (BusyBox modprobe cannot
  read compressed modules);
- off: media/V4L2, IPv6, netfilter, Wi-Fi, Bluetooth, NFC, CAN, network
  devices, USB serial/gadget/printer/ACM, MD/DM, loop, nbd, zram, btrfs,
  xfs, f2fs, fuse, overlayfs, network file systems, debug info, ftrace,
  kprobes, sysrq, security modules, audit.

**config.txt:** `arm_64bit=0`, `kernel=zImage`, fast quiet boot,
`gpu_mem=32`, `dtoverlay=vc4-kms-v3d,cma-64`, `display_auto_detect=1`,
`dtparam=audio=off`, `dtoverlay=disable-wifi`, `dtoverlay=disable-bt`,
`enable_uart=1`; then a commented section explaining, per touch screen
model, which `dtoverlay=` line to uncomment.

**cmdline.txt:** `root=/dev/mmcblk0p2 rootfstype=squashfs ro rootwait
console=serial0,115200 console=tty3 quiet loglevel=3 logo.nologo
vt.global_cursor_default=0 consoleblank=0 fsck.mode=skip`.

**SD card** (genimage in `post-image.sh`, MBR, 4 MiB aligned):

| Part | Type | Label | Size | Content |
|---|---|---|---|---|
| p1 | FAT32 (0x0C, bootable) | BSCBOOT | 48 MiB | firmware, config.txt, cmdline.txt, zImage, DTBs, all overlays |
| p2 | squashfs | – | rootfs rounded up to 4 MiB + 4 MiB | read-only root |
| p3 | ext4 | BSCDATA | 16 MiB | `/data/bscopy/settings.conf` |

**Boot:** `inittab` runs `rcS`, then respawns `/usr/bin/bscopy-launch`
(sets `BSCOPY_APPLIANCE=1 BSCOPY_DATA=/data/bscopy`, logs to
`/tmp/log/bscopy.log` with rotation at 512 KiB), and a getty on `ttyAMA0`.
`rcS`: mount fstab (proc, sys, devpts, tmpfs on /tmp /run /media /dev/shm),
start `mdev -d` and coldplug with `mdev -s`, load modules by modalias,
mount `/data` (`mount-data`: e2fsck, re-create if broken, tmpfs as last
resort), start the hardware watchdog, run `automount` for drives already
present, log `bscopy: rcS complete` to `/dev/kmsg`. `rcK`: SIGTERM the
app and wait up to 5 s, sync, unmount everything under `/media` and `/data`.

**Drives:**
- `mdev.conf` runs `/usr/lib/bscopy/automount` for `sd[a-z]` and
  `sd[a-z][0-9]*`; the boot card (`mmcblk0*`) is never offered.
- `automount` (serialized with `flock`): skip whole disks that have
  partitions, read the type and label with `blkid`, mount **read-only**
  at `/media/<LABEL>` (sanitized, unique), FAT with `utf8,shortname=mixed,flush`,
  exFAT/NTFS with `iocharset=utf8`, all `noatime,nosuid,nodev,noexec`;
  on remove: unmount (lazy if busy) and remove the folder.
- `storage` helper, called by the app with `rw|ro|eject <dir>` or
  `poweroff|reboot`, prints one line for the screen on failure:
  - `rw`: `mount -o remount,rw`; if it fails, explain: NTFS not safely
    removed in Windows (ntfs3 refuses dirty volumes), HFS+ is read-only,
    or the drive is write-protected/damaged;
  - `ro`: sync, remount read-only (retry while busy);
  - `eject`: sync, unmount, remove the folder, then power the disk down
    with `/sys/block/sdX/device/delete` if none of its partitions is
    mounted;
  - `poweroff`/`reboot`: sync, signal init (`USR2` / `TERM`).

### 4. The app (`src/bscopy`, C11, no toolkit)

**Graphics and input** – write small self-contained modules:
- `gfx.c`: DRM/KMS with raw ioctls (no libdrm): pick a connected connector,
  its preferred mode up to 1920×1080, one dumb buffer; draw into a shadow
  buffer in RAM and copy changed rectangles to the scanout buffer; fall back
  to fbdev (prefer a panel framebuffer like `fb_ili9486`, 16 or 32 bpp);
  an off-screen memory surface for tests; a software mouse cursor;
  primitives: rect, rounded rect, circle, triangle, alpha mask, clipping;
  save as PPM.
- `font.c`: FreeType with a glyph cache per size, regular and bold DejaVu,
  UTF-8, width measuring, ellipsis when text is too long.
- `input.c`: every `/dev/input/event*` with inotify hotplug; keyboards,
  mice, single and multitouch screens normalized to 0..65535; touch taps
  delivered as a left button; optional exclusive grab.
- `util.c`: logging, allocation helpers, natural sort, path helpers,
  atomic file writes, `mkdir -p`.

**Program structure:** `storage.c` (drive list from `/proc/self/mounts`
entries under `/media/`, poll `POLLPRI` for changes, `statvfs` space,
running the helper), `browse.c` (folder listing: folders first, natural
order, item counts capped at 1000, hidden: dot files, `System Volume
Information`, `$RECYCLE.BIN`, `lost+found`, `.bscopy-*` partial files),
`copy.c` (engine), `ui.c` (drawing + hit areas), `main.c` (state, events).
One `poll()` loop: signalfd (SIGTERM/INT/HUP), mounts fd, copy eventfd,
input fds; redraw only when something changed.

**Screens** (design for 800×480 landscape, scale with the screen, a bit
less than linearly so 1080p is not oversized; touch targets ≥ 48 px; dark
theme `#0F1115`, panels `#181C23`, accent `#3DDC97`, danger `#E5534B`,
warning `#E8B04B`; use only glyphs DejaVu Sans has):
1. **Home**: top bar (logo, title, *Swap*, settings gear). Two panes, FROM
   (left) and TO (right), each with a drive chip (label ▾, file system and
   free space), a path row with ‹ (up), and a scrollable list (row: folder
   or file icon, name, item count or size). The left list has a check box
   per row; tapping a folder opens it, tapping a file toggles it. The right
   list only navigates folders (files dimmed). Bottom bar: "2 folders,
   3 files (8.25 MB) selected", *Select all*, *Clear*, **Copy here ▶**
   (disabled without selection, without a destination, or when both panes
   show the same folder). Drag to scroll, mouse wheel works too.
2. **Choose drive** (tap a chip): every drive with label, file system,
   used of total, a usage bar, and an Eject button.
3. **Confirm**: counts in the background ("Counting files… N"), then
   "Copy N items (size, files)?", From/To, free space after copying;
   blocking errors in red (not enough space, folder into itself, same
   folder); warnings in yellow (files ≥ 4 GiB on a FAT32 destination are
   skipped, unreadable items); conflict choice *Keep both* / *Replace* /
   *Skip*; *Verify copies* check box; *Cancel*, **Start copy ▶**.
4. **Copying**: big percentage, bar, bytes of total, files of total,
   speed, time left, current file (or "Verifying:"), route, problems so
   far, *Cancel* → "Stop copying? Files copied so far are kept."
5. **Done**: ✔ finished / finished with N errors / cancelled / ✖ stopped
   (with the reason), counts, duration, *Details* (scrollable error list),
   *Eject <destination>*, *OK*.
6. **No drive**: USB drawing, "Plug in the drive to copy FROM and the drive
   to copy TO (or one drive for both)". With one drive the right pane
   explains how to copy within it.
7. **Settings**: default conflict choice, verify on/off, show hidden files,
   touch orientation (8 choices: normal, 90/180/270, mirrored, swapped) with
   a tap counter, screen/kernel/touch info, *Power off* and *Restart* with
   a confirmation; both eject every drive first.
8. **Message** dialog for errors (e.g. drive cannot be made writable).

New drives fill empty panes automatically (FROM first, then TO); a removed
drive clears its pane. Settings are saved atomically to
`/data/bscopy/settings.conf` (`conflict`, `verify`, `show_hidden`,
`touch_orient`). On SIGTERM a running copy is cancelled cleanly.

**Copy engine** (worker thread, progress via eventfd at most every 100 ms,
status behind a mutex):
- Count first (walk the selection, natural order): files, folders, bytes,
  files too big for FAT32 (> 0xFFFFFFFF bytes), unreadable items; detect
  "folder into itself" and "same folder" with `realpath`.
- Before copying, the app runs `storage rw` on the destination; afterwards
  `storage ro`.
- Each file: read 1 MiB blocks → write to `.bscopy-N.part` in the target
  folder → `fsync` → copy access/modification times (`futimens`) →
  `rename` to the final name. Remove the temporary file on any failure or
  cancel.
- Conflicts: *Keep both* renames to `name (2).ext` (folders `name (2)`),
  for a top-level selected entry and for single files; *Replace* overwrites
  files and merges folders; *Skip* keeps existing files.
- *Verify*: hash (64-bit FNV-1a) while copying, drop the page cache of the
  new file (`posix_fadvise DONTNEED`), read it back and compare; delete it
  and report on mismatch.
- Errors that affect everything stop the copy with a reason: destination
  full, read-only, I/O error, drive removed (source or destination).
  Errors of single files are listed and the copy continues: name not
  allowed on the destination (FAT), name too long, file too large,
  unreadable source file. Keep at most 500 error lines.
- Speed: exponentially smoothed over 0.5 s samples.

**Command line** for testing on a PC: `--media DIR` (repeatable: folders
act as drives, always writable), `--data DIR`, `--render-test PREFIX
--size WxH` (draws every screen with sample state to PPM and exits),
`--copy-test SRC DST [--conflict keep-both|replace|skip] [--verify]
[--fat32]` (copies everything in SRC into DST synchronously and prints
`counted:` and `copied: N, skipped: N, errors: N, …` lines; exit 0 ok,
1 file errors, 3 blocked, 4 stopped), `--version`.

### 5. Tests and CI

- `tests/host-test.sh`: build natively; generate a tree with nested
  folders, an empty folder, empty file, Unicode and space names, a hidden
  file, a 50 MB file and a file with a set modification time; check a fresh
  copy with `diff -r` and the kept time and no leftover `.bscopy-*`; Skip
  (copied 0), Keep both (`notes (2).txt`, `Photos (2)`), Replace + Verify,
  folder-into-itself blocked (exit 3), FAT32 limit with a sparse 5 GB file
  (exit 1, small file copied); render every screen at 800×480, 1024×600
  and 1920×1080 with two sample drives and convert to PNG (`pnmtopng`).
- `tests/qemu-smoke.sh`: boot the image in `qemu-system-arm -M raspi2b`
  with the built zImage and DTB; pass when the serial log shows the
  squashfs root mounted, `bscopy: rcS complete` and `bscopy: app starting`.
- GitHub Actions: on every push/PR the host tests (upload the screenshots
  as `ui-screenshots`); on `v*` tags or manual runs build the image in
  Docker with download/ccache caches, size report, QEMU test
  (non-blocking), upload, and on tags a GitHub release (tag must equal
  `VERSION`).

### 6. Acceptance

- `./build.sh docker` produces a bootable `BSCopy-1.0.0-RPi3B.img` with
  Linux 6.18 that boots into the app in a few seconds.
- Two USB drives (FAT32, exFAT, NTFS, ext4 in any combination) appear in
  the two panes; files and folders copy correctly with their times; the
  destination is read-only again afterwards; eject powers the drive down.
- Pulling a drive while browsing never damages it; pulling the destination
  during a copy leaves no half file under a real name.
- Host tests and screenshots pass in CI. No warnings that indicate bugs.
- Commits are small and described; no AI tool is listed as author or
  co-author.
