#!/bin/ksh
# Encoded onto the card as copie_scr.sh by tools/car_card.py.
# Makes the CARD writable (nothing else), then runs run.sh from it.
case "$1" in
    *..*) exit 1 ;;
    "${UNIT_ROOT:-}"/mnt/sdcard*|"${UNIT_ROOT:-}"/fs/sd*) ;;
    *) exit 1 ;;
esac
mount -uw "$1" || mount -u "$1"
exec ksh "$1/run.sh" "$1"
