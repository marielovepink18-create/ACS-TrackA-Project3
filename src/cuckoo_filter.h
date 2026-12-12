// Cuckoo filter (Fan et al. 2014): 4 slots per bucket, w-bit fingerprints (1..16), bit-packed.
// Dynamic: insert / contains / erase. Fingerprint value 0 marks an empty slot.
//
// Alternate bucket: alt(i, f) = (H(f) - i) mod B. Applying it twice returns i, so this works
// for any bucket count B (the classic i XOR H(f) form needs B to be a power of two, which
// would force load factors near 50% for many set sizes).
#pragma once
#include "common.h"

namespace amf {

class CuckooFilter {
public:
    static constexpr int kSlots = 4;

    CuckooFilter(size_t num_buckets, int w, int max_kicks = 500)
        : B_(num_buckets ? num_buckets : 1), w_(w), mask_((1ULL << w) - 1), max_kicks_(max_kicks),
          rng_(0x2545F4914F6CDD1DULL) {
        slots_.init(B_ * kSlots, w_);
    }

    struct InsertStats { uint64_t kicks = 0; };

    // Returns false when the table is full (after max_kicks evictions). The fingerprint that
    // was left homeless is kept in a one-entry victim stash so no inserted key is ever lost;
    // once the stash is used, every further insert fails.
    bool insert(uint64_t h, InsertStats* st = nullptr) {
        if (victim_used_) return false;
        uint64_t f = fp(h);
        size_t i1 = index(h), i2 = alt(i1, f);
        if (try_put(i1, f) || try_put(i2, f)) { ++count_; return true; }
        size_t i = (rng_.next() & 1) ? i1 : i2;
        for (int n = 0; n < max_kicks_; ++n) {
            int s = (int)(rng_.next() & 3);
            uint64_t old = slots_.get(i * kSlots + s);
            slots_.set(i * kSlots + s, f);
            f = old;
            i = alt(i, f);
            if (st) st->kicks++;
            if (try_put(i, f)) { ++count_; return true; }
        }
        victim_used_ = true; victim_fp_ = f; victim_idx_ = i;
        ++count_;  // the key that was being inserted IS represented (either placed or in the stash)
        return false;
    }

    inline bool contains(uint64_t h) const {
        uint64_t f = fp(h);
        size_t i1 = index(h);
        if (bucket_has(i1, f)) return true;
        size_t i2 = alt(i1, f);
        if (bucket_has(i2, f)) return true;
        return victim_used_ && victim_fp_ == f && (victim_idx_ == i1 || victim_idx_ == i2);
    }

    // Removes ONE copy of the fingerprint. Only call it for keys that were really inserted:
    // erasing a non-member that collides with a member's fingerprint deletes the member
    // (a false negative). See the pitfall experiment.
    bool erase(uint64_t h) {
        uint64_t f = fp(h);
        size_t i1 = index(h), i2 = alt(i1, f);
        if (victim_used_ && victim_fp_ == f && (victim_idx_ == i1 || victim_idx_ == i2)) {
            victim_used_ = false; --count_; return true;
        }
        if (clear_one(i1, f) || clear_one(i2, f)) {
            --count_;
            if (victim_used_) {  // freed a slot: try to re-home the victim
                uint64_t vf = victim_fp_; size_t vi = victim_idx_;
                if (try_put(vi, vf) || try_put(alt(vi, vf), vf)) victim_used_ = false;
            }
            return true;
        }
        return false;
    }

    size_t size_bytes() const { return slots_.payload_bytes(); }
    size_t capacity() const { return B_ * kSlots; }
    size_t count() const { return count_; }
    double load() const { return (double)count_ / (double)capacity(); }
    size_t num_buckets() const { return B_; }
    int width() const { return w_; }

private:
    inline uint64_t fp(uint64_t h) const { uint64_t f = h & mask_; return f ? f : 1; }
    // Bucket index from the HIGH bits of h, fingerprint from the LOW bits, so the two are independent.
    inline size_t index(uint64_t h) const { return (size_t)reduce64(h, B_); }
    inline size_t alt(size_t i, uint64_t f) const {
        size_t hf = (size_t)reduce64(mix64(f), B_);
        return hf >= i ? hf - i : hf + B_ - i;
    }
    inline uint64_t bucket(size_t i) const { return slots_.load_bits(i * kSlots * (size_t)w_); }
    inline bool bucket_has(size_t i, uint64_t f) const {
        uint64_t b = bucket(i);
        for (int s = 0; s < kSlots; ++s) if (((b >> (s * w_)) & mask_) == f) return true;
        return false;
    }
    inline bool try_put(size_t i, uint64_t f) {
        uint64_t b = bucket(i);
        for (int s = 0; s < kSlots; ++s)
            if (((b >> (s * w_)) & mask_) == 0) { slots_.set(i * kSlots + s, f); return true; }
        return false;
    }
    inline bool clear_one(size_t i, uint64_t f) {
        uint64_t b = bucket(i);
        for (int s = 0; s < kSlots; ++s)
            if (((b >> (s * w_)) & mask_) == f) { slots_.set(i * kSlots + s, 0); return true; }
        return false;
    }

    size_t B_; int w_; uint64_t mask_; int max_kicks_;
    SplitMix64 rng_;
    PackedArray slots_;
    size_t count_ = 0;
    bool victim_used_ = false; uint64_t victim_fp_ = 0; size_t victim_idx_ = 0;
};

} // namespace amf
