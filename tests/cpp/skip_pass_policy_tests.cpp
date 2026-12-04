#include <aoe2/game_hooks/skip_pass_policy.hpp>

#include <cstdlib>
#include <iostream>

namespace {
void Check(bool cond, const char* msg) {
    if (!cond) { std::cerr << "FAIL: " << msg << '\n'; std::exit(1); }
}
}  // namespace

int main() {
    using aoe2::game_hooks::map_gpu::SkipPassPolicy;
    SkipPassPolicy policy;
    Check(!policy.ShouldSkipDraw(true), "never skips before a pass begins");
    policy.BeginPass(false);
    Check(!policy.ShouldSkipDraw(true), "not allowed: captured draw still runs the original");
    Check(!policy.ShouldSkipDraw(false), "not allowed: uncaptured draw runs the original");
    Check(!policy.MustDropGeneration(), "a non-skipping pass is never invalidated");
    policy.BeginPass(true);
    Check(policy.ShouldSkipDraw(true), "skipping pass skips captured draws");
    Check(policy.ShouldSkipDraw(true), "skipping pass skips many draws");
    Check(!policy.MustDropGeneration(), "all captured: generation kept");
    Check(!policy.ShouldSkipDraw(false), "uncaptured draw runs the original");
    Check(policy.MustDropGeneration(), "uncaptured draw in a skipping pass drops the generation");
    Check(policy.ShouldSkipDraw(true), "decision stays per pass: later captured draws still skip");
    policy.BeginPass(true);
    Check(!policy.MustDropGeneration(), "new pass clears the invalid flag");
    policy.BeginPass(false);
    Check(!policy.Skipping(), "new pass can stop skipping");
    policy.BeginPass(true);
    Check(policy.ShouldSkipDraw(true), "yield case: first draw skipped");
    Check(policy.NotePassYielded(), "yield after a skipped draw leaves an incomplete surface");
    Check(!policy.ShouldSkipDraw(true), "no draw is skipped after the pass yielded");
    policy.BeginPass(true);
    Check(!policy.NotePassYielded(), "yield before any skipped draw is harmless");
    policy.BeginPass(false);
    Check(!policy.NotePassYielded(), "yield in a non-skipping pass is harmless");
    policy.BeginPass(true);
    Check(policy.ShouldSkipDraw(true), "new pass skips again after a yielded one");
    policy.BeginPass(true, false);
    Check(!policy.Skipping(), "an unclean previous capture blocks skipping");
    Check(!policy.ShouldSkipDraw(true), "unclean previous pass: captured draw runs the original");
    policy.BeginPass(true, true);
    Check(policy.Skipping(), "clean previous capture allows skipping");
    std::cout << "skip_pass_policy tests passed\n";
    return 0;
}
