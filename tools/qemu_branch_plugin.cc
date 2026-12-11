// QEMU (user-mode, x86-64) TCG plugin that writes a BPTRACE1 branch trace of a real program.
// Each translated instruction is decoded once with Capstone; an exec callback on every
// instruction gives the retired-instruction count and resolves the direction/target of the
// previous branch from the next executed PC. Single-threaded guests only.
// Usage: qemu-x86_64 -plugin ./libqemu_branch.so,out=t.bpt,max=20000000,skip=0 prog args
#include "../src/trace.h"
#include <capstone/capstone.h>
#include <cstdlib>
#include <unistd.h>
#include <memory>
#include <unordered_map>
extern "C" {
#include "qemu-plugin.h"
QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
}

struct Info { uint64_t pc; uint8_t len; int8_t type; };

static csh cs;
static std::unordered_map<uint64_t, std::unique_ptr<Info>> infos;
static TraceWriter *writer = nullptr;
static uint64_t maxInst = 20000000, skipInst = 0, executed = 0, recorded = 0, since = 0;
static uint64_t nbr = 0, ncond = 0;
static const Info *pending = nullptr;

static void finish() {
    if (!writer) return;
    delete writer;
    writer = nullptr;
    fprintf(stderr, "instructions=%llu branches=%llu conditional=%llu\n",
            (unsigned long long)recorded, (unsigned long long)nbr, (unsigned long long)ncond);
}

static void onExec(unsigned int, void *ud) {
    const Info *in = static_cast<const Info *>(ud);
    if (pending) {
        bool taken = pending->type != BR_COND || in->pc != pending->pc + pending->len;
        writer->put(BrRec{pending->pc, taken ? in->pc : 0, (uint32_t)since, (uint8_t)pending->type,
                          (uint8_t)taken, 0});
        since = 0; nbr++; ncond += pending->type == BR_COND;
        pending = nullptr;
    }
    if (++executed <= skipInst) return;
    recorded++; since++;
    if (in->type >= 0) pending = in;
    if (recorded >= maxInst) { finish(); _exit(0); }
}

static const Info *decode(struct qemu_plugin_insn *insn) {
    uint64_t pc = qemu_plugin_insn_vaddr(insn);
    auto it = infos.find(pc);
    if (it != infos.end()) return it->second.get();
    auto info = std::make_unique<Info>(Info{pc, (uint8_t)qemu_plugin_insn_size(insn), -1});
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
        cs_free(ci, 1);
    }
    const Info *p = info.get();
    infos[pc] = std::move(info);
    return p;
}

static void onTrans(qemu_plugin_id_t, struct qemu_plugin_tb *tb) {
    size_t n = qemu_plugin_tb_n_insns(tb);
    for (size_t i = 0; i < n; i++) {
        struct qemu_plugin_insn *insn = qemu_plugin_tb_get_insn(tb, i);
        qemu_plugin_register_vcpu_insn_exec_cb(insn, onExec, QEMU_PLUGIN_CB_NO_REGS, (void *)decode(insn));
    }
}

static void onExit(qemu_plugin_id_t, void *) { finish(); }

extern "C" QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *,
                                                      int argc, char **argv) {
    const char *out = "trace.bpt";
    for (int i = 0; i < argc; i++) {
        if (!strncmp(argv[i], "out=", 4)) out = argv[i] + 4;
        else if (!strncmp(argv[i], "max=", 4)) maxInst = strtoull(argv[i] + 4, nullptr, 10);
        else if (!strncmp(argv[i], "skip=", 5)) skipInst = strtoull(argv[i] + 5, nullptr, 10);
    }
    if (cs_open(CS_ARCH_X86, CS_MODE_64, &cs) != CS_ERR_OK) return -1;
    cs_option(cs, CS_OPT_DETAIL, CS_OPT_ON);
    writer = new TraceWriter(out);
    qemu_plugin_register_vcpu_tb_trans_cb(id, onTrans);
    qemu_plugin_register_atexit_cb(id, onExit, nullptr);
    return 0;
}
