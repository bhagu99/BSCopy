#!/usr/bin/env bash
# Runs after all packages are installed into the target directory and before
# the root filesystem image is created.
# $1 = TARGET_DIR, $2 = board (BR2_ROOTFS_POST_SCRIPT_ARGS)
set -euo pipefail

TARGET="$1"
BOARD="${2:-rpi3b}"
VERSION="$(cat "${BR2_EXTERNAL_BSCOPY_PATH}/../VERSION" 2>/dev/null || echo dev)"

# Scripts written on Windows may lose their executable bit: set it explicitly.
chmod 0755 "$TARGET/etc/init.d/rcS" "$TARGET/etc/init.d/rcK" \
	"$TARGET/usr/bin/bscopy-launch" \
	"$TARGET"/usr/lib/bscopy/*
chmod 0644 "$TARGET/usr/lib/bscopy/disk.sh"

# Our rcS replaces Buildroot's S?? scripts (syslogd, klogd, mdev, ...).
rm -f "$TARGET"/etc/init.d/S[0-9][0-9]*

# Mount points that must exist on the read-only root.
mkdir -p "$TARGET/data" "$TARGET/media"

# Keep only the two fonts the UI uses.
if [ -d "$TARGET/usr/share/fonts" ]; then
	find "$TARGET/usr/share/fonts" -type f \
		! -name DejaVuSans.ttf ! -name DejaVuSans-Bold.ttf -delete
	find "$TARGET/usr/share/fonts" -type d -empty -delete
fi
rm -rf "$TARGET/etc/fonts" "$TARGET/usr/share/fontconfig"

# Remove leftovers nobody on an appliance needs.
rm -rf "$TARGET/usr/share/man" "$TARGET/usr/share/doc" "$TARGET/usr/share/info" \
	"$TARGET/usr/share/locale" "$TARGET/usr/share/bash-completion" \
	"$TARGET/usr/include" "$TARGET/usr/lib/pkgconfig" "$TARGET/usr/share/pkgconfig" \
	"$TARGET/usr/lib/cmake"
find "$TARGET" \( -name '*.a' -o -name '*.la' \) -type f -delete

# Release information.
BOARD_NAME="Raspberry Pi 3 Model B"
echo "$BOARD" > "$TARGET/etc/bscopy-board"
cat > "$TARGET/etc/os-release" <<EOT
NAME="BSCopy"
ID=bscopy
VERSION_ID="$VERSION"
PRETTY_NAME="BSCopy $VERSION ($BOARD_NAME)"
HOME_URL="https://github.com/bhagu99/BSCopy"
EOT
echo "BSCopy $VERSION ($BOARD_NAME)" > "$TARGET/etc/bscopy-release"
