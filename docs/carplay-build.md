# CarPlay build plan — study of the working reference ports, then a better build for ours

Grounded in a deep read of the two MMI 3G+ ports and the BMW CIC project. This
is the plan for turning "codecs that pass host tests" into "a clean, reliable
cable CarPlay stack for the A6 C7 that we can flash and tune on the car."

## Verdict: the method works (this is the important part)

- **johnsonliu51 / RX22:** a *live iPhone CarPlay picture on a real factory MMI
  3G+ screen* (K0742, 2014 S5). Home + Apple Maps visible. So cable-only
  CarPlay on this hardware is proven, not theoretical.
- **lkusinski / K0942 (A8):** pairing + Trust solved, lockdown → TLS →
  `StartService com.apple.carkit.service` → carkit connect all reached. Blocked
  on QNX `libusbdi` bulk-OUT stalls before a full session. Deeply diagnosed.
- The wire protocol and crypto are fully known. **Our job is not to reinvent the
  protocol — it is to author a cleaner, more reliable implementation around the
  fixed protocol facts, and add the pieces others are weak on.**

## Sources and licensing

All GPL-3.0-only, same as this repo; lineage traces to **DiPlay** (xcertplay,
Kotlin). We keep every SPDX header and attribution; our repo stays GPL-3.0.

- `johnsonliu51/audi-mmi3g-research` (RX22) — the one with a live picture.
- `lkusinski/audi-a8-d4-mmi3gp-carplay-k0942` — USB reliability + on-car findings.
- `wdijahah/bmw-cic-mmi` — same QNX 6.3.2 / SH4 / DM642 class; the USB-recovery bible.

These are actively worked by others on the same car *right now*. Credit clearly;
consider sharing our H.264/DM642 + installer work back (lkusinski already cites
`eeyrnt/openmmi-3gplus` as the H.264/DM642 reference).

## Layered architecture (bottom → top)

```
QNX io-usb / libusbdi  (USB host)
  └─ CarPlay mode-switch   vendor req 0x52 index 4 → config 6
      └─ usbmux            TCP-lite virtual connections over bulk
          └─ lockdown      pair / StartSession / TLS / StartService
              └─ carkit    TLS byte stream (the service port)
                  ├─ iAP2 over carkit   identify + MFi auth
                  └─ AirPlay over NCM/IPv6   RTSP setup → H.264 + PCM + controls
                      └─ H.264 → DM642 decode → layermanager (800×480)
```

## KEEP EXACT — Apple's protocol, do not "improve" (it won't talk otherwise)

| Layer | Fixed fact (from the working ports) |
|---|---|
| Mode switch | vendor `0x52` index 4 → config 6; mux iface `ff/fe/02`; NCM control=3 data=4 alt=1, IN `0x88` OUT `0x06` notify `0x87` |
| usbmux hdr | v2 = `0xfeedface` + u16 mux_seq + u16 mux_ack; version handshake first; device SETUP reply is a single byte `7` |
| usbmux TCP | 20-byte TCP-lite, byte12 `0x50` (offset 5); **data frames flags = ACK `0x10` only — `PSH\|ACK 0x18` is rejected**; SYN and FIN each consume 1 seq; keep the duplicate ACK after SYN+ACK; tolerate duplicate SYNACK; strip the optional 4-byte `0xfaceface` reply padding |
| lockdown | 4-byte length + XML plist; **split Pair into ≤218-byte TCP payloads** (iPhone waits for the whole length-prefixed XML before it ACKs/replies; a 4096-byte bulk OUT times out); **skip `SetValue UntrustedHostBUID`/`SystemBUID`** (this iPhone rejects it); save the `EscrowBag`; regenerate pair record on `InvalidHostID`/`InvalidPairRecord`; retry fresh connections on pending Pair / after the mode switch |
| pairing | two lineages exist: DiPlay **SRP6a + Curve25519/Ed25519 (Monocypher)**, and lkusinski **RSA/X509 pair-record from the iPhone `DevicePublicKey`** (`r8_pair.h`) with the MMI's `libmmi-tlscrypto.so`. Decide which our path uses — see open questions |
| NCM | read the interrupt endpoint until **`NETWORK_CONNECTION` and `CONNECTION_SPEED_CHANGE`** before any bulk OUT; keep NCM bulk IN reads **≤16384** (32768 crashes io-usb) |
| timing | RSA-2048 keygen on SH4 takes ~20–30 s before the Trust dialog — normal, not a hang |

## BUILD BETTER — where our value is

1. **USB reliability layer (the current #1 blocker).** Bake the BMW recipe in
   from the start instead of discovering it: submit *all* bulk URBs with
   `USBD_TIME_INFINITY`, enforce timeouts in user space, keep bulk IN submitted
   across read timeouts (never driver-cancel it), on OUT timeout call
   `usbd_abort_pipe()` and wait for completion, mark the link dead after
   ~4.5 s with no IN, and recover by cycling EHCI port power (ISP1561 on our A6 —
   confirm) with an io-usb restart fallback. carkit stream writes in ≤256-byte
   pieces. No RX+TX thread racing `libusbdi` (lkusinski suspects concurrency
   worsens stalls).
2. **H.264 High-profile / DM642 path** — our already-validated decoder work;
   this is exactly the res/lag gap the ports have.
3. **Safe SD installer** — our `tools/car_card.py` read-only pipeline fills the
   "no validated stock installer" gap. This is Phase 2, and it is a real edge.
4. **Clean, host-tested structure** — one runnable check per module, the pattern
   `cpl/` already uses.

Honest note: the DiPlay `usbmux_session` state machine is already clean; our win
there is integration with our tested `usbmux_frame.c` + our test harness, not a
rewrite. The large "better" is items 1–3.

## Open questions to resolve on the car (tuning, not unknowns of method)

- **Window unit:** DiPlay writes `th_win` raw (≤16384); BMW uses `win >> 8`
  (131072). Both ship working CarPlay. Default to BMW `>>8` for a bigger window;
  verify on-car.
- **Pairing path:** SRP6a/Monocypher vs RSA pair-record — which does our iPhone +
  MFi identity actually need? lkusinski's RSA `r8_pair` reached carkit; DiPlay's
  SRP6a is the upstream. Pick after reading both `pairing.c` and `r8_pair.h`.
- **A6 C7 `P0614` deltas vs K0742/K0942:** layermanager PID, DM642 addresses,
  io-usb controller (confirm ISP1561), and the P1001 display/input addresses from
  `rivit98/audi-MMI-tools` all need re-confirming on our unit.
- **Does the AMI port enumerate the iPhone as data at all** — the probe card
  (`card/usbprobe.sh`) answers this on day one back at the car.

## Module order (host-buildable now, in dependency order)

1. **usbmux connection manager** — clean port of `mmi_mux_session` onto our
   `usbmux_frame.c`, host-tested with a mock device. ← building first
2. **lockdown over the connection** — wire our `lockdown_client` to the manager;
   add pair-record + EscrowBag persistence.
3. **pairing crypto** behind `pair()` — chosen path, Monocypher vendored if SRP6a.
4. **carkit control cipher + iAP2-over-carkit.**
5. **AirPlay/RTSP setup + NCM A/V → our H.264/DM642.**
6. **USB reliability layer** — write now, verify on the car.
7. **installer** (Phase 2).
