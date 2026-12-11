// QEMU (user-mode, x86-64 or RISC-V) TCG plugin that writes a BPTRACE1 branch trace of a real program.
// Each translated instruction is decoded once with Capstone; an exec callback on every
// instruction gives the retired-instruction count and resolves the direction/target of the
// previous branch from the next executed PC. Single-threaded guests only.
// Usage: qemu-x86_64 -plugin ./libqemu_branch.so,out=t.bpt,max=20000000,skip=0[,deps=t.dep] prog args
//
// deps=FILE (Experiment 3) additionally tracks register and memory data flow and writes one DepRec
// per CONDITIONAL branch, in the same order as the BR_COND records of the trace. Each record
// summarises the branch's backward dependence slice (the instructions that compute its flags):
//   - register producers come from Capstone's explicit + implicit register read/write sets, with
//     sub-registers folded onto their architectural register (al/ax/eax -> rax, xmm/ymm/zmm -> one);
//     RSP and RIP are treated as always ready (not followed);
//   - a load depends on the youngest earlier store to any 8-byte granule it reads;
//   - the slice is followed back to the PREVIOUS dynamic instance of the same branch (one "iteration",
//     as in Branch Runahead's chain extraction; older values are live-ins), at most kWin dynamic
//     instructions and kCap nodes;
//   - a load is "address-predictable" when its address equals last address + last stride of
//     that static load (a simple stride predictor, the kind a runahead engine could use).
#include "../src/trace.h"
#include <capstone/capstone.h>
#include <cstdlib>
#include <unistd.h>
#include <algorithm>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
extern "C" {
#include "qemu-plugin.h"
QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
}

static constexpr int kMaxR = 8, kMaxW = 8;
struct Info {
    uint64_t pc; uint8_t len; int8_t type;
    uint8_t nR = 0, nW = 0; uint16_t r[kMaxR], w[kMaxW];   // canonical registers read / written
    uint64_t lastAddr = 0; int64_t stride = 0; bool seenLoad = false;  // stride predictor state (loads)
    int64_t lastBr = -1;                                                 // previous dynamic instance (branches)
    uint64_t stTarget = 0;                                               // static target of a RISC-V conditional branch
};

#pragma pack(push, 1)
struct DepRec {
    uint16_t size;          // dynamic instructions in the slice (excluding the branch), capped at kCap
    uint8_t depth;          // longest producer->consumer path in the slice (instructions)
    uint8_t loads;          // loads in the slice
    uint8_t unpredLoads;    // loads whose address the stride predictor would have missed
    uint8_t flags;          // bit0: reached the window limit; bit1: reached the node cap; bit2: store->load edge;
                            // bit3: slice bounded by the previous instance of the same branch
    uint16_t unpredDist;    // instructions from the youngest unpredictable load to the branch (0xFFFF = none)
    uint16_t loadDist;      // instructions from the youngest load in the slice to the branch (0xFFFF = none)
    uint16_t span;          // instructions from the oldest slice node to the branch
    uint32_t sig;           // order-independent hash of the static PCs in the slice
    uint16_t iter;          // instructions since the previous instance of this branch (0xFFFF = none / too far)
};
#pragma pack(pop)
static_assert(sizeof(DepRec) == 18, "DepRec must be 18 bytes");

static csh cs;
static std::unordered_map<uint64_t, std::unique_ptr<Info>> infos;
static TraceWriter *writer = nullptr;
static FILE *depf = nullptr;
static uint64_t maxInst = 20000000, skipInst = 0, executed = 0, recorded = 0, since = 0;
static uint64_t nbr = 0, ncond = 0;
static const Info *pending = nullptr;
static DepRec pendingDep;

// ---------------------------------------------------------------- data-flow tracking (deps=)
static constexpr int kWin = 4096, kCap = 255, kRegs = 512, kMemSlots = 1 << 20;
struct Dyn { const Info *in = nullptr; int64_t prod[kMaxR + 1]; uint8_t np = 0; bool load = false, addrPred = false, viaStore = false; };
static std::vector<Dyn> ring(kWin);
static int64_t lastW[kRegs];
static uint16_t canon[kRegs];
struct MemSlot { uint64_t g = ~0ull; int64_t idx = -1; };
static std::vector<MemSlot> mem;
static int64_t dynIdx = -1;     // index of the instruction currently executing
static std::vector<int> stamp(kWin, -1);
static int stampGen = 0;

static void buildCanon() {
    const char *fam[][6] = {
        {"rax", "al", "ah", "ax", "eax", nullptr}, {"rbx", "bl", "bh", "bx", "ebx", nullptr}, {"rcx", "cl", "ch", "cx", "ecx", nullptr},
        {"rdx", "dl", "dh", "dx", "edx", nullptr}, {"rsi", "sil", "si", "esi", nullptr, nullptr}, {"rdi", "dil", "di", "edi", nullptr, nullptr},
        {"rbp", "bpl", "bp", "ebp", nullptr, nullptr}, {"rsp", "spl", "sp", "esp", nullptr, nullptr}, {"rip", "eip", "ip", nullptr, nullptr, nullptr}};
    std::unordered_map<std::string, int> byName;
    for (int id = 1; id < kRegs; id++) { const char *n = cs_reg_name(cs, id); if (n) byName[n] = id; }
    for (int id = 0; id < kRegs; id++) canon[id] = (uint16_t)id;
    for (auto &f : fam) { int root = byName[f[0]]; for (int j = 0; j < 6 && f[j]; j++) if (byName.count(f[j])) canon[byName[f[j]]] = (uint16_t)root; }
    for (int i = 8; i < 16; i++) {
        std::string b = "r" + std::to_string(i); int root = byName[b];
        for (const char *s : {"b", "w", "d"}) if (byName.count(b + s)) canon[byName[b + s]] = (uint16_t)root;
    }
    for (int i = 0; i < 32; i++) {
        std::string x = "xmm" + std::to_string(i);
        if (!byName.count(x)) continue;
        for (const char *p : {"ymm", "zmm"}) { std::string y = p + std::to_string(i); if (byName.count(y)) canon[byName[y]] = (uint16_t)byName[x]; }
    }
    const uint16_t rsp = canon[byName["rsp"]], rip = canon[byName["rip"]];
    for (int id = 0; id < kRegs; id++) if (canon[id] == rsp || canon[id] == rip) canon[id] = 0;  // 0 = not tracked
}

static void computeSlice(int64_t br, Info *bin) {
    DepRec d{}; d.unpredDist = d.loadDist = d.iter = 0xFFFF;
    int64_t bound = br - kWin;  // nodes must be newer than this
    if (bin->lastBr >= 0 && br - bin->lastBr < kWin) { bound = bin->lastBr; d.flags |= 8; d.iter = (uint16_t)(br - bin->lastBr); }
    bin->lastBr = br;
    if (++stampGen == 0x7fffffff) { std::fill(stamp.begin(), stamp.end(), -1); stampGen = 1; }
    std::vector<int64_t> nodes, work;
    const Dyn &b = ring[br % kWin];
    for (int i = 0; i < b.np; i++) work.push_back(b.prod[i]);
    while (!work.empty()) {
        int64_t p = work.back(); work.pop_back();
        if (p < 0) continue;
        if (p <= bound) { if (!(d.flags & 8)) d.flags |= 1; continue; }
        int s = (int)(p % kWin);
        if (stamp[s] == stampGen) continue;
        if ((int)nodes.size() >= kCap) { d.flags |= 2; break; }
        stamp[s] = stampGen; nodes.push_back(p);
        const Dyn &n = ring[s];
        for (int i = 0; i < n.np; i++) work.push_back(n.prod[i]);
    }
    std::sort(nodes.begin(), nodes.end());  // oldest first: depth by dynamic programming
    std::unordered_map<int64_t, int> depth;
    int maxDepth = 0;
    for (int64_t p : nodes) {
        const Dyn &n = ring[p % kWin];
        int dp = 0;
        for (int i = 0; i < n.np; i++) { auto it = depth.find(n.prod[i]); if (it != depth.end()) dp = std::max(dp, it->second); }
        depth[p] = dp + 1; maxDepth = std::max(maxDepth, dp + 1);
        d.sig ^= (uint32_t)((n.in->pc * 0x9E3779B97F4A7C15ull) >> 32);
        if (n.load) {
            d.loads = (uint8_t)std::min(255, d.loads + 1);
            d.loadDist = (uint16_t)std::min<int64_t>(0xFFFE, std::min<int64_t>(d.loadDist, br - p));
            if (!n.addrPred) { d.unpredLoads = (uint8_t)std::min(255, d.unpredLoads + 1); d.unpredDist = (uint16_t)std::min<int64_t>(d.unpredDist, br - p); }
            if (n.viaStore) d.flags |= 4;
        }
    }
    d.size = (uint16_t)nodes.size(); d.depth = (uint8_t)std::min(255, maxDepth);
    d.span = nodes.empty() ? 0 : (uint16_t)std::min<int64_t>(0xFFFF, br - nodes.front());
    pendingDep = d;
}

static void trackExec(const Info *in) {
    dynIdx++;
    Dyn &n = ring[dynIdx % kWin];
    n.in = in; n.np = 0; n.load = n.addrPred = n.viaStore = false;
    for (int i = 0; i < in->nR; i++) if (in->r[i]) { int64_t p = lastW[in->r[i]]; if (p >= 0) n.prod[n.np++] = p; }
    for (int i = 0; i < in->nW; i++) if (in->w[i]) lastW[in->w[i]] = dynIdx;
}

static void onMem(unsigned int, qemu_plugin_meminfo_t mi, uint64_t vaddr, void *ud) {
    if (dynIdx < 0) return;
    Info *in = static_cast<Info *>(ud);
    int bytes = 1 << qemu_plugin_mem_size_shift(mi);
    uint64_t g0 = vaddr >> 3, g1 = (vaddr + bytes - 1) >> 3;
    if (qemu_plugin_mem_is_store(mi)) {
        for (uint64_t g = g0; g <= g1; g++) { MemSlot &m = mem[g & (kMemSlots - 1)]; m.g = g; m.idx = dynIdx; }
        return;
    }
    Dyn &n = ring[dynIdx % kWin];
    if (n.load) return;  // first read access of the instruction only
    n.load = true;
    n.addrPred = in->seenLoad && vaddr == in->lastAddr + (uint64_t)in->stride;
    if (in->seenLoad) in->stride = (int64_t)(vaddr - in->lastAddr);
    in->lastAddr = vaddr; in->seenLoad = true;
    int64_t youngest = -1;
    for (uint64_t g = g0; g <= g1; g++) { MemSlot &m = mem[g & (kMemSlots - 1)]; if (m.g == g) youngest = std::max(youngest, m.idx); }
    if (youngest >= 0 && n.np <= kMaxR) { n.prod[n.np++] = youngest; n.viaStore = true; }
}

// ---------------------------------------------------------------- trace writing
static void finish() {
    if (!writer) return;
    delete writer;
    writer = nullptr;
    if (depf) { fclose(depf); depf = nullptr; }
    fprintf(stderr, "instructions=%llu branches=%llu conditional=%llu\n",
            (unsigned long long)recorded, (unsigned long long)nbr, (unsigned long long)ncond);
}

static void onExec(unsigned int, void *ud) {
    Info *in = static_cast<Info *>(ud);
    if (pending) {
        bool taken = pending->type != BR_COND || in->pc != pending->pc + pending->len;
        writer->put(BrRec{pending->pc, taken ? in->pc : pending->stTarget, (uint32_t)since, (uint8_t)pending->type,
                          (uint8_t)taken, 0});
        if (depf && pending->type == BR_COND) fwrite(&pendingDep, sizeof pendingDep, 1, depf);
        since = 0; nbr++; ncond += pending->type == BR_COND;
        pending = nullptr;
    }
    if (depf) trackExec(in);   // data flow is tracked during the skipped prefix too, so state is warm
    if (++executed <= skipInst) return;
    recorded++; since++;
    if (in->type >= 0) {
        pending = in;
        if (depf && in->type == BR_COND) computeSlice(dynIdx, in);
    }
    if (recorded >= maxInst) { finish(); _exit(0); }
}

// RISC-V (RV64GC) control-transfer classification, decoded directly from the encoding.
// Calls/returns follow the standard link-register convention (x1/ra or x5/t0).
static bool isRiscv = false;
static int8_t riscvType(const uint8_t *b, int len, uint64_t pc, uint64_t *stTarget) {
    auto link = [](unsigned r) { return r == 1 || r == 5; };
    if (len == 4) {
        uint32_t x = b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24;
        unsigned op = x & 0x7f, rd = (x >> 7) & 31, rs1 = (x >> 15) & 31;
        if (op == 0x63) {
            int64_t imm = ((x >> 31) & 1) << 12 | ((x >> 7) & 1) << 11 | ((x >> 25) & 0x3f) << 5 | ((x >> 8) & 0xf) << 1;
            *stTarget = pc + (uint64_t)((imm ^ 0x1000) - 0x1000);
            return BR_COND;
        }
        if (op == 0x6f) return link(rd) ? BR_CALL : BR_JUMP;
        if (op == 0x67) {
            if (rd == 0 && link(rs1)) return BR_RET;
            return link(rd) ? BR_IND_CALL : BR_IND_JUMP;
        }
        return -1;
    }
    uint16_t x = (uint16_t)(b[0] | b[1] << 8);
    unsigned q = x & 3, f3 = x >> 13, rs1 = (x >> 7) & 31, rs2 = (x >> 2) & 31;
    if (q == 1 && f3 == 5) return BR_JUMP;                       // c.j
    if (q == 1 && (f3 == 6 || f3 == 7)) {                        // c.beqz / c.bnez
        int64_t off = ((x >> 12) & 1) << 8 | ((x >> 10) & 3) << 3 | ((x >> 5) & 3) << 6 | ((x >> 3) & 3) << 1 | ((x >> 2) & 1) << 5;
        *stTarget = pc + (uint64_t)((off ^ 0x100) - 0x100);
        return BR_COND;
    }
    if (q == 2 && f3 == 4 && rs2 == 0 && rs1 != 0) {
        if (!((x >> 12) & 1)) return link(rs1) ? BR_RET : BR_IND_JUMP;  // c.jr
        return BR_IND_CALL;                                      // c.jalr (links x1)
    }
    return -1;
}

static Info *decode(struct qemu_plugin_insn *insn) {
    uint64_t pc = qemu_plugin_insn_vaddr(insn);
    auto it = infos.find(pc);
    if (it != infos.end()) return it->second.get();
    auto info = std::make_unique<Info>();
    info->pc = pc; info->len = (uint8_t)qemu_plugin_insn_size(insn); info->type = -1;
    if (isRiscv) {
        info->type = riscvType((const uint8_t *)qemu_plugin_insn_data(insn), info->len, pc, &info->stTarget);
        Info *p = info.get(); infos[pc] = std::move(info); return p;
    }
    cs_insn *ci;
    if (cs_disasm(cs, (const uint8_t *)qemu_plugin_insn_data(insn), info->len, pc, 1, &ci) == 1) {
        cs_detail *d = ci->detail;
        bool j = false, c = false, r = false;
        for (int g = 0; g < d->groups_count; g++) {
            j |= d->groups[g] == CS_GRP_JUMP; c |= d->groups[g] == CS_GRP_CALL; r |= d->groups[g] == CS_GRP_RET;
        }
        bool imm = d->x86.op_count == 1 && d->x86.operands[0].type == X86_OP_IMM;
        if (r) info->type = BR_RET;
        else if (c) info->type = imm ? BR_CALL : BR_IND_CALL;
        else if (j) info->type = ci->id == X86_INS_JMP ? (imm ? BR_JUMP : BR_IND_JUMP) : BR_COND;
        if (depf) {
            cs_regs rr, ww; uint8_t nr = 0, nw = 0;
            if (cs_regs_access(cs, ci, rr, &nr, ww, &nw) == CS_ERR_OK) {
                // xor/sub reg,reg is a zeroing idiom: no true input dependence
                bool zeroIdiom = (ci->id == X86_INS_XOR || ci->id == X86_INS_SUB || ci->id == X86_INS_PXOR || ci->id == X86_INS_XORPS) &&
                                 d->x86.op_count == 2 && d->x86.operands[0].type == X86_OP_REG && d->x86.operands[1].type == X86_OP_REG &&
                                 d->x86.operands[0].reg == d->x86.operands[1].reg;
                for (int i = 0; i < nr && !zeroIdiom; i++) {
                    uint16_t cr = rr[i] < kRegs ? canon[rr[i]] : 0;
                    if (cr && info->nR < kMaxR && std::find(info->r, info->r + info->nR, cr) == info->r + info->nR) info->r[info->nR++] = cr;
                }
                for (int i = 0; i < nw; i++) {
                    uint16_t cr = ww[i] < kRegs ? canon[ww[i]] : 0;
                    if (cr && info->nW < kMaxW && std::find(info->w, info->w + info->nW, cr) == info->w + info->nW) info->w[info->nW++] = cr;
                }
            }
        }
        cs_free(ci, 1);
    }
    Info *p = info.get();
    infos[pc] = std::move(info);
    return p;
}

static void onTrans(qemu_plugin_id_t, struct qemu_plugin_tb *tb) {
    size_t n = qemu_plugin_tb_n_insns(tb);
    for (size_t i = 0; i < n; i++) {
        struct qemu_plugin_insn *insn = qemu_plugin_tb_get_insn(tb, i);
        Info *in = decode(insn);
        qemu_plugin_register_vcpu_insn_exec_cb(insn, onExec, QEMU_PLUGIN_CB_NO_REGS, (void *)in);
        if (depf) qemu_plugin_register_vcpu_mem_cb(insn, onMem, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_RW, (void *)in);
    }
}

static void onExit(qemu_plugin_id_t, void *) { finish(); }

extern "C" QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *qi,
                                                      int argc, char **argv) {
    isRiscv = qi && qi->target_name && !strncmp(qi->target_name, "riscv", 5);
    const char *out = "trace.bpt", *deps = nullptr;
    for (int i = 0; i < argc; i++) {
        if (!strncmp(argv[i], "out=", 4)) out = argv[i] + 4;
        else if (!strncmp(argv[i], "max=", 4)) maxInst = strtoull(argv[i] + 4, nullptr, 10);
        else if (!strncmp(argv[i], "skip=", 5)) skipInst = strtoull(argv[i] + 5, nullptr, 10);
        else if (!strncmp(argv[i], "deps=", 5)) deps = argv[i] + 5;
    }
    if (cs_open(CS_ARCH_X86, CS_MODE_64, &cs) != CS_ERR_OK) return -1;
    cs_option(cs, CS_OPT_DETAIL, CS_OPT_ON);
    writer = new TraceWriter(out);
    if (deps && isRiscv) { fprintf(stderr, "deps= is only supported for x86-64\n"); return -1; }
    if (deps) {
        depf = fopen(deps, "wb");
        if (!depf) { perror(deps); return -1; }
        buildCanon();
        std::fill(lastW, lastW + kRegs, -1);
        mem.assign(kMemSlots, MemSlot{});
    }
    qemu_plugin_register_vcpu_tb_trans_cb(id, onTrans);
    qemu_plugin_register_atexit_cb(id, onExit, nullptr);
    return 0;
}
