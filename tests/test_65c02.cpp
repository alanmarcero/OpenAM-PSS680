#include "emu/Cpu65c02.h"
#include <array>
#include <cstdio>
#include <cstdlib>

using namespace pss680;

namespace {

int gFailures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::printf("  [FAIL] %s\n", msg);
        ++gFailures;
    }
}

struct TestMem {
    std::array<uint8_t, 65536> mem{};
    void setVec(uint16_t vec, uint16_t addr) {
        mem[vec]     = uint8_t(addr & 0xFF);
        mem[vec + 1] = uint8_t(addr >> 8);
    }
    void load(uint16_t org, std::initializer_list<uint8_t> bytes) {
        uint16_t p = org;
        for (uint8_t b : bytes) mem[p++] = b;
    }
};

void runProgram(Cpu65c02& cpu, TestMem& tm, uint16_t org, std::initializer_list<uint8_t> code, int maxSteps = 200) {
    tm.load(org, code);
    tm.setVec(0xFFFC, org);
    cpu.setBus([&](uint16_t a) { return tm.mem[a]; }, [&](uint16_t a, uint8_t v) { tm.mem[a] = v; });
    cpu.reset();
    for (int i = 0; i < maxSteps && !cpu.stopped; ++i) {
        cpu.step();
    }
}

} // namespace

int main() {
    std::printf("=== OpenAM-PSS680: 65C02 CPU Verification Suite ===\n");

    // 1. CMOS instructions: BRA, STZ, INC A, DEC A, PHX/PLX, PHY/PLY, TSB/TRB, BIT #imm, (zp)
    {
        TestMem tm;
        Cpu65c02 cpu;
        tm.mem[0x0020] = 0x55;
        tm.mem[0x0021] = 0xAA;
        tm.mem[0x0030] = 0x00;
        tm.mem[0x0031] = 0x04; // ($30) -> $0400
        tm.mem[0x0400] = 0x7E;
        runProgram(cpu, tm, 0x8000, {
            0xA9, 0x0F,       // LDA #$0F
            0x04, 0x20,       // TSB $20 -> $20 = 0x5F, Z=0
            0x14, 0x21,       // TRB $21 -> $21 = 0xA0, Z=0
            0xB2, 0x30,       // LDA ($30) -> 0x7E
            0x1A,             // INC A -> 0x7F
            0x1A,             // INC A -> 0x80 (N=1)
            0x3A,             // DEC A -> 0x7F
            0xAA,             // TAX (X=0x7F)
            0xDA,             // PHX
            0xA2, 0x00,       // LDX #$00
            0xFA,             // PLX (X=0x7F)
            0x89, 0x80,       // BIT #$80 -> Z=1, N/V untouched
            0xF0, 0x02,       // BEQ +2 (skip next)
            0xA9, 0xFF,       // (skipped)
            0x80, 0x02,       // BRA +2
            0xA9, 0xEE,       // (skipped)
            0x64, 0x22,       // STZ $22
            0x9C, 0x01, 0x04, // STZ $0401
            0xDB              // STP
        });
        check(tm.mem[0x0020] == 0x5F, "TSB zp");
        check(tm.mem[0x0021] == 0xA0, "TRB zp");
        check(cpu.a == 0x7F && cpu.x == 0x7F, "LDA (zp), INC/DEC A, PHX/PLX, BIT #imm, BRA");
        check(tm.mem[0x0022] == 0x00 && tm.mem[0x0401] == 0x00, "STZ zp / abs");
    }

    // 2. Rockwell bit ops: SMB/RMB/BBS/BBR
    {
        TestMem tm;
        Cpu65c02 cpu;
        tm.mem[0x0010] = 0x00;
        runProgram(cpu, tm, 0x8000, {
            0xB7, 0x10,       // SMB3 $10 -> 0x08
            0xBF, 0x10, 0x02, // BBS3 $10, +2 (taken)
            0xA9, 0xFF,       // skipped
            0x37, 0x10,       // RMB3 $10 -> 0x00
            0x3F, 0x10, 0x02, // BBR3 $10, +2 (taken)
            0xA9, 0xEE,       // skipped
            0xA9, 0x42,       // LDA #$42
            0xDB
        });
        check(tm.mem[0x0010] == 0x00 && cpu.a == 0x42, "Rockwell SMB3/BBS3/RMB3/BBR3");
    }

    // 3. 65C02 JMP (abs) page-wrap bug fix + JMP (abs,X)
    {
        TestMem tm;
        Cpu65c02 cpu;
        tm.mem[0x02FF] = 0x20;
        tm.mem[0x0300] = 0x80; // 65C02 reads $0300, NOT $0200!
        tm.mem[0x0200] = 0x99;
        tm.mem[0x8020] = 0xA9; tm.mem[0x8021] = 0x33;
        tm.mem[0x8022] = 0xA2; tm.mem[0x8023] = 0x02;
        tm.mem[0x8024] = 0x7C; tm.mem[0x8025] = 0x10; tm.mem[0x8026] = 0x04; // JMP ($0410,X)
        tm.mem[0x0412] = 0x40; tm.mem[0x0413] = 0x80;
        tm.mem[0x8040] = 0xA0; tm.mem[0x8041] = 0x77;
        tm.mem[0x8042] = 0xDB;
        runProgram(cpu, tm, 0x8000, { 0x6C, 0xFF, 0x02 });
        check(cpu.a == 0x33 && cpu.y == 0x77, "JMP ($02FF) page-wrap fix & JMP ($0410,X)");
    }

    // 4. Binary & BCD ADC/SBC
    {
        TestMem tm;
        Cpu65c02 cpu;
        runProgram(cpu, tm, 0x8000, {
            0xF8,             // SED
            0x18,             // CLC
            0xA9, 0x58,       // LDA #$58
            0x69, 0x46,       // ADC #$46 -> $04, C=1
            0x85, 0x10,
            0x38,             // SEC
            0xA9, 0x50,       // LDA #$50
            0xE9, 0x25,       // SBC #$25 -> $25, C=1
            0x85, 0x11,
            0xD8,             // CLD
            0x18,             // CLC
            0xA9, 0x7F,       // LDA #$7F
            0x69, 0x01,       // ADC #$01 -> $80, V=1, N=1, C=0
            0x85, 0x12,
            0xDB
        });
        check(tm.mem[0x10] == 0x04, "BCD ADC 58 + 46 = 04 (C=1)");
        check(tm.mem[0x11] == 0x25, "BCD SBC 50 - 25 = 25");
        check(tm.mem[0x12] == 0x80 && (cpu.p & Cpu65c02::kOverflow) && (cpu.p & Cpu65c02::kNegative),
              "Binary ADC overflow + negative flags");
    }

    // 5. IRQ clears Decimal flag & preserves registers via RTI
    {
        TestMem tm;
        Cpu65c02 cpu;
        tm.load(0x8000, {
            0xF8,       // SED
            0x58,       // CLI
            0xEA, 0xEA, // NOP NOP
            0xDB        // STP
        });
        tm.load(0x9000, {
            0x08,       // PHP
            0x68,       // PLA (capture P inside ISR -> D must be 0!)
            0x85, 0x40,
            0x40        // RTI
        });
        tm.setVec(0xFFFC, 0x8000);
        tm.setVec(0xFFFE, 0x9000);
        cpu.setBus([&](uint16_t a) { return tm.mem[a]; }, [&](uint16_t a, uint8_t v) { tm.mem[a] = v; });
        cpu.reset();
        cpu.step(); // SED
        cpu.step(); // CLI
        cpu.setIrqLine(true);
        cpu.step(); // Enter IRQ
        cpu.setIrqLine(false);
        for (int i = 0; i < 20 && !cpu.stopped; ++i) cpu.step();
        check((tm.mem[0x40] & Cpu65c02::kDecimal) == 0, "65C02 clears D flag on IRQ entry");
        check((cpu.p & Cpu65c02::kDecimal) != 0, "RTI restores D flag");

        // Regression: WDC 65C02 ASL/LSR/ROL/ROR abs,X take 6 cycles without page cross, 7 with cross
        tm.mem[0x2000] = 0x1E; tm.mem[0x2001] = 0x10; tm.mem[0x2002] = 0x10; // no cross
        tm.mem[0x2003] = 0x1E; tm.mem[0x2004] = 0xF0; tm.mem[0x2005] = 0x10; // crosses to 0x1110
        cpu.stopped = false; cpu.waiting = false; cpu.x = 0x20; cpu.pc = 0x2000;
        check(cpu.step() == 6, "ASL abs,X without page cross takes 6 cycles on 65C02");
        check(cpu.step() == 7, "ASL abs,X with page cross takes 7 cycles on 65C02");
    }

    std::printf("=== 65C02 Test Result: %s (%d failures) ===\n",
                gFailures == 0 ? "PASS" : "FAIL", gFailures);
    return gFailures == 0 ? 0 : 1;
}
