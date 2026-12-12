# Approximate Membership Filters (ECSE 4320/6320, Track A Project 3)

C++17 implementations and measurements of three approximate membership filters:

- **Blocked Bloom filter** (baseline): one 64-byte block (one cache line) per key, k bits set inside it,
  sized for a target FPR with an exact model.
- **XOR filter** (static): built once over a fixed key set; w-bit fingerprints, bit-packed, ~1.23 slots per key.
- **Cuckoo filter** (dynamic): insert / lookup / delete; 4 slots per bucket, w-bit fingerprints, bit-packed,
  up to 500 evictions per insert, one-entry victim stash so a failed insert never loses a key.

Experiments: space vs accuracy (bits per key vs measured FPR on an independent negative set), fingerprint width
8/12/16, lookup throughput and p50/p95/p99/p99.9 latency vs negative-lookup share (0/50/90%), filter size vs cache,
cuckoo insert/delete throughput, evictions and failure vs load factor, Bloom past its design capacity, read-only
thread scaling, and pitfall experiments (deleting non-members, weak hash, overlapping negative set, timer resolution).

Everything is scripted: `run_experiments.py` calls the benchmark binary for every point and stores raw CSV in
`data/raw/`; `parse_results.py` and `analyze_plots.py` produce `data/processed/` and `plots/`.
Nothing big is written to disk (all keys are generated in memory; the whole `data/` folder is a few hundred KB).

## What I actually ran (my results)

- **Machine:** HP Laptop 17z-cp000, AMD Athlon Gold 3150U (2 cores / 4 threads, 2.4 GHz base), L2 512 KiB per core,
  L3 4 MiB, about 10 GB RAM (DDR4 running at 2400 MT/s), Windows 11 Home build 22631. Details in `data/env/environment.txt`.
- **Compiler:** GCC 15.2.0 (the MinGW bundled with CLion 2026.2.3). `scripts\build.ps1` fell back to the
  `static-libstdc++` link variant (full `-static` does not link with this MinGW). Exact flags in `data/env/compiler.txt`.
- **Profile:** `quick`: 2 repetitions per point, 133 benchmark runs, all exited normally. The whole run took about
  13.5 minutes (2026-12-11, 20:55 to 21:09 local time).
- **Commands (PowerShell, in the repo folder):**
  ```powershell
  powershell -ExecutionPolicy Bypass -File scripts\build.ps1
  .\build\amf_tests.exe
  powershell -ExecutionPolicy Bypass -File scripts\capture_env.ps1
  python scripts\run_experiments.py --profile quick
  python -X utf8 scripts\parse_results.py
  python -X utf8 scripts\analyze_plots.py
  ```
- **Hypotheses:** written by me in `HYPOTHESES.md` and committed (2026-12-12 01:54 UTC) before the run started
  (01:55 UTC).
- **Environment:** laptop on AC power (battery at 100%), HP Recommended power plan, threads not pinned.
  `<<say which apps were open during the run: Chrome, CLion and Claude were open when the environment was captured>>`

## One-time setup (Windows)

1. **Python 3.10+** with `pip install -r requirements.txt` (pandas, numpy, matplotlib). Same as the earlier projects.
2. **C++ compiler:** the MinGW g++ that comes with CLion. `scripts\build.ps1` finds it automatically
   (it looks in `C:\Program Files\JetBrains\CLion*\bin\mingw\bin`). If it can't, pass the path:
   `powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Gpp "C:\...\bin\mingw\bin\g++.exe"`
3. Build and run the correctness tests. Every line must say PASS:
   ```powershell
   powershell -ExecutionPolicy Bypass -File scripts\build.ps1
   .\build\amf_tests.exe
   ```
4. Plug in the laptop, choose the best-performance power mode if you can, close browsers and other heavy apps,
   and don't use the PC while the benchmark runs. Then capture the environment:
   ```powershell
   powershell -ExecutionPolicy Bypass -File scripts\capture_env.ps1
   ```
   and note anything relevant in `data/env/notes.md` (power mode, plugged in, apps closed).

Disk and memory: the build is about 4 MB. The largest single run uses well under 1 GB of RAM. Results are small CSVs.

## Running

```powershell
python scripts\run_experiments.py --profile quick --dry-run     # prints every command, runs nothing
python scripts\run_experiments.py --profile quick               # everything (correctness tests run first)
python -X utf8 scripts\parse_results.py
python -X utf8 scripts\analyze_plots.py
```

- The run **resumes**: if it is interrupted, start the same command again and finished points are skipped
  (`data/raw/done.txt`). To start over, delete the `data\raw` folder.
- Run only some stages: `--stages space,fpw` (stages: `tests,space,fpw,lookup,dynamic,threads,pitfalls`).
- `--profile smoke` is a 30-second check that everything works (delete `data\raw` afterwards).
- `--profile standard` (3 repetitions, more sizes) exists but takes about twice as long.
- `--pin` pins benchmark threads to logical CPUs 0..T-1 in the `threads` stage.
- Every command that was run is logged in `data/raw/commands.log` with its duration.

The benchmark binary can also be run by hand, for example
`.\build\amf_bench.exe --mode lookup --filter xor --n 1000000 --fpr 0.01` (prints CSV to the screen).
Run it with no arguments for all options.

## Repository layout

| Path | Content |
|---|---|
| `src/blocked_bloom.h`, `xor_filter.h`, `cuckoo_filter.h` | the three filters |
| `src/common.h`, `workload.h` | hashing, bit-packed arrays, timers, key/negative/query generation |
| `src/bench.cpp` | benchmark driver (`amf_bench`), modes `space`, `lookup`, `dynamic`, `threads`, `pitfalls` |
| `src/tests.cpp` | correctness tests (`amf_tests`): no false negatives, FPR vs model, randomized insert/delete vs a reference |
| `scripts/build.ps1` | builds both programs with CLion's MinGW and records the compiler version |
| `scripts/run_experiments.py` | experiment matrix and runner (resumable) |
| `scripts/parse_results.py` | raw CSV -> `data/processed/*_summary.csv` and `tables.md` |
| `scripts/analyze_plots.py` | figures in `plots/` |
| `scripts/capture_env.ps1` | hardware/OS/compiler description |
| `data/raw/`, `data/processed/`, `plots/` | measurements, aggregated data, figures |
| `docs/DEV_NOTES.md` | bugs and measurement artifacts found while building it (for the report's pitfall section) |
| `docs/STUDENT_CHECKLIST.md` | what to check yourself before submitting |
| `HYPOTHESES.md` | my predictions, committed before running |
| `REPORT.md` | the report, including the AI-use note |
| `CMakeLists.txt` | optional, so CLion can open the project |

## Method summary (details in REPORT.md)

- Keys are random 64-bit integers from a seeded generator; the negative set comes from a different stream and every
  negative is checked not to be in the key set (sorted copy + binary search).
- All three filters receive the same keys in each repetition (seed = repetition number).
- Fair sizing: Bloom uses the smallest (blocks, k) whose exact model FPR meets the target; XOR uses
  w = ceil(log2(1/FPR)); cuckoo uses w = ceil(log2(8 x load / FPR)) at load 0.95.
- Bits per key = bytes actually allocated for the filter x 8 / keys stored.
- Throughput: back-to-back lookups over a pre-generated query stream (hashing included), after a warm-up pass.
- Latency: every lookup timed alone with `rdtsc`/`rdtscp` + `lfence`, timer overhead subtracted, converted to ns with
  a TSC frequency measured against the OS clock; up to 1M samples per point.
- Points are run in a shuffled order within each repetition to spread out thermal drift; mean and standard deviation
  over repetitions are reported.
