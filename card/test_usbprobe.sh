#!/bin/sh
# Host self-test for usbprobe.sh. Builds a fake unit + card and mock usb/
# sloginfo/pidin tools, runs the probe with a tiny snapshot count, and checks
# it finishes and that the SUMMARY verdict tracks whether the Apple ids appear.
# Runs anywhere with a POSIX shell; no QNX needed. Usage: sh card/test_usbprobe.sh
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

BIN="$WORK/bin"
mkdir -p "$BIN"
# pidin/sloginfo: harmless stubs. usb: canned descriptor dump, switchable by
# the APPLE env var so we can exercise both verdict branches.
printf '#!/bin/sh\necho "(pidin stub)"\n' > "$BIN/pidin"
printf '#!/bin/sh\necho "(sloginfo stub)"\n' > "$BIN/sloginfo"
cat > "$BIN/usb" <<'USB'
#!/bin/sh
if [ "${APPLE:-1}" = 1 ]; then
  echo "Device Address : 2"
  echo "  Vendor        : 0x05ac"
  echo "  Product       : 0x12a8"
  echo "  Configuration : 0"
  echo "  Interface 0   : Class 0xff SubClass 0xfe Protocol 0x02"
else
  echo "Device Address : 2"
  echo "  Vendor        : 0x0781"
  echo "  Product       : 0x5583"
fi
USB
chmod +x "$BIN/pidin" "$BIN/sloginfo" "$BIN/usb"

run_probe() {  # $1=apple(1/0) -> echoes the mmi-usb output dir
    unit="$WORK/unit-$1"
    card="$unit/mnt/sdcard10t12"
    mkdir -p "$unit/etc" "$unit/dev" "$card"
    : > "$unit/etc/pci-3g_9411.cfg"
    : > "$unit/dev/io-usb"
    : > "$unit/dev/usb0"
    APPLE="$1" PATH="$BIN:$PATH" UNIT_ROOT="$unit" POLLS=2 INTERVAL=0 \
        sh "$HERE/usbprobe.sh" "$card"
    echo "$card/mmi-usb"
}

fail() { echo "FAIL: $1" >&2; exit 1; }

# With an Apple device present.
OUT=$(run_probe 1)
[ -f "$OUT/DONE.txt" ] || fail "probe did not finish (no DONE.txt)"
grep -q 'poll 1/2' "$OUT/usb.txt" || fail "first snapshot missing"
grep -q 'poll 2/2' "$OUT/usb.txt" || fail "second snapshot missing"
grep -q '^apple_device=yes' "$OUT/SUMMARY.txt" || fail "Apple device not flagged"
grep -q '^iphone_product=yes' "$OUT/SUMMARY.txt" || fail "iPhone product not flagged"

# With no Apple device present.
OUT=$(run_probe 0)
grep -q '^apple_device=no' "$OUT/SUMMARY.txt" || fail "false positive on non-Apple device"

# Re-running over an existing probe must not clobber it.
card0="$WORK/unit-0/mnt/sdcard10t12"
APPLE=0 PATH="$BIN:$PATH" UNIT_ROOT="$WORK/unit-0" POLLS=2 INTERVAL=0 \
    sh "$HERE/usbprobe.sh" "$card0"
grep -q '^apple_device=no' "$card0/mmi-usb/SUMMARY.txt" || fail "existing probe was clobbered"

echo "usbprobe self-test OK"
