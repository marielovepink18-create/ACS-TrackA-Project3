// Shared helpers: hashing, RNG, fast range reduction, bit-packed arrays, timers.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include <chrono>
#include <algorithm>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
#include <x86intrin.h>
#define AMF_HAVE_TSC 1
#else
#define AMF_HAVE_TSC 0
#endif

namespace amf {

// SplitMix64 finalizer: a bijection on 64-bit values with good avalanche.
static inline uint64_t mix64(uint64_t x) {
    x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27; x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x;
}

// Key -> 64-bit hash. "strong" is used for every real experiment.
// "weak" (identity) exists ONLY for the hash-quality pitfall experiment.
enum class HashKind { Strong, Weak };
static inline uint64_t hash_key(uint64_t key, HashKind k) {
    return k == HashKind::Strong ? mix64(key + 0x9e3779b97f4a7c15ULL) : key;
}

struct SplitMix64 {
    uint64_t s;
    explicit SplitMix64(uint64_t seed) : s(seed) {}
    uint64_t next() { s += 0x9e3779b97f4a7c15ULL; return mix64(s); }
};

// Map a 64-bit value uniformly onto [0, n) without division (Lemire's fastrange).
static inline uint64_t reduce64(uint64_t x, uint64_t n) {
    return (uint64_t)(((unsigned __int128)x * (unsigned __int128)n) >> 64);
}
static inline uint32_t reduce32(uint32_t x, uint32_t n) {
    return (uint32_t)(((uint64_t)x * (uint64_t)n) >> 32);
}
static inline uint64_t rotl64(uint64_t x, int r) { return (x << r) | (x >> ((64 - r) & 63)); }

// Array of n entries, each exactly w bits (1..16), packed back to back.
// Reads/writes use one unaligned 8-byte memcpy; 8 bytes of tail padding make that safe.
class PackedArray {
public:
    PackedArray() = default;
    PackedArray(size_t n, int w) { init(n, w); }
    void init(size_t n, int w) {
        n_ = n; w_ = w; mask_ = (w == 64) ? ~0ULL : ((1ULL << w) - 1);
        bytes_.assign((n * (size_t)w + 7) / 8 + 8, 0);
    }
    inline uint64_t get(size_t i) const {
        size_t bit = i * (size_t)w_;
        uint64_t v; std::memcpy(&v, &bytes_[bit >> 3], 8);
        return (v >> (bit & 7)) & mask_;
    }
    inline void set(size_t i, uint64_t x) {
        size_t bit = i * (size_t)w_;
        uint64_t v; std::memcpy(&v, &bytes_[bit >> 3], 8);
        int sh = (int)(bit & 7);
        v = (v & ~(mask_ << sh)) | ((x & mask_) << sh);
        std::memcpy(&bytes_[bit >> 3], &v, 8);
    }
    // Raw access to a group of bits starting at bit offset (used for whole cuckoo buckets).
    inline uint64_t load_bits(size_t bit) const {
        uint64_t v; std::memcpy(&v, &bytes_[bit >> 3], 8); return v >> (bit & 7);
    }
    size_t size() const { return n_; }
    int width() const { return w_; }
    size_t payload_bytes() const { return (n_ * (size_t)w_ + 7) / 8; }
    size_t allocated_bytes() const { return bytes_.size(); }
    uint8_t* raw() { return bytes_.data(); }
    const uint8_t* raw() const { return bytes_.data(); }
private:
    size_t n_ = 0; int w_ = 8; uint64_t mask_ = 0xff;
    std::vector<uint8_t> bytes_;
};

// ---- timers -------------------------------------------------------------
static inline double now_sec() {
    using clk = std::chrono::steady_clock;
    return std::chrono::duration<double>(clk::now().time_since_epoch()).count();
}

static inline uint64_t tsc_begin() {
#if AMF_HAVE_TSC
    _mm_lfence(); uint64_t t = __rdtsc(); _mm_lfence(); return t;
#else
    return (uint64_t)(now_sec() * 1e9);
#endif
}
static inline uint64_t tsc_end() {
#if AMF_HAVE_TSC
    unsigned aux; uint64_t t = __rdtscp(&aux); _mm_lfence(); return t;
#else
    return (uint64_t)(now_sec() * 1e9);
#endif
}

// Measure TSC ticks per nanosecond against the OS steady clock (invariant TSC assumed).
static inline double tsc_ticks_per_ns() {
#if AMF_HAVE_TSC
    double t0 = now_sec(); uint64_t c0 = tsc_end();
    while (now_sec() - t0 < 0.2) {}
    double t1 = now_sec(); uint64_t c1 = tsc_end();
    return (double)(c1 - c0) / ((t1 - t0) * 1e9);
#else
    return 1.0;
#endif
}

} // namespace amf
