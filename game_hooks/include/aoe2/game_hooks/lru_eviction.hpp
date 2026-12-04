#pragma once
// Bounded-cache eviction for guest-thread caches keyed by anything and valued by a type with
// a `last_used_pass` member: entries unused for `max_age` passes go first, then the least
// recently used ones until at most `cap` remain. Returns the number of evicted entries.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

namespace aoe2::game_hooks::map_gpu {

template <class Map>
size_t EvictStale(Map& cache, uint64_t current_pass, uint64_t max_age, size_t cap) {
    size_t evicted = 0;
    for (auto it = cache.begin(); it != cache.end();) {
        if (current_pass - it->second.last_used_pass <= max_age) { ++it; continue; }
        it = cache.erase(it);
        ++evicted;
    }
    if (cache.size() <= cap) return evicted;
    std::vector<uint64_t> ages;
    ages.reserve(cache.size());
    for (const auto& entry : cache) ages.push_back(entry.second.last_used_pass);
    const size_t drop = cache.size() - cap;
    std::nth_element(ages.begin(), ages.begin() + std::ptrdiff_t(drop - 1), ages.end());
    const uint64_t threshold = ages[drop - 1];
    for (auto it = cache.begin(); it != cache.end() && cache.size() > cap;) {
        if (it->second.last_used_pass > threshold) { ++it; continue; }
        it = cache.erase(it);
        ++evicted;
    }
    return evicted;
}

}  // namespace aoe2::game_hooks::map_gpu
