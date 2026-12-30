#!/bin/ksh
# Flash data-partition copy: copies the MMI's small flash DATA filesystems to
# THIS card as browsable files. Started by run.sh AFTER the raw flash backup.
#
# Read-only on the unit: never writes, mounts, stops or starts anything there.
# It copies ONLY the mounted flash config/data partitions (efs-system,
# efs-persist, efs-extended, hmisql, phonedb) -- all regular files, tens of MB.
# It NEVER touches the live OS root, /dev, /proc, the hard disk (maps/media),
# or the card itself. `cp -R` of the live root blocks forever the first time it
# meets a device node or FIFO (that is exactly what hung an earlier version),
# so the root is excluded on purpose; the OS-image bytes live in the raw flash
# backup (backup.sh, /dev/fs0) and are unpacked off-car instead.
#
# The result HOLDS PRIVATE DATA (VIN, keys, Wi-Fi, phone). Never share it.
# Uses only: cat cp date df ls mkdir mount uname (all seen on a 3G+).
# UNIT_ROOT is empty on the car; the self-test points it at a fake unit.
R="${UNIT_ROOT:-}"
CARD="$1"
case "$CARD" in
    *..*) exit 1 ;;
    "$R"/mnt/sdcard*|"$R"/fs/sd*) ;;
    *) exit 1 ;;
esac
OUT="$CARD/mmi-fs"

# Never run beside a firmware update, and never overwrite an earlier copy.
[ -e "$CARD/metainfo2.txt" ] && exit 1
[ -e "$CARD/SwdlAutoRun.txt" ] && exit 1
[ -e "$OUT" ] && exit 0
# These partition paths are only known for the 3G+ (9411).
[ -e "$R/etc/pci-3g_9411.cfg" ] || exit 1
mkdir "$OUT" || exit 1
exec > "$OUT/log.txt" 2>&1

{
    echo "train: $(cat "$R/dev/shmem/sw_trainname.txt")"
    date
    uname -a
    echo "== mounts"; mount
    echo "== space"; df -k
} > "$OUT/info.txt" 2>&1

GRABBED=0 SKIPPED=0 FAILED=0

# grab MOUNT NAME: copy the mounted flash partition $R/mnt/MOUNT to $OUT/NAME.
# Only partitions that hold regular files -- never the live root or /dev.
grab() {
    src="$R/mnt/$1"; name="$2"
    if [ -d "$src" ]; then
        if cp -R "$src" "$OUT/$name"; then
            echo "grabbed $1 -> $name"
            GRABBED=$((GRABBED + 1))
        else
            echo "FAILED $1"
            FAILED=$((FAILED + 1))
        fi
    else
        echo "absent $1"
        SKIPPED=$((SKIPPED + 1))
    fi
}

# The flash data/config filesystems, by their mount names (from info.txt of a
# real run). efs-* are on /dev/fs0; hmisql and phonedb are separate flash chips.
grab efs-system   efs-system
grab efs-persist  efs-persist
grab efs-extended efs-extended
grab hmisql       hmisql
grab phonedb      phonedb

# Written last: if this file is missing, the copy did not finish.
echo "grabbed=$GRABBED skipped=$SKIPPED failed=$FAILED" > "$OUT/DONE.txt"
exit 0
