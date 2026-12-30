#!/bin/ksh
# Full flash backup: reads the MMI's 128 MB flash chip to THIS card, twice.
#
# Read-only on the unit: it never writes, mounts, stops or starts anything there.
# The backup holds PRIVATE DATA (VIN, Wi-Fi keys, phone data). Never share it.
#
# Two reads because the unit keeps running: the parts that must not change are
# compared at the desk by tools/car_card.py verify.
#
# Started by run.sh after the file copy. Uses only: cat date ls mkdir uname.
# UNIT_ROOT is empty on the car; the self-test points it at a fake unit.
R="${UNIT_ROOT:-}"
CARD="$1"
case "$CARD" in
    *..*) exit 1 ;;
    "$R"/mnt/sdcard*|"$R"/fs/sd*) ;;
    *) exit 1 ;;
esac
OUT="$CARD/mmi-backup"

# Never run beside a firmware update, or overwrite an earlier backup.
[ -e "$CARD/metainfo2.txt" ] && exit 1
[ -e "$CARD/SwdlAutoRun.txt" ] && exit 1
[ -e "$OUT" ] && exit 0
# The flash layout is only known for the 3G+ (9411).
[ -e "$R/etc/pci-3g_9411.cfg" ] || exit 1
mkdir "$OUT" || exit 1
exec > "$OUT/log.txt" 2>&1

{
    echo "train: $(cat "$R/dev/shmem/sw_trainname.txt")"
    uname -a
    ls -l "$R"/dev/fs*
} > "$OUT/info.txt" 2>&1

FAILED=0
for n in 1 2; do
    echo "read $n started: $(date)"
    cat "$R/dev/fs0" > "$OUT/nor-$n.bin" || FAILED=$((FAILED + 1))
done

echo "finished: $(date)"

# Written last: if this file is missing, the backup did not finish.
echo "reads=2 failed=$FAILED" > "$OUT/DONE.txt"
