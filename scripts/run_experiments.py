#!/usr/bin/env python3
"""Run the A3 filter experiments and store raw CSV rows in data/raw/.

Each stage calls the C++ benchmark (build/amf_bench[.exe]) once per point and repetition.
The binary appends one or more CSV rows per call to data/raw/<stage>.csv. Finished points are
recorded in data/raw/done.txt, so an interrupted run can simply be started again (resume).

Examples (PowerShell, repo root):
  python scripts\\run_experiments.py --profile quick --dry-run
  python scripts\\run_experiments.py --profile quick
  python scripts\\run_experiments.py --profile quick --stages lookup,threads
"""
import argparse
import json
import os
import platform
import random
import subprocess
import sys
import time
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RAW = ROOT / "data" / "raw"
EXE = ROOT / "build" / ("amf_bench.exe" if os.name == "nt" else "amf_bench")
TESTS = ROOT / "build" / ("amf_tests.exe" if os.name == "nt" else "amf_tests")

FILTERS = ["bloom", "xor", "cuckoo"]

# Sizes are chosen for a laptop with ~8-16 GB RAM. The biggest single process (dynamic Bloom,
# 15M keys) needs well under 1 GB. Nothing large is written to disk: all outputs are small CSVs.
PROFILES = {
    "smoke": dict(reps=1, space_n=[2e5], fpw_n=[2e5], lookup_n=[1e5, 1e6], lookup_fpr_n=1e6,
                  dyn=[("cuckoo", 2e5, 12), ("bloom", 2e5, 0)], thread_n=[1e6], pit_n=2e5,
                  neg=1e6, queries=1e6, lat=2e5),
    "quick": dict(reps=2, space_n=[1e6, 5e6, 1e7], fpw_n=[1e6, 1e7], lookup_n=[1e5, 1e6, 1e7], lookup_fpr_n=1e7,
                  dyn=[("cuckoo", 1e6, 8), ("cuckoo", 1e6, 12), ("cuckoo", 1e6, 16), ("cuckoo", 1e7, 12),
                       ("bloom", 1e6, 0), ("bloom", 1e7, 0)],
                  thread_n=[1e6, 1e7], pit_n=5e6, neg=5e6, queries=5e6, lat=1e6),
    "standard": dict(reps=3, space_n=[1e6, 5e6, 1e7], fpw_n=[1e6, 5e6, 1e7], lookup_n=[1e5, 1e6, 5e6, 1e7],
                     lookup_fpr_n=1e7,
                     dyn=[("cuckoo", 1e6, 8), ("cuckoo", 1e6, 12), ("cuckoo", 1e6, 16), ("cuckoo", 1e7, 8),
                          ("cuckoo", 1e7, 12), ("cuckoo", 1e7, 16), ("bloom", 1e6, 0), ("bloom", 1e7, 0)],
                     thread_n=[1e6, 1e7], pit_n=5e6, neg=1e7, queries=1e7, lat=1e6),
}
STAGES = ["tests", "space", "fpw", "lookup", "dynamic", "threads", "pitfalls"]


def points(stage, p):
    """Yield (point_id, [args...]) for one repetition of a stage."""
    neg, q, lat = str(int(p["neg"])), str(int(p["queries"])), str(int(p["lat"]))
    if stage == "space":
        for n in p["space_n"]:
            for fpr in [0.05, 0.01, 0.001]:
                for f in FILTERS:
                    yield f"space_{f}_n{int(n)}_fpr{fpr}", ["--mode", "space", "--filter", f, "--n", str(int(n)),
                                                             "--fpr", str(fpr), "--neg", neg]
    elif stage == "fpw":
        for n in p["fpw_n"]:
            for w in [8, 12, 16]:
                for f in ["xor", "cuckoo"]:
                    yield f"fpw_{f}_n{int(n)}_w{w}", ["--mode", "space", "--filter", f, "--n", str(int(n)),
                                                       "--w", str(w), "--neg", neg]
    elif stage == "lookup":
        cfgs = [(n, 0.01) for n in p["lookup_n"]] + [(p["lookup_fpr_n"], 0.05), (p["lookup_fpr_n"], 0.001)]
        for n, fpr in cfgs:
            for f in FILTERS:
                yield f"lookup_{f}_n{int(n)}_fpr{fpr}", ["--mode", "lookup", "--filter", f, "--n", str(int(n)),
                                                          "--fpr", str(fpr), "--negshares", "0,0.5,0.9",
                                                          "--queries", q, "--lat-samples", lat, "--neg", neg]
    elif stage == "dynamic":
        for f, n, w in p["dyn"]:
            args = ["--mode", "dynamic", "--filter", f, "--n", str(int(n)), "--fpr", "0.01"]
            if w:
                args += ["--w", str(w)]
            yield f"dynamic_{f}_n{int(n)}_w{w}", args
    elif stage == "threads":
        for n in p["thread_n"]:
            for f in FILTERS:
                yield f"threads_{f}_n{int(n)}", ["--mode", "threads", "--filter", f, "--n", str(int(n)),
                                                 "--fpr", "0.01", "--threads", "1,2,3,4,8", "--negshares", "0.5",
                                                 "--queries", str(int(p["queries"]) * 2), "--neg", neg]
    elif stage == "pitfalls":
        yield "pitfalls", ["--mode", "pitfalls", "--n", str(int(p["pit_n"]))]


def tool_version(cmd):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, timeout=20).stdout.strip().splitlines()[0]
    except Exception as e:  # noqa: BLE001
        return f"(unavailable: {e})"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--profile", choices=PROFILES, default="quick")
    ap.add_argument("--stages", default=",".join(STAGES), help="comma list from: " + ",".join(STAGES))
    ap.add_argument("--exe", default=str(EXE))
    ap.add_argument("--dry-run", action="store_true", help="print the commands, run nothing")
    ap.add_argument("--no-resume", action="store_true", help="re-run points already in done.txt")
    ap.add_argument("--pin", action="store_true", help="pin threads to logical CPUs in the threads stage")
    ap.add_argument("--seed-base", type=int, default=0)
    args = ap.parse_args()

    p = PROFILES[args.profile]
    stages = [s.strip() for s in args.stages.split(",") if s.strip()]
    for s in stages:
        if s not in STAGES:
            sys.exit(f"unknown stage {s}")
    exe = Path(args.exe)
    if not args.dry_run and not exe.exists():
        sys.exit(f"benchmark binary not found: {exe}\nBuild it first:  powershell -ExecutionPolicy Bypass -File scripts\\build.ps1")

    RAW.mkdir(parents=True, exist_ok=True)
    done_file = RAW / "done.txt"
    done = set() if args.no_resume or not done_file.exists() else set(done_file.read_text().split())

    cfg_path = RAW / "run_config.json"
    cfg = json.loads(cfg_path.read_text()) if cfg_path.exists() else {"runs": []}
    if cfg.get("profile") and cfg["profile"] != args.profile and not args.no_resume:
        print(f"WARNING: data/raw already holds results from profile '{cfg['profile']}'. "
              f"Delete data/raw or use --no-resume to avoid mixing profiles.")
    cfg.update(profile=args.profile, profile_params=p, exe=str(exe), python=sys.version.split()[0],
               platform=platform.platform(), machine=platform.machine(), processor=platform.processor())
    cfg["runs"].append(dict(started=datetime.now().isoformat(timespec="seconds"), stages=stages,
                            pin=args.pin, seed_base=args.seed_base))
    if not args.dry_run:
        cfg_path.write_text(json.dumps(cfg, indent=2))

    log = None if args.dry_run else open(RAW / "commands.log", "a", encoding="utf-8")
    total_t0 = time.time()

    for stage in stages:
        if stage == "tests":
            cmd = [str(TESTS)]
            print("== tests:", " ".join(cmd))
            if args.dry_run:
                continue
            r = subprocess.run(cmd, capture_output=True, text=True)
            (RAW / "tests.txt").write_text(r.stdout + r.stderr, encoding="utf-8")
            print(r.stdout.strip().splitlines()[-1] if r.stdout else r.stderr)
            if r.returncode != 0:
                sys.exit("Correctness tests FAILED - see data/raw/tests.txt. Not running benchmarks.")
            continue

        csv = RAW / f"{stage}.csv"
        reps = 1 if stage == "pitfalls" else p["reps"]
        for rep in range(1, reps + 1):
            seed = args.seed_base + rep
            pts = list(points(stage, p))
            random.Random(1000 * rep + len(stage)).shuffle(pts)  # decorrelate order from drift/thermals
            for i, (pid, a) in enumerate(pts, 1):
                key = f"{args.profile}:{pid}:r{rep}"
                if key in done:
                    continue
                cmd = [str(exe)] + a + ["--rep", str(rep), "--seed", str(seed), "--csv", str(csv)]
                if stage == "threads" and args.pin:
                    cmd.append("--pin")
                label = f"[{stage} rep {rep}/{reps} {i}/{len(pts)}] {pid}"
                if args.dry_run:
                    print(label, "\n   ", " ".join(cmd))
                    continue
                t0 = time.time()
                r = subprocess.run(cmd, capture_output=True, text=True)
                dt = time.time() - t0
                log.write(f"{datetime.now().isoformat(timespec='seconds')}\t{dt:.1f}s\trc={r.returncode}\t{' '.join(cmd)}\n")
                log.flush()
                if r.returncode != 0:
                    print(f"{label}  FAILED rc={r.returncode}\n{r.stderr}")
                    continue
                print(f"{label}  {dt:.1f}s")
                with open(done_file, "a") as fh:
                    fh.write(key + "\n")
                done.add(key)

    if not args.dry_run:
        print(f"\nAll requested stages finished in {(time.time() - total_t0) / 60:.1f} min. Raw data: {RAW}")
        print("Next: python -X utf8 scripts\\parse_results.py ; python -X utf8 scripts\\analyze_plots.py")


if __name__ == "__main__":
    main()
