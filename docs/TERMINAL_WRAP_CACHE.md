# Terminal wrapping and smooth following

RadarDesk keeps complete raw event capture, display accounting, the bounded per-Terminal row history, exact source/fragment anchors, variable-height native wrapping, real selection and explicit follow/pause. The cache in this release is solely a presentation optimization for the extra conservative bold text layout the delegate previously recalculated every time Qt requested a row's height.

The native Qt base size hint is calculated fresh on every call, including row-specific SizeHintRole. If enabled highlighting can use bold, the additional height remains the same QTextLayout with unchanged word-boundary-or-anywhere wrapping. Cache entries contain the exact complete displayed text and integer extra height; context includes the full effective bold font with its paint-device DPI, actual final usable width, horizontal alignment, layout direction, relevant native style/font/locale/screen/DPI context and application font. A context change, successful rule change, font database or primary screen change invalidates reusable heights. The bounded 1 MiB per-delegate cost includes text storage/capacity and overhead; no item pointers, raw bytes, layout objects or painting results are cached. The existing keyword match cache is separate and unchanged.

## Independent reproducible proof

A private synthetic native experiment used matched low-overhead batch instrumentation in both compared binaries, with no production instrumentation deployed. In an initial strict 55-second run, the three visible Terminal panels spent about 37.6 seconds in synchronous follow calls and requested ~2.52 million delegate size hints; Trace model append was less than 3% of synchronous event delivery in a separate prior profile. This did not justify changing Trace grouping or disabling following. No hidden Terminal workload or hardware was measured.

Four strict serial synthetic ABBA runs (same actual Qt 6.8.2 Release environment, 1720×1000 logical window, DPR1, 9 pt Noto Sans CJK SC, normal following, same visible docks) compared the unchanged algorithm and the exact cache implementation:

| Run | Accepted = displayed = recorded = strict replay | Ingress / display / record loss | GUI timer P50 / P95 / P99 | Terminal follow inclusive wall / sizeHint requests |
| --- | ---: | --- | --- | --- |
| Baseline A1 | 131,358 | 0 / 0 / 0 | 63 / 114 / 134 ms | 37.129 s / 2,364,493 |
| Cache B1 | 131,232 | 0 / 0 / 0 | 40 / 98 / 121 ms | 33.918 s / 3,099,214 |
| Cache B2 | 131,667 | 0 / 0 / 0 | 37 / 95 / 117 ms | 33.810 s / 3,104,380 |
| Baseline A2 | 132,580 | 0 / 0 / 0 | 62 / 109 / 119 ms | 37.938 s / 2,563,725 |

At comparable event rates, the mean of per-run median GUI timer spacing decreased from 62.5 to 38.5 ms (~38%); the corresponding mean P95 decreased from 111.5 to 96.5 ms (~13%). Combined inclusive follow wall time per synchronous size-hint request decreased from ~15.2 to ~10.9 µs (~28%). There were more GUI batches and size-hint requests in the cache runs, not fewer original events. The mean peak memory increase in this particular experiment was about 1 MiB. Each run retained all three 2,000-line Terminal view limits, 25,000 original history events and 9,000 Scope samples; strict replay and midpoint seek succeeded with TX locked.

These measurements are from the synthetic private instrumented experiment, not a claim about the final production binary's frame-to-screen latency, hardware throughput or real-time scheduling. The GUI 20 ms precise timer reports gaps between event-loop callbacks. Nested batch spans are inclusive wall time and not exclusive CPU. Independent original tests and new native cached/uncached equivalence checks passed in the same Linux Qt kit, including true 125% scale, different paint-device DPI with equal public font attributes, Unicode/bidi/combining characters, line wrapping, font/style changes, narrow/resized windows, explicit base size hints, successful and rejected rules, 2,000-row rollover with unchanged selection/follow, and all raw bytes from an actual 6,015-event three-Terminal synthetic capture plus strict replay. Final uninstrumented product local and Hosted verification are separately listed in [TESTING.md](../TESTING.md).


## Final released-source native product evidence

The exact uninstrumented product candidate (source and binary hashes in [TESTING.md](../TESTING.md)) passed all 87 serial local CTest targets after a fresh full Release build. Two direct native terminal audits each passed 22/22, including original 2,505-line offline raw capture, rolling view size and rule/project correctness. The screenshots below come directly from the actual product, replay-only with independently highlighted CLI, Log and UART; the dark fractional-DPI rendering keeps the original multiline text heights.

![Actual RadarDesk 0.10.5 normal light three-Terminal replay](images/terminal-wrap-v0105-light.png)

![Actual RadarDesk 0.10.5 dark 125% three-Terminal replay, 11 pt](images/terminal-wrap-v0105-dark125.png)

A separate strict mixed normal-follow run of the final uninstrumented binary captured for 119.720 seconds (120 seconds requested), with 287,309 accepted = observed = recorded = complete strict replay events and 0/0/0 ingress/display/record loss. Strict midpoint seek succeeded with TX locked. GUI timer P50/P95/P99 were 20/98/144 ms (interval spacing, not reaction or transfer latency). This mixed-mode result is a standalone product verification, not an additional paired baseline comparison. No real hardware was used, and Hosted Windows/Linux checks remain required before promotion.
