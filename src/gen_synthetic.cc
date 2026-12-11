// Generates clearly-labeled SYNTHETIC branch traces (not programs) that isolate behaviors the
// Plan 1 corrector is or is not designed for.
//   longcorr : a branch whose outcome equals a "source" branch outcome D conditional branches
//              earlier, separated by noisy data-dependent branches (history too noisy for TAGE tags).
//   xorcorr  : like longcorr but the outcome is the XOR of two distant sources (not linearly separable).
//   noise    : mostly unpredictable 50/50 and 90/10 branches + easy loops (tests harmful overrides).
// Usage: gen_synthetic kind out.bpt n_instructions seed
#include "trace.h"
#include <cstdlib>
#include <deque>
#include <random>

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "usage: %s longcorr|xorcorr|noise out.bpt ninst seed\n", argv[0]); return 1; }
    std::string kind = argv[1];
    uint64_t n = strtoull(argv[3], nullptr, 10);
    std::mt19937_64 rng(strtoull(argv[4], nullptr, 10));
    std::uniform_real_distribution<double> U(0, 1);
    TraceWriter w(argv[2]);
    std::deque<uint8_t> hist;  // conditional outcomes, newest at front
    uint64_t inst = 0;
    auto emit = [&](uint64_t pc, bool t, uint8_t type = BR_COND) {
        uint32_t gap = 3 + (uint32_t)(rng() % 6);
        inst += gap;
        w.put(BrRec{pc, t ? pc + 0x40 : 0, gap, type, (uint8_t)t, 0});
        if (type == BR_COND) { hist.push_front(t); if (hist.size() > 2048) hist.pop_back(); }
    };
    auto past = [&](size_t d) -> int { return d < hist.size() ? hist[d] : 0; };
    const uint64_t base = 0x400000;
    while (inst < n) {
        // a block of loop + noisy data-dependent branches, fixed count so distances stay aligned
        int trip = 8;
        for (int i = 0; i < trip; i++) {
            emit(base + 0x100, U(rng) < 0.5);                 // data-dependent, unpredictable
            emit(base + 0x140, U(rng) < 0.85);                // biased
            emit(base + 0x180, i < trip - 1);                 // loop back-edge (predictable)
        }
        if (kind == "longcorr") {
            emit(base + 0x200, U(rng) < 0.5);                 // source: random, but remembered
            // target branch copies the (random) outcome found exactly 600 conditional branches earlier
            emit(base + 0x240, past(600) ^ (U(rng) < 0.03));  // 3% noise
            emit(base + 0x280, past(250) == 1 ? U(rng) < 0.9 : U(rng) < 0.1);
        } else if (kind == "xorcorr") {
            emit(base + 0x200, U(rng) < 0.5);
            emit(base + 0x240, (past(301) ^ past(501)) ^ (U(rng) < 0.03));
            emit(base + 0x280, U(rng) < 0.5);
        } else {
            emit(base + 0x200, U(rng) < 0.5);
            emit(base + 0x240, U(rng) < 0.9);
            emit(base + 0x280, U(rng) < 0.5);
        }
        emit(base + 0x300, true, BR_JUMP);
    }
    fprintf(stderr, "instructions=%llu\n", (unsigned long long)inst);
    return 0;
}
