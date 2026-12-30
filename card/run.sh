#!/bin/ksh
# Copy-only: copies the named video files from the MMI to THIS card.
#
# It never writes, mounts, stops or starts anything on the unit. Every output
# goes under $OUT, which is on the card. It reads no VIN, Wi-Fi, password,
# phone or activation files.
#
# Uses only: cat cksum cp date df ksh ls mkdir mount pidin uname (all seen working
# on a 3G+, HN+R_EU_AU_K0942_4). mount is called without arguments: it only lists.
# UNIT_ROOT is empty on the car; the self-test points it at a fake unit.
R="${UNIT_ROOT:-}"
CARD="$1"
case "$CARD" in
    *..*) exit 1 ;;
    "$R"/mnt/sdcard*|"$R"/fs/sd*) ;;
    *) exit 1 ;;
esac
OUT="$CARD/mmi-copy"

# Never run beside a firmware update, and never overwrite an earlier copy.
[ -e "$CARD/metainfo2.txt" ] && exit 1
[ -e "$CARD/SwdlAutoRun.txt" ] && exit 1
[ -e "$OUT" ] && exit 0
mkdir "$OUT" || exit 1
exec > "$OUT/log.txt" 2>&1

COPIED=0 MISSING=0 FAILED=0

# copy NAME PATH...: copy the first PATH that exists, then compare checksums.
copy() {
    name="$1"; shift
    for src in "$@"; do
        [ -f "$R$src" ] || continue
        if cp "$R$src" "$OUT/$name"; then
            was=$(cksum < "$R$src")
            now=$(cksum < "$OUT/$name")
            if [ -n "$was" ] && [ "$was" = "$now" ]; then
                echo "$now $src $name" >> "$OUT/manifest.txt"
                COPIED=$((COPIED + 1))
                return
            fi
        fi
        echo "FAILED $src"
        FAILED=$((FAILED + 1))
        return
    done
    echo "MISSING $name"
    MISSING=$((MISSING + 1))
}

{
    echo "train: $(cat "$R/dev/shmem/sw_trainname.txt")"
    date
    uname -a
    cat "$R/etc/version/MainUnit-version.txt"
    echo "hardware sample: $(cat "$R/etc/hwSample")"
    ls -l "$R"/etc/pci-3g_*.cfg
    echo "== mounts"; mount
    echo "== space"; df -k
    echo "== memory"; pidin info
    echo "== programs"; pidin ar
    echo "== usb and phone setup"
    ls -l "$R"/dev/io-usb
    cat "$R/etc/ipod.cfg" "$R/etc/umass-enum.cfg"
    echo "crash files already on the unit:"
    ls -l "$R/HBpersistence/core"
} > "$OUT/info.txt" 2>&1

# Does this unit have its own Apple authentication chip? The iPod driver reports
# one in info.xml. Keep only that section: the rest can name the owner's iPod.
# In the background, so a driver that does not answer cannot stop the copy.
{
    echo "== drivers and buses"
    ls -l "$R"/lib/dll/*ipod* "$R"/lib/dll/*acp* "$R"/usr/lib/*ipod* "$R"/proc/boot/*ipod*
    ls -l "$R"/dev/i2c* "$R"/dev/ser*
    for info in "$R"/fs/ipod*/.FS_info./info.xml; do
        [ -f "$info" ] || continue
        xml=$(cat "$info")
        echo "== $info"
        case "$xml" in
            *"<authcoproc"*"</authcoproc>"*)
                xml="${xml#*<authcoproc}"
                echo "<authcoproc${xml%%</authcoproc>*}</authcoproc>" ;;
            *) echo "no authcoproc section" ;;
        esac
    done
    echo "chip check finished"
} > "$OUT/apple-chip.txt" 2>&1 &

E=/mnt/efs-system
I=/mnt/ifs-root
copy NvDspCodecs.elf     /etc/NvDspCodecs.elf      $E/etc/NvDspCodecs.elf
copy io-media-nvidia     /sbin/io-media-nvidia     $E/sbin/io-media-nvidia
copy NvElfLoader         /sbin/NvElfLoader         $I/sbin/NvElfLoader
copy devg-NVTS           /usr/bin/devg-NVTS        $I/usr/bin/devg-NVTS
copy devg-NVMiniRM       /usr/bin/devg-NVMiniRM    $I/usr/bin/devg-NVMiniRM
copy devg-nv.so          /lib/dll/devg-nv.so       $I/lib/dll/devg-nv.so
copy layermanagerV2      /usr/bin/layermanagerV2   $I/usr/bin/layermanagerV2
copy dev-videoctrl       /usr/bin/dev-videoctrl    $I/usr/bin/dev-videoctrl
copy iom.cfg             /etc/iom.cfg              $E/etc/iom.cfg
copy mmi3g-srv-starter.cfg /etc/mmi3g-srv-starter.cfg $I/etc/mmi3g-srv-starter.cfg
copy ifs-root-version.txt  /etc/version/ifs-root-version.txt $I/etc/version/ifs-root-version.txt

# Written last: if this file is missing, the copy did not finish.
echo "copied=$COPIED missing=$MISSING failed=$FAILED" > "$OUT/DONE.txt"

# A probe card carries usbprobe.sh: read-only USB enumeration, with a phone
# attached. Runs here (quick) before any slow backup/extract.
[ -f "$CARD/usbprobe.sh" ] && ksh "$CARD/usbprobe.sh" "$CARD"

# A backup card carries backup.sh (raw flash); a full card also carries
# extract.sh (flash data partitions). Order: named-file copy (above), then the
# raw flash backup, then the partition copy. Backup goes FIRST because it is the
# most valuable and most reliable capture -- a slow partition copy must never
# starve it. exec the last present step so its exit status is the script's.
if [ -f "$CARD/backup.sh" ] && [ -f "$CARD/extract.sh" ]; then
    ksh "$CARD/backup.sh" "$CARD"
    exec ksh "$CARD/extract.sh" "$CARD"
elif [ -f "$CARD/backup.sh" ]; then
    exec ksh "$CARD/backup.sh" "$CARD"
elif [ -f "$CARD/extract.sh" ]; then
    exec ksh "$CARD/extract.sh" "$CARD"
fi
exit 0
