# OpenMMI 3G+

Research into native Apple CarPlay — and later a Hybrid dashboard and custom media screens — on the **Audi MMI 3G+** head unit. The test target is a late-2013 **Audi A6 C7 Hybrid** running `HN+R_EU_AU_P0614_2`.

> [!WARNING]
> **Research only. There is nothing here to install.** The CarPlay engine has never run on a head unit, and we found no public report of CarPlay working on `P0614_2`. (The read-only SD-card scripts in [card/](card/) *have* run on the target car — that is how the firmware below was extracted — but they only copy data off the unit; they install nothing.) Treat every address and claim as unverified until it is checked on real hardware.

## Contents

- [The platform](#the-platform)
- [The goal](#the-goal)
- [Where things stand](#where-things-stand-23-december-2026)
- [The core blocker: H.264 profile](#the-core-blocker-h264-profile)
- [Reproducible validation](#reproducible-validation)
- [Getting the firmware off the unit](#getting-the-firmware-off-the-unit)
- [The approach](#the-approach)
- [Repository layout](#repository-layout)
- [Ground rules](#ground-rules)
- [References and sources](#references-and-sources)
- [Licence](#licence)

## The platform

| Part | Detail |
|---|---|
| Head unit | Audi MMI 3G+ (Harman Becker), `HN+R` train (A6/A7/A8/Q3) |
| OS | QNX 6.3.2 (Neutrino) |
| Main CPU | Renesas SH7785 / SH-4A, little-endian |
| Video DSP | Texas Instruments DM642 (PCI `104c:9065`) |
| GPU | NVIDIA NV18-class |
| Screen | 800 × 480 |
| Test firmware | `HN+R_EU_AU_P0614_2` |
| Reference firmware | `P1001` — most published reversing was done here; **every P1001 fact must be re-confirmed on P0614_2** |

The closest sibling platform is the **BMW CIC HIGH**: same QNX 6.3.2, same SH4 class, same DM642 video DSP. CarPlay retrofits are reported working on BMW CIC, which is why BMW code is the natural place to borrow decoder work from — though it is bound to BMW firmware addresses and is not directly portable.

## The goal

1. **Native wired Apple CarPlay** on a 3G+ unit (top goal).
2. Later: a Hybrid-specific dashboard and custom media screens.

Wired CarPlay over USB is, in protocol terms, usbmux/lockdown + iAP2 + CDC-NCM + IPv6 + AirPlay, carrying an H.264 video stream, gated by Apple MFi authentication. The two hard parts on this hardware are the **video decoder** and **authentication**.

## Where things stand (23 December 2026)

| Question | Answer | Basis |
|---|---|---|
| Can a 3G+ show CarPlay at all? | One project reports a live, laggy picture on a 2014 S5 (K0742) | Upstream report |
| Can closely related hardware run it well? | Several BMW CIC owners report working CarPlay; others report hangs and call echo | Upstream reports |
| Can a 3G+ show full-width 800×480 at ~30 fps? | Yes, on an A6 C7 with P1001, using Baseline video from Android Auto | Upstream report |
| What blocks smooth CarPlay video? | The iPhone sends H.264 **High Profile**; the stock P1001 player accepts **Baseline only** | Upstream findings, combined here |
| Is the High Profile decoder path even correct? | The BMW `c64avc` portable-C reference decodes synthetic 800×480 High/CABAC and one real 98-frame iPhone CarPlay clip **byte-exact** vs FFmpeg; it is **CABAC-only** (no Baseline) | This project — [harness](harness/), [validation](docs/validation.md) |
| Does any of it work on P0614_2? | **Unknown** | No evidence found |

## The core blocker: H.264 profile

An iPhone's CarPlay video is **H.264 High Profile** with CABAC entropy coding (observed as `profile=100 level=30` in an S5 capture). The stock 3G+ video player (`io-media-nvidia`, the P1001 build) accepts **Baseline profile only**, up to 720×576, with no DSP scaler. High Profile data reaches the decoder but fails at video setup — which matches the RX-series logs where High Profile gets in but never renders.

So the smooth-video problem reduces to: **get a High Profile decoder running on this hardware.** The DM642 video DSP is the same part BMW CIC uses, and BMW's `c64avc` is a High Profile (CABAC, I+P, no B-slices) decoder written for exactly that DSP. Its portable-C reference path has been validated off-car here (450 frames of 800×480 High/CABAC, byte-identical to FFmpeg); what is **not** proven is real-time speed on the DM642, which needs the TI emulator stage.

## Reproducible validation

The decoder claim is backed by a reproducible, offline harness in [`harness/`](harness/).
It fetches `c64avc` at a pinned revision (never vendored), generates a synthetic
H.264 fixture matrix with FFmpeg, decodes each with both `c64avc` and FFmpeg, and
compares byte-for-byte into a JSON report.

```sh
sh harness/build.sh && python3 harness/validate.py        # full matrix
```

Latest full run (24 fixtures: static/motion/nav-scroll/scenecut × High/Baseline ×
15/25/30 fps, 800×480): **12 High/CABAC fixtures byte-exact vs FFmpeg, 0 failures,
12 Baseline marked unsupported** (`c64avc` has no CAVLC path). What this does and
does not prove — and why host decode speed is **not** DM642 real-time — is in
[docs/validation.md](docs/validation.md). The P0614_2-vs-P1001 gaps and the
legitimate TI cycle-accurate-simulator route are in
[docs/compatibility-matrix.md](docs/compatibility-matrix.md).

CI (`.github/workflows/ci.yml`) runs the spike self-test, the firmware-inventory
self-test, and a decoder smoke test on every push.

## Getting the firmware off the unit

Most published reversing targets `P1001`. The decoder work on `P0614_2` needs that unit's own binaries — primarily `io-media-nvidia`, `/etc/NvDspCodecs.elf`, and the codec tasks. **This has been done:** on 2026-12-30 the SD-card route below pulled those binaries and a full flash image off the target car. The route is well established on MMI 3G-family units and needs no soldering or (for most steps) a diagnostic tool.

**How it works.** Every MMI 3G-family unit runs a background process, `proc_scriptlauncher`, that watches the SD slots. When a card is inserted into an already-running unit, it looks for an XOR-encoded launcher script, `copie_scr.sh`, and runs it **as root**. A card can therefore copy files out of the unit's flash and back onto the card.

**The tool.** [MMI3G-Toolkit](https://github.com/nbradford/MMI3G-Toolkit) (MIT) is a modular SD-card toolkit with a browser web app and a Python builder. Relevant modules:

| Module | What it dumps |
|---|---|
| `system-info` | A full report of the unit to the card: identity/variant, persistence, nav DB, network, processes, logs |
| `jvm-extract` | The J9 JVM and the HMI UI framework |
| `gemmi-dump` | The Google Earth binaries |
| `usb-net` / `wifi-sta` | Not a dump — brings up networking for a **root telnet shell**, from which you can `tar` any filesystem and pull it over the network |

The toolkit's own dump modules each grab a specific area and it has no one-click "image the whole flash" module. This repository provides that directly: [tools/car_card.py](tools/car_card.py) builds read-only cards — a decoder-file copy, a full raw-flash backup, and a full filesystem extraction — reusing the toolkit's documented `copie_scr.sh` XOR encoding. **These have run on the target car** (2026-12-30): the copy card returned the decoder binaries (`copied=8 failed=0`) and the full card returned the 128 MB NOR image plus the flash partitions, which is how we unpacked `ifs-root` and confirmed there is no onboard Apple chip. See [backup-and-recovery.md](docs/backup-and-recovery.md). (Other routes exist — a **root telnet shell** via `usb-net`/`wifi-sta` then `tar`, or the toolkit's host-side `inflate_ifs.py` against a PC-side update `MU` image — but the cards here are the proven path for this unit.)

**Procedure, in brief:** quality Class-10 SDHC card (≤32 GB) formatted FAT32 → build a card with `python3 tools/car_card.py build` (or `build-backup` / `build-full`) and run `car_card.py check` on it first → boot the MMI fully (~3 min) then insert into slot 1 (`/fs/sd0`; a card already in at startup will not run) → wait for the `DONE.txt` the script writes last → remove → `car_card.py verify` at the desk. None of this needs an engineering menu. Sources disagree on the key combinations; see [the risk assessment](docs/car-test-risk-assessment.md#engineering-menus).

> [!CAUTION]
> A full dump pulls **secrets**: VIN, Wi-Fi/Bluetooth keys, Audi Connect credentials, SIM and MAC addresses all live in that flash. The toolkit's "Check card" tab flags those files and can strip them. **Never commit a raw dump or an unredacted `system-info` report to this repository** (see [Ground rules](#ground-rules)). Firmware **flashing** — a different set of tools (`repack_ifs.py` → `verify_ifs.py` → `mu_crc_patcher.py`) — is where bricking lives; stay away from it until a spare unit and a tested recovery card exist.

## The approach

1. **Decoder** — wrap the BMW `c64avc` High Profile core in a new Audi-specific layer. See [decoder-port-plan.md](docs/decoder-port-plan.md).
2. **Getting code onto the DSP safely** — the 3G+ reloads its DSP firmware from flash at every boot, so as long as nothing persistent is written, a power-cycle should restore the factory image (not yet proven on P0614_2). The load/restore discipline, a risk ladder (L0–L4) and a recovery ladder (Tier 0–3) are in [dsp-load-and-recovery.md](docs/dsp-load-and-recovery.md).
3. **Authentication** — out of scope for this repository; no accessory identity is supplied, requested, or linked here (see [Ground rules](#ground-rules)).

## Repository layout

| Path | What it is |
|---|---|
| [docs/findings.md](docs/findings.md) | Evidence, routes, corrections and pinned upstream sources |
| [docs/carplay-file-map.md](docs/carplay-file-map.md) | Which public files do what for CarPlay, their licences, and the order of work |
| [docs/carplay-build.md](docs/carplay-build.md) | Study of the working reference ports and the plan to build a cleaner, reliable cable-CarPlay stack for the A6 |
| [cpl/](cpl/) | Cable-only CarPlay engine, host-tested: USB/usbmux/NCM framing, lockdown + its RSA pairing, iAP2 + MFi auth, AirPlay SRP/Curve25519 pairing, the control-channel cipher, RTSP, and a no-OpenSSL DER cert parser. No Apple identity is stored here. See [cpl/README.md](cpl/README.md) |
| [docs/oncar-bringup.md](docs/oncar-bringup.md) | Handover for taking the host-tested cpl/ stack to the unit: what is verified off-car, the on-car pieces still needing the QNX SDK + the car, and the phase-by-phase test procedure |
| [docs/decoder-port-plan.md](docs/decoder-port-plan.md) | How a High Profile decoder could reach the 3G+ video chip |
| [docs/dsp-load-and-recovery.md](docs/dsp-load-and-recovery.md) | Getting code onto the DSP while writing nothing persistent |
| [docs/car-test-risk-assessment.md](docs/car-test-risk-assessment.md) | Risks, failsafe and go/no-go gates for testing in a car |
| [docs/backup-and-recovery.md](docs/backup-and-recovery.md) | Full flash backup, and what it would take to restore a unit that will not start |
| [card/](card/), [tools/car_card.py](tools/car_card.py) | Read-only SD cards — decoder-file copy, full raw-flash backup, full filesystem extraction: build, check, verify. Run on the target car 2026-12-30 (copy + full dump succeeded) |
| [tools/make_test_clips.py](tools/make_test_clips.py) | Six clips that show which H.264 features the factory decoder accepts |
| [docs/validation.md](docs/validation.md) | What the decoder validation has and has not proven |
| [docs/compatibility-matrix.md](docs/compatibility-matrix.md) | P0614_2 vs P1001, unknowns marked; TI simulator route |
| [docs/handbook.md](docs/handbook.md) | The original project handbook, revision 1.0 (redacted) |
| [harness/](harness/) | Reproducible host-side decoder validation (fixtures + FFmpeg comparison) |
| [tools/fw_inventory.py](tools/fw_inventory.py) | Read-only inventory of an extracted firmware dir (secrets flagged, never read) |
| [prototype/index.html](prototype/index.html) | Clickable 800×480 mock-up of a redesigned home menu: a 3D car from [car.js](prototype/car.js) (a simple stand-in; the detailed A6 model is not included), energy flow, eight home styles (two with a Home tab whose three read-outs you choose, a cabin view for phone and sound, and a race track in Dynamic), icons that dim when idle, an optional number plate and quick settings as a wheel of widgets (simulated data; not running on an MMI). The two Drive styles and the Stuttgart navigation view follow real streets, with three map views: [map.js](prototype/map.js), made by [make_map.py](prototype/make_map.py), holds map data © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright) under the ODbL, not this repository's licence. [sight_test.html](prototype/sight_test.html) checks that no building ever covers the car |
| [spike/](spike/) | A throwaway USB-framing parser tested on simulated data |
| [.github/workflows/ci.yml](.github/workflows/ci.yml) | CI: spike, inventory and decoder self-tests |

## Ground rules

- **No Apple credentials.** CarPlay needs an authorised accessory identity. This project does not supply, request, link to or help extract one. Do not post keys or certificates in issues.
- **No firmware, dumps or carved binaries in this repository.** Extracting your *own* unit's firmware for your *own* analysis is your business (see [Getting the firmware off the unit](#getting-the-firmware-off-the-unit)); committing it here is not. `.gitignore` blocks the usual image/binary extensions as a backstop, not a licence to try.
- **No VINs, serial numbers, pairing records or raw logs** in issues or commits.
- **Parked or bench testing only.** The reversing camera and warnings always take priority.
- Always say whether a result is **reported by others**, **seen on a bench**, or **seen in a car**.

## References and sources

Pinned revisions and exact file paths are in [docs/findings.md](docs/findings.md). Links below are to the projects as a whole.

**Decoder and sibling platform**
- [bmw-cic-mmi](https://github.com/wdijahah/bmw-cic-mmi) — BMW CIC MMI work, including the `c64avc` H.264 High Profile decoder for the DM642 (GPL-3.0; the `cpl/src/dsp` subtree is PolyForm Noncommercial — noted, not used)
- [audi-MMI-tools](https://github.com/rivit98/audi-MMI-tools) — Audi MMI 3G+ reversing notes and an SH4/QNX cross-toolchain (source of the P1001 facts)

**Audi 3G+ CarPlay lineage**
- [audi-mmi3g-research](https://github.com/johnsonliu51/audi-mmi3g-research) — the K0742 S5 CarPlay experiment (live, laggy picture)
- [audi-a8-d4-mmi3gp-carplay-k0942](https://github.com/lkusinski/audi-a8-d4-mmi3gp-carplay-k0942) — sibling A8 D4 port: pairing/TLS/carkit reached, blocked on QNX USB stalls; detailed USB-reliability findings
- [mmi3gp-carplay](https://github.com/Ervins29/mmi3gp-carplay) — a GPL-3.0 wired-CarPlay scaffold for the 3G+
- [mmi3g-endgame](https://github.com/rtammekivi/mmi3g-endgame) — working Android Auto and a documented serial recovery on the 3G **High**; it does not support the 3G+

**Firmware extraction and on-unit access**
- [MMI3G-Toolkit](https://github.com/nbradford/MMI3G-Toolkit) — modular SD-card toolkit (dump modules, networking, host-side firmware extractors); MIT. Active forks include [nirvananils](https://github.com/nirvananils/MMI3G-Toolkit) and [chundla](https://github.com/chundla/MMI3G-Toolkit)
- [DrGER2/MMI3GP-LAN-Setup](https://github.com/DrGER2/MMI3GP-LAN-Setup) — the LAN/telnet access lineage `usb-net` builds on
- [chundla/mmi3g-wifi-sta](https://github.com/chundla/mmi3g-wifi-sta) — the Wi-Fi station driver `wifi-sta` started from
- [vag-coding.net: Audi Red Engineering menu](https://www.vag-coding.net/tutorials-information/access-the-audi-red-engineering-menu/) — engineering-menu access reference

**CarPlay protocol and adapters**
- [node-CarPlay](https://github.com/rhysmorgan134/node-CarPlay) — a CarPlay dongle host stack (MIT), useful as a protocol reference
- [CPC200-CCPA_resources](https://github.com/lvalen91/CPC200-CCPA_resources) — notes on the Carlinkit CPC200-CCPA adapter, its genuine Apple MFi coprocessor and its SPS/IDR streaming behaviour

Apple, CarPlay, Audi and BMW are trademarks of their owners. This project is not affiliated with, authorised by, or endorsed by any of them. Links are provided for research reference; this project does not redistribute their code.

## Licence

[GPL-3.0](LICENSE) for the original text and code in this repository. No third-party source code is included.

**Intent (not a licence term):** this project is free for everyone and built in a non-commercial spirit — please don't sell it or build a paid product on it. GPL-3.0 already backs that up: anyone who distributes this code, for money or not, must pass on the complete source under GPL-3.0 and may not stop others from sharing it freely, so no one can take it closed and profit from it. It is licensed GPL-3.0 (not a non-commercial licence) because it is built on GPL-3.0 upstreams, which GPL requires us to keep under the same terms. If you paid for this software, you were overcharged for something that is free.
