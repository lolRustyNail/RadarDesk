# CanDesk 0.11.0-preview — Automotive Bus Workbench

<img src="assets/CanDesk.png" width="88" alt="CanDesk">

CanDesk brings CAN, CAN FD and UART traffic into one workspace for recording, replay, DBC decoding and manual transmission. It opens existing RadarDesk projects, recordings and TX drafts directly. On first launch it copies theme, font size and saved CAN mode preferences without connecting any device.

[中文说明](README_zh.md) · [Windows installer](WINDOWS-INSTALL.md) · [Release notes](RELEASE_NOTES.md)

- Serial ports are ready for manual TX on connection. Stop cancels queued data without locking the port. Connecting, loading projects and replaying data never send automatically.

## 0.10.25-preview — Trace readability, bookmark origin and terminal line provenance

- Fixed-width Trace cells follow the interface text size. Source names containing percent signs remain literal. A keyboard row menu copies the selected frame's complete HEX, independent of pointer position.
- Activating a bookmark reveals its original window title on the free canvas if it was off screen. A reachable source stays in place; saved geometry and original frame identity are preserved.
- At the 64 KiB partial-line boundary, the serial terminal now associates the prior row with its actual last contributing fragment, not the next event.
- The device panel recommends a restart only for a CAN cleanup fault with resources still reserved. Ordinary released errors do not imply a restart; connection and TX remain explicit.

## 0.10.24-preview — Responsive replay exports and visible Trace sources

- Save a fault window from a native offline replay without blocking the workbench; cancel before the result is published. A source change, mismatched revision or existing destination prevents publication. Live, ASC and CSV exports keep their existing behavior. [Fault-window scope](docs/FAULT_WINDOW_PROVENANCE.md)
- Hover or inspect a grouped Trace row with a screen reader to identify its representative frame's source and original sequence. Groups, counts and original archive rows do not change. [Trace source identity](docs/TRACE_SOURCE_IDENTITY.md)
- Replay now distinguishes a verified individual frame from a not-yet-complete time prefix. An accepted Play/Pause takes precedence over an older queued Curve navigation request. [Bookmark identity](docs/BOOKMARK_PROVENANCE.md)

## 0.10.23-preview — Exact replay navigation and device-owned diagnostics

- A bookmark or Curve sample locates the verified original event by sequence and nanosecond timestamp, including dense equal-time groups beyond the bounded raw history. Cancellation, a newer source/selection and missing identities never select a substitute frame. Ordinary inclusive time seeks and subsequent playback preserve their semantics. [Bookmark provenance](docs/BOOKMARK_PROVENANCE.md)
- Short non-static replay timelines display fixed ns/µs units; full precision remains in time tooltips and accessible text. No fabricated duration or change to recorded timestamps. [Replay transport](docs/REPLAY_TRANSPORT.md)
- Completed CANFD diagnostics stay with the owning device profile and index. Disconnect retains the same profile's history; replacing it clears released diagnostics. An unreleased cleanup failure still blocks connection, project load, replay and update handoff. Mode preferences remain offline drafts.

## 0.10.22-preview — Safer exports, consistent replay and Trace updates

- Fault-window JSONL and bounded live CSV use private staging and no-replace publication. A competing destination is never overwritten, a cancelled or failed write is not published, and originals remain read-only. [Fault-window export](docs/FAULT_WINDOW_PROVENANCE.md) · [capture evidence](docs/SESSION_EVIDENCE.md)
- The Session Center distinguishes declared original-session loss from the new fragment writer's count. Missing claims remain unknown. Replay controls and CSV menu entries follow the validated source; static same-timestamp archives remain browsable and exportable, while invalid archives show an explicit reopening hint without losing the original diagnostic. [Replay controls](docs/REPLAY_TRANSPORT.md)
- Trace creates fewer temporary grouping keys without changing retained frames, per-source identities, order, counts or payload and flag display. [Synthetic measurements](docs/TRACE_WINDOW_PERFORMANCE.md)

## 0.10.21-preview — Installer choices, reliable update status and device forms

- The interactive Windows installer suggests the most recent eligible installed preview's local base folder. Previously recorded desktop-shortcut choices are offered again; if unavailable, the checkbox defaults to on. Both choices remain editable. Explicit command-line selections and silent installation retain their behavior; older installations, shortcuts and projects are not overwritten. [Installer](WINDOWS-INSTALL.md)
- Rechecking an already downloaded and verified update explicitly asks whether to discard the staged package. Keep is the default: no new request, deletion or installation. Check failures and advisory-only results cannot restore a discarded package. The Help menu distinguishes verified new releases, no newer release, pending verification and failure; an older background result cannot overwrite a newer manual check. [Updates](docs/UPDATE_WORKFLOW.md)
- Adding a device keeps a manually entered display name while changing transport. Untouched names follow the selected type; only fields applicable to that type are saved. Device creation remains offline; no connection or send permission is granted.

## 0.10.20-preview — Bookmark navigation, capture recovery and inline signal details

- Previous/next bookmark starts at the selected event. Cancelling a lookup outside the current cache leaves the replay position and selection unchanged. See [bookmark behavior](docs/BOOKMARK_PROVENANCE.md).
- Recover an interrupted recording into a new file from its verified contiguous prefix, without replacing the original or an existing destination. Explicit format metadata identifies recovered prefixes. Fault-window exports distinguish original loss declarations from new write counts; unknown loss is not zero. [Recovery](docs/SESSION_EVIDENCE.md) · [fault windows](docs/FAULT_WINDOW_PROVENANCE.md)
- Close an expanded receive workspace safely. With large text and a narrow table, six inline DBC signals fit fully and longer lists can scroll. Switching channels or filtering out a message clears the previous signal's hover details.

## 0.10.19-preview — Remember CANFD-200U connection mode

- Remember the last deliberately selected Listen-only or Normal Mode locally for the same saved device profile and index. New profiles, changed indices and unknown settings start in Listen-only. Project files do not contain the local preference or runtime permission.
- Reopening the project, restarting and disconnecting restore only the offline selection; no automatic connect, reconnect or submission. Replay remains read-only. Normal Mode requires an explicit connection click on an authorized isolated bench; SDK acceptance is not bus ACK.
- Unused channel parameters collapse. Counters, copyable low-level errors and driver links sit under Diagnostics; connection failures remain visible without expanding it.

## 0.10.18-preview — CAN receive and transmit workspaces

- Filter received frames by time, channel, ID, name, frame type, direction, byte length and data. Click a mapped message name to inspect signals under the frame using the current DBC. Double-click for full details.
- Reorder saved transmit frames and check HEX bytes alongside DBC signal values. Row actions send the saved frame. The editor sends the current draft.
- **CAN transmit behavior has changed.** Listen-only remains the default. Use active mode only on an authorized isolated bench. Once connected and bound to a live active channel, Send or Enter in CAN Console submits a request without a separate unlock. Connecting and loading projects never send frames. Stop TX cancels queued work. An active channel remains available for the next deliberate send. Replay remains read-only and UART permission is unchanged.

## 0.10.17-preview · Independent window chrome, source-qualified receive health and a lighter session catalog

- Maximizing a workspace pane no longer replaces the application's own title controls. Main and child windows retain independent maximize, restore, minimize and close actions. Sortable DBC headers fit the currently active label plus arrow at larger fonts without overriding later manual widths; true 200% DPI regression covers narrow and expanded workspaces and Explorer selection borders.
- Receive health distinguishes original archive declarations from the current replay's observation loss. An explicit zero is not the same as an absent declaration or external ASC/legacy data; an invalidated archive is not evidence of zero loss. Original FD ESI is identified as declared or unknown, Classic FD-only flags as not applicable, and DLC as derived where appropriate. CSV fields, original bytes, decoding and authorization remain unchanged. See [health provenance](docs/REPLAY_HEALTH_PROVENANCE.md) and [frame-field provenance](docs/RX_FRAME_FIELD_PROVENANCE.md).
- Session catalog refreshes once per real replay or recording action, retaining retry evidence and bounded summary limitations. Cancellation does not invent a failed file observation, and previous success is not a proof of the file's current contents. All source, CSV, offline TX draft and updater cleanup protections remain. See [testing](TESTING.md).

## 0.10.16-preview · Offline TX draft exchange, background CSV and honest replay clocks

- Exchange selected or all saved CAN TX drafts in CanDesk's versioned .rdtx.json format. Import while idle, preview every original byte/IDE/DLC/trigger/channel, explicitly append valid rows, and preserve RAW or exact DBC fingerprint. Existing drafts and files are never overwritten by exchange; no device connection, permission, scheduled execution or real TX is implied. This is not a CANoe/ZXDoc-compatible file format. See [draft exchange](docs/TX_DRAFT_EXCHANGE.md).
- Export complete validated native JSONL and supported ASC sessions to CSV in the background while browsing the workbench. Cancel, switch sessions or close without publishing a partial file; choose a new local target. CSV preserves existing column/byte semantics. Live export still covers only bounded memory history. The update installer handoff waits for any cancelling CSV transaction to finish cleanup.
- Trace/Inspector, CAN Log, scope and statistics state their actual observation clock and source; imported ASC time is not a measured device or capture clock, and compatibility-derived legacy fields are visibly labeled. See [replay observation semantics](docs/REPLAY_OBSERVATION_SEMANTICS.md) and [testing](TESTING.md). Existing per-session TX authorization and Stop TX boundaries remain unchanged; hardware and real online update installation were not exercised.

## 0.10.15-preview · Source-verified bookmarks, update workflow and compact settings

- Persist each bookmark's exact original record SHA-256, portable path, sequence and nanosecond timestamp. If bytes have been replaced at the same path, the old bookmark is not reactivated; a renamed or copied same-content file and legacy paths without a known digest require explicit source review before linking. Supported ASC and native JSONL inputs stay unmodified; only an explicitly saved project persists an intentional association.
- Update progress is readable and individually cancellable; before closing for installation choose Save project, Discard, or Cancel (default). A rejected/cancelled save leaves the workbench open and verified temporary installer available for retry. The idle-state recheck, exact asset digest/path verification, single-use handoff and normal-close requirements remain in force. No automatic install, hardware access or real TX was performed in validation.
- Settings content scrolls at narrow high-DPI window sizes, keeping safety notices and OK/Cancel reachable. Font and appearance preferences do not change hardware gates. See [bookmark source review](docs/BOOKMARK_PROVENANCE.md), [updates](docs/UPDATE_WORKFLOW.md), and [testing](TESTING.md).

## 0.10.14-preview · Exact receive navigation, read-only ASC and independent TX receipts

- Open an exact physical CAN endpoint's receive reader from Explorer, or explicitly select its visible endpoint then choose DBC. Existing independent readers and DBC mappings are not silently rebound. Deselect, project renewal and archive transitions preserve the intended identity; bookmark selection is archive-specific.
- Inspect one exact raw frame's DBC signals and explicitly add an RX trace to the scope. Replay indicates the current versus recorded-start definition; historical TX is not used as a fabricated RX observation. External ASC supports a deliberately bounded, single-segment classic CAN/CAN FD subset for local read-only replay and CSV. Original file time, channel, direction and bytes remain distinguishable; unsupported records reject rather than being dropped or guessed.
- Numeric DBC encoding compares exact unique forward values; ambiguous/non-grid values are not silently rounded into a different code. Physical TX receipt state is independent of lossy display events and tied to the submitted request/row and session. Report SDK acceptance only, never wire/ACK confirmation. The independent session grant, STOP TX and listen-only/replay locks are unchanged; no automatic connection, send or retry.
- Expanded glyph inventory tests cover actual UI literals, new endpoint/ASC flows and combined source integrity. See [receive workspace](docs/CAN_RECEIVE_WORKBENCH.md), [ASC scope and limits](docs/ASC_READ_ONLY.md), [DBC](dbc/README.md), [testing](TESTING.md). Hardware certification is not claimed.

## 0.10.13-preview · Integrated receive workspace, TX editing and typography

- **CAN RX** upgrades the existing Trace without duplicating controls; payload appears next to ID/DBC name, stable per-ID summary, visible-column search/copy and view-local clear/restore preserve original events and other readers. Existing projects retain their source binding and chosen columns.
- **CAN TX** editing and saved-row actions clearly distinguish drafts from submitted frames. Saved DBC editors retain exact representable values and their source; a changed mapping requires explicit review, and non-roundtrippable bytes remain locked read-only rather than silently changing to a sendable RAW draft. Unsaved RAW and DBC drafts stay independent when switching sources, including all frame identity and payload fields; compact high-DPI payload headings remain readable. Unconfirmed adapter handoffs stop/revoke TX and report the result to the originating workbench; manual grant, listen-only, replay and Stop TX boundaries remain intact.
- Actual 9/10/11 pt typography, installed CJK font fallback and bookmark indicator fixes are audited with real rendered Qt glyphs, both themes and synthetic bindings. No font or device library is silently downloaded or installed.
- DBC independent-signal containers no longer appear as physical frames. Project Save As protects source recordings; rejected/cancelled replay keeps passive observations; fault exports collect the permitted window and cancel on session changes. See [RX](docs/CAN_RECEIVE_WORKBENCH.md), [typography](docs/workbench-typography.md), [testing](TESTING.md).

## 0.10.12-preview · CAN TX workbench and compact docked readers

- Open **CAN TX** from the workbench toolbar. See the saved frame list and live editor with byte grid, HEX, CAN ID, frame format, byte count and DLC. One click sends the current valid frame or the selected saved row; no repeated dialog after a separate deliberate session grant. Connection, selecting a source and loading a project never authorize or send.
- The default ZLG Listen-only mode remains TX locked. ActiveBench connection is not authorization; Stop TX cancels pending submissions and revokes the session grant. Disconnect, replay, stale channel bindings and invalid frames remain blocked; physical CAN is manual only. No changes to the independent UART grant.
- Narrow docked windows give bottom terminal panes the full workspace width instead of clipping the first timestamped row. Actual View theme actions and fresh dark replay are covered by synthetic rendered navigation tests.
- Pinned official 200U runtime includes the two verified original `can.xml` paths. Package/license gates and app-local checks remain; physical hardware operation is not certified. See [local TX workflow](docs/LOCAL_TX_WORKBENCH.md) and [testing](TESTING.md).

## 0.10.11-preview · Integrated workbench title, command groups and bookmark navigation

- Supported Windows/X11/Wayland platforms use the workbench menu as title area. Blank space moves the window and the thin outside border resizes it through Qt's native system operations; accessible button and context-menu actions retain normal maximize, minimize, restore and close. Alt+Space provides the workbench window-command fallback.
- Grouped command toolbar retains direct device, DBC, Trace/UART/Scope/statistics/recording commands. Safety controls are placed before potential toolbar overflow, with a written and keyboard-reachable Stop TX action.
- Remove the selected current-session bookmark from Explorer right-click, Explorer-scoped Delete, or the bookmark button dropdown. No deletion of raw records or other same-sequence/timestamp archives; project metadata saves the surviving marks.
- Retains ZLG 200U local `candtu.ini` fix, pinned vendor runtime and strict file-only prerequisites, all prior navigation/DBC/replay functions and version-isolated Windows installation. No claim of real physical multi-monitor, Win11 native hover Snap Layouts flyout, device or live-update installation. [Testing](TESTING.md) · [GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases).

## 0.10.10-preview · Preserve the ZLG 200U local runtime INI

- The exact optional local `kerneldlls/devices_property/candtu.ini` may exist after a vendor session. A bounded ordinary-text or BOM UTF-16 file is admitted during repeated file-only checks without rewriting it. Fixed SDK hashes, selector, plugin allowlist, explicit connection consent and device/TX boundaries remain unchanged.
- Directory/reparse points, binary control data, oversized state, other paths and unreviewed plugins remain rejected. The runtime file is not a distribution asset.
- Native Windows package tests exercise the existing file across separate launches and verify preservation; physical 200U connection and listen-only CAN0/CAN1 receive, disconnect/reconnect and restart still require isolated bench acceptance. [ZLG guide](docs/ZLG_200U_INTEGRATION.md) · [Testing](TESTING.md) · [GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases).

## 0.10.9-preview · Precise terminal selection, window snapping and connection recovery

- Terminal clicks retain the exact displayed line, including separate lines from the same UART read; ordinary hover no longer resembles a second selection. Real rule highlighting and Ctrl/Shift multi-selection remain. Bookmarks still identify exact raw events and the originating window, not synthetic line IDs.
- In free layout, moving/resizing near neighboring or viewport edges snaps within 8 logical pixels. Hold Alt to bypass, or disable per workbench via View/layout menu.
- The 200U panel opens directly on interface settings. Connect rechecks the exact bundled files, canonical application working directory and required system VC++ 2013 x64 runtime on each attempt, including after project restore. Copyable failure details and official prerequisite links remain; connection requires manual consent and does not authorize physical TX.
- For GitHub Releases API HTTP 403/429, one read-only public Atom query may show a newer-version advisory. It cannot enable in-app downloading/installing without verified API asset metadata, manifest and SHA-256.
- Preserves 0.10.8 bookmark navigation, DBC channel mapping, Explorer frame, version-isolated installer and data retention. [GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases) · [200U](docs/ZLG_200U_INTEGRATION.md) · [Updater](docs/UPDATE_WORKFLOW.md) · [Testing](TESTING.md).

## 0.10.8-preview · Bookmark navigation, DBC mappings and Explorer polish

- Double-click a bookmark to reveal the original analysis-window instance and locate its exact raw event. Existing filters/bindings remain intact; missing/deleted source windows or evicted events are not substituted. Window identity persists with recording-associated bookmarks; old projects retain event-only navigation.
- Right-click a CAN0/CAN1 endpoint to import, replace or repair that logical channel's DBC. Mapping status is visible in the Explorer; the dictionary offers the same operation directly, including via Device → DBC database management in an offline project. A canceled or invalid input does not replace a valid definition.
- The Explorer retains a consistent one-pixel frame around its viewport when selection, hover or focus changes.
- This preview retains the reviewed bundled ZLG 200U runtime, separate driver/VC++ 2013 x64 prerequisites, directory chooser, version-specific shortcuts and explicitly confirmed updater workflow. [GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases) · [Installer](WINDOWS-INSTALL.md) · [Testing](TESTING.md).

## 0.10.7-preview · Bundled ZLG 200U and configurable Windows installation

- Integrated Codex's reviewed UI cleanup: concise offline controls, distinct instrument icons and labels, clearer empty/replay states, and compact Trace/terminal telemetry without hiding nonzero errors. The ZLG bundled SDK check and explicit hardware/TX gates remain intact.
- Windows x64 builds enable the pinned official ZLG USBCANFD-200U adapter by default. The complete portable ZIP and installer include the reviewed vendor DLLs/configuration subset and original BSD-style notice; the device panel checks the exact application-local SDK automatically. No SDK file picker is required for normal use.
- The installer offers a base-folder choice and shows the actual version-specific subfolder; a desktop shortcut is selected by default and can be deselected. Start menu, version isolation and preservation of prior versions/settings/project files remain. A ZLG device is never automatically opened or sent data.
- The Microsoft VC++ 2013 **x64** runtime and applicable ZLG device driver remain separate vendor prerequisites, not redistributed or silently installed. Missing prerequisites are reported. The standard native offline tests do not certify real hardware, bus behavior or cross-version update installation.
- Use [GitHub Releases](https://github.com/lolRustyNail/RadarDesk/releases) for published versions after CI. [200U integration](docs/ZLG_200U_INTEGRATION.md) · [Installer](WINDOWS-INSTALL.md) · [Verification](TESTING.md).

## 0.10.6-preview · Windows installation and verified application updates

**Windows x64 downloads:** [verified 0.10.6-preview Release](https://github.com/lolRustyNail/RadarDesk/releases/tag/v0.10.6-preview) includes a 59.3 MiB Setup.exe, 65.7 MiB full portable ZIP and exact update manifest. See [Windows installer instructions](WINDOWS-INSTALL.md).

**Portable Windows option:** when a successful main Actions run includes CanDesk-windows-x64-portable, download the complete ZIP and run the adjacent CanDesk.exe directly; no Qt SDK or environment setup. See [Windows portable instructions](WINDOWS-PORTABLE.md). The EXE-only instructions below remain separate.

- Windows x64 can use the separate no-SDK portable ZIP or per-user version-isolated setup. Previous versions and user projects/settings are preserved.
- The Help menu checks the fixed public CanDesk GitHub Releases repository. An installed preview performs a low-frequency availability check; downloading, shutting down the idle workbench and running the installer require explicit user action. No automatic installation, elevation, physical device operation or TX change.
- Update metadata, the manifest and installer have strict version, URL, size and SHA-256 checks; checksums are not publisher signatures. Only a new exact trusted main version with both platform and real distribution gates green is eligible for automatic GitHub publication.
- The integrated fresh Linux Release build passed **90/90 CTest (383.06 s)** and the three focused updater tests passed **3/3 (60 actual assertions)**. The exact released main run passed Linux **90/90**, Windows **89/89**, native Schannel, portable startup, real install/startup/uninstall preservation; all three published files were downloaded and SHA-256 verified independently. Real-network cross-version installation and physical vendor hardware are not certified; the standard build has the optional ZLG SDK adapter disabled. [Update workflow](docs/UPDATE_WORKFLOW.md) · [Verification](TESTING.md).

## 0.10.5-preview · Smoother native terminal following

- CAN CLI/Log and UART retain exact wrapping and native row geometry while avoiding repeated conservative bold text layout for unchanged displayed rows. A strictly bounded, context-aware cache keeps the original text, fragment anchors, filtering, selections, follow/pause behavior, per-window retention and TX safety unchanged.
- [Terminal wrap-cache behavior and performance boundaries](docs/TERMINAL_WRAP_CACHE.md) · [Verification](TESTING.md). The independent synthetic native benchmark showed repeatable GUI scheduling improvements. Final uninstrumented Linux product verification passed 87/87, both real terminal highlight audits passed 22/22, and the strict normal-follow two-minute mixed workload preserved all 287,309 accepted/displayed/recorded/replayed events with zero ingress/display/record loss. Hosted Windows/Linux CI remains the promotion gate; no physical device or real-time latency claim.

## 0.10.4-preview · Recoverable project DBC references and validated device configuration

- Opening a project distinguishes a missing/invalid configured DBC from an effective loaded dictionary. The affected channel's reference and diagnostic remain discoverable and portable across Save As; an unrelated same-name file is never selected automatically. Existing definitions, other channels, raw records and TX authorization remain independent.
- Device-first v5 projects validate inner CAN/UART format metadata before replacing the current workspace. Malformed formats are rejected rather than silently replaced with plausible defaults; valid missing/empty settings retain offline defaults and builds without SerialPort preserve valid dormant formats.
- [DBC recovery and path protection](docs/PROJECT_DBC_RECOVERY.md) · [Portable device settings](docs/PROJECT_DEVICE_SETTINGS.md) · [Verification](TESTING.md). Integrated local software verification passed 85/85; independent no-SerialPort targeted verification passed 3/3. Hosted Windows/Linux CI remains the promotion gate; no physical device certification.

## 0.10.3-preview · Whole-archive CAN match preview

While a valid CAN replay is paused, open **Session → Whole-archive CAN search (整档查找 CAN 帧…)** to find previous/next exact frames even outside the rolling on-screen history. Choose an actually observed recorded CAN channel, exact numeric ID and standard/extended format, optionally contiguous byte values (`??` matches one byte). Each match previews its original archive ordinal, sequence, relative PC time, direction, CAN format and complete HEX. The search never wraps or moves playback, changes Trace state/bindings, opens a device or sends anything. Read failures invalidate only the corresponding active archive and keep TX locked.

[Usage, safety boundaries and actual native evidence](docs/ARCHIVE_CAN_FIND.md) · [Verification](TESTING.md). Integrated Linux software verification passed all 83 tests; the exact synthetic preview below was reproduced byte-for-byte by the integrated app. Hosted Windows/Linux CI still gates release promotion.

![Actual native whole-archive match preview at 125% DPI on the independent synthetic fixture](docs/images/archive-find-preview-dark125.png)

## 0.10.2-preview · Honest session and statistics evidence

- The session catalog remembers the latest completed **strict replay-open attempt**, distinguishes a prior success/quick-summary match from a new full-file verification, and records an actual failed attempt as retryable instead of keeping a misleading success badge. Cancellation, stale workspace reads and hardware/recording gates do not create file failures.
- Statistics distinguish the validated replay prefix from events actually observed by the analysis window, including bounded retained suffixes and unconfirmed cursor catch-up. Hotspot rankings describe observed events, not necessarily the whole archive.
- [Session evidence](docs/SESSION_EVIDENCE.md) · [Statistics observation coverage](docs/STATS_OBSERVATION_COVERAGE.md). All prior data-first controls, archive sources and DBC reference checks remain available.

## 0.10.1-preview · Data-first diagnostic readers and offline replay

The four common independent readers put data first and move low-frequency commands into native tools. Use **View → Free canvas grid Tile (Ctrl+Shift+G)** or the bottom layout menu: a wide workspace gives Trace the full top row and three terminals below; a narrow workspace uses two rows with vertical scrolling when needed. Existing Focus, filters, source bindings, independent selections, raw evidence, and TX locks are retained. No saved project is tiled automatically. The replay strip adapts to its allocated width, and Signal Scope distinguishes the latest displayed RX observation from the selected historical event.

[Four-reader workflow and native evidence](docs/DATA_FIRST_WORKSPACE_V0101.md) · [Trace tools](docs/TRACE_DATA_FIRST_COMPACT.md) · [Terminal controls](docs/TERMINAL_DATA_DENSITY.md) · [Replay controls](docs/REPLAY_TRANSPORT.md) · [Signal Scope](ui/SIGNAL_SCOPE.md) · [Verification](TESTING.md)

![Actual native 900×520 dark 125% data-first layout showing four complete first data rows](docs/images/data-first-v0101-minimum.png)

## 0.10.0-preview · Recorded-source index, DBC provenance and local Windows launch

Replay lists **actually observed** CAN/UART aliases from the complete validated recording, including sources outside the bounded display history; a file-only alias is not saved as a physical binding. DBC comparisons identify the parsing definition at recording start versus the current mapping, without copying or automatically loading a DBC file. A checked local Windows launcher accompanies the EXE-only CI artifact, using the explicitly selected matching Qt kit and no bundled runtime or installer.

[Replay sources](docs/REPLAY_V080.md) · [DBC start-time definition provenance](docs/DBC_START_PROVENANCE.md) · [Windows download and launch](WINDOWS-LAUNCH.md) · [Verification](TESTING.md)

![Actual native offline replay: the physical COM5 binding and the recorded COM7 source remain distinct](docs/images/replay-source-v0100.png)

## 0.9.9-preview · Independent Trace observation

Two Trace windows can now work side by side in aggregate and chronological modes. A normal click publishes a distinct exact-frame cursor without changing either window's local selection, filter, follow or freeze state. Explicit raw-frame navigation remains targeted. Statistics hotspots use the actual live or replay channel, never a temporarily overridden device alias. The single-row workbench and global TX stop remain unchanged. Empty-project acquisition, recording and CAN authorization start disabled before the first UI timer tick. The CAN TX Inspector distinguishes real device occupancy, listen-only, active-bench grants, the selected current binding, replay and independent Mock without inventing a DBC or a send path. [发送安全状态](docs/TX_INSPECTOR_STATE.md) · [使用与验证](docs/TRACE_SELECTION_SYNC.md) · [Verification](TESTING.md).

![Actual native Qt device-first workspace: chronological and aggregate Trace](docs/images/trace-sync-v099.png)

## 0.9.8 Preview · Single-row engineering workbench

Configure devices and create independent controls in the **left project tree**, run acquisition/record/replay from a **single top row**, and manage layouts **below the canvas**. Closing the tree keeps the native menu/keyboard routes available; empty projects offer an offline demo. CAN TX state and the global stop stay labeled even on narrow screens. [使用说明、原生界面对照与快捷键](docs/WORKBENCH_V098.md) · [Verification](TESTING.md).

## 0.9.7 — Refined compact window seams

The previous four-pixel resize target was also painted as a heavy four-pixel frame. Compact windows now use a continuous one-logical-pixel outline, coherent header/body fill, a consistent flat grip mark, and a single accent line for the active window. The complete four-pixel pointer target, geometry, native docking and title recovery remain unchanged. Project compatibility, independent terminals, highlighting, capture and replay are preserved. See [actual Windows pixel comparison and screenshots](docs/COMPACT_EDGE_REFINEMENT_V097.md).

![Actual native screenshot comparison, not mockup](docs/images/seam-v097-comparison.png)

## 0.9.6 — Independent compact control chrome

Right-click an independent control in the project tree and enable **Hide title bar (compact display)**. Ctrl+Alt+T toggles the current control. The free canvas retains a thin titleless grip, real drag/edge resize, double-click focus/maximize and a restore affordance. Docked panels independently use a slim native Qt title widget; floating panels retain native window chrome and remember the preference. Source, RX/TX permissions, filtering, Aa highlighting, raw data, and recording remain unchanged. Project and named layout persistence; older projects default to normal titles. Actual verified Windows screenshots and usage: [Compact workspace](docs/COMPACT_WORKSPACE_V096.md).

![Actual Windows compact replay workspace](docs/images/compact-v096-after.png)

## 0.9.5 — Configurable terminal highlighting

New in the Windows-verified release: independent, configurable keyword and bounded-regex highlighting for CAN Console, receive-only CAN Log, and UART. Click **Aa** in a terminal, set precedence, enabled state, whole-word/case sensitivity, text or whole-line scope, bold, and foreground/background for light and dark themes. Six severity defaults; per-view project persistence, raw capture and replay remain independent. No ANSI/VT100 parsing, new device connection, or transmission behavior. [Usage and genuine Windows screenshots](docs/TERMINAL_HIGHLIGHT_V095.md).

![Actual Windows Qt workbench](docs/images/terminal-highlight-v095-light.png)

## 0.9.4 — Classic engineering workbench

The native device-first workspace now uses a compact, original engineering ribbon with real category commands, an always-visible measurement and safety strip, a conventional resource tree, and bottom project desktop tabs for existing named layouts. The independent free-window canvas, docking, explicit hardware configuration, offline replay and transmit guards remain unchanged. No Vector source, logos or screenshots are redistributed.

[Classic workbench design and usage](docs/CLASSIC_WORKBENCH_V094.md) · [Verification](TESTING.md)

## 0.9.3 — Native UI audit and compact workspace refinement

**Actual native UI improvements:** high-contrast native MDI chrome, compact toolbar with visible critical layout controls, pinned binding/safety header above independently scrollable content, complete channel suffix on narrow source selectors, concise terminal counters and controls, direct named-layout restore. No auto-connect, no new hardware behavior. [Audit, shortcuts and limits](docs/UI_AUDIT_V093.md).

![Actual native UI](docs/images/workspace-v093-light.png)

## 0.9.2 — Free-layout native workbench preview

**New:** the empty device-first workspace now defaults to an actual Qt MDI free canvas. Move and independently resize each control inside the workspace, overlap, tile/cascade, maximize/restore, and save layouts. Switch back to the established dock/tab/floating workspace with one command. Source bindings, raw recordings and TX safety are independent of geometry; no automatic hardware connections. [Design and usage](docs/FREE_WORKSPACE_V092.md)

![Native free canvas](docs/images/workspace-v092-free.png)

## 0.9.1 — Device-first native workspace hardening

## 0.9.1 — Workspace lifecycle and layout fidelity

- Rename device or view metadata without changing its identity; replacing a physical port/index atomically creates a new UUID, clears affected bindings and restores safe defaults. Active devices must be explicitly disconnected before identity replacement/removal.
- Device/control creation and deletion no longer reuse stale filters, text drafts, or TX task lists. Hiding a control leaves its independent subscription intact. Named layouts preserve registered central-tab ordering, visibility, bidirectional tab/dock placement, native floating geometry and explorer collapse; don't resurrect removed controls.
- Strict v5 presenter/Qt-layout preflight before changing the current project. No automatic disconnect of active serial when opening another project/replay. Project save protects linked raw records/DBC from accidental overwrite. Exited replay leaves only an inactive reference; no auto-opening or TX.
- Source pickers preserve highlighted rows during routine refresh, reject removed IDs, distinguish empty and missing sources, transfer focus out of hidden editors, and display full accessible status.
- See [workflow](docs/WORKSPACE_LIFECYCLE_V091.md) and [native regression evidence](TESTING.md). Linux Qt6.8.2 native verification; v0.9.1 Windows build/runtime and real hardware remain unverified.

![Actual v0.9.1 native configured controls](docs/images/workspace-v091-controls.png)

![Actual v0.9.1 device edit dialog](docs/images/workspace-v091-device-edit.png)

The earlier sections preserve v0.9 and older functionality/history.

## 0.9 — Devices and controls are separate

Normal launch is an empty offline project: no default physical devices, synthetic stream, sample DBC or TX jobs. Add a ZLG 200U profile (CAN0/CAN1 endpoints), up to eight configured serial ports or an explicitly unimplemented Ethernet placeholder. Add independent controls and bind their stable endpoint IDs; multiple trace/CLI/receive-only log controls share one device channel without opening it twice. Project-level analysis tools are added on demand. Configure and connect devices manually. Serial and normal-mode CAN connections support manual sending immediately. Sample data lives only in an explicitly opened independent demo.

Project schema 5 persists configuration, not connected state or TX grants; legacy project aliases migrate as unbound views. Main control tabs can be moved to native docking windows (tree context menu), and Ctrl+Shift+M focuses a central control without stopping subscriptions. See [device-workspace design](docs/DEVICE_WORKSPACE_V090.md), [Chinese README](README_zh.md), and [testing evidence](TESTING.md).

![Actual native v0.9 clean workspace](docs/images/device-workspace-empty.png)

![Actual native v0.9 disconnected source bindings](docs/images/device-workspace-bound.png)

The historical notes/screenshots below describe explicitly isolated examples or earlier UI versions, not normal v0.9 startup. Physical Windows/ZLG/real-bus behavior of v0.9 remains unverified.


**A native automotive embedded-debugging workstation.** CAN trace, CAN text console, passive CAN log, UART, DBC analysis and a guarded transmit workbench in one dockable Qt application.

> **Historical v0.8.0 isolated-example behavior:** Native C++/Qt automotive-debugging workbench. Default CAN remains Mock and real ZLG defaults to listen-only. Optional pinned Windows x64 USBCANFD-200U active-bench single-shot CAN/FD and fragmented Console TX require independent opt-in and per-action confirmation. Periodic/sequence physical sending is not supported. Optional UART RX/TX is manually opened per port, default RX-only. Physical CAN/Windows runtime and actual electrical operation remain unverified; all examples are synthetic.

[中文说明](README_zh.md) · [Architecture and limits](docs/ARCHITECTURE.md) · [Release notes](RELEASE_NOTES.md) · [Software verification](TESTING.md) · [Official-tool workflow comparison](docs/UX_COMPARISON.md)

## v0.8.0 — bounded long capture/replay and explicit hardware TX paths

- **Long recording and indexed replay:** recorder and reader share a 2 GiB / 5,000,000-event maximum. Writer reserves space for the integrity footer and stops cleanly at either cap; it never silently writes an oversized, unreadable file. Strict background preparation scans JSONL, hashes bounded blocks and retains only an index and bounded event window (25,000 events / estimated 24 MiB), not the entire decoded file. Cancel validation/seek; exact sequence, source and timestamp identity; block revalidation, streamed CSV, prefix recovery. Existing schema1/schema2 readable; schema1 has no original integrity footer. See [replay design](docs/REPLAY_V080.md).
- **ZLG 200U:** verified official fixed-version [manufacturer SDK](https://www.zlg.cn/can/down/down/id/223.html) 2025-08-06 Win64 headers/PE fingerprints; no vendor files redistributed. Default listen-only. ActiveBench is a separate deliberate isolated-bench option and electrically participates even when software TX is locked. Device connection, TX arm and actual single send are separate explicit actions. Existing centralized owner-aware queue dispatches at most one physical request in flight, one handoff per 30 ms drain. SDK accepted is not wire success/ACK. No automatic retry, startup/restore/replay send, physical periodic or sequence tasks. CAN console fragments preserve exact last length. Unsupported/echo/error records are not fabricated as RX. Real bus losses/clock synchronization/utilization unknown.
- **UART:** eight independent explicit local port sessions, ready for manual TX on connection without a separate unlock. Bounded queue, exact text/HEX bytes, CRLF options, explicit confirmation, stop cancels only unsent queue. Qt bytesWritten evidence is host-driver acceptance, not wire confirmation. Physical UART tests use only virtual Linux PTYs, not actual hardware.

![Actual native ZLG setup, file-only SDK probe](docs/images/zlg-device.png)

[Active-mode draft, not connected](docs/images/zlg-active-draft.png) · [Dual-channel setup](docs/images/zlg-channels.png) · [Actual UART TX UI on synthetic PTY](docs/images/serial-tx.png) · [Indexed long capture replay](docs/images/long-replay.png)

[Chinese official SDK setup and isolated bench acceptance](docs/ZLG_200U_INTEGRATION.md) · [API decisions](drivers/ZLG_API_NOTES.md)

    .\build-windows.ps1 -QtPrefix D:/Qt/6.8.2/msvc2022_64 -EnableZlgRx -ZlgSdkRoot D:/ZLG/zlgcan_x64

The option name is retained for compatibility; v0.8 includes active-bench code, with listen-only default and separately gated TX. Obtain official USB driver/runtime and SDK independently. Do not connect a real vehicle. Use only an authorized isolated test bench, and read the explicit deployment/acceptance guide before activation. Windows full cross-compile evidence is in TESTING.md; it is not actual Windows runtime or hardware evidence.

## Retained v0.6.0 — modern native workbench

**Slate (dark) and Studio (light)** are real Qt Widgets appearances, chosen in the application and switched without reloading the project. A slim activity rail navigates the six primary tools (Alt+1…6), collapsible Explorer (Ctrl+B) and Inspector (Ctrl+Shift+I) give space back to the data, and actual Workbench Settings (Ctrl+,) control appearance and 9/10/11pt reading size. The command bar brings measuring, recording, replay and global TX lock/stop into a concise hierarchy. CAN Trace, independent terminals, signal Scope and raw/DBC TX retain the same engineering functions with cleaner dense native tables and exact evidence up front. The laptop layout initially folds the project tree, not a data source. See [interface and shortcuts](docs/UI_V060.md).

    ./build/bin/CanDesk --theme dark
    ./build/bin/CanDesk --theme light
    QT_QPA_PLATFORM=offscreen ./build/bin/CanDesk --settings-smoke --window-size 1366x768
    QT_QPA_PLATFORM=offscreen ./build/bin/CanDesk --bookmark-smoke --window-size 1366x768

Theme/font preferences are local to the app, not project settings; no device/TX authorization is saved or inferred. An aged-out bookmark stays explicitly unlocated until its exact source identity is recovered from a strict matching replay.

## Retained v0.5.0 — one-click guided bench acceptance

Select **验收演示** (Acceptance) from the toolbar and choose an existing local parent folder. CanDesk opens an isolated synthetic-only window and creates a uniquely named child directory with a checked JSONL capture, synthetic DBC, and project. The route guides you from a split UART WARN line to *host-time-nearby* CAN candidates, exact raw selection on two channels with the same ID, independent Log/Console subscriptions, two engineering-value Scope tracks, and a golden CAN1 DBC draft (12 actual bytes, DLC code 9, never sent). Reopen the saved workspace/record and verify both file-bound bookmarks; stop leaves TX locked and never resumes any physical connection. The route verifies the actual recorded stream; it is not a scripted claim of hardware validation. Partial cancellation cannot claim a complete acceptance.

[Five-minute walkthrough and evidence](docs/ACCEPTANCE_STORY.md) · [Actual guide screenshot](docs/images/story-overview.png) · [Exact UART evidence](docs/images/story-uart.png) · [Golden DBC draft](docs/images/story-dbc.png) · [Read-only reopened project](docs/images/story-replay.png)

Command-line deterministic software verification (creates temporary evidence unless an existing local parent is explicitly supplied):

    QT_QPA_PLATFORM=offscreen ./build/bin/CanDesk --acceptance-smoke --window-size 1366x768

## Actual v0.6 native workbench

![CanDesk native workbench screenshot, synthetic data only](docs/images/workbench.png)

[Compact 1366×768](docs/images/workbench-1366.png) · [Golden DBC TX draft](docs/images/story-dbc.png) · [Signal Scope](docs/images/signal-scope.png) · [DBC dictionary](docs/images/dbc-dictionary.png) · [Real settings](docs/images/settings.png) · [Light Studio](docs/images/story-overview-light.png). All are actual native Qt captures, with synthetic inputs only.

## What works

- Native C++17 / Qt Widgets workspace, separate Trace, Console, passive Log and UART panels; add, rename, dock, tab and float independent panels.
- Background synthetic CAN/serial producer, bounded ingress/history/display/record queues; health diagnostics distinguish dropped input/recording from rolling UI retention.
- CAN and CAN FD trace, chronological or grouped by ID; ID/data/channel/direction filters, search, copy, freeze/follow (manual historical navigation visibly pauses follow); preserve source sequence, epoch, host capture/arrival times and optional device timestamps distinctly.
- Configurable host-side CAN Console (sample RX 0x580, TX 0x581), up to 8 bytes per text fragment, exact final length and cross-fragment CRLF; independent passive Log (sample RX 0x100) and UART with UTF-8/HEX, timeout, source-gap/uncertain-line markers and bounded history. Console/Log RX standard/extended and Classic/FD filters are independent of TX settings.
- Raw/DBC TX editing, independent channel database mapping, simple multiplexing, exact raw/physical value inspection and validation, payload/DLC preview, database-revision-bound drafts, single/periodic/sequence mock tasks with explicit authorization, individual cancellation and global stop. Replay never sends.
- Versioned JSONL recording with SHA-256 event integrity footer; read-only timed replay with seek, speed, pause, event bookmarks, bounded raw fault-window export and CSV export. DBC event inspector and pinned signal watch. The shared timeline always includes raw CAN; its Log lane overlays matching configured passive subscriptions, never creates duplicate raw events. Full offline JSONL and supported ASC sessions export to CSV in the background; ASC retains its external file clock (asc_time_ns). Choose a new destination: it appears only after validation and writing finish. Cancel, change sessions or close the workbench without publishing a partial file or replacing an existing one. Live export covers bounded in-memory history only.
- Optional actual Qt SerialPort module, default RX-only; independent per-port read/write opt-in, authorization and explicit text/HEX send; Linux synthetic PTY binary loopback tested. No auto-open or auto-reconnect. Opening a port can affect control lines on some adapters; verify the bench first.

## Retained from v0.4.0
- A consistent original native Qt engineering workspace: grouped semantic icon toolbar and measurement controls, searchable source/panel tree, six primary tool tabs, switchable three-column/tabbed terminals, compact laptop layout and project-scoped named dock layouts (up to eight), resettable without altering acquisition or TX. Layout and settings are schema4; schema1–3 projects still load. Closing/restoring layouts does not open hardware or arm TX.
- Professional Trace: per-channel DBC message names and STD/EXT identity, byte/length change highlighting, known-change-only filter, and host-arrival interval, retained-window min/max/mean/peak-to-peak jitter and count for continuous same-source frame keys. Unknown source continuity and epoch/gaps are excluded from interval/change comparisons. Historical aggregate selection resolves the exact retained raw frame; context copy/mark and filtered raw CSV retain exact provenance. No hardware timing or arbitrary user-selected reference frame comparison claim.
- Measurement statistics: independent logical source counts, cumulative/window RX/TX, payload B/s, events/s, format/ID distribution, bounded hot-ID sample and observed-event-share bars; click/double-click drill-down to matching Trace ID/channel/STD/EXT without changing raw recording. Percent share is not physical bus utilization. Separate actual software-drop accounting and 2/5/10s windows.
- CAN TX plan workbench: resizable plan/editor split, named drafts, selected task actions, actual mock accepted/published counts (not CAN ACK), pinned validation, exact payload and DLC preview even on laptop layouts, explicit global and row stops. Optional physical single/Console only under separate active-bench authorization; no automatic authorization.
- Physical-unit scope tracks with accurate independent axes and enum step views; normalized overlay remains explicit. Shared external time cursor identifies an exact same raw event only when seq/time match; neighboring samples are clearly labeled individually with delta, never an implied matching frame. Rendering is bounded and coalesced.
- Official ZXDoc and CANoe workflow review, not visual cloning. See the comparison and remaining gaps in docs/UX_COMPARISON.md.

## Previous release v0.3.0
- Signal Scope consumes each accepted visible-pipeline RX DBC sample, not just the latest watched value. Up to 16 independently normalized series, selectable time windows, frozen cursor with the exact raw sequence/engineering value/raw integer/enum, original source and gap indication, CSV export. Scope history is bounded (3,000 samples per series, 16,000 across all, 8 MiB estimated). No interpolation or device-clock synchronization claim.
- Per-channel DBC dictionary: searchable messages/fields, message byte count/DLC, bit layout, scaling, ranges, enum/multiplex and explicit parse/send eligibility. Add a field to Watch/Scope directly.
- Professional Trace filters for decimal/0x IDs and ranges, byte patterns with wildcards, format/direction/channel; preset management and column settings; filtered exact raw CSV. Independent terminal routing unchanged.
- Session Center lists explicit local JSONL sessions with bounded metadata reads; only an actual strict replay validates integrity. Recover a readable contiguous prefix into a **new** schema2 file, never edit the source; recovered prefix is explicitly marked integrity/loss unknown, not the whole original.
- Passive text fault rules (up to 8; explicit arm; complete certain RX text only; overlapping terminal matches deduplicated) create event-linked bookmarks; no transmit, no automatically written file. Saved workspace v3 stores safe layout, curve settings, rule drafts and file-associated bookmarks, never arm/start.
- Optional up to eight explicitly opened independent receive-only local serial ports; true Linux dual virtual PTY tests. All CAN traffic, including TX, remains mock. No vendor SDK or physical CAN controls.

## Build

Requires CMake 3.21+, a C++17 compiler and Qt 6.4+ Core/Gui/Widgets. Qt SerialPort is detected optionally; disable it explicitly with -DCANDESK_ENABLE_SERIALPORT=OFF for the mock-only build. Qt version tested in the development environment: 6.8.2.

### Linux

    # Debian/Ubuntu (package names/version may differ by distro)
    sudo apt install build-essential cmake qt6-base-dev qt6-serialport-dev
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --parallel
    ctest --test-dir build --output-on-failure
    ./build/bin/CanDesk

### Windows x64 / MSVC

Install Visual Studio 2022 C++ Build Tools, CMake and a matching Qt 6 MSVC 2022 x64 kit. Supply its install root to CMake:

    cmake -S . -B build-msvc -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=D:/Qt/6.8.2/msvc2022_64"
    cmake --build build-msvc --config Release --parallel
    ctest --test-dir build-msvc -C Release --output-on-failure
    ./build-msvc/bin/Release/CanDesk.exe

Before CTest and executable launch with the manual commands, place the matching Qt kit bin folder in the current process PATH. The build-windows.ps1 script accepts -QtPrefix and temporarily configures PATH and the Qt plugin folder. For optional ZLG RX use the explicit -EnableZlgRx -ZlgSdkRoot arguments described in the SDK guide. The public hosted Windows/MSVC CI has passed for prior preview releases; physical CAN/UART hardware operation is not established by that CI. Private-repository CI is deliberately disabled to avoid unintended billed minutes.

**Using the EXE-only Windows artifact without building from source?** Follow [Windows download and local launch](WINDOWS-LAUNCH.md). The tested artifact is staged with its local Qt launcher, build hash and notices, but without Qt/VC++ runtime DLLs or any proprietary SDK. Select the matching Qt 6.8.3 MSVC x64 kit and official Microsoft x64 runtime separately.

### Headless verification

    QT_QPA_PLATFORM=offscreen ./build/bin/CanDesk --smoke
    QT_QPA_PLATFORM=offscreen ./build/bin/CanDesk --screenshot-dir ./screenshots

The smoke mode exercises native widgets and mock tasks, writes temporary synthetic records, and exits. It does not open a real port.

## Data and device safety

CAN TX is synthetic by default; optional verified SDK Win64 ActiveBench single-shot/Console TX is physically consequential and requires a normal-mode connection and a manual send. Physical periodic and sequence sending are disabled. Saving/loading projects never arms TX or opens devices; replay closes physical serial and refuses active CAN. Opening a serial port enables manual TX. The workspace confirms each send. Stop cancels queued data and leaves the port writable. Never assume serial open cannot change RTS/DTR.

No ZLG SDK binaries, vendor headers, real capture, confidential DBC, credentials or hardware commands are included. The original generic contract is historical; the optional native Win64 adapter uses pinned official SDK declarations in drivers/zlg_win.cpp and tested receive/transmit policy. Verify Windows deployment, physical listen-only/ACK, channel parameters, clocks and hardware losses on an isolated bench before real use. See [SDK setup](docs/ZLG_200U_INTEGRATION.md). Supported DBC grammar and blocked constructs are explained in [dbc/README.md](dbc/README.md).

The original project code is under the [MIT License](LICENSE). Qt and other third-party components are separately licensed. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Contributing

Use synthetic captures and databases in tests. Do not commit customer/company DBCs, capture logs, secrets, proprietary SDKs, real vehicle protocol details, binaries or project/session files. Keep device-facing changes explicitly opt-in, with validation and tests.
