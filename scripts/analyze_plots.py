#!/usr/bin/env python3
"""Make the report figures in plots/ from data/processed/*.csv (run parse_results.py first).

Run:  python -X utf8 scripts\\analyze_plots.py
"""
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
import pandas as pd  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
PROC = ROOT / "data" / "processed"
PLOTS = ROOT / "plots"

# Fixed colour + marker per filter (colour is never the only cue: markers and labels differ too).
STYLE = {
    "bloom": dict(color="#257de0", marker="o", label="Blocked Bloom"),
    "xor": dict(color="#f47230", marker="s", label="XOR"),
    "cuckoo": dict(color="#00b894", marker="^", label="Cuckoo"),
}
WIDTH_STYLE = {8: dict(color="#257de0", marker="o"), 12: dict(color="#f47230", marker="s"),
               16: dict(color="#00b894", marker="^")}
TEXT2 = "#666666"

plt.rcParams.update({
    "figure.dpi": 110, "savefig.dpi": 150, "font.size": 10, "axes.titlesize": 11,
    "axes.spines.top": False, "axes.spines.right": False, "axes.grid": True,
    "grid.color": "#e6e6e6", "grid.linewidth": 0.8, "axes.edgecolor": "#999999",
    "axes.labelcolor": "#191919", "xtick.color": TEXT2, "ytick.color": TEXT2,
    "lines.linewidth": 2, "lines.markersize": 7, "legend.frameon": False,
})


def read(name):
    p = PROC / name
    return pd.read_csv(p) if p.exists() else None


def save(fig, name):
    fig.tight_layout()
    fig.savefig(PLOTS / name)
    plt.close(fig)
    print("  wrote plots/" + name)


def errline(ax, x, y, e, **kw):
    ax.plot(x, y, **kw)
    if e is not None and np.isfinite(e).any():
        ax.fill_between(x, y - np.nan_to_num(e), y + np.nan_to_num(e), color=kw.get("color"), alpha=0.15, lw=0)


def fig_space(sp):
    fig, axes = plt.subplots(1, 2, figsize=(11, 4.2))
    big = sp["n"].max()
    d = sp[sp["n"] == big]
    ax = axes[0]
    eps = np.logspace(-4, np.log10(0.08), 100)
    ax.plot(eps, np.log2(1 / eps), color="#999999", ls="--", lw=1.2, label="lower bound log2(1/FPR)")
    ax.plot(eps, 1.44 * np.log2(1 / eps), color="#999999", ls=":", lw=1.2, label="classic Bloom 1.44 log2(1/FPR)")
    for f, st in STYLE.items():
        s = d[d["filter"] == f].sort_values("fpr_mean")
        ax.errorbar(s["fpr_mean"], s["bits_per_key_mean"], xerr=s["fpr_std"].fillna(0), color=st["color"],
                    marker=st["marker"], label=st["label"], capsize=2)
    ax.set_xscale("log"); ax.invert_xaxis()
    ax.set_xlabel("achieved false-positive rate (independent negatives)"); ax.set_ylabel("bits per key (measured)")
    ax.set_title(f"Space vs accuracy, n = {big:,.0f} keys")
    ax.legend(fontsize=8)
    ax = axes[1]
    for f, st in STYLE.items():
        s = sp[sp["filter"] == f]
        ax.scatter(s["target_fpr"] * {"bloom": 0.93, "xor": 1.0, "cuckoo": 1.07}[f], s["fpr_mean"] / s["target_fpr"],
                   color=st["color"], marker=st["marker"], label=st["label"], s=40, zorder=3)
    ax.axhline(1, color="#999999", lw=1)
    ax.set_xscale("log"); ax.set_xlabel("target FPR (all set sizes)"); ax.set_ylabel("achieved FPR / target")
    ax.set_title("Did each filter hit its target? (<1 = better than target)")
    ax.legend(fontsize=8)
    save(fig, "01_space_vs_accuracy.png")


def fig_fpw(fw):
    fig, axes = plt.subplots(1, 2, figsize=(11, 4.2))
    big = fw["n"].max()
    d = fw[fw["n"] == big]
    for f in ["xor", "cuckoo"]:
        s = d[d["filter"] == f].sort_values("w")
        st = STYLE[f]
        axes[0].plot(s["w"], s["fpr_mean"], color=st["color"], marker=st["marker"], label=st["label"] + " measured")
        axes[0].plot(s["w"], s["model_fpr_mean"], color=st["color"], ls="--", lw=1.2, label=st["label"] + " model")
        axes[1].plot(s["w"], s["bits_per_key_mean"], color=st["color"], marker=st["marker"], label=st["label"])
    axes[0].set_yscale("log"); axes[0].set_xlabel("fingerprint width w (bits)"); axes[0].set_ylabel("FPR")
    axes[0].set_title(f"FPR vs fingerprint width, n = {big:,.0f}")
    axes[0].legend(fontsize=8)
    axes[1].set_xlabel("fingerprint width w (bits)"); axes[1].set_ylabel("bits per key")
    axes[1].set_title("Bits per key vs width (XOR ~1.23w, cuckoo w/0.95)")
    axes[1].legend(fontsize=8)
    for ax in axes:
        ax.set_xticks([8, 12, 16])
    save(fig, "02_fingerprint_width.png")


def fig_lookup(lk):
    d = lk[np.isclose(lk["target_fpr"], 0.01)]
    big = d["n"].max()
    d = d[d["n"] == big]
    fig, axes = plt.subplots(1, 2, figsize=(11, 4.2))
    for f, st in STYLE.items():
        s = d[d["filter"] == f].sort_values("neg_share")
        x = s["neg_share"] * 100
        axes[0].errorbar(x, s["mops_mean"], yerr=s["mops_std"].fillna(0), color=st["color"], marker=st["marker"],
                         label=st["label"], capsize=3)
        axes[1].plot(x, s["lat_p50_ns_mean"], color=st["color"], marker=st["marker"], ls=":", lw=1.2)
        axes[1].plot(x, s["lat_p99_ns_mean"], color=st["color"], marker=st["marker"], label=st["label"] + " p99")
    axes[0].set_xlabel("negative lookups (%)"); axes[0].set_ylabel("lookups (million / s)")
    axes[0].set_title(f"Lookup throughput, n = {big:,.0f}, target FPR 1%")
    axes[0].set_ylim(bottom=0); axes[0].set_xticks([0, 50, 90]); axes[0].legend(fontsize=8)
    axes[1].set_xlabel("negative lookups (%)"); axes[1].set_ylabel("latency per lookup (ns)")
    axes[1].set_title("Lookup latency: p99 (solid), p50 (dotted)")
    axes[1].set_ylim(bottom=0); axes[1].set_xticks([0, 50, 90]); axes[1].legend(fontsize=8)
    save(fig, "03_lookup_vs_negative_share.png")

    # tail percentiles at 50% negatives
    s = d[np.isclose(d["neg_share"], 0.5)]
    fig, ax = plt.subplots(figsize=(7, 4.2))
    pcts = ["lat_p50_ns_mean", "lat_p95_ns_mean", "lat_p99_ns_mean", "lat_p999_ns_mean"]
    names = ["p50", "p95", "p99", "p99.9"]
    for f, st in STYLE.items():
        r = s[s["filter"] == f]
        if len(r):
            ax.plot(names, r[pcts].values[0], color=st["color"], marker=st["marker"], label=st["label"])
    ax.set_yscale("log"); ax.set_ylabel("latency (ns, log scale)")
    ax.set_title(f"Lookup latency percentiles, n = {big:,.0f}, 50% negatives")
    ax.legend(fontsize=8)
    save(fig, "04_tail_latency.png")

    # size sweep (cache effects)
    d = lk[np.isclose(lk["target_fpr"], 0.01) & np.isclose(lk["neg_share"], 0.5)]
    fig, axes = plt.subplots(1, 2, figsize=(11, 4.2))
    for f, st in STYLE.items():
        s = d[d["filter"] == f].sort_values("filter_mib")
        axes[0].errorbar(s["filter_mib"], s["mops_mean"], yerr=s["mops_std"].fillna(0), color=st["color"],
                         marker=st["marker"], label=st["label"], capsize=3)
        axes[1].plot(s["filter_mib"], s["lat_p99_ns_mean"], color=st["color"], marker=st["marker"], label=st["label"])
    for ax in axes:
        ax.set_xscale("log")
        for mib, name in [(0.5, "L2 (per core)"), (4, "L3")]:
            ax.axvline(mib, color="#bbbbbb", lw=1, ls="--")
            ax.text(mib, ax.get_ylim()[1] * 0.97, " " + name, color=TEXT2, fontsize=8, va="top")
        ax.set_xlabel("filter size (MiB, log scale)")
        ax.legend(fontsize=8)
    axes[0].set_ylabel("lookups (million / s)"); axes[0].set_title("Throughput vs filter size (50% negatives)")
    axes[1].set_ylabel("p99 latency (ns)"); axes[1].set_title("p99 latency vs filter size")
    fig.text(0.01, 0.01, "Cache lines: Athlon Gold 3150U values (512 KiB L2/core, 4 MiB L3); edit if your CPU differs.",
             fontsize=7, color=TEXT2)
    save(fig, "05_size_sweep_cache.png")


def fig_dynamic(dy, fail):
    ck = dy[dy["filter"] == "cuckoo"]
    if len(ck):
        fig, axes = plt.subplots(1, 3, figsize=(14, 4.2))
        groups = list(ck.groupby(["n_capacity", "w"]))
        for (n, w), s in groups:
            s = s.sort_values("load_hi")
            st = WIDTH_STYLE.get(int(w), dict(color="#6a4ce2", marker="D"))
            ls = "-" if n == ck["n_capacity"].min() else "--"
            lab = f"w={int(w)}, n={n:,.0f}"
            errline(axes[0], s["load_hi"], s["ins_mops_mean"], s["ins_mops_std"], color=st["color"], marker=st["marker"],
                    ls=ls, label=lab, markersize=4)
            axes[1].plot(s["load_hi"], s["kicks_per_insert_mean"], color=st["color"], marker=st["marker"], ls=ls,
                         label=lab, markersize=4)
            errline(axes[2], s["load_hi"], s["del_mops_mean"], s["del_mops_std"], color=st["color"], marker=st["marker"],
                    ls=ls, label=lab, markersize=4)
        axes[0].set_title("Cuckoo insert throughput vs load"); axes[0].set_ylabel("inserts (million / s)")
        axes[1].set_title("Evictions (kicks) per insert vs load"); axes[1].set_yscale("log")
        axes[1].set_ylabel("kicks per insert (log)")
        axes[2].set_title("Cuckoo delete throughput vs load"); axes[2].set_ylabel("deletes (million / s)")
        for ax in axes:
            ax.set_xlabel("load factor (end of 5% window)"); ax.legend(fontsize=7)
        if fail is not None and len(fail):
            m = fail[fail["filter"] == "cuckoo"]["mean"].mean()
            axes[1].axvline(m, color="#999999", ls=":", lw=1)
            axes[1].text(m, axes[1].get_ylim()[0] * 1.5, f" first failure\n ~{m:.3f}", color=TEXT2, fontsize=8)
        save(fig, "06_cuckoo_insert_delete_vs_load.png")

    fig, axes = plt.subplots(1, 2, figsize=(11, 4.2))
    bl = dy[dy["filter"] == "bloom"]
    for n, s in bl.groupby("n_capacity"):
        s = s.sort_values("load_hi")
        axes[0].plot(s["load_hi"], s["fpr_mean"] * 100, color=STYLE["bloom"]["color"], marker="o", markersize=4,
                     ls="-" if n == bl["n_capacity"].min() else "--", label=f"Blocked Bloom, design n={n:,.0f}")
    axes[0].axvline(1.0, color="#999999", lw=1, ls=":"); axes[0].axhline(1.0, color="#999999", lw=1, ls=":")
    axes[0].set_xlabel("keys inserted / design capacity"); axes[0].set_ylabel("FPR (%)")
    axes[0].set_title("Bloom past capacity: no error, FPR just grows"); axes[0].legend(fontsize=8)
    for (n, w), s in ck.groupby(["n_capacity", "w"]):
        s = s.sort_values("load_hi")
        st = WIDTH_STYLE.get(int(w), dict(color="#6a4ce2", marker="D"))
        axes[1].plot(s["load_hi"], s["lookup_pos_mops_mean"], color=st["color"], marker=st["marker"], markersize=4,
                     ls="-" if n == ck["n_capacity"].min() else "--", label=f"pos, w={int(w)}, n={n:,.0f}")
        axes[1].plot(s["load_hi"], s["lookup_neg_mops_mean"], color=st["color"], marker=st["marker"], markersize=4,
                     ls=":", lw=1.2, label=f"neg, w={int(w)}, n={n:,.0f}")
    axes[1].set_xlabel("load factor"); axes[1].set_ylabel("lookups (million / s)")
    axes[1].set_title("Cuckoo lookups vs load (positive solid/dashed, negative dotted)")
    axes[1].legend(fontsize=6, ncol=2); axes[1].set_ylim(bottom=0)
    save(fig, "07_bloom_overfill_and_cuckoo_lookup_vs_load.png")


def fig_threads(th):
    ns = sorted(th["n"].unique())
    fig, axes = plt.subplots(1, len(ns), figsize=(5.5 * len(ns), 4.2), squeeze=False)
    for ax, n in zip(axes[0], ns):
        d = th[th["n"] == n]
        hw = int(d["hw_threads"].max())
        for f, st in STYLE.items():
            s = d[d["filter"] == f].sort_values("threads")
            ax.plot(s["threads"], s["speedup"], color=st["color"], marker=st["marker"], label=st["label"])
        t = np.arange(1, d["threads"].max() + 1)
        ax.plot(t, t, color="#999999", ls="--", lw=1, label="ideal")
        ax.axvline(hw, color="#bbbbbb", ls=":", lw=1)
        ax.text(hw, 0.3, f" {hw} logical CPUs", color=TEXT2, fontsize=8)
        ax.set_xlabel("threads"); ax.set_ylabel("speedup vs 1 thread")
        ax.set_ylim(0, max(4.5, hw + 0.5, float(d["speedup"].max()) + 0.5))
        ax.set_title(f"Read-only lookup scaling, n = {n:,.0f}")
        ax.legend(fontsize=8)
    save(fig, "08_thread_scaling.png")


def fig_pitfalls(pf):
    fig, axes = plt.subplots(1, 3, figsize=(14, 4.2))
    w = pf[(pf["experiment"] == "weak_hash") & (pf["metric"] == "fpr")]
    variants = ["random_keys_strong_hash", "random_keys_identity_hash", "sequential_keys_strong_hash",
                "sequential_keys_identity_hash"]
    vlabel = ["random keys\nstrong hash", "random keys\nidentity hash", "sequential keys\nstrong hash",
              "sequential keys\nidentity hash"]
    x = np.arange(len(variants))
    for i, (f, st) in enumerate(STYLE.items()):
        vals = [w[(w["variant"] == v) & (w["filter"] == f)]["value"].mean() * 100 for v in variants]
        axes[0].bar(x + (i - 1) * 0.27, vals, width=0.25, color=st["color"], label=st["label"], edgecolor="white", lw=1)
    axes[0].set_xticks(x); axes[0].set_xticklabels(vlabel, fontsize=7)
    axes[0].set_yscale("log"); axes[0].set_ylabel("measured FPR (%), log; 100% = broken")
    axes[0].set_title("Weak hash on sequential keys (target 1%)"); axes[0].legend(fontsize=8)

    o = pf[pf["experiment"] == "overlapping_negatives"]
    vals = [o[o["variant"] == "theory"]["value"].mean(),
            o[(o["variant"] == "checked_negatives_32bit") & (o["metric"] == "measured_fpr")]["value"].mean(),
            o[(o["variant"] == "naive_negatives_32bit") & (o["metric"] == "measured_fpr")]["value"].mean()]
    axes[1].bar(["theory 2^-10", "negatives checked\nnot in set", "naive negatives\n(overlap)"],
                np.array(vals) * 100, color=["#bbbbbb", STYLE["xor"]["color"], "#ec4647"], edgecolor="white")
    for i, v in enumerate(vals):
        axes[1].text(i, v * 100, f"{v * 100:.3f}%", ha="center", va="bottom", fontsize=8, color="#191919")
    axes[1].set_ylabel("FPR (%)"); axes[1].set_title("XOR w=10: overlapping negative set inflates FPR")

    d = pf[pf["experiment"] == "delete_nonmember"].set_index("metric")["value"]
    t = pf[pf["experiment"] == "timer_resolution"]
    axes[2].axis("off")
    txt = ["Cuckoo: deleting keys that were never inserted",
           f"  false-positive keys erased: {d.get('erase_returned_true', np.nan):,.0f}",
           f"  real members lost (false negatives): {d.get('false_negatives_after', np.nan):,.0f}",
           f"  = {d.get('false_negative_rate', np.nan) * 100:.2f}% of the set", "",
           "Timing one lookup:"]
    for v in ["steady_clock", "tsc"]:
        s = t[t["variant"] == v].set_index("metric")["value"]
        txt.append(f"  {v:12s} p50 {s.get('p50_ns', np.nan):6.0f} ns   p99 {s.get('p99_ns', np.nan):6.0f} ns")
    s = t[t["variant"] == "steady_clock"].set_index("metric")["value"]
    txt.append(f"  steady_clock smallest step: {s.get('smallest_nonzero_ns', np.nan):.0f} ns, "
               f"zero readings {s.get('fraction_zero', np.nan) * 100:.0f}%")
    axes[2].text(0, 0.95, "\n".join(txt), va="top", family="monospace", fontsize=8.5)
    save(fig, "09_pitfalls.png")


def main():
    PLOTS.mkdir(exist_ok=True)
    sp = read("space_summary.csv")
    if sp is not None:
        fig_space(sp)
    fw = read("fpw_summary.csv")
    if fw is not None:
        fig_fpw(fw)
    lk = read("lookup_summary.csv")
    if lk is not None:
        fig_lookup(lk)
    dy = read("dynamic_summary.csv")
    if dy is not None:
        fig_dynamic(dy, read("cuckoo_failure_load.csv"))
    th = read("threads_summary.csv")
    if th is not None:
        fig_threads(th)
    pf = read("pitfalls_summary.csv")
    if pf is not None:
        fig_pitfalls(pf)


if __name__ == "__main__":
    main()
