<!-- SPDX-License-Identifier: GPL-3.0-only -->
# On-car bring-up: testing wired CarPlay on the Audi A6 C7 MMI 3G+

This is the runbook for taking the host-tested `cpl/` CarPlay stack from "builds
and passes on a Mac" to "running on the unit". It is written for the point we
have reached: the whole protocol stack is complete and host-tested off-car, and
everything that remains needs the **QNX 6.3.2 SH-4A SDK** and the **unit itself**
— neither of which can be exercised from a development Mac, so this document is
the handover, not another test that can be run here.

Target unit: **MMI 3G+ HN+R, unit 9411**, firmware `HN+R_EU_AU_P0614_2`, QNX
6.3.2 on SH7785 (SH-4A), TI DM642 for video, 800×480 panel. Connection is the
car's own USB (AMI/MMI cable) — **cable only, no adapter box**. The full flash
extraction confirmed there is **no onboard Apple authentication coprocessor**, so
the MFi identity is supplied by you/your specialist at install time and is never
stored in this repo.

---

## 1. What is done off-car (verified by `sh cpl/test.sh`)

The protocol library is complete and every module below passes its host self-test
with a throwaway identity — no real Apple material, no secrets in the repo:

| Phase | Module(s) | Verified |
|-------|-----------|----------|
| USB transport framing | `usbmux_frame`, `usbmux_conn`, `ncm` | frame/packet round-trips, connect state machine |
| lockdown session | `lockdown_frame`, `lockdown_plist`, `lockdown_client`, `lockdown_mux`, `bplist` | request/reply framing, binary + XML plist, mux routing |
| lockdown **pairing** (RSA/X.509) | `lockdown_pair_record`, `lockdown_pairing` | full GetValue→generate→Pair→EscrowBag→store vs a mock phone |
| iAP2 + MFi auth | `iap2_wire`, `iap2_auth`, `iap2_link`, `iap2_engine`, `iap2_client`, `iap2_accessory`, `mfi_local` | CSM codec, AA01/AA03 frames, whole link end-to-end, file-backed signer |
| AirPlay **pairing** (SRP + verify) | `airplay_pairing` (+ vendored Monocypher) | SRP6a pair-setup and Curve25519/Ed25519 pair-verify, proofs + derived keys |
| AirPlay control channel | `airplay_control_cipher` | length-prefixed ChaCha20-Poly1305, chunking, reassembly, tamper-fail |
| AirPlay session | `airplay_rtsp` | RTSP/HTTP request framing + responses, pipelining, hardening |
| MFi cert parsing (no OpenSSL) | `airplay_der` | P7B leaf extraction + ECDSA→raw against a real cert |
| CarPlay lifecycle policy | `app` | session gating, generation + deadline, acquire/teardown ordering vs a mock backend |
| CarPlay **screen** receive (stream 110) | `airplay_video`, `sps_gate` | 128-byte framing + reassembly, avcC→Annex-B, SPS geometry (800×480), keyframe gate, ForceKeyFrame builder, 4000-msg fuzz |
| screen decrypt + first-frame bridge | `airplay_video_glue` | ChaCha20-Poly1305 screen cipher (tamper/short reject), first decoded IDR → `cp_app_first_frame` → ACTIVE |
| CarPlay **audio** (RTP, streams 100/101/102) | `airplay_audio` | RTP depacketize + reorder window, dup/late drop, loss resync, mic uplink (`cp_audio_tx`), 4000-datagram fuzz |
| CarPlay **session** spine | `airplay_session` | per-stream key derive via provider, receiver wiring per SETUP, byte routing, mic, teardown |

These are pure protocol/crypto in portable C99 (plus dlopen'd libcrypto for SRP
bignum and vendored Monocypher). They carry no QNX, USB, or hardware assumptions.

## 2. What the unit still needs (on-car bring-up)

These five pieces are the only thing between the tested library and a working
head unit. Each is QNX- or hardware-specific and must be brought up on the unit
with the SDK; the reference tree (`port/native/`) has a working version of each
to adapt, but none can be compiled or tested off-car. On a real K0742 car the
reference has driven pieces 1–3 and 5 far enough to confirm **USB transport,
Lockdown pairing and iAP2 peer authentication**; **live CarPlay video is still
unverified by anyone public**, so piece 4 is the genuinely unproven one.

1. **USB host + the phone handoff** — attach to the iPhone on the MMI's USB stack
   through `libusbdi` and acquire its already-present **USBMUX** interface
   (vendor class `0xff` / subclass `0xfe` / protocol `0x02`), then pump bytes to
   `usbmux_conn` / `ncm`. The proven method does **not** role-switch the phone,
   call `SET_CONFIGURATION`, reset it, or terminate the stock iPod process.
   Instead the receiver is launched from the SD card into RAM, *arms*, and grabs
   the device inside an **attach window** — either **phone-first** (iPhone plugged
   in before the receiver arms) or a **~60 s swap window** — polling through the
   transient **configuration-zero** the phone reports right after it enumerates.
   That timing-based, write-free, kill-free acquisition is how the reference
   reached pairing + auth on a real car. (reference: `usb_qnx.c`, `cp_usb.h`, and
   the `card/joint-diag/carplay-phone-first-*/run-live.sh` launcher for the window
   logic and the atomic RAM lock.)
2. **TLS for lockdown StartSession** — lockdown upgrades the control channel to
   TLS after pairing. On the Mac this is OpenSSL; on the unit, wire it to the
   MMI's own crypto library behind the same seam. (reference: `tls_openssl.c`,
   `cp_tls.h`)
3. **MFi identity** — drop `identity.pk8` + `certificate.p7b` into the identity
   folder `mfi_local` reads (git-ignored, never committed). On-car, `airplay_der`
   parses the P7B so OpenSSL is not required. The specialist supplies these.
4. **Video to the DM642** — feed the AirPlay H.264 elementary stream to the DM642
   decoder and present it. The portable half is now **done off-car**: `airplay_video`
   reassembles stream 110, turns the avcC/frame bodies into decoder-ready Annex-B
   access units, and `airplay_video_glue` decrypts them and fires the first-frame
   lifecycle step — all host-tested. What remains on-car is (a) implementing the
   `cp_video_sink` seam against the real decoder, and (b) confirming, against one
   live stream-110 capture, the 128-byte header offsets and the screen-frame
   nonce/AAD/tag layout (each a one-spot fix flagged with `ponytail:` in
   `airplay_video.c` / `airplay_video_glue.h`). Per the project decision, CarPlay targets 720×480
   anamorphic with some dead space accepted, and **no DSP / io-media patching** —
   reuse the existing decode path. The reference does this by driving the stock
   **MME player via `mmecli`** (a media-store `play_file`; its own OEM trial ran a
   720×432 clip) and confirming decode by watching slog for `io-media-nvidia` /
   `DspDec` / `h264`, rather than touching the decoder. This is the **unproven**
   piece — nobody public has a confirmed CarPlay video frame yet. (reference:
   `screen.c` and the `r9_oem_video` trial in `run-live.sh`; the software `h264`
   fallback is *not* used here)
5. **Session driver** — sequence the phases: USB attach → `usbmux` → `lockdown`
   pair + StartSession(TLS) → iAP2 identify + MFi auth → CarPlay start → AirPlay
   pair-verify → `airplay_control_cipher` on the control channel → `airplay_rtsp`
   session → video/audio. (reference: `wired.c`, `receiver.c`, `app.c`)
   The **lifecycle policy** half of this is now done off-car: `cpl/app.c` (port of
   the reference `app.c`) governs when a session may start and the ordered
   acquire/teardown of the display/audio/input surfaces, host-tested against a
   mock backend. The **media coordinator** half is now done off-car too:
   `cpl/airplay_session.c` takes each stream the RTSP layer negotiates at SETUP,
   derives its key through a provider callback (wired on-car to
   `cp_pairing_stream_key`), instantiates the matching receiver (video / audio /
   mic uplink), routes bytes to it, and drives the first-frame bridge — host-tested
   with mock keys, sinks and clock. What stays on-car is: wiring `cp_app`'s backend
   seam (`start`/`stop`/`acquire`/`release`/`promote`) to the real
   USB/TLS/decoder/resource managers; **parsing the SETUP plist** into the
   `(stream_type, connection_id, codec, rate, channels)` arguments `cp_session_open_stream`
   takes (the field mapping needs a capture to pin down); opening the real sockets
   (TCP 110, UDP 100/101/102) and pumping them into `cp_session_feed_video` /
   `cp_session_feed_audio`; and forwarding `cp_session_take_keyframe_request` on the
   command channel.

**Quiet mode (performance).** While CarPlay is active, the MMI's own heavy
consumers — the Google Earth navigation map, online traffic / Audi connect and
other connected services — compete for the SH7785 CPU and memory. MMI-3G-Plus-
reloaded saw Google Earth alone take ~10% of the processor and cause lag spikes,
and switched it off (see [carplay-file-map.md §5](carplay-file-map.md#5-prior-art-android-auto-already-runs-on-this-exact-unit)).
We do the same, but reversibly: `cpl/app.c` acquires a `CP_APP_QUIET` resource
**first** (so the CPU is freed before frames are pulled and promoted) and
releases it **last** (the OEM services return only after CarPlay lets go of
every surface); a failed restore is a FAULT, never a silently degraded MMI. The
backend's `acquire`/`release(CP_APP_QUIET)` is where the on-car suspend/restore
goes; a backend that quiets nothing just returns 0. This frees **CPU** (helps the
transport path and any software decode and cuts stutter), not the **DM642 DSP**,
which the nav never used. Never quiet the reversing camera, the speed signal or
the instrument cluster.

## 3. Build for the unit

The host build (`cpl/test.sh`) uses the Mac toolchain and is only for the self
tests. For the unit, cross-compile with the QNX Momentics 6.3.2 SDK for SH:

- Compiler: the SDK's `qcc`/`ntosh-gcc` targeting SH, **little-endian** — our
  extracted P0614_2 binaries (`proc_scriptlauncher`, `io-media-nvidia`) are
  **ELF 32-bit LSB** Renesas SH, and the reference builds the same little-endian
  SH. A big-endian build will not run on the unit. Keep the library's flags
  (`-std=gnu99 -Wall -Wextra`).
- Compile the protocol `.c` files in `cpl/` **except** the `test_*.c` files and
  the software `h264` fallback, plus `vendor/monocypher/*.c`.
- SRP bignum: on the unit, point the `crypto_library` argument of
  `cp_pairing_create` at the MMI's libcrypto-equivalent (the same dlopen seam the
  host build passes a libcrypto path to), or link a static bignum.
- Link the five bring-up pieces from §2 (your adapted `usb_qnx` / `tls` / screen
  glue + session driver).

[`cpl/Makefile`](../cpl/Makefile) archives all of the above into `libcpl.a`
(it excludes the `test_*.c` files). It defaults to the host compiler so the
archive can be sanity-built on a Mac, and its header gives the QNX cross
invocation (`CC='qcc -Vgcc_ntoshle' AR=ntoshle-ar`, little-endian SH, and
`CRYPTO_CFLAGS` pointing at the unit's OpenSSL-compatible headers for the only
two modules that need one, `lockdown_pair_record.c` and `mfi_local.c`). Match
the `-V`/`ntoshle` spellings to your SDK's **little-endian** SH target (ELF LSB;
see the compiler note above). Link `libcpl.a` with your five bring-up objects
(with `-lcrypto -ldl`) to build the receiver binary; the Makefile header shows
the link line.

## 4. Deploy and test on the unit

1. Place `identity.pk8` + `certificate.p7b` in the identity folder on the unit
   (or on the SD card the loader reads). Verify with a dry run that `mfi_local`
   loads them and the key matches the cert.
2. Install the built binary where the MMI launches CarPlay/iPod accessories
   (the launcher rules that gate USB accessories — see the USB notes in `docs/`).
   This is a **read-only** addition for first tests; keep a backup of any file
   you touch and change nothing you cannot revert.
3. Plug in an iPhone with a Lightning/USB cable. Watch the unit's slog/console.
4. Bring-up order to confirm, phase by phase (each maps to a tested module, so a
   failure localizes immediately):
   - USB attach + role switch → phone shows the CarPlay + NCM interfaces.
   - `usbmux` connect + `lockdown` pair → a pair record is stored, StartSession
     reaches TLS.
   - iAP2 identify + MFi auth → AA03 success.
   - AirPlay pair-verify → Control keys derived; control cipher frames flow.
   - RTSP session → SETUP/RECORD; `cp_session_open_stream` opens 110 + the audio
     streams; first H.264 frames reach the DM642, first RTP audio reaches the sink.
   - Picture on the panel at 720×480 anamorphic; touch/knob events return.
   - Audio plays (media on 102, prompts on 101); Siri/call audio in **and** the
     mic uplink out on 100.

## 5. What is verified vs. pending — be honest with yourself here

- **Verified off-car:** every protocol and crypto step above, against mock peers
  and (for pairing) real RSA/ECDSA/SRP math. The handshake logic is proven.
- **Not yet verified:** anything touching the real phone, real USB, real TLS, and
  the DM642 — i.e. all of §2. The library is correct in isolation; the bring-up
  is where timing, endpoint quirks, the role switch, and the decoder are shaken
  out. Expect that to be the real work, and treat the phase list in §4 as the
  checklist for it.

Nothing here has been run on hardware. When you are at the car with the SDK and
the identity files, this is the path; send back where a phase first fails and the
tested module for that phase is where to look.
