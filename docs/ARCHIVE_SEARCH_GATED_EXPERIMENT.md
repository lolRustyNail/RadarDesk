# Gated whole-archive CAN lookup experiment

**NOT ACCEPTED FOR DEFAULT RELEASE.** Independent experiment on exact 0.10.19-preview baseline `d309629796bc426531977a66f062ed48c3e36d7b`. This trial is separate from the prior frozen experiment `b625ad37baa2af37aaa42851fa30d7bfca58f424`. All sixteen actual native GUI runs and functional assertions passed; **three preregistered performance comparisons blocked acceptance**. Neither experiment is part of the .22/.23 release line. No additional threshold tuning or test reruns were used to chase a passing performance result.

## Fixed policy and proof

Before testing, fix these choices: only strictly validated native schema 1/2, **source ≥64 MiB**, may build a separate complete vector of 512-bit in-memory CAN-key fingerprints, one per original validated block. The original `ReplayArchive::Block` layout, byte limits and `readBlock` parser are unchanged. ASC, unsupported schema, small native files and incomplete summary vectors cannot enable the route.

For the actual half-open query range, require **≥65,536 logical rows**, of which **≥32,768 and at least 50% are guaranteed-negative from the complete fingerprint vector**. Coverage is determined by clipping each original block to that exact requested ordinal range. If unwarranted, execute the original exact scan's compile-time non-accelerated instantiation: no per-block fingerprint branch or per-row extra predicate. This keeps common IDs, collisions and near-saturated summaries on the fully decoded path. The route decision uses bounded immutable metadata only; it adds no cancellation callbacks and never stands in for actual validation.

Only previously validated non-UART CAN rows contribute (channel + complete numeric ID + IDE; two bits of their identical key hash). A missing bit rules out the key; collisions only reduce opportunities to omit re-decoding. In an accelerated scan, **every examined block's original bytes are still checked against its original SHA-256**, including all-UART, partial-range, and guaranteed-negative blocks. Positive-fingerprint blocks use the same strict parser and exact predicate including HEX/wildcards. The original head/footer/file proof, post-hit second proof, ordinal/sequence, logical checked rows including UART, per-row cooperative cancellation and block progress remain. No change to the replay scene, raw data, hardware, capture/recovery/export, bookmarks, or Trace display.

The vector is physically separate from the existing Block objects, allocated only on eligible large native opening, and exposed only as part of the immutable validated archive in memory. It stores no per-event or per-ID postings; logically 64 bytes per block, under ~0.9 MB of summary bits at the existing 5M-event/2 GiB cap (actual allocator capacity and RSS may vary).

## Evaluation (preregistered before implementation)

One fresh-process A1/B1/B2/A2 per profile, fixed original synthetic fixture and Qt UI entry point. A = original, B = gated. Four profiles, 16 runs, 21 actual GUI assertions per run. Linux x64 Qt 6.8.2 Release, offscreen native QWidget workbench (1366×768, 10pt, 100%), no hardware. Two independent Trace panes (raw CAN0 and grouped CAN1) and actual Session whole-record lookup dialogue. Same complete validated archive digest for all four runs per profile, exact source history and 10k row/group representatives, exact hit ordinal and checked count, both local selections, scroll, freeze, filters, binding and cursor, real cancel button. This is synthetic software timing, not Windows desktop/hardware timing. Shared but coordinated cloud; one process at a time. Observed one-minute load in the paired process records was 0.73–1.19, not a promise of exclusive physical CPU.

Predetermined performance criteria:

- Low-diversity 262,144/786,432 selective miss/rare-first/rare-next must reduce process CPU in both adjacent pairs ≥25%, absolute ≥100ms (262,144) / ≥250ms (786,432), and reduce wall time in both.
- Small-file open, common full scan, high-diversity fallback, other predetermined control operations and open-before-progress-hide CPU: **any** adjacent pair with process CPU increase ≥10% and absolute ≥50ms (small) / ≥250ms (large) blocks default acceptance.
- Peak process RSS per profile ≤ baseline observed max + 4 MiB. All exact sequence/state/integrity tests and native CI must pass before any separate integration decision. No retry/tuning against observed performance.

The same actual GUI probe reports wall time, 10 ms event-loop heartbeat p95/p99/max, progress show/hide-to-return, total process CPU, and process CPU before/after progress hide (pre-hide includes UI preflight, progress and file worker, not solely the parser). Separate whole process time/RSS and Linux load are preserved. **All measurements:** [192 phase rows](../tests/performance/archive_gated_phases.tsv), [16 process/identity rows](../tests/performance/archive_gated_runs.tsv), [108 actual acceptance comparisons](../tests/performance/archive_gated_acceptance.tsv).

Derived from the deterministic fixture keys and Qt 6.8.2 x64 hash (not an additional timed benchmark), expected guaranteed-negative coverage for the two low-diversity long profiles was 100% gap-miss, 99.2–99.8% rare lookups, only 2.34–2.47% collision miss, 0% common ID. High-diversity coverage: high-ID miss 4.88%, gap miss 31.45%, rare first 26.76%, rare next 26.04%, common ID 0%. Every high-diversity query therefore falls below the fixed route coverage threshold; the actual regression cannot be dismissed as unintentionally activating negative acceleration.

Medians of two A and two B runs, **process CPU seconds** (raw wall times and both pairs linked above). Small opening is not eligible, so do not attribute its observed timing differences to the optimization.

| Profile | Total open A→B | Before-progress-hide CPU A→B | Absent gap ID A→B | Rare first A→B | Rare next A→B | Common ID + impossible HEX A→B |
|---|---:|---:|---:|---:|---:|---:|
| 32,768 / 12.32 MB | 1.715→1.487 | 1.344→1.063 | .436→.385 | .127→.114 | .314→.219 | .425→.405 |
| 262,144 / 99.53 MB | 6.164→5.970 | 5.830→5.622 | 3.216→.883 | 1.062→.228 | 1.948→.455 | 3.713→3.216 |
| 786,432 / 300.29 MB | 18.478→16.429 | 18.110→16.074 | 10.181→2.529 | 2.468→.635 | 5.636→1.252 | 10.722→10.317 |
| 262,144 diverse / 99.63 MB | 7.033→6.497 | 6.434→5.895 | 3.226→3.502 | .834→.978 | 1.724→1.796 | 3.264→3.846 |

### Decision: 105 passed / 3 blocked, no default acceptance

The selective large improvements are real in both adjacent pair comparisons (~75–78% CPU median reduction at 300.29 MB). All small, low-diversity, load and RSS preregistered comparisons passed. Peak RSS maxima changed by -152, +144, +244 and -212 KiB in the four profiles; no material extra archive memory was observed. But high-diversity exact decoded fallback showed:

- High-diversity gap miss, A2→B2: 3218.0→3638.14 ms CPU, **+13.06%, +420 ms**.
- High-diversity common ID / impossible payload A1→B1: 3347.05→3876.63 ms CPU, **+15.82%, +530 ms**.
- The same common full scan A2→B2: 3181.86→3816.22 ms CPU, **+19.94%, +634 ms**.

All three independently violate the fixed threshold. The largest common-full-parse slowdown repeated both adjacent pairs, although these queries selected the original compiled scan route. The measurements alone cannot establish the cause (compiler/code layout, shared-machine variation or otherwise); do not claim universal non-regression or relax the gate. Keep this branch as a reproducible experiment; **do not merge automatically**. No extra local performance rounds were run after the fixed sixteen.

Lookup heartbeat usually remained around 10–11 ms p95; the maximum sampled event-loop gap across all profiles was 661 ms, including unchanged synchronous bounded-tail view application after the loading progress dialog. This is not a fix for synchronous scene commit, and does not claim zero UI stalls.

## Correctness

The strengthened core suite was run against the original and gated core with the same tests, zero failures in both. It includes the prior native/schema1/ASC and exact query equivalence; threshold boundaries (64 MiB, 65,536 and exact half including odd sizes), full-range observed keys, and **a strictly valid >64 MiB / 73,728-event native capture** with byte-limited all-UART negative blocks, three exact/wrong-source/IDE tail CAN events, valid positive/negative/partial forward/backward order and counters, precise per-row cancellation callback count, and same-size/same-mtime corruption in a guaranteed-negative block (forward, reverse and partial all reject before unverified results). This fixture actually meets the fixed strategy thresholds; small fixtures also cover the original route. The gating helper's pure boundary tests plus the actual large native GUI comparisons verify the policy.

Targeted native Linux original application/source tests also passed: replay archive/find/seek/source, ASC golden/read-only import, actual archive-find normal and 125% DPI, ASC GUI normal and 150% DPI, replay-sources GUI. The gated core was recompiled with the same .19 Qt Release settings and re-linked against the unchanged exact .19 UI objects, and normal native CI is independent of timing. No physical test.

## Reproduce the fixed trial

[Fixture generator](../tests/performance/archive_gated_fixture.py) · [Actual GUI probe](../tests/performance/archive_gated_gui_probe.cpp).

In two disposable exact source checkouts copy the probe into `app/archive_find_audit.cpp` in place of that test-only audit source, compile identical Release Qt 6.8.2 configurations with `RADARDESK_ENABLE_ZLG_RX=OFF`, leaving the production application code otherwise unchanged. The probe is not a normal build/install target. Use new local files with the generator, which refuses to overwrite:

```sh
python3 tests/performance/archive_gated_fixture.py /tmp/archive-small.jsonl 32768
python3 tests/performance/archive_gated_fixture.py /tmp/archive-low.jsonl 262144
python3 tests/performance/archive_gated_fixture.py /tmp/archive-large.jsonl 786432
python3 tests/performance/archive_gated_fixture.py /tmp/archive-diverse.jsonl 262144 diverse
```

Run the same actual native menu entry point in A1/B1/B2/A2 order with a fresh process; no concurrent performance runs. Example:

```sh
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1 \
RD_LARGE_ARCHIVE=/tmp/archive-large.jsonl RD_LARGE_COUNT=786432 \
./build/bin/RadarDesk --archive-find-audit --window-size 1366x768 --font-size 10
```

Use the appropriate absolute Qt kit/plugin paths. The probe emits raw `RDARCH` phase rows including two CPU components split at progress hide and a verified archive hash, fails on any incorrect sequence/state/preview assertion, and never runs physical transport. On Linux process CPU includes worker/UI, not exclusive pure parser time. Preserve all measurements, including fallback and setup controls; the fixed gate and acceptance rule must not be retuned from a failed sample.
