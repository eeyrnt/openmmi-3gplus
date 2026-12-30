#!/bin/ksh
# Read-only USB enumeration probe. With an iPhone plugged into the AMI/USB port
# BEFORE the unit booted, this records what io-usb saw: the host controllers,
# any attached device and its descriptors (Apple's vendor id 0x05ac, interface
# classes), and the io-usb process and log. It tells us whether the hardware
# path enumerates the phone at all -- the one fact that decides whether cable
# CarPlay is a software problem (enumerates, stock driver ignores it) or a dead
# adapter (nothing attaches).
#
# Read-only on the unit: never writes, mounts, stops or starts anything there.
# Every output goes under $OUT on the card. It reads no VIN, Wi-Fi, password or
# phone data. Started by run.sh when present on the card.
# Uses: cat date ls mkdir pidin sloginfo uname usb (sloginfo/usb may be absent;
# their errors are captured in the log, not fatal). UNIT_ROOT is empty on the
# car; the self-test points it at a fake unit.
R="${UNIT_ROOT:-}"
CARD="$1"
case "$CARD" in
    *..*) exit 1 ;;
    "$R"/mnt/sdcard*|"$R"/fs/sd*) ;;
    *) exit 1 ;;
esac
OUT="$CARD/mmi-usb"

# Never run beside a firmware update, and never overwrite an earlier probe.
[ -e "$CARD/metainfo2.txt" ] && exit 1
[ -e "$CARD/SwdlAutoRun.txt" ] && exit 1
[ -e "$OUT" ] && exit 0
# This partition path is only known for the 3G+ (9411).
[ -e "$R/etc/pci-3g_9411.cfg" ] || exit 1
mkdir "$OUT" || exit 1
exec > "$OUT/log.txt" 2>&1

{
    date
    uname -a
    echo "== io-usb and the other programs running"
    pidin ar
    echo "== /dev/io-usb"
    ls -l "$R"/dev/io-usb*
    echo "== /dev/usb"
    ls -l "$R"/dev/usb*
    echo "== usb: host controllers and attached devices"
    usb
    echo "== usb -v: full descriptors (look for Vendor 0x05ac = Apple)"
    usb -v
    echo "== system log (io-usb prints attach/enumeration lines here)"
    sloginfo
} > "$OUT/usb.txt" 2>&1

# Written last: if this file is missing, the probe did not finish.
echo "usb probe done" > "$OUT/DONE.txt"
exit 0
