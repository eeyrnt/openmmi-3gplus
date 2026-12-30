#!/bin/ksh
# Read-only USB enumeration probe for the phone-first CarPlay handoff.
#
# Plug the iPhone into the AMI/USB port BEFORE the unit boots (phone-first), or
# re-plug it while this runs (swap window). This records, over a short series of
# timed snapshots, what io-usb sees: the host controllers, the attached device
# and its descriptors (Apple vendor id 0x05ac, iPhone product id 0x12a8, the
# interface classes), and the io-usb process and log. Repeated snapshots are so
# you can watch the phone enumerate and its active configuration settle out of
# the transient "configuration 0" the phone reports right after attach -- the
# exact window the native receiver acquires the USBMUX interface in.
#
# It answers the one fact that decides the whole approach: does the hardware
# path enumerate the phone at all, and does it present the vendor USBMUX
# interface (class 0xff / subclass 0xfe / protocol 0x02)? If yes, cable CarPlay
# is a software problem (enumerates; stock driver just ignores it); if nothing
# attaches, the AMI path is not wired for phone USB data.
#
# Read-only on the unit: never writes, mounts, stops or starts anything there.
# Every output goes under $OUT on the card. It reads no VIN, Wi-Fi, password or
# phone data. Started by run.sh when present on the card.
# Uses: cat date ls mkdir pidin sleep sloginfo uname usb (sloginfo/usb may be
# absent; their errors are captured, not fatal). UNIT_ROOT is empty on the car;
# the self-test points it at a fake unit. POLLS/INTERVAL override the snapshot
# count and spacing (default 8 snapshots, 2 s apart ~= 16 s); the self-test sets
# them small so it runs instantly.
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

# Bounded snapshot count and spacing. Clamp to sane integers so a corrupt
# environment can never spin forever on the car.
POLLS="${POLLS:-8}"
INTERVAL="${INTERVAL:-2}"
case "$POLLS" in ''|*[!0-9]*) POLLS=8 ;; esac
case "$INTERVAL" in ''|*[!0-9]*) INTERVAL=2 ;; esac
[ "$POLLS" -ge 1 ] && [ "$POLLS" -le 60 ] || POLLS=8

{
    date
    uname -a
    echo "== io-usb and the other programs running"
    pidin ar
    echo "== /dev/io-usb"
    ls -l "$R"/dev/io-usb*
    echo "== /dev/usb"
    ls -l "$R"/dev/usb*
    echo "== system log at start (io-usb prints attach/enumeration lines here)"
    sloginfo

    N=1
    while [ "$N" -le "$POLLS" ]; do
        echo "== poll $N/$POLLS: usb (host controllers and attached devices)"
        usb
        echo "== poll $N/$POLLS: usb -v (full descriptors; look for Apple's vendor"
        echo "                 id, the iPhone product id, and the vendor USBMUX"
        echo "                 interface -- see SUMMARY.txt for the exact values)"
        usb -v
        [ "$N" -lt "$POLLS" ] && sleep "$INTERVAL"
        N=$((N + 1))
    done

    echo "== system log at end"
    sloginfo
} > "$OUT/usb.txt" 2>&1

# Best-effort verdict. The Apple ids are unambiguous substrings and safe to
# flag; the USBMUX interface and the active configuration depend on this io-usb
# build's exact `usb -v` wording, so point the reader at the raw capture rather
# than guess a format. Never a substitute for reading usb.txt.
{
    echo "# usbprobe summary -- confirm against usb.txt"
    if grep -iq '05ac' "$OUT/usb.txt"; then
        echo "apple_device=yes (vendor 0x05ac seen)"
    else
        echo "apple_device=no (vendor 0x05ac not seen -- phone did not enumerate?)"
    fi
    if grep -iq '12a8' "$OUT/usb.txt"; then
        echo "iphone_product=yes (0x12a8 seen)"
    else
        echo "iphone_product=unconfirmed (0x12a8 not seen)"
    fi
    echo "usbmux_interface=inspect usb.txt by hand: look for an interface with"
    echo "    Class 0xff, SubClass 0xfe, Protocol 0x02 under the Apple device."
    echo "active_configuration=inspect usb.txt by hand: a configuration value of 0"
    echo "    right after attach is the transient to poll through; a non-zero value"
    echo "    carrying the USBMUX interface is what the receiver acquires."
    echo "snapshots=$POLLS"
} > "$OUT/SUMMARY.txt" 2>&1

# Written last: if this file is missing, the probe did not finish.
echo "usb probe done" > "$OUT/DONE.txt"
exit 0
