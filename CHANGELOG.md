# Changelog

## Unreleased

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
