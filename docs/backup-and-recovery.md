# Backing up the unit and recovering it ourselves

**Status:** Updated 31 December 2026. The backup card has now **run on the car**
(30 December): a full 128 MB flash image was captured and verified — both reads
matched and both boot images are complete — and is held offline, never committed.
The dump showed **no onboard Apple authentication chip**. The **restore** steps
below are still unproven on a 3G+ (shown only on a 3G High, not by us), so a
backup is still not by itself a failsafe.

Labels: **Confirmed** (reported upstream on the unit named), **Inferred** (our reasoning), **Unknown**.

## SD card: slot, timing and troubleshooting

Field notes from the 30 December run and from preparing the probe card afterward.

- **Slot:** use the **top SD slot (SD1)**. The boot-time script launcher
  (`proc_scriptlauncher`) runs the card's launcher from it; the lower slot and the
  glovebox reader are not the boot-run path.
- **Timing:** boot the MMI **fully** (~3 min) and only *then* insert the card. A
  card already in at startup does not run.
- **Card:** a quality Class-10 SDHC (≤32 GB), **FAT32**, and **empty**. `run.sh`
  early-exits if a previous capture (`mmi-copy` / `mmi-backup` / `mmi-fs`) is still
  on the card, so reusing a card means wiping it first.
- **macOS gotcha (clearing a used card):** files the MMI wrote come back with the
  `uchg` (user-immutable) flag, so `rm` fails with "Operation not permitted".
  Clear it first — `chflags -R nouchg <dir>` — or relocate with `mv` rather than
  deleting.
- **The iPhone only charges on the AMI port** with stock firmware and shows no
  Trust prompt. That is expected: stock speaks the legacy iPod/iAP protocol, not
  usbmux. Whether the AMI→USB path enumerates the iPhone as USB **data** at all is
  the first thing to settle back at the car; the read-only probe card
  [`card/usbprobe.sh`](../card/usbprobe.sh) answers it (look for Apple VID
  `0x05ac`).

## Short answer

| Question | Answer |
|---|---|
| Can we copy the whole flash chip from the car? | **Yes — done.** The unit exposes it as one 128 MB device, `/dev/fs0` [1]; the backup card read it on P0614_2 on 30 December and `verify` passed |
| Can the unit boot from the backup on an SD card? | No route found. Card scripts need the MMI's normal software to be running already [2] |
| Does it have a built-in second system? | Yes. A small emergency system sits in its own area of flash [2][3] |
| Does that system repair the unit by itself? | Do not count on it. On a 3G High with a damaged main system it did nothing and shut down after about a minute [2] |
| Can we restore from the backup? | Yes in principle: a serial cable starts the emergency system, which writes the main system back from an SD card. Done on a 3G High on 19 December 2026 [2] |

So the backup is worth having, but **a backup alone is not a failsafe**. It becomes one only when the serial route has been shown to work on this unit.

## What is on the flash chip

Start addresses up to `efs-system` agree between two sources [3][4]. The 30 December backup bore this out on P0614_2: `verify` found complete QNX boot images at the `ifs-emg` and `ifs-root` addresses below. The restore-side addresses are still unproven (see Step 3).

| Area | Start | What it is | Can we restore it? |
|---|---|---|---|
| `ipl` | `0x00000000` | First boot code | **No.** If this breaks, the serial route is gone too |
| `fpga`, `fpga-emg` | `0x00040000`, `0x00100000` | Chip configuration, normal and emergency | Avoid |
| `ifs-emg` | `0x001C0000` | Emergency system | **Never touch.** It is the way back |
| `ifs-root` | `0x00680000` | Main system | Yes, by the serial route (Confirmed on 3G High, at that unit's own address) |
| `efs-extended` | `0x03100000` | Extra files | Inferred |
| `efs-system` | `0x03D00000` | Programs, including the video files | Inferred |
| `efs-persist` | `0x06200000` | Settings, VIN, keys | Belongs to this one unit |
| `bios` | `0x07F00000` (from the 3G High; Inferred here) | Unit data such as the Bluetooth address | Belongs to this one unit |

Not in this backup: the hard disk (maps, music, some services), and the separate controller chips. A 3G High and a 3G+ use **different addresses** for the main system. Copying a command from a 3G High guide would write to the wrong place.

## Step 1: make the backup

The card first copies the video files ([`card/run.sh`](../card/run.sh)), then [`card/backup.sh`](../card/backup.sh) reads the whole chip to the card twice. It writes nothing to the unit. An Android Auto project for the BMW CIC, a sibling unit, also has an optional raw `/dev/fs0` copy and notes that it takes minutes ([installer script](https://github.com/josemalm32/bmw-cic-androidauto/blob/aff89365cbe45396c507239838823a66d106ce5a/installer/copie_scr.plain.sh)).

1. Do this only after Gates 1 to 3 of the [risk assessment](car-test-risk-assessment.md) pass.
2. Run `python3 tools/car_card.py build-backup`. Copy the three files to an empty FAT32 card with at least 1 GB free, then run `python3 tools/car_card.py check <card>`.
3. Insert it into the running unit. Nothing appears on the screen, and the MMI may be slow. The time needed is Unknown, so allow 30 minutes, with the 12 V supply covered as in the risk assessment.
4. At the desk, run `python3 tools/car_card.py verify <card>`. It compares both reads and checks that both boot images are complete. If it says the backup did not finish, use an empty card and allow longer.

On the 3G+ the main system carries no checksum over its contents [5], so matching reads are the main evidence that the copy is good.

**The backup contains your VIN, Wi-Fi keys and phone data, and Audi's firmware.** Keep two copies offline. Never publish it or send it to a stranger. `.gitignore` blocks `*.bin`, but do not store it in this repository.

## Step 2: prove the way back, without flashing anything

This needs access to the back of the unit, so it is a job for a bench or a specialist. On the 3G High it went like this [2]:

1. Connect a **3.3 V** USB serial adapter (115200 baud). An RS-232 level adapter can damage the unit.
2. Hold the unit's receive line to ground while restarting. It stops at a `=>` prompt.
3. `boot 1c0000` starts the emergency system and gives a command prompt.
4. **Rehearsal ends here.** List the SD card, restart normally, and check that everything works.

If the rehearsal works on this unit, we have a proven way in. The connector pins for this 3G+ are **Unknown**: the published ones are for a 3G High and must be checked on this unit first.

## Step 3: restore, only if the main system is broken

The 3G High restore used Audi's own tool from the emergency system: `flashit`, which erases, writes and checks one area [2]. For this unit the area would be the main system at `0x00680000`, once our backup confirms that address. We are not publishing a ready-to-paste command, because it has not been tested on a 3G+ and a wrong address destroys something else.

Never write `ipl` or `ifs-emg`, and never write the full 128 MB image back in one go.

## What this changes

| Situation | Way back |
|---|---|
| Freeze or crash, nothing written | Reboot |
| Main system damaged | Serial route, once rehearsed. Before that: specialist |
| First boot code or emergency system damaged | Specialist with a chip programmer, using our backup |
| Hard disk or controller chip damaged | This backup does not help |

The ban on flash writes stays until all of these are true: a verified backup, a successful rehearsal on this unit, and preferably a spare unit.

## Sources

Read on 25 December 2026, pinned to the revision read.

1. MMI3G-Toolkit, [processes.txt](https://github.com/nbradford/MMI3G-Toolkit/blob/a56c06420761b897287a8acc111258301da03408/research/live-system-dump/processes.txt) and [mounts.txt](https://github.com/nbradford/MMI3G-Toolkit/blob/a56c06420761b897287a8acc111258301da03408/research/live-system-dump/mounts.txt) from a running 3G+: one 128 MB flash device, with `efs-system` mounted from `/dev/fs0p2`
2. mmi3g-endgame, [FLASHING.md](https://github.com/rtammekivi/mmi3g-endgame/blob/6e5661f4b86700434ac5649254153640f39ec0cf/FLASHING.md), "If it does not boot" (3G High; the project says it does not support the 3G+)
3. K. Gliana, [Recovering a dead MMI 3G and 3G Plus](https://pdfcoffee.com/how-to-recover-a-bricked-audi-mmi-3g-or-3g-plus-pdf-free.html), version 3, 2015
4. MMI3G-Toolkit, [FIRMWARE_UPDATE_FORMAT.md](https://github.com/nbradford/MMI3G-Toolkit/blob/a56c06420761b897287a8acc111258301da03408/research/FIRMWARE_UPDATE_FORMAT.md), flash partition layout (from a 9498 update)
5. MMI3G-Toolkit, [verify_ifs.py](https://github.com/nbradford/MMI3G-Toolkit/blob/a56c06420761b897287a8acc111258301da03408/tools/verify_ifs.py) (seen on K0942 images)
