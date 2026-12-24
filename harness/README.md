# Decoder validation harness

Reproducible, offline check that the BMW `c64avc` H.264 decoder (portable-C
reference path) decodes synthetic High-Profile streams identically to FFmpeg.

## What this proves — and what it does not

**Proves:** on these synthetic fixtures, `c64avc`'s output is **byte-for-byte
identical** to FFmpeg's decoder.

**Does not prove:**
- H.264-spec conformance independently (both are compared, not checked against
  the normative conformance suite);
- behaviour on a **real iPhone/CarPlay** stream (these fixtures are x264-encoded,
  not captured from a phone — that is Stage 2 in the [port plan](../docs/decoder-port-plan.md));
- **real-time speed on the DM642 DSP.** The host figures are x86/ARM decode speed
  and say nothing about the target. See [compatibility matrix](../docs/compatibility-matrix.md)
  for the TI cycle-accurate-simulator route that can.

## Finding: `c64avc` is CABAC/High-only

The harness marks every **Baseline** fixture `unsupported`, with evidence:
`c64avc` reads the Baseline SPS (`profile=66`) but then returns errors on the
PPS and slices — it has **no CAVLC path**. This is fine for CarPlay (the iPhone
sends High/CABAC) and Baseline is the stock firmware's job anyway, but it means
`c64avc` cannot stand in for the factory Baseline decoder.

## Licensing

`c64avc` is third-party (GPL-3.0). `build.sh` **fetches it at build time** at a
pinned revision and never vendors it into this repository. `driver.c` is original
to this project (GPL-3.0).

## Requirements

- `git`, a C compiler (`cc`)
- `ffmpeg` + `ffprobe` built with libx264

## Run

```sh
sh harness/build.sh                 # fetch pinned c64avc + compile -> build/decval
python3 harness/validate.py         # full matrix -> reports/report.json
python3 harness/validate.py --quick # one-fixture smoke (what CI runs)
```

Options: `--contents static,motion,navscroll,scenecut` · `--profiles baseline,high`
· `--fps 15,25,30` · `--duration <seconds>` · `--out <path>`.

## Fixture matrix

800×480, no B-frames (matching `c64avc`): content × profile × frame-rate.

| Axis | Values |
|---|---|
| Content | static, motion (`testsrc2`), nav-scroll (panning), scenecut (3 scenes) |
| Profile | High (CABAC), Baseline (CAVLC — `unsupported`, see above) |
| Frame rate | 15, 25, 30 fps |

## Report schema (`reports/report.json`)

Top level: `generated_utc`, `decoder`, `decoder_rev`, `host`, `note`, `summary`
(`total`/`passed`/`failed`/`unsupported`), and `fixtures[]`. Each fixture:
`name`, `content`, `profile`, `level`, `width`, `height`, `fps`, `has_b_frames`,
`frames_ffmpeg`, `frames_decoder`, `errors`, `rc`, `byte_exact`, `psnr_y_db`,
`host_decode_s`, `host_fps`, `host_mb_per_s`, `status`.

A committed sample report records one real run; `status: fail` anywhere exits
non-zero (CI gate). `build/` and raw `.nv12` are git-ignored.
