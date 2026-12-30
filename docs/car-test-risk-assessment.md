# Testing on the car: risks, failsafe and gates

**Status:** plan, 25 December 2026. Nothing here has been run on a P0614_2 unit. The test unit is the owner's only unit, in the car, with no spare.

Labels: **Confirmed** (reported upstream on another firmware), **Inferred** (our reasoning), **Unknown**.

## The failsafe in one paragraph

Never write to flash. The factory system then stays intact, and recovery is: pull the card, reboot, and if that fails, lock the car and let the unit power down. This covers crashes and freezes. It does **not** cover damaged flash, because no recovery from that has been proven on this unit (see [backup-and-recovery.md](backup-and-recovery.md)). So flash writes are banned, not merely discouraged. The risk is low but not zero.

## What we can rely on

| Fact | Status |
|---|---|
| The DSP's code is loaded from flash at every boot, so a reboot should discard anything changed in DSP memory | Boot load Confirmed on P1001 [1]; the rest Inferred |
| Holding **MENU + main knob + top-right soft key** reboots the unit, even after a graphics freeze | Confirmed on P1001 [2] |
| After ignition off and locking, the unit runs on for minutes, then loses power | Confirmed on P1001 [2] |
| "MMI off" is not a power-down | Inferred upstream [2] |
| P0614_2 runs `copie_scr.sh` from a card | Unknown |
| A stock firmware card restores this unit | Unknown |

The toolkit's runbook says a unit that fails to boot "should fall back to the previous firmware", and otherwise needs the emergency image and physical access to the board [3]. It gives no test evidence, so we do not count it as a failsafe. A first-hand report on a 3G High contradicts it: with a damaged main system, the emergency system did nothing by itself, and the repair needed a serial cable [8].

## Firmware for this unit

The unit shows `HN+R_EU_AU_P0614_2`. In the community version table, `P` means installed at the factory and `K` means installed by an update disc [9]. No part number for P0614_2 was found.

| Version | Part number | Note |
|---|---|---|
| `HN+R_EU_AU_K0614` | 8R0906961CD | Closest match by number. That it equals P0614_2 is Inferred; confirm with a dealer |
| `HN+R_EU_AU_K0942_4` | 8R0906961FB | Later update, used as the stock baseline by community tools |
| `HN+R_EU_AU_P1001` | none listed | What most upstream research uses |
| `HN+_EU_AU3G_K0614` | 8R0906961**CE** | **Wrong branch** (A4, A5, Q5, Q7) |

Treat any firmware change as one-way. We found no first-hand report of reinstalling the same or an older version on an A6 with this firmware.

## Engineering menus

Neither the green nor the red menu has been enabled or opened on this car, and **no gate needs them**.

- **Green (settings, diagnostics):** off until enabled. Enabling it is a permanent change, so not this weekend. Later, prefer VCDS or ODIS: `5F`, adaptation channel 6, `0` to `1`, noting the old value first. One forum post says channel 5 on some A6s.
- **Red (versions, updates):** guides give only a key combination, so it appears to need no enabling. Leave it to the specialist. Never choose Update or Bootloader.
- **Keys:** a C7 3G+ project lists CAR + BACK for red and CAR + MENU for green [10]. Other sources disagree, so do not experiment.
- **Scripts that enable the green menu:** avoid the ZIP offered through vag-coding.net; it names no author, checksum or description of its changes. The open-source [50bvd activator](https://github.com/50bvd/mmi3g-green-menu-activator/tree/61744f0e108c6841e694b4654cb878aea3391b36) (1.2.0) passed our simulated tests: one setting changed, backup first, reversible. A power cut can leave its two databases disagreeing until it is run again. No report of it on P0614_2 was found.

## Risk register

| # | Risk | Effect | Way around it | What remains |
|---|---|---|---|---|
| 1 | Flash gets written and the unit will not boot | Loss of MMI; specialist repair | No flash writes. No toolkit module that installs to flash, no remount of `/mnt/efs-system`, no firmware update | Very low if the ban holds |
| 2 | The card starts a firmware update | As 1 | The card must not contain `metainfo2.txt` or `SwdlAutoRun.txt`. Never use an update card as the test card | Very low |
| 3 | A crash writes to flash anyway: the factory dumper saves crash files to `/HBpersistence/core` [4] | Flash slowly fills | Check free space first. Stop after two crashes. Do not delete anything there without looking | Low |
| 4 | Unit freezes | No screen, audio or controls until reboot | Recovery steps below, practised at Gate 1 | Low |
| 5 | The unit resumes a bad clip after reboot and crashes again (Inferred) | Repeated crash | Take the card out **before** rebooting | Low |
| 6 | Camera, parking display or warnings unavailable | Unsafe manoeuvring | Stationary only. Check the camera after every gate before driving | Low |
| 7 | The hybrid starts its engine by itself while in Ready mode | Carbon monoxide in a closed space | Test outdoors. Selector in P, parking brake on | Low |
| 8 | 12 V battery runs down | Resets, faults, power loss mid-test | Use a suitable 12 V charger at the points in the owner's manual. Keep sessions short. Never touch the high-voltage system | Low |
| 9 | Offsets from another firmware are used | Wrong memory changed; freeze or worse | No memory writes until our own binaries are mapped and hash-checked | None this weekend: not attempted |
| 10 | A dump exposes private data | VIN, Wi-Fi and password files leak | Do not use the toolkit's `system-info` module: it copies all of these [5]. Copy only named decoder files. Never publish them | Low |
| 11 | Card pulled or corrupted during a write | Bad dump | Fresh FAT32 card. Wait for a "done" file. Copy twice and compare hashes | Low |
| 12 | An untrusted ready-made script runs as root | Anything, including 1 | Run only a short script we can read in full. No paid or prebuilt "emergency" scripts | Low |

## Recovery steps

Use these in order. Stop at the first that works.

1. Take the card out. Wait 30 seconds.
2. Hold **MENU + main knob + top-right soft key** until the unit restarts.
3. Ignition off, take the key away, lock the car, and leave it for at least 30 minutes. The exact time on this car is unknown.
4. Still broken: stop testing. Do not try a firmware card as an experiment. Take it to a specialist, and tell them no flash was written.

Do not pull fuses or disconnect a battery as a shortcut on this car.

## Gates

Each gate must pass before the next. A failure ends the session, except where Gate 2 says otherwise.

### Gate 0: at the desk
- Record the exact software version and take photos of the current settings.
- Identify the correct stock firmware for this exact unit (see above), and a specialist who can recover a 3G+ **over serial**. These are insurance, not something to try out.
- Prepare a fresh FAT32 card.

### Gate 1: practise the recovery, change nothing
- Check radio, navigation, reversing camera, parking sensors and sound. Write down the results.
- Reboot with the key combination. Repeat every check.
- Lock the car, wait for power-down, repeat every check.

**Pass:** both routes return a fully working unit. **Fail:** no further testing. This gate is the failsafe; without it there isn't one.

### Gate 2: a normal video, no code
- Make the clips with `python3 tools/make_test_clips.py`. Put **only** `1-baseline.mp4` on the card, then run `python3 tools/car_card.py check <card>`.
- Play it from the card with the factory player. One white bar shows it is clip 1.
- Photograph the red box. Square means the MMI stretched 720 back to full width; narrow means it did not. Note any black edges.

**Pass:** it plays, and all checks still pass. This is the control for Gate 4. Whether the factory menu plays such a file on P0614_2 is Unknown. If it is simply refused, continue to Gate 3 but skip Gate 4.

### Gate 3: copy the decoder files off
- [`card/run.sh`](../card/run.sh) copies named files to the card and compares checksums: `/etc/NvDspCodecs.elf`, the `io-media-nvidia` program, the display drivers, two configuration files and the version file. It writes only to the card. It also reads the iPod driver's status file and keeps only the section about an Apple authentication chip.
- Build it with `python3 tools/car_card.py build`, copy the two files to an otherwise empty card, then run `python3 tools/car_card.py check <card>`.
- Insert the card into the **running** unit, about three minutes after start-up; upstream says a card already present at start-up does not run [6].
- Nothing appears on the screen. Wait five minutes, then take the card out.
- At the desk, run `python3 tools/car_card.py verify <card>`. It also says which of the eight video files equal the P1001 ones that the full-width Android Auto projects depend on. If files are reported missing, their paths differ on P0614_2, or the unit had hidden them: upstream saw some programs disappear from view about three minutes after start-up.

**Pass:** `verify` reports every file OK, and all checks still pass. Reading system memory is not part of this: scanning all RAM froze a P1001 unit [1].

**Optional, once this passes:** the full flash backup card in [backup-and-recovery.md](backup-and-recovery.md). It is also read-only, but takes longer and holds private data. Use a separate, empty card. That card repeats this file copy first, so one insertion can do both.

### Gate 4: ask the factory decoder about CABAC
The P1001 player accepts Baseline **or a stream with the `constraint_set0` flag** [7]. The DSP image also names an H.264 Main task, whose purpose is undocumented [7]. So an ordinary clip might reach the DSP without any patch.

Put **one clip at a time** on the card, with the card out and a reboot between them. The MMI may open every video on a card as soon as it goes in [Inferred], so several clips on one card would defeat the order. Each clip shows its number as white bars and changes one thing from the clip before:

| Clip | What is new | Expected |
|---|---|---|
| `1-baseline` | control | plays |
| `2-main-label-noflag` | labelled Main; the content is still Baseline | refused |
| `3-main-label-flag` | adds `constraint_set0` | shows whether the flag passes the player's check |
| `4-main-cabac` | adds CABAC | Unknown |
| `5-high-label-cabac` | labelled High | Unknown |
| `6-high-8x8` | adds the 8×8 transform | Unknown |

If clip 3 is refused as well, stop: the flag does not help on this firmware.

| Result | Meaning |
|---|---|
| Correct picture | The factory decoder handles that feature. A major result |
| Refused at once | Probably the player's check. Says nothing about the DSP |
| Black or corrupt picture | The DSP probably cannot decode it |
| Freeze | Recovery steps; end the session |

A correct picture proves only that these synthetic clips decode. It does not show that a real CarPlay stream would.

Setting the flag on a CABAC stream makes it deliberately false about its own contents, so a freeze or crash is a realistic outcome. That is why this comes after Gates 1 to 3.

### Not this weekend
- Any DSP or `io-media` memory write. It needs addresses from Gate 3's files, then the ladder in [dsp-load-and-recovery.md](dsp-load-and-recovery.md).
- Loading `c64avc` onto the DSP. That document requires a proven recovery path **and a spare unit** first.
- Any flash write, firmware update or activation change.

## Sources

Read on 25 December 2026, pinned to the revision read.

1. rivit98, [hw-vid-research.md](https://github.com/rivit98/audi-MMI-tools/blob/700e1790d77ba765d8ca9e289b1339e2b3defc73/docs/hw-vid-research.md)
2. rivit98, [power-onoff.md](https://github.com/rivit98/audi-MMI-tools/blob/700e1790d77ba765d8ca9e289b1339e2b3defc73/docs/power-onoff.md), section 2
3. MMI3G-Toolkit, [FLASH_RUNBOOK.md](https://github.com/nbradford/MMI3G-Toolkit/blob/a56c06420761b897287a8acc111258301da03408/docs/FLASH_RUNBOOK.md), Troubleshooting
4. rivit98, [native-apps.md](https://github.com/rivit98/audi-MMI-tools/blob/700e1790d77ba765d8ca9e289b1339e2b3defc73/docs/native-apps.md), section 5
5. MMI3G-Toolkit, [sysinfo_dump.sh](https://github.com/nbradford/MMI3G-Toolkit/blob/a56c06420761b897287a8acc111258301da03408/modules/system-info/scripts/sysinfo_dump.sh)
6. MMI3G-Toolkit, [README.md](https://github.com/nbradford/MMI3G-Toolkit/blob/a56c06420761b897287a8acc111258301da03408/README.md)
7. rivit98, [phone-mirroring.md](https://github.com/rivit98/audi-MMI-tools/blob/700e1790d77ba765d8ca9e289b1339e2b3defc73/docs/phone-mirroring.md), section 2.1
8. mmi3g-endgame, [FLASHING.md](https://github.com/rtammekivi/mmi3g-endgame/blob/6e5661f4b86700434ac5649254153640f39ec0cf/FLASHING.md), "If it does not boot"
9. Wikipedia, [Multi Media Interface](https://en.wikipedia.org/wiki/Multi_Media_Interface), partial list of MMI firmware updates
10. audi-c7-4g-tools, [README.md](https://github.com/MrFr33man123/audi-c7-4g-tools/blob/3a75615d334f48df4dc37a4a8a9d2e9b7cbd38c3/README.md)

Risks 5, 7 and 8 are our own reasoning, not taken from these sources.
