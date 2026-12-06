#!/usr/bin/env bash
# Host (x86 Linux) tests for the BSCopy app. They run the real app code on a
# PC instead of the Raspberry Pi:
#
#  1. builds src/bscopy natively
#  2. --copy-test: copies a generated tree (nested folders, empty files,
#     Unicode and space names, hidden files, a 50 MB file) and compares it
#     with diff -r; checks Skip, Keep both, Replace, Verify and the FAT32
#     4 GB limit
#  3. --render-test: draws every screen at 800x480, 1024x600 and 1920x1080
#     and converts the screenshots to PNG
#
# Needs: build-essential pkg-config libfreetype-dev fonts-dejavu-core netpbm
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${1:-$ROOT/output/host-test}"
rm -rf "$OUT"
mkdir -p "$OUT/screens"

echo "==> building"
make -C "$ROOT/src/bscopy" clean >/dev/null
make -C "$ROOT/src/bscopy" -j"$(nproc)" VERSION=host-test
APP="$ROOT/src/bscopy/bscopy"
fail() { echo "FAIL: $*" >&2; exit 1; }

echo "==> generating test data"
SRC="$OUT/src"
mkdir -p "$SRC/Photos/2024/January" "$SRC/Photos/2024/February" "$SRC/Empty folder" "$SRC/Docs/deep/deeper/deepest"
for i in $(seq 1 40); do head -c $((i * 1371)) /dev/urandom > "$SRC/Photos/2024/January/IMG_$(printf %04d "$i").jpg"; done
for i in $(seq 1 10); do head -c $((i * 977)) /dev/urandom > "$SRC/Photos/2024/February/IMG_1$(printf %03d "$i").jpg"; done
head -c 52428800 /dev/urandom > "$SRC/Docs/big video.mp4"
: > "$SRC/Docs/empty.txt"
echo "deep" > "$SRC/Docs/deep/deeper/deepest/file.txt"
echo "unicode" > "$SRC/Docs/Résumé – 日本語.txt"
echo "hidden" > "$SRC/Docs/.hidden"
echo "top" > "$SRC/notes.txt"
touch -d '2020-05-17 10:30:00' "$SRC/notes.txt"

echo "==> copy test: fresh copy"
DST="$OUT/dst"
mkdir -p "$DST"
"$APP" --copy-test "$SRC" "$DST" | tee "$OUT/copy-1.txt"
diff -r "$SRC" "$DST" || fail "copy differs from the source"
[ "$(stat -c %Y "$DST/notes.txt")" = "$(stat -c %Y "$SRC/notes.txt")" ] || fail "modification time not kept"
ls -A "$DST/Docs" | grep -q '^\.bscopy-' && fail "temporary file left behind"
grep -q "errors: 0" "$OUT/copy-1.txt" || fail "errors in fresh copy"

echo "==> copy test: Skip (everything already there)"
"$APP" --copy-test "$SRC" "$DST" --conflict skip | tee "$OUT/copy-2.txt"
grep -q "copied: 0, skipped: 56" "$OUT/copy-2.txt" || fail "skip did not skip every file"

echo "==> copy test: Keep both"
"$APP" --copy-test "$SRC" "$DST" --conflict keep-both | tee "$OUT/copy-3.txt"
[ -f "$DST/notes (2).txt" ] || fail "keep both: notes (2).txt missing"
[ -d "$DST/Photos (2)/2024/January" ] || fail "keep both: Photos (2) missing"
diff -r "$SRC/Photos" "$DST/Photos (2)" || fail "keep both: folder copy differs"

echo "==> copy test: Replace + Verify"
echo "changed" > "$DST/notes.txt"
"$APP" --copy-test "$SRC" "$DST" --conflict replace --verify | tee "$OUT/copy-4.txt"
cmp "$SRC/notes.txt" "$DST/notes.txt" || fail "replace did not overwrite"
grep -q "errors: 0" "$OUT/copy-4.txt" || fail "errors in verified copy"

echo "==> copy test: folder into itself is refused"
rc=0
"$APP" --copy-test "$SRC" "$SRC/Photos/2024" > "$OUT/copy-5.txt" || rc=$?
cat "$OUT/copy-5.txt"
[ $rc -eq 3 ] && grep -q "into itself" "$OUT/copy-5.txt" || fail "copy into itself was not blocked (rc $rc)"

echo "==> copy test: FAT32 4 GB limit"
BIG="$OUT/big"
mkdir -p "$BIG" "$OUT/dst-fat"
truncate -s 5G "$BIG/huge.iso"          # sparse: takes no space
echo "small" > "$BIG/small.txt"
rc=0
"$APP" --copy-test "$BIG" "$OUT/dst-fat" --fat32 > "$OUT/copy-6.txt" || rc=$?
cat "$OUT/copy-6.txt"
[ $rc -eq 1 ] || fail "expected one error for the 5 GB file (rc $rc)"
grep -q "larger than 4 GB" "$OUT/copy-6.txt" || fail "no 4 GB message"
[ -f "$OUT/dst-fat/small.txt" ] && [ ! -e "$OUT/dst-fat/huge.iso" ] || fail "FAT32 limit handling wrong"

echo "==> render test"
DEMO="$OUT/demo"
mkdir -p "$DEMO/CAMERA_SD/DCIM/100CANON" "$DEMO/CAMERA_SD/Photos/2024/January" "$DEMO/CAMERA_SD/Photos/2024/March" \
	"$DEMO/CAMERA_SD/Photos/Holiday" "$DEMO/USB_BACKUP/Backups/2023" "$DEMO/USB_BACKUP/Backups/Phone"
for i in $(seq 1 12); do head -c $((i * 250000)) /dev/zero > "$DEMO/CAMERA_SD/Photos/IMG_04$(printf %02d "$i").jpg"; done
head -c 8000000 /dev/zero > "$DEMO/CAMERA_SD/Photos/VID_0413.mp4"
echo notes > "$DEMO/USB_BACKUP/Backups/notes.txt"
for size in 800x480 1024x600 1920x1080; do
	"$APP" --data "$OUT/data" --media "$DEMO/CAMERA_SD" --media "$DEMO/USB_BACKUP" \
		--render-test "$OUT/screens/$size" --size "$size" 2> "$OUT/render-$size.log"
done
for f in "$OUT"/screens/*.ppm; do
	pnmtopng "$f" > "${f%.ppm}.png" 2>/dev/null && rm -f "$f"
done
ls -l "$OUT/screens"
[ "$(ls "$OUT"/screens/*.png | wc -l)" -ge 27 ] || fail "missing screenshots"
echo "==> host tests passed"
