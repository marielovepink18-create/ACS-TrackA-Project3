// amf_bench: benchmark driver for blocked Bloom, XOR and cuckoo filters.
// Every mode appends CSV rows to --csv (header written if the file is new).
//
//   amf_bench --mode space    --filter xor --n 1000000 --fpr 0.01 [--w 8] --csv out.csv
//   amf_bench --mode lookup   --filter cuckoo --n 1000000 --fpr 0.01 --negshares 0,0.5,0.9
//   amf_bench --mode dynamic  --filter cuckoo --n 1000000 --w 12
//   amf_bench --mode threads  --filter bloom --n 10000000 --threads 1,2,4,8
//   amf_bench --mode pitfalls --n 1000000
//
// Run with no arguments for the full option list.
// MinGW: use the C99-conforming printf so %zu / %llu print correctly on every Windows C runtime.
#if defined(__MINGW32__) && !defined(__USE_MINGW_ANSI_STDIO)
#define __USE_MINGW_ANSI_STDIO 1
#endif
#include "blocked_bloom.h"
#include "xor_filter.h"
#include "cuckoo_filter.h"
#include "workload.h"

#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cmath>
#include <string>
#include <map>
#include <memory>
#include <thread>
#include <atomic>
#include <sstream>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#endif

using namespace amf;

// ---------------- options ----------------
struct Opts {
    std::string mode = "space", filter = "bloom", csv = "", hash = "strong";
    size_t n = 1000000, neg = 5000000, queries = 5000000, lat_samples = 1000000;
    double fpr = 0.01, load = 0.95;
    int w = 0, rep = 1, max_kicks = 500;
    uint64_t seed = 1;
    std::vector<double> negshares{0.0, 0.5, 0.9};
    std::vector<int> threads{1, 2, 4};
    bool pin = false;
};

static std::vector<double> parse_dlist(const std::string& s) {
    std::vector<double> v; std::stringstream ss(s); std::string t;
    while (std::getline(ss, t, ',')) if (!t.empty()) v.push_back(std::atof(t.c_str()));
    return v;
}

static void usage() {
    std::puts(
        "amf_bench options:\n"
        "  --mode space|lookup|dynamic|threads|pitfalls\n"
        "  --filter bloom|xor|cuckoo     --n KEYS        --fpr TARGET (e.g. 0.01)\n"
        "  --w BITS (xor/cuckoo fingerprint width; 0 = derive from --fpr)\n"
        "  --load L (cuckoo table load for space/lookup/threads, default 0.95)\n"
        "  --neg N (negative set size)  --queries Q  --lat-samples S\n"
        "  --negshares 0,0.5,0.9        --threads 1,2,4,8   --pin\n"
        "  --rep R  --seed S  --max-kicks K  --hash strong|weak  --csv FILE");
}

static Opts parse(int argc, char** argv) {
    Opts o;
    if (argc < 2) { usage(); std::exit(1); }
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto val = [&]() -> std::string {
            if (i + 1 >= argc) { std::fprintf(stderr, "missing value for %s\n", a.c_str()); std::exit(1); }
            return argv[++i];
        };
        if (a == "--mode") o.mode = val();
        else if (a == "--filter") o.filter = val();
        else if (a == "--csv") o.csv = val();
        else if (a == "--hash") o.hash = val();
        else if (a == "--n") o.n = (size_t)std::atof(val().c_str());
        else if (a == "--neg") o.neg = (size_t)std::atof(val().c_str());
        else if (a == "--queries") o.queries = (size_t)std::atof(val().c_str());
        else if (a == "--lat-samples") o.lat_samples = (size_t)std::atof(val().c_str());
        else if (a == "--fpr") o.fpr = std::atof(val().c_str());
        else if (a == "--load") o.load = std::atof(val().c_str());
        else if (a == "--w") o.w = std::atoi(val().c_str());
        else if (a == "--rep") o.rep = std::atoi(val().c_str());
        else if (a == "--max-kicks") o.max_kicks = std::atoi(val().c_str());
        else if (a == "--seed") o.seed = std::strtoull(val().c_str(), nullptr, 10);
        else if (a == "--negshares") o.negshares = parse_dlist(val());
        else if (a == "--threads") { o.threads.clear(); for (double d : parse_dlist(val())) o.threads.push_back((int)d); }
        else if (a == "--pin") o.pin = true;
        else if (a == "--help" || a == "-h") { usage(); std::exit(0); }
        else { std::fprintf(stderr, "unknown option %s\n", a.c_str()); usage(); std::exit(1); }
    }
    return o;
}

// ---------------- CSV ----------------
class Csv {
public:
    Csv(const std::string& path, const std::string& header) {
        bool exists = false;
        if (!path.empty()) { std::ifstream t(path); exists = t.good() && t.peek() != EOF; }
        f_ = path.empty() ? stdout : std::fopen(path.c_str(), "a");
        if (!f_) { std::fprintf(stderr, "cannot open %s\n", path.c_str()); std::exit(1); }
        if (!exists) std::fprintf(f_, "%s\n", header.c_str());
        own_ = !path.empty();
    }
    ~Csv() { if (own_) std::fclose(f_); }
    void row(const std::string& s) { std::fprintf(f_, "%s\n", s.c_str()); std::fflush(f_); }
private:
    FILE* f_; bool own_;
};

static std::string fmt(const char* f, ...) {
    char buf[2048]; va_list ap; va_start(ap, f); std::vsnprintf(buf, sizeof buf, f, ap); va_end(ap);
    return buf;
}

// ---------------- parameter choice ----------------
// XOR FPR = 2^-w  ->  w = ceil(log2(1/fpr)).
// Cuckoo FPR ~= 2*b*load / 2^w (b = 4 slots)  ->  w = ceil(log2(8*load/fpr)).
static int derive_w(const std::string& filt, double fpr, double load) {
    double w = filt == "xor" ? std::log2(1.0 / fpr) : std::log2(8.0 * load / fpr);
    int wi = (int)std::ceil(w - 1e-9);
    return std::min(16, std::max(2, wi));
}

static double cuckoo_model_fpr(int w, double load) {
    return 1.0 - std::pow(1.0 - 1.0 / (std::pow(2.0, w) - 1.0), 2.0 * CuckooFilter::kSlots * load);
}

// ---------------- built filter holder ----------------
struct Built {
    std::string name;
    std::unique_ptr<BlockedBloom> bloom;
    std::unique_ptr<XorFilter> xorf;
    std::unique_ptr<CuckooFilter> cuckoo;
    int w = 0, k = 0, attempts = 0;
    bool ok = true;
    double build_s = 0, model_fpr = 0, achieved_load = 0;
    size_t bytes() const {
        return bloom ? bloom->size_bytes() : xorf ? xorf->size_bytes() : cuckoo->size_bytes();
    }
};

template <class Fn>
static auto dispatch(const Built& b, Fn&& fn) {
    if (b.bloom) return fn(*b.bloom);
    if (b.xorf) return fn(*b.xorf);
    return fn(*b.cuckoo);
}

static Built build_filter(const Opts& o, const std::vector<uint64_t>& hashes) {
    Built b; b.name = o.filter;
    size_t n = hashes.size();
    double t0 = now_sec();
    if (o.filter == "bloom") {
        size_t B; int k; BlockedBloom::choose_params(n, o.fpr, &B, &k);
        b.k = k; b.model_fpr = BlockedBloom::model_fpr((double)n, (double)B, k);
        t0 = now_sec();
        b.bloom.reset(new BlockedBloom(B, k));
        for (uint64_t h : hashes) b.bloom->insert(h);
    } else if (o.filter == "xor") {
        b.w = o.w > 0 ? o.w : derive_w("xor", o.fpr, 1.0);
        b.model_fpr = std::pow(2.0, -b.w);
        b.xorf.reset(new XorFilter(b.w));
        b.ok = b.xorf->build(hashes);
        b.attempts = b.xorf->attempts();
    } else if (o.filter == "cuckoo") {
        b.w = o.w > 0 ? o.w : derive_w("cuckoo", o.fpr, o.load);
        size_t buckets = (size_t)std::ceil((double)n / (CuckooFilter::kSlots * o.load));
        b.cuckoo.reset(new CuckooFilter(buckets, b.w, o.max_kicks));
        for (uint64_t h : hashes) if (!b.cuckoo->insert(h)) { b.ok = false; break; }
        b.achieved_load = b.cuckoo->load();
        b.model_fpr = cuckoo_model_fpr(b.w, b.achieved_load);
    } else {
        std::fprintf(stderr, "unknown filter %s\n", o.filter.c_str()); std::exit(1);
    }
    b.build_s = now_sec() - t0;
    return b;
}

static std::vector<uint64_t> hash_all(const std::vector<uint64_t>& keys, HashKind hk) {
    std::vector<uint64_t> h(keys.size());
    for (size_t i = 0; i < keys.size(); ++i) h[i] = hash_key(keys[i], hk);
    return h;
}

template <class F>
static size_t count_hits(const F& f, const std::vector<uint64_t>& keys, HashKind hk) {
    size_t c = 0;
    for (uint64_t k : keys) c += f.contains(hash_key(k, hk));
    return c;
}

// ---------------- mode: space ----------------
static void mode_space(const Opts& o) {
    HashKind hk = HashKind::Strong;
    auto keys = make_keys(o.n, o.seed);
    size_t removed = 0;
    auto neg = make_negatives(o.neg, o.seed, keys, &removed);
    auto hashes = hash_all(keys, hk);
    Built b = build_filter(o, hashes);
    size_t fneg = 0, fp = 0;
    dispatch(b, [&](const auto& f) {
        fneg = keys.size() - count_hits(f, keys, hk);
        fp = count_hits(f, neg, hk);
        return 0;
    });
    // For a cuckoo build that failed, only the keys that were inserted count.
    size_t stored = b.cuckoo ? b.cuckoo->count() : keys.size();
    if (b.cuckoo && !b.ok) fneg = 0;  // not meaningful: the remaining keys were never inserted
    Csv csv(o.csv, "filter,n,target_fpr,w,k,load_target,rep,seed,bytes,bits_per_key,neg_tested,false_pos,"
                   "fpr,model_fpr,build_s,build_mkeys_s,build_ok,achieved_load,attempts,false_negatives,neg_overlap_removed");
    csv.row(fmt("%s,%zu,%g,%d,%d,%g,%d,%llu,%zu,%.4f,%zu,%zu,%.6g,%.6g,%.4f,%.3f,%d,%.4f,%d,%zu,%zu",
                b.name.c_str(), o.n, o.fpr, b.w, b.k, b.cuckoo ? o.load : 0.0, o.rep, (unsigned long long)o.seed,
                b.bytes(), 8.0 * b.bytes() / (double)stored, neg.size(), fp, (double)fp / neg.size(), b.model_fpr,
                b.build_s, stored / b.build_s / 1e6, b.ok ? 1 : 0, b.achieved_load, b.attempts, fneg, removed));
}

// ---------------- lookup throughput + latency ----------------
struct LookupResult { double mops = 0, mean = 0, p50 = 0, p90 = 0, p95 = 0, p99 = 0, p999 = 0, max = 0; size_t hits = 0; };

static double timer_overhead_ticks() {
    std::vector<uint64_t> d(200000);
    for (auto& x : d) { uint64_t a = tsc_begin(); uint64_t b = tsc_end(); x = b - a; }
    std::sort(d.begin(), d.end());
    return (double)d[d.size() / 2];
}

static double pct(std::vector<double>& v, double p) {
    size_t i = (size_t)std::min<double>(v.size() - 1, std::floor(p * (v.size() - 1) + 0.5));
    return v[i];
}

template <class F>
static LookupResult run_lookup(const F& f, const std::vector<uint64_t>& q, size_t lat_samples,
                               double tpn, double overhead, HashKind hk) {
    LookupResult r;
    // warm-up (untimed): bring the filter into cache/TLB as far as it fits
    size_t warm = std::min<size_t>(q.size(), 1000000);
    volatile size_t sink = 0;
    { size_t c = 0; for (size_t i = 0; i < warm; ++i) c += f.contains(hash_key(q[i], hk)); sink = c; }
    // throughput: back-to-back lookups, independent, so the CPU overlaps their cache misses
    double t0 = now_sec();
    size_t hits = 0;
    for (uint64_t k : q) hits += f.contains(hash_key(k, hk));
    double t1 = now_sec();
    r.hits = hits; sink = hits; (void)sink;
    r.mops = q.size() / (t1 - t0) / 1e6;
    // latency: each lookup timed alone; rdtscp+lfence serialize, so misses do NOT overlap here
    size_t L = std::min(lat_samples, q.size());
    std::vector<double> lat(L);
    size_t h2 = 0;
    for (size_t i = 0; i < L; ++i) {
        uint64_t a = tsc_begin();
        bool hit = f.contains(hash_key(q[i], hk));
        uint64_t b = tsc_end();
        h2 += hit;
        lat[i] = std::max(0.0, ((double)(b - a) - overhead) / tpn);
    }
    sink = h2;
    double s = 0; for (double x : lat) s += x;
    r.mean = s / L;
    std::sort(lat.begin(), lat.end());
    r.p50 = pct(lat, 0.50); r.p90 = pct(lat, 0.90); r.p95 = pct(lat, 0.95);
    r.p99 = pct(lat, 0.99); r.p999 = pct(lat, 0.999); r.max = lat.back();
    return r;
}

static void mode_lookup(const Opts& o) {
    HashKind hk = o.hash == "weak" ? HashKind::Weak : HashKind::Strong;
    auto keys = make_keys(o.n, o.seed);
    auto neg = make_negatives(std::min(o.neg, std::max<size_t>(o.n, 1000000)), o.seed, keys);
    Built b = build_filter(o, hash_all(keys, hk));
    double tpn = tsc_ticks_per_ns(), ovh = timer_overhead_ticks();
    Csv csv(o.csv, "filter,n,target_fpr,w,k,rep,seed,neg_share,queries,bytes,bits_per_key,build_ok,"
                   "mops,ns_per_op,lat_mean_ns,lat_p50_ns,lat_p90_ns,lat_p95_ns,lat_p99_ns,lat_p999_ns,lat_max_ns,"
                   "timer_overhead_ns,tsc_ghz,hits");
    for (double s : o.negshares) {
        auto q = make_queries(o.queries, s, keys, neg, o.seed * 7919 + (uint64_t)(s * 1000));
        LookupResult r = dispatch(b, [&](const auto& f) { return run_lookup(f, q, o.lat_samples, tpn, ovh, hk); });
        csv.row(fmt("%s,%zu,%g,%d,%d,%d,%llu,%g,%zu,%zu,%.4f,%d,%.4f,%.3f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.1f,%.2f,%.4f,%zu",
                    b.name.c_str(), o.n, o.fpr, b.w, b.k, o.rep, (unsigned long long)o.seed, s, q.size(), b.bytes(),
                    8.0 * b.bytes() / o.n, b.ok ? 1 : 0, r.mops, 1000.0 / r.mops, r.mean, r.p50, r.p90, r.p95, r.p99,
                    r.p999, r.max, ovh / tpn, tpn, r.hits));
    }
}

// ---------------- mode: dynamic (insert/delete vs load) ----------------
static volatile size_t g_sink = 0;
template <class F>
static double time_lookups(const F& f, const std::vector<uint64_t>& keys, size_t lo, size_t cnt, uint64_t seed,
                           size_t* hits_out) {
    SplitMix64 r(seed);
    std::vector<uint64_t> q(cnt);
    for (auto& x : q) x = keys[lo + reduce64(r.next(), keys.size() - lo)];
    double t0 = now_sec(); size_t h = 0;
    for (uint64_t k : q) h += f.contains(hash_key(k, HashKind::Strong));
    double t = now_sec() - t0;
    // The hit count MUST be consumed: an earlier version only stored it when hits_out != nullptr,
    // and with nullptr the compiler deleted the whole loop (reported ~2,000,000 Mops/s).
    g_sink = g_sink + h;
    if (hits_out) *hits_out = h;
    return cnt / t / 1e6;
}

static void mode_dynamic(const Opts& o) {
    const HashKind hk = HashKind::Strong;
    Csv csv(o.csv, "filter,n_capacity,w,k,rep,seed,load_lo,load_hi,inserted_total,ins_mops,kicks_per_insert,"
                   "insert_failures,load_after,del_count,del_mops,del_miss,reinsert_mops,lookup_pos_mops,"
                   "lookup_neg_mops,fpr,false_negatives,bytes");
    const bool is_bloom = o.filter == "bloom";
    // Bloom is filled to 150% of its design capacity to show silent FPR degradation.
    const double max_fill = is_bloom ? 1.5 : 1.0;
    const size_t total = (size_t)std::ceil(o.n * max_fill);
    auto keys = make_keys(total, o.seed);
    auto neg = make_negatives(1000000, o.seed, keys);
    const size_t probe = std::min<size_t>(1000000, std::max<size_t>(100000, o.n / 10));
    std::unique_ptr<BlockedBloom> bloom;
    std::unique_ptr<CuckooFilter> ck;
    int w = 0, k = 0;
    size_t bytes = 0;
    if (is_bloom) {
        size_t B; BlockedBloom::choose_params(o.n, o.fpr, &B, &k);
        bloom.reset(new BlockedBloom(B, k)); bytes = bloom->size_bytes();
    } else {
        w = o.w > 0 ? o.w : 12;
        // capacity == n slots exactly, so "load" = inserted / n
        ck.reset(new CuckooFilter((o.n + CuckooFilter::kSlots - 1) / CuckooFilter::kSlots, w, o.max_kicks));
        bytes = ck->size_bytes();
    }
    const double step = 0.05;
    size_t inserted = 0; bool failed = false;
    SplitMix64 pick(o.seed * 31 + 7);
    for (int win = 0; !failed; ++win) {
        double lo = win * step, hi = std::min(max_fill, (win + 1) * step);
        if (lo >= max_fill - 1e-9) break;
        size_t target = std::min(total, (size_t)std::llround(hi * o.n));
        size_t start = inserted, fails = 0;
        CuckooFilter::InsertStats st;
        double t0 = now_sec();
        if (is_bloom) {
            for (; inserted < target; ++inserted) bloom->insert(hash_key(keys[inserted], hk));
        } else {
            for (; inserted < target; ++inserted)
                if (!ck->insert(hash_key(keys[inserted], hk), &st)) { ++fails; ++inserted; failed = true; break; }
        }
        double dt = now_sec() - t0;
        size_t did = inserted - start;
        double ins_mops = did ? did / dt / 1e6 : 0;
        // checkpoint measurements at this load
        double del_mops = NAN, re_mops = NAN; size_t del_cnt = 0, del_miss = 0;
        if (!is_bloom && !failed && inserted > 0) {
            del_cnt = std::min<size_t>(std::max<size_t>(o.n / 100, 1000), inserted);
            std::vector<size_t> idx(del_cnt);
            // distinct random indices among inserted keys
            std::vector<size_t> all; all.reserve(del_cnt * 2);
            for (size_t i = 0; i < del_cnt; ++i) idx[i] = reduce64(pick.next(), inserted);
            std::sort(idx.begin(), idx.end()); idx.erase(std::unique(idx.begin(), idx.end()), idx.end());
            del_cnt = idx.size();
            double a = now_sec();
            for (size_t i : idx) del_miss += !ck->erase(hash_key(keys[i], hk));
            del_mops = del_cnt / (now_sec() - a) / 1e6;
            a = now_sec();
            size_t refail = 0;
            for (size_t i : idx) refail += !ck->insert(hash_key(keys[i], hk));
            re_mops = del_cnt / (now_sec() - a) / 1e6;
            if (refail) failed = true;
        }
        size_t hp = 0, hn = 0;
        double pos_mops = NAN, neg_mops = NAN;
        // positive lookups over keys inserted so far; negative lookups over the independent set
        std::vector<uint64_t> ins(keys.begin(), keys.begin() + inserted);
        if (is_bloom) {
            if (inserted) pos_mops = time_lookups(*bloom, ins, 0, probe, o.seed + win, nullptr);
            neg_mops = time_lookups(*bloom, neg, 0, probe, o.seed + win + 999, nullptr);
            hn = count_hits(*bloom, neg, hk);
        } else {
            if (inserted) pos_mops = time_lookups(*ck, ins, 0, probe, o.seed + win, nullptr);
            neg_mops = time_lookups(*ck, neg, 0, probe, o.seed + win + 999, nullptr);
            hn = count_hits(*ck, neg, hk);
        }
        // invariant: every inserted key must still be reported present
        size_t fneg = 0;
        if (is_bloom) fneg = ins.size() - count_hits(*bloom, ins, hk);
        else fneg = ins.size() - count_hits(*ck, ins, hk);
        (void)hp;
        double load_after = is_bloom ? (double)inserted / o.n : ck->load();
        csv.row(fmt("%s,%zu,%d,%d,%d,%llu,%.3f,%.3f,%zu,%.4f,%.4f,%zu,%.4f,%zu,%.4f,%zu,%.4f,%.4f,%.4f,%.6g,%zu,%zu",
                    o.filter.c_str(), o.n, w, k, o.rep, (unsigned long long)o.seed, lo, hi, inserted, ins_mops,
                    did ? (double)st.kicks / did : 0.0, fails, load_after, del_cnt, del_mops, del_miss, re_mops,
                    pos_mops, neg_mops, (double)hn / neg.size(), fneg, bytes));
    }
}

// ---------------- mode: threads (read-only scaling) ----------------
static void pin_thread(int cpu) {
#ifdef _WIN32
    SetThreadAffinityMask(GetCurrentThread(), (DWORD_PTR)1 << (cpu % 64));
#else
    cpu_set_t s; CPU_ZERO(&s); CPU_SET(cpu % CPU_SETSIZE, &s);
    pthread_setaffinity_np(pthread_self(), sizeof s, &s);
#endif
}

static void mode_threads(const Opts& o) {
    const HashKind hk = HashKind::Strong;
    auto keys = make_keys(o.n, o.seed);
    auto neg = make_negatives(std::min(o.neg, std::max<size_t>(o.n, 1000000)), o.seed, keys);
    Built b = build_filter(o, hash_all(keys, hk));
    double s = o.negshares.empty() ? 0.5 : o.negshares[0];
    auto q = make_queries(o.queries, s, keys, neg, o.seed * 104729);
    unsigned hw = std::thread::hardware_concurrency();
    Csv csv(o.csv, "filter,n,target_fpr,w,k,rep,seed,neg_share,threads,hw_threads,pinned,queries,bytes,mops,wall_s");
    for (int T : o.threads) {
        std::atomic<int> ready{0}; std::atomic<bool> go{false};
        std::vector<size_t> hits(T * 16, 0);  // padded: each thread writes its own cache line
        std::vector<std::thread> th;
        size_t per = q.size() / T;
        for (int t = 0; t < T; ++t) {
            th.emplace_back([&, t]() {
                if (o.pin) pin_thread(t);
                size_t lo = t * per, hi = (t == T - 1) ? q.size() : lo + per;
                ready++;
                while (!go.load(std::memory_order_acquire)) {}
                size_t h = dispatch(b, [&](const auto& f) {
                    size_t c = 0;
                    for (size_t i = lo; i < hi; ++i) c += f.contains(hash_key(q[i], hk));
                    return c;
                });
                hits[t * 16] = h;
            });
        }
        while (ready.load() < T) std::this_thread::yield();
        double t0 = now_sec();
        go.store(true, std::memory_order_release);
        for (auto& x : th) x.join();
        double dt = now_sec() - t0;
        csv.row(fmt("%s,%zu,%g,%d,%d,%d,%llu,%g,%d,%u,%d,%zu,%zu,%.4f,%.4f", b.name.c_str(), o.n, o.fpr, b.w, b.k,
                    o.rep, (unsigned long long)o.seed, s, T, hw, o.pin ? 1 : 0, q.size(), b.bytes(),
                    q.size() / dt / 1e6, dt));
    }
}

// ---------------- mode: pitfalls ----------------
static void mode_pitfalls(const Opts& o) {
    Csv csv(o.csv, "experiment,variant,filter,n,metric,value,rep,seed");
    auto out = [&](const char* e, const char* v, const char* f, size_t n, const char* m, double val) {
        csv.row(fmt("%s,%s,%s,%zu,%s,%.8g,%d,%llu", e, v, f, n, m, val, o.rep, (unsigned long long)o.seed));
    };
    const HashKind S = HashKind::Strong;

    // P1: deleting keys that were never inserted from a cuckoo filter.
    {
        size_t n = o.n;
        auto keys = make_keys(n, o.seed);
        auto neg = make_negatives(2 * n, o.seed, keys);
        int w = 8;
        CuckooFilter ck((size_t)std::ceil(n / (4 * 0.95)), w);
        for (uint64_t k : keys) ck.insert(hash_key(k, S));
        std::vector<uint64_t> fps;
        for (uint64_t k : neg) if (ck.contains(hash_key(k, S))) fps.push_back(k);
        size_t erased = 0;
        for (uint64_t k : fps) erased += ck.erase(hash_key(k, S));
        size_t fneg = n - count_hits(ck, keys, S);
        out("delete_nonmember", "erase_false_positive_keys", "cuckoo", n, "false_positive_keys_found", (double)fps.size());
        out("delete_nonmember", "erase_false_positive_keys", "cuckoo", n, "erase_returned_true", (double)erased);
        out("delete_nonmember", "erase_false_positive_keys", "cuckoo", n, "false_negatives_after", (double)fneg);
        out("delete_nonmember", "erase_false_positive_keys", "cuckoo", n, "false_negative_rate", (double)fneg / n);
    }

    // P2: weak (identity) hash vs strong hash, on sequential vs random keys.
    for (int seq = 0; seq < 2; ++seq) {
        size_t n = o.n;
        std::vector<uint64_t> keys, neg;
        if (seq) {
            keys.resize(n); for (size_t i = 0; i < n; ++i) keys[i] = i;
            neg.resize(n);  for (size_t i = 0; i < n; ++i) neg[i] = n + i;
        } else {
            keys = make_keys(n, o.seed); neg = make_negatives(n, o.seed, keys);
        }
        for (int weak = 0; weak < 2; ++weak) {
            HashKind hk = weak ? HashKind::Weak : HashKind::Strong;
            const char* variant = seq ? (weak ? "sequential_keys_identity_hash" : "sequential_keys_strong_hash")
                                      : (weak ? "random_keys_identity_hash" : "random_keys_strong_hash");
            for (const char* fname : {"bloom", "xor", "cuckoo"}) {
                Opts oo = o; oo.filter = fname; oo.fpr = 0.01; oo.w = 0;
                Built b = build_filter(oo, hash_all(keys, hk));
                size_t fp = 0, fn = 0;
                dispatch(b, [&](const auto& f) { fp = count_hits(f, neg, hk); fn = n - count_hits(f, keys, hk); return 0; });
                out("weak_hash", variant, fname, n, "build_ok", b.ok ? 1 : 0);
                out("weak_hash", variant, fname, n, "fpr", (double)fp / neg.size());
                out("weak_hash", variant, fname, n, "false_negatives", b.ok ? (double)fn : NAN);
            }
        }
    }

    // P3: negative set that silently overlaps the positives (both drawn from a 32-bit space).
    {
        size_t n = o.n;
        SplitMix64 rp(o.seed), rn(o.seed + 12345);
        std::vector<uint64_t> keys(n);
        for (auto& k : keys) k = rp.next() & 0xffffffffULL;
        std::sort(keys.begin(), keys.end()); keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
        std::vector<uint64_t> naive(n), clean;
        for (auto& k : naive) k = rn.next() & 0xffffffffULL;
        size_t overlap = 0;
        for (uint64_t k : naive) {
            if (std::binary_search(keys.begin(), keys.end(), k)) ++overlap; else clean.push_back(k);
        }
        Opts oo = o; oo.filter = "xor"; oo.w = 10;  // true FPR ~0.098%
        Built b = build_filter(oo, hash_all(keys, S));
        size_t fp_naive = count_hits(*b.xorf, naive, S), fp_clean = count_hits(*b.xorf, clean, S);
        out("overlapping_negatives", "naive_negatives_32bit", "xor", keys.size(), "measured_fpr", (double)fp_naive / naive.size());
        out("overlapping_negatives", "naive_negatives_32bit", "xor", keys.size(), "overlap_fraction", (double)overlap / naive.size());
        out("overlapping_negatives", "checked_negatives_32bit", "xor", keys.size(), "measured_fpr", (double)fp_clean / clean.size());
        out("overlapping_negatives", "theory", "xor", keys.size(), "expected_fpr", std::pow(2.0, -10));
    }

    // P4: timing a single lookup with the OS clock vs the TSC.
    {
        size_t n = o.n;
        auto keys = make_keys(n, o.seed);
        Opts oo = o; oo.filter = "bloom"; oo.fpr = 0.01;
        Built b = build_filter(oo, hash_all(keys, S));
        auto q = make_queries(200000, 0.5, keys, make_negatives(n, o.seed, keys), o.seed);
        std::vector<double> clk(q.size()), tsc(q.size());
        double tpn = tsc_ticks_per_ns(), ovh = timer_overhead_ticks();
        volatile size_t sink = 0;
        for (size_t i = 0; i < q.size(); ++i) {
            auto a = std::chrono::steady_clock::now();
            sink = sink + b.bloom->contains(hash_key(q[i], S));
            auto c = std::chrono::steady_clock::now();
            clk[i] = std::chrono::duration<double, std::nano>(c - a).count();
        }
        for (size_t i = 0; i < q.size(); ++i) {
            uint64_t a = tsc_begin(); sink = sink + b.bloom->contains(hash_key(q[i], S)); uint64_t c = tsc_end();
            tsc[i] = std::max(0.0, ((double)(c - a) - ovh) / tpn);
        }
        std::sort(clk.begin(), clk.end()); std::sort(tsc.begin(), tsc.end());
        double res = 0; for (double x : clk) if (x > 0) { res = x; break; }
        size_t zeros = 0; for (double x : clk) zeros += (x == 0);
        out("timer_resolution", "steady_clock", "bloom", n, "p50_ns", pct(clk, 0.5));
        out("timer_resolution", "steady_clock", "bloom", n, "p99_ns", pct(clk, 0.99));
        out("timer_resolution", "steady_clock", "bloom", n, "smallest_nonzero_ns", res);
        out("timer_resolution", "steady_clock", "bloom", n, "fraction_zero", (double)zeros / clk.size());
        out("timer_resolution", "tsc", "bloom", n, "p50_ns", pct(tsc, 0.5));
        out("timer_resolution", "tsc", "bloom", n, "p99_ns", pct(tsc, 0.99));
        out("timer_resolution", "tsc", "bloom", n, "timer_overhead_ns", ovh / tpn);
    }
}

int main(int argc, char** argv) {
    Opts o = parse(argc, argv);
    if (o.mode == "space") mode_space(o);
    else if (o.mode == "lookup") mode_lookup(o);
    else if (o.mode == "dynamic") mode_dynamic(o);
    else if (o.mode == "threads") mode_threads(o);
    else if (o.mode == "pitfalls") mode_pitfalls(o);
    else { usage(); return 1; }
    return 0;
}
