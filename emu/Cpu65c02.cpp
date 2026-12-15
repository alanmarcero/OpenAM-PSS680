#include "emu/Cpu65c02.h"

namespace pss680 {

void Cpu65c02::reset() {
    a = 0;
    x = 0;
    y = 0;
    sp = 0xFD;
    p = kUnused | kIrqDisable;
    waiting = false;
    stopped = false;
    irqLine_ = false;
    nmiPending_ = false;
    totalCycles = 0;
    pc = rd16(0xFFFC);
}

int Cpu65c02::serviceInterrupt(uint16_t vector, bool isBrk) {
    push(uint8_t(pc >> 8));
    push(uint8_t(pc & 0xFF));
    uint8_t flags = uint8_t((p | kUnused) & ~kBreak);
    if (isBrk) flags |= kBreak;
    push(flags);
    p |= kIrqDisable;
    p &= uint8_t(~kDecimal); // 65C02 clears Decimal flag on all interrupts/BRK
    pc = rd16(vector);
    waiting = false;
    totalCycles += 7;
    return 7;
}

void Cpu65c02::doAdc(uint8_t val, int& cycles) {
    uint16_t c = (p & kCarry) ? 1u : 0u;
    if (!(p & kDecimal)) {
        uint16_t sum = uint16_t(a) + uint16_t(val) + c;
        bool ovf = (~(a ^ val) & (a ^ uint8_t(sum)) & 0x80u) != 0;
        setFlag(kCarry, sum > 0xFFu);
        setFlag(kOverflow, ovf);
        a = uint8_t(sum);
        setZN(a);
    } else {
        // 65C02 BCD ADC: +1 cycle, N and Z reflect final BCD result
        cycles += 1;
        uint16_t lo = (a & 0x0Fu) + (val & 0x0Fu) + c;
        if (lo > 9u) lo += 6u;
        uint16_t hi = (a >> 4) + (val >> 4) + (lo > 0x0Fu ? 1u : 0u);
        uint8_t binSum = uint8_t((hi << 4) | (lo & 0x0Fu));
        bool ovf = (~(a ^ val) & (a ^ binSum) & 0x80u) != 0;
        setFlag(kOverflow, ovf);
        if (hi > 9u) hi += 6u;
        setFlag(kCarry, hi > 0x0Fu);
        a = uint8_t(((hi & 0x0Fu) << 4) | (lo & 0x0Fu));
        setZN(a);
    }
}

void Cpu65c02::doSbc(uint8_t val, int& cycles) {
    uint16_t borrow = (p & kCarry) ? 0u : 1u;
    if (!(p & kDecimal)) {
        uint16_t inv = val ^ 0xFFu;
        uint16_t sum = uint16_t(a) + inv + (1u - borrow);
        bool ovf = (~(a ^ inv) & (a ^ uint8_t(sum)) & 0x80u) != 0;
        setFlag(kCarry, sum > 0xFFu);
        setFlag(kOverflow, ovf);
        a = uint8_t(sum);
        setZN(a);
    } else {
        // 65C02 BCD SBC: +1 cycle, N and Z reflect final BCD result
        cycles += 1;
        int16_t diffBin = int16_t(a) - int16_t(val) - int16_t(borrow);
        uint8_t binRes = uint8_t(diffBin & 0xFF);
        bool ovf = ((a ^ val) & (a ^ binRes) & 0x80u) != 0;
        setFlag(kOverflow, ovf);
        setFlag(kCarry, diffBin >= 0);

        int16_t lo = int16_t(a & 0x0F) - int16_t(val & 0x0F) - int16_t(borrow);
        int16_t hi = int16_t(a >> 4) - int16_t(val >> 4);
        if (lo < 0) {
            lo -= 6;
            hi -= 1;
        }
        if (hi < 0) {
            hi -= 6;
        }
        a = uint8_t(((hi & 0x0F) << 4) | (lo & 0x0F));
        setZN(a);
    }
}

void Cpu65c02::doCmp(uint8_t reg, uint8_t val) {
    uint16_t diff = uint16_t(reg) - uint16_t(val);
    setFlag(kCarry, reg >= val);
    setZN(uint8_t(diff));
}

int Cpu65c02::doBranch(bool cond) {
    int8_t rel = static_cast<int8_t>(rd(pc++));
    if (!cond) return 2;
    uint16_t oldPc = pc;
    pc = uint16_t(pc + rel);
    return ((oldPc & 0xFF00u) != (pc & 0xFF00u)) ? 4 : 3;
}

int Cpu65c02::step() {
    if (stopped) {
        totalCycles += 2;
        return 2;
    }

    if (nmiPending_) {
        nmiPending_ = false;
        return serviceInterrupt(0xFFFA, false);
    }

    if (irqLine_) {
        if (waiting) waiting = false;
        if (!(p & kIrqDisable)) {
            return serviceInterrupt(0xFFFE, false);
        }
    }

    if (waiting) {
        totalCycles += 2;
        return 2;
    }

    uint8_t op = rd(pc++);
    int cycles = 2;

    // Helpers for addressing modes
    auto imm = [&]() -> uint8_t { return rd(pc++); };
    auto zp  = [&]() -> uint16_t { return rd(pc++); };
    auto zpx = [&]() -> uint16_t { return uint8_t(rd(pc++) + x); };
    auto zpy = [&]() -> uint16_t { return uint8_t(rd(pc++) + y); };
    auto absA = [&]() -> uint16_t {
        uint16_t lo = rd(pc++);
        uint16_t hi = rd(pc++);
        return uint16_t(lo | (hi << 8));
    };
    auto abx = [&](bool pagePenalty) -> uint16_t {
        uint16_t base = absA();
        uint16_t addr = uint16_t(base + x);
        if (pagePenalty && ((base ^ addr) & 0xFF00u)) cycles += 1;
        return addr;
    };
    auto aby = [&](bool pagePenalty) -> uint16_t {
        uint16_t base = absA();
        uint16_t addr = uint16_t(base + y);
        if (pagePenalty && ((base ^ addr) & 0xFF00u)) cycles += 1;
        return addr;
    };
    auto izx = [&]() -> uint16_t {
        uint8_t ptr = uint8_t(rd(pc++) + x);
        return rd16Zp(ptr);
    };
    auto izy = [&](bool pagePenalty) -> uint16_t {
        uint8_t zpAddr = rd(pc++);
        uint16_t base = rd16Zp(zpAddr);
        uint16_t addr = uint16_t(base + y);
        if (pagePenalty && ((base ^ addr) & 0xFF00u)) cycles += 1;
        return addr;
    };
    auto zpi = [&]() -> uint16_t {
        return rd16Zp(rd(pc++));
    };

    // Rockwell bit instructions: RMB0-7 (x7), SMB0-7 (8x+7), BBR0-7 (xF), BBS0-7 (8x+F)
    if ((op & 0x0Fu) == 0x07u) {
        uint8_t bit = (op >> 4) & 0x07u;
        uint8_t addr = rd(pc++);
        uint8_t v = rd(addr);
        if (op & 0x80u) v |= uint8_t(1u << bit);  // SMB
        else            v &= uint8_t(~(1u << bit)); // RMB
        wr(addr, v);
        cycles = 5;
        totalCycles += cycles;
        return cycles;
    }
    if ((op & 0x0Fu) == 0x0Fu) {
        uint8_t bit = (op >> 4) & 0x07u;
        uint8_t addr = rd(pc++);
        int8_t  rel  = static_cast<int8_t>(rd(pc++));
        uint8_t v = rd(addr);
        bool set = (v & uint8_t(1u << bit)) != 0;
        bool take = (op & 0x80u) ? set : !set; // BBS : BBR
        cycles = 5;
        if (take) {
            uint16_t oldPc = pc;
            pc = uint16_t(pc + rel);
            cycles += ((oldPc & 0xFF00u) != (pc & 0xFF00u)) ? 2 : 1;
        }
        totalCycles += cycles;
        return cycles;
    }

    switch (op) {
        // ---- Control & Interrupts ----
        case 0x00: pc++; return serviceInterrupt(0xFFFE, true); // BRK #imm
        case 0x40: { // RTI
            p = uint8_t((pop() & ~kBreak) | kUnused);
            uint16_t lo = pop();
            uint16_t hi = pop();
            pc = uint16_t(lo | (hi << 8));
            cycles = 6;
        } break;
        case 0x60: { // RTS
            uint16_t lo = pop();
            uint16_t hi = pop();
            pc = uint16_t((lo | (hi << 8)) + 1);
            cycles = 6;
        } break;
        case 0x20: { // JSR abs
            uint16_t target = absA();
            uint16_t ret = uint16_t(pc - 1);
            push(uint8_t(ret >> 8));
            push(uint8_t(ret & 0xFF));
            pc = target;
            cycles = 6;
        } break;
        case 0x4C: pc = absA(); cycles = 3; break; // JMP abs
        case 0x6C: pc = rd16(absA()); cycles = 6; break; // JMP (abs) - 65C02 fixed wrap
        case 0x7C: pc = rd16(uint16_t(absA() + x)); cycles = 6; break; // JMP (abs,X)
        case 0xCB: waiting = true; cycles = 3; break; // WAI
        case 0xDB: stopped = true; cycles = 3; break; // STP

        // ---- Branches ----
        case 0x10: cycles = doBranch(!(p & kNegative)); break; // BPL
        case 0x30: cycles = doBranch( (p & kNegative) != 0); break; // BMI
        case 0x50: cycles = doBranch(!(p & kOverflow)); break; // BVC
        case 0x70: cycles = doBranch( (p & kOverflow) != 0); break; // BVS
        case 0x80: cycles = doBranch(true); break; // BRA (65C02)
        case 0x90: cycles = doBranch(!(p & kCarry)); break; // BCC
        case 0xB0: cycles = doBranch( (p & kCarry) != 0); break; // BCS
        case 0xD0: cycles = doBranch(!(p & kZero)); break; // BNE
        case 0xF0: cycles = doBranch( (p & kZero) != 0); break; // BEQ

        // ---- Stack ----
        case 0x08: push(uint8_t(p | kBreak | kUnused)); cycles = 3; break; // PHP
        case 0x28: p = uint8_t((pop() & ~kBreak) | kUnused); cycles = 4; break; // PLP
        case 0x48: push(a); cycles = 3; break; // PHA
        case 0x68: a = pop(); setZN(a); cycles = 4; break; // PLA
        case 0xDA: push(x); cycles = 3; break; // PHX
        case 0xFA: x = pop(); setZN(x); cycles = 4; break; // PLX
        case 0x5A: push(y); cycles = 3; break; // PHY
        case 0x7A: y = pop(); setZN(y); cycles = 4; break; // PLY

        // ---- Flags ----
        case 0x18: p &= uint8_t(~kCarry); cycles = 2; break;      // CLC
        case 0x38: p |= kCarry; cycles = 2; break;                // SEC
        case 0x58: p &= uint8_t(~kIrqDisable); cycles = 2; break; // CLI
        case 0x78: p |= kIrqDisable; cycles = 2; break;           // SEI
        case 0xB8: p &= uint8_t(~kOverflow); cycles = 2; break;   // CLV
        case 0xD8: p &= uint8_t(~kDecimal); cycles = 2; break;    // CLD
        case 0xF8: p |= kDecimal; cycles = 2; break;              // SED

        // ---- Transfers ----
        case 0xAA: x = a; setZN(x); cycles = 2; break; // TAX
        case 0x8A: a = x; setZN(a); cycles = 2; break; // TXA
        case 0xA8: y = a; setZN(y); cycles = 2; break; // TAY
        case 0x98: a = y; setZN(a); cycles = 2; break; // TYA
        case 0xBA: x = sp; setZN(x); cycles = 2; break; // TSX
        case 0x9A: sp = x; cycles = 2; break; // TXS

        // ---- Loads ----
        case 0xA9: a = imm(); setZN(a); cycles = 2; break;
        case 0xA5: a = rd(zp()); setZN(a); cycles = 3; break;
        case 0xB5: a = rd(zpx()); setZN(a); cycles = 4; break;
        case 0xAD: a = rd(absA()); setZN(a); cycles = 4; break;
        case 0xBD: cycles = 4; a = rd(abx(true)); setZN(a); break;
        case 0xB9: cycles = 4; a = rd(aby(true)); setZN(a); break;
        case 0xA1: a = rd(izx()); setZN(a); cycles = 6; break;
        case 0xB1: cycles = 5; a = rd(izy(true)); setZN(a); break;
        case 0xB2: a = rd(zpi()); setZN(a); cycles = 5; break;

        case 0xA2: x = imm(); setZN(x); cycles = 2; break;
        case 0xA6: x = rd(zp()); setZN(x); cycles = 3; break;
        case 0xB6: x = rd(zpy()); setZN(x); cycles = 4; break;
        case 0xAE: x = rd(absA()); setZN(x); cycles = 4; break;
        case 0xBE: cycles = 4; x = rd(aby(true)); setZN(x); break;

        case 0xA0: y = imm(); setZN(y); cycles = 2; break;
        case 0xA4: y = rd(zp()); setZN(y); cycles = 3; break;
        case 0xB4: y = rd(zpx()); setZN(y); cycles = 4; break;
        case 0xAC: y = rd(absA()); setZN(y); cycles = 4; break;
        case 0xBC: cycles = 4; y = rd(abx(true)); setZN(y); break;

        // ---- Stores ----
        case 0x85: wr(zp(), a); cycles = 3; break;
        case 0x95: wr(zpx(), a); cycles = 4; break;
        case 0x8D: wr(absA(), a); cycles = 4; break;
        case 0x9D: wr(abx(false), a); cycles = 5; break;
        case 0x99: wr(aby(false), a); cycles = 5; break;
        case 0x81: wr(izx(), a); cycles = 6; break;
        case 0x91: wr(izy(false), a); cycles = 6; break;
        case 0x92: wr(zpi(), a); cycles = 5; break;

        case 0x86: wr(zp(), x); cycles = 3; break;
        case 0x96: wr(zpy(), x); cycles = 4; break;
        case 0x8E: wr(absA(), x); cycles = 4; break;

        case 0x84: wr(zp(), y); cycles = 3; break;
        case 0x94: wr(zpx(), y); cycles = 4; break;
        case 0x8C: wr(absA(), y); cycles = 4; break;

        // STZ (65C02)
        case 0x64: wr(zp(), 0); cycles = 3; break;
        case 0x74: wr(zpx(), 0); cycles = 4; break;
        case 0x9C: wr(absA(), 0); cycles = 4; break;
        case 0x9E: wr(abx(false), 0); cycles = 5; break;

        // ---- Logic: ORA ----
        case 0x09: a |= imm(); setZN(a); cycles = 2; break;
        case 0x05: a |= rd(zp()); setZN(a); cycles = 3; break;
        case 0x15: a |= rd(zpx()); setZN(a); cycles = 4; break;
        case 0x0D: a |= rd(absA()); setZN(a); cycles = 4; break;
        case 0x1D: cycles = 4; a |= rd(abx(true)); setZN(a); break;
        case 0x19: cycles = 4; a |= rd(aby(true)); setZN(a); break;
        case 0x01: a |= rd(izx()); setZN(a); cycles = 6; break;
        case 0x11: cycles = 5; a |= rd(izy(true)); setZN(a); break;
        case 0x12: a |= rd(zpi()); setZN(a); cycles = 5; break;

        // ---- Logic: AND ----
        case 0x29: a &= imm(); setZN(a); cycles = 2; break;
        case 0x25: a &= rd(zp()); setZN(a); cycles = 3; break;
        case 0x35: a &= rd(zpx()); setZN(a); cycles = 4; break;
        case 0x2D: a &= rd(absA()); setZN(a); cycles = 4; break;
        case 0x3D: cycles = 4; a &= rd(abx(true)); setZN(a); break;
        case 0x39: cycles = 4; a &= rd(aby(true)); setZN(a); break;
        case 0x21: a &= rd(izx()); setZN(a); cycles = 6; break;
        case 0x31: cycles = 5; a &= rd(izy(true)); setZN(a); break;
        case 0x32: a &= rd(zpi()); setZN(a); cycles = 5; break;

        // ---- Logic: EOR ----
        case 0x49: a ^= imm(); setZN(a); cycles = 2; break;
        case 0x45: a ^= rd(zp()); setZN(a); cycles = 3; break;
        case 0x55: a ^= rd(zpx()); setZN(a); cycles = 4; break;
        case 0x4D: a ^= rd(absA()); setZN(a); cycles = 4; break;
        case 0x5D: cycles = 4; a ^= rd(abx(true)); setZN(a); break;
        case 0x59: cycles = 4; a ^= rd(aby(true)); setZN(a); break;
        case 0x41: a ^= rd(izx()); setZN(a); cycles = 6; break;
        case 0x51: cycles = 5; a ^= rd(izy(true)); setZN(a); break;
        case 0x52: a ^= rd(zpi()); setZN(a); cycles = 5; break;

        // ---- BIT / TSB / TRB ----
        case 0x89: { // BIT #imm (65C02: ONLY affects Z, NOT N or V!)
            uint8_t v = imm();
            setFlag(kZero, (a & v) == 0);
            cycles = 2;
        } break;
        case 0x24: { uint8_t v = rd(zp()); setFlag(kZero, (a & v) == 0); setFlag(kOverflow, (v & 0x40) != 0); setFlag(kNegative, (v & 0x80) != 0); cycles = 3; } break;
        case 0x34: { uint8_t v = rd(zpx()); setFlag(kZero, (a & v) == 0); setFlag(kOverflow, (v & 0x40) != 0); setFlag(kNegative, (v & 0x80) != 0); cycles = 4; } break;
        case 0x2C: { uint8_t v = rd(absA()); setFlag(kZero, (a & v) == 0); setFlag(kOverflow, (v & 0x40) != 0); setFlag(kNegative, (v & 0x80) != 0); cycles = 4; } break;
        case 0x3C: { cycles = 4; uint8_t v = rd(abx(true)); setFlag(kZero, (a & v) == 0); setFlag(kOverflow, (v & 0x40) != 0); setFlag(kNegative, (v & 0x80) != 0); } break;

        case 0x04: { uint16_t ad = zp(); uint8_t v = rd(ad); setFlag(kZero, (a & v) == 0); wr(ad, uint8_t(v | a)); cycles = 5; } break; // TSB zp
        case 0x0C: { uint16_t ad = absA(); uint8_t v = rd(ad); setFlag(kZero, (a & v) == 0); wr(ad, uint8_t(v | a)); cycles = 6; } break; // TSB abs
        case 0x14: { uint16_t ad = zp(); uint8_t v = rd(ad); setFlag(kZero, (a & v) == 0); wr(ad, uint8_t(v & ~a)); cycles = 5; } break; // TRB zp
        case 0x1C: { uint16_t ad = absA(); uint8_t v = rd(ad); setFlag(kZero, (a & v) == 0); wr(ad, uint8_t(v & ~a)); cycles = 6; } break; // TRB abs

        // ---- Arithmetic: ADC ----
        case 0x69: cycles = 2; doAdc(imm(), cycles); break;
        case 0x65: cycles = 3; doAdc(rd(zp()), cycles); break;
        case 0x75: cycles = 4; doAdc(rd(zpx()), cycles); break;
        case 0x6D: cycles = 4; doAdc(rd(absA()), cycles); break;
        case 0x7D: cycles = 4; doAdc(rd(abx(true)), cycles); break;
        case 0x79: cycles = 4; doAdc(rd(aby(true)), cycles); break;
        case 0x61: cycles = 6; doAdc(rd(izx()), cycles); break;
        case 0x71: cycles = 5; doAdc(rd(izy(true)), cycles); break;
        case 0x72: cycles = 5; doAdc(rd(zpi()), cycles); break;

        // ---- Arithmetic: SBC ----
        case 0xE9: cycles = 2; doSbc(imm(), cycles); break;
        case 0xE5: cycles = 3; doSbc(rd(zp()), cycles); break;
        case 0xF5: cycles = 4; doSbc(rd(zpx()), cycles); break;
        case 0xED: cycles = 4; doSbc(rd(absA()), cycles); break;
        case 0xFD: cycles = 4; doSbc(rd(abx(true)), cycles); break;
        case 0xF9: cycles = 4; doSbc(rd(aby(true)), cycles); break;
        case 0xE1: cycles = 6; doSbc(rd(izx()), cycles); break;
        case 0xF1: cycles = 5; doSbc(rd(izy(true)), cycles); break;
        case 0xF2: cycles = 5; doSbc(rd(zpi()), cycles); break;

        // ---- Compare: CMP / CPX / CPY ----
        case 0xC9: doCmp(a, imm()); cycles = 2; break;
        case 0xC5: doCmp(a, rd(zp())); cycles = 3; break;
        case 0xD5: doCmp(a, rd(zpx())); cycles = 4; break;
        case 0xCD: doCmp(a, rd(absA())); cycles = 4; break;
        case 0xDD: cycles = 4; doCmp(a, rd(abx(true))); break;
        case 0xD9: cycles = 4; doCmp(a, rd(aby(true))); break;
        case 0xC1: doCmp(a, rd(izx())); cycles = 6; break;
        case 0xD1: cycles = 5; doCmp(a, rd(izy(true))); break;
        case 0xD2: doCmp(a, rd(zpi())); cycles = 5; break;

        case 0xE0: doCmp(x, imm()); cycles = 2; break;
        case 0xE4: doCmp(x, rd(zp())); cycles = 3; break;
        case 0xEC: doCmp(x, rd(absA())); cycles = 4; break;

        case 0xC0: doCmp(y, imm()); cycles = 2; break;
        case 0xC4: doCmp(y, rd(zp())); cycles = 3; break;
        case 0xCC: doCmp(y, rd(absA())); cycles = 4; break;

        // ---- INC / DEC ----
        case 0x1A: a++; setZN(a); cycles = 2; break; // INC A (65C02)
        case 0x3A: a--; setZN(a); cycles = 2; break; // DEC A (65C02)
        case 0xE8: x++; setZN(x); cycles = 2; break; // INX
        case 0xCA: x--; setZN(x); cycles = 2; break; // DEX
        case 0xC8: y++; setZN(y); cycles = 2; break; // INY
        case 0x88: y--; setZN(y); cycles = 2; break; // DEY

        case 0xE6: { uint16_t ad = zp(); uint8_t v = uint8_t(rd(ad) + 1); wr(ad, v); setZN(v); cycles = 5; } break;
        case 0xF6: { uint16_t ad = zpx(); uint8_t v = uint8_t(rd(ad) + 1); wr(ad, v); setZN(v); cycles = 6; } break;
        case 0xEE: { uint16_t ad = absA(); uint8_t v = uint8_t(rd(ad) + 1); wr(ad, v); setZN(v); cycles = 6; } break;
        case 0xFE: { uint16_t ad = abx(false); uint8_t v = uint8_t(rd(ad) + 1); wr(ad, v); setZN(v); cycles = 7; } break;

        case 0xC6: { uint16_t ad = zp(); uint8_t v = uint8_t(rd(ad) - 1); wr(ad, v); setZN(v); cycles = 5; } break;
        case 0xD6: { uint16_t ad = zpx(); uint8_t v = uint8_t(rd(ad) - 1); wr(ad, v); setZN(v); cycles = 6; } break;
        case 0xCE: { uint16_t ad = absA(); uint8_t v = uint8_t(rd(ad) - 1); wr(ad, v); setZN(v); cycles = 6; } break;
        case 0xDE: { uint16_t ad = abx(false); uint8_t v = uint8_t(rd(ad) - 1); wr(ad, v); setZN(v); cycles = 7; } break;

        // ---- Shifts & Rotates ----
        case 0x0A: setFlag(kCarry, (a & 0x80u) != 0); a <<= 1; setZN(a); cycles = 2; break;
        case 0x06: { uint16_t ad = zp(); uint8_t v = rd(ad); setFlag(kCarry, (v & 0x80u) != 0); v <<= 1; wr(ad, v); setZN(v); cycles = 5; } break;
        case 0x16: { uint16_t ad = zpx(); uint8_t v = rd(ad); setFlag(kCarry, (v & 0x80u) != 0); v <<= 1; wr(ad, v); setZN(v); cycles = 6; } break;
        case 0x0E: { uint16_t ad = absA(); uint8_t v = rd(ad); setFlag(kCarry, (v & 0x80u) != 0); v <<= 1; wr(ad, v); setZN(v); cycles = 6; } break;
        case 0x1E: { uint16_t ad = abx(false); uint8_t v = rd(ad); setFlag(kCarry, (v & 0x80u) != 0); v <<= 1; wr(ad, v); setZN(v); cycles = 6; } break;

        case 0x4A: setFlag(kCarry, (a & 0x01u) != 0); a >>= 1; setZN(a); cycles = 2; break;
        case 0x46: { uint16_t ad = zp(); uint8_t v = rd(ad); setFlag(kCarry, (v & 0x01u) != 0); v >>= 1; wr(ad, v); setZN(v); cycles = 5; } break;
        case 0x56: { uint16_t ad = zpx(); uint8_t v = rd(ad); setFlag(kCarry, (v & 0x01u) != 0); v >>= 1; wr(ad, v); setZN(v); cycles = 6; } break;
        case 0x4E: { uint16_t ad = absA(); uint8_t v = rd(ad); setFlag(kCarry, (v & 0x01u) != 0); v >>= 1; wr(ad, v); setZN(v); cycles = 6; } break;
        case 0x5E: { uint16_t ad = abx(false); uint8_t v = rd(ad); setFlag(kCarry, (v & 0x01u) != 0); v >>= 1; wr(ad, v); setZN(v); cycles = 6; } break;

        case 0x2A: { uint8_t c = (p & kCarry) ? 1u : 0u; setFlag(kCarry, (a & 0x80u) != 0); a = uint8_t((a << 1) | c); setZN(a); cycles = 2; } break;
        case 0x26: { uint16_t ad = zp(); uint8_t v = rd(ad); uint8_t c = (p & kCarry) ? 1u : 0u; setFlag(kCarry, (v & 0x80u) != 0); v = uint8_t((v << 1) | c); wr(ad, v); setZN(v); cycles = 5; } break;
        case 0x36: { uint16_t ad = zpx(); uint8_t v = rd(ad); uint8_t c = (p & kCarry) ? 1u : 0u; setFlag(kCarry, (v & 0x80u) != 0); v = uint8_t((v << 1) | c); wr(ad, v); setZN(v); cycles = 6; } break;
        case 0x2E: { uint16_t ad = absA(); uint8_t v = rd(ad); uint8_t c = (p & kCarry) ? 1u : 0u; setFlag(kCarry, (v & 0x80u) != 0); v = uint8_t((v << 1) | c); wr(ad, v); setZN(v); cycles = 6; } break;
        case 0x3E: { uint16_t ad = abx(false); uint8_t v = rd(ad); uint8_t c = (p & kCarry) ? 1u : 0u; setFlag(kCarry, (v & 0x80u) != 0); v = uint8_t((v << 1) | c); wr(ad, v); setZN(v); cycles = 6; } break;

        case 0x6A: { uint8_t c = (p & kCarry) ? 0x80u : 0u; setFlag(kCarry, (a & 0x01u) != 0); a = uint8_t((a >> 1) | c); setZN(a); cycles = 2; } break;
        case 0x66: { uint16_t ad = zp(); uint8_t v = rd(ad); uint8_t c = (p & kCarry) ? 0x80u : 0u; setFlag(kCarry, (v & 0x01u) != 0); v = uint8_t((v >> 1) | c); wr(ad, v); setZN(v); cycles = 5; } break;
        case 0x76: { uint16_t ad = zpx(); uint8_t v = rd(ad); uint8_t c = (p & kCarry) ? 0x80u : 0u; setFlag(kCarry, (v & 0x01u) != 0); v = uint8_t((v >> 1) | c); wr(ad, v); setZN(v); cycles = 6; } break;
        case 0x6E: { uint16_t ad = absA(); uint8_t v = rd(ad); uint8_t c = (p & kCarry) ? 0x80u : 0u; setFlag(kCarry, (v & 0x01u) != 0); v = uint8_t((v >> 1) | c); wr(ad, v); setZN(v); cycles = 6; } break;
        case 0x7E: { uint16_t ad = abx(false); uint8_t v = rd(ad); uint8_t c = (p & kCarry) ? 0x80u : 0u; setFlag(kCarry, (v & 0x01u) != 0); v = uint8_t((v >> 1) | c); wr(ad, v); setZN(v); cycles = 6; } break;

        // ---- NOPs (standard + defined 65C02 multi-byte undefined NOP lengths) ----
        case 0xEA: cycles = 2; break;
        case 0x02: case 0x22: case 0x42: case 0x62:
        case 0x82: case 0xC2: case 0xE2:
            pc++; cycles = 2; break;
        case 0x44: pc++; cycles = 3; break;
        case 0x54: case 0xD4: case 0xF4: pc++; cycles = 4; break;
        case 0x5C: pc += 2; cycles = 8; break;
        case 0xDC: case 0xFC: pc += 2; cycles = 4; break;
        default:
            // All remaining undefined 65C02 opcodes (x3, xB, etc.) are 1-byte 1-cycle NOPs
            cycles = 1;
            break;
    }

    totalCycles += cycles;
    return cycles;
}

} // namespace pss680
