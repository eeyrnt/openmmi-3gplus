#!/usr/bin/env python3
"""Reproducible host-side decoder validation for OpenMMI-3G+.

Generates synthetic H.264 fixtures (FFmpeg/x264), decodes each with:
  - the BMW c64avc portable-C decoder (built by build.sh), and
  - FFmpeg,
then compares the two NV12 outputs byte-for-byte and emits a machine-readable
JSON report with correctness and host-side performance.

WHAT THIS PROVES: that the c64avc reference path agrees with FFmpeg's decoder on
these synthetic streams. It does NOT prove H.264-spec conformance independently,
does NOT use real iPhone/CarPlay footage, and host decode speed says NOTHING
about real-time speed on the DM642 DSP (see docs/compatibility-matrix.md).

Needs: ffmpeg + ffprobe with libx264, and harness/build/decval (run build.sh).
"""
import argparse, json, math, os, platform, shutil, subprocess, sys, tempfile, time
from datetime import datetime, timezone

HERE = os.path.dirname(os.path.abspath(__file__))
DECVAL = os.path.join(HERE, "build", "decval")
DECODER_REV = "0c9c3b160d7c8b5ddc32083ad2b8d2b08844048f"  # bmw-cic-mmi c64avc
W, H = 800, 480
FRAME_NV12 = W * H * 3 // 2

# content pattern -> list of ffmpeg input args producing a source of length dur.
def source_args(content, dur):
    if content == "static":
        return ["-f", "lavfi", "-i", f"color=c=0x204060:s={W}x{H}", "-t", str(dur)]
    if content == "motion":
        return ["-f", "lavfi", "-i", f"testsrc2=s={W}x{H}", "-t", str(dur)]
    if content == "navscroll":
        return ["-f", "lavfi", "-i", f"testsrc=s={W}x{H}",
                "-vf", "scroll=horizontal=0.008", "-t", str(dur)]
    if content == "scenecut":
        seg = str(round(dur / 3.0, 3))  # -t before each -i works for any lavfi source
        return ["-f", "lavfi", "-t", seg, "-i", f"smptebars=s={W}x{H}",
                "-f", "lavfi", "-t", seg, "-i", f"testsrc2=s={W}x{H}",
                "-f", "lavfi", "-t", seg, "-i", f"mandelbrot=s={W}x{H}",
                "-filter_complex", "[0:v][1:v][2:v]concat=n=3:v=1:a=0[v]",
                "-map", "[v]"]
    raise ValueError(content)

def x264_args(profile):
    # High uses CABAC; Baseline forbids CABAC and B-frames. c64avc has no B-frames,
    # so bframes=0 everywhere. aud=1 inserts access-unit delimiters (easy NAL split).
    if profile == "high":
        return ["-profile:v", "high", "-level", "3.1",
                "-x264-params", "bframes=0:cabac=1:aud=1:scenecut=40", "-g", "30"]
    if profile == "baseline":
        return ["-profile:v", "baseline", "-level", "3.1",
                "-x264-params", "aud=1:scenecut=40", "-g", "30"]
    raise ValueError(profile)

def run(cmd, **kw):
    return subprocess.run(cmd, check=True, capture_output=True, **kw)

def gen_fixture(content, profile, fps, dur, path):
    cmd = ["ffmpeg", "-y", "-v", "error"] + source_args(content, dur) + \
          ["-r", str(fps), "-pix_fmt", "yuv420p", "-c:v", "libx264"] + \
          x264_args(profile) + [path]
    run(cmd)

def ffprobe(path):
    out = run(["ffprobe", "-v", "error", "-select_streams", "v:0",
               "-show_entries",
               "stream=profile,level,width,height,avg_frame_rate,has_b_frames,nb_read_frames",
               "-count_frames", "-of", "json", path]).stdout
    s = json.loads(out)["streams"][0]
    num, den = (s.get("avg_frame_rate", "0/1").split("/") + ["1"])[:2]
    fps = round(float(num) / float(den), 3) if float(den) else 0
    return {"profile": s.get("profile"), "level": s.get("level"),
            "width": s.get("width"), "height": s.get("height"), "fps": fps,
            "has_b_frames": s.get("has_b_frames"),
            "frames": int(s.get("nb_read_frames", 0))}

def decode_ref(path, out):
    run(["ffmpeg", "-y", "-v", "error", "-i", path,
         "-f", "rawvideo", "-pix_fmt", "nv12", out])

def decode_under_test(path, out):
    t0 = time.monotonic()
    p = subprocess.run([DECVAL, path, out], capture_output=True, text=True)
    elapsed = time.monotonic() - t0
    frames = errors = 0
    for tok in (p.stderr or "").split():
        if tok.startswith("frames="): frames = int(tok.split("=")[1])
        if tok.startswith("errors="): errors = int(tok.split("=")[1])
    return elapsed, frames, errors, p.returncode

def compare(a, b):
    """Byte-exact check of two NV12 files; if different, Y-plane PSNR of frame 0."""
    sa, sb = os.path.getsize(a), os.path.getsize(b)
    exact = sa == sb
    if exact:
        with open(a, "rb") as fa, open(b, "rb") as fb:
            while True:
                ca, cb = fa.read(1 << 20), fb.read(1 << 20)
                if ca != cb: exact = False; break
                if not ca: break
    if exact:
        return True, None
    n = min(sa, sb, W * H)
    with open(a, "rb") as fa, open(b, "rb") as fb:
        ya, yb = fa.read(n), fb.read(n)
    if not n:
        return False, 0.0
    mse = sum((ya[i] - yb[i]) ** 2 for i in range(n)) / n
    psnr = float("inf") if mse == 0 else round(10.0 * math.log10(255 * 255 / mse), 2)
    return False, psnr

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--contents", default="static,motion,navscroll,scenecut")
    ap.add_argument("--profiles", default="baseline,high")
    ap.add_argument("--fps", default="15,25,30")
    ap.add_argument("--duration", type=float, default=1.0, help="seconds per fixture")
    ap.add_argument("--out", default=os.path.join(HERE, "reports", "report.json"))
    ap.add_argument("--quick", action="store_true",
                    help="smoke subset: motion+high at 25fps only")
    args = ap.parse_args()

    if not (shutil.which("ffmpeg") and shutil.which("ffprobe")):
        sys.exit("ffmpeg/ffprobe not found")
    if not os.path.exists(DECVAL):
        sys.exit(f"{DECVAL} not found; run harness/build.sh first")

    if args.quick:
        contents, profiles, fpss = ["motion"], ["high"], [25]
    else:
        contents = args.contents.split(",")
        profiles = args.profiles.split(",")
        fpss = [int(x) for x in args.fps.split(",")]

    results = []
    tmp = tempfile.mkdtemp(prefix="decval_")
    try:
        for content in contents:
            for profile in profiles:
                for fps in fpss:
                    name = f"{content}_{profile}_{fps}fps_{W}x{H}"
                    fx = os.path.join(tmp, name + ".h264")
                    ref = os.path.join(tmp, "ref.nv12")
                    dut = os.path.join(tmp, "dut.nv12")
                    rec = {"name": name, "content": content}
                    try:
                        gen_fixture(content, profile, fps, args.duration, fx)
                        rec.update(ffprobe(fx))
                        decode_ref(fx, ref)
                        frames_ffmpeg = rec.pop("frames")
                        elapsed, frames, errors, rc = decode_under_test(fx, dut)
                        exact, psnr = compare(dut, ref)
                        mbps = round((W // 16) * (H // 16) * (frames / elapsed), 1) if elapsed else 0
                        # c64avc is a CABAC/High-only decoder: it has no CAVLC path,
                        # so Baseline is out of scope (and is the stock firmware's job).
                        supported = profile != "baseline"
                        if not supported:
                            status = "unsupported"
                        elif exact and errors == 0 and frames == frames_ffmpeg:
                            status = "pass"
                        else:
                            status = "fail"
                        rec.update({
                            "profile_requested": profile,
                            "decoder_supports_profile": supported,
                            "frames_ffmpeg": frames_ffmpeg,
                            "frames_decoder": frames,
                            "errors": errors, "rc": rc,
                            "byte_exact": exact, "psnr_y_db": psnr,
                            "host_decode_s": round(elapsed, 4),
                            "host_fps": round(frames / elapsed, 1) if elapsed else 0,
                            "host_mb_per_s": mbps,
                            "status": status,
                        })
                    except subprocess.CalledProcessError as e:
                        rec.update({"error": (e.stderr or b"").decode()[-400:],
                                    "status": "fail"})
                    print(f"{rec.get('status', 'fail').upper():11s} {name}  "
                          f"frames={rec.get('frames_decoder')} exact={rec.get('byte_exact')} "
                          f"host_fps={rec.get('host_fps')}")
                    results.append(rec)
                    for f in (fx, ref, dut):
                        try: os.remove(f)
                        except OSError: pass
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    npass = sum(1 for r in results if r.get("status") == "pass")
    nfail = sum(1 for r in results if r.get("status") == "fail")
    nunsup = sum(1 for r in results if r.get("status") == "unsupported")
    report = {
        "generated_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "decoder": "bmw-cic-mmi c64avc (portable C)",
        "decoder_rev": DECODER_REV,
        "host": f"{platform.system()} {platform.machine()}",
        "note": ("Agreement with FFmpeg on synthetic streams only. Not spec "
                 "conformance, not real CarPlay footage. Host speed is NOT DM642 "
                 "real-time; see docs/compatibility-matrix.md. 'unsupported' = "
                 "Baseline/CAVLC, which c64avc does not decode by design."),
        "summary": {"total": len(results), "passed": npass,
                    "failed": nfail, "unsupported": nunsup},
        "fixtures": results,
    }
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w") as f:
        json.dump(report, f, indent=2)
    print(f"\n{npass} pass, {nfail} fail, {nunsup} unsupported "
          f"(of {len(results)}) -> {args.out}")
    sys.exit(1 if nfail else 0)

if __name__ == "__main__":
    main()
