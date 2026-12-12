# Pre-experiment hypotheses



Machine: `<<CPU model, cores/threads, L2/L3 size, RAM (from data\env\environment.txt)>>`

Filters: blocked Bloom (512-bit / one-cache-line blocks), XOR filter (static, bit-packed w-bit fingerprints,
about 1.23 slots per key), cuckoo filter (dynamic, 4 slots per bucket, w-bit fingerprints, up to 500 evictions per insert).

## H1. Space vs accuracy (stage `space`)
Each filter is sized for a target FPR of 5%, 1% and 0.1% at 1M, 5M and 10M keys. The FPR is measured on a separate
set of keys that are guaranteed not to be in the filter.
- Which filter will use the fewest bits per key at each target FPR, and which the most? Why?
- Will the gap between filters grow or shrink as the target FPR gets smaller?
- Will set size (1M vs 10M) change bits/key or FPR?

My prediction: I expect the XOR filter to use the fewest bits per key, while the cuckoo filter will use the most because
it needs longer fingerprints and empty slots. As the target FPR decreases, all filters will require more space, 
but the bits per key should remain similar across different set sizes.


## H2. Fingerprint width (stage `fpw`)
XOR and cuckoo with w = 8, 12, 16 bits.
- How should FPR change each time w grows by 4 bits?
- Which of the two filters will have the lower FPR at the same w, and which uses more bits per key?

My prediction: I expect the FPR to decrease by approximately 16 times whenever the fingerprint width increases by 4 bits.
The XOR filter should have a lower FPR than the cuckoo filter at the same width, while the cuckoo filter will use
more bits per key.


## H3. Lookup throughput vs negative-lookup share (stage `lookup`)
0%, 50% and 90% of lookups are for keys that are not in the set; 10M keys, target FPR 1%.
- For each filter, will throughput go up, go down or stay flat as negatives increase? Think about how many cache
  lines each lookup touches and whether a lookup can stop early.

My prediction: I expect blocked Bloom throughput to increase as negative lookups increase because it can stop checking
as soon as it finds a missing bit. XOR throughput should stay relatively flat because it always checks three slots, 
while cuckoo throughput may decrease because negative lookups require checking both buckets.


## H4. Tail latency (stage `lookup`)
p50, p95, p99 and p99.9 latency of single lookups.
- Which filter will have the lowest p99? How large do you expect p99 to be compared with p50?

My prediction: I expect the blocked Bloom filter to have the lowest p99 latency because it only accesses one cache line 
per lookup. I expect p99 to be higher than p50 because occasional cache misses and interruptions make some lookups take longer.


## H5. Filter size vs cache (stage `lookup`)
100k, 1M and 10M keys (filters from about 0.1 MiB to over 10 MiB; the CPU has about 4 MiB of L3).
- What happens to throughput and p99 when the filter no longer fits in the L2 and then the L3 cache?

My prediction: I expect throughput to decrease and p99 latency to increase as the filter grows beyond L2 and L3 cache 
capacity. Larger filters should cause more slow memory accesses, especially for XOR and cuckoo filters 
because they access multiple locations.


## H6. Cuckoo insert and delete vs load factor (stage `dynamic`)
The table is filled in 5% steps until an insert fails; deletes are timed at every step.
- How will insert throughput and evictions per insert change as the table fills? At what load do you expect the
  first failed insert?
- Will delete throughput depend on load?
- How should the cuckoo filter's FPR change as it fills?

My prediction: I expect insert throughput to decrease and evictions per insert to increase as the table fills, 
with the first failures occurring around 95% load. Delete throughput should stay relatively consistent because it 
only checks two buckets, while FPR should increase as more fingerprint slots become occupied.


## H7. Blocked Bloom filled past its design size (stage `dynamic`)
A Bloom filter designed for 1% FPR at n keys is filled to 1.5 n.
- What happens to FPR, and does the filter report any error?

My prediction: I expect the false-positive rate to increase significantly when the filter is filled beyond its 
intended capacity. The filter will not report an error because Bloom filters continue accepting keys even when 
they exceed their design size.


## H8. Thread scaling, read-only (stage `threads`)
1, 2, 3, 4 and 8 threads doing lookups on a shared filter (2 cores / 4 hardware threads).
- What speedup do you expect at 2 and 4 threads, and what happens at 8? Will the small (1M) and large (10M) filter
  scale differently?

My prediction: I expect throughput to improve significantly with 2 threads because they can use separate physical cores.
Four threads may provide a smaller additional improvement because they share two physical cores, while 8 threads
may provide little improvement or decrease performance due to thread switching. The 10M filter should scale worse than
the 1M filter because it does not fit in cache.


## H9. Pitfalls (stage `pitfalls`)
- Deleting keys from a cuckoo filter that were never inserted (but test positive): what happens to real members?
- Using the identity function as the hash on sequential keys (0, 1, 2, ...): what happens to each filter?
- Measuring FPR with a negative set that accidentally overlaps the real keys: does the measured FPR go up or down?

My prediction: I expect deleting non-members from a cuckoo filter to sometimes remove real members because matching 
fingerprints can belong to different keys. Using an identity hash will cause Bloom and cuckoo filters to perform poorly
because sequential keys have similar hash patterns, while XOR protects itself by mixing the hash. If the negative set 
accidentally contains real keys, the measured FPR will appear lower than the actual rate because those keys are correctly reported as present.

