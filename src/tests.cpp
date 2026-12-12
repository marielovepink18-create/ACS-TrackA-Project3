// amf_tests: correctness checks for all three filters. Exit code 0 = all passed.
// MinGW: use the C99-conforming printf so %zu / %llu print correctly on every Windows C runtime.
#if defined(__MINGW32__) && !defined(__USE_MINGW_ANSI_STDIO)
#define __USE_MINGW_ANSI_STDIO 1
#endif
#include "blocked_bloom.h"
#include "xor_filter.h"
#include "cuckoo_filter.h"
#include "workload.h"
#include <cstdio>
#include <cmath>
#include <unordered_map>

using namespace amf;

static int failures = 0;
static void check(bool ok, const char* what, double a = NAN, double b = NAN) {
    std::printf("%s  %s", ok ? "PASS" : "FAIL", what);
    if (!std::isnan(a)) std::printf("  (measured %.6g", a);
    if (!std::isnan(b)) std::printf(", limit %.6g", b);
    if (!std::isnan(a)) std::printf(")");
    std::printf("\n");
    if (!ok) ++failures;
}

static uint64_t H(uint64_t k) { return hash_key(k, HashKind::Strong); }

int main() {
    const size_t n = 200000, nneg = 2000000;
    auto keys = make_keys(n, 42);
    auto neg = make_negatives(nneg, 42, keys);
    std::vector<uint64_t> hashes; for (auto k : keys) hashes.push_back(H(k));

    // 1. Packed array round-trip for every width.
    {
        bool ok = true;
        for (int w = 1; w <= 16; ++w) {
            PackedArray a(10007, w); SplitMix64 r(w); std::vector<uint64_t> ref(10007);
            for (size_t i = 0; i < ref.size(); ++i) { ref[i] = r.next() & ((1ULL << w) - 1); a.set(i, ref[i]); }
            for (size_t i = 0; i < ref.size(); ++i) ok &= a.get(i) == ref[i];
            // overwrite in random order, re-check neighbours are untouched
            for (int t = 0; t < 20000; ++t) { size_t i = r.next() % ref.size(); ref[i] = r.next() & ((1ULL << w) - 1); a.set(i, ref[i]); }
            for (size_t i = 0; i < ref.size(); ++i) ok &= a.get(i) == ref[i];
        }
        check(ok, "packed array round-trip, widths 1..16");
    }

    // 2. Blocked Bloom: no false negatives; measured FPR close to the model.
    for (double target : {0.05, 0.01, 0.001}) {
        size_t B; int k; BlockedBloom::choose_params(n, target, &B, &k);
        BlockedBloom f(B, k);
        for (auto h : hashes) f.insert(h);
        size_t fn = 0; for (auto h : hashes) fn += !f.contains(h);
        size_t fp = 0; for (auto x : neg) fp += f.contains(H(x));
        double fpr = (double)fp / nneg, model = BlockedBloom::model_fpr(n, B, k);
        char msg[160];
        std::snprintf(msg, sizeof msg, "bloom target %.3g: no false negatives", target); check(fn == 0, msg, (double)fn, 0);
        std::snprintf(msg, sizeof msg, "bloom target %.3g: FPR within 15%% of model (k=%d)", target, k);
        check(std::fabs(fpr - model) <= 0.15 * model, msg, fpr, model);
        std::snprintf(msg, sizeof msg, "bloom target %.3g: model FPR <= target", target); check(model <= target * 1.0001, msg, model, target);
    }

    // 3. XOR filter: no false negatives; FPR ~ 2^-w; duplicates handled.
    for (int w : {4, 8, 10, 12, 16}) {
        XorFilter f(w);
        bool built = f.build(hashes);
        size_t fn = 0; for (auto h : hashes) fn += !f.contains(h);
        size_t fp = 0; for (auto x : neg) fp += f.contains(H(x));
        double fpr = (double)fp / nneg, th = std::pow(2.0, -w);
        double sigma = std::sqrt(th * (1 - th) / nneg);
        char msg[160];
        std::snprintf(msg, sizeof msg, "xor w=%d: build ok, no false negatives", w); check(built && fn == 0, msg, (double)fn, 0);
        std::snprintf(msg, sizeof msg, "xor w=%d: FPR within 5 sigma of 2^-w", w);
        check(std::fabs(fpr - th) <= 5 * sigma + 1e-7, msg, fpr, th);
        std::snprintf(msg, sizeof msg, "xor w=%d: bits/key ~ 1.23*w", w);
        double bpk = 8.0 * f.size_bytes() / n; check(std::fabs(bpk - 1.23 * w) < 0.05 * w, msg, bpk, 1.23 * w);
    }
    {
        std::vector<uint64_t> dup(hashes); dup.insert(dup.end(), hashes.begin(), hashes.begin() + 1000);
        XorFilter f(8); bool built = f.build(dup);
        size_t fn = 0; for (auto h : hashes) fn += !f.contains(h);
        check(built && fn == 0, "xor: build with 1000 duplicate keys succeeds (dedup) with no false negatives");
    }

    // 4. Cuckoo filter: no false negatives at 95% load; FPR close to model.
    for (int w : {8, 12, 16}) {
        CuckooFilter f((size_t)std::ceil(n / (4 * 0.95)), w);
        bool ok = true; for (auto h : hashes) ok &= f.insert(h);
        size_t fn = 0; for (auto h : hashes) fn += !f.contains(h);
        size_t fp = 0; for (auto x : neg) fp += f.contains(H(x));
        double fpr = (double)fp / nneg;
        double model = 1.0 - std::pow(1.0 - 1.0 / (std::pow(2.0, w) - 1), 8 * f.load());
        double sigma = std::sqrt(model / nneg);
        char msg[160];
        std::snprintf(msg, sizeof msg, "cuckoo w=%d: all inserts ok at load %.3f, no false negatives", w, f.load());
        check(ok && fn == 0, msg, (double)fn, 0);
        std::snprintf(msg, sizeof msg, "cuckoo w=%d: FPR within 5 sigma (+5%%) of model", w);
        check(std::fabs(fpr - model) <= 5 * sigma + 0.05 * model, msg, fpr, model);
    }

    // 5. Cuckoo randomized insert/erase against a reference multiset of fingerprints-of-keys.
    {
        CuckooFilter f(60000, 12);  // 240k slots
        std::unordered_map<uint64_t, int> ref;   // key -> copies inserted
        std::vector<uint64_t> live;
        SplitMix64 r(7);
        size_t fn_events = 0, erase_fail = 0, ops = 0, ins_fail = 0;
        for (int it = 0; it < 1000000; ++it) {
            uint64_t op = r.next() % 10;
            if (op < 5 && live.size() < 200000) {           // insert a fresh key
                uint64_t k = r.next();
                if (f.insert(H(k))) { ref[k]++; live.push_back(k); } else { ++ins_fail; ref[k]++; live.push_back(k); }
            } else if (op < 8 && !live.empty()) {           // erase a live key
                size_t i = r.next() % live.size(); uint64_t k = live[i];
                erase_fail += !f.erase(H(k));
                if (--ref[k] == 0) ref.erase(k);
                live[i] = live.back(); live.pop_back();
            } else if (!live.empty()) {                     // look up a live key
                uint64_t k = live[r.next() % live.size()];
                fn_events += !f.contains(H(k));
            }
            ++ops;
        }
        size_t fn_final = 0; for (auto k : live) fn_final += !f.contains(H(k));
        check(fn_events == 0 && fn_final == 0, "cuckoo random ops (1M): live keys always found", (double)(fn_events + fn_final), 0);
        check(erase_fail == 0, "cuckoo random ops: erase of a live key always succeeds", (double)erase_fail, 0);
        check(f.count() == live.size(), "cuckoo random ops: count() matches reference", (double)f.count(), (double)live.size());
        std::printf("      (insert failures during random ops: %zu, final load %.3f)\n", ins_fail, f.load());
    }

    // 6. Cuckoo fill to failure: still no false negatives (victim stash keeps the last key).
    {
        CuckooFilter f(10000, 12);
        auto k2 = make_keys(50000, 99);
        size_t ins = 0;
        for (auto k : k2) { bool ok = f.insert(H(k)); ++ins; if (!ok) break; }
        size_t fn = 0; for (size_t i = 0; i < ins; ++i) fn += !f.contains(H(k2[i]));
        char msg[160]; std::snprintf(msg, sizeof msg, "cuckoo filled until failure at load %.4f: no false negatives", f.load());
        check(fn == 0, msg, (double)fn, 0);
    }

    std::printf("\n%s: %d failure(s)\n", failures ? "SOME TESTS FAILED" : "ALL TESTS PASSED", failures);
    return failures ? 1 : 0;
}
