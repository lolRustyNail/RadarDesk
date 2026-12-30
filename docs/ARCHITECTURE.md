# Architecture and bounded operation

## Runtime flow

    mock producer thread -> bounded ingress mailbox ---+
    explicit SerialPort RX callback ---------------------+-> EventHub (raw seq + metadata)
    authorized synthetic TX FIFO ------------------------+    |
                                                             +-> bounded recorder queue -> disk worker
                                                             +-> bounded rolling history
                                                             +-> batched display queue -> views, timeline, watch
    validated local JSONL -> read-only replay index ---------> same views (no TX path)

The UI never writes to a physical CAN bus in this preview. The optional SerialPort module has a receive-only open path and no write API. Mock TX is simulation, not an SDK acknowledgement.

## Limits and observation

| Stage | Event limit | Approximate byte budget | Semantics |
| --- | ---: | ---: | --- |
| Worker ingress | 8,192 | 8 MiB | counted input loss under saturation |
| Pending visual dispatch | 4,096 | 4 MiB | counted display loss; recorder receives accepted raw events first |
| Rolling in-memory history | 25,000 | 24 MiB | rolling eviction, not recorder loss |
| Asynchronous recorder queue | 16,384 | 16 MiB | record loss explicitly counted in health/footer |
| Synthetic TX FIFO | 1,024 | CAN payload ≤ 64 B | owner cancellation and global disarm |
| Imported replay | 150,000 | file ≤ 64 MiB and bounded estimated memory | schema, count, exact bytes, monotonic order and 10-year host-time domain, schema2 event-stream checksum/footer |

The actual terminal/project metadata is stored read-only in the session header without restoring device access or TX. The recorder writes JSONL raw events in the IO worker, with a terminal integrity footer. A complete schema2 file can detect truncated or edited event lines; the SHA-256 covers the event stream, not a digital signature or an OS-level fsync/power-loss durability guarantee. Legacy schema1 lacks a footer. If a queue overflows the loss counter is exposed, not hidden. Retained history and CSV export are not a substitute for a complete raw record. CSV metadata is spreadsheet-safe escaped; the JSONL bytes remain exact. A fault-window slice reports the requested and actual retained boundaries, while drop counters in its metadata refer to the source session rather than exact attribution within that slice. Live CAN, serial and Mock capture allow up to three seconds of post-trigger data. The selected event is fixed before choosing a destination; changing capture session or disconnecting while choosing/waiting cancels the export rather than combining sources.

The time fields have different meanings: global event seq, per-source seq and epoch, PC capture time (when available), PC hub arrival time, and optional device time (unknown is -1). The software does not infer hardware clock synchronization or causality from neighboring timestamps.

## UI and protocol boundaries

- Qt model/view batches and bounded history (normally up to 256, live catch-up 512/1024 on backlog, replay stays at 256); grouped Trace identity includes source/channel/ID/direction/format. Independent terminal buffers by source, epoch, channel, ID and format; explicit RX standard/extended and Classic/FD filters independent of TX. Source continuity is observed before logical ID/format filtering with a bounded progress map. A gap or mid-source retained-history start is not proof of loss at a specific ID; pending text is terminated, the following first line is marked uncertain, and a separate source-gap count is displayed. Legacy schema1 lacks true per-source sequences. Explicit timeout/partial markers; no wall-clock timeout during replay.
- Console text samples use demonstration IDs and CRLF; 8-byte fragment cap, final fragment length exact, no extra sequence/checksum protocol invented.
- TX drafts are data only; actual mock authorization independent. DBC-derived draft binding includes a SHA-256 revision of its DBC text and byte-exact revalidation upon project reload. A changed/missing mapping or modified undefined bits is blocked until the user explicitly re-edits and saves; a raw-mode draft is a separate choice. Single, periodic and offset sequences are explicitly initiated. Central FIFO and cancellation tokens protect pending mock work. Windows/Qt timers are not real-time bus scheduling guarantees.
- DBC common integer fields, simple multiplex, Intel/Motorola, signedness, scaling, physical ranges and enumerations supported, unsupported complex constructs/unknown integrity algorithms explicitly blocked for transmission. Structurally valid CRC/Counter/E2E fields can be decoded passively as defined raw/engineering values, without claiming integrity validation. Exact raw enum identity is retained even if engineering values alias.
- Qt dock layout and project JSON restore view/settings/drafts, not physical connection or TX permissions. DBC mapping paths inside the project are made relative; external paths may need remapping.
- Visible timeline is a compact rolling index (up to 8,000 events) distinct from recorder/replay archive. Trace includes every CAN raw event; Log overlays the same event identities when matching current passive subscriptions, regardless of display text filtering. User history navigation/scroll disables follow explicitly; reenable time-follow returns to latest. Event bookmarks support an explicit raw +/- window export; bounded retention can truncate coverage and the slice metadata reports the available/requested range. Passive text trigger rules can add event bookmarks after explicit arm; automatic indefinite raw fault capture remains future work. Very slow local recording finalization or loading a large bounded replay can still block the UI; asynchronous indexed long-session loading is a future optimization.

## Physical integration boundary

The original generic vendor interface is historical. The v0.7 opt-in Windows x64 adapter below uses actual pinned official SDK declarations and explicit dynamic loading for receive/management methods only; physical CAN transmission remains absent. Verify Windows runtime, isolated bench, silent mode and timestamps before real use.

Real SerialPort is optional and manually opened read/write; opening does not submit bytes; the workspace requires per-send confirmation. do not assume QSerialPort open leaves RTS/DTR unchanged on all USB adapters. Linux PTY tests use a local synthetic pseudo-terminal, not a vehicle device. Windows COM and ZLG hardware remain independent validation tasks.

## v0.3 diagnostics and session paths

- Immutable accepted display batches also feed DBC Watch/Scope, filtered RX by exact channel, ID and frame format. Decode each matching frame once; maintain per-source continuity independently of signal filter. Raw event retention and scope retention are bounded separately. The graph coalesces repaint work and uses actual samples with independent min–max scaling; no synthetic interpolation or cross-source clock claims. The graph explicitly marks missing/invalid/source-gap segments. CSV exports actual retained sample metadata.
- Session catalog scans explicitly selected local paths only with bounded read and entry limits. Footer presence is not integrity validation. Successful strict replay marks a specific version (size/mtime/footer hash); a changed file is unverified. Recovery writes a verified contiguous schema2 prefix to a new path using NewOnly, stopping at first invalid line/regression/footer; its new footer verifies the derived stream only, not the original file. Original loss is unknown.
- The passive Trigger engine consumes complete certain text reassembly notifications (not hex/raw/history rebuild, not replay/TX). Rule-level literal match and role/channel filtering, bounded dedup/cooldown, creates anchored bookmarks; overlapping logs never duplicate the same underlying rule hit. Replay/scene transition and project restore disarm the engine. Per-file bookmarks survive session changes, while ephemeral scene marks are not saved across sessions.
- Multiport serial registry opens at most eight canonical local source identities, one reader per port with independent epoch, counters, status. A duplicate alias is rejected. All are manually opened read-only and close before replay. A receive-only software interface does not guarantee adapter control lines are unaffected.

## v0.4 analysis and product workflow

- Trace analysis preserves immutable original events, uses independent per-source continuity and per-message source/channel/ID/format/direction keys; interval statistics cover retained event-ending intervals with a known preceding continuous source. Difference highlighting is against the previous comparable event, not an arbitrary reference; the exact DBC name is channel/std-ext metadata only and does not change frame bytes or decode success. Software capture/arrival intervals are not physical bus timing.
- Channel Stats consumes accepted display events into fixed bounded time buckets and a bounded recent CAN ID sample. Rates use a full fixed 2/5/10-second observation window and PC arrival time. Separate event-share bar denominator counts observed CAN events, not bus utilization; truncated ID detail is qualified. Gap/sequence anomalies refer to observed streams, not hardware errors. Aggregate count and raw recording layers are separate.
- Scope supports engineering-unit independent tracks and normalized overlay, with explicit valid/invalid sample status and enum discrete visualization. Exact selection requires same seq and timestamp; other curves show nearest real samples with time difference. External shared cursor is silent to prevent selection recursion.
- Workspace schema4 named layouts contain a bounded Qt dock-state blob plus primary view and timeline visibility, not filter/config/authorization/device state. The project stores other safe settings separately. Global stop collection closes explicit RX sources and disarms mock TX; starting collection only starts mock. Recording start/stop remains separate. Opening a project never reconnects hardware or re-arms TX or text triggers.


## Isolated v0.5 guided acceptance

The Acceptance toolbar action creates a new MainWindow in acceptance-only mode with a fresh EventHub and no physical serial panel or real device access. All recorded events come from a fixed synthetic 18-step DemoStory. QTimer schedules relative offsets; actual shared host monotonic timestamps and unique source sequence/run identity are assigned by EventHub. The path is local, an existing parent is selected explicitly and a unique child is created; there is no overwrite. A separately instantiated EventHub strictly reloads the JSONL and every event's payload, flags, timestamps, source and global identity is compared. Independent Trace/terminal display filters do not alter raw recording; terminal full-line evidence maintains exact fragment indexes. Project records relative DBC/record links, watches, named layout and two file-bound bookmarks. Loading preserves current screen geometry and never restores TX or hardware access. Cancel stops the future injection timer and recorder; any partial file remains partial, and no complete project is written.

Temporal association lists retained CAN events in a signed ±500 ms host-arrival window; exact event navigation uses its unique retained seq (and guide matches full original identity), not same-ID substitution or a guessed cross-device relation. Replay seek selects the prefix upper bound by binary search, reconstructs exactly the bounded tail limited by history count and bytes, and preserves logical evictions and complete archival export. Actual replay remains read-only.


## v0.6 presentation boundary

The six primary view actions live in a fixed native activity toolbar; QMainWindow dock visibility and named project layouts remain independent of EventHub subscriptions. Appearance and font size are local QSettings preferences only, not stored in projects or recorder authorization metadata; explicit command-line themes and automated smoke tests do not persist preferences. Both palettes share semantic tokens, and custom painters/model roles are recolored rather than substituting new data. Exact bookmark navigation verifies the retained sequence and recorded time; an unavailable early bookmark clears exact panel selections and blocks raw copy/watch/export until a strict matching recording can recover it. A bounded rolling history is not archival loss or physical bus utilization.


## v0.7 physical CAN RX-only boundary

Explicit device selection -> ICanRxBackend on isolated working thread -> bounded mailbox -> GUI-thread EventHub physical gate -> shared Trace, DBC/watch, Console/Log subscriptions and recording. No real transmit function exists at the adapter boundary; physical RX excludes Mock CAN and all TX/replay. Async stop drains accepted records; if SDK release is uncertain, physical gate remains quarantined until process restart instead of fabricating disconnect or unloading a possibly active library. Device clock raw us converted to ns, host capture/arrival kept separately. Separate CAN and FD queues are not device-synchronized global ordering. Only normal supported payload frames become raw RX; invalid, remote/error/echo or unknown records are explicitly counted, not represented as ordinary frames. Software external receive drops are an ingress subset, hardware loss/utilization unknown. Physical-rx recording header and optional ESI remain backward-compatible for existing mock records; projects do not auto-connect. See ZLG_200U_INTEGRATION.md and code for pinned SDK acquisition.

## v0.8 indexed archive and TX boundary

Recorder and replay share explicit 2 GiB / 5,000,000 event ceilings. Recorder reserves an integrity footer, never intentionally exceeds the contract, counts skipped events, and finalizes at limit. Archive preparation streams validated JSONL with bounded per-block indexes and byte SHA; it retains at most a bounded EOF history plus cache. Background native open/seek creates immutable validated results and applies only to the current archive. Cancellation never installs a partial archive or enables TX. Per-block byte rechecks detect later changes to the bytes used. Schema1 has no original checksum assurance. Export and recovery stream exact event records; derived prefix loss remains unknown. See REPLAY_V080.md.

Physical CAN source is separate from Mock and defaults to listen-only. A normal-mode connection enables manual single-shot and Console sends. EventHub owns the central bounded owner FIFO, at most one physical request in flight, one handoff per 30ms drain. Controller/SDK own actual execution and no automatic retries; pending stop and disconnect cancel not-yet-started work. Accepted result is a separate physical/CANn/tx event with host capture/arrival and no device timestamp/wire guarantee. Physical periodic and sequence jobs remain Mock-only. Each UART opened in the UI has a bounded TX queue ready for manual sends without arming and serialtx/PORT accepted bytes with host evidence; no inferred wire completeness. Real Windows electrical and hardware validation pending. Project loading and replay never arm or open physical devices.
