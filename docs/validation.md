# Decoder validation — what has and has not been proven

Reviewed 24 December 2026.

## Audit of the first "450-frame" run

An earlier run decoded 450 frames with the BMW `c64avc` portable-C decoder and
compared the output to FFmpeg. Audited precisely:

| | |
|---|---|
| Input | **Synthetic.** Two FFmpeg/x264 clips: `testsrc2` (300 frames) and `mandelbrot` (150 frames) |
| Encoding | H.264 **High** profile (`profile_idc 100`), level 3.1, CABAC, **no B-frames**, 800×480, 25 fps |
| Decoder | `c64avc` portable-C path (no C64x assembly), host-built |
| Result | 0 decode errors; output **byte-identical** to FFmpeg's `nv12` decode |
| Genuine CarPlay footage? | **One short clip**, tested separately: 98 frames from an iPhone 7 through a CPC200-CCPA adapter ([below](#real-carplay-recording)). The report itself is synthetic only |

**What it proved:** the `c64avc` reference path agrees with FFmpeg on these
synthetic High/CABAC streams.
**What it did not prove:** H.264-spec conformance independently; behaviour on a
real iPhone encoder's output; or real-time speed on the DM642 (host decode only).

## Current harness

The one-off run is now a reproducible harness in [`harness/`](../harness/): it
builds `c64avc` at a pinned revision (fetched, not vendored), generates a fixture
matrix, decodes with both `c64avc` and FFmpeg, compares byte-for-byte, and writes
a JSON report. See [harness/README.md](../harness/README.md) to run it.

## Latest full-matrix result

24 fixtures — content {static, motion, nav-scroll, scenecut} × profile {High,
Baseline} × {15, 25, 30 fps}, 800×480, no B-frames, on Darwin arm64:

| Outcome | Count | Meaning |
|---|---|---|
| **pass** | 12 | every High/CABAC fixture decoded **byte-exact** vs FFmpeg, 0 errors |
| **unsupported** | 12 | every Baseline fixture — see finding below |
| **fail** | 0 | — |

Host decode speed on the passing fixtures was ~460–780 fps — **host hardware,
not the DM642**; it does not imply the target can keep up (see
[compatibility matrix](compatibility-matrix.md)).

## Finding: `c64avc` decodes CABAC/High only, not Baseline

On a Baseline (CAVLC) stream, `c64avc` parses the SPS (`profile=66`) but then
returns errors on the PPS (`rc=-4`) and on every slice (`rc=-6`): it has no CAVLC
path. Consequences:

- It is suited to CarPlay, where the iPhone sends High/CABAC.
- It **cannot** replace the factory Baseline decoder; the stock firmware keeps
  that job.
- Any fallback that assumes one decoder for both profiles is wrong.

## Real CarPlay recording

30 December 2026. `4shmedia` attached `video046-iphone7.zip` to
[bmw-cic-androidauto PR 20](https://github.com/josemalm32/bmw-cic-androidauto/pull/20):
an iPhone 7 through a CPC200-CCPA adapter. The clip is not stored in this repository.

| Check | Result |
|---|---|
| File (`.h264`) SHA-256 | `6185a6bfb510794fe3eec8ce4a9522070d28c0d9bb0a6ced00c7228fc73ad9e9` |
| Format | High, level 3.1, 800×480, CABAC, 8×8 transform on |
| Frames | 98: 2 I and 96 P, no B-frames, up to 4 reference frames |
| Colour | Full range (`yuvj420p`, SMPTE 170M) |
| Frame size | 12.7 KB average, 48.8 KB largest |
| `c64avc` against FFmpeg | **98 of 98 frames byte-exact, 0 errors** |

- The stream stays inside what `c64avc` supports.
- Full-range colour matters for the Audi output code: treating it as limited range gives
  wrong contrast.
- The clip is a black start followed by the CarPlay home screen. It says nothing about
  speed on the DM642.

Repeat it with `harness/build/decval clip.h264 out.nv12` and compare with
`ffmpeg -i clip.h264 -fps_mode passthrough -f rawvideo -pix_fmt nv12 ref.nv12`.

## Still not done (honest)

- Only one real CarPlay clip decoded: no maps, scrolling, video or other iPhone model.
- No DM642 timing (needs the TI cycle-accurate simulator — port-plan Stage 5).
- Nothing run on a head unit.
