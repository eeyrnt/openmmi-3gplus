# Port plan: H.264 High Profile on the 3G+ DM642

**Status:** desk plan, 23 December 2026. Nothing here has been built or run on a head unit.

**Goal:** decode the iPhone's High Profile video on the 3G+ DSP at 800×480, at 25 fps or better, without writing to flash.

**Approach:** reuse the `c64avc` decoder core from [bmw-cic-mmi](https://github.com/wdijahah/bmw-cic-mmi/tree/0c9c3b160d7c8b5ddc32083ad2b8d2b08844048f/com/c64avc) (GPL-3.0) and write a new Audi-specific layer around it.

Audi facts below come from [audi-MMI-tools](https://github.com/rivit98/audi-MMI-tools/tree/bb98d0d04b5a481b38012024b728e05312bf0fb3/docs) and describe **P1001 only**. Every one must be checked again on P0614_2.

Decoder validation status is tracked in [validation.md](validation.md); the P0614_2-vs-P1001 gaps and the TI cycle-accurate-simulator route for Stage 5 are in [compatibility-matrix.md](compatibility-matrix.md).

## 1. Check first: is a port needed?

The P1001 DSP firmware is reported to contain a task named `TSK_H264MP` beside its Baseline decoder. The name suggests Main Profile support, but proves nothing. The media player rejects Main and High before they reach the DSP.

Before porting, inspect a lawfully obtained `NvDspCodecs.elf` for:

- code that uses `TSK_H264MP`, rather than just its name
- CABAC entropy decoding, needed by typical Main and High streams
- the 8×8 transform, which High adds

If all three exist, investigate the factory decoder. If not, continue below.

## 2. How the two systems differ

| | BMW CIC | Audi 3G+ (P1001) |
|---|---|---|
| Video DSP | TI DM642 | TI DM642 |
| Firmware file | `dvd_dm642.bin` | `/etc/NvDspCodecs.elf` |
| Loading | A patched image is linked in RAM and the DSP restarted | `NvElfLoader` loads it once at boot; no reload method known |
| Decoder interface | XDAIS / IVIDDEC function table | TI C64x codecs; exact call interface not documented in our sources |
| Media host | BMW `vdd` | `io-media-nvidia` |
| Output | Written over PCI to video memory | DSP video port, then GPU capture, then a screen layer |
| Picture width | 800 handled by the project | 720 by default; 800 shown with RAM changes |

**The loading and calling methods are the largest gaps, not the decoding itself.**

## 3. Link-by-link map

The core talks to BMW firmware through `shim.c`, `rgbout.c`, `pcim.c`, `clkpub.c` and one address header per firmware image.

| BMW link | Purpose | Audi equivalent | State |
|---|---|---|---|
| `SHIM_CAL_TABLE_ADDR` | Replaces the decoder's function table | Entry points of `IS_H264_BP_Dec_C64x` | **Unknown**, find by static analysis |
| `SHIM_IDMA2_TABLE_ADDR` | DMA channel requests | Codec's DMA interface, if any | Unknown |
| Stream type at `+0xf0` | Marks an H.264 instance | Codec creation parameters | Unknown |
| One NAL unit per call | Feeds compressed data | How the DSP task receives data | Unknown |
| `IMG_CACHE_*` | Keeps caches consistent | DSP cache routines, or direct register use | Same chip; addresses unknown |
| `IMG_SEM_*`, `IMG_TSK_CREATE`, `IMG_HWI_*` | DSP/BIOS services | Same class of service, if DSP/BIOS is present | Unknown |
| `IMG_HTIME`, `IMG_AVS_*` | Timing and audio sync | Factory player clock | Unknown |
| `IMG_PCI_*`, `rgbout.c` | Writes pictures to BMW video memory | **Drop:** use the Audi video port path | Path reported working on P1001 |
| `yuvpack`, `hscale` | Format conversion and scaling | Probably unnecessary with the video port | Inference |
| `IMG_MPEG2_OV*` | Borrows memory from MPEG-2 code | Audi internal memory layout | Unknown |
| `dspload` | Installs the modified DSP image | New loader | **Unknown and high risk** |

`dspload` is under PolyForm Noncommercial terms. Do not copy it into this GPL project.

## 4. Design choices

### Output: keep the Audi video path

Have the decoder write pictures into the frame buffers the factory decoder already uses. On P1001 those frames are reported to reach the screen at 800×480 and about 30 fps after RAM changes. This avoids porting BMW's picture transfer code.

One known limit: the capture stage squeezes 800 columns into 720, so fine detail is slightly reduced.

### Input: two candidates

| | A. Through the factory player | B. Directly to the DSP |
|---|---|---|
| Method | Serve a live stream to `io-media-nvidia` | Use the DSP driver directly |
| Advantage | Reuses timing, buffering and display | Avoids the profile check |
| Problem | Rejects High Profile | Interface is largely undocumented |

**Try A first.** It would need the profile check handled in RAM, but only once the replacement decoder is in place. Whether that check is separate from the rest of player setup is unknown.

### Loading: RAM only

The A6 project reports reading and writing DSP memory over PCI while the unit runs, then restoring it. See [DSP load and recovery](dsp-load-and-recovery.md) for the full read-save-verify-restore procedure, the risk ladder and the recovery tiers. That covered a few words. A whole decoder needs about 1.1 MB in BMW's layout, plus working memory, so this is a much larger step.

Requirements before any write:

1. the DSP is idle and the original contents have been read and saved
2. the memory is proven unused, including while the radio plays
3. new code is written and verified before any entry point changes
4. stale instruction-cache lines are invalidated
5. every changed word can be restored on exit

## 5. Resource budget

| Resource | Known | To establish |
|---|---|---|
| Picture size | 800 × 480 × 1.5 = 576,000 bytes | — |
| Four references plus the current picture | 2,880,000 bytes, about 2.75 MiB | Reference count the iPhone really uses |
| BMW working area | 11.75 MiB, sized for wider pictures | Smaller size for 800×480 |
| BMW code region | 1,101,600 bytes | Free region on Audi |
| BMW internal memory | Uses `0x500–0xfcff`, `0xfe00–0x169ff` and `0x1ce00–0x285ff` | Audi's map, including audio tasks |
| Macroblock rate | 1,500 × 25 = 37,500/s; 45,000/s at 30 fps | High Profile decode time on target |

The factory DSP is reported to manage 45,000 macroblocks/s with **Baseline**. High Profile costs more, so this does not prove that `c64avc` will keep up.

`c64avc` does not support B-frames, and decodes **CABAC/High only** — it has no CAVLC/Baseline path ([validation.md](validation.md)). A real iPhone 7 clip is High/CABAC with no B-frames and up to 4 references ([validation.md](validation.md#real-carplay-recording)).

## 6. Stages

| Stage | Work | Pass condition | Needs |
|---|---|---|---|
| 0 | Compare P0614_2 with P1001: media player, DSP firmware, GPU driver and display service | Every file matched, or every difference listed | Lawfully obtained P0614_2 files |
| 1 | Complete the section 1 check | Written yes or no, with code evidence | Stage 0 files |
| 2 | Capture a real CarPlay stream from an adapter on a computer | Profile, level, size, reference count and B-frame use recorded | Adapter and iPhone |
| 3 | Build the `c64avc` PC version and decode that stream | Every frame matches FFmpeg | Stage 2 capture |
| 4 | Map the Audi decoder interface and DSP memory | No unknown left in section 3 that the chosen design uses | Stage 0 files |
| 5 | Build the DSP code and test it in a C64x emulator | Correct frames, no writes outside its regions | TI C6000 tools 7.4.24 |
| 6 | Bench: read-only memory survey | Regions stay unused for 30 minutes with radio and media active | **Spare 3G+** |
| 7 | Bench: load and restore without redirecting the decoder | Memory identical afterwards; factory media still works | Recovery method proven |
| 8 | Bench: decode a recorded High Profile clip | 10 minutes at 25 fps or better, no growing delay | Stage 7 pass |
| 9 | Bench: live CarPlay | Correct picture, clean exit and camera priority | Stage 8 pass |
| 10 | Vehicle, parked | Separate written decision | All earlier stages |

Stages 0–5 need no head unit. Stages 2 and 3 can start without the P0614_2 files.

Never publish the Stage 2 capture: it may show personal information.

## 7. Stop rules

Stop and return to desk work if:

- any file differs from the version an address was found on
- the unit freezes, restarts or loses audio
- original memory cannot be restored exactly
- the reversing camera or a warning is delayed or hidden
- there is no tested recovery method

Every address set must be locked to exact file hashes and **refuse to run** on any mismatch.

## 8. Fallback

If the DSP route fails, use software decoding at a lower frame rate. The S5 project reports a live picture this way, with lag. The A6 project measured fast Baseline decoding on the main processor but only about 5 fps to the screen by its method, so the display path must be compared before relying on this.

## 9. Next actions

1. Record a real adapter stream (stage 2): **a published iPhone 7 clip covers the first pass**; a longer capture with maps and scrolling is still needed.
2. Validate `c64avc` on a computer (stage 3): **done for synthetic High/CABAC and for one real 98-frame CarPlay clip** ([validation.md](validation.md#real-carplay-recording)).
3. Obtain P0614_2 files lawfully (stage 0).
4. Find a spare 3G+ and a proven recovery method before stage 6.
