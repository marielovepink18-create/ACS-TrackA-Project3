# Project 3: your results vs your hypotheses (plain language)

**Overall:** 6 of your 9 predictions matched or mostly matched. The big surprises: once the filter is bigger than the
cache, all three filters run at almost the same speed (memory is the bottleneck), and the "smart" early exit in Bloom
made it *slower*, not faster.

| | You predicted | What happened | Verdict |
|---|---|---|---|
| **H1** Space | XOR fewest bits, cuckoo most, size doesn't matter | XOR fewest everywhere. Cuckoo most at 5% and 1%, but Bloom most at 0.1% (15.6 vs 13.7 bits). Exactly the same bits/key at 1M, 5M, 10M | 🟡 Mostly right |
| **H2** Fingerprint width | ÷16 per 4 bits; XOR lower FPR; cuckoo more bits | ÷16 confirmed; XOR FPR 7.5x lower. But cuckoo uses *fewer* bits at the same width (8.4 vs 9.8 at 8 bits) | 🟡 2 of 3 |
| **H3** Negative lookups | Bloom faster, XOR flat, cuckoo slower | 10M keys: all flat. 1M keys: Bloom *slower* (61 → 46 Mops/s), cuckoo *faster* (37 → 52) | ❌ Opposite for Bloom and cuckoo |
| **H4** Tail latency | Bloom lowest p99; p99 >> p50 | p99 is 3-8x p50 ✔. At 10M all three p99s ≈ 400 ns (a tie); at 1M XOR lowest, Bloom highest | 🟡 Half right |
| **H5** Cache | Slower past L2/L3, XOR and cuckoo hurt most | All 3-5x slower from 100k to 10M keys. XOR dropped most (84 → 18) but stayed fastest | ✅ Right |
| **H6** Cuckoo load | Inserts slow, kicks rise, fail ≈ 95%, delete flat, FPR rises | All right except delete: it fell from ~66 to ~9 Mops/s as the table filled. First failure at 95.8-96.3% | 🟡 Mostly right |
| **H7** Bloom overfill | FPR rises a lot, no error | No error; FPR 1% → 4.8% at 1.5x the keys | ✅ Right |
| **H8** Threads | 2 threads big gain, 4 smaller, 8 none; 10M worse | 10M: 1.5x at 2 threads, 3x at 4, none at 8. Going 2 → 4 helped *more* than 1 → 2 | 🟡 Mostly right |
| **H9** Pitfalls | Deletes lose members; identity hash breaks Bloom/cuckoo not XOR; overlap → FPR looks lower | 5.6% of members lost ✔; Bloom 100% FPR, cuckoo couldn't build, XOR fine ✔; overlap made FPR look *higher* (0.22% vs 0.10%) ✘ | 🟡 2 of 3 |

## Why the surprises happened (what to say if asked)
- **Why Bloom got slower with more negatives:** when every key is present, the probe loop always does all 6 checks,
  and the CPU learns that pattern. A missing key stops after a random number of checks, which the CPU can't predict;
  a wrong guess (branch misprediction) costs more than the checks it saves.
- **Why cuckoo got faster with more negatives:** a present key is in bucket 1 or bucket 2 at random (hard to guess);
  a missing key always needs both buckets (easy to guess), and the CPU can fetch both at the same time.
- **Why everything is the same speed at 10M:** a 10-13 MB filter doesn't fit in the 4 MB L3, so almost every lookup
  waits ~100 ns for main memory. That wait is much bigger than any difference in the filters' code.
- **Why XOR is fastest even though it reads 3 places:** the 3 reads don't depend on each other, so the CPU sends all
  3 to memory at once. Its throughput is 2.7x higher than "one lookup at a time" would give.
- **Why cuckoo uses fewer bits at the same width:** XOR needs 1.23 slots per key; cuckoo needs 1/0.95 = 1.05. But
  cuckoo compares against 8 slots, so for the same FPR it needs ~3 more bits, and then XOR is smaller.
- **Why delete slowed down:** in an almost empty table, every fingerprint is in its first bucket (found right away).
  In a full table many were moved to their second bucket, so a delete often reads two places.
- **Why 2 → 4 threads helped so much:** the threads weren't pinned, so 2 threads may have shared one core, and a
  second thread on a core keeps it busy while the other waits for memory.
- **Why overlap made FPR look higher:** the "negatives" that are really members get a correct "yes", but they are
  counted as false positives, so the measured FPR goes up (0.219% instead of 0.100%).

## Still for you to fill in
- **REPORT.md section 0:** the hand checks you did (quick steps below), and keep or delete the "I read each section" line.
- **README.md "Environment" line and REPORT.md section 5:** were Chrome / CLion / Claude open while it ran?
- **data/env/notes.md:** plugged in (yes, the capture shows AC power), power mode (HP Recommended), apps open, anything unusual.

## Quick hand checks (pick 3, about 2 minutes each, in PowerShell in the project folder)
1. **Run one point by hand.** `.\build\amf_bench.exe --mode space --filter xor --n 1000000 --w 8`
   It prints one CSV line. Look at the `fpr` column: it should be close to 0.0039 (that's 2^-8). `bits_per_key` should
   be about 9.84. Compare with the xor / 1,000,000 / w=8 row in `data/processed/tables.md`.
2. **Check bits per key with a calculator.** XOR at 1%: w = 7 bits, 7 x 1.23 = 8.61 (table says 8.61). Cuckoo at 1%:
   w = 10 bits, 10 / 0.95 = 10.53 (table says 10.53).
3. **Throughput vs latency.** In `tables.md`, XOR, 10M keys, 1%, 50% negatives: 18.2 million lookups/s. One at a time
   at the mean latency would be 1000 / mean latency. The `overlap` column (2.7x) says throughput is 2.7 times that.
   Write one sentence on why (the CPU overlaps independent memory reads).
4. **Watch Task Manager.** Open Task Manager > Performance > CPU, right-click the graph > "Logical processors". Run
   `.\build\amf_bench.exe --mode threads --filter bloom --n 10000000 --threads 1,2,4 --queries 4e7`
   and watch: 1, then 2, then all 4 logical CPUs should go busy. Write down what you saw.
5. **Run the tests yourself.** `.\build\amf_tests.exe`: read 3 lines and say in your own words what each one checks.
