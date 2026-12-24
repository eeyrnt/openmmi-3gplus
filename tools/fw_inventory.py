#!/usr/bin/env python3
"""Read-only inventory of an already-extracted MMI 3G+ firmware directory.

For an authorised, locally-extracted firmware tree, this lists files of interest
to the decoder work (media host, DSP codec image, codec tasks), records size and
SHA-256 for each file, and FLAGS paths that are likely to hold secrets — without
ever reading or printing their contents.

It is strictly read-only: files are opened only for hashing, and nothing is
written inside the scanned tree. It never extracts firmware and never touches
hardware. Point it at a directory you have already extracted and are authorised
to analyse.

Output: JSON to stdout (or --out), plus a short summary to stderr.

    python3 tools/fw_inventory.py /path/to/extracted/firmware
    python3 tools/fw_inventory.py --self-test
"""
import argparse, hashlib, json, os, sys, tempfile
from datetime import datetime, timezone

# Substrings (matched case-insensitively against the path) that mark a file as
# interesting for the decoder work.
DECODER = ("io-media-nvidia", "nvdspcodecs", "nvelfloader", "c64x", "h264",
           "avc", "codec", "ividdec", "dm642")
NETWORK = ("start_network", "asix", "ax887", "wpa_supplicant", "ppp", "dhcp")
# Substrings that mark a file as likely to hold secrets. These are FLAGGED by
# path only; their contents are never read or printed.
SECRET = ("wpa_supplicant", "passwd", "shadow", "wifi", "wlan", "bluetooth",
          "bt_", "pairing", "credential", "secret", "cert", "vin", "serial",
          ".key", ".pem", ".p12", ".pk8", "mfi")

def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()

def classify(rel):
    low = rel.lower()
    if any(s in low for s in DECODER):
        return "decoder"
    if any(s in low for s in NETWORK):
        return "network"
    return "other"

def is_secret_risk(rel):
    low = rel.lower()
    return any(s in low for s in SECRET)

def inventory(root):
    items, secret_risk, total = [], [], 0
    for dirpath, _dirs, files in os.walk(root):
        for name in sorted(files):
            full = os.path.join(dirpath, name)
            if os.path.islink(full) or not os.path.isfile(full):
                continue
            rel = os.path.relpath(full, root)
            size = os.path.getsize(full)
            total += size
            items.append({"path": rel, "size": size,
                          "sha256": sha256_file(full), "category": classify(rel)})
            if is_secret_risk(rel):
                secret_risk.append(rel)
    items.sort(key=lambda i: i["path"])
    return {
        "scanned_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "root": os.path.abspath(root),
        "file_count": len(items),
        "total_bytes": total,
        "by_category": {c: sum(1 for i in items if i["category"] == c)
                        for c in ("decoder", "network", "other")},
        "items": items,
        "secret_risk": sorted(secret_risk),
    }

def self_test():
    with tempfile.TemporaryDirectory() as d:
        layout = {
            "usr/bin/io-media-nvidia": b"ELF-ish media host",
            "etc/NvDspCodecs.elf": b"dsp codec image",
            "usr/bin/start_network.sh": b"#!/bin/sh\n",
            "HBpersistence/wpa_supplicant.conf": b"psk=REDACTED",
            "etc/passwd": b"root:x:0:0",
            "usr/share/readme.txt": b"hello",
        }
        for rel, data in layout.items():
            p = os.path.join(d, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(data)
        rep = inventory(d)
        cats = {i["path"]: i["category"] for i in rep["items"]}
        assert rep["file_count"] == 6, rep["file_count"]
        assert cats["usr/bin/io-media-nvidia"] == "decoder"
        assert cats["etc/NvDspCodecs.elf"] == "decoder"
        assert cats["usr/bin/start_network.sh"] == "network"
        assert cats["usr/share/readme.txt"] == "other"
        # secret-risk flagged by path, never by content
        assert "HBpersistence/wpa_supplicant.conf" in rep["secret_risk"]
        assert "etc/passwd" in rep["secret_risk"]
        assert "usr/share/readme.txt" not in rep["secret_risk"]
        # every item carries a 64-hex sha256
        assert all(len(i["sha256"]) == 64 for i in rep["items"])
    print("fw_inventory self-test OK")

def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("root", nargs="?", help="extracted firmware directory (read-only)")
    ap.add_argument("--out", help="write JSON here instead of stdout")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        self_test(); return
    if not args.root or not os.path.isdir(args.root):
        sys.exit("give a path to an extracted firmware directory (or --self-test)")
    rep = inventory(args.root)
    out = json.dumps(rep, indent=2)
    if args.out:
        with open(args.out, "w") as f:
            f.write(out)
    else:
        print(out)
    print(f"{rep['file_count']} files, {rep['total_bytes']} bytes, "
          f"{len(rep['secret_risk'])} secret-risk paths flagged (not read)",
          file=sys.stderr)

if __name__ == "__main__":
    main()
