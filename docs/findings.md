# Findings

Reviewed 23 December 2026 by reading public repositories. **Results described as upstream were not reproduced here.**

## Evidence labels

- **Upstream report:** the linked project says it observed this.
- **Checked here:** run by this project, on a computer only.
- **Inference:** our conclusion from the evidence, not yet tested.

## Update — 31 December 2026 (on-car data and a chosen approach)

New since the 23 December review below, from running our own card on the car and
from a deep read of two sibling MMI 3G+ CarPlay ports plus the BMW CIC project.

**We pulled our own flash dump.** The read-only backup card ran on the A6 on
30 December: a full 128 MB image, captured and verified (both reads matched, both
boot images complete), kept offline and never committed. **No onboard Apple
authentication coprocessor is present**, so cable CarPlay here must use an
owner-supplied MFi identity (the file-backed signer), not a car chip.

**The method is proven on the hardware; the current blocker is USB, not protocol.**

- **johnsonliu51 / RX22 (K0742 S5):** a live CarPlay picture on the factory
  screen — pairing, lockdown, TLS, carkit, NCM and software-decoded video all
  reached (laggy, low-res; app navigation beyond Home/Maps unresolved).
- **lkusinski / K0942 (A8 D4):** pairing + Trust solved; `StartSession` → TLS →
  `StartService com.apple.carkit.service` → carkit connect all reached. Blocked
  before a full session by **QNX `libusbdi` bulk-OUT stalls** (random 0.5–45 s
  NAKs). This is the live problem others are working now.
- **BMW CIC (`bmw-cic-mmi`) is the USB-recovery reference:** submit all bulk URBs
  with `USBD_TIME_INFINITY` and enforce timeouts in user space; keep bulk IN
  submitted across read timeouts; on OUT timeout `usbd_abort_pipe()` and wait;
  mark the link dead after ~4.5 s with no IN; recover by cycling EHCI port power
  (ISP1561 class, as on our A6 — confirm) with an io-usb restart fallback; write
  the carkit stream in ≤256-byte pieces; gate NCM bulk OUT on `NETWORK_CONNECTION`
  + `CONNECTION_SPEED_CHANGE`; keep NCM bulk IN ≤16384 (32768 crashes io-usb).

**Pairing is two separate steps, not a choice between lineages** (clarified on a
closer read of the ports). Lockdown pairing uses an **RSA/X.509 pair-record**
built from the iPhone `DevicePublicKey` — the "Trust" prompt, gating
`StartSession` — and we have ported that crypto host-side
([carplay-build.md](carplay-build.md); `cpl/lockdown_pair_record.c`, OpenSSL).
The AirPlay layer then adds its **own** pairing, **SRP6a + Curve25519/Ed25519
(Monocypher)**, at the carkit/AirPlay step to derive the screen-stream keys. Both
are needed; they sit at different layers.

**Chosen approach:** study the working ports, keep Apple's wire protocol exactly,
and author a cleaner, more reliable stack for the A6 — baseline behaviour from
RX22, USB reliability from the BMW recipe, and our own H.264/DM642 decoder and
read-only SD installer as the edge. The full plan, the keep-exact protocol facts
and the module order are in [carplay-build.md](carplay-build.md).

---

The sections below are the original 23 December review.

## 1. CarPlay has been reported on a 3G+

[audi-mmi3g-research][s5] targets a 2014 Audi S5 (B8.5) on `HN+_CN_AU3G_K0742`, using the factory AMI port and screen.

| Part | Upstream status |
|---|---|
| iPhone pairing and accessory authentication | Working in the vehicle |
| Live picture | Full screen, with lag and poor detail. Home and Apple Maps were visible |
| Selecting other apps | No visible response |
| Wired audio and revised knob control | Passed offline only |
| Factory video player for CarPlay | Built, not confirmed in the vehicle |
| Fresh installation on a stock unit | Not available |

It needs an accessory certificate and private key that it does not supply.

## 2. BMW CIC is the closest working relative

[bmw-cic-mmi][bmw] runs CarPlay on the BMW CIC HIGH (Professional). Like the 3G+, it uses QNX 6.3.2, an SH-4 processor and a TI DM642 video DSP.

A [community compatibility list][bmwlist] records positive owner reports for the 2010 and 2012 F10, an F30 and others. It also records USB hangs, dropouts and call echo. NBT and NBT EVO are different platforms and are not evidence for this one.

Approximate source size at the pinned revision, counting `.c`, `.h`, `.cpp` and `.asm` lines:

| Part | Lines | Expected reuse (inference) |
|---|---:|---|
| CarPlay session, iAP2, wired link and networking | 24,000 | Mostly portable |
| `c64avc` decoder core | 25,000 | Good candidate |
| BMW screen, plugin, audio source, DSP tools and decoder shim | 41,000 | Replace or adapt |

**The BMW installer must never be used on an Audi.** It is tied to exact BMW firmware builds.

## 3. Video is the main technical problem

- The S5 project logged `profile=100 level=30` from the iPhone: High Profile, level 3.0.
- [audi-MMI-tools][a6] found that the P1001 media player rejects Main, High and Extended profiles.
- The same project shows Android Auto at 800×480 and about 30 fps by changing values in RAM. That stream is Baseline, and the changes are specific to P1001.

**Inference:** sending CarPlay video to an unmodified factory player is likely to fail on the profile check. Software decoding gives a picture, but the S5 project reports lag. A High Profile decoder on the DM642 is the most promising route to smooth video. See the [port plan](decoder-port-plan.md).

## 4. Two ways to handle Apple's authentication

| | Hidden USB adapter | No extra hardware |
|---|---|---|
| Authentication | Inside the adapter. The CPC200-CCPA is [documented][ccpa] as carrying a genuine Apple chip | Needs an authorised identity on the head unit |
| Head unit's work | USB messages, video, sound and controls | All of that, plus the full CarPlay receiver |
| Reported on a 3G+ | None found | S5 project |
| Video | Forwarded unchanged, so High Profile still has to be decoded | Same problem |

Apple's MFi Program is [aimed at companies][mfi] making accessories. Some public projects use identities recovered from other products' firmware. This project does not.

**Working recommendation:** test the adapter route first. No route has been chosen.

## 5. Sound and controls

[mmi3g-endgame][endgame] reports 48 kHz audio, knob control and cluster directions for Android Auto on the older MMI 3G High. It does not support the 3G+, but it is a useful reference for features still unfinished in the A6 project.

## 6. Checked here: adapter message framing

The [spike](../spike/) parses the adapter's message format in portable C. With a **simulated** 800×480 High Profile stream it recovered all 300 frames byte for byte at four transfer sizes, and after eight bytes of leading garbage.

It does not test a real adapter, an iPhone, QNX, or decoding speed on the head unit.

The S5 project's own host tests were not successfully run here: our build command was wrong and nothing compiled. That says nothing about the project's code.

## 7. Corrections to the handbook

| Handbook 1.0 | Correction |
|---|---|
| CarPlay receiver access and transport unresolved | Transport has been reported working on K0742. Authorised identity remains unresolved |
| Early Android Auto limits | On P1001, full-width video, reversing-camera priority and car GPS are now reported working. Sound, microphone and knob control are not finished |
| Sources 5 and 6, MMI3G-Toolkit | The original owner/name 404s, but the toolkit is live as [active forks][toolkit] (read 24 December 2026). It dumps unit state and binaries to SD and extracts firmware images on a PC — see [Getting the firmware off the unit](../README.md#getting-the-firmware-off-the-unit) |
| MIB2 as the main CarPlay reference | BMW CIC and the S5 project are much closer |

## 8. Biggest unknowns

1. Which `io-media-nvidia` and `NvDspCodecs.elf` builds does P0614_2 contain?
2. Does the AMI port on this car carry USB data for a phone or adapter?
3. Is there enough free DSP memory and time for a High Profile decoder alongside factory audio?
4. Is there a proven way to recover this unit after a failed test?

## Sources

| Project | Revision reviewed | Licence |
|---|---|---|
| [johnsonliu51/audi-mmi3g-research][s5] | `21710095c1a836b0023ea5a8d5200fdd985f87ab` | GPL-3.0 |
| [rivit98/audi-MMI-tools][a6] | `bb98d0d04b5a481b38012024b728e05312bf0fb3`; licence and files again at `211efc4c33d6bd0b7eb691abdad26392b4d75511` | MIT since 28 December 2026 |
| [wdijahah/bmw-cic-mmi][bmw] | `0c9c3b160d7c8b5ddc32083ad2b8d2b08844048f` | Per directory: `cpl` and `c64avc` GPL-3.0; `cpl/src/dsp` PolyForm Noncommercial |
| [Ervins29/mmi3gp-carplay][ervins] | `1759b586d01e3cf5f6f071bd11ee635c5384a576` | GPL-3.0, scaffold only |
| [rtammekivi/mmi3g-endgame][endgame] | `6f4261b212266062c178f138b53cc69ba85925cf` | No licence file found; README and feature list read only |
| [lvalen91/CPC200-CCPA_resources][ccpa] | `e7635b81c5e383a496c2caf6145ac0821e7854f9` | MIT, with GPL-3.0 parts |
| [rhysmorgan134/node-CarPlay][node] | `670f19eda2a0b0047a5a538b9602b263f442433a` | MIT |
| [dommett/bmw-cic-carplay][bmwlist] | Read 23 December 2026 | See repository |
| [nbradford/MMI3G-Toolkit][toolkit] | Read 24 December 2026 | MIT |
| [DrGER2/MMI3GP-LAN-Setup][lan] | Read 24 December 2026 | See repository |
| [chundla/mmi3g-wifi-sta][wifista] | Read 24 December 2026 | See repository |

[s5]: https://github.com/johnsonliu51/audi-mmi3g-research
[a6]: https://github.com/rivit98/audi-MMI-tools
[bmw]: https://github.com/wdijahah/bmw-cic-mmi
[bmwlist]: https://github.com/dommett/bmw-cic-carplay/blob/main/docs/COMPATIBILITY.md
[ervins]: https://github.com/Ervins29/mmi3gp-carplay
[endgame]: https://github.com/rtammekivi/mmi3g-endgame
[ccpa]: https://github.com/lvalen91/CPC200-CCPA_resources
[node]: https://github.com/rhysmorgan134/node-CarPlay
[toolkit]: https://github.com/nbradford/MMI3G-Toolkit
[lan]: https://github.com/DrGER2/MMI3GP-LAN-Setup
[wifista]: https://github.com/chundla/mmi3g-wifi-sta
[mfi]: https://mfi.apple.com/en/who-should-join
