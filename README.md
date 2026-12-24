# OpenMMI 3G+

Research into native Apple CarPlay, and later a Hybrid dashboard and media screens, on the **Audi MMI 3G+** (HN+R, QNX 6.3.2, SH7785 / SH-4A). The target is a late-2013 Audi A6 C7 Hybrid on `HN+R_EU_AU_P0614_2`.

> [!WARNING]
> **Research only. There is nothing here to install.** No code from this repository has run on a head unit, and we found no public report of CarPlay on P0614_2.

## Where things stand (23 December 2026)

| Question | Answer | Basis |
|---|---|---|
| Can a 3G+ show CarPlay? | One project reports a live, laggy picture on a 2014 S5 (K0742) | Upstream report |
| Can closely related hardware run it well? | Several BMW CIC owners report working CarPlay; others report hangs and call echo | Upstream reports |
| Can a 3G+ show full-width 800×480 at about 30 fps? | Yes, on an A6 C7 with P1001, using Baseline video from Android Auto | Upstream report |
| What blocks smooth CarPlay video? | The iPhone sent H.264 High Profile; the stock P1001 player accepts Baseline only | Upstream findings, combined here |
| Does it work on P0614_2? | **Unknown** | No evidence found |

## Read next

- [Findings](docs/findings.md): evidence, routes, corrections and pinned sources
- [Decoder port plan](docs/decoder-port-plan.md): how a High Profile decoder could reach the 3G+ video chip
- [DSP load and recovery](docs/dsp-load-and-recovery.md): getting code onto the DSP without a way to brick the unit
- [Research handbook](docs/handbook.md): the original project handbook, revision 1.0
- [Adapter framing spike](spike/): a throwaway parser tested on simulated data

## Ground rules

- **No Apple credentials.** CarPlay needs an authorised accessory identity. This project does not supply, request, link to or help extract one. Do not post keys or certificates in issues.
- **No firmware, dumps or carved binaries.**
- **No VINs, serial numbers, pairing records or raw logs** in issues.
- **Parked or bench testing only.** The reversing camera and warnings always take priority.
- Say whether a result is reported by others, seen on a bench or seen in a car.

## Licence

[GPL-3.0](LICENSE) for the original text and code here. No third-party source code is included. Apple, CarPlay, Audi and BMW are trademarks of their owners; this project is not affiliated with or endorsed by them.
