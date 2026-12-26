# Software verification — RadarDesk v0.8.0-preview

## Scope

Native C++17 / Qt 6 Widgets, Linux x86_64 with Qt 6.8.2. All CAN messages, UART examples and DBC data are synthetic. The optional QtSerialPort adapter was tested with local Linux virtual pseudo-terminals, not physical hardware. Win64 cross-compilation/link with the official pinned SDK headers passed; no Windows application execution or real ZLG CAN hardware test is claimed. Replay rejects transmission and active device connections. Historical version sections below preserve the validation scope at the time of each release.

## v0.8 final integrated release evidence

- Full Linux Qt 6.8.2 native build with QtSerialPort **28/28 CTest PASS** in 77.58 s. Independent both-optional-adapters-OFF clean Release **27/27 PASS** in 79.48 s; 73 CMake/C++ source files matched byte-for-byte. The original integrated GUI smoke failed two assertions (scrub position/play) because timer refresh could replace a pending slider request. Fixed snapshot/latest request coalescing and added real rapid-request smoke; final both builds passed. Initial failure log retained, not counted as success.
- Actual recorder contract test **33/33 assertions PASS**: 26,000 accepted/recorded binary events, 78,094,353 bytes, zero record drops, strict indexed reopen 2553ms, exact early seek37ms. Separate reduced byte and event budgets explicitly stopped and wrote a valid bounded footer, and the resulting records reopened. Full 2GiB/5M ceiling not exhausted.
- Full native window five-minute synthetic target 2400 events/s burn-in **PASS**: 299.734s, 719,351 accepted/displayed/recorded, **0 / 0 / 0** ingress/display/record drops; 226,759,158-byte raw file. 25,000 retained raw events / estimated 7,722,002 bytes / 694,412 rolling history evictions; Scope 3 series, 9,000 samples, 4,917,864 estimated bytes, 48,201 rolling sample evictions (not raw recording loss). Capture peak RSS 177,016KiB, replay peak193,016KiB, actual native strict reopen 11,824ms, midpoint seek 1,916ms / 359,706 events / TX locked. Scheduled 20ms GUI timer probe 8,162 intervals p50 20 / p95 88 / p99 136 / max301 ms; not click latency/physical transport timing. Builds and tests overlapped some of the run, so not a controlled comparative benchmark.
- Actual final native application reopened the same complete 226,759,158-byte file after explicit **UI Cancel** left no partial replay or TX authorization. Actual strict reopen 14,706ms and rapid sequence 12%→82%→50% settled on latest target in 1,723ms, 359,706 events at midpoint; TX locked. Recorded raw file unchanged. Actual version-correct EOF and midpoint screenshots. 1720×1000 dark, 1366×768 light and actual 1090×610 at 11pt device views passed; at the compact size Trace has little vertical space and some columns need scrolling/collapsing docks. Separate actual panel test assured critical controls/amber risk wrap at compact width.
- Final Win64 full Qt MinGW x64 EXE cross-link with the official SDK header/ABI pin and actual SerialPort completed. PE32+ Windows GUI executable SHA-256 f3fc29ead772937bb1aa545186f2330f0150df4a2a28c3e4fb9cbcc98d2eafca. Verified PE imports Qt6Core/Gui/Widgets/SerialPort plus MinGW/system runtime, no direct ZLG DLL import (official symbols resolved explicitly at runtime). Original-only EXE trial bundle, no SDK or Qt runtime redistributed. No Windows launch, driver execution or hardware operation. Fake CAN boundary66/66, controller102/102, device panel31/31, native mock/fake TX UI50/50, real Linux virtual PTY UI/driver50/50.

## v0.8 standalone native component evidence

- Actual native Qt long archive regression 29/29 assertions: 225,000 events, 81,893,755 bytes, 27.449 s total elapsed including generation/repeated validation/export/recovery, process peak RSS 71,892 KiB. Strict prepare 3960 ms, EOF install 103 ms, midpoint prepare/apply 406 ms, full CSV + line count 3634 ms, two-pass recovery + exact byte comparison 5941 ms. Values are software observations, not click or hardware timing. Legacy/equal-time replay 31/31 passed. User-facing open and seek prepare in a cancellable worker and apply only validated immutable result.
- QtSerialPort actual native UI/driver tests 50/50 on local virtual PTYs, exact embedded NULL/HEX/text, separate ports, bounds, authorization, stop and reopen/replay isolation. bytesWritten acknowledges host-driver bytes, not wire. No physical serial hardware.
- Official pinned SDK fake API driver 66/66, CAN controller active/disarmed/cancellation tests, device panel native Qt 31/31, native CAN TX/Console fake callback UI 50/50. Actual API declarations compiled for Windows x64; no vendor DLL executed, no physical CAN bus or external vehicle messages, no physical periodic/sequence sends.
- Real hardware and native Windows startup still unverified; cross-build is compile/link evidence. Record upper budget 2 GiB/5M; exceeding old limits validated, not a claim the absolute ceiling was exercised on real hardware.

## v0.7 SDK receive integration evidence

- Official ZLG CAN_lib.zip from the manufacturer download page was downloaded and verified (SHA-256 5cf5900cdb5cc0c4d304d9dcad5f593268859112f9aa77d008fc88ec093fdab6). The x64 2025-08-06 headers and selected PE/kernel/config fingerprints are pinned. No vendor files are distributed or executed in the Linux evidence.
- Final full native Qt 6.8.2 + optional Qt SerialPort Linux **26/26 CTest PASS**, 49.56 s; initial sequential full suite also passed 26/26 in 61.34 s. Independent fresh Release with both optional adapters disabled **25/25 CTest PASS**, 49.03 s; 71 CMake/C++ files exactly byte-compared against the final source. Individual native fake-boundary, worker/controller and device-panel checks passed 41 / 46 / 20 assertions respectively. The integrated app's actual 48-check synthetic acceptance workflow passed. The real UI SDK probe reads local files only, accepts the authentic official SDK fingerprint, rejects invalid file and cannot physically connect on Linux.
- Full actual native Qt Windows x64 application **cross-compiled and cross-linked successfully** with CMake ZLG_RX=ON, official SDK header fingerprints, C++17/MinGW GCC14, matched Qt 6.8.2 Windows development kit and Qt SerialPort. Win64 static ABI assertions and PE32+ x86-64 GUI inspection passed. There is no static vendor DLL nor physical send API import. This is an executable build artifact, not a Windows runtime test; its MinGW/Qt runtime DLLs and compatibility are still to be verified on real Windows. Native MSVC compilation, USB drivers, device opening, physical ACK/silence and raw timestamp accuracy are unverified.
- Tests cover physical RX source isolation, no mixed mock CAN/real CAN, no implicit restoration or TX, exact host/device times and ESI persistence, malformed records/drop accounting, fake lifecycle/rollback/failed-close quarantine, bounded cross-thread handoff and explicit stop. Hardware drops and physical bus utilization remain unknown; fake tests cannot establish actual wire behavior.
- The historical exact-early-bookmark test initially passed in the sequential suite but its 256 events/3 ms unpaced synthetic injector caused count mismatches in a subsequent parallel suite (and an independent concurrent build). The test-only injector now waits when the real recorder's queue exceeds 4096, with a 15 s bounded timeout and explicit accepted/recorded/dropped/retained diagnostics. The intentional overload tests, production queues and loss accounting are unchanged. On the independently rebuilt Mock-only app, three repeated corrected tests recorded all 26,021 accepted events, zero record drops, 25,000 retained and 1,021 rolling evictions; the exact early event reopens through strict replay. This is a repeatability fix for a no-loss bookmark identity case, not a new transport throughput result.
- The 64 MiB strict replay file cap and unsegmented recorder remain a known limitation; use short sessions. No claim of physical bus rate or newly measured v0.7 sustained peak performance.

See [SDK build and safe isolated bench acceptance](docs/ZLG_200U_INTEGRATION.md) for exact source and deployment, and [API decisions](drivers/ZLG_API_NOTES.md).

## v0.6 final measured native acceptance and UI redesign

- Complete native Qt **21/21 CTest PASS**, 30.94 s (includes Linux virtual PTY only, not physical serial); separate clean all-Mock Release **20/20 CTest PASS**, 31.60 s, exact byte comparison of 58 CMake/C++ files. The app is built using C++17 / Qt 6.8.2 in this software environment. Normal startup and 10 actual widget screenshots per run passed at 1720×1000 and 1366×768. Actual guided acceptance passed 48 checks each in dark 1366×768, light 1366×768, dark 1.25× scaling (1708×960 physical, same 1366×768 logical), and dark 1720×1000.
- Native settings navigation exercise **20 PASS checks** in screenshot run: activity rail, six real tool actions/keyboard shortcuts, project and Inspector collapse/restore, focused view honors an explicitly collapsed Inspector, live dark/light theme switch, actual modal Settings Apply, and font preference retained on theme switches. No project reload, device connection or TX authorization is caused by these UI operations. Separate native theme tests are exercised at 100%/125%.
- Actual aged-out bookmark test **7 PASS checks**: 26,021 original synthetic RX written and strictly loaded, 25,000-event bounded history evicts the first 1,021. An early bookmark click clearly displays the missing exact event; same-ID later CAN1 traffic is not substituted. Reopen strict matching session, actual tree bookmark seeks and recovers original CAN0/ID/time/bytes, observed lookup/seek 11 ms in this run (not guaranteed). When missing, raw copy/watch/fault export are guarded; replay stays TX locked.
- Four guided acceptance host WARN→CAN0 PC arrival deltas 151.171 / 150.650 / 150.654 / 151.107 ms. Each verifies the same 18 original RX roles independently, no hidden TX, exact DBC CAN1 golden 12B/DLC9 draft and project/record/markers. This is measured PC arrival-time proximity, NOT device-synchronized time or causal evidence.
- **55.029 s** comparable full native Qt light-theme synthetic workload (target 2,400/s): 132,052 accepted / displayed / recorded / strictly replayed; **0 / 0 / 0** ingress/display/record drops. Raw recording 41,211,179 bytes; 25,000 retained events (7,722,028 estimated bytes), 107,111 total bounded rolling evictions. Scope 9,000 samples, 4,917,856 estimated bytes, 1,506 rolling sample evictions. Rolling eviction does not equal lost raw capture.
- GUI 20ms scheduled timer probe 1,924 intervals, p50 20 / p95 76 / p99 95 / max 172 ms; this is not click latency or hardware latency. Peak RSS capture 161,600 KiB, replay 217,776 KiB. Strict replay load 2,864 ms, midpoint seek 1,185 ms. Previous v0.5 comparable run measured p95 73/max159 ms, 142,172/196,436 KiB peaks, 2,778/1,074 ms load/seek. This run has somewhat greater memory use and delay; no claim of uniform performance improvement. Further profiling and rendering optimization remain worthwhile. No physical CAN rate, timing, ACK or bus utilization is inferred.

    QT_QPA_PLATFORM=offscreen ./build/bin/RadarDesk --theme dark --settings-smoke --window-size 1366x768
    QT_QPA_PLATFORM=offscreen ./build/bin/RadarDesk --theme dark --bookmark-smoke --window-size 1366x768

Actual v0.6 interface/keyboard guide: [UI_V060.md](docs/UI_V060.md). Physical Windows/MSVC, real ZLG SDK and CAN/real COM remain pending.

## Prior v0.5 measured native acceptance (baseline)

- **19/19 native Qt CTest suites PASS** in 24.25 s, including Linux virtual PTY (not physical serial); **18/18 CTest PASS** in 24.69 s on independently rebuilt all-Mock source, with checked source identity.
- Three actual 48-check guided GUI runs passed: 1366×768 logical pixels, 1.25× scale / 1708×960 physical, and 1720×1000 full-size; reopening retained current window extent, no overlap. The isolated run records 18 all-RX events while Trace filters CAN1 and Log/UART use independent text filters, then independently compares strict replay against every original raw event. Actual WARN→CAN0 host arrival deltas +152.672 ms and +150.604 ms, not device-clock or causal inference.
- Exact same-ID CAN0 and CAN1 events stay distinct, UART final fragment #12 maps to the complete three-fragment line, CAN0 #13 / CAN1 #14 are separate. The actual CAN1 DBC editor generates the golden FD/BRS 12-byte payload/DLC code 9 for 25% / ACTIVE / 1000 without enqueue or transmission; observed CAN1's raw input is different. The project contains two file-associated bookmarks, named layout and two Watches; hash unchanged on reopening. Replay rejects armed/send, stop leaves zero pending TX, and a separate mid-run cancellation is verified with strict readable partial RX only and no complete project.
- 55.013 s full main-window sustained synthetic workload, 132,020 accepted / delivered / recorded / strict replay events, **0 / 0 / 0** ingress/display/record losses in this run. 25,000 retained raw events (7,722,014 estimated bytes); 9,000 Scope samples (4,917,856 estimated bytes, 1,503 rolling sample evictions, not raw loss). Raw JSONL 41,200,566 bytes.
- 20ms GUI timer probe: p50 20 ms, p95 73 ms, p99 87 ms, max 159 ms (1,989 intervals; timer scheduling observations, not click or device latency). Capture peak RSS 142,172 KiB; replay peak 196,436 KiB. Strict full replay load 2,778 ms; midpoint seek 1,074 ms. Earlier v0.4 measured 2,850/1,323 ms and 71 ms p95, 137 ms max; seek improved in this run, while memory and some probe latency increased. These are comparable-scale but separate synthetic runs, not a controlled speedup guarantee. Bounded retention and explicit loss indicators remain. Larger indexing and memory/responsiveness optimization remain important next work.

    QT_QPA_PLATFORM=offscreen ./build/bin/RadarDesk --acceptance-smoke --window-size 1366x768

See [guided acceptance](docs/ACCEPTANCE_STORY.md) for exact distinction of original-event identity and host-time neighbors and the generated evidence project.

## Run the regression suites

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --parallel 4
    ctest --test-dir build --output-on-failure
    QT_QPA_PLATFORM=offscreen ./build/bin/RadarDesk --smoke

The optional Qt SerialPort test suite runs on Linux when the matching development package is installed. -DRADARDESK_ENABLE_SERIALPORT=OFF builds the entirely mock-only configuration. The GUI smoke test uses actual Qt widgets, synthetic data, temporary recordings, and explicitly controlled mock TX. It never opens a physical COM port.

| Suite | Verification intent |
|---|---|
| core / dbc | CAN/CAN FD DLC/actual bytes, UTF-8 and CRLF cross-fragment, BRS, exact DBC bit/scale/range/raw/enum, endian, signedness, basic multiplex and invalid transmissions |
| pipeline | Bounded queue and memory accounting, record/exact raw integrity, truncated/corrupted file rejection, verified contiguous prefix recovery in a new file, replay seek / TX guard |
| ui_panel | Real model/view Trace filters and migration, exact ID/range/HEX wildcard, presets, columns, independent subscription and terminal continuity, CSV |
| tx_panel | Raw/DBC editing, revision-bound drafts, explicit authorization, periodic and sequence stop, no implicit transmission |
| signal_scope | Real Qt trend time windows, exact RX sample/cursor, bounds, invalid sample/gap handling, CSV and configuration |
| dbc_browser | Channel-specific mappings, searchable signals, eligibility, read-only watch registration |
| session_catalog | Bounded local metadata scanning, malformed/oversized/duplicate paths, footer vs validated semantics, recovery state |
| fault_trigger | Complete certain RX line only, literal match/cooldown, overlap dedup, non-sending and replay/load disarm |
| serial | Two independent Linux PTY byte streams, canonical duplicate rejection, eight-port cap, exact binary receive, per-source epoch/counters and no emitted bytes |
| trace_pro | Source continuity, retained-window period and jitter, changed byte/length replay-safe analysis, DBC name mapping and CSV, hidden/preset/filter and exact historical raw selection |
| channel_stats | Accurate bounded channel/window counts and rates, gaps/duplicates/epochs, logical CAN sources, independent UART, 81,920 synthetic-event workload, observed hotspot sample limits |
| theme | Actual Qt light theme contrast, scalable original vector icons, semantic status, compact and large native widgets |
| demo_story | Fixed 18-event roles, exact generic fixture and ID/channel/source/flags, CRLF, observed host delta, incorrect or duplicate event rejection, TX rejection |
| replay_seek | Strict bounded-tail reconstruction with equal timestamps/order, event/byte limits, high-volume fixtures, full CSV integrity and read-only guard |
| trace_link | Exact event/terminal fragment reveal; display-only filter adjustment, honest missing/uncertain states, explicit neighbor request |
| demo_story_panel | Actual native guide actions/status/labels, compact layout and no fake passing status |
| acceptance_gui_smoke | Actual separate native project, 18 RX events with independent active display filters, exact event+neighbor+scope+golden DBC draft, project/raw file/record reopen, early stop partial file, zero TX authorization |
| settings_gui_smoke | Actual workbench action/sidebars, Dark/Light palette switch, real Settings modal, font persistence within session, no TX side effects |
| bookmark_gui_smoke | Record >25k actual synthetic RX in full MainWindow, exact early bookmark aged-out status, matching strict replay recovers original identity without substituting same ID |
| gui_smoke | Full application flow, real dock/trace/console/log/TX controls, scope sample-to-raw navigation, focus/restore, DBC dictionary, passive fault bookmark overlap, recording/replay/session center, project restore without authorization |

## Optional sustained workload (Linux)

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DRADARDESK_BUILD_STRESS_TEST=ON
    cmake --build build --parallel 4
    QT_QPA_PLATFORM=offscreen ./build/bin/radardesk_burn_in

A 55-second synthetic 2,400-event/s target through the full native MainWindow, with three DBC Watch/Scope series, normal Trace then Scope then Stats then Trace, and continuous JSONL recording. The harness checks accounting, bounded retained memory/rows, actual replay count, and read-only replay invariants. It does not assert absolute zero loss or real-time deadlines. Display queue drops differ from raw recorder/ingress losses; watch traces can have gaps. The status bar explicitly reports the three categories. The graph coalesces redraw work separately from accepting retained samples; adaptive display batches remain bounded (regular 256, backlog catch-up 512/1024).

## Prior v0.3.0 measured baseline (not v0.4 metrics)

- Full Qt SerialPort-enabled configuration: **11/11 CTest suites passed** (16.88 s in the measured run).
- Independently built mock-only source tree: **10/10 CTest suites passed** (14.62 s); no Qt SerialPort adapter linked. The native app and test code were built from the same source revision.
- Sustained native synthetic test, final optimized round: 55.532 s; 133,262 accepted, 133,262 delivered display events, 133,262 recorded, 133,262 strictly validated on replay. Ingress/display/record losses **0 / 0 / 0** for this run.
- Scope: 3 curves, 9,000 retained samples, estimated 4,917,860 bytes, 1,602 rolling sample evictions (bounded retention, not raw stream loss); raw history 25,000 retained events; raw capture 41,589,653 bytes.
- Full GUI precise 20ms probe: 1,598 ticks, p50 21 ms, p95 89 ms, p99 132 ms, max 372 ms. Peak RSS during capture 100,692 KiB (98.3 MiB) and replay 156,976 KiB (153.3 MiB). Full replay validated in 3,057 ms; midpoint seek 1,156 ms.
- Initial unoptimized scope integration dropped 38,811 display events despite zero ingress/record loss. Batched graph rendering alone reduced it to 25,428 in a second run; adaptive bounded display catch-up, hidden-widget scroll suppression and avoiding unchanged style repolish eliminated those display losses in the final measured run. Results are representative of this synthetic cloud workload, not an absolute throughput, UI-latency or real-time guarantee. The application explicitly retains loss counters and acquisition/display/record boundaries.

## v0.4 final measured validation

- Final full configuration **14/14** CTest passed (14.20 s), independent clean mock-only build **13/13** (13.82 s); C++/CMake files byte-identical. Both actual native screenshot runs (1720×1000 and 1366×768) completed with 10 captures each; laptop CAN TX validation and encoded preview remain accessible.
- 54.673 s full native synthetic workload at 2,400 events/s target, **131,213** accepted / display delivered / recorded / replay verified, **0/0/0** ingress/display/record drops in this run. Trace → physical-unit Scope → Stats → Trace with three DBC signals and ongoing raw recording.
- Scope 9,000 retained samples, 4,917,852 estimated bytes, 1,440 bounded rolling evictions (not raw ingress/record loss). History retained 25,000 events; JSONL 40,947,915 bytes.
- GUI 20 ms timer probe 2,034 intervals: p50 20 ms, p95 71 ms, p99 84 ms, max 137 ms. Capture peak RSS 116,728 KiB, replay peak 173,868 KiB. Strict full replay load 2,850 ms; midpoint seek 1,323 ms.
- These are representative measured software results on this synthetic cloud workload only. Real CAN total rate, utilization, timestamps, ACKs and physical latency must be validated independently. The app continues to expose loss counters and rolling-retention boundaries.

The application has no physical CAN driver. The native GUI smoke additionally verifies search navigation, Stats-to-Trace drill-down, safe named project layout and persisted schema4, existing mock TX and raw recorded/replayed events. The compact screen acceptance uses actual native 1366×768 and 1720×1000 captures. The focused scope and measurement panels use bounded/coalesced UI updates; no device-synchronized timing or real CAN ACK/bus utilization is inferred.

## Windows acceptance checklist

1. Build with a matching Qt/MSVC x64 kit. Run all CTest suites and native mock smoke before hardware. Confirm layouts at preferred resolution/scale; the actual Windows CI workflow is prepared but unverified.
2. Check daily / fault / signal / dual-radar templates, CAN0 Trace plus independent Console and passive Log, UART, advanced filter presets/columns and raw CSV, terminal CRLF/UTF-8 and timestamp qualifications.
3. Import a non-confidential local DBC per channel, add Watch and inspect Scope, select a genuine sample and locate the exact raw event. Verify DBC TX preview and mock-only single/periodic/sequence stop. CRC/counter algorithms are not inferred.
4. Record a synthetic session and validate the exact file in Session Center; drill down to a passive rule bookmark, seek replay and verify authorization remains closed. Test explicit prefix recovery on a disposable copy with a missing footer; original must remain unchanged. Save a project; reload layout/drafts without rearming.
5. Optional physical serial: use an isolated authorized bench, verify port/baud/format and RTS/DTR control risk, explicitly open RX-only, inspect independent sources and close them before replay. Linux PTY results are not a physical COM guarantee.
6. ZLG USB CAN FD: separately obtain and validate the official SDK/driver, exact x64 ABI and license, receive/error/timestamp/silent semantics, and isolated-bench tests. This release does not implement a physical CAN driver.

Unresolved: Windows packaging/hardware, full proprietary DBC grammar, physical timestamp synchronization, large asynchronous indexed traces, and industrial stress qualification. The preview is not a production certification or hard-real-time scheduler.
