# cpl — cable-only CarPlay for the 3G+

Code for wired Apple CarPlay straight from the car, no adapter. Early days: this
holds the authentication scaffolding, host-tested, with the hard parts still to
come. See [../docs/carplay-file-map.md](../docs/carplay-file-map.md) for the
whole route and [../docs/decoder-port-plan.md](../docs/decoder-port-plan.md) for
the video side.

## The identity is never here

An iPhone starts CarPlay only after the car proves it is an approved Apple
accessory. That proof needs either the unit's own Apple authentication chip or
an accessory certificate and private key.

**This repository supplies none of it.** The certificate and key are provided on
the car, at install time, by whoever sets the car up — not by this project, and
not committed here (`.gitignore` blocks every certificate and key extension and
the `cpl/identity/` path). The code is written against the `struct cpl_mfi`
interface in [`mfi.h`](mfi.h): the signer, backed by the chip or by those files,
is filled in separately, on the car.

## The simple install we are building toward

Drop two files into an identity directory and install — nothing else to edit:

```
identity/
  certificate.p7b   the accessory certificate
  identity.pk8      the matching P-256 private key (unencrypted PKCS#8 DER)
```

[`mfi_local.c`](mfi_local.c) loads them, checks the key matches the certificate,
and signs the iPhone's authentication challenge with the key. This mirrors the
BMW CIC project ([`cpl/src/mfi/mfi_local.c`](https://github.com/wdijahah/bmw-cic-mmi/blob/0c9c3b160d7c8b5ddc32083ad2b8d2b08844048f/cpl/src/mfi/mfi_local.c),
GPL-3.0) — same files, same algorithm. BMW signs with mbed TLS; this builds and
is tested on a PC with OpenSSL. The on-car build will use mbed TLS, so the SH4
has no OpenSSL dependency; the file formats and the interface do not change.

The two files are the owner's, supplied at install time and never stored here
(`.gitignore` blocks every certificate and key extension and `cpl/identity/`).
They must be an identity the owner is authorized to use; this project does not
supply, request, or extract one.

## Files

| File | What |
|---|---|
| [`mfi.h`](mfi.h) | The accessory-identity interface: certificate bytes plus a `sign` callback. A signer (chip or file-backed) implements it |
| [`mfi_local.h`](mfi_local.h), [`mfi_local.c`](mfi_local.c) | The file-backed signer: load `certificate.p7b` + `identity.pk8`, check they match, sign (P-256 ECDSA, r\|\|s) |
| [`iap2_wire.h`](iap2_wire.h), [`iap2_wire.c`](iap2_wire.c) | iAP2 control-session message codec: the 0x4040 frame, its parameters, and a deframer that reassembles frames split across link packets |
| [`iap2_auth.h`](iap2_auth.h), [`iap2_auth.c`](iap2_auth.c) | iAP2 MFi authentication: builds the 0xAA01 certificate frame and the 0xAA03 signed-challenge frame (each a single parameter), signing through the interface |
| [`iap2_link_packet.h`](iap2_link_packet.h), [`iap2_link_packet.c`](iap2_link_packet.c) | iAP2 link packet + SYN handshake codec: the `FF 5A` packet with its two checksums that carries CSM frames, and the negotiation payload |
| [`iap2_link.h`](iap2_link.h), [`iap2_link.c`](iap2_link.c) | The link driving engine: a pure bytes-in/bytes-out state machine — marker, SYN/ACK bring-up, send window, cumulative acks, retransmit, and in-order session delivery |
| [`iap2_messages.h`](iap2_messages.h), [`iap2_messages.c`](iap2_messages.c) | Wired CarPlay control-session messages: builds 0x1D01 identification, 0x4301 CarPlay-start and the post-auth Start\*Updates subscriptions, parses 0x4300 availability |
| [`iap2_client.h`](iap2_client.h), [`iap2_client.c`](iap2_client.c) | Control-session driver: sends identification, runs the MFi auth handshake (via iap2_auth), requests CarPlay start when the phone reports it available, and emits the post-auth subscription frames |
| [`iap2_accessory.h`](iap2_accessory.h), [`iap2_accessory.c`](iap2_accessory.c) | The whole accessory as one driven unit: the link engine carrying the control session with the driver on top. Bytes in, bytes out — the transport seam for the on-car USB loop |
| [`ncm.h`](ncm.h), [`ncm.c`](ncm.c) | CDC-NCM 1.0 framing codec for CarPlay's AirPlay IP link: builds and parses NTB16 transfer blocks (NTH16 + NDP16 tables). Pure codec, host-tested; the on-car link layer moves the blocks over the phone's NCM bulk pipes. The stock firmware has no NCM class driver, so this lives in user space |
| [`usbmux_frame.h`](usbmux_frame.h), [`usbmux_frame.c`](usbmux_frame.c) | usbmux wire framing: the mux packet header (v1/v2) and the TCP-lite header that carry connections to the phone's services. Pure codec, host-tested; the on-car usbmux connection manager (reader thread, SYN/ACK, windows) builds on it |
| [`lockdown_frame.h`](lockdown_frame.h), [`lockdown_frame.c`](lockdown_frame.c) | lockdown message framing: the 4-byte big-endian length prefix around each plist (QueryType / Pair / StartSession / StartService), before and after the TLS upgrade. Pure codec, host-tested; the plist content, pairing and TLS are the layers above it |
| [`lockdown_plist.h`](lockdown_plist.h), [`lockdown_plist.c`](lockdown_plist.c) | lockdown plist content: builds the QueryType / StartSession / StartService XML requests and reads reply fields (Type, Port, EnableSessionSSL…) with a bounded XML scan. Host-tested; a binary-plist reply is flagged, not guessed. Pairing crypto and the TLS upgrade are still above it |
| [`lockdown_client.h`](lockdown_client.h), [`lockdown_client.c`](lockdown_client.c) | lockdown client state machine: drives QueryType → StartSession → (TLS on EnableSessionSSL) → StartService over a byte-transport seam and returns the carkit service port. Pairing and TLS are caller hooks. Host-tested with a mock stream (happy / no-SSL / Error / TLS-demanded-but-absent) |
| [`usbmux_conn.h`](usbmux_conn.h), [`usbmux_conn.c`](usbmux_conn.c) | usbmux TCP-over-USB **connection manager**: the full state machine — version handshake, SETUP, SYN/SYN-ACK connect, single-outstanding-segment data, FIN/RST close — over a `write_all`+feed seam, codec inlined (16-byte mux header, TCP-lite). Faithful port of the DiPlay `mmi_mux_session`. Host-tested (handshake, data both ways, close, RST, guards) |
| [`lockdown_mux.h`](lockdown_mux.h), [`lockdown_mux.c`](lockdown_mux.c) | Adapter that runs `lockdown_client` over `usbmux_conn`: opens port 62078 and bridges lockdown's blocking read/write to the manager's feed/drain + USB-pump model. Host-tested against a mock device |
| [`lockdown_pair_record.h`](lockdown_pair_record.h), [`lockdown_pair_record.c`](lockdown_pair_record.c) | Generates the RSA/X.509 **lockdown pair record** (root + host + device certs, HostID) from the iPhone's DevicePublicKey, OpenSSL-backed (port of the DiPlay `r8_pair.h` `r8_generate`). Host-tested: the chain verifies, the device leaf carries the phone's key, the root is a CA |
| [`bplist.h`](bplist.h), [`bplist.c`](bplist.c) | Tiny, bounds-checked **binary-plist (bplist00) reader**: one top-level dict, value by ASCII key (data / string / bool). A real iPhone answers lockdown in binary, not XML; the pairing step reads DevicePublicKey / EscrowBag / Error with this. Reader only, no allocation; host-tested against a real plistlib fixture incl. a truncation guard |
| [`lockdown_pairing.h`](lockdown_pairing.h), [`lockdown_pairing.c`](lockdown_pairing.c) | The **lockdown Pair protocol** (the `pair` seam): GetValue DevicePublicKey → generate the pair record → send the Pair request (PairRecord dict of base64 certs + HostID + SystemBUID, ExtendedPairingErrors) → keep the EscrowBag → store. Reads binary or XML replies; self-contained base64. Host-tested end to end against a mock phone (real RSA-2048 device key) |
| [`airplay_pairing.h`](airplay_pairing.h), [`airplay_pairing.c`](airplay_pairing.c) | The **AirPlay pairing** (the second, separate pairing, above carkit): pair-setup **SRP6a** and pair-verify **Curve25519/Ed25519**, TLV8 framing, and the Control / Event / DataStream key derivation. Faithful port of the DiPlay `cp_pairing`; Monocypher for the modern primitives, OpenSSL `BN_*` for the SRP bignum (dlopen'd on-car, a libcrypto path on host). Host-tested end to end: a Monocypher controller runs pair-verify, a full SRP6a client (OpenSSL BN) runs pair-setup and the server proof checks |
| [`airplay_control_cipher.h`](airplay_control_cipher.h), [`airplay_control_cipher.c`](airplay_control_cipher.c) | The **AirPlay control-channel cipher** that runs on the carkit stream once pair-verify has the Control keys: each message is a 2-byte length (AEAD associated data) + ChaCha20-Poly1305 ciphertext + tag, with an 8-byte per-direction counter nonce; messages over 16 KiB split into counted chunks. `feed()` decrypts an inbound stream (buffering partial frames), `send()` encrypts. Monocypher only. Host-tested: round trip, chunking, byte-by-byte reassembly, tamper-fail |
| [`airplay_rtsp.h`](airplay_rtsp.h), [`airplay_rtsp.c`](airplay_rtsp.c) | The **AirPlay RTSP request framer**: parses the RTSP/1.0 (and HTTP/1.1) request stream the phone drives over the control channel — request line + headers + body, one callback per complete request, pipelined requests — and builds replies echoing CSeq. Hardened: ASCII-only, header/body caps, no transfer-encoding, single Content-Length/Type. Host-tested |
| [`airplay_der.h`](airplay_der.h), [`airplay_der.c`](airplay_der.c) | **Bounded DER helpers, no OpenSSL**: extract the single X.509 leaf from a PKCS#7 (P7B) blob, and convert a DER ECDSA signature to raw 64-byte r\|\|s (range-checked to the P-256 order). The on-car replacement for the OpenSSL cert parsing in `mfi_local`. Host-tested against a real OpenSSL-generated P7B |
| [`app.h`](app.h), [`app.c`](app.c) | The **CarPlay lifecycle policy** that sits over the whole stack: when a session may start (AMI source present + phone connected), the session **generation** and its 30 s start deadline, and the ordered **acquire** (display → audio → input) and **teardown** (stop the session first, then release input → audio → display) of the unit's surfaces, behind an abstract backend seam. Faithful port of the DiPlay `cp_app`. Pure state machine, no hardware; the real source-event and resource adapters are the on-car work. Host-tested against a mock backend |
| [`vendor/monocypher/`](vendor/monocypher/) | Vendored Monocypher 4.0.3 (BSD-2 OR CC0): SHA-512, HKDF, ChaCha20-Poly1305, Ed25519, X25519 for `airplay_pairing` and `airplay_control_cipher`. Upstream, unmodified; see its `LICENCE.md` |
| | [`test_iap2_auth.c`](test_iap2_auth.c), [`test_iap2_link_packet.c`](test_iap2_link_packet.c), [`test_iap2_link.c`](test_iap2_link.c), [`test_iap2_client.c`](test_iap2_client.c), [`test_iap2_accessory.c`](test_iap2_accessory.c), [`test_usbmux_conn.c`](test_usbmux_conn.c), [`test_lockdown_mux.c`](test_lockdown_mux.c), [`test_lockdown_pair_record.c`](test_lockdown_pair_record.c), [`test_bplist.c`](test_bplist.c), [`test_lockdown_pairing.c`](test_lockdown_pairing.c), [`test_airplay_pairing.c`](test_airplay_pairing.c), [`test_airplay_control_cipher.c`](test_airplay_control_cipher.c), [`test_airplay_rtsp.c`](test_airplay_rtsp.c), [`test_airplay_der.c`](test_airplay_der.c), [`test_app.c`](test_app.c), [`test_mfi_local.c`](test_mfi_local.c) | Host self-tests, no real identity: the message codec + AA01/AA02/AA03 flow; the link packet + SYN round-trip; two engines in loopback passing a real cert frame; a scripted phone driving the control-session handshake; the **whole stack end to end** (accessory ↔ scripted phone over real link engines: link-up → identify → MFi auth → CarPlay-start → subscriptions); and a full load → sign → verify with a throwaway key |
| [`test.sh`](test.sh) | Builds and runs every test (generates a throwaway key for the signer test) |

## Build and test (host)

```sh
sh cpl/test.sh
```

Needs OpenSSL 3 for the signer test (`brew install openssl@3`; set `OPENSSL_DIR`
if it is not at the Homebrew default). The iAP2 test needs only a C compiler.

## State

- **Done, host-tested:** the identity interface; the file-backed signer, with a
  real load → sign → verify round-trip; the iAP2 message codec and the MFi
  authentication frames (certificate + signed challenge); the iAP2 link packet
  format and SYN handshake codec; and the link **driving engine**, tested with
  two engines in loopback bringing the link up and passing a real certificate
  frame across it in order; and the control-session handshake end to end —
  identification, the MFi cert/challenge exchange, CarPlay start-session, and
  the post-auth Start\*Updates subscriptions; and the **whole stack integrated**
  (`iap2_accessory`), run end to end against a scripted phone over real link
  engines — link bring-up through subscriptions (internal correctness); and the
  **CDC-NCM 1.0 framing codec** (`ncm.c`): NTB16 build and parse, host-tested
  with single- and multi-frame round-trips; and the **usbmux framing codec**
  (`usbmux_frame.c`): the mux packet and TCP-lite headers, host-tested round-trips;
  and the **lockdown framing codec** (`lockdown_frame.c`): the length-prefixed
  plist envelope, host-tested with partial-buffer and back-to-back framing; and
  the **lockdown plist content** (`lockdown_plist.c`): the QueryType /
  StartSession / StartService request builders and the XML reply-field
  extractors, host-tested (with a binary-plist guard); and the **lockdown
  client** (`lockdown_client.c`): the handshake state machine that ties the
  framing and plist layers into one sequence and returns the carkit port, with
  pairing and TLS as seams, host-tested over a mock stream; and the **usbmux
  connection manager** (`usbmux_conn.c`): the full TCP-over-USB state machine
  (version handshake, SETUP, SYN/SYN-ACK, single-outstanding-segment data,
  FIN/RST close) over a feed/drain seam, a faithful port of the DiPlay
  `mmi_mux_session`, host-tested; the **lockdown-over-mux adapter**
  (`lockdown_mux.c`) that runs `lockdown_client` over it, host-tested against a
  mock device; and the **lockdown pair record** (`lockdown_pair_record.c`): the
  RSA/X.509 root+host+device certs generated from the iPhone's DevicePublicKey
  (OpenSSL port of the DiPlay `r8_pair.h`), host-tested so the chain verifies;
  the **binary-plist reader** (`bplist.c`), host-tested against a real plistlib
  fixture; and the **lockdown Pair protocol** (`lockdown_pairing.c`): the whole
  GetValue → generate → Pair → EscrowBag → store exchange, host-tested end to end
  against a mock phone with a real RSA-2048 device key; and the **AirPlay
  pairing** (`airplay_pairing.c`): pair-setup (SRP6a) and pair-verify
  (Curve25519/Ed25519) with TLV8 and the Control/Event/DataStream key
  derivation, a faithful port of the DiPlay `cp_pairing`, host-tested end to end
  — a full SRP6a client (OpenSSL BN) and a Monocypher controller drive both
  flows and the proofs and derived keys check out; and the **AirPlay control
  cipher** (`airplay_control_cipher.c`): the length-prefixed ChaCha20-Poly1305
  framing the control channel runs on, host-tested for round trip, chunking,
  partial reassembly and tamper rejection; and the **CarPlay lifecycle policy**
  (`app.c`): session gating on AMI source + phone presence, the start deadline
  and session generation, and the ordered acquire/teardown of the
  display/audio/input surfaces, a faithful port of the DiPlay `cp_app`,
  host-tested against a mock backend (acquire/release orderings, generation
  guard, deadline timeout, start-fail retry, release-failure fault).
- **Software stack is complete off-car.** What is left is on-car glue (below),
  which cannot be built-and-tested without the unit.
- **Not checked against a real iAP2 capture yet**, so nothing here is called
  conformant. The codec, auth frames, packet format and engine follow BMW's
  working ones; they were tested against themselves, not against an iPhone.

## Finishing on the car

The pieces above run end to end in `test_iap2_accessory` with no hardware.
What remains is strictly on-car and is out of reach of a host test:

1. **USB transport stack.** Wired CarPlay on this class of unit is layered (as
   BMW CIC's `cicplay.c` shows): the unit is the USB **host**; it finds the
   iPhone, switches it to its CarPlay configuration (Apple vendor request
   `SET_MODE` 0x52, index 4), then speaks **usbmux** over the bulk endpoints,
   does **lockdown** pairing (the "Trust" prompt, RSA keys) and opens
   **com.apple.carkit.service** over TLS. The iAP2 wired link — the whole
   `cpl_accessory` stack — then runs **over that carkit byte-stream**, not over
   a raw bulk endpoint:

   ```c
   /* stream = the carkit service stream obtained via usbmux + lockdown */
   cpl_accessory_start(a, now_ms());
   for (;;) {
       uint8_t in[4096]; size_t n;
       int r = stream_read(stream, in, sizeof in);
       if (r > 0) cpl_accessory_feed(a, in, (size_t)r, now_ms());
       const uint8_t *out = cpl_accessory_take_output(a, &n);
       if (out && n) stream_write(stream, out, n);
       cpl_accessory_advance_time(a, now_ms());
       if (cpl_accessory_link_dead(a)) break;
   }
   ```

   Host-tested framing layers are in place: [`usbmux_frame.c`](usbmux_frame.c)
   (the mux / TCP-lite wire format), [`lockdown_frame.c`](lockdown_frame.c) (the
   length-prefixed plist envelope) and [`ncm.c`](ncm.c) (the NCM link below).
   The lockdown plist content ([`lockdown_plist.c`](lockdown_plist.c)) and the
   full lockdown handshake ([`lockdown_client.c`](lockdown_client.c)) are
   host-tested too, so the handshake software is assembled; its `pair` and
   `start_tls` hooks are where the crypto plugs in.

   The usbmux connection manager is now host-tested ([`usbmux_conn.c`](usbmux_conn.c)),
   driven over USB by the [`lockdown_mux.c`](lockdown_mux.c) adapter; the lockdown
   pair-record crypto ([`lockdown_pair_record.c`](lockdown_pair_record.c)) and the
   lockdown Pair protocol that wraps it ([`lockdown_pairing.c`](lockdown_pairing.c):
   GetValue → Pair → EscrowBag, binary- or XML-reply) are host-tested too.
   What genuinely still needs the car (not host-testable as a pure codec): the
   QNX `io-usb` host open + CarPlay mode-switch and the real bulk reads that feed
   the manager; the **TLS** behind `start_tls`; the live on-screen Trust exchange
   with a real device (the Pair request builder is done, the device's accept is
   not host-testable); the carkit stream feeding `cpl_accessory`; and the
   AirPlay/NCM A/V path into the DM642 decoder. Note
   there are **two separate pairings**: lockdown uses the RSA/X.509 pair record
   above; the AirPlay layer has its own SRP6a + Curve25519/Ed25519 pairing, now
   host-tested in [`airplay_pairing.c`](airplay_pairing.c) (the `cp_pairing` port
   + vendored Monocypher) — it belongs to the carkit/AirPlay step, not `pair`.
   What it still needs on-car is only the carkit byte-stream to run over. Plus the
   owner-supplied MFi identity.

   Reference for these layers (independent, GPL-3.0): lkusinski's
   `audi-a8-d4-mmi3gp-carplay-k0942` and johnsonliu51's `audi-mmi3g-research`
   carry a QNX/SH4 C port (`r11/port/protocol/`) of usbmux, lockdown and iAP2,
   with pairing crypto (Monocypher) and TLS under `port/native/`; our framing
   codecs match their wire formats.
2. **CDC-NCM + link-local IPv6.** CarPlay's AirPlay traffic rides a USB-Ethernet
   (NCM) interface. The framing codec is now in [`ncm.c`](ncm.c) (NTB16
   build/parse, host-tested). What remains is on-car: the extracted stock
   `ifs-root` has `io-pkt` and a `devn-asix` USB-Ethernet driver but **no
   CDC-NCM class driver**, so this needs a small user-space link moving NTBs
   over the phone's NCM bulk pipes (a `cp_net`-style lwIP/IPv6 link), and the
   `ip_addresses` / `airplay_port` the accessory puts in `0x4301` must be that
   link's real link-local address.
3. **AirPlay receiver.** Screen, audio and touch over the AirPlay CarPlay
   profile (pairing/FairPlay, RTSP/RTP, the H.264 stream). A large existing
   stack, not hand-portable here.
4. **Video decoder hookup.** Feed the AirPlay H.264 into the
   [validated c64avc DM642 decoder](../docs/validation.md#real-carplay-recording)
   and onto the display — the DSP side, needs the unit.

Steps 1–2 are modest integration; 3–4 are the heavy items and the real reason
the rest waits on getting a build onto the unit.
