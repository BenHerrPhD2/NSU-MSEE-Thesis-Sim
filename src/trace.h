// Compact branch trace format shared by all trace producers and the simulator.
// File = 8-byte magic "BPTRACE1" followed by packed BrRec records.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

enum BrType : uint8_t {
    BR_COND = 0,        // conditional direct branch (the class Plan 1 targets)
    BR_JUMP = 1,        // unconditional direct jump
    BR_IND_JUMP = 2,    // indirect jump (non-return)
    BR_CALL = 3,        // direct call
    BR_IND_CALL = 4,    // indirect call
    BR_RET = 5,         // return
};

#pragma pack(push, 1)
struct BrRec {
    uint64_t pc;
    uint64_t target;    // next PC if taken (0 if unknown); RISC-V traces also give the static target of a not-taken conditional
    uint32_t ninst;     // retired instructions since previous record, including this branch
    uint8_t type;
    uint8_t taken;
    uint16_t pad;
};
#pragma pack(pop)
static_assert(sizeof(BrRec) == 24, "BrRec must be 24 bytes");

static const char kTraceMagic[8] = {'B', 'P', 'T', 'R', 'A', 'C', 'E', '1'};

class TraceWriter {
  public:
    explicit TraceWriter(const std::string &path) {
        f_ = (path == "-") ? stdout : fopen(path.c_str(), "wb");
        if (!f_) { perror(path.c_str()); exit(1); }
        fwrite(kTraceMagic, 1, 8, f_);
        buf_.reserve(1 << 16);
    }
    void put(const BrRec &r) {
        buf_.push_back(r);
        if (buf_.size() == buf_.capacity()) flush();
    }
    void flush() {
        if (!buf_.empty()) fwrite(buf_.data(), sizeof(BrRec), buf_.size(), f_);
        buf_.clear();
    }
    ~TraceWriter() { flush(); if (f_ != stdout) fclose(f_); }
  private:
    FILE *f_;
    std::vector<BrRec> buf_;
};

// Loads a whole trace into memory (traces here are at most a few hundred MB).
inline bool loadTrace(const std::string &path, std::vector<BrRec> &out) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8];
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, kTraceMagic, 8) != 0) { fclose(f); return false; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f) - 8;
    fseek(f, 8, SEEK_SET);
    out.resize(sz / sizeof(BrRec));
    size_t n = fread(out.data(), sizeof(BrRec), out.size(), f);
    out.resize(n);
    fclose(f);
    return true;
}
