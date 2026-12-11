// Converts a (decompressed) ChampSim input_instr trace on stdin into the BPTRACE1 format.
// Branch classification follows ChampSim's register-usage heuristic (x86 traces).
// Usage: xz -dc foo.champsimtrace.xz | champsim2bpt out.bpt [max_instructions]
#include "../src/trace.h"
#include <cstdlib>

#pragma pack(push, 1)
struct InputInstr {
    uint64_t ip;
    uint8_t is_branch;
    uint8_t branch_taken;
    uint8_t dst_regs[2];
    uint8_t src_regs[4];
    uint64_t dst_mem[2];
    uint64_t src_mem[4];
};
#pragma pack(pop)
static_assert(sizeof(InputInstr) == 64, "ChampSim record is 64 bytes");

enum { REG_SP = 6, REG_FLAGS = 25, REG_IP = 26 };

static int classify(const InputInstr &in) {
    bool w_sp = false, w_ip = false, r_sp = false, r_ip = false, r_fl = false, r_other = false;
    for (uint8_t r : in.dst_regs) { if (r == REG_SP) w_sp = true; if (r == REG_IP) w_ip = true; }
    for (uint8_t r : in.src_regs) {
        if (r == REG_SP) r_sp = true;
        else if (r == REG_FLAGS) r_fl = true;
        else if (r == REG_IP) r_ip = true;
        else if (r) r_other = true;
    }
    if (!r_sp && !r_fl && w_ip && !r_other) return BR_JUMP;
    if (!r_sp && !r_fl && w_ip && r_other) return BR_IND_JUMP;
    if (!r_sp && r_ip && !w_sp && w_ip && r_fl && !r_other) return BR_COND;
    if (r_sp && r_ip && w_sp && w_ip && !r_fl && !r_other) return BR_CALL;
    if (r_sp && r_ip && w_sp && w_ip && !r_fl && r_other) return BR_IND_CALL;
    if (r_sp && !r_ip && w_sp && w_ip) return BR_RET;
    return -1;  // "other" branch, ignored
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s out.bpt [max_instr]\n", argv[0]); return 1; }
    uint64_t maxInst = argc > 2 ? strtoull(argv[2], nullptr, 10) : ~0ull;
    TraceWriter w(argv[1]);
    static InputInstr buf[4096];
    bool havePending = false;
    BrRec pending{};
    uint64_t inst = 0, sinceLast = 0, nbr = 0, ncond = 0;
    size_t n;
    while (inst < maxInst && (n = fread(buf, sizeof(InputInstr), 4096, stdin)) > 0) {
        for (size_t i = 0; i < n && inst < maxInst; i++) {
            const InputInstr &in = buf[i];
            if (havePending) {  // target of previous branch = this instruction's IP
                if (pending.taken) pending.target = in.ip;
                w.put(pending);
                havePending = false;
            }
            inst++; sinceLast++;
            if (in.is_branch) {
                int t = classify(in);
                if (t < 0) continue;
                pending = BrRec{in.ip, 0, (uint32_t)sinceLast, (uint8_t)t, in.branch_taken, 0};
                if (t != BR_COND) pending.taken = 1;
                havePending = true;
                sinceLast = 0; nbr++; ncond += (t == BR_COND);
            }
        }
    }
    if (havePending) w.put(pending);
    fprintf(stderr, "instructions=%llu branches=%llu conditional=%llu\n",
            (unsigned long long)inst, (unsigned long long)nbr, (unsigned long long)ncond);
    return 0;
}
