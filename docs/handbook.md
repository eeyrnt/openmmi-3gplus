# OpenMMI | Audi A6 C7 Hybrid research and development handbook

**Revision 1.0 · 23 December 2026 · Status: feasibility research**

> [!NOTE]
> This is the original handbook, published with the owner's name and country removed. **Parts of it are out of date.** Read the [findings](findings.md#7-corrections-to-the-handbook) for corrections and the [decoder port plan](decoder-port-plan.md) for current work.

**Decision:** Start with a desktop replica of the Hybrid screen and a read-only compatibility inventory. Use the new native MMI work as the primary technical reference. Keep the existing firmware in place. Do not run the P1001 demonstration on the target car.

The original question was whether the facelift A6's CarPlay functionality could be brought to the earlier A6. The most valuable new evidence is a different route. A developer demonstrated a native receiver for Android Auto on a related 3G+ unit. That gives us a way to study the display, controls and audio independently of the much harder question of obtaining an authorised CarPlay receiver.

This document is a research record and implementation specification. It contains no firmware, executable, validated installation procedure or claim of a working OpenMMI build.

## 1. Start here

### First working session on the Mac

| Order | Work | Deliverable and completion condition |
|---|---|---|
| 1 | Locate the earlier OpenMMI workspace and any existing code. Record the current branch, revision and tests before creating a duplicate project. | A baseline note saying exactly what exists. The earlier handoff alone does not establish that code was written. |
| 2 | Record the exact revisions of the public references in section 15. Review their licences and build scripts as text before executing anything. | A source register with immutable links, licence scope and files reviewed. |
| 3 | Implement a local inventory utility for already extracted, authorised files. Start with synthetic fixtures. | Two identical scans give equivalent manifests. A one-file change produces one reported modification. |
| 4 | Build an 800 × 480 desktop preview with a stock-style Hybrid view, a detailed view and a data-unavailable state. | Keyboard selection, back navigation and missing-data tests work without a car. |
| 5 | Document whether an authorised CarPlay integration route is available and what it requires. | Written go, hold or unknown decision. No assumption that a compiler or USB cable grants access. |
| 6 | Compare the actual P0614_2 inventory with the reference when files become available. | A component-level table of matches, differences and unknowns. A matching family name cannot pass this test. |

**First demo:** Start with no data, replay a simulated transition from electric drive to regeneration, then stop the feed. The display must remove stale measurements and label the simulation throughout. This exercises the UI without claiming access to the Audi battery.

### Next parked-car session

- [ ] Photograph the version screen and compare every character against section 2. Record the navigation database separately.
- [ ] Export the identification pages for 5F and 47 from OBDeleven. Record the gateway equipment list if already available. Redact VIN, serial numbers, paired devices and locations before sharing.
- [ ] Save the existing 5F configuration backup if supported. Record its date and coverage. It cannot restore a damaged firmware image.
- [ ] Photograph the AMI socket, cable label and far end. Identify the connector and whether it already carries digital media. Do not buy an adapter based on the socket shape alone.
- [ ] Capture the stock Hybrid page, its battery segments, energy arrows and labels. Record any existing parked-state changes. Do not force the engine, battery or transmission into a particular state.
- [ ] Check whether a named high-voltage battery SOC reading is available in existing read-only diagnostics. Record controller, exact label, units, precision and an approximate timestamp with the stock display observation.
- [ ] Photograph the stock Bluetooth playback page and record title, artist, album, elapsed time, artwork, next-track behaviour and iPhone/iOS version. Repeat with a familiar local file containing embedded artwork if existing equipment supports it.
- [ ] Note WLAN settings and whether an ordinary phone can join. Record only the result. Do not share passwords or device identifiers.
- [ ] Document baseline behaviour of the factory menus, Radio, Media, Hybrid, phone, parking display and camera if fitted. Use existing observations for any function requiring movement.

**No coding changes are needed for this session.** Keep the vehicle stationary. Stop if there is a warning or low-voltage concern. A hybrid can start its engine unexpectedly when ready. Avoid running it in enclosed spaces. No interaction with high-voltage components is required.

## 2. Target identity and evidence quality

Values below come from the project conversation and earlier transcriptions of owner photographs. The images were not independently re-read for this edition. Reconfirm identifiers before matching any software.

| Field | Current project record | Interpretation |
|---|---|---|
| Vehicle | Late 2013 Audi A6 C7 / 4G Hybrid | Preserve Hybrid functions and local navigation configuration |
| Infotainment | MMI Navigation Plus 3G+, J794, diagnostic address 5F | Earlier generation than MIB2 High |
| Train | HN+R_EU_AU_P0614_2 | Primary comparison target |
| Reported 5F hardware | 4G0 035 764 H, H50 | Diagnostic revision, no established mapping to a physical board revision |
| Reported 5F software | 4G0 035 764 L, 0659 | Keep this identifier separate from the train suffix |
| Component string | H-BNT-RW | Preserve literally. EU and RW alone cannot establish a mismatch or justify region changes. |
| Maps | 8R0060884AS, SM 5.5.6 | Earlier transcription, unrelated to proof of CarPlay support |
| Sound | Bose | Validate at system level, including volume, prompts and source restoration |
| Interfaces reported | AMI, WLAN settings, Bluetooth, dual SD, SIM, rotary controller and MMI Touch | Presence does not establish protocol support |
| Owner equipment | Mac, iPhone and OBDeleven | Android phone needed only for reproducing Android-specific behaviour |
| Screen | 800 × 480 working design target | Confirm panel and usable viewport before final layout |
| Unresolved | Exact board, USB capabilities, installed libraries, rear entertainment, camera equipment, real signal access | Do not infer these from another A6 |

### Reference systems

| Reference | Use | Boundary |
|---|---|---|
| rivit98 A6 C7, HN+R_EU_AU_P1001, MU 1072, E1, navigation part 9411, no rear screens, Redmi Note 8 Pro on Android 11 [1] | Direct native application and projection evidence | One reported configuration. E1 and H50 belong to potentially different identification schemes. |
| HN+R_EU_AU_K0942_4 | Later 3G+ comparison candidate from earlier research [5] | No upgrade recommendation or assumption that every Toolkit observation came from this exact build |
| Toprr 2018 A6 Avant C7.5, MHI2_ER_AU57x_K3663_1 [7] | Functional reference for CarPlay integration, graphics and telemetry | Different hardware and application stack. Its code and resources are not drop-in components. |

Evidence labels used throughout the project should be **owner-reported**, **upstream-demonstrated**, **documented requirement**, **hypothesis**, **locally reproduced** or **blocked**. A source mention is weaker than a measured result. Only tests with recorded build, configuration and logs qualify as locally reproduced.

## 3. Goals and constraints

1. **Long-term goal:** wired Apple CarPlay using the stock retractable display, controller, audio and microphone, ideally without an external receiver. Explore wireless separately if the radio and authorised integration support it.
2. **Independent goal:** determine whether Android Auto can run on this exact unit. Use its implementation to learn about native multimedia even if the owner primarily uses an iPhone.
3. **Hybrid:** expose a defensible battery percentage and additional live data without changing powertrain behaviour.
4. **Media:** retain Bluetooth playback and Bose integration while improving typography, metadata, artwork and navigation.
5. **Vehicle appearance:** match the owner's actual paint, wheels, body and Hybrid details. Distinguish an original custom rendering from changing the factory CAR menu.
6. **Studio:** provide a Mac-friendly preview and configuration workflow that does not require an in-car build for every design iteration.
7. **Preservation:** retain ordinary Audi functions, warning visibility, regional settings, camera priority and a predictable exit. No cloud dependency for basic operation.

Initial desktop budget is RM0 using existing devices and free tools. Any spare unit, harness, adapter, commercial SDK, paid service or licensing expense needs a separate decision. There is no credible total price or completion date yet.

## 4. What changed after the Android Auto demonstration

### Native applications [1–4]

The upstream project describes C and C++20 applications built in Docker using a Debian SH4 GCC toolchain. It derives linking information from the reference system's libraries. That reduces reliance on an installed commercial QNX SDK for that particular workflow. It does not make the libraries freely redistributable or guarantee ABI compatibility elsewhere.

| Area | Upstream research | Consequence for OpenMMI |
|---|---|---|
| Platform | QNX 6.3.2 and little-endian Renesas SH7785 / SH-4A | Confirm ELF machine, byte order, imports and runtime versions. A normal Linux SH4 binary is insufficient. |
| Graphics | NV18-class graphics, EGL 1.3, fixed-function OpenGL ES-CM 1.0 and CPU drawing | Begin with flat, pre-rendered assets. Heavy geometry and queued texture uploads reportedly froze the reference unit. |
| Video | DM642 DSP decodes H.264 Baseline. The documented ordinary path reaches 720 × 576. | Codec profile, dimensions, buffering and full-screen performance require separate tests. |
| Full-width output | Approximately 30 fps at 800 × 480 on P1001 required changes to running video components. | Treat full-width mode as unsupported on P0614_2. No cross-version reuse of runtime changes. |
| Responsiveness | A separate live-stream experiment reported approximately 400–650 ms of delay. | Do not assign that number to every mode. Frame rate does not measure end-to-end latency. |
| Audio | Standalone playback and a live SBC path were demonstrated. The tested output can displace radio audio. | Music, mixed navigation prompts, calls and microphone routing each need their own evidence. |
| Controls | Knob and button events were observed while the original HMI could still react. | Dual handling could silently change factory settings. Resolve input ownership before interactive in-car use. |
| Connectivity | Direct Android Open Accessory communication plus a separate phone-side relay experiment | Keep direct receiver and relay benchmarks separate. Neither establishes iPhone compatibility. |
| GPS | Android navigation reportedly used the vehicle GPS. | Evidence of one sensor path only. No inference about BMS access. |
| Launch | Upstream describes removable SD-based applications. | Removable media does not guarantee recovery from a freeze or safe operation on another firmware. |

**Correction to early research:** the GPU and video decoder perform different jobs. The reported H.264 path uses the DM642. An NVIDIA-labelled media process alone does not identify the decoder. Earlier RAM and CPU-frequency estimates should not be used as measured limits for H50.

### What the demo leaves open

The upstream demonstration supports a real phone-to-screen path. It does not certify a production head unit. Treat native navigation prompts, microphone, sustained stability, camera precedence, cluster integration, day/night changes, clean input handling and audio restoration as independent requirements. A successful upstream checklist never substitutes for a local test.

## 5. CarPlay and the MIB2 comparison

Apple's public system presentations [9–10] describe the phone rendering the CarPlay interface and a receiver integrating transport, session control, video, audio and vehicle inputs. The screen does not need touch if the receiver properly supports a suitable controller. Rotate, select and back are the basic interaction model for this project.

### Functional flow

1. The phone and receiver establish a supported connection and negotiate a session through the authorised system.
2. The head unit provides display and control capabilities. The phone renders the projected interface.
3. The receiver presents the video and handles sound categories such as media, speech and calls.
4. Controller actions return to the phone. Voice features require suitable microphone access.
5. The vehicle arbitrates priority for original functions. Disconnecting must restore the factory screen and audio.

Treat MIB2 as a behavioural reference. Toprr documents an already CarPlay-capable MIB2 installation, its overlays and control customisation [7]. This does not provide a portable Apple receiver. We have not extracted a MIB2 receiver, verified its internal component names or obtained source rights. Similar menus and a shared QNX heritage cannot establish binary compatibility.

| Subsystem | What can transfer conceptually | Evidence still required |
|---|---|---|
| Startup and exit | Application lifecycle and display handoff | Normal exit, disconnect, failure and recovery on target |
| Video | Buffering, timing, DSP presentation | Actual negotiated codec profile, resolution, latency and compatibility |
| Inputs | Rotary events and focused selection | Exclusive focus, return behaviour and Siri control |
| Wired link | General USB data capability | AMI cable path, controller roles, drivers, supported networking and accessory communication |
| Wireless link | Existing radio inventory | Supported Bluetooth setup, Wi-Fi capabilities, coexistence and performance |
| Audio | Native playback and volume integration | Concurrent prompts, attenuation, microphone, echo control, calls and Bose behaviour |
| Receiver and authorisation | Apple's published interface model | Authorised implementation, applicable licensing, authentication and hardware requirements |

**Decision rule:** verify an authorised route before allocating significant engineering time to CarPlay-specific work. If it cannot be obtained, mark CarPlay blocked and continue the native applications. No substitution of an Android handshake, firmware activation claim or ordinary iPhone media connection counts as success.

### What to test about AMI

A USB drive playing MP3 files indicates a working media data path through that cable. An iPhone showing track titles demonstrates some accessory communication. Charging demonstrates power only. None establishes all CarPlay requirements. Record the cable type, device, OS version, source selected and exact observed behaviour. For WLAN, distinguish joining an access point from establishing a supported wireless projection session.

## 6. Hybrid dashboard specification

**Question to answer first:** what is the highest resolution of the signal available to the stock infotainment application?

The factory graphic could be driven by a continuous measure, a rounded percentage, an enumerated level or an already rendered state. A battery gauge containing ten segments cannot by itself reveal the precise value within a segment. Toprr's MIB2 work is a useful caution. Only 145 of 717 observed vehicle methods returned valid values in that car [7]. The existence of a method name does not guarantee useful telemetry on a different model.

### Data routes in priority order

1. **Existing Hybrid application model.** Identify documented fields that already supply the factory display. Record representation, units, valid flags, update cadence and any scaling.
2. **Existing read-only infotainment services.** Look for documented, already exposed signals if the panel model is too coarse. Treat unsupported or constant fields as absent until independently validated.
3. **Diagnostic reference.** Use ordinary read-only OBDeleven measurements as a comparison source. A diagnostic controller exposing a value does not imply J794 can read it. A permanent external bridge is a separate design option outside the original hardware-only goal.

### Proposed field dictionary

| Field | Unit or type | Display rule |
|---|---|---|
| Diagnostic HV battery SOC | % | Preserve source label, definition and precision. Never infer decimals. |
| Display or usable SOC | % | Show separately only when its meaning is documented. Do not assume it equals pack SOC. |
| Battery level | Discrete level | Render segments if this is all the source supplies. |
| Energy direction | Enum | Drive, charging, idle or unknown. Use only confirmed source states. |
| Pack voltage | V | Distinguish traction battery from the 12 V system. |
| Pack current | A | Verify sign convention against known states before labelling charge or discharge. |
| Electrical power | kW | When samples are aligned and refer to the same pack, calculate voltage × current ÷ 1000. Label calculated values. |
| Motor mechanical output | kW | Requires a distinct signal. Pack electrical power includes losses and auxiliary loads. |
| Battery temperature | °C | Identify minimum, maximum, average or sensor position. |
| Regeneration | kW or state | Do not call all charging regeneration. The engine may also charge the pack. |
| Health, cell spread, cooling state | Source-dependent | Hide until validated. A single charge level cannot establish state of health. |
| EV distance or range | km | Defer until a documented range signal or a validated estimate exists. No linear SOC multiplier. |

### Validation and fallback

- Collect timestamped pairs from the same operating state. Avoid comparing different physical quantities simply because both are labelled percent.
- For an initial comparison aim for 20 observations across at least three naturally occurring battery levels over multiple sessions. This is a proposed screening test, not statistical proof of accuracy.
- Compare source resolution, update delay, rounding and differences at segment boundaries. A constant result is inconclusive.
- If two sources describe the same quantity, document observed rounding and lag before setting a tolerance. If their definitions differ, keep both names or remove the ambiguous field.
- Track each reading's age. For the desktop demo, mark simulated data stale after three missed expected samples. Real thresholds must follow measured source cadence.
- If the source is missing or invalid, show an em dash with a reason. Zero is a real measurement. Never use zero to represent unavailable data.

Example fixture for the simulator only:

```json
{
  "schema": 1,
  "source": "simulation",
  "time_ms": 12000,
  "expected_period_ms": 1000,
  "battery_level": {"value": 6, "levels": 10},
  "pack_soc_pct": null,
  "energy_direction": "charging",
  "valid": true
}
```

Expected result is six lit segments, unavailable pack percentage and a charging indicator. No 60% claim and no assumption about regenerative braking.

## 7. Media player and artwork

Keep the existing Bluetooth audio path for the first prototype. The application observes authorised metadata and renders its own view. Replacing audio services is unnecessary for a visual proof of concept.

| Stage | Experiment | Pass condition |
|---|---|---|
| M1 | Replay title, artist, album and elapsed-time fixtures | Long text, Chinese characters, missing fields and rapid skips render without clipping or retaining the previous song. |
| M2 | Test embedded cover art on local media | Separate the ability to display artwork from the ability to retrieve it over Bluetooth. |
| M3 | Establish actual phone and receiver metadata capabilities | Record track changes and supported controls. Distinguish audio streaming via A2DP from AVRCP control and optional artwork support. |
| M4 | Local artwork cache | Use provider ID or a normalised artist, album and track key. Avoid mismatching remasters, live recordings and similarly named tracks. |
| M5 | Optional online lookup | Require opt-in, a permitted provider, timeouts and a neutral placeholder when offline. Never upload listening history by default. |
| M6 | Native controls and audio | Verify each action occurs once, volume remains factory-controlled and exit restores the original source. |

Prefer actual embedded or device-supplied art. A permitted local library is the fallback. Evaluate an iPhone companion only if its public APIs expose the needed metadata. Do not assume unrestricted access to other apps. A Gracenote service name alone gives no evidence of accessible images or licence rights.

**Race-condition test:** request artwork for A, then skip to B and C. Return responses in the order C, A, B. Only C may be displayed. Repeat after disconnect and ensure the player clears personal information.

## 8. Vehicle graphics and OpenMMI Studio

Toprr demonstrated Kanzi KZB vehicle models and menu customisation on MIB2 [7]. MIB2 Toolbox documents tools for other graphical resources [8]. The older 3G+ may use different containers or pre-rendered images. The React configurator [11] is inspiration for a browser editor. No compatibility with P0614_2 assets has been established.

**Track A — original custom view.** Use an original or properly licensed illustration matching the pre-facelift A6 Hybrid. Pre-render paint variants, wheel layers and badges. Begin with one static side profile and a separate energy-flow overlay. Match actual colour and wheel design once confirmed. This can proceed without knowing the OEM scene format.

**Track B — factory resource investigation.** Inventory available graphics by signature, dimensions and references. Determine whether the visible car is a still, animation sequence or model. Test lossless decode and re-encode on copies offline before proposing edits. If reliable import and export cannot be demonstrated, retain Track A.

**Studio scope.** A browser preview on the Mac selects paint, wheels, badge, theme and dashboard layout. Export only original assets and versioned settings. Supply a reset preset. Disable unsupported options for each target profile. A desktop export is not an installable firmware image.

**Performance target.** An 800 × 480 RGBA surface needs 1,536,000 bytes, approximately 1.46 MiB before alignment. Two buffers need about 2.93 MiB. Count decoded artwork and textures separately. Keep texture uploads bounded and cache only the active scene until target memory use is measured.

## 9. Proposed software structure

| Component | Responsibility | First output |
|---|---|---|
| Lab | Read-only inventory, comparison, evidence register | JSON manifest and Markdown diff |
| Simulator | Desktop 800 × 480 renderer and deterministic replay | Hybrid, media and disconnected states |
| Core | Input, time, data quality, focus, lifecycle and logging contracts | Platform-independent tests |
| Graphics | Images, typography, animation limits and scene composition | Original vehicle layers |
| Hybrid | Normalised telemetry and units | Replayable view model |
| Media | Metadata state and artwork cache | Offline mock player |
| Connect | Documented transport capability matrix | AMI and WLAN test record |
| Projection | Distinct Android and authorised Apple integration adapters | Requirements and compatibility results |
| Studio | Browser editor and profile export | Versioned preview preset |
| Recovery | Baselines, test stop rules and restoration verification | Signed-off test checklist |

Keep the simulator independent of the QNX build. Use keyboard left and right for rotation, Enter for select and Escape for back. Model the stock interface as a separate owner of the display and input. Include an interruption event that always yields to the factory interface. Keep the target adapter small so the desktop and in-car versions share state rules.

### State transitions

| Current state | Event | Required behaviour |
|---|---|---|
| Factory | User opens app | Enter only after permissions, compatibility and focus are established. |
| Active | Critical factory display requested | Relinquish screen and inputs immediately. No drawing above warnings. |
| Active | Device removed | Clear session, stop playback requests and return control. |
| Active | Data feed lost | Clear stale readings without blocking factory navigation. |
| Any | Unsupported component or runtime failure | Stop custom work and preserve factory control. |
| Interrupted | Factory priority ends | Resume only after verified focus transfer. Otherwise stay in factory mode. |

## 10. Offline firmware inventory specification

The earlier discussion proposed a comparison CLI. This document defines its intended behaviour. No CLI was found in the current scratch workspace. The following commands describe a future interface.

```sh
python3 -m openmmi inventory --root fixtures/reference --out reports/reference.json
python3 -m openmmi inventory --root fixtures/target --out reports/target.json
python3 -m openmmi compare reports/reference.json reports/target.json --out reports/diff.md
```

**Inputs:** owner-authorised, already extracted directories or synthetic examples. Distinguish a complete runtime snapshot from an update package that may omit unchanged files. Record acquisition method, claimed software train, package version, date and completeness. Never infer a component is absent from the installed system solely because it is absent from an update.

**Manifest:** schema version, relative path, byte count, SHA-256 for file identity, detected format, architecture and byte order where applicable, declared dependencies, classified asset type, provenance and parse warnings. Keep output sorted. Separate timestamps from deterministic comparisons.

**Implementation rules:** open inputs read-only, avoid following symlinks, do not execute components, avoid automatic nested archive extraction, limit parser sizes and record unreadable files. Keep original material private. Publish synthetic fixtures, code and sanitised summaries only.

| Family | Candidate evidence | Interpretation |
|---|---|---|
| Runtime | ELF headers, dependencies, JAR, JXE and service manifests | Identify architecture and application boundaries. JXE is not necessarily a standard JAR. |
| Graphics | PNG, JPEG, dimensions, KZB, MCF, CANIM and CFF | Detect by content where possible and mark unrecognised formats. |
| Hybrid | Hybrid, EnergyFlow, Battery, StateOfCharge, DSI | Candidate references only. A translated display string is not a live data interface. |
| Media | AVRCP, CoverArt, AlbumArt, Gracenote, player state | Separate metadata labels from implemented transfer capabilities. |
| Projection | CarPlay, SmartphoneInterface, iAP2, USB, H264 | Identify documented dependencies without claiming support from strings. |
| Platform services | Layer manager, display, media, audio, input, network | Compare observed service names with the Toolkit and native examples. |

Earlier research suggested names including `MMI3GApplication`, `lsd.jxe`, `servicebroker`, `layermanagerV2`, `io-media-nvidia`, `io-display`, `io-usb` and `io-pkt-v4-hc`. Keep these as search hypotheses until their presence and purpose are verified on the target.

**Diff categories:** unchanged, changed, missing from supplied set, added, parse failure and unknown. A shared filename with different bytes needs review. A hash match identifies only that file, without establishing compatible board behaviour. A rename can be suggested from identical hashes but duplicate files must remain distinguishable.

**Test fixtures:** empty directory, zero-byte file, Unicode paths, duplicate basenames, renamed files, modified payload, truncated ELF, malformed image, invalid archive, symlink loop and inaccessible file. Verify that input contents and modification times remain untouched and outputs contain no absolute personal paths.

## 11. Delivery milestones and acceptance tests

These are proposed engineering targets, not achieved benchmarks. Start the CarPlay authorisation check in parallel with desktop work.

| Gate | Required evidence | Stop or fallback |
|---|---|---|
| G0 · Baseline | Source revisions, licensing notes, target ID and existing work recorded | Mark missing inputs unknown. Do not overwrite earlier work. |
| G1 · Desktop | Repeatable manifests and Hybrid simulator with valid, missing, stale and interrupted states | Continue on synthetic fixtures if firmware is absent. |
| G2 · Target comparison | P0614_2 runtime dependencies and board differences documented against P1001 | Hold target execution if any required dependency remains uncertain. |
| G3 · Bench display | On suitable spare hardware, display and dismiss one simple screen, then verify normal factory behaviour | Any crash, freeze or recovery uncertainty stops escalation. |
| G4 · Input | 100 controlled interactions without duplicate actions or hidden factory changes | Remain display-only if input ownership is unresolved. |
| G5 · Hybrid and media | Validate field meaning, artwork matching, source changes and offline behaviour | Suppress unsupported values. Keep simulated and measured records separate. |
| G6 · Projection | Benchmark a supported test stream, input latency and independent audio functions | A moving image alone cannot pass this gate. |
| G7 · Vehicle suitability | Verified recovery, priority handling, baseline comparison and owner approval for the exact scope | No daily-driver deployment while critical checks remain open. |

### Proposed benchmark sheet

- **Desktop UI:** 30 fps design target for animated views. Report median and 95th-percentile frame time. At 30 fps each frame has roughly 33.3 ms.
- **Controls:** proposed 95th-percentile local response below 150 ms. Measure the interval from event to visible change. Report phone projection delay separately.
- **Video:** capture actual dimensions, profile, average fps, dropped frames and end-to-end delay over a 10-minute bench run. Compare with an unmodified supported baseline. Avoid undocumented full-width changes.
- **Stability:** three cold starts, ten start/exit cycles and a 30-minute bench soak with memory observations. These are screening tests only.
- **Audio:** test silence, local playback, radio restoration, volume, navigation prompts, calls and microphone individually. Record unsupported modes as failures or deferred items.
- **Factory priority:** zero missed or obscured warnings, parking displays or camera events in supported bench simulations. No interference with steering, braking, drive selection, battery management or safety systems.
- **Privacy:** no personal location history, contact names, track history, VIN, unique device IDs or credentials in public reports.

## 12. Risks and decisions

| Risk | Early warning | Decision |
|---|---|---|
| Wrong runtime | Similar train names but unknown binaries or revision | Stop at offline analysis. Do not update merely to resemble a demo. |
| Frozen display | Frame stalls, texture growth or lost controls | Reduce graphics complexity. Require proven recovery before further hardware work. |
| Duplicate input | Stock menu moves behind the app | Prevent interactive deployment. |
| Missing Hybrid data | Constant, coarse or undocumented values | Show measured resolution only. Retain stock display if needed. |
| Bose disruption | Lost prompts, changed source or failed restoration | Keep stock audio path and defer custom playback. |
| CarPlay access | No authorised integration route | Pause Apple-specific implementation while other features continue. |
| Dependency trust | Unverifiable executable or antivirus exclusion request | Exclude the dependency. Do not run it or weaken host protections. |
| Licensing | Unclear rights to code, firmware, artwork or tools | Keep material out of distribution until rights are clear. |

### Decisions made so far

- Preserve the HN+R target and avoid treating MIB2 software as an upgrade package.
- Prefer native applications for new screens. Consider factory appearance changes only after proving the resource format.
- Prioritise a Hybrid simulator over a generic splash-screen demo because it exercises the owner's most distinctive requested feature.
- Prefer wired projection research first. Keep wireless as a separate feasibility study.
- Keep the clock, telemetry provider, artwork provider and input adapter replaceable so simulated tests cannot accidentally appear as live vehicle data.
- Do not count a configuration export as firmware recovery. Document a competent bench recovery option before any target experiment.
- Do not use third-party activation packages, modify authentication protections or change vehicle control behaviour.

## 13. Test and evidence record

Copy this block for each result. Retain raw logs privately and attach a redacted summary to each decision.

```text
Test ID / date / operator:
Question and expected result:
Evidence class and reference URL or local record:
Vehicle or bench identity / firmware / application revision:
Input device and software version:
Initial factory state and prerequisites:
Observed result, units, sample count and timing:
Missing or invalid observations:
Factory behaviour before and after:
Pass / fail / inconclusive / blocked:
Decision and next experiment:
```

For every source record the repository URL, commit SHA, retrieval date, relevant file, exact behaviour demonstrated, test configuration, licence and local verification status. Use a permanent commit link before relying on implementation details. Separate the rights to source code from the rights to firmware, linked libraries, car models and artwork.

## 14. Current status and unanswered questions

| Item | Status at this revision |
|---|---|
| Owner and target profile | Recorded from earlier conversation, pending photo cross-check |
| Repository documentation | Selected pages reviewed, no complete source audit or pinned checkout |
| Earlier workspace | Handoff previously reported, implementation not verified here |
| Actual target and reference firmware | No extracted binaries supplied or compared in this workspace |
| OpenMMI builds and tests | No local compilation, simulator, hardware tests or installation verified |
| Android Auto | Upstream demonstration on P1001, P0614_2 compatibility unknown |
| CarPlay | Architecture understood at a functional level, receiver access and transport unresolved |
| Hybrid, media and custom vehicle | Requirements and acceptance tests specified, signal and asset availability unknown |

**Highest-value unknowns:** Can the project obtain a legitimate target runtime inventory? Can the stock Hybrid model supply more than segments? Can a custom app own input without changing the hidden factory menu? Does an authorised Apple integration route exist for the intended hardware? These questions determine which development branches are worth continuing.

## 15. Source register

The links below point to living repositories or historical public engineering talks. They are reading references, not endorsements of installers. This record draws on the project conversation and selected published documentation. Source revisions and licence coverage still need to be pinned. The Apple talks explain architecture and do not establish current certification rules.

1. [rivit98 — reference vehicle, demonstration and limitations](https://github.com/rivit98/audi-MMI-tools)
2. [rivit98 — native application framework](https://github.com/rivit98/audi-MMI-tools/blob/master/docs/native-apps.md)
3. [rivit98 — Android Auto paths](https://github.com/rivit98/audi-MMI-tools/blob/master/docs/android-auto.md)
4. [rivit98 — video research](https://github.com/rivit98/audi-MMI-tools/blob/master/docs/hw-vid-research.md)
5. [dspl1236 — MMI3G-Toolkit](https://github.com/dspl1236/MMI3G-Toolkit)
6. [MMI3G-Toolkit — HMI architecture](https://github.com/dspl1236/MMI3G-Toolkit/blob/main/research/HMI_ARCHITECTURE.md)
7. [Toprr — MIB2 High graphics and vehicle data](https://github.com/Toprr/audi-a6-a7-c7-mib2-high-diy-info-database-carplay-cockpit-overlay-vehicle-data-3d-car-model-kzb-mods)
8. [jilleb — MIB2 Toolbox](https://github.com/jilleb/mib2-toolbox)
9. [Apple — Developing CarPlay Systems, Part 1](https://developer.apple.com/videos/play/wwdc2016/722/)
10. [Apple — Developing CarPlay Systems, Part 2](https://developer.apple.com/videos/play/wwdc2016/723/)
11. [droduit — React Audi configurator](https://github.com/droduit/react-audi-configurator)
12. [VictorPenguinExtol — excluded tool, repository page only](https://github.com/VictorPenguinExtol/audi-mmi-customization-tool)

### Reading guide

- **[1–4]** Start with the tested vehicle table and the list of hardware results. Compare the direct receiver with the phone relay. Inspect sample application lifecycle and button behaviour before more complex projection work.
- **[5–6]** Use earlier MMI research for service names, Java HMI concepts and differences between infotainment data and general vehicle telemetry. Treat prior reports of complete firmware repacking as unverified.
- **[7–8]** Use MIB2 material for methodology, graphics examples and functional comparisons. Verify every assumption independently on 3G+.
- **[9–10]** Review Apple's receiver responsibilities separately from iPhone app development. Check current authorised requirements before designing an implementation.
- **[11]** Evaluate the desktop configurator as a UX reference. Check rights before using any imagery.
- **[12]** The README requests antivirus exclusions. This is sufficient reason to exclude it. No malware determination has been made.

## 16. Definition of a successful first release

A credible first release is a reproducible offline inventory utility and a desktop preview of the owner's Hybrid and media screens with labelled synthetic data, missing-data handling, controller navigation, source provenance and a target compatibility report. It should be possible to demonstrate it without a car or proprietary firmware. The release notes must explicitly state which features remain simulated.

A later in-car release requires separate evidence for the exact hardware and software combination, safe recovery, normal factory behaviour and each enabled feature. A failed CarPlay feasibility check does not invalidate the dashboard, media or Studio work.
