# CarPlay on the 3G+: which public files do what

**Status:** desk reading, 30 December 2026. Apart from the PC decoder test in section 3, nothing here has been built or run by us, and nothing has run on our car. "Works" means the upstream project reports it on the car named.

## Shortest route

No public project has a finished CarPlay for the 3G+. Two pieces are open: Apple's authentication (section 2) and the decoder (section 3). The rest has been reported working somewhere:

```
iPhone → phone link → H.264 High video → decoder → 800×480 on the MMI screen
   needs an Apple chip                   MISSING    works on an A6 C7 (Android Auto)
```

The missing decoder is an H.264 **High** decoder that keeps up on the 3G+. The factory path is only known to play Baseline, and CarPlay arrives as High with CABAC.

## 1. Base: runs on an A6 C7 with the same 9411 unit

[rivit98/audi-MMI-tools](https://github.com/rivit98/audi-MMI-tools/tree/211efc4c33d6bd0b7eb691abdad26392b4d75511), **MIT since 28 December 2026** (it had no licence before). Firmware P1001; ours is P0614_2. It runs from the SD card and patches RAM only.

| Files | What we take |
|---|---|
| `sdk/` (`shle-nto-gcc`, `mkstubs.py`, `build-sysroot.sh`) | Building programs for the MMI without the QNX SDK |
| `src/common/v800/` | Full-width 800×480. Checks every value first and stops if the firmware differs |
| `src/common/video/` (`hw_stream`, `stream_server`, `csmp4`) | Live H.264 into the factory player and the DM642, about 30 fps |
| `src/common/aoa_host.cpp` | Working USB host code. The CarPlay link needs a different handshake on top |
| `src/common/camera/` | Gives the reversing camera priority |
| `src/common/buttons/` | Reads the knob and keys. The factory menu still reacts to them too |

Still open there: sound through the car, microphone, and sending the knob to the phone app.

## 2. Phone link: cable only

**Decision, 30 December 2026: CarPlay runs from the car itself, with no adapter.** The iPhone plugs into the car's own port.

| Part | Files |
|---|---|
| Phone link, pairing, CarPlay session | [audi-mmi3g-research](https://github.com/johnsonliu51/audi-mmi3g-research/tree/21710095c1a836b0023ea5a8d5200fdd985f87ab) (GPL-3.0): `r11/port/native/src/`, `rx22/` source archive. Live but laggy picture on an S5, K0742 |
| Same processor and QNX | [bmw-cic-mmi](https://github.com/wdijahah/bmw-cic-mmi/tree/0c9c3b160d7c8b5ddc32083ad2b8d2b08844048f) (GPL-3.0): `cpl/src/wired`, `iap2`, `airplay` |
| Authentication by the car's own Apple chip | [nbt-evo-wired-carplay](https://github.com/bw0711/nbt-evo-wired-carplay/tree/308694767d6785623a451f6bc34e4097ce4941f0) (GPL-3.0): `nbt-carplay-evo/src/cp_acp.c` |

### The open question: an Apple chip in this car

An iPhone only starts CarPlay after an Apple authentication chip, or a certificate and key, answers its challenge. The two SH4 projects above load a certificate and key from files. This repository does not supply, request or link those.

Two BMW projects use the chip already in the car instead:

- NBT Evo: chip 2.0B, authentication accepted, wired CarPlay running ([car log](https://github.com/bw0711/nbt-evo-wired-carplay/blob/308694767d6785623a451f6bc34e4097ce4941f0/car/RESULT-2026-11-26.md)).
- NBT: chip 2.0B, and the iPhone accepted a chip certificate that expired in 2021 ([notes](https://github.com/JayJay3071/nbt-android-auto/blob/084faf411e867854510af1c3a069171594f2019a/docs/CARPLAY.md)).

So an old chip is good enough. Whether a 3G+ has one is **unknown**:

| Evidence | Points to |
|---|---|
| The MMI 3G High firmware has no Apple chip module and talks to an iPod over a serial line ([notes](https://github.com/rtammekivi/mmi3g-endgame/blob/7898051a03ff4f18f781ecea44c24b6cce83c6f8/research/EMULATOR.md)) | No chip in that older unit |
| Audi sells AMI cable 4F0051510R "with authentication chip" ([listing](https://parts.audiusa.com/p/Audi__/iPod-and-iPhone-AMI-Cable-with-authentication-chip/49840071/4F0051510R.html)) | A chip in the cable, perhaps not in the unit. Whether our software could reach it is unknown |
| The iPod driver reports a chip in its `info.xml` | Our card now reads this (`apple-chip.txt`) |

- **Chip found:** adapt the BMW chip code to it.
- **No chip in the unit:** look at the AMI cable's chip next. Without either, cable-only CarPlay stops at authentication here.

The code side of this has started in [`cpl/`](../cpl/), following the BMW CIC project: a **file-backed signer** that loads `certificate.p7b` + `identity.pk8` and signs the iPhone's challenge (P-256 ECDSA, host-tested with a throwaway key), plus the iAP2 certificate/challenge handling. The install is meant to be: drop those two files in, install. The identity is the owner's, never stored here. See [`cpl/README.md`](../cpl/README.md).

## 3. Decoder

| Option | Files | State |
|---|---|---|
| Factory DSP | Our test clips, `tools/make_test_clips.py` | Unknown for High. Cheapest to test. BMW's factory decoder showed Main but stayed black on High with the 8×8 transform |
| `c64avc` on the DSP | [bmw-cic-mmi](https://github.com/wdijahah/bmw-cic-mmi/tree/0c9c3b160d7c8b5ddc32083ad2b8d2b08844048f/com/c64avc) (GPL-3.0): `src/`, `src/c64x/`. `shim/` is BMW-specific and needs an Audi version | Works in BMWs. On a 3G+, `4shmedia` reports it loads and runs, then hangs and cuts the radio |
| Software on the main processor | libavc, used by RX22 | About 18 fps reported in issue 1. A usable fallback |

`4shmedia` published a [98-frame recording](https://github.com/josemalm32/bmw-cic-androidauto/pull/20) of a real iPhone 7 through this adapter: 800×480, High, level 3.1, CABAC. Our PC build of `c64avc` decodes all 98 frames byte-exact against FFmpeg ([result](validation.md#real-carplay-recording)).

## 4. Order of work

1. **Done:** decode the real recording with our `c64avc` harness and compare every frame with FFmpeg.
2. Run the SD card in the car. It answers two things: is there an Apple chip, and do the video files match P1001 so that `v800` applies unchanged?
3. Settle authentication: the unit's chip, or the AMI cable's chip. The code around it is in [`cpl/`](../cpl/); the identity itself is supplied on the car.
4. Join the cable-only phone link to the base above, with software decoding first, to get a slow but real picture.
5. Replace software decoding with the DSP, following [dsp-load-and-recovery.md](dsp-load-and-recovery.md).
6. Knob, sound, microphone, then the menu entry.

## 5. Prior art: Android Auto already runs on this exact unit

[Albatoruz/MMI-3G-Plus-reloaded](https://github.com/Albatoruz/MMI-3G-Plus-reloaded)
runs **Android Auto on the MMI 3G+ itself, no box**, on our own train family:
the main car is an A8 D4 on `HN+R_EU_AU_K0942_4`, and a **tester's A6 C7 on the
same `K0942_4`** (ours is `P0614_2`). It is the closest working proof that the
whole on-unit approach is sound. **Licence: PolyForm Noncommercial 1.0.0** —
incompatible with our GPL-3.0 and non-commercial, so we **reference it as prior
art only and never copy its code**; the techniques below are what it
demonstrates, not files to lift.

It independently confirms four choices we had already made:

- **On the unit, no adapter.** Same target as ours.
- **Video is decoded by the MMI's own video chip** — no DSP / io-media patching.
  This is exactly the decode path we chose (§3); their `android-auto/car/vt-steps`
  is a staged on-car procedure that takes ownership of the OEM decoder, feeds it
  H.264 and shows a frame. A model for how to bring our DM642 path up and prove it.
- **The head-unit certificate (`hu.crt`/`hu.key`) is the user's, never in the
  repo** — the install card stops before changing anything without it. The same
  stance we take for the Apple MFi identity (supplied on the car, see [`cpl/`](../cpl/)).
- **Install is a card built from the user's own MMI update files plus a menu
  patcher** — the same shape as our `tools/car_card.py` + launcher.

**Wireless** (the part they got working, in 3 cars) is through the **car's own
Bluetooth + Wi-Fi**, no box: it needs the car's WLAN / NAD hardware (`TEL >
Settings > WLAN` visible; some cars need NAD activation in the green menu), and
connects about **3 min 50 s after a cold start**, once the MMI finishes its own
busy start-up — the same post-boot launcher window our card scripts already work
within. Wireless CarPlay would use the same transport shape (a Bluetooth
handshake, then the session over Wi-Fi/AirPlay), so a 3G+ with WLAN hardware is
the natural future candidate for *wireless* cable-free CarPlay; our focus stays
wired first.

It does **not** do CarPlay (their roadmap item 7, not started), so the two
projects are complementary: they have the QNX hardware bring-up, the menu
integration and wireless; we have the CarPlay protocol + crypto in `cpl/`.
