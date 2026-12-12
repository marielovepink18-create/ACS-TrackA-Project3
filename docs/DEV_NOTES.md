# Development notes: bugs and artifacts found while building this project

These were found by the correctness tests (`src/tests.cpp`) or by sanity-checking numbers, and fixed before any
real measurement. They are the material for the report's "subtle correctness issue / measurement artifact" section.
Keep this file honest: if you find more while running, add them.

## 1. Cuckoo filter: bucket index correlated with the fingerprint (tests caught it)
The first version took the bucket index from a 16-bit *rotation* of the hash, which put the fingerprint bits (the
low bits of the hash) into the top bits that `reduce64` uses to pick the bucket. Keys with the same fingerprint then
landed in the same few buckets, and because the alternate bucket depends only on the fingerprint, they also shared
alternate buckets. Result: inserts started failing at **35% load** instead of ~95%, and the randomized test
reported 57,931 false negatives out of 200,000 keys (inserts that "failed" were never stored).
Fix: index from the high bits of the hash, fingerprint from the low bits (`cuckoo_filter.h`, `index()`).
Lesson: the index and the fingerprint must come from independent hash bits; nothing crashes when they don't.

## 2. Blocked Bloom: double hashing inside a 512-bit block (tests caught it)
Bit positions were first generated as `p_i = a + i*d (mod 512)` (Kirsch-Mitzenmacher double hashing). That is fine
for a big Bloom filter, but inside one 512-bit block there are only 512 x 256 distinct probe patterns, and at k = 9
the measured FPR was **2.2x the model** (0.22% vs 0.10% target).
Fix: 9 fresh hash bits per probe.

## 3. Blocked Bloom: re-mixing the leftover bits (tests caught it)
The fix for #2 used 7 probes per 64-bit hash word and then re-mixed the *remaining* bits of the word for probes 8+.
After 7 shifts of 9 bits only 1 bit was left, so probes 8 and 9 took one of only two positions. FPR was still
**1.3x the model** at k = 9 (0.13%). Fix: derive each new word from the original seed plus a counter.
The test that caught it compares the measured FPR with an exact model (next item), within 15%.

## 4. The textbook Bloom FPR formula is slightly optimistic for small blocks
`(1 - e^{-kn/m})^k` style formulas use the *average* fill of the block. The exact FPR for a block with j keys is
E[(X/512)^k] where X is the random number of set bits; by Jensen's inequality this is larger. `blocked_bloom.h`
computes the exact value with a small dynamic program over the occupancy distribution and mixes it over the Poisson
distribution of keys per block. The difference is only ~2% at 0.1% FPR here, but the exact model is what the sizing uses.

## 5. Dead-code elimination made a benchmark "infinitely fast" (number sanity check caught it)
In the dynamic stage, a helper timed lookups but only stored the hit count when the caller passed a pointer for it.
With `nullptr` the compiler removed the whole loop, and the CSV showed about **2,000,000 million lookups/s**
(physically impossible). Fix: the result always goes into a `volatile` sink. All timed loops now consume their results.

## 6. XOR filter construction fails silently on duplicate keys
Two identical hashes cancel out in the XOR bookkeeping of the peeling step, so the build never finds a free slot and
retries forever (we cap it at 100 seeds). `XorFilter::build` removes duplicates first; a test inserts 1,000 duplicates.

## 7. Cuckoo: deleting a non-member deletes a member
`erase()` removes a matching fingerprint, not a key. Erasing a key that was never inserted but collides with a
member's fingerprint (exactly the false-positive keys) removes the member: a **false negative**, which a filter
must never produce. The `pitfalls` stage measures how many members are lost.

## 8. Timer resolution on Windows
`std::chrono::steady_clock` on Windows is based on QueryPerformanceCounter, which usually ticks at 10 MHz (100 ns),
longer than a cached filter lookup (~20 ns). Per-lookup latency therefore uses `rdtsc`/`rdtscp` with `lfence`, with
the timer's own overhead (median of empty timer pairs) subtracted. The `pitfalls` stage records both.
A second consequence: rdtscp + lfence serialize execution, so the latency pass measures *one lookup at a time*,
while the throughput pass lets the CPU overlap several cache misses. Throughput is therefore higher than
1 / mean latency (`overlap` column in `tables.md`).

## 9. Found in the real run: the TSC on this laptop ticks in 10 ns steps
On the Athlon Gold 3150U every latency value is a multiple of about 10.02 ns (24 ticks of the 2.395 GHz TSC), so
single-lookup latencies are quantized to ~10 ns and the timer overhead (30 ns) is exactly 3 steps. A cached lookup
of 20 ns is only "2 steps": below ~100 ns, latency differences of one step (10 ns) are not meaningful. The
`steady_clock` alternative is worse: 100 ns steps, and 9% of lookups read as 0 ns (pitfalls stage).

## 10. Found in the real run: 1-thread baseline at 1M keys is noisy
In the `threads` stage at 1M keys a whole run takes only ~0.1-0.3 s, and the two 1-thread repetitions differ a lot
(cuckoo 39.9 vs 24.1 Mops/s). Because speedup divides by this baseline, the 1M speedups (up to 4.4x on 4 logical
CPUs, i.e. "better than ideal") are not reliable. The 10M runs are long and consistent (repetitions within ~5%).
