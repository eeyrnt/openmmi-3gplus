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
| | [`test_iap2_auth.c`](test_iap2_auth.c), [`test_iap2_link_packet.c`](test_iap2_link_packet.c), [`test_iap2_link.c`](test_iap2_link.c), [`test_iap2_client.c`](test_iap2_client.c), [`test_mfi_local.c`](test_mfi_local.c) | Host self-tests, no real identity: the message codec + AA01/AA02/AA03 flow; the link packet + SYN round-trip; two engines in loopback bringing the link up and passing a real cert frame across it; a scripted phone driving the whole control-session handshake (identification, MFi auth, CarPlay start); and a full load → sign → verify with a throwaway key |
| [`test.sh`](test.sh) | Builds and runs both tests (generates a throwaway key for the signer test) |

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
  the post-auth Start\*Updates subscriptions (internal correctness).
- **Not done:** the on-car mbed TLS build of the signer; the USB glue that pumps
  the engine's bytes over the wire (usbmux/lockdown pairing); the CDC-NCM/IPv6
  network the start-session advertises; the AirPlay receiver; and joining the
  [validated video decoder](../docs/validation.md#real-carplay-recording) to it.
- **Not checked against a real iAP2 capture yet**, so nothing here is called
  conformant. The codec, auth frames, packet format and engine follow BMW's
  working ones; the engine was tested against itself, not against an iPhone.
