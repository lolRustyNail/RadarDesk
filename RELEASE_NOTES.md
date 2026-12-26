# v0.8.0 — Indexed long capture and explicitly authorized hardware TX preview

- Recorder/replay now share 2GiB/5M-event cap; recorder reserves footer, counts discarded events and automatically finalizes at the first limit. Strict streaming validation and per-block SHA index, bounded history, cancellable native open/seek worker and exact source identity. Legacy JSONL, streaming exports, safe prefix recovery, file mutation detection. See docs/REPLAY_V080.md.
- Optional QtSerialPort per-port explicit RX/TX opt-in; RX-only default, separate authorization, text/HEX framing, bounded queue and exact host-driver bytesWritten events, no automatic retry or restore. Linux virtual PTY tests only.
- Optional pinned Win64 ZLG explicit ActiveBench mode plus separate authorization, dynamic official single-shot TX, centralized one-at-a-time request queue and stop; SDK acceptance not wire. Raw/DBC single and Console only, physical periodic/sequence disabled. Default listen-only; active mode electrically participates even disarmed. No actual CAN hardware tested.
- Current software and cross-build evidence in TESTING.md, actual native screenshots in docs/images. Native Windows startup and physical bench remain unverified; no vendor DLLs distributed or opened in cloud evidence.

# v0.7.0 — Verified official ZLG Win64 receive-only integration preview

- Official 2025-08-06 USBCANFD-200U x64 header/API, PE exports, runtime and model property fingerprints verified against public CAN_lib.zip; optional Windows x64 adapter dynamically resolves only documented receive/management functions. No SDK copied or redistributed, no physical transmission.
- Real RX-only device configuration panel; explicit SDK probe, device index, channel/rates/ISO/termination, fixed listen-only. Worker-owned handles, bounded receive per call and mailbox, explicit async stop and fail-closed quarantine on uncertain release. Mock/replay/recording gate independent from physical RX; no hidden fallback.
- Exact normal CAN/FD physical source identity, BRS/ESI, device/host time domains, software drop counter and strict physical-rx JSONL replay/recovery; unsupported special records explicitly counted. UART RX retained. TX remains mock-only.
- Actual Win64 cross-target build/physical board verification distinguish compile/link from runtime; see TESTING.md and docs/ZLG_200U_INTEGRATION.md. Hardware ACK/clock/filters/physical losses remain unknown until isolated bench. 64 MiB replay boundary remains; use short captures pending recorder segmentation.

# v0.6.0 — Modern native workbench preview

- Original native Qt Slate dark / Studio light themes with semantic contrast-tested colors, dynamic vector icons, live switching and per-app font preference. Independent six-view activity rail, collapsible Explorer and Inspector, compact grouped measurement command bar, thin status indicators, real settings dialog and keyboard shortcuts. Project layout and acquisition stay independent of presentation preferences.
- Reorganized Trace/filter tools, independent terminal headers and direct HEX switch; native high-density data model and source identity retained. Exact Inspector moves summary, byte data, and DBC physical fields before detailed source clocks, with explicit temporal-neighbor qualifications.
- Redesigned TX plan, flat row actions, draft form, pinned exact DLC/HEX safety preview; no change to simulated authorization or read-only replay. Updated Scope engineering lanes, DBC search/detail, session/stats/fault screens, and concise acceptance step list.
- Explicit aged-out bookmark state clears prior selection rather than approximating an event; matching strict raw replay can recover exact early event beyond 25k history. Unknown physical bus utilization is not presented as a measured hardware value.
- See TESTING.md and docs/UI_V060.md for real native tests, actual captures and limits. No Windows/real ZLG CAN validation; all CAN traffic including TX is simulated.

# v0.5.0 — Reproducible cross-transport bench workflow preview

- Real isolated five-minute synthetic project, not a hardware demo. 18 verified RX events, distinct per-channel identities, split CRLF, independent view filters during ongoing raw recording, strict recording readback, dual-channel fixture DBC watches and file-bound bookmarks. Each guided action operates the real native panel.
- Exact event/fragment references and signed host-arrival-time neighbor search for terminal events; no inferred causality or hardware clock synchronization. Exact Trace reveal never substitutes another event, and explicitly adjusts only display filters when needed. Uncertain and incomplete lines cannot be presented as exact reconstructed evidence.
- CAN1 golden physical draft 25% / ACTIVE / 1000 → 32 01 03 E8 00 00 00 00 00 00 00 00 (actual 12 bytes, DLC code 9, FD/BRS), contrasting a distinct observed CAN1 value; actual editor and DBC validation, no automatic save, enqueue or send.
- Portable project relative references; restore saved docks and watches against the current viewport instead of moving/shrinking the desktop across monitors. No authorization restored.
- Replace repeated full-prefix replay seek work with binary search plus exact bounded retained tail; preserve sequence/order, equal timestamps, eviction counters, raw export completeness and TX gates. Regression covers long/high-byte-size recordings.
- Original compact UI semantics, accessible status color contrast and tested scaled vector icons. Actual native 1366×768 and scaled offscreen captures.
- See TESTING.md, docs/ACCEPTANCE_STORY.md for measured results and boundaries. CAN remains synthetic; Windows and real manufacturer hardware are not validated.

# v0.4.0 — Professional workbench refinement preview

- Original coherent native Qt theme, semantic vector icon toolbar, searchable project/source tree, six analysis pages, terminal tab/split controls, compact laptop presentation, safe named/resettable workspace layout. Project schema4 retains compatibility with v1–3.
- Professional Trace chronological and aggregate statistics: DBC message names per channel/standard or extended identity, exact change highlights and filter, host-arrival period/retained-window min/max/mean/p-p jitter and count, historical raw event drill-down, copy/mark and CSV.
- Real native source-level rolling measurement statistics, hotspot event-share bars and Trace drill-down; this is application-observed rate/share, not physical bus load.
- Improved CAN TX tasks/editing with a movable splitter, named drafts, selected-task actions and always-visible exact validation and HEX/DLC, actual mock accepted/published counts. Authorizations still explicit, replay never transmits.
- Engineering-unit scope tracks, discrete enum steps, normalized comparison option, qualified shared time cursor and exact event selection.
- Actual source-only comparison of mature ZXDoc and Vector CANoe workflows: docs/UX_COMPARISON.md. No proprietary binaries or visual assets used.
- Full native 14/14 and clean Mock-only 13/13 suites passed; actual 1720×1000 and 1366×768 screenshots; continuous 54.673 s native Trace/Scope/Stats/Trace workload accepted/displayed/recorded/replayed 131,213 events with 0/0/0 ingress/display/record losses in this measured run.
- Windows/ZLG hardware integration, real bus utilization/errors, cross-device clock synchronization, arbitrary reference-frame comparison, ASC/BLF/MF4 interoperability and other advanced protocols remain unverified or future work.

# v0.3.0 — Signal diagnostics and session workflow preview

- Native DBC dictionary + Signal Scope: channel-specific message/signal discovery, validity, exact RX sample history, cursor-to-raw-event navigation, bounded retention, CSV export, signal diagnostic layout; no interpolation/synchronized-device-clock claim.
- Trace filter presets and configurable columns; exact numerical ID/range filters, byte wildcards, STD/EXT / Classic/FD, filtered raw CSV. Prior saved substring filters migrate explicitly.
- Session Center: local metadata catalog with strict distinction between footer presence, validation and recovered prefix. Explicit verified-prefix recovery into a new file; original bytes preserved and source integrity/loss explicitly unknown.
- Passive text rules to bookmark complete certain RX lines; deduplicate overlapping subscriptions, bounded hit history and cooldown, no replay/automatic TX/file writes.
- Up to eight independent explicitly opened RX-only serial sources (virtual Linux PTY verification), separate epochs and counters; no automatic opening or transmission.
- Workspace schema3: primary focus tab, safe settings and file-associated event bookmarks, no permission restore. Replay seek originated at the complete file start even after history retention rolls.
- Expanded CTest suites (full 11/11, independent Mock-only 10/10), native GUI tests and sustained 55.532 s synthetic test: 133,262 events accepted/delivered/recorded/replayed, 0 ingress/display/record drops in the final measured run after adaptive catch-up and coalesced UI rendering. Commercial-quality direction, not production hardware certification; Windows and real ZLG CAN remain unverified.

# v0.2.1 — Workbench correctness and usability patch

- Explicit receive filter format (standard/extended/any, Classic/FD/any) in the CAN Console and passive Log settings, independent of TX configuration and persisted per panel.
- Shared timeline shows all raw CAN once on the Trace lane, plus overlapping configured passive Log subscriptions on the Log lane by the same original event sequence.
- True follow behavior: checked time follow scrolls to newest; historical focus, non-time sorting and manual scrolling pause follow, re-enable returns to latest.
- Bounded per-source continuity observed before ID/frame filtering. Source sequence gaps or a retained history start mid-source are visibly qualified; partial fragments are not silently joined across a gap.
- Windows build helper temporarily places matching Qt runtime DLLs/plugins in process environment. Windows itself remains unverified. Source-only public CI prepares a hosted MSVC x64 software test and EXE-only artifact on successful runs, no vendor or Qt DLL redistribution.
- Added unit/native UI tests covering these behavior changes. All physical CAN remains simulated.

# v0.2.0 — Product preview

- Native C++17 / Qt6 desktop application; expanded from the first runnable v0.1 Mock prototype.
- Background synthetic acquisition, bounded mailbox, asynchronous recording, per-layer health/loss counters.
- Schema2 JSONL raw recording and integrity footer, legacy read compatibility, playback controls, bounded raw fault-window export and CSV export.
- Separate Console, passive Log and UART, terminal truncation/timeout/filter/search/copy/save, source metadata and trace grouping.
- Independent DBC channel mappings, simple multiplexed signal encoding/decoding, exact raw enum labels, read-only inspection of defined CRC/Counter fields, signal watch panel.
- Explicit mock TX single, periodic and sequence tasks, individual stop/copy/edit/delete, central ownership cancellation, DBC-revision-bound drafts; no authorization saved.
- Optional explicit physical serial receive-only adapter; actual Linux pseudo-terminal test.
- Project docking/layout and panel persistence, portable build scripts and source-only license notices.

**Validation scope:** Software/Mock and Linux PTY. Windows x64 MSVC and real ZLG/serial device testing are pending. The application is not certified, not a hard-real-time scheduler, and not a finished commercial automotive tool. The next release focuses on real adapter integration and isolated-bench validation, along with larger indexed recordings and automatic event-triggered fault capture.
