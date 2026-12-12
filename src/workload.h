// Key sets and query streams.
#pragma once
#include "common.h"
#include <unordered_set>

namespace amf {

// n distinct random 64-bit keys from a seeded stream.
static inline std::vector<uint64_t> make_keys(size_t n, uint64_t seed) {
    std::vector<uint64_t> k(n);
    SplitMix64 r(seed);
    for (auto& x : k) x = r.next();
    // 64-bit random keys essentially never collide, but enforce distinctness anyway.
    std::vector<uint64_t> s(k);
    std::sort(s.begin(), s.end());
    if (std::adjacent_find(s.begin(), s.end()) != s.end()) {
        std::unordered_set<uint64_t> seen; seen.reserve(n * 2);
        size_t o = 0; for (auto x : k) if (seen.insert(x).second) k[o++] = x;
        k.resize(o);
        while (k.size() < n) { uint64_t x = r.next(); if (seen.insert(x).second) k.push_back(x); }
    }
    return k;
}

// Independent negative set: drawn from a different stream and checked against the positives
// (sorted copy + binary search), so a "false positive" is never really a member.
static inline std::vector<uint64_t> make_negatives(size_t n, uint64_t seed,
                                                   const std::vector<uint64_t>& positives,
                                                   size_t* removed = nullptr) {
    std::vector<uint64_t> sorted(positives);
    std::sort(sorted.begin(), sorted.end());
    std::vector<uint64_t> neg; neg.reserve(n);
    SplitMix64 r(seed ^ 0xA5A5A5A55A5A5A5AULL);
    size_t rem = 0;
    while (neg.size() < n) {
        uint64_t x = r.next();
        if (std::binary_search(sorted.begin(), sorted.end(), x)) { ++rem; continue; }
        neg.push_back(x);
    }
    if (removed) *removed = rem;
    return neg;
}

// Query stream of q keys: each query is negative with probability neg_share.
static inline std::vector<uint64_t> make_queries(size_t q, double neg_share,
                                                 const std::vector<uint64_t>& pos,
                                                 const std::vector<uint64_t>& neg, uint64_t seed) {
    std::vector<uint64_t> out(q);
    SplitMix64 r(seed);
    uint64_t thr = (uint64_t)(neg_share * 18446744073709551615.0);
    if (neg_share >= 1.0) thr = ~0ULL;
    for (size_t i = 0; i < q; ++i) {
        bool is_neg = neg_share > 0.0 && r.next() <= thr;
        out[i] = is_neg ? neg[reduce64(r.next(), neg.size())] : pos[reduce64(r.next(), pos.size())];
    }
    return out;
}

} // namespace amf
