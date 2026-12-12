# Your checklist for today

The assignment says you must validate correctness, control measurements and explain results.
Do these yourself; they are also the "independently tested" part of the AI-use note.

## Timeline
1. ~10 min: `scripts\build.ps1`, `.\build\amf_tests.exe` (all PASS), `capture_env.ps1`, `--dry-run`.
2. Write your predictions in `HYPOTHESES.md` and **git commit it before any measurement**.
3. Optional 30 s check: `--profile smoke`, then delete `data\raw`.
4. `--profile quick` (roughly 30-45 min on a 2-core laptop; resumable). Don't use the laptop meanwhile.
5. `parse_results.py`, `analyze_plots.py`, read `data/processed/tables.md` and the plots.
6. Fill in `REPORT.md` and the "What I actually ran" section of `README.md`.
7. Push to GitHub (code, `data/raw`, `data/processed`, `plots`; `build/` is git-ignored).

## Validate by hand (pick at least 3, mention them in the report)
- Run `.\build\amf_tests.exe` and read what each test checks. Why is "no false negatives" the most important one?
- Run one point by hand and compare with the CSV, e.g.
  `.\build\amf_bench.exe --mode space --filter xor --n 1000000 --w 8` -> FPR should be close to 2^-8 = 0.39%.
- Check XOR bits/key: 1.23 x w (8 bits -> about 9.84). Check cuckoo bits/key: w / 0.95 (8 bits -> about 8.42).
- Check Bloom: for 1% the bits/key should be a bit above the classic 1.44 x log2(100) = 9.6. Why is it higher?
- Throughput vs latency: compare Mops/s with 1000 / mean latency (ns). Why is throughput higher? (`overlap` column)
- Watch Task Manager during the `threads` stage: are all 4 logical CPUs busy at 4 threads?
- Re-run one lookup point after a reboot and report how much it changes.

## Questions you should be able to answer
1. Why can a filter have false positives but never false negatives? Which of our pitfalls breaks that rule?
2. Why does a blocked Bloom filter need more bits per key than a classic Bloom filter for the same FPR?
3. Why is the XOR filter closest to the log2(1/FPR) lower bound, and what does it give up for that?
4. Why does cuckoo insert throughput collapse near 95% load? What is a "kick"?
5. Why must the cuckoo alternate bucket be computable from (bucket, fingerprint) alone?
6. How many cache lines does each filter touch per lookup (positive and negative)? How does that show in your plots?
7. Why does a Bloom filter never refuse an insert, and why is that dangerous (Bloom over-fill plot)?
8. Why does an overlapping negative set make the measured FPR look worse than it is?
9. Why do read-only lookups scale with threads but stop at the number of hardware threads (or earlier)?
