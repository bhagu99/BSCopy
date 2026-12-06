# Changelog

## 1.0.3

- USB drives were not mounted in 1.0.2: the background mount step
  inherited the hotplug event's settings and restarted itself instead of
  mounting the drive. Pen drives and every partition of a hard disk are
  mounted again.
- `build.cmd`: runs `build.ps1` without changing the PowerShell execution
  policy.
- `build.ps1 setup` puts the WSL build system on the project's drive when
  the system drive is short of space (`-Location` to choose a folder).

## 1.0.2

- HDMI touch screens that do not report their size (e.g. Waveshare 7"
  HDMI LCD (C), 1024x600): the picture was 1024x768 and the bottom bar with
  *Copy here* (and *Power off* in Settings) was below the panel, and touches
  landed too low. The app now draws only the panel's area: recognised from
  the touch controller, chosen in Settings → **Screen size**, or set with
  `bscopy.screen=WxH` in `cmdline.txt`. The display driver is also given a
  few seconds at boot, and HDMI screens without hot-plug detection are used
  directly.
- Hard disks with several partitions: every partition is mounted, side by
  side and in the background. A disk that is still spinning up, or that
  cannot be read for a moment after plugging in, is retried for up to
  three minutes instead of being skipped.
- The drive list groups partitions under their disk (model, size, number
  of partitions) and shows partitions that are still opening or cannot be
  used, with the reason. The drive bar shows the partition number.
- With files ticked but no TO drive, the bottom bar offers **Choose TO
  drive** instead of a greyed-out *Copy here*.
- Ejecting one partition of a disk says when another partition of the same
  disk is still open.
- Opening a folder on a slow hard disk no longer stalls the screen while
  the item counts of its subfolders are read.
- USB Attached SCSI (UAS) is off: on the Pi 3 it is no faster, and several
  USB hard-disk adapters stall with it.
- `build.ps1`: build the image and run the app tests and the QEMU boot
  test on Windows, through WSL2.
- Releases are published only after the app tests (Linux and Windows), the
  image build and the QEMU boot test have all passed.

## 1.0.1

- Fix the image build: the build and boot scripts are now marked
  executable (1.0.0 was never released because its build stopped there).

## 1.0.0 – first version

- BSCopy OS for the Raspberry Pi 3 Model B with the Raspberry Pi kernel
  6.18 (32-bit), built with Buildroot 2024.02.
- Boots straight into the copy app: two panes, FROM and TO, with the
  contents of both drives; tick files and folders, open the target folder,
  tap **Copy here**.
- FAT32, exFAT, NTFS and ext4 drives and USB card readers; drives are
  mounted read-only and only the destination is writable while copying.
- Safe copying: temporary file, flush, rename; file times kept; *Keep
  both*, *Replace* or *Skip* for existing files; optional verification;
  checks for free space, FAT32's 4 GB limit and copying a folder into
  itself.
- Progress with speed and time left, cancel, error list, eject, power off.
- Touch screens: HDMI touch monitors, the official 7" display, Waveshare
  DSI/HDMI LCDs, 3.5" SPI LCDs; eight touch orientations.
