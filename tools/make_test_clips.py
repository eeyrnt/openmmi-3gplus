#!/usr/bin/env python3
"""Make the Gate 2 / Gate 4 clips: what does the factory H.264 decoder accept?

Each clip changes ONE thing from the clip before it (see CLIPS). All are
720x480, 25 fps, level 3.0, plain MP4 with moov first, no B-frames, no audio:
inside every limit reported for the P1001 factory player.

The picture is drawn at 800x480 and squeezed to 720 wide. It shows N white bars
at the top left for clip N, a moving pattern, and a red box that looks SQUARE
on the car only if the MMI stretches 720 back to the full 800 columns.

Clips 3-6 set constraint_set0 although their content is not Baseline. That is
deliberate (the P1001 player lets such streams through) and may upset the
decoder. Read docs/car-test-risk-assessment.md first.

Usage: make_test_clips.py [--out DIR] [--seconds N]     Needs ffmpeg + libx264.
"""
import argparse, os, re, subprocess, sys, tempfile

# name, profile_idc, constraint byte, x264 options, (expected cabac, 8x8 transform)
CLIPS = [
    ("1-baseline",         66,  0xC0, "cabac=0:8x8dct=0", (0, 0)),  # control
    ("2-main-label-noflag", 77, 0x00, "cabac=0:8x8dct=0", (0, 0)),  # Main label, no flag
    ("3-main-label-flag",  77,  0x80, "cabac=0:8x8dct=0", (0, 0)),  # + constraint_set0
    ("4-main-cabac",       77,  0x80, "cabac=1:8x8dct=0", (1, 0)),  # + CABAC
    ("5-high-label-cabac", 100, 0x80, "cabac=1:8x8dct=0", (1, 0)),  # + High label
    ("6-high-8x8",         100, 0x80, "cabac=1:8x8dct=1", (1, 1)),  # + 8x8 transform
]
HIGH_PROFILE = 100


def ff(*args):
    p = subprocess.run(["ffmpeg", "-hide_banner", "-nostdin", "-y", *args],
                       capture_output=True, text=True)
    if p.returncode:
        sys.exit(f"ffmpeg failed: {p.stderr[-800:]}")
    return p.stdout, p.stderr


def rewrite_sps(sps, profile, constraints):
    """Relabel an SPS NAL (no start code). Adds High's extra fields if needed."""
    raw = re.sub(rb"\x00\x00\x03(?=[\x00-\x03]|$)", b"\x00\x00", sps)  # unescape
    old, body = raw[1], raw[4:]
    if profile == HIGH_PROFILE and old != HIGH_PROFILE:
        bits = "".join(f"{b:08b}" for b in body).rstrip("0")[:-1]  # drop stop bit
        if bits[0] != "1":
            raise ValueError("expected seq_parameter_set_id 0")
        # 4:2:0 (ue 1), 8-bit luma, 8-bit chroma, no lossless, no scaling matrix
        bits = "1" + "010" + "1" + "1" + "0" + "0" + bits[1:] + "1"
        bits += "0" * (-len(bits) % 8)
        body = bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))
    elif old == HIGH_PROFILE and profile != HIGH_PROFILE:
        raise ValueError("cannot relabel High as a lower profile")
    out = raw[:1] + bytes([profile, constraints]) + raw[3:4] + body
    return re.sub(rb"\x00\x00(?=[\x00-\x03])", b"\x00\x00\x03", out)  # escape


def relabel(stream, profile, constraints):
    """Rewrite every SPS in an Annex-B stream."""
    parts = re.split(rb"(\x00?\x00\x00\x01)", stream)
    count = 0
    for i in range(2, len(parts), 2):
        if parts[i] and parts[i][0] & 0x1F == 7:
            parts[i] = rewrite_sps(parts[i], profile, constraints)
            count += 1
    if not count:
        raise ValueError("no SPS found")
    return b"".join(parts)


def picture(number):
    bars = "".join(f",drawbox=x={20 + 40 * i}:y=20:w=24:h=80:color=white:t=fill"
                   for i in range(number))
    return (f"drawbox=x=0:y=0:w=290:h=120:color=black:t=fill{bars}"
            ",drawbox=x=300:y=140:w=200:h=200:color=red:t=8"
            ",drawbox=x=0:y=0:w=800:h=480:color=white:t=4"
            ",scale=720:480,setsar=1,format=yuv420p")


def md5(path):
    return ff("-v", "error", "-i", path, "-map", "0:v", "-f", "md5", "-")[0].strip()


def check(path, profile, constraints, tools, source_md5):
    """Read the finished MP4 back and confirm it is what the name says."""
    trace = ff("-i", path, "-c", "copy", "-bsf:v", "trace_headers", "-f", "null", "-")[1]

    def field(name, default=None):
        m = re.search(rf"\b{name}\s+[01]+ = (\d+)", trace)
        return int(m.group(1)) if m else default

    got = {
        "profile": field("profile_idc"),
        "set0": field("constraint_set0_flag"),
        "set3": field("constraint_set3_flag"),
        "level": field("level_idc"),
        "cabac": field("entropy_coding_mode_flag"),
        "8x8": field("transform_8x8_mode_flag", 0),
        "width_mbs": field("pic_width_in_mbs_minus1") + 1,
    }
    want = {"profile": profile, "set0": constraints >> 7, "set3": 0, "level": 30,
            "cabac": tools[0], "8x8": tools[1], "width_mbs": 45}
    if got != want:
        sys.exit(f"{path}: got {got}, wanted {want}")
    data = open(path, "rb").read()
    if not 0 < data.find(b"moov") < data.find(b"mdat"):
        sys.exit(f"{path}: moov is not before mdat")
    # avcC repeats the label; the player may read it from here instead of the SPS
    at = data.find(b"avcC")
    if data[at + 5:at + 8] != bytes([profile, constraints, 30]):
        sys.exit(f"{path}: avcC header does not match the SPS")
    if md5(path) != source_md5:
        sys.exit(f"{path}: relabelling changed the decoded picture")


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(here, "..", "build", "card-clips"))
    ap.add_argument("--seconds", type=int, default=20)
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        for n, (name, profile, constraints, opts, tools) in enumerate(CLIPS, 1):
            src, fixed = os.path.join(tmp, "a.h264"), os.path.join(tmp, "b.h264")
            mp4 = os.path.join(args.out, name + ".mp4")
            ff("-f", "lavfi", "-i", f"testsrc2=s=800x480:r=25:d={args.seconds}",
               "-vf", picture(n), "-c:v", "libx264", "-level", "3.0",
               "-b:v", "1500k", "-maxrate", "2000k", "-bufsize", "2000k", "-g", "25",
               "-x264-params", f"{opts}:bframes=0:ref=1:weightp=0:slices=1", src)
            with open(src, "rb") as f:
                data = relabel(f.read(), profile, constraints)
            with open(fixed, "wb") as f:
                f.write(data)
            ff("-r", "25", "-i", fixed, "-c", "copy", "-use_editlist", "0",
               "-movflags", "+faststart", mp4)
            check(mp4, profile, constraints, tools, md5(src))
            print(f"OK  {name}.mp4  profile={profile} constraint_set0={constraints >> 7} "
                  f"cabac={tools[0]} 8x8={tools[1]}  {os.path.getsize(mp4)} bytes")


if __name__ == "__main__":
    main()
