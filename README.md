# BSCopy – a file-copy appliance for the Raspberry Pi 3

BSCopy is a tiny operating system that turns a **Raspberry Pi 3 Model B**
with a touch screen into a stand-alone file copier. Plug in two USB drives,
see what is on each of them, tick what you want and tap **Copy here**. No
PC, no desktop, no login, no network.

```
Raspberry Pi firmware ─► Linux 6.18 (32-bit) ─► BusyBox init ─► bscopy (C, DRM/KMS, touch)
```

![Home screen, drawn by the app](docs/screenshots/1-home.png)

The screens are shown in [`docs/mockup/index.html`](docs/mockup/index.html)
(open it in a browser) and in [REVIEW.md](REVIEW.md#5-screen-mockups).
Screenshots drawn by the app itself are produced on every build (GitHub
Actions → *ui-screenshots*).

## 1. What you need

- Raspberry Pi 3 Model B and a **2.5 A** power supply
- a microSD card (any size from 256 MB)
- a touch screen: HDMI touch monitor, the official 7" Raspberry Pi display,
  a Waveshare DSI/HDMI LCD or a 3.5" SPI LCD (a mouse works too)
- the drives: USB sticks, USB hard disks, USB card readers with FAT32,
  exFAT, NTFS or ext4. Two bus-powered hard disks need a **powered USB hub**.

## 2. Install

1. Download `BSCopy-<version>-RPi3B.img.gz` from the latest release.
2. Check it: `sha256sum -c BSCopy-<version>-RPi3B.img.gz.sha256`
3. Write it to the microSD card with Raspberry Pi Imager ("Use custom"),
   balenaEtcher, or `gunzip -c BSCopy-*.img.gz | sudo dd of=/dev/sdX bs=4M conv=fsync`.
4. **Touch screen other than HDMI or the official 7" display?** Open
   `config.txt` on the card's `BSCBOOT` partition on any PC and remove the
   `#` in front of the line for your screen.
5. Put the card in the Pi and power it on. BSCopy starts in a few seconds.

## 3. Use

1. Plug in the drive to copy **from**: it opens on the left.
2. Plug in the drive to copy **to**: it opens on the right. (With one drive,
   tap the chip on the right and choose the same drive to copy between its
   folders. A disk with several partitions shows each of them in the list,
   under the disk's name.)
3. On the left, open folders and tick files or folders. On the right, open
   the folder to copy into.
4. Tap **Copy here ▶**. Check the summary (size, free space afterwards),
   choose what happens when a file already exists (*Keep both*, *Replace*,
   *Skip*) and tap **Start copy**.
5. When it says **Copy finished**, tap **Eject** and unplug the drive.

Other things to know:

- **⇄ Swap** exchanges the two sides.
- Drives are always mounted read-only; only the destination becomes
  writable during a copy. Unplugging a drive you are only looking at is
  always safe.
- Files are written to a temporary name and renamed when complete, so an
  interrupted copy never leaves a half file under the real name.
- File modification times are kept. Unix permissions are not copied.
- FAT32 cannot store files of 4 GB or more: such files are skipped and
  listed.
- An NTFS drive that Windows did not close properly ("Safely remove" not
  used, or Windows Fast Startup) can only be read. Eject it in Windows
  first if you want to copy onto it.
- **Settings (⚙)**: default for existing files, verify copies (reads each
  copy back, about twice as slow), hidden files, touch orientation, **Power
  off** and **Restart** (both eject all drives first).
- Speed: the Pi 3 has USB 2.0 shared by all ports; expect about
  15–30 MB/s.

## 4. Troubleshooting

| Problem | What to do |
|---|---|
| Black screen | HDMI: add `video=HDMI-A-1:1024x600@60` (your screen's size) to `cmdline.txt`. DSI/SPI: check the `dtoverlay=` line in `config.txt`. |
| Touches land in the wrong place | Settings → Touch orientation. |
| HDMI touch screen does not react | Connect its "Touch" USB cable to the Pi. |
| A drive does not appear | It may need more power (powered hub), or have no supported file system. Tap the drive chip: the list shows partitions that are still opening or cannot be used. |
| A hard disk takes long to appear | It is starting up (up to a minute); the screen says "Starting the drive…". Each partition appears as soon as it is ready. |
| Bottom of the screen cut off (no *Copy here* bar, no *Power off*) | The screen did not report its size, so the picture is larger than the panel (e.g. 1024x768 on a 1024x600 panel). Settings → **Screen size** → your panel's size. Or add `bscopy.screen=1024x600` to `cmdline.txt`. The Waveshare 7" HDMI LCD (C) is recognised automatically by its touch controller. On a TV that enlarges the picture, turn on "Just scan"/"1:1" in its menu. |
| "Cannot write to this drive" | See the message: NTFS not safely removed, write-protect switch, or a damaged drive. |
| Logs | Serial console (GPIO14/15, 115200 8N1), login `root`: `/tmp/log/bscopy.log`, `dmesg`. |

## 5. Build

Builds run on Linux (or in Docker) and take 45–120 minutes the first time.

```
./build.sh docker          # in the Docker build image (recommended)
./build.sh                 # directly, with Buildroot's host packages installed
```

Result: `output/rpi3b/deploy/BSCopy-<version>-RPi3B.img(.gz)`, checksums,
the merged `bscopy_defconfig`, the kernel `linux.config` and a size report.
Other commands: `./build.sh --help`.

On Windows 10/11, `build.ps1` runs the same build and tests in WSL2
(Ubuntu 24.04, in its own WSL distro called `BSCopy-Build`):

```
.\build.ps1 setup     # one time: installs Ubuntu 24.04 in WSL and the build packages
.\build.ps1 test      # app tests: copy tests and screenshots -> output\host-test
.\build.ps1 image     # SD card image                         -> output\rpi3b\deploy
.\build.ps1 qemu      # boots the image in QEMU (emulated Pi)
.\build.ps1 all       # test + image + qemu, the checks a release must pass
```

It builds from a copy of the folder on WSL's Linux file system, so
uncommitted changes are included. If Windows blocks the script ("running
scripts is disabled on this system"), use `build.cmd` instead: it bypasses
the execution policy for that run only (`.\build.cmd all`). Or allow local
scripts once with `Set-ExecutionPolicy -Scope CurrentUser RemoteSigned`.

WSL needs free space on C: (its disk and swap file live there). If C: has
less than 30 GB free, `setup` puts the distro on the project's drive
(`E:\WSL\BSCopy-Build` for a project on E:), or where `-Location <folder>`
says; an image build needs about 25 GB. "Catastrophic failure"
(`Wsl/Service/E_UNEXPECTED`) usually means C: is full: free some space, or
also move the swap file with `swapFile=E:\WSL\swap.vhdx` under `[wsl2]` in
`%USERPROFILE%\.wslconfig`.

Developing the app on a Linux PC:

```
make -C src/bscopy
src/bscopy/bscopy --media ~/stick1 --media ~/stick2       # folders act as drives
bash tests/host-test.sh                                    # copy tests + screenshots
```

CI (GitHub Actions): every push runs the host tests on Linux and
`build.ps1` on Windows, and uploads the screenshots. A `v*` tag (equal to
`VERSION`) also builds the image and boots it in QEMU; the release is
published only if all of these pass.

## 6. Project layout

| Path | What |
|---|---|
| `src/bscopy/` | the app: `main.c` (state, input), `ui.c` (screens), `copy.c` (copy engine), `browse.c`, `storage.c`, `gfx.c` (DRM/KMS), `font.c`, `input.c`, `util.c` |
| `br2-external/` | Buildroot external tree: configuration, kernel fragment, boot files, init scripts, automount, drive helper |
| `tests/` | host tests and the QEMU boot test |
| `docs/mockup/` | screen mockups |
| `REVIEW.md` | design review: decisions, architecture, mockups, risks |
| `PROMPT.md` | the full specification as a prompt for an AI coding agent |
