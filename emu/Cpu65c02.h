#pragma once
#include <cstdint>
#include <functional>

namespace pss680 {

// Cycle-accurate WDC/Rockwell 65C02 CPU core (embedded inside Yamaha YM3420 OPU).
// Supports all standard 6502 instructions, all CMOS 65C02 extensions (BRA, PHX/PLX,
// PHY/PLY, STZ, TSB, TRB, INC/DEC A, BIT #imm/zp,X/abs,X, (zp), JMP (abs,X), WAI, STP),
// and Rockwell bit manipulation instructions (RMB0-7, SMB0-7, BBR0-7, BBS0-7).
class Cpu65c02 {
public:
    using ReadFn  = std::function<uint8_t(uint16_t)>;
    using WriteFn = std::function<void(uint16_t, uint8_t)>;

    enum Flag : uint8_t {
        kCarry     = 0x01,
        kZero      = 0x02,
        kIrqDisable= 0x04,
        kDecimal   = 0x08,
        kBreak     = 0x10,
        kUnused    = 0x20,
        kOverflow  = 0x40,
        kNegative  = 0x80,
    };

    Cpu65c02() = default;

    void setBus(ReadFn rd, WriteFn wr) {
        readFn_ = std::move(rd);
        writeFn_ = std::move(wr);
    }

    void reset();
    void setIrqLine(bool asserted) { irqLine_ = asserted; }
    void triggerNmi() { nmiPending_ = true; }

    // Execute a single instruction (or service an interrupt) and return CPU cycles consumed.
    int step();

    // Registers & state (public for unit tests / debugging / state snapshots)
    uint8_t  a  = 0;
    uint8_t  x  = 0;
    uint8_t  y  = 0;
    uint8_t  sp = 0xFD;
    uint8_t  p  = kUnused | kIrqDisable;
    uint16_t pc = 0;

    bool waiting = false;
    bool stopped = false;
    uint64_t totalCycles = 0;

private:
    inline uint8_t rd(uint16_t addr) const { return readFn_(addr); }
    inline void    wr(uint16_t addr, uint8_t val) const { writeFn_(addr, val); }
    inline uint16_t rd16(uint16_t addr) const {
        return uint16_t(rd(addr)) | (uint16_t(rd(uint16_t(addr + 1))) << 8);
    }
    inline uint16_t rd16Zp(uint8_t zp) const {
        return uint16_t(rd(zp)) | (uint16_t(rd(uint8_t(zp + 1))) << 8);
    }
    inline void push(uint8_t v) { wr(uint16_t(0x0100u | sp--), v); }
    inline uint8_t pop() { return rd(uint16_t(0x0100u | ++sp)); }

    inline void setZN(uint8_t v) {
        p = uint8_t((p & ~(kZero | kNegative)) | (v == 0 ? kZero : 0) | (v & 0x80u));
    }
    inline void setFlag(uint8_t mask, bool cond) {
        if (cond) p |= mask; else p &= uint8_t(~mask);
    }

    int serviceInterrupt(uint16_t vector, bool isBrk);
    void doAdc(uint8_t val, int& cycles);
    void doSbc(uint8_t val, int& cycles);
    void doCmp(uint8_t reg, uint8_t val);
    int  doBranch(bool cond);

    ReadFn  readFn_;
    WriteFn writeFn_;
    bool    irqLine_    = false;
    bool    nmiPending_ = false;
};

} // namespace pss680
