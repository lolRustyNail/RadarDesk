# Whole-archive CAN lookup: bounded negative fingerprint

**Frozen experimental candidate, not accepted as a default release optimization.** Selective lookup improvements are real, but the measured small-open and common full-parse regressions require an uncontended acceptance decision; do not advertise universal speedup or no regression. Reference source: RadarDesk 0.10.19-preview, exact baseline `d309629796bc426531977a66f062ed48c3e36d7b`. This candidate does not change loading/seek transactions, recovery, export, bookmark navigation, realtime receive/transmit, or Trace display semantics.

## Mechanism and integrity

The existing GUI already validates and searches on a worker. A long native JSONL lookup nevertheless re-decodes every checked block, including blocks known to contain no matching identifier. On the initial 262,144-row/99.5 MB native run this took 3.57–4.47 s for missing IDs. The modal progress loop remained responsive (p95 heartbeat about 11 ms).

During strict native schema 1/2 validation, each block now records a **fixed 512-bit conservative fingerprint** of its observed non-UART keys (CAN channel, full 29-bit numerical ID, IDE). Each key sets two bits derived from the same hash. An identical key necessarily sets the same two bits in that immutable block summary; if either bit is absent, no row in the validated block can satisfy that exact channel/ID/IDE query. Present bits can collide and mean only “possibly present”; the original exact predicate still decides every possible match including HEX, wildcard and bounds. ASC remains on its original path.

For a proven negative block, **all original bytes are still read and SHA-256 checked against the validated block digest**. Only redundant JSON decoding is omitted. The same-size/same-mtime corrupt all-UART block test verifies this even when no CAN match is possible, for forward, reverse and partial ranges. Head/footer/size/mtime checks, original post-hit proof, traversal order, partial ranges, logical checked-row count (including UART), per-row cooperative cancellation, block-level progress, and immutable existing preview/workspace are preserved. The summary is in memory only, not an on-disk index or per-ID postings list; 512 bits per block are logically 64 B, under roughly 0.9 MB at the existing 5,000,000-event/2 GiB caps even allowing byte-limited blocks. Collisions/near-saturation cause fallback to the verified JSON parser, never unverified skipping.

## Evidence and limits

Linux x64, Qt 6.8.2 Release, **actual MainWindow/Trace views and Session command/dialog** via an offscreen native Qt platform; window 1366×768, 10 pt, scale 1. No physical CAN/UART adapter, sending or user recordings. All data are deterministic synthetic CAN/CAN FD/UART (timestamps with equal-time pairs, intentionally sparse sequence numbers, multiple channels, IDE, historic direction, lengths and payloads). The sparse profile includes three rare same-format targets and extended same-ID distractors; the diverse profile has 492 distinct keys in its first 512-row block. The retained visible Trace window is separately checked against the exact last 25,000 hub records and bounded 10,000 CAN rows per view, including the representative sequences in grouped mode.

Four paired profiles, each fresh-process **A1/B1/B2/A2**, 16 successful runs, 21 actual GUI assertions each. A = baseline, B = candidate. Identical full archive SHA-256 for each profile across all four opens. Initial discovery run excluded from paired figures. Stage wall time, Qt 10 ms timer heartbeat p95/p99/max, progress visibility/hide-to-return and (except the first 262,144 pair) process CPU time measured; process CPU covers worker and UI threads. Peak RSS is process-wide including Qt/GUI. Shared cloud CPU varied considerably; these are reproducible observed runs, not guaranteed hardware numbers or absolute performance gates.

[All 192 phase measurements](../tests/performance/archive_search_paired_phases.tsv) · [All 16 process/identity measurements](../tests/performance/archive_search_paired_runs.tsv) · [Generator](../tests/performance/archive_search_fixture.py) · [GUI probe](../tests/performance/archive_search_gui_probe.cpp)

Medians (two A, two B), **seconds**, rounded. Parentheses show process CPU when measured. The gap-missing ID is selective; the high-missing ID often collides, so that case may fall back to scanning almost everything. “Common + impossible HEX” deliberately exercises the positive-fingerprint exact-decoding path.

| Synthetic profile | Strict open, A → B | Absent gap ID, A → B | Rare first, A → B | Rare next, A → B | Common ID + impossible HEX, A → B |
|---|---:|---:|---:|---:|---:|
| 32,768 / 12.32 MB | 1.478→1.782 (1.508→1.866) | .454→.121 (.466→.123) | .126→.042 (.131→.041) | .234→.077 (.237→.079) | .406→.483 (.401→.505) |
| 262,144 / 99.53 MB | 9.031→6.839 | 6.188→.874 | 1.744→.230 | 2.429→.467 | 6.054→7.512 |
| 786,432 / 300.29 MB | 21.560→19.025 (22.451→19.638) | 13.420→2.888 (14.017→3.003) | 3.847→.691 (3.939→.710) | 5.909→1.368 (6.058→1.398) | 10.590→11.768 (10.859→12.272) |
| 262,144 diverse / 99.63 MB | 6.890→6.594 (7.121→6.733) | 3.051→2.564 (3.115→2.616) | .782→.726 (.797→.743) | 1.550→1.480 (1.590→1.525) | 3.086→3.181 (3.181→3.267) |

What is supported:

- Selective gap-miss and rare-ID searches in the low-diversity profiles improved in both adjacent A/B comparisons. On 300.29 MB, the process-CPU medians for these three operations fell ~79%, 82% and 77%. The true exact negative/positive results, checked counts, raw/aggregate representative sequences, filters, selections, scroll, frozen views, channels, replay cursor and archive token were unchanged.
- High-diversity fingerprints saturate and provide limited benefit; some neighboring comparisons are worse. A known colliding absent high ID also falls back. A short hit at the first/last row is already fast and shows no reliable new advantage.
- **Do not equate selective speedup with all-scenario non-regression.** The common-ID impossible-payload path had observed CPU median increases of ~13% (large), ~2.7% (diverse), and ~26% (small); the smaller 99.53 MB pair was noisy in opposite directions. The small-file open CPU median increased ~24% (both B runs slower than neighboring A runs), whereas the larger and diverse profiles did not show that pattern. Those timings include shared-cloud/UI overhead; this evidence cannot establish the cost solely due to the summary or dismiss it. The unchanged code path is still a measured limitation. Re-evaluate the small-open/full-parse regressions on an uncontended machine before integrating if those workloads are important.
- Peak RSS ranges overlapped: about 199–201 MiB for small/sparse profiles and ~207 MiB diverse. Exact KiB in the process TSV; observed differences are within sub-MiB process noise. No material whole-archive memory amplification was observed.
- Lookup-worker timer p95 was typically ~10.4–11.7 ms, but spikes occurred and cancellation was not zero-time. **Opening/seek still has synchronous bounded-tail application** after progress hides. Maximum sampled event-loop gap across the pairs was 1.367 s; this candidate does not claim to fix that. It keeps the established 256-frame prepared-seek batch contract and full 25k-row bounded delivery, and does not bypass GUI transaction/scene integrity.
- Linux offscreen GUI correctness and timing are not a Windows hardware/driver/UI timing guarantee.

## Correctness

The same strengthened core archive-find suite gave zero failures against both the baseline and candidate. It includes strict old/native format behavior, same-channel/ID but wrong IDE, different channel, same-name UART, zero DLC, extended ID max, wildcard, full FD64, half-open direction/order/ordinal/sequence, no-match and cancellation counts. New tests cover partial negative ranges across byte-limited all-UART blocks, exact matching beyond those blocks, 64 absent IDs, cancellation inside an already verified negative block, and same-size/same-mtime corruption of a block that a query is guaranteed not to match. **No bytes may bypass digest verification.**

Targeted native Linux Qt run: **10/10** passed (`replay_archive_tests`, `replay_archive_find_tests`, `replay_seek_tests`, `replay_sources_tests`, `asc_import_tests`, archive-find native widgets at normal and 125% DPI, ASC at normal and 150% DPI, replay sources GUI). The full normal native CI remains a separate functional gate; timing is not asserted in CI because cloud load varies.

## Reproduce

Use two disposable source checkouts (baseline and candidate), Qt 6.8.2 and Release. The probe is deliberately **not** a normal product feature/CTest target. Copy the candidate's `tests/performance/archive_search_gui_probe.cpp` into each disposable checkout at `app/archive_find_audit.cpp` (replace the test-only source temporarily, not the production app or production release). This leaves the normal application's existing `--archive-find-audit` entry pointing at the measurement probe; all actual MainWindow, Trace, EventHub and search widgets are unchanged. Build both with CMake and the same Qt kit, e.g. `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DRADARDESK_ENABLE_ZLG_RX=OFF` and `cmake --build build --config Release --target RadarDesk`.

Create new local synthetic files; the generator refuses to overwrite an existing file:

```sh
python3 tests/performance/archive_search_fixture.py /tmp/archive-small.jsonl 32768
python3 tests/performance/archive_search_fixture.py /tmp/archive-low.jsonl 262144
python3 tests/performance/archive_search_fixture.py /tmp/archive-large.jsonl 786432
python3 tests/performance/archive_search_fixture.py /tmp/archive-diverse.jsonl 262144 diverse
```

For each profile run a fresh process in alternating A/B/B/A order (do not compare concurrent runs):

```sh
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1 \
RD_LARGE_ARCHIVE=/tmp/archive-large.jsonl RD_LARGE_COUNT=786432 \
./build/bin/RadarDesk --archive-find-audit --window-size 1366x768 --font-size 10
```

Use the matching Qt plugin/library path for the kit. Every run emits `RDARCH` TSV phase measurements, complete archive SHA, exact delivery counts and PASS/FAIL assertions. Any failure exits nonzero. On Linux the probe's `process_cpu_ms` uses the process CPU clock across threads; it is not a hardware timer. The first 262,144-row pair was collected with the same probe before adding just that additional CPU field, so those cells are marked NA in the raw TSV. Preserve raw results and interleaved A/B comparisons rather than treating shared-cloud wall medians as guaranteed speedups.
