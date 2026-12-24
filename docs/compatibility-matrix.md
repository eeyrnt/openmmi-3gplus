# P0614_2 vs P1001 compatibility matrix

Reviewed 24 December 2026. **Almost everything about P0614_2 is `unknown`** — no
P0614_2 firmware has been inspected. P1001 entries are upstream reports, not
re-verified here. This matrix exists to be filled in once P0614_2 files are
lawfully obtained and run through [`tools/fw_inventory.py`](../tools/fw_inventory.py).

Legend: ✅ reported present/known (P1001) · ❓ unknown · ⚠️ known gap.

## Components

| Component | P1001 | P0614_2 | Why it matters |
|---|---|---|---|
| Media host `io-media-nvidia` | ✅ exists; rejects Main/High/Extended | ❓ | Where the profile check lives; Stage-0 diff target |
| DSP codec image `/etc/NvDspCodecs.elf` | ✅ loaded once at boot | ❓ | Holds the Baseline decoder + `TSK_H264MP`/`TSK_H264BP` tasks |
| Baseline decoder `IS_H264_BP_Dec_C64x` | ✅ named | ❓ | Factory decode path |
| `TSK_H264MP` task | ✅ named (name only; unproven) | ❓ | Might indicate Main support; must inspect code |
| CABAC / 8×8 transform in DSP image | ❓ (not confirmed on P1001) | ❓ | If present, a factory High path may exist (port-plan §1) |
| `NvElfLoader` boot load | ✅ `-f /etc/NvDspCodecs.elf` over PCI | ❓ | Basis of the reboot-restore property |
| BAR0/BAR1 window + DSPP register | ✅ BAR0 4 MB; DSPP `BAR1+0x41fff8` | ❓ | Live read/write primitive; recovery §9 |
| Display driver `devg-NVTS` (`/dev/nvdsprm0`) | ✅ owns the window; <1 ms stop/restore | ❓ | Name and timing may differ on P0614_2 |
| 800-wide video via RAM change | ✅ reported (Android Auto, Baseline) | ❓ | Output path reuse |
| Free DSP SDRAM for a decoder | ❓ unmapped even on P1001 | ❓ | ~2.75 MiB frame buffers + code must fit |

## Decoder feasibility (hardware-independent, established here)

| Question | Answer | Evidence |
|---|---|---|
| Does `c64avc` decode High/CABAC correctly? | Yes, byte-exact vs FFmpeg on synthetic 800×480 | [validation.md](validation.md) |
| Does `c64avc` decode Baseline/CAVLC? | **No** — CABAC-only | [validation.md](validation.md) |
| Does the iPhone CarPlay stream use B-frames? | ❓ must confirm on a real capture | port-plan Stage 2 |
| Real-time on the DM642? | ❓ not estimated yet | see below |

## Estimating DM642 performance legitimately (port-plan Stage 5)

Accurate DM642 timing **is** reachable with legitimately available, free TI tools:

- **C6000 Code Generation Tools v7.4.24** — compiler/assembler/linker; free
  download for Windows/Linux/macOS; requires CCS v4+.
  <https://www.ti.com/tool/download/C6000-CGT/7.4.24>
- **Code Composer Studio** ships a **DM642 Device Cycle-Accurate Simulator**
  (TMS320C6000 ISS, [SPRU600](https://www.ti.com/lit/ug/spru600i/spru600i.pdf));
  listed among supported C6000 simulators in CCS v3.3/v4.2 materials.

**Limits to be honest about:** a cycle-accurate simulator models the CPU pipeline
and local memory, not real external-memory/DMA contention on the physical DM642,
and not the factory firmware running concurrently (audio tasks, display). So the
simulator gives a clean-room **estimate and an upper bound**, not a guarantee that
the decoder keeps up alongside the stock workload. Confirm the DM642 simulator
still ships in the current CCS before relying on it (sources are v3.3/v4.x-era).

## How to fill this in

1. Obtain P0614_2 files lawfully (or dump the unit — see the README).
2. `python3 tools/fw_inventory.py <extracted-dir>` to list the media host, DSP
   image and codec tasks with SHA-256, secrets flagged and never read.
3. Diff those against the P1001 facts above; replace ❓ with evidence.
