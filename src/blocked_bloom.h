// Cache-line blocked Bloom filter (Putze, Sanders, Singler 2007).
// Each key picks ONE 512-bit (64-byte) block and sets k bits inside it, so a lookup
// touches exactly one cache line. The price is a higher FPR than a classic Bloom filter
// at the same bits/key, because blocks receive an uneven (Poisson) number of keys.
#pragma once
#include "common.h"
#include <cmath>
#include <new>

namespace amf {

struct alignas(64) BloomBlock { uint64_t w[8]; };

class BlockedBloom {
public:
    static constexpr int kBlockBits = 512;

    BlockedBloom(size_t num_blocks, int k) : nblocks_(num_blocks ? num_blocks : 1), k_(k), blocks_(nblocks_) {
        std::memset(blocks_.data(), 0, nblocks_ * sizeof(BloomBlock));
    }

    // Expected FPR of a blocked Bloom filter with n keys, B blocks, k probes per key.
    // Block loads j ~ Poisson(n/B). Within a block with j keys, the number of set bits X after
    // j*k random throws into 512 bits follows the occupancy distribution, and a query is a false
    // positive with probability E[(X/512)^k]. The textbook shortcut (E[X]/512)^k is smaller by
    // Jensen's inequality (only ~2% lower at k=9, but it is the exact value; see model_fpr_classic).
    static double model_fpr(double n, double B, int k) {
        const std::vector<double>& tab = per_load_table(k);
        return poisson_mix(n / B, [&](int j) { return j < (int)tab.size() ? tab[j] : 1.0; });
    }
    static double model_fpr_classic(double n, double B, int k) {
        return poisson_mix(n / B, [&](int j) {
            return std::pow(1.0 - std::pow(1.0 - 1.0 / kBlockBits, (double)k * j), k);
        });
    }

    template <class Fn>
    static double poisson_mix(double lam, Fn&& f) {
        int jmax = (int)(lam + 12.0 * std::sqrt(lam + 1.0) + 30);
        double logp = -lam, sum = 0.0;
        for (int j = 0; j <= jmax; ++j) {
            if (j > 0) logp += std::log(lam) - std::log((double)j);
            sum += std::exp(logp) * f(j);
        }
        return sum;
    }

    // tab[j] = E[(X_j/512)^k], X_j = occupied bits after j*k uniform throws (exact DP).
    static const std::vector<double>& per_load_table(int k) {
        static std::vector<std::vector<double>> cache(33);
        std::vector<double>& tab = cache[k];
        if (!tab.empty()) return tab;
        const int m = kBlockBits, J = 400;
        std::vector<double> P(m + 1, 0.0), Q(m + 1);
        P[0] = 1.0;
        tab.resize(J + 1);
        for (int j = 0; j <= J; ++j) {
            double e = 0; for (int x = 0; x <= m; ++x) e += P[x] * std::pow((double)x / m, k);
            tab[j] = e;
            for (int t = 0; t < k; ++t) {   // k more throws for the next key
                std::fill(Q.begin(), Q.end(), 0.0);
                for (int x = 0; x <= m; ++x) {
                    if (P[x] == 0.0) continue;
                    Q[x] += P[x] * x / m;
                    if (x < m) Q[x + 1] += P[x] * (m - x) / m;
                }
                P.swap(Q);
            }
        }
        return tab;
    }

    // Smallest filter (over k = 1..16) whose model FPR meets the target.
    static void choose_params(size_t n, double target_fpr, size_t* out_blocks, int* out_k) {
        size_t best_B = SIZE_MAX; int best_k = 1;
        for (int k = 1; k <= 16; ++k) {
            size_t lo = 1, hi = std::max<size_t>(1, n);  // hi: 512 bits/key, always enough
            while (model_fpr((double)n, (double)hi, k) > target_fpr) hi *= 2;
            while (lo < hi) {
                size_t mid = lo + (hi - lo) / 2;
                if (model_fpr((double)n, (double)mid, k) <= target_fpr) hi = mid; else lo = mid + 1;
            }
            if (lo < best_B) { best_B = lo; best_k = k; }
        }
        *out_blocks = best_B; *out_k = best_k;
    }

    // Bit positions: 9 fresh hash bits per probe (7 probes per 64-bit word, then a new word).
    // An earlier version used double hashing p_i = a + i*d (mod 512); inside a 512-bit block that
    // gives only 512*256 distinct probe patterns and measured FPR came out ~2x the model at k=9.
    template <class Fn>
    inline bool for_each_bit(uint64_t h, Fn&& fn) const {
        const uint64_t seed = h ^ 0x5bd1e9955bd1e995ULL;
        uint64_t x = mix64(seed), round = 0;
        int left = 7;
        for (int i = 0; i < k_; ++i) {
            // re-mix from the ORIGINAL seed: re-mixing the shifted-out remainder of x (only 1 bit
            // left) made probes 8+ nearly constant and raised FPR by ~25% at k=9.
            if (left == 0) { x = mix64(seed + (++round) * 0x9e3779b97f4a7c15ULL); left = 7; }
            uint32_t p = (uint32_t)(x & (kBlockBits - 1));
            x >>= 9; --left;
            if (!fn(p)) return false;
        }
        return true;
    }

    inline void insert(uint64_t h) {
        BloomBlock& b = blocks_[reduce32((uint32_t)(h >> 32), (uint32_t)nblocks_)];
        for_each_bit(h, [&](uint32_t p) { b.w[p >> 6] |= 1ULL << (p & 63); return true; });
    }

    inline bool contains(uint64_t h) const {
        const BloomBlock& b = blocks_[reduce32((uint32_t)(h >> 32), (uint32_t)nblocks_)];
        // early exit on the first zero bit (negatives usually stop after 1-2 probes)
        return for_each_bit(h, [&](uint32_t p) { return (b.w[p >> 6] >> (p & 63)) & 1; });
    }

    size_t size_bytes() const { return nblocks_ * sizeof(BloomBlock); }
    size_t num_blocks() const { return nblocks_; }
    int k() const { return k_; }

private:
    size_t nblocks_;
    int k_;
    std::vector<BloomBlock> blocks_;
};

} // namespace amf
