// Host tests for the pure guest-thread/presentation bookkeeping helpers of the GPU map path.
#include <aoe2/game_hooks/coverage_stats.hpp>
#include <aoe2/game_hooks/generation_freshness.hpp>
#include <aoe2/game_hooks/lru_eviction.hpp>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <vector>

namespace {
void Check(bool cond, const char* msg) {
    if (!cond) { std::cerr << "FAIL: " << msg << '\n'; std::exit(1); }
}
struct Clip { int32_t left, top, right, bottom; };
struct Entry { uint64_t last_used_pass; };
}  // namespace

int main() {
    using namespace aoe2::game_hooks::map_gpu;
    {
        std::map<int, Entry> cache{{1, {100}}, {2, {900}}, {3, {950}}, {4, {1000}}};
        Check(EvictStale(cache, 1000, 600, 10) == 1 && cache.size() == 3 && !cache.count(1), "age eviction");
        Check(EvictStale(cache, 1000, 600, 10) == 0, "nothing more to evict");
        Check(EvictStale(cache, 1000, 600, 2) == 1 && cache.size() == 2 && !cache.count(2), "cap evicts LRU");
        std::map<int, Entry> empty;
        Check(EvictStale(empty, 5, 600, 0) == 0, "empty cache");
        std::map<int, Entry> ties{{1, {7}}, {2, {7}}, {3, {7}}};
        EvictStale(ties, 7, 600, 1);
        Check(ties.size() == 1, "cap honoured with ties");
        std::map<int, Entry> all{{1, {5}}, {2, {6}}};
        EvictStale(all, 6, 600, 0);
        Check(all.empty(), "cap 0 empties");
    }
    {
        GenerationFreshness fresh(30, 500'000'000);
        fresh.NoteRendered(10, 1'000);
        Check(!fresh.Stale(10, 9'000'000'000), "no passes counted: never stale");
        Check(!fresh.Stale(11, 100'000'000), "fresh enough");
        Check(fresh.Stale(11, 700'000'000), "passes advanced but too old");
        Check(fresh.Stale(40, 2'000), "30 passes without a generation");
        Check(!fresh.Stale(39, 2'000), "29 passes still fine");
        fresh.NoteRendered(40, 5'000);
        Check(!fresh.Stale(40, 6'000), "re-armed by a new generation");
    }
    {
        std::vector<int32_t> scratch;
        const std::vector<Clip> none;
        auto clip_of = [](const Clip& c) { return c; };
        auto zero = ComputeCoverage(none, clip_of, 640, 262, scratch);
        Check(zero.rows_touched == 0 && zero.right <= zero.left, "empty list");
        const std::vector<Clip> clips{{10, 5, 100, 20}, {50, 15, 700, 30}, {0, 100, 0, 120}, {-5, 260, 20, 999}};
        const auto stats = ComputeCoverage(clips, clip_of, 640, 262, scratch);
        Check(stats.left == 0 && stats.top == 5 && stats.right == 640 && stats.bottom == 262, "union bounding box, clamped");
        Check(stats.rows_touched == 25 + 2, "rows 5..29 and 260..261");
        Check(stats.surface_rows == 262, "surface rows reported");
    }
    std::cout << "map_gpu bookkeeping tests passed\n";
    return 0;
}
