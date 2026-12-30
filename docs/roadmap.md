# openmmi-3gplus roadmap

Goal: a Mac app you run to configure and write an SD card that flashes CarPlay
(and later an OEM+ interface) to an Audi A6 C7 MMI 3G+ (unit 9411, QNX 6.3.2).
CarPlay is the payload; the app is the delivery tool. Priority order below.

## Phase 1 - Finish the CarPlay engine (priority)

The off-car stack is built and host-tested: MFi signer, iAP2 auth, link engine,
control session, and the H.264 decoder (validated byte-exact vs a real iPhone
CarPlay clip). The remaining pieces needed the unit; the 2026-12-30 flash dump
now lets us build them against the unit's own libraries and drivers.

1. Unpack the dump - carve the NOR partitions, extract ifs-root (IFS image)
   and efs-system/efs-persist (QNX6) into libs, headers and the iPod/USB/media
   drivers. This is the real build target.
2. Transport - USB/iAP2 over the unit's USB stack + CDC-NCM/IPv6 link.
3. Video + audio - AirPlay receiver; wire H.264 to the DM642 DSP decoder.
4. Package - an on-car CarPlay install (binaries + launcher), MFi-identity
   slot left for the owner/specialist at install time.

Caveat: all of this can be built and statically validated against the dump, but
the final "it streams on the screen" check needs the car.

The complete protocol stack (steps 1-3's software) is now built and host-tested
in `cpl/` — USB/usbmux/NCM framing, lockdown + its RSA pairing, iAP2 + MFi auth,
AirPlay SRP/Curve25519 pairing, the control-channel cipher, RTSP, and a no-OpenSSL
DER cert parser. What is left is the on-car bring-up (USB role switch, TLS, DM642
feed, session driver), which needs the QNX SDK and the unit. The step-by-step
handover — build, install identity, deploy, and the phase-by-phase car test —
is in [oncar-bringup.md](oncar-bringup.md).

## Phase 2 - The Mac app (configure + flash)

A lightweight local app wrapping the proven, safety-checked card pipeline
(tools/car_card.py): choose what goes on the card (CarPlay package, options,
the owner's MFi identity files) -> build the payload -> run the read-only safety
checks -> format + write the SD -> verify. The command-line workflow, behind a GUI.

## Phase 3 - MMI interface (OEM+ redesign)

Fold the home-menu / orbit prototype redesign into the same app/card pipeline as
a selectable install.

## Status

- Reference ports assessed (2026-12-31): the method is proven on-car (johnsonliu51
  RX22, a live picture on K0742); the current blocker on the sibling A8 (lkusinski
  K0942) is QNX USB bulk-OUT stalls, not the protocol. Approach chosen: study the
  working ports, keep Apple's protocol exact, and build a cleaner, more reliable
  stack for the A6 (RX22 baseline + BMW USB recovery + our H.264/DM642 and SD
  installer). See [docs/carplay-build.md](carplay-build.md).
- Flash dump captured and verified (2026-12-30); held offline, never committed.
- No onboard Apple auth coprocessor -> cable CarPlay uses the owner-supplied MFi
  identity via the file-backed signer.
- Phase 1.1 (unpack) done: ifs-root extracted to private/.../unpacked/ifs-root
  (the real USB-host, io-pkt network and iPod/MFi stack).
- Phase 1.2 (transport): wired CarPlay here is layered -- USB host + CarPlay
  mode-switch -> usbmux -> lockdown/pairing -> carkit (TLS) -> iAP2 over carkit
  -> AirPlay over NCM. Host-tested framing codecs added: cpl/ncm.c (CDC-NCM),
  cpl/usbmux_frame.c (usbmux mux + TCP-lite), cpl/lockdown_frame.c (lockdown
  length-prefixed plist envelope), cpl/lockdown_plist.c (lockdown request
  builders + XML reply-field extractors) and cpl/lockdown_client.c (the full
  handshake state machine: QueryType -> StartSession -> TLS -> StartService,
  pairing/TLS as seams). The handshake software is assembled, and three more
  layers are now host-tested: cpl/usbmux_conn.c (the usbmux TCP-over-USB
  connection manager -- version handshake, SYN/SYN-ACK, data, FIN/RST --
  a faithful port of the DiPlay mmi_mux_session), cpl/lockdown_mux.c (runs
  lockdown_client over it, bridging blocking read/write to the feed/drain + USB
  pump model) and cpl/lockdown_pair_record.c (the RSA/X.509 lockdown pair record
  from the iPhone DevicePublicKey, OpenSSL port of r8_pair.h). Remaining needs
  the car/crypto, not host codecs: io-usb host + mode-switch and the real bulk
  reads that feed the manager, TLS behind start_tls(), wrapping the pair record
  into the lockdown Pair request + the Trust exchange, carkit -> iAP2, and the
  user-space NCM/IPv6 A/V link (stock firmware has no CDC-NCM driver) into the
  DM642 decoder. Note two separate pairings: lockdown's RSA/X.509 pair record
  (above), and the AirPlay layer's own SRP6a + Curve25519/Ed25519 (Monocypher)
  at the carkit step. Plus the owner-supplied MFi identity. Reference ports
  (GPL-3.0): lkusinski audi-a8-d4-mmi3gp-carplay-k0942 and johnsonliu51
  audi-mmi3g-research (r11/port/, QNX/SH4 C; AirPlay pairing via Monocypher
  under port/native/).
