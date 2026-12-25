#!/usr/bin/env python3
"""Build, check and read back the copy-only SD card (docs/car-test-risk-assessment.md).

  car_card.py build [DIR]   write copie_scr.sh + run.sh to DIR (default build/card-copy)
  car_card.py check DIR     before the car: is this card safe to insert?
  car_card.py verify DIR    after the car: did every file arrive intact?
  car_card.py --self-test   run the card against a fake unit

The scripts are card/launcher.sh and card/run.sh; read them, they are short.
"""
import hashlib, os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "card")
FORBIDDEN = {"metainfo.txt", "metainfo2.txt", "swdlautorun.txt"}  # firmware update
# Commands reported present on a 3G+ (K0942_3); the scripts may use no others.
UNIT_COMMANDS = ["cat", "cksum", "cp", "df", "ls", "mkdir", "uname"]


def read(path):
    with open(path, "rb") as f:
        return f.read()


def encode(data):
    """XOR stream expected by the MMI's proc_scriptlauncher (its own inverse).

    Algorithm as documented by MMI3G-Toolkit builder/encoder.py (MIT) and
    megusta1337/Copie_scr_Decoder.
    """
    seed, out = 0x001BE3AC, bytearray()

    def step(s):
        r = ((s >> 1) | (s << 31)) & 0xFFFFFFFF
        r = (r + ((r >> 16) & 0xFF)) & 0xFFFFFFFF
        return (r - (((r >> 8) & 0xFF) << 16)) & 0xFFFFFFFF

    for byte in data:
        seed = step(seed)
        out.append(byte ^ (seed & 0xFF))
    return bytes(out)


def build(dest):
    os.makedirs(dest, exist_ok=True)
    if os.listdir(dest):
        sys.exit(f"{dest} is not empty; use a new folder")
    with open(os.path.join(dest, "copie_scr.sh"), "wb") as f:
        f.write(encode(read(os.path.join(SRC, "launcher.sh"))))
    shutil.copyfile(os.path.join(SRC, "run.sh"), os.path.join(dest, "run.sh"))
    print(f"built {dest}")


def problems(card):
    """Reasons not to put this card in the car."""
    found = []
    for root, _, files in os.walk(card):
        found += [f"firmware update file: {os.path.join(root, f)}"
                  for f in files if f.lower() in FORBIDDEN]
    clips = [f for _, _, files in os.walk(card) for f in files
             if f.lower().endswith(".mp4") and not f.startswith("._")]
    if len(clips) > 1:  # the MMI may open every video when the card goes in
        found.append(f"{len(clips)} clips on the card; put on one at a time")
    top = {f.lower(): f for f in os.listdir(card)}
    if "copie_scr.sh" in top or "run.sh" in top:
        for name, want in (("copie_scr.sh", encode(read(os.path.join(SRC, "launcher.sh")))),
                           ("run.sh", read(os.path.join(SRC, "run.sh")))):
            path = os.path.join(card, name)
            if not os.path.isfile(path) or read(path) != want:
                found.append(f"{name} is missing or is not the reviewed version")
        if "mmi-copy" in top:
            found.append("mmi-copy already exists, so the card would do nothing")
        if clips:
            found.append("test clips and the script must not share a card")
    return found


def check(card):
    found = problems(card)
    for p in found:
        print("STOP ", p)
    if not found:
        script = os.path.exists(os.path.join(card, "copie_scr.sh"))
        print("OK    " + ("copy-only script card" if script else "no script on this card"))
    return not found


def verify(card):
    out = os.path.join(card, "mmi-copy")
    done = os.path.join(out, "DONE.txt")
    if not os.path.isfile(done):
        print("FAIL  no DONE.txt: the script did not run or did not finish")
        return False
    summary = read(done).decode().strip()
    ok = "failed=0" in summary and "copied=0 " not in summary
    manifest = os.path.join(out, "manifest.txt")
    for line in read(manifest).decode().splitlines() if os.path.isfile(manifest) else []:
        crc, size, src, name = line.split()
        with open(os.path.join(out, name), "rb") as f:
            got = subprocess.run(["cksum"], stdin=f, capture_output=True, text=True).stdout.split()
        good = got[:2] == [crc, size]
        ok &= good
        print("OK   " if good else "FAIL ", name, size, "from", src)
    print("info  " + summary)
    return ok


def self_test():
    # known-answer check against a published launcher used on 3G+ units
    assert encode(b"#!/bin/ksh\n").hex() == KNOWN, encode(b"#!/bin/ksh\n").hex()
    assert encode(encode(bytes(range(256)))) == bytes(range(256))
    shells = [s for s in map(shutil.which, ("mksh", "ksh", "dash")) if s]
    assert shells, "need mksh, ksh or dash"
    for shell in shells:
        with tempfile.TemporaryDirectory() as tmp:
            tmp = os.path.realpath(tmp)
            unit, tools = os.path.join(tmp, "unit"), os.path.join(tmp, "bin")
            files = {
                "etc/NvDspCodecs.elf": os.urandom(300000),
                "mnt/efs-system/sbin/io-media-nvidia": os.urandom(200000),  # fallback path
                "etc/iom.cfg": b"cfg\n",
                "etc/pci-3g_9411.cfg": b"",
                "dev/shmem/sw_trainname.txt": b"HN+R_EU_AU_TEST\n",
                "HBpersistence/vin": b"SECRETVIN",
                "etc/shadow": b"SECRETHASH",
            }
            for name, data in files.items():
                path = os.path.join(unit, name)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path, "wb") as f:
                    f.write(data)
            # PATH holds only what the real unit has, plus a mount that just logs.
            os.makedirs(tools)
            for c in UNIT_COMMANDS:
                os.symlink(shutil.which(c), os.path.join(tools, c))
            os.symlink(shell, os.path.join(tools, "ksh"))
            log = os.path.join(tmp, "mounts")
            with open(os.path.join(tools, "mount"), "w") as f:
                f.write(f'#!/bin/sh\necho "$@" >> "{log}"\n')
            os.chmod(os.path.join(tools, "mount"), 0o755)

            def snapshot(card):
                return {os.path.join(r, n): hashlib.sha256(read(os.path.join(r, n))).digest()
                        for r, _, ns in os.walk(unit) for n in ns
                        if not r.startswith(card)}

            def insert(card):
                plain = os.path.join(tmp, "decoded.sh")
                with open(plain, "wb") as f:
                    f.write(encode(read(os.path.join(card, "copie_scr.sh"))))
                return subprocess.run([shell, plain, card], capture_output=True, text=True,
                                      env={"PATH": tools, "UNIT_ROOT": unit}, cwd=tmp)

            card = os.path.join(unit, "mnt", "sdcard10t12")
            build(card)
            assert check(card)
            before = snapshot(card)
            r = insert(card)
            assert r.returncode == 0, r
            assert snapshot(card) == before, "the unit was changed"
            assert read(log).decode() == f"-uw {card}\n", "mounted something else"
            assert "not found" not in read(os.path.join(card, "mmi-copy", "log.txt")).decode()
            assert read(os.path.join(card, "mmi-copy", "DONE.txt")) == b"copied=3 missing=8 failed=0\n"
            assert verify(card)
            for root, _, names in os.walk(card):
                assert not any(b"SECRET" in read(os.path.join(root, n)) for n in names)

            # a second insertion changes nothing
            again = read(os.path.join(card, "mmi-copy", "manifest.txt"))
            insert(card)
            assert read(os.path.join(card, "mmi-copy", "manifest.txt")) == again
            # damage in transit is caught at the desk
            with open(os.path.join(card, "mmi-copy", "NvDspCodecs.elf"), "r+b") as f:
                f.write(b"damaged")
            assert not verify(card)

            # refuses an update card, and any path that is not a card
            bad = os.path.join(unit, "fs", "sd0")
            build(bad)
            open(os.path.join(bad, "metainfo2.txt"), "w").close()
            assert not check(bad)
            assert insert(bad).returncode != 0 and not os.path.exists(os.path.join(bad, "mmi-copy"))
            # one clip is fine, two are not
            videos = os.path.join(tmp, "videos")
            os.makedirs(videos)
            open(os.path.join(videos, "1.mp4"), "w").close()
            assert check(videos)
            open(os.path.join(videos, "2.mp4"), "w").close()
            assert not check(videos)
            flash = os.path.join(unit, "mnt", "efs-system")
            for path in (flash, os.path.join(unit, "mnt", "sdcard10t12", "..", "efs-system")):
                for script in ("launcher.sh", "run.sh"):
                    r = subprocess.run([shell, os.path.join(SRC, script), path],
                                       env={"PATH": tools, "UNIT_ROOT": unit}, capture_output=True)
                    assert r.returncode == 1 and not os.path.exists(os.path.join(flash, "mmi-copy"))
        print(f"self-test OK with {shell}")


# First 11 bytes of script/copie_scr.sh in DrGER2/MMI3GP-LAN-Setup (b7e4502dc48a)
KNOWN = "c05e6668a1604fd5a417bf"

if __name__ == "__main__":
    a = sys.argv[1:]
    if a == ["--self-test"]:
        self_test()
    elif a[:1] == ["build"] and len(a) <= 2:
        build(a[1] if len(a) == 2 else os.path.join(HERE, "..", "build", "card-copy"))
    elif len(a) == 2 and a[0] in ("check", "verify"):
        sys.exit(0 if {"check": check, "verify": verify}[a[0]](a[1]) else 1)
    else:
        sys.exit(__doc__)
