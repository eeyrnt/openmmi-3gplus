# DSP load and recovery

**Status:** design, 23 December 2026. Nothing here has been built or run on a head unit. Every address and mechanism is from the P1001 unit documented by [audi-MMI-tools](https://github.com/rivit98/audi-MMI-tools/tree/bb98d0d04b5a481b38012024b728e05312bf0fb3/docs), and must be re-confirmed on P0614_2 before any write.

Labels: **Confirmed** (reported upstream on P1001), **Inferred** (our reasoning), **Unknown**.

## 1. The guarantee everything is built on

The 3G+ loads its video DSP firmware from flash at every boot: `/sbin/NvElfLoader -f /etc/NvDspCodecs.elf` pushes the image over PCI once during start-up [Confirmed, P1001]. There is no known command to reload it at runtime [Confirmed: none found].

The useful half of that is a safety property:

> **As long as we only ever write to volatile DSP/RAM and never to flash, a power-cycle should restore the factory firmware.** This is inferred from the boot-load mechanism, not yet proven on P0614_2; Stage R1 proves it before anything relies on it.

So the whole early programme rests on one rule: **touch nothing persistent.** No writes to `/etc`, no re-flash, no SD image edit. If a live write hangs the DSP or the unit, recovery should be a reboot, with the stock image reloaded from flash. One exception to "nothing persistent": when a program crashes, the factory dumper itself writes a crash file to `/HBpersistence/core` on flash [Confirmed, P1001]. For testing in the car, see [car-test-risk-assessment.md](car-test-risk-assessment.md).

This guarantee is only as good as its proof. Before relying on it (Stage R1 below), we deliberately scribble on a known, unused DSP word, power-cycle, and confirm it reads back at its factory value. Until that passes on P0614_2, assume nothing.

## 2. Mechanisms available

### 2a. Live read/write over PCI [Confirmed on P1001]
The DSP's memory is reachable from the SH-4 while the unit runs:
- **BAR0**: a 4 MB window onto DSP space.
- **BAR1**: registers from `0x01800000`; the page register **DSPP** at `BAR1+0x41fff8` selects which DSP region BAR0 maps.
- The display driver **`devg-NVTS`** owns this path (`/dev/nvdsprm0`). It must be SIGSTOPped while DSPP is moved, and the window restored within **under 1 ms**, or the driver reads through the wrong page [Confirmed: documented constraint].

This is how the A6 project changed DSP table words to get 800-wide video. It moved a handful of words. A decoder is ~1.1 MB of code plus working memory — the same primitive, vastly more of it.

### 2b. Boot-time load [Confirmed]
`NvElfLoader` reads the ELF from flash at boot. On a 3G High the image's load records carry no checksum, and a modified image has run in a car ([mmi3g-endgame](https://github.com/rtammekivi/mmi3g-endgame/blob/6e5661f4b86700434ac5649254153640f39ec0cf/research/NvDspCodecs.md)); on P0614_2 this is **Unknown**. A path link from SD cannot redirect `/etc` [Inferred]. So boot-time injection is not an available path today; it would need a flash change, which breaks Section 1 and is out of scope for bench bring-up.

### 2c. What BMW does, and why we don't copy it
BMW's `dspload` links a blob into the DSP image and restarts the DSP; `cicaalive` feeds it live. Both are PolyForm Noncommercial — **not reused here** — and both assume a DSP-reboot path with no known Audi equivalent short of a full head-unit boot. We take the live-PCI route instead.

## 3. The discipline: read -> save -> verify -> restore

Every byte we change follows the same loop, no exceptions:

1. **Read** the exact region's current contents first.
2. **Save** them to a restore map (in SH-4 RAM, and to the host over the debug link where possible) before writing anything.
3. **Write** the new contents.
4. **Verify** by reading back and comparing.
5. On exit, error, or any stop rule: **restore** every saved span and verify again.

The restore map is the ground truth for Tier 0 recovery. One entry per touched span:

```
{ dsp_addr, length, original_bytes[], written_crc32 }
```

Nothing is written before its original is captured and the entry committed. A write whose save step failed does not happen.

## 4. Loading: a risk ladder, lowest rung first

We do not start by loading a decoder. We climb:

| Rung | What is written | Reversible by | Risk |
|---|---|---|---|
| L0 | nothing — read-only survey | — | none |
| L1 | rewrite saved words with their **own** values | Tier 0 | proves the write+restore loop is exact |
| L2 | **table data** only (e.g. the 800-wide words) | Tier 0 / reboot | low — no code, no cache issue |
| L3 | decoder **code** into a proven-free SDRAM region, no entry redirect | reboot | medium — cache coherency |
| L4 | redirect one entry point to the loaded code | Tier 0 / reboot | high — this is where a hang happens |

Each rung must pass on the bench, with full recovery demonstrated, before the next. L4 is the first rung that can actually hang the DSP, and it is the last one attempted.

## 5. The two primitives that bite

**DSPP paging under load.** Moving the BAR0 page while `devg-NVTS` is live corrupts the display unless the driver is SIGSTOPped and the page restored within ~1 ms [Confirmed]. Every multi-page transfer is therefore a sequence of short, bounded critical sections, never one long stall — the reversing camera and the display must never be blocked (Section 7).

**Stale instruction cache.** The DM642 caches code in L1P/L2. Writing new bytes to a code region over PCI does not invalidate those caches, so the DSP may keep running the old code [Inferred]. Code writes (L3+) are only valid when the region is proven not cached, or after a cache operation we can trigger — which we have no handle on yet [Unknown]. **This is why table data (L2) is the safe first target and code (L3) waits until the cache question is answered.**

## 6. Recovery tiers

Cheapest to heaviest. Each must be proven *before* the write that might need it.

| Tier | Trigger | Method | Proven by |
|---|---|---|---|
| 0 | stop rule, clean exit | replay the restore map over PCI, verify | the L1 self-write test |
| 1 | DSP or unit hung | power-cycle; `NvElfLoader` reloads from flash | the Section 1 scribble-and-reboot test |
| 2 | won't boot cleanly | SD / factory recovery image | **must exist and be tested before L3** |
| 3 | bricked | spare unit; JTAG / bench re-image | spare unit in hand before any bench write |

**Rule:** do not perform a write at rung Ln until the recovery tier covering its failure mode has been demonstrated on *this* firmware. L2 needs Tiers 0–1 proven. L3/L4 need Tier 2 proven and a spare unit (Tier 3) on the shelf.

## 7. Preconditions and stop rules

Before any write (all stages):
- Firmware files are hash-locked; the address set **refuses to run** on any file-hash mismatch.
- The DSP is idle for the operation, or the target region is proven unused including while the radio plays.
- The car is parked. The reversing camera and every warning keep priority; no critical section blocks the display path.

Stop at once — run Tier 0, then Tier 1 — if:
- any touched region reads back wrong,
- the unit freezes, restarts, or loses audio,
- the display or camera stutters,
- the restore map cannot be replayed exactly.

## 8. Bench bring-up sequence (all reversible)

| Stage | Action | Pass condition |
|---|---|---|
| R0 | Map BAR0/BAR1/DSPP on P0614_2; read-only survey | layout matches or differences listed; candidate free region found |
| R1 | Prove scribble-and-reboot (Section 1) | known word restored to factory value after power-cycle |
| R2 | L1 self-write: rewrite saved words with their own values, restore | before == after, bit-for-bit |
| R3 | L2: write the 800-wide table words, run 30 min with radio + media, restore | memory identical afterwards; factory media unaffected |
| R4 | Answer the cache question before any L3 | written-and-cached behaviour understood, or the code route abandoned |
| R5 | L3/L4 only after Tier 2 recovery + a spare unit are in hand | its own written go/no-go |

R0–R2 touch nothing persistent and nothing functional. R3 is the first useful change and is fully reversible. R4 is a gate, not a write.

## 9. Must be confirmed on P0614_2 before any write
1. The BAR0/BAR1 layout and the DSPP register address.
2. That `devg-NVTS` (or its P0614_2 equivalent) owns the window, and its stop/restore timing.
3. That a power-cycle reloads the DSP image from flash (Section 1).
4. A tested Tier 2 recovery (SD / factory) path.
5. A free DSP SDRAM region large enough for the decoder's ~2.75 MiB of frame buffers plus code, proven unused during normal playback.

## 10. Honest unknowns
- Whether any DSP memory is genuinely free during normal operation, or the factory firmware uses all of it.
- Whether instruction-cache coherency can be forced from the SH-4 side at all.
- Whether `NvElfLoader` validates the image (matters only if flash is ever touched — not in this plan).
- Everything above is P1001; **P0614_2 is unmapped.**
