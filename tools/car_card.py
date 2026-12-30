#!/usr/bin/env python3
"""Build, check and read back the copy-only SD cards (docs/car-test-risk-assessment.md).

  car_card.py build [DIR]          decoder files card (default build/card-copy)
  car_card.py build-backup [DIR]   the same files, then a full flash backup (default build/card-backup)
  car_card.py build-full [DIR]     files, then a full filesystem extraction, then a flash backup (default build/card-full)
  car_card.py build-probe [DIR]    files, then a read-only USB enumeration probe (default build/card-probe)
  car_card.py check DIR            before the car: is this card safe to insert?
  car_card.py verify DIR           after the car: did everything arrive intact?
  car_card.py --self-test          run the cards against a fake unit

The scripts are launcher.sh, run.sh and backup.sh in card/; read them, they are short.
A flash backup holds private data (VIN, Wi-Fi keys). Never publish it.
"""
import hashlib, os, shutil, struct, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "card")
FORBIDDEN = {"metainfo.txt", "metainfo2.txt", "swdlautorun.txt"}  # firmware update
# Commands reported present on a 3G+ (K0942_3); the scripts may use no others.
UNIT_COMMANDS = ["cat", "cksum", "cp", "date", "df", "ls", "mkdir", "uname"]
# Video files of P1001 (board rev 51): name -> size, first 12 digits of the MD5, from
# rivit98/audi-MMI-tools docs/hw-vid-research.md. MMI-3G-Plus-reloaded reports the same
# eight files in K0942_4. Both projects' full-width video depends on them.
KNOWN_VIDEO = {
    "io-media-nvidia": (3298076, "6b21d49a36c6"),
    "NvDspCodecs.elf": (2845012, "f369fad5cb42"),
    "NvElfLoader": (29265, "de05b5f6cd21"),
    "devg-NVTS": (46442, "86848e5cc060"),
    "devg-NVMiniRM": (581108, "9f9a694eb270"),
    "devg-nv.so": (57344, "d511b3023b36"),
    "layermanagerV2": (237568, "f9315c8c97c4"),
    "dev-videoctrl": (57344, "ca21d578504c"),
}
NOR_SIZE = 128 << 20
# Flash map of the 3G+ (MMI3G-Toolkit FIRMWARE_UPDATE_FORMAT.md; the start addresses
# agree with K. Gliana's 9411 recovery guide). Not yet confirmed on P0614_2.
# name, start, must be identical in both reads
NOR_MAP = [
    ("ipl", 0x0000000, True), ("fpga", 0x0040000, True), ("fpga-emg", 0x0100000, True),
    ("ifs-emg", 0x01C0000, True), ("ifs-root", 0x0680000, True),
    ("efs-extended", 0x3100000, True), ("efs-system", 0x3D00000, True),
    ("efs-persist", 0x6200000, False), ("bios", 0x7F00000, False),
]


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


def build(dest, backup=False, full=False, probe=False):
    os.makedirs(dest, exist_ok=True)
    if os.listdir(dest):
        sys.exit(f"{dest} is not empty; use a new folder")
    with open(os.path.join(dest, "copie_scr.sh"), "wb") as f:
        f.write(encode(read(os.path.join(SRC, "launcher.sh"))))
    scripts = ["run.sh"]
    if full:
        scripts.append("extract.sh")  # whole filesystem, runs after the named-file copy
    if backup:
        scripts.append("backup.sh")   # raw flash, runs last
    if probe:
        scripts.append("usbprobe.sh") # read-only USB enumeration, phone attached
    for name in scripts:
        shutil.copyfile(os.path.join(SRC, name), os.path.join(dest, name))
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
                           ("run.sh", read(os.path.join(SRC, "run.sh"))),
                           ("extract.sh", read(os.path.join(SRC, "extract.sh"))),
                           ("backup.sh", read(os.path.join(SRC, "backup.sh"))),
                           ("usbprobe.sh", read(os.path.join(SRC, "usbprobe.sh")))):
            path = os.path.join(card, name)
            if name in ("extract.sh", "backup.sh", "usbprobe.sh") and not os.path.exists(path):
                continue  # only the full / backup cards carry these
            if not os.path.isfile(path) or read(path) != want:
                found.append(f"{name} is missing or is not the reviewed version")
        for old in ("mmi-copy", "mmi-backup", "mmi-fs"):
            if old in top:
                found.append(f"{old} already exists; use an empty card")
        if clips:
            found.append("test clips and the script must not share a card")
    return found


def check(card):
    found = problems(card)
    for p in found:
        print("STOP ", p)
    if not found:
        script = os.path.exists(os.path.join(card, "copie_scr.sh"))
        print("OK    " + ("read-only script card" if script else "no script on this card"))
    return not found


def image_problem(area):
    """Why this flash area does not hold a complete QNX boot image, or None."""
    if struct.unpack_from("<I", area)[0] != 0x00FF7EEB:
        return "no boot image signature"
    startup, stored = struct.unpack_from("<II", area, 0x20)
    if not 0x100 <= startup < stored <= len(area) or startup % 4:
        return "impossible image size"
    if sum(struct.unpack_from(f"<{startup // 4}I", area)) & 0xFFFFFFFF:
        return "startup checksum is wrong"
    at = startup  # compressed blocks: big-endian length, data; length 0 ends the image
    while at + 2 <= stored:
        size = area[at] << 8 | area[at + 1]
        at += 2
        if not size:
            return None
        at += size
    return "image is cut short"


def verify_backup(out):
    """Compare the two flash reads region by region and test both boot images."""
    if not os.path.isfile(os.path.join(out, "DONE.txt")):
        print("FAIL  no DONE.txt: the backup did not finish")
        return False
    ok = "failed=0" in read(os.path.join(out, "DONE.txt")).decode()
    a, b = (read(os.path.join(out, f"nor-{n}.bin")) for n in (1, 2))
    if len(a) != NOR_SIZE or len(b) != NOR_SIZE:
        print(f"FAIL  reads are {len(a)} and {len(b)} bytes, expected {NOR_SIZE}")
        return False
    ends = [start for _, start, _ in NOR_MAP[1:]] + [NOR_SIZE]
    for (name, start, fixed), end in zip(NOR_MAP, ends):
        area, why = a[start:end], None
        if area != b[start:end]:
            why = "the two reads differ" + ("" if fixed else " (normal: the unit writes here)")
        elif area.count(area[:1]) == len(area):
            why, fixed = "empty", name != "efs-extended"
        elif name.startswith("ifs-"):
            why = image_problem(area)
        bad = bool(why) and fixed
        ok &= not bad
        print("FAIL " if bad else "OK   ", f"{name:13}0x{start:07x}", why or "")
    print("sha256 nor-1.bin", hashlib.sha256(a).hexdigest())
    print("PRIVATE: holds your VIN and keys. Keep two copies offline; never publish it.")
    return ok


def compare(out):
    """Say which video files equal the P1001 ones the other projects work with."""
    same = 0
    for name, want in KNOWN_VIDEO.items():
        path = os.path.join(out, name)
        if not os.path.isfile(path):
            print("  ?       ", name, "not copied")
            continue
        data = read(path)
        match = (len(data), hashlib.md5(data).hexdigest()[:12]) == want
        same += match
        print("  same    " if match else "  DIFFERS ", name, len(data), "bytes")
    print(f"info  {same} of {len(KNOWN_VIDEO)} video files equal P1001 / K0942_4")
    return same


def verify(card):
    ok = verify_copy(card)
    fs = os.path.join(card, "mmi-fs")
    if os.path.exists(os.path.join(card, "extract.sh")) or os.path.isdir(fs):
        done = os.path.join(fs, "DONE.txt")
        fsok = os.path.isfile(done) and "failed=0" in read(done).decode()
        print(("OK    full filesystem: " if fsok else "FAIL  full filesystem: ")
              + (read(done).decode().strip() if os.path.isfile(done) else "no DONE.txt"))
        print("      PRIVATE: holds VIN, keys, Wi-Fi and phone data. Keep offline; never publish.")
        ok = fsok and ok
    if os.path.exists(os.path.join(card, "backup.sh")) or os.path.isdir(os.path.join(card, "mmi-backup")):
        ok = verify_backup(os.path.join(card, "mmi-backup")) and ok
    return ok


def chip(out):
    """Say what the unit reported about an Apple authentication chip of its own."""
    path = os.path.join(out, "apple-chip.txt")
    text = read(path).decode(errors="replace") if os.path.isfile(path) else ""
    if "<authcoproc" in text:
        ready = "<protocol" in text  # the driver fills this in only after the chip answered
        print("chip  FOUND: the iPod driver talks to an Apple chip" if ready
              else "chip  an Apple chip is configured but did not answer")
    elif "chip check finished" in text:
        print("chip  not reported by the iPod driver; read apple-chip.txt and info.txt by hand")
    else:
        print("chip  the check did not finish")
    return "<authcoproc" in text


def verify_copy(card):
    out = os.path.join(card, "mmi-copy")
    done = os.path.join(out, "DONE.txt")
    if not os.path.isfile(done):
        print("FAIL  no DONE.txt: the script did not run or did not finish")
        return False
    summary = read(done).decode().strip()
    ok = "failed=0" in summary and "copied=0 " not in summary
    manifest = os.path.join(out, "manifest.txt")
    for line in read(manifest).decode().splitlines() if os.path.isfile(manifest) else []:
        parts = line.split()
        if len(parts) < 4:  # unit cksum adds a "STDIN" token: CRC SIZE [STDIN] SRC NAME
            continue
        crc, size, src, name = parts[0], parts[1], parts[-2], parts[-1]
        with open(os.path.join(out, name), "rb") as f:
            got = subprocess.run(["cksum"], stdin=f, capture_output=True, text=True).stdout.split()
        good = got[:2] == [crc, size]
        ok &= good
        print("OK   " if good else "FAIL ", name, size, "from", src)
    print("info  " + summary)
    compare(out)
    chip(out)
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
                "mnt/efs-persist/vin": b"SECRETVIN",      # flash partition extract DOES copy
                "mnt/efs-extended/data.bin": b"ext\n",
                "mnt/hmisql/hmi.db": b"hmi\n",
                "mnt/phonedb/pb.db": b"pb\n",
                "etc/iom.cfg": b"cfg\n",
                "etc/pci-3g_9411.cfg": b"",
                "dev/shmem/sw_trainname.txt": b"HN+R_EU_AU_TEST\n",
                "HBpersistence/vin": b"SECRETVIN",
                "etc/shadow": b"SECRETHASH",
                "fs/ipod0/.FS_info./info.xml": b"<ipod><name>SECRETNAME</name><authcoproc><type>i2c</type>"
                                               b"<protocol>2.00</protocol></authcoproc><serial>SECRETSN</serial></ipod>",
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
            with open(os.path.join(tools, "pidin"), "w") as f:
                f.write("#!/bin/sh\necho pidin\n")
            os.chmod(os.path.join(tools, "pidin"), 0o755)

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
            assert read(log).decode() == f"-uw {card}\n\n", "mounted something else"  # then a bare listing
            assert "not found" not in read(os.path.join(card, "mmi-copy", "log.txt")).decode()
            assert read(os.path.join(card, "mmi-copy", "DONE.txt")) == b"copied=3 missing=8 failed=0\n"
            report = os.path.join(card, "mmi-copy", "apple-chip.txt")
            for _ in range(50):  # written in the background
                if b"finished" in read(report):
                    break
                time.sleep(0.1)
            assert chip(os.path.join(card, "mmi-copy")), read(report)
            assert b"<protocol>2.00</protocol>" in read(report)
            assert verify(card)
            assert compare(os.path.join(card, "mmi-copy")) == 0  # random test data
            data = read(os.path.join(card, "mmi-copy", "NvDspCodecs.elf"))
            real = KNOWN_VIDEO["NvDspCodecs.elf"]
            KNOWN_VIDEO["NvDspCodecs.elf"] = (len(data), hashlib.md5(data).hexdigest()[:12])
            assert compare(os.path.join(card, "mmi-copy")) == 1
            KNOWN_VIDEO["NvDspCodecs.elf"] = real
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
                for script in ("launcher.sh", "run.sh", "backup.sh"):
                    r = subprocess.run([shell, os.path.join(SRC, script), path],
                                       env={"PATH": tools, "UNIT_ROOT": unit}, capture_output=True)
                    assert r.returncode == 1 and not os.path.exists(os.path.join(flash, "mmi-copy"))
                    assert not os.path.exists(os.path.join(flash, "mmi-backup"))

            # full flash backup
            nor = bytearray(os.urandom(1 << 20) * 128)
            for start in (0x1C0000, 0x680000):
                head = bytearray(0x100)
                struct.pack_into("<I", head, 0, 0x00FF7EEB)
                struct.pack_into("<II", head, 0x20, 0x100, 0x100 + 2 + 5000 + 2)
                struct.pack_into("<I", head, 0xFC, -sum(struct.unpack("<64I", head)) & 0xFFFFFFFF)
                nor[start:start + 0x100 + 5004] = head + b"\x13\x88" + b"x" * 5000 + b"\0\0"
            with open(os.path.join(unit, "dev", "fs0"), "wb") as f:
                f.write(nor)
            full = os.path.join(unit, "mnt", "sdcard20t12")
            build(full, backup=True)
            assert check(full)
            before = snapshot(full)
            assert insert(full).returncode == 0 and snapshot(full) == before, "the unit was changed"
            out = os.path.join(full, "mmi-backup")
            assert read(os.path.join(out, "nor-1.bin")) == nor and verify(full)
            assert os.path.exists(os.path.join(full, "mmi-copy", "DONE.txt"))  # small copy came first
            assert not check(full)  # a used card is refused

            def damage(name, at, data):
                with open(os.path.join(out, name), "r+b") as f:
                    f.seek(at)
                    f.write(data)
            damage("nor-2.bin", 0x6300000, b"changed")  # live settings area: allowed
            assert verify(full)
            damage("nor-2.bin", 0x3E00000, b"changed")  # system area: not allowed
            assert not verify(full)
            damage("nor-2.bin", 0x3E00000, nor[0x3E00000:0x3E00007])
            for name in ("nor-1.bin", "nor-2.bin"):     # same bad boot image in both reads
                damage(name, 0x680010, b"bad!")
            assert not verify(full)
            damage("DONE.txt", 0, b"reads=2 failed=1")
            assert not verify(full)

            # full card: copy, then raw flash backup, then flash-partition copy
            allf = os.path.join(unit, "mnt", "sdcard25t12")
            build(allf, backup=True, full=True)
            assert check(allf)
            before = snapshot(allf)
            assert insert(allf).returncode == 0 and snapshot(allf) == before, "the unit was changed"
            fs = os.path.join(allf, "mmi-fs")
            assert "failed=0" in read(os.path.join(fs, "DONE.txt")).decode()
            # the partition copy DELIBERATELY captures private data (unlike the copy card)
            assert read(os.path.join(fs, "efs-persist", "vin")) == b"SECRETVIN"
            assert os.path.isfile(os.path.join(fs, "efs-system", "sbin", "io-media-nvidia"))
            assert os.path.isfile(os.path.join(fs, "hmisql", "hmi.db"))
            assert os.path.exists(os.path.join(allf, "mmi-copy", "DONE.txt"))    # copy ran first
            assert os.path.exists(os.path.join(allf, "mmi-backup", "DONE.txt"))  # flash ran before extract
            assert not check(allf)  # a used card is refused

            # does nothing on another MMI variant
            os.remove(os.path.join(unit, "etc", "pci-3g_9411.cfg"))
            other = os.path.join(unit, "mnt", "sdcard30t12")
            build(other, backup=True)
            assert insert(other).returncode != 0
            assert not os.path.exists(os.path.join(other, "mmi-backup"))
        print(f"self-test OK with {shell}")


# First 11 bytes of script/copie_scr.sh in DrGER2/MMI3GP-LAN-Setup (b7e4502dc48a)
KNOWN = "c05e6668a1604fd5a417bf"

if __name__ == "__main__":
    a = sys.argv[1:]
    if a == ["--self-test"]:
        self_test()
    elif a[:1] == ["build"] and len(a) <= 2:
        build(a[1] if len(a) == 2 else os.path.join(HERE, "..", "build", "card-copy"))
    elif a[:1] == ["build-backup"] and len(a) <= 2:
        build(a[1] if len(a) == 2 else os.path.join(HERE, "..", "build", "card-backup"), backup=True)
    elif a[:1] == ["build-full"] and len(a) <= 2:
        build(a[1] if len(a) == 2 else os.path.join(HERE, "..", "build", "card-full"), backup=True, full=True)
    elif a[:1] == ["build-probe"] and len(a) <= 2:
        build(a[1] if len(a) == 2 else os.path.join(HERE, "..", "build", "card-probe"), probe=True)
    elif len(a) == 2 and a[0] in ("check", "verify"):
        sys.exit(0 if {"check": check, "verify": verify}[a[0]](a[1]) else 1)
    else:
        sys.exit(__doc__)
