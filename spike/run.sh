#!/bin/sh
# Simulated data only. Needs cc, python3 and ffmpeg. Takes a few seconds.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
cc -O2 -Wall -Wextra -std=c99 "$here/host.c" -o "$t/host"
ffmpeg -v error -f lavfi -i testsrc2=s=800x480:r=30:d=10 -pix_fmt yuv420p \
  -c:v libx264 -profile:v high -level 3.1 -preset fast -tune zerolatency -b:v 3M \
  -x264-params aud=1:sliced-threads=0 "$t/in.h264"
python3 "$here/mock.py" "$t/in.h264" "$t/usb.bin"
python3 "$here/mock.py" "$t/in.h264" "$t/bad.bin" corrupt
for u in 512 4093 16384 49152; do
  "$t/host" $u < "$t/usb.bin" > "$t/out.h264"
  cmp "$t/out.h264" "$t/in.h264"
done
"$t/host" 16384 < "$t/bad.bin" > "$t/out.h264"
cmp "$t/out.h264" "$t/in.h264"
ffmpeg -v error -i "$t/out.h264" -f null -
echo "PASS: simulated stream recovered exactly"
