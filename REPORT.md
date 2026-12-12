# Approximate Membership Filters: Report

**Course:** ECSE 4320/6320 Advanced Computer Systems, Track A Project 3  **Author:** `Marie Morales`  **Date:** 12/12/2026

## 0. AI-use note

**Tools:** Claude (Anthropic), in a chat/coding session.

**What it generated:** the three filter implementations (blocked Bloom, XOR, cuckoo), the benchmark driver and
correctness tests, the experiment runner, the result parser, the plotting script, the PowerShell build and
environment scripts, the repository layout, and a first draft of this report based on my results.

**What I did myself:**
- I wrote my own predictions (H1-H9) in `HYPOTHESES.md` and committed them before running any experiment.
- I built the programs with CLion's MinGW (GCC 15.2) on my laptop, ran the correctness tests (37 checks, all PASS),
  captured the environment, and ran the whole `quick` profile (133 runs, about 13.5 minutes).
- The build script had to fall back from a fully static build to the `static-libstdc++` variant, because full static
  linking fails with CLion 2026's MinGW (found on my Project 2 and fixed before this run).
- I did three checks by hand:
  1. **One point run by hand:** `.\build\amf_bench.exe --mode space --filter xor --n 1000000 --w 8` gave 19,626 false
     positives out of 5,000,000 negatives (FPR 0.0039252, theory 2^-8 = 0.00390625), 9.8402 bits per key and 0 false
     negatives. This matches the XOR / 1,000,000 / w = 8 row in `data/processed/tables.md` (9.84 bits/key, FPR 3.91e-03).
  2. **Bits per key with a calculator:** XOR at 1% uses w = 7 bits, 7 x 1.23 = 8.61 (table: 8.61); cuckoo at 1% uses
     w = 10 bits at load 0.95, 10 / 0.95 = 10.53 (table: 10.53).
  3. **Thread scaling watched live:** I ran the `threads` mode with 1, 2 and 4 threads on 10M keys and watched the CPU
     graphs per logical processor: 1, then 2, then all 4 logical CPUs became busy, as expected.

**Bugs found during development** (details in `docs/DEV_NOTES.md`): the correctness tests caught a cuckoo-filter
indexing bug (inserts failing at 35% load), two Bloom bit-position bugs (FPR 2.2x and then 1.3x the model), and a
dead-code-elimination artifact that reported an impossible throughput. All were fixed before my measurements.

## 1. Methodology

| Item | Value |
|---|---|
| Machine | HP Laptop 17z-cp000, AMD Athlon Gold 3150U (Zen, 2 cores / 4 threads, 2.4 GHz base), L2 512 KiB per core, L3 4 MiB shared, about 10 GB DDR4 at 2400 MT/s |
| OS / power | Windows 11 Home build 22631; HP Recommended power plan; on AC power (battery 100%); Chrome and CLion open during the run |
| Compiler / flags | GCC 15.2.0 (CLion 2026.2.3 MinGW); `-O2 -std=c++17 -march=native -Wa,-muse-unaligned-vector-move -pthread -static-libgcc -static-libstdc++` |
| SMT / pinning | SMT on (4 logical CPUs); threads not pinned (Windows scheduler chooses) |
| Frequency | not fixed (Windows gives no user control of the governor); TSC measured at 2.395 GHz |
| Keys | random 64-bit, seeded (seed = repetition); negatives from a separate stream, each checked not to be a member |
| Sizes | 1M / 5M / 10M keys (space), 100k / 1M / 10M (lookup), 5M negatives, 5M queries per lookup point, 10M for threads |
| Filters | blocked Bloom (512-bit blocks, smallest (blocks, k) whose exact model FPR meets the target); XOR (w = ceil(log2 1/FPR), 1.23 slots per key); cuckoo (4-slot buckets, load 0.95, w = ceil(log2(8 x 0.95 / FPR)), 500 kicks max, 1-entry victim stash) |
| Timing | throughput: `steady_clock` over the whole query stream after a warm-up pass; latency: `rdtsc`/`rdtscp` + `lfence` around each lookup, 30 ns timer overhead subtracted, 1M samples |
| Timer resolution | the TSC on this CPU advances in 10 ns steps, so latencies are multiples of 10 ns (`docs/DEV_NOTES.md` #9) |
| Repetitions | `quick` profile: 2 per point, point order shuffled in each repetition; mean ± standard deviation |

All three filters receive exactly the same keys and negatives in a repetition. Bits per key = bytes actually allocated
x 8 / keys stored. Reproduce: see `README.md`; every command and its duration is in `data/raw/commands.log`.

## 2. Hypotheses and outcome

Predictions are in `HYPOTHESES.md`, committed on 2026-12-12 at 01:54 UTC, before the first benchmark run (01:55 UTC).
A plain-language version of this table is in `docs/RESULTS_VS_HYPOTHESES.md`.

| H | Prediction (short) | Outcome |
|---|---|---|
| H1 | XOR fewest bits/key, cuckoo most; bits/key independent of set size | Mostly matched. XOR fewest everywhere; cuckoo most at 5% and 1%, but Bloom most at 0.1% (15.6 vs 13.7). Bits/key identical at 1M, 5M and 10M. |
| H2 | FPR ÷16 per +4 bits; XOR lower FPR than cuckoo; cuckoo more bits/key | Mostly matched. ÷15.8 to ÷16.6 per 4 bits; XOR FPR about 7.5x lower. But cuckoo uses *fewer* bits/key at the same w (8.42 vs 9.84 at w = 8). |
| H3 | Bloom faster with more negatives, XOR flat, cuckoo slower | Not matched. At 10M all three are flat (memory-bound). At 1M Bloom got *slower* (61 → 46 Mops/s) and cuckoo got *faster* (37 → 52). XOR flat at 10M. |
| H4 | Bloom lowest p99; p99 well above p50 | Partly. p99 is 3-8x p50, as predicted. At 10M all three p99s are within 20 ns (~400 ns); at 1M XOR has the lowest p99 (75 ns) and Bloom the highest (160 ns). |
| H5 | Throughput falls / p99 rises past L2 and L3; XOR and cuckoo hurt most | Mostly matched. All slow down 3-5x from 100k to 10M keys; XOR has the largest drop (84 → 18 Mops/s) but stays the fastest. |
| H6 | Inserts slow and kicks rise with load; failure ≈ 95%; delete flat; FPR rises | Mostly matched. First failure at 95.8-96.3% load; FPR rises linearly with load. Delete is *not* flat: 51-79 Mops/s at 5% load down to about 9 at 95% (1M table). |
| H7 | Bloom FPR rises a lot past capacity, no error | Matched. No error; FPR 1.0% at design size, 4.8% at 1.5x. |
| H8 | 2 threads big gain, 4 smaller extra gain, 8 no gain; 10M scales worse | Partly. 10M: 1.5-1.6x at 2 threads, 2.7-3.3x at 4, no gain at 8. The extra gain from 2 → 4 threads was larger than from 1 → 2. 10M scaled worse than 1M (1M baseline is noisy). |
| H9 | Deleting non-members removes members; identity hash breaks Bloom/cuckoo, not XOR; overlap makes FPR look *lower* | 2 of 3. 5.63% of members lost; identity hash: Bloom FPR 100%, cuckoo build failed, XOR unaffected. Overlap made the measured FPR *higher* (0.219% vs 0.100%). |

## 3. Results

### 3.1 Correctness and validation
`amf_tests` (`data/raw/tests.txt`) passed all 37 checks on the laptop: bit-packed arrays round-trip for widths 1-16;
no false negatives for any filter, width or target; measured FPR within tolerance of each filter's model (Bloom within
15% of the exact model, XOR and cuckoo within 5 standard errors); XOR builds correctly with 1,000 duplicate keys;
1M randomized cuckoo insert/erase/lookup operations matched a reference set (no missing live key, every erase of a
live key succeeded, count matched); and a cuckoo table filled until failure (96.6% load) still had no false negatives.
During the benchmarks every run also counted false negatives over all stored keys: **0 in every space and dynamic run**.

### 3.2 Space vs accuracy (Fig. 1)

At 10M keys (the 1M and 5M rows have the same bits/key, because each filter's size is proportional to n):

| Target | Bloom bits/key (FPR) | XOR bits/key (FPR) | Cuckoo bits/key (FPR) | Lower bound log2(1/target) |
|---|---|---|---|---|
| 5% | 6.32 (4.99%) | 6.15 (3.13%) | 8.42 (2.95%) | 4.32 |
| 1% | 9.92 (1.00%) | 8.61 (0.78%) | 10.53 (0.74%) | 6.64 |
| 0.1% | 15.55 (0.10%) | 12.30 (0.096%) | 13.68 (0.092%) | 9.97 |

Measured FPRs match the models closely everywhere (within about 3%). Relative to the lower bound for the FPR each
filter actually achieved (`BPE / bound` in `tables.md`), XOR is always 1.23x: it stores one w-bit fingerprint in about
1.23 slots per key, and its FPR is exactly 2^-w. Bloom costs 1.46-1.56x, more than the classic 1.44x, because keys land
unevenly in 512-bit blocks (some blocks get many more keys than average), and the penalty grows as k grows.
Cuckoo costs 1.36-1.66x: it compares a query against up to 8 stored fingerprints, so it needs about log2(8) = 3 more
bits than XOR for the same FPR, and 5% of its slots are empty. That fixed ~3-bit overhead weighs most at loose targets
(5%), and Bloom's growing overhead weighs most at tight targets, which is why the "most bits" filter switches from
cuckoo to Bloom at 0.1%. XOR and cuckoo land below their targets because w is rounded up to a whole bit.

### 3.3 Fingerprint width (Fig. 2)
Each +4 bits divided the FPR by 15.8-16.6 (theory: 16). XOR: 0.39% → 0.024% → 0.0015% at w = 8/12/16; cuckoo at 95%
load: 2.95% → 0.186% → 0.0112%, about 7.5x higher than XOR at the same w (≈ 8 slots x 0.95 load). Cuckoo uses fewer
bits per key at the same w (w / 0.95 = 8.42, 12.63, 16.84) than XOR (1.23 w = 9.84, 14.76, 19.68), so the fair
comparison is at equal FPR (section 3.2), where XOR wins.

### 3.4 Lookup throughput and tail latency vs negative share (Figs. 3, 4)

| Filter (target 1%) | 1M keys: 0% / 50% / 90% neg (Mops/s) | 10M keys: 0% / 50% / 90% neg (Mops/s) | 10M p50 / p99 / p99.9 at 50% (ns) |
|---|---|---|---|
| Blocked Bloom | 61.3 / 46.2 / 45.7 | 16.2 / 14.8 / 15.5 | 110 / 391 / 456 |
| XOR | 74.6 / 63.3 / 87.2 | 19.5 / 18.2 / 19.4 | 130 / 411 / 476 |
| Cuckoo | 37.3 / 43.8 / 51.9 | 13.5 / 13.6 / 13.5 | 120 / 406 / 491 |

At 10M keys (filters of 10-13 MiB, well beyond the 4 MiB L3) the negative share barely matters: every lookup costs at
least one DRAM miss, and the miss dominates. At 1M keys (filters ≈ 1 MiB, in L3) the differences show the code path:
- **Bloom gets slower with negatives**, although a negative can stop at the first 0 bit. With all-positive queries the
  probe loop always runs all k = 6 probes, which the branch predictor learns. A negative exits after a random number of
  probes, which it cannot predict; a misprediction (~15-20 cycles) costs more than the probes saved.
- **Cuckoo gets faster with negatives**, the opposite of my prediction. A positive is found in the first or second
  bucket at random (unpredictable branch); a negative always checks both buckets (predictable), and the two bucket
  addresses are independent, so the CPU fetches them in parallel.
- **XOR** always does the same work (3 reads, XOR, compare) with no data-dependent branch; at 10M it is flat. At 1M
  its numbers vary a lot between repetitions (±22 Mops/s at 0%), so I don't read a trend into them.

Throughput is 1.7-3.2x higher than 1 / mean latency (`overlap` column) at 10M: back-to-back lookups let the CPU overlap
independent cache misses, while the latency measurement serializes them. XOR overlaps best (2.6-3.2x at 10M) because
its 3 reads are independent of each other, which is why it is the fastest at 10M despite touching the most cache lines.
p99 is 3.3-3.6x p50 at 10M and 4-8x at 1M; the tail is lookups that miss further (DRAM plus a TLB miss) or are
interrupted. With 10 ns timer steps, the 10-20 ns differences between filters at 10M are within measurement noise.

### 3.5 Filter size and the cache hierarchy (Fig. 5)
At 50% negatives, throughput went from 45 / 84 / 50 Mops/s (Bloom / XOR / cuckoo) at 100k keys (≈ 0.1 MiB, fits L2)
to 46 / 63 / 44 at 1M (≈ 1.0-1.25 MiB, L3) to 15 / 18 / 14 at 10M (10-13 MiB, DRAM). p99 rose from 30-85 ns to 75-160 ns
to ~400 ns. The big drop is between L3 and DRAM: going from L2 to L3 cost Bloom and cuckoo almost nothing, because a
1 MiB filter still hits in L3 (~10 ns more per access) while a DRAM miss costs ~100 ns. XOR lost the most in absolute
terms (3 accesses per lookup) but still led at every size.

### 3.6 Cuckoo insert/delete vs load factor (Fig. 6)
Insert throughput (1M-slot table, w = 12) fell from 61 Mops/s in the first 5% to 29 at 50%, 11 at 85-90%, 4.2 at
90-95% and 1.4 in the last window; at 10M slots it has the same shape, from 12 down to 0.3 Mops/s. Kicks per insert
were 0.000 up to 20% load, 0.023 at 50%, 0.73 at 80%, 3.1 at 90%, 10.9 at 95% and 37 just before failure: they grow
exponentially as free slots disappear. The first failed insert came at **95.8-96.3% load** in every run (Table "Load
at first insert failure"); w did not matter. FPR rose linearly with load (w = 12: 0.011% at 5%, 0.187% at 95%),
because a lookup compares against more occupied slots.

Delete throughput was *not* constant: 66 Mops/s at 5% load down to 8-9 Mops/s at 90-95% (1M slots, w = 12). At low load
nearly every fingerprint sits in its first bucket, so the delete finds it on the first cache line with a predictable
branch; as the table fills, more fingerprints have been placed in or kicked to their alternate bucket, so a delete more
often reads a second cache line and the branch becomes unpredictable. At 10M slots, where every bucket read is a DRAM
miss, the drop is smaller (11.9 → 7.4 Mops/s). This explanation is my reading of the data; I did not count how many
fingerprints sat in their alternate bucket.

### 3.7 Static vs dynamic, and Bloom past capacity (Fig. 7)
A Bloom filter designed for 1% at n keys kept accepting keys without any error: FPR 0.40% at 0.8n, 1.0% at n, 2.1% at
1.2n and 4.8% at 1.5n, the same at 1M and 10M. FPR grows much faster than the key count (1.5x the keys gave 4.8x the
FPR) because a false positive needs all k = 6 of its bits set, so FPR grows roughly like (fraction of bits set)^6. This
is the main failure mode of a Bloom filter: it degrades silently. Cuckoo fails loudly (an insert returns false at
~96%), and XOR cannot insert at all after the build; it has to be rebuilt, and it is the slowest to build
(2.2-3.8 Mkeys/s, vs 5-23 for cuckoo and 10-81 for Bloom).

### 3.8 Thread scaling (Fig. 8)
Read-only lookups on a shared filter, 10M keys, 50% negatives:

| Threads | Bloom | XOR | Cuckoo |
|---|---|---|---|
| 1 | 11.6 Mops/s | 16.0 Mops/s | 10.5 Mops/s |
| 2 | 1.62x | 1.51x | 1.54x |
| 3 | 2.30x | 2.05x | 2.25x |
| 4 | 3.27x | 2.73x | 3.02x |
| 8 | 3.16x | 2.68x | 2.90x |

Since the filter is only read, threads never write a shared cache line, so there is no coherence traffic and no lock.
The limits are hardware: (1) the threads were not pinned, so with 2 threads Windows may put both on one core (SMT
siblings), which would explain 1.5-1.6x instead of ~2x (I did not check where they ran); (2) lookups at 10M are
memory-latency-bound, and a second hardware thread on the same core hides some of that latency, so going from 2 to 4
threads still added 1.8-2x; (3) with 8 threads there are still only 4 logical CPUs, so throughput stays flat or drops
slightly (context switches). XOR scales least because it already overlaps the most misses within one thread
(section 3.4), leaving less for extra threads to add. The 1M results (up to 4.4x on 4 logical CPUs) are not reliable:
each run lasts only ~0.05-0.3 s and the two 1-thread repetitions differ by up to 40% (`docs/DEV_NOTES.md` #10).

### 3.9 Pitfalls and the negative/failure case (Fig. 9, docs/DEV_NOTES.md)
- **Deleting non-members from a cuckoo filter:** of 10M negatives, 294,545 tested positive against a 5M-key, w = 8
  filter. "Deleting" them removed 285,906 fingerprints, and afterwards **281,661 real members (5.63%) were no longer
  found**: false negatives, which a filter must never produce. A cuckoo filter can only delete keys known to be members.
- **Identity hash on sequential keys 0..5M:** Bloom FPR 100% (every key has high 32 bits = 0, so every key went to
  block 0, which filled completely); cuckoo could not even be built (all keys competed for the same buckets); XOR
  was unaffected (0.78%, same as with a strong hash) because it re-mixes the hash with its own seed. With random keys
  the identity hash was harmless, so this bug is invisible if you only test with random keys.
- **Overlapping negative set:** keys and "negatives" both drawn from a 32-bit range without checking; 0.119% of the
  negatives were real keys. The measured FPR was **0.219%, more than double the true 0.100%** (and the 0.098% theory),
  because the filter correctly answers yes for those keys, and they get counted as false positives. My prediction
  (that it would look lower) had the direction wrong.
- **Timer resolution:** timing each lookup with `steady_clock` gave 100 ns steps (p50 200 ns, 9% of readings 0 ns),
  vs 120 ns p50 with the TSC. Even the TSC ticks in 10 ns steps on this CPU.
- **Development bugs:** listed in section 0; the most instructive is the cuckoo indexing bug, which silently capped
  the table at 35% load because the bucket index and the fingerprint came from the same hash bits.

## 4. Discussion: when to use which filter
- **Static set, smallest memory, fastest lookups:** XOR (1.23x the lower bound; fastest at every size here), if
  you can rebuild it when the set changes (it builds 2-35x slower than the others).
- **Needs deletes:** cuckoo. Keep the load below ~90% if inserts must stay fast (kicks explode above that), and never
  delete a key that might not be a member.
- **Unknown final size, simplest, fastest inserts:** blocked Bloom, but size it for the real n: it never reports
  that it is overfull, it just gets worse (4.8% instead of 1% at 1.5x).
- On this laptop, once the filter is bigger than the L3, all three are limited by DRAM latency and their lookup
  speeds are within 1.5x of each other; the choice is then about space, deletes and build time.

## 5. Limitations
- 2 repetitions per point (`quick` profile); several 1M-key lookup and thread results have large spreads.
- Laptop without fixed frequency; Chrome and CLion were open during the run, so background activity adds some noise
  (likely part of the large run-to-run spread in the short 1M-key lookup and thread runs).
- No hardware performance counters on Windows, so the cache explanations are inferred from the size sweep and
  from cache-line counts, not measured.
- Latency resolution is 10 ns (TSC step on this CPU); 30 ns timer overhead subtracted.
- Threads were not pinned; inserts and deletes were single-threaded (no concurrent dynamic filter).
- Only two advanced filters (no quotient filter).
