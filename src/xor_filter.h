// XOR filter (Graf & Lemire 2020) with a configurable fingerprint width w (1..16 bits),
// stored bit-packed so that measured bits/entry is honest (about 1.23 * w).
// Static: built once over a fixed key set; no inserts or deletes afterwards.
#pragma once
#include "common.h"

namespace amf {

class XorFilter {
public:
    explicit XorFilter(int w) : w_(w), mask_((1ULL << w) - 1) {}

    // Build from key hashes. Duplicates are removed first: two identical hashes cancel
    // out in the XOR peeling bookkeeping and the build would never succeed.
    // Returns false if peeling fails max_attempts times.
    bool build(std::vector<uint64_t> hashes, int max_attempts = 100) {
        std::sort(hashes.begin(), hashes.end());
        hashes.erase(std::unique(hashes.begin(), hashes.end()), hashes.end());
        n_ = hashes.size();
        size_t capacity = 32 + (size_t)std::ceil(1.23 * (double)n_);
        block_ = capacity / 3;
        size_t len = 3 * block_;
        fp_.init(len, w_);

        std::vector<uint8_t> count(len);
        std::vector<uint64_t> xorh(len);
        std::vector<uint32_t> queue(len);
        std::vector<std::pair<uint64_t, uint32_t>> stack(n_);
        SplitMix64 seeder(0x726b2b9d438b9d4dULL);
        attempts_ = 0;
        while (attempts_ < max_attempts) {
            ++attempts_;
            seed_ = seeder.next();
            std::fill(count.begin(), count.end(), 0);
            std::fill(xorh.begin(), xorh.end(), 0);
            for (uint64_t k : hashes) {
                uint64_t h = mix64(k + seed_);
                uint32_t p[3]; positions(h, p);
                for (int j = 0; j < 3; ++j) { count[p[j]]++; xorh[p[j]] ^= h; }
            }
            size_t qn = 0, sn = 0;
            for (size_t i = 0; i < len; ++i) if (count[i] == 1) queue[qn++] = (uint32_t)i;
            while (qn > 0) {
                uint32_t idx = queue[--qn];
                if (count[idx] != 1) continue;
                uint64_t h = xorh[idx];
                stack[sn++] = {h, idx};
                uint32_t p[3]; positions(h, p);
                for (int j = 0; j < 3; ++j) {
                    count[p[j]]--; xorh[p[j]] ^= h;
                    if (count[p[j]] == 1) queue[qn++] = p[j];
                }
            }
            if (sn == n_) {
                // Assign in reverse peel order: the slot we peeled is the only free one.
                for (size_t i = n_; i-- > 0;) {
                    uint64_t h = stack[i].first; uint32_t idx = stack[i].second;
                    uint32_t p[3]; positions(h, p);
                    uint64_t v = fingerprint(h);
                    for (int j = 0; j < 3; ++j) if (p[j] != idx) v ^= fp_.get(p[j]);
                    fp_.set(idx, v);
                }
                return true;
            }
        }
        return false;
    }

    inline bool contains(uint64_t key_hash) const {
        uint64_t h = mix64(key_hash + seed_);
        uint32_t p[3]; positions(h, p);
        return fingerprint(h) == (fp_.get(p[0]) ^ fp_.get(p[1]) ^ fp_.get(p[2]));
    }

    size_t size_bytes() const { return fp_.payload_bytes(); }
    size_t num_slots() const { return fp_.size(); }
    int attempts() const { return attempts_; }
    int width() const { return w_; }

private:
    inline void positions(uint64_t h, uint32_t p[3]) const {
        p[0] = reduce32((uint32_t)h, (uint32_t)block_);
        p[1] = reduce32((uint32_t)rotl64(h, 21), (uint32_t)block_) + (uint32_t)block_;
        p[2] = reduce32((uint32_t)rotl64(h, 42), (uint32_t)block_) + 2 * (uint32_t)block_;
    }
    inline uint64_t fingerprint(uint64_t h) const { return (h ^ (h >> 32)) & mask_; }

    int w_; uint64_t mask_;
    size_t n_ = 0, block_ = 0;
    uint64_t seed_ = 0;
    int attempts_ = 0;
    PackedArray fp_;
};

} // namespace amf
