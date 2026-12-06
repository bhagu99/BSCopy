#!/usr/bin/env bash
# EMULATED boot smoke test (not real hardware).
#
# QEMU's raspi machines do not emulate the VC4 display or
# the Pi 3's USB host, so this only proves that the kernel boots from the
# image, mounts the squashfs root, runs our init scripts and starts the app
# (which then runs without a display). Real-hardware testing is still required.
#
# usage: tests/qemu-smoke.sh IMAGE [IMAGES_DIR] [SERIAL_LOG]
#   IMAGE       BSCopy-<version>-RPi3B.img or .img.gz
#   IMAGES_DIR  Buildroot's images folder (zImage, bcm2710-rpi-3-b.dtb); when
#               empty, both are taken from the image's boot partition
#   SERIAL_LOG  where to keep the serial output (default: a temporary file)
#
# environment:
#   QEMU_TIMEOUT  seconds to wait for the app (default 140)
#   QEMU_APPEND   extra kernel command-line options
set -uo pipefail

IMG="$1"
IMAGES="${2:-}"
WORK="$(mktemp -d)"
LOG="${3:-$WORK/serial.log}"
WAIT="${QEMU_TIMEOUT:-140}"
trap 'rm -rf "$WORK"' EXIT

case "$IMG" in
	*.gz) gunzip -c "$IMG" > "$WORK/sd.img" ;;
	*) cp "$IMG" "$WORK/sd.img" ;;
esac

if [ -z "$IMAGES" ]; then
	# take the kernel and the device tree from the FAT boot partition
	IMAGES="$WORK/boot"
	export MTOOLS_SKIP_CHECK=1
	mkdir -p "$IMAGES"
	start=$(sfdisk -d "$WORK/sd.img" | awk -F'[=,]' '/start=/{gsub(/ /,"",$2); print $2; exit}')
	for f in zImage bcm2710-rpi-3-b.dtb; do
		mcopy -n -i "$WORK/sd.img@@$((start * 512))" "::$f" "$IMAGES/$f" ||
			{ echo "cannot read $f from the boot partition"; exit 1; }
	done
fi

qemu-img resize -f raw "$WORK/sd.img" 256M >/dev/null   # SD size must be a power of two

# Differences from a real Pi that QEMU needs:
# - console=ttyAMA1: without the Pi firmware the disable-bt overlay is not
#   applied, so the PL011 UART is the device tree's second serial port
#   (on the Pi the firmware makes it serial0 = ttyAMA0)
# - initcall_blacklist: QEMU resets the machine as soon as the BCM2835
#   watchdog is switched on instead of counting down, so the watchdog that
#   rcS starts would reset it about 30 s into boot
# - earlycon prints kernel messages before the console driver starts, so a
#   crash early in boot still shows up in the log
APPEND="root=/dev/mmcblk0p2 rootfstype=squashfs ro rootwait console=ttyAMA1,115200"
APPEND="$APPEND earlycon=pl011,mmio32,0x3f201000 initcall_blacklist=bcm2835_wdt_driver_init"
APPEND="$APPEND loglevel=7 ${QEMU_APPEND:-}"

echo "append: $APPEND"
t0=$(date +%s)
timeout $((WAIT + 10)) qemu-system-arm -M raspi2b -m 1G -smp 4 \
	-kernel "$IMAGES/zImage" -dtb "$IMAGES/bcm2710-rpi-3-b.dtb" \
	-drive if=sd,format=raw,file="$WORK/sd.img" \
	-append "$APPEND" \
	-serial file:"$LOG" -display none -no-reboot \
	-d guest_errors,unimp -D "$WORK/qemu-debug.log" \
	>"$WORK/qemu.out" 2>&1 &
QPID=$!

ok=0
for _ in $(seq 1 "$WAIT"); do
	sleep 1
	if grep -q "bscopy: app starting" "$LOG" 2>/dev/null; then
		sleep 5
		ok=1
		break
	fi
	kill -0 $QPID 2>/dev/null || break
done
if kill -0 $QPID 2>/dev/null; then
	kill $QPID 2>/dev/null
	wait $QPID 2>/dev/null
	echo "qemu: stopped by the test after $(( $(date +%s) - t0 )) s"
else
	wait $QPID
	rc=$?
	echo "qemu: exited by itself after $(( $(date +%s) - t0 )) s, status $rc"
fi

echo "----- qemu messages -----"
cat "$WORK/qemu.out"
echo "----- qemu debug log (tail) -----"
tail -n 20 "$WORK/qemu-debug.log" 2>/dev/null
echo "----- serial log (tail) -----"
tail -n 80 "$LOG" 2>/dev/null
echo "-----------------------------"
for marker in "VFS: Mounted root (squashfs" "bscopy: rcS complete" "bscopy: app starting"; do
	if grep -q "$marker" "$LOG" 2>/dev/null; then echo "PASS  $marker"; else echo "FAIL  $marker"; fi
done
if grep -q "app exited" "$LOG" 2>/dev/null; then
	echo "NOTE  app restarted at least once under emulation (expected without a display)"
fi
[ $ok -eq 1 ]
