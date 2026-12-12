# Approximate Membership Filters: Report

**Course:** ECSE 4320/6320 Advanced Computer Systems, Track A Project 3  **Author:** `Marie Morales`  **Date:** `<<date>>`

> Template: replace every `<<...>>` with your own numbers from `data/processed/tables.md` and the plots, and
> rewrite the explanations in your own words once you've checked them against your data.

## 0. AI-use note

**Tools:** Claude (Anthropic), in a chat/coding session.

**What it generated:** the three filter implementations (blocked Bloom, XOR, cuckoo), the benchmark driver and
correctness tests, the experiment runner, the result parser, the plotting script, the PowerShell build and
environment scripts, the repository layout and the skeleton of this report.

**What I did myself:** `<<e.g. built and ran the tests and every experiment on my laptop; wrote HYPOTHESES.md
before running; validated by hand: ...; fixed/changed: ...; checked each results section against my tables>>`

**Bugs found during development** (details in `docs/DEV_NOTES.md`): the correctness tests caught a cuckoo-filter
indexing bug (failures at 35% load), two Bloom bit-position bugs (FPR 2.2x and then 1.3x the model), and a
dead-code-elimination artifact that reported impossible throughput. All were fixed before the measurements below.

## 1. Methodology

| Item | Value |
|---|---|
| Machine | `<<model, CPU (cores/threads, max clock), L1/L2/L3, RAM>>` |
| OS / power | `<<Windows version; power mode; plugged in>>` |
| Compiler / flags | `<<g++ version (CLion MinGW)>>`; `-O2 -std=c++17 -march=native -Wa,-muse-unaligned-vector-move -pthread` + `<<link variant from data\env\compiler.txt>>` |
| SMT / pinning | SMT on (2 cores / 4 threads); threads not pinned unless `--pin` (`<<say which>>`) |
| Frequency | not fixed (Windows has no user governor control); laptop plugged in, `<<power mode>>` |
| Keys | random 64-bit, seeded; negatives from a separate stream, checked not to be members |
| Sizes | 1M / 5M / 10M keys (space), 100k / 1M / 10M (lookup), 5M negatives, 5M queries per point |
| Filters | blocked Bloom (512-bit blocks, k from exact model); XOR (w = ceil(log2 1/FPR), 1.23 slots/key); cuckoo (4-slot buckets, load 0.95, w = ceil(log2(8·0.95/FPR)), 500 max kicks) |
| Timing | throughput: steady_clock over the whole stream; latency: rdtsc/rdtscp + lfence per lookup, overhead `<<x>>` ns subtracted |
| Repetitions | `quick` profile: 2 per point, shuffled order; mean ± std |

## 2. Hypotheses and outcome

Predictions are in `HYPOTHESES.md`, committed at `<<commit time>>`, before the first benchmark run.

| H | Prediction (short) | Outcome |
|---|---|---|
| H1 | `<<>>` | `<<Matched / Not matched: numbers>>` |
| H2 | | |
| H3 | | |
| H4 | | |
| H5 | | |
| H6 | | |
| H7 | | |
| H8 | | |
| H9 | | |

## 3. Results

### 3.1 Correctness and validation
`<<amf_tests output summary: no false negatives for any filter or width; FPR within tolerance of each model;
1M randomized cuckoo insert/erase/lookup ops matched the reference. Plus the checks you did by hand.>>`

### 3.2 Space vs accuracy (Fig. 1, Table "Space vs accuracy")
`<<bits/key and FPR at each target for each filter at 10M keys; which is closest to log2(1/FPR); BPE / bound column.
Why: XOR stores ~1.23 w-bit fingerprints per key; cuckoo w bits per slot / load and needs ~3 extra bits because a
lookup compares against 8 slots; blocked Bloom pays for uneven block loads.>>`

### 3.3 Fingerprint width (Fig. 2)
`<<FPR drops ~16x per +4 bits; cuckoo FPR is ~8x(load) higher than XOR at the same w, XOR uses 1.23w vs w/0.95 bits.>>`

### 3.4 Lookup throughput and tail latency vs negative share (Figs. 3, 4)
`<<numbers at 0/50/90%; explain with cache lines touched (Bloom 1, cuckoo 1-2, XOR 3) and early exit / branch
prediction. Tail: p99/p50 ratio and what causes the tail (cache/TLB misses, interrupts).>>`

### 3.5 Filter size and the cache hierarchy (Fig. 5)
`<<throughput and p99 at 100k (fits L2), 1M (fits L3), 10M (DRAM). Which filter is hurt most and why.>>`

### 3.6 Cuckoo insert/delete vs load factor (Fig. 6, Table "Cuckoo")
`<<insert Mops/s and kicks per insert vs load; load at first failure (Table); delete throughput vs load; FPR vs load.>>`

### 3.7 Static vs dynamic, and Bloom past capacity (Fig. 7)
`<<Bloom keeps accepting inserts while FPR rises from 1% to <<x>>% at 1.5x; cuckoo refuses (fails loudly) near 96%;
XOR cannot insert at all after build but is smallest and has flat lookup cost.>>`

### 3.8 Thread scaling (Fig. 8)
`<<speedup at 2/3/4/8 threads for 1M and 10M; SMT effect between 2 and 4; no gain at 8 (only 4 hardware threads);
read-only so no coherence traffic on the filter; memory-bound case scales differently from cache-resident case.>>`

### 3.9 Pitfalls and the negative/failure case (Fig. 9, docs/DEV_NOTES.md)
`<<(a) deleting non-members from cuckoo lost <<x>> real keys (<<y>>%): false negatives;
(b) identity hash on sequential keys: Bloom FPR 100%, cuckoo build failed, XOR unaffected (it re-mixes with a seed);
(c) overlapping negative set: measured FPR <<x>>% vs true <<y>>%;
(d) steady_clock resolution <<x>> ns vs rdtsc; (e) the development bugs.>>`

## 4. Discussion: when to use which filter
`<<static set + smallest memory -> XOR; needs deletes -> cuckoo (keep load <~90% for fast inserts, never delete
non-members); simplest, fastest inserts, unknown final size -> blocked Bloom (but size it for the real n).>>`

## 5. Limitations
`<<2 repetitions; laptop without fixed frequency; no hardware counters on Windows (cache explanations are inferred
from size sweeps); single-threaded inserts only; no quotient filter.>>`
