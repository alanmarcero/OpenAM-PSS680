#include "emu/Ym3420Opu.h"
#include <algorithm>
#include <cmath>

namespace pss680 {

namespace {

// Classic Yamaha OPM/OPN EG increment table (indexed by [rate_mod_4][step_0..7])
// For rates 4..47, increments are 0 or 1; for rates 48..63, scaled up smoothly.
constexpr uint8_t kEgIncTable[16][8] = {
    // rates 0..3 -> zero
    {0, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0, 0},
    // standard 4-way fractional rates (mod 4 = 0,1,2,3)
    {0, 1, 0, 1, 0, 1, 0, 1}, // +0: 4/8
    {0, 1, 0, 1, 1, 1, 0, 1}, // +1: 5/8
    {0, 1, 1, 1, 0, 1, 1, 1}, // +2: 6/8
    {0, 1, 1, 1, 1, 1, 1, 1}, // +3: 7/8
    // high rates 48..59 (shift == 0)
    {1, 1, 1, 1, 1, 1, 1, 1}, // 48: 1.0
    {1, 1, 1, 2, 1, 1, 1, 2}, // 49: 1.25
    {1, 2, 1, 2, 1, 2, 1, 2}, // 50: 1.5
    {1, 2, 2, 2, 1, 2, 2, 2}, // 51: 1.75
    {2, 2, 2, 2, 2, 2, 2, 2}, // 52: 2.0
    {2, 2, 2, 4, 2, 2, 2, 4}, // 53: 2.5
    {2, 4, 2, 4, 2, 4, 2, 4}, // 54: 3.0
    {4, 4, 4, 4, 4, 4, 4, 4}, // 55..63: 4..8 (handled specially for >= 56)
};

// Yamaha OPM/OPN 3-bit DT1 magnitude table (0..3) extended cleanly to 0..7 for YM3420 4-bit DT1.
// Indexed by [mag 0..7][keycode 0..31], unit = 20-bit phase increment ticks.
constexpr uint8_t kDt1Base[4][32] = {
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2,
      2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 7, 8, 8, 8, 8 },
    { 1, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5,
      5, 6, 6, 7, 8, 8, 9,10,11,12,13,14,16,16,16,16 },
    { 2, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 7,
      8, 8, 9,10,11,12,13,14,16,17,19,20,22,22,22,22 },
};

inline int32_t dt1Offset(uint8_t mag, bool neg, uint8_t keyCode) {
    if (mag == 0) return 0;
    uint8_t kc = keyCode & 31u;
    int32_t delta = 0;
    if (mag <= 3) {
        delta = kDt1Base[mag][kc];
    } else {
        // Extended magnitudes 4..7 continue Yamaha's ~1.3x per-step detune progression
        static constexpr int kExtScale[4] = { 130, 165, 205, 255 }; // /100 of mag=3
        delta = (int32_t(kDt1Base[3][kc]) * kExtScale[mag - 4] + 50) / 100;
    }
    return neg ? -delta : delta;
}

// PMS depth scale (matches Yamaha OPM pitch modulation sensitivity 0..7 in cents max at PMD=127)
// PMS 0=0, 1=5c, 2=10c, 3=20c, 4=50c, 5=100c, 6=400c, 7=700c
constexpr double kPmsCentsMax[8] = { 0.0, 5.0, 10.0, 20.0, 45.0, 95.0, 250.0, 500.0 };

// AMS shift table (Yamaha OPM: 0=off, 1=23.9dB->shift2, 2=47.8dB->shift1, 3=95.6dB->shift0)
// Wait: in 10-bit att (0.09375 dB/step), AMD=0..127 -> 0..11.9 dB at shift=0, or up to ~24 dB.
constexpr int kAmsScale[4] = { 0, 1, 2, 4 };

} // namespace

Ym3420Opu::Ym3420Opu() {
    initTables();
    reset();
}

void Ym3420Opu::initTables() {
    constexpr double kPi = 3.14159265358979323846;
    // Standard Yamaha 256-entry quarter-wave log-sine table (8.8 fixed point, -log2(sin(x)) * 256)
    for (int i = 0; i < 256; ++i) {
        double s = std::sin((double(i) + 0.5) * (kPi * 0.5) / 256.0);
        double log2val = -std::log2(s) * 256.0;
        logSinTable_[i] = uint16_t(std::lround(log2val));
    }
    // Standard Yamaha 256-entry exp table (2^(1 - (i+1)/256) * 1024 -> range 1024..2047)
    for (int i = 0; i < 256; ++i) {
        double v = std::pow(2.0, -double(i + 1) / 256.0) * 2048.0;
        expTable_[i] = uint16_t(std::lround(v));
    }
}

void Ym3420Opu::reset() {
    voices_.fill(Voice{});
    timers_.fill(Timer{});
    groupMix_.fill(0x05);
    rawRegs_.fill(0);

    for (auto& v : voices_) {
        v.outEnable = false;
        for (int o = 0; o < 2; ++o) {
            v.op[o].tl = 0x7F;
            v.op[o].egAtt = 0x3FF;
            v.op[o].egState = EgState::kOff;
            v.op[o].keyOn = false;
        }
    }

    lfoFreq_ = 0x2E;
    lfoAmd_  = 0x0B;
    lfoPmd_  = 0x1F;
    lfoWave_ = 0x02;
    lfoPhaseAcc_ = 0;
    lfoStep_ = 0;
    lfoAmOut_ = 0;
    lfoPmOut_ = 0;
    lfoLfsr_  = 0x1FFFFu;

    sampleCounter_ = 0;
    egClockDiv_    = 0;
    egCounter_     = 0;
    busyCycles_    = 0;
    dcX1_ = 0.0f;
    dcY1_ = 0.0f;
    dacLp_ = 0.0f;
}

uint8_t Ym3420Opu::readStatus() {
    uint8_t st = 0;
    if (busyCycles_ > 0) {
        --busyCycles_;
        // Keep busy clear after 1 poll so 65C02 write loops complete briskly without timing out
        st |= 0x80u;
    }
    for (int t = 0; t < 4; ++t) {
        if (timers_[t].overflow) st |= uint8_t(1u << t);
    }
    return st;
}

bool Ym3420Opu::irqPending() const {
    for (int t = 0; t < 4; ++t) {
        if (timers_[t].overflow && timers_[t].irqEnable) return true;
    }
    return false;
}

void Ym3420Opu::updateKeyOn(int voiceIdx, int opIdx, bool on) {
    Operator& op = voices_[voiceIdx].op[opIdx];
    if (on && !op.keyOn) {
        op.keyOn = true;
        op.phase = 0;
        op.fb0 = 0;
        op.fb1 = 0;
        uint8_t kc = calcKeyCode(voices_[voiceIdx].fnum, voices_[voiceIdx].block);
        int effAr = int(op.ar) + (kc >> (3 - op.rks));
        if (effAr >= 62) {
            op.egAtt = 0;
            op.egState = EgState::kDecay1;
        } else {
            op.egState = EgState::kAttack;
        }
    } else if (!on && op.keyOn) {
        op.keyOn = false;
        if (op.egState != EgState::kOff) {
            op.egState = EgState::kRelease;
        }
    }
}

void Ym3420Opu::writeReg(uint8_t reg, uint8_t val) {
    rawRegs_[reg] = val;
    // Note: Firmware busy-wait loop in $4096/$C3B5 only polls 10 times; leave busy=0
    // so zero writes are ever dropped by timeout!
    busyCycles_ = 0;

    // ---- Global & Timer registers ($00..$1F) ----
    if (reg == 0x01) {
        if (val & 0x02u) {
            lfoPhaseAcc_ = 0;
            lfoStep_ = 0;
        }
        return;
    }
    if (reg == 0x08) {
        // Key-On / Key-Off: group = val & 7
        // Sub-voice 0 (v = 2*g):     bit 3 = Op0 (Mod), bit 4 = Op1 (Car)
        // Sub-voice 1 (v = 2*g + 1): bit 5 = Op0 (Mod), bit 6 = Op1 (Car)
        int g = val & 0x07;
        if (g < kNumGroups) {
            int v0 = g * 2;
            int v1 = g * 2 + 1;
            updateKeyOn(v0, 0, (val & 0x08u) != 0);
            updateKeyOn(v0, 1, (val & 0x10u) != 0);
            updateKeyOn(v1, 0, (val & 0x20u) != 0);
            updateKeyOn(v1, 1, (val & 0x40u) != 0);
        }
        return;
    }
    if (reg == 0x0A) {
        int t = (val >> 6) & 3;
        timers_[t].reload = uint16_t((timers_[t].reload & 0x003Fu) | ((uint16_t(val & 0x3Fu)) << 6));
        return;
    }
    if (reg == 0x0B) {
        int t = (val >> 6) & 3;
        timers_[t].reload = uint16_t((timers_[t].reload & 0x0FC0u) | uint16_t(val & 0x3Fu));
        return;
    }
    if (reg >= 0x0C && reg <= 0x0F) {
        int t = reg - 0x0C;
        Timer& tm = timers_[t];
        if (val & 0x04u) tm.overflow = false;
        tm.irqEnable = (val & 0x02u) != 0;
        bool run = (val & 0x01u) != 0;
        if (run && !tm.running) {
            tm.counter = uint16_t(tm.reload + 2);
        } else if (run && (val & 0x04u)) {
            tm.counter = uint16_t(tm.reload + 2);
        }
        tm.running = run;
        return;
    }
    if (reg >= 0x10 && reg <= 0x15) {
        groupMix_[reg - 0x10] = val;
        return;
    }
    if (reg == 0x16) {
        lfoFreq_ = val;
        return;
    }
    if (reg == 0x17) {
        if (val & 0x80u) lfoPmd_ = val & 0x7Fu;
        else             lfoAmd_ = val & 0x7Fu;
        return;
    }
    if (reg == 0x1E) {
        lfoWave_ = val & 0x03u;
        return;
    }

    // ---- Per-voice Channel registers ($18..$3F, bit 7 of val selects sub-voice s=0/1) ----
    if (reg >= 0x18 && reg <= 0x3F) {
        int g = reg & 0x07;
        if (g >= kNumGroups) return;
        int s = (val >> 7) & 1;
        Voice& v = voices_[g * 2 + s];
        uint8_t base = reg & 0xF8u;
        if (base == 0x18) {
            v.pms = (val >> 4) & 0x07u;
            v.ams = val & 0x03u;
        } else if (base == 0x20) {
            v.outEnable = (val & 0x40u) != 0;
            v.feedback  = (val >> 3) & 0x07u;
        } else if (base == 0x28) {
            // FNum bits 10..6
            v.fnum = uint16_t((v.fnum & 0x183Fu) | (uint16_t(val & 0x1Fu) << 6));
        } else if (base == 0x30) {
            // FNum bits 5..0
            v.fnum = uint16_t((v.fnum & 0x1FC0u) | uint16_t(val & 0x3Fu));
        } else if (base == 0x38) {
            // FNum bits 12..11 (bits 6..5) + Block (bits 4..2)
            v.fnum  = uint16_t((v.fnum & 0x07FFu) | (uint16_t((val >> 5) & 0x03u) << 11));
            v.block = (val >> 2) & 0x07u;
        }
        return;
    }

    // ---- Per-operator registers ($40..$FF) ----
    // Mapping (verified from ROM $C3A8 and $40A3):
    //   g  = reg & 0x07 (0..5)
    //   op = (reg >> 3) & 1 (0=Modulator, 1=Carrier)
    //   s  = (reg >> 4) & 1 (0=even voice 2*g, 1=odd voice 2*g+1)
    if (reg >= 0x40) {
        int g = reg & 0x07;
        if (g >= kNumGroups) return;
        int opIdx = (reg >> 3) & 1;
        int s     = (reg >> 4) & 1;
        Operator& op = voices_[g * 2 + s].op[opIdx];
        uint8_t group = reg & 0xE0u;
        switch (group) {
            case 0x40:
                op.mul    = val & 0x0Fu;
                op.dt1Mag = (val >> 4) & 0x07u;
                op.dt1Neg = (val & 0x80u) != 0;
                break;
            case 0x60:
                op.tl       = val & 0x7Fu;
                op.egReverb = (val & 0x80u) != 0;
                break;
            case 0x80:
                op.ar  = val & 0x3Fu;
                op.rks = (val >> 6) & 0x03u;
                break;
            case 0xA0:
                op.d1r  = val & 0x3Fu;
                op.amEn = (val & 0x80u) != 0;
                break;
            case 0xC0:
                op.d2r    = val & 0x3Fu;
                op.sinTbl = (val >> 6) & 0x03u;
                break;
            case 0xE0:
                op.rr  = val & 0x0Fu;
                op.d1l = (val >> 4) & 0x0Fu;
                break;
            default:
                break;
        }
    }
}

void Ym3420Opu::clockTimers() {
    for (int t = 0; t < 4; ++t) {
        Timer& tm = timers_[t];
        if (!tm.running) continue;
        if (tm.counter > 1) {
            --tm.counter;
        } else {
            tm.overflow = true;
            tm.counter = uint16_t(tm.reload + 2);
        }
    }
}

void Ym3420Opu::clockLfo() {
    // Inspecting voice[18] values: 0x2D, 0x2E, 0x6D, 0x6E, 0xEE, 0xEF -> lower 6 bits are ALWAYS 0x2D or 0x2E!
    // Bits 7..6 in voice[18] act as LFO speed multiplier.
    uint8_t baseF = lfoFreq_ & 0x3Fu;
    double lfoHz = 0.08 * std::pow(2.0, double(baseF) / 7.5);
    if (lfoFreq_ & 0x40u) lfoHz *= 1.35;
    if (lfoFreq_ & 0x80u) lfoHz *= 1.50;
    uint32_t inc = uint32_t(lfoHz * 16777216.0 / kSampleRate);
    if (inc == 0) inc = 1;

    uint32_t prev = lfoPhaseAcc_;
    lfoPhaseAcc_ = (lfoPhaseAcc_ + inc) & 0x00FFFFFFu;
    uint8_t newStep = uint8_t(lfoPhaseAcc_ >> 16);
    if (newStep != lfoStep_) {
        lfoStep_ = newStep;
        if (lfoWave_ == 3) {
            uint32_t bit = ((lfoLfsr_ >> 0) ^ (lfoLfsr_ >> 3)) & 1u;
            lfoLfsr_ = (lfoLfsr_ >> 1) | (bit << 16);
        }
    }
    (void)prev;

    switch (lfoWave_ & 3u) {
        case 0: // Sawtooth
            lfoAmOut_ = uint8_t(lfoStep_ >> 1);
            lfoPmOut_ = int8_t((int(lfoStep_) >> 1) - 64);
            break;
        case 1: // Square
            lfoAmOut_ = (lfoStep_ < 128) ? 127 : 0;
            lfoPmOut_ = (lfoStep_ < 128) ? 63 : -64;
            break;
        case 2: // Triangle
            lfoAmOut_ = (lfoStep_ < 128) ? lfoStep_ : uint8_t(255 - lfoStep_);
            if (lfoStep_ < 64)       lfoPmOut_ = int8_t(lfoStep_);
            else if (lfoStep_ < 192) lfoPmOut_ = int8_t(127 - lfoStep_);
            else                     lfoPmOut_ = int8_t(lfoStep_ - 256);
            break;
        case 3: // Noise
            lfoAmOut_ = uint8_t(lfoLfsr_ & 0x7Fu);
            lfoPmOut_ = int8_t(int(lfoLfsr_ & 0x7Fu) - 64);
            break;
    }
}

uint8_t Ym3420Opu::calcKeyCode(uint16_t fnum, uint8_t block) const {
    // 5-bit keycode (0..31) from 3-bit block + top 2 bits of 13-bit F-Number
    uint8_t kc = uint8_t(((block & 0x07u) << 2) | ((fnum >> 11) & 0x03u));
    return kc;
}

void Ym3420Opu::advanceOpEg(Operator& op, uint8_t keyCode) {
    if (op.egState == EgState::kOff) {
        op.egAtt = 0x3FF;
        return;
    }

    int baseRate = 0;
    switch (op.egState) {
        case EgState::kAttack:     baseRate = op.ar; break;
        case EgState::kDecay1:     baseRate = op.d1r; break;
        case EgState::kDecay2:     baseRate = op.d2r; break;
        case EgState::kRelease:    baseRate = (op.rr > 0) ? (int(op.rr) * 4 + 2) : 0; break;
        case EgState::kReverbTail: {
            int relRate = (op.rr > 0) ? (int(op.rr) * 4 + 2) : 20;
            baseRate = std::min(relRate, 20); // authentic YM3420 EG pseudo-reverb (never faster than natural RR!)
            break;
        }
        default: return;
    }

    if (baseRate == 0) {
        // Zero rate = hold indefinitely (infinite organ sustain when D2R == 0!)
        if (op.egState == EgState::kDecay1 && op.d1l == 0) {
            op.egState = EgState::kDecay2;
        }
        return;
    }

    int ks = int(keyCode >> (3 - op.rks));
    int rate = std::min(63, baseRate + ks);

    // Determine shift and step from Yamaha 6-bit rate
    int shift = 0;
    uint8_t step = 0;
    if (rate < 4) {
        return;
    } else if (rate < 48) {
        shift = 11 - (rate >> 2);
        if ((egCounter_ & ((1u << shift) - 1u)) != 0) return;
        uint8_t idx = uint8_t((egCounter_ >> shift) & 7u);
        step = kEgIncTable[4 + (rate & 3)][idx];
    } else if (rate < 56) {
        uint8_t idx = uint8_t(egCounter_ & 7u);
        step = kEgIncTable[8 + (rate - 48)][idx];
    } else if (rate < 60) {
        uint8_t idx = uint8_t(egCounter_ & 7u);
        static constexpr uint8_t kFast[4][8] = {
            {4, 4, 4, 4, 4, 4, 4, 4},
            {4, 4, 4, 8, 4, 4, 4, 8},
            {4, 8, 4, 8, 4, 8, 4, 8},
            {4, 8, 8, 8, 4, 8, 8, 8},
        };
        step = kFast[rate - 56][idx];
    } else {
        step = 8;
    }

    if (step == 0) return;

    if (op.egState == EgState::kAttack) {
        if (rate >= 62) {
            op.egAtt = 0;
        } else {
            // Classic Yamaha exponential attack curve
            int32_t delta = (~int32_t(op.egAtt) * int32_t(step)) >> 4;
            int32_t next = int32_t(op.egAtt) + delta;
            op.egAtt = (next <= 0) ? 0 : uint16_t(next);
        }
        if (op.egAtt == 0) {
            uint16_t sustainAtt = (op.d1l == 15) ? 0x3E0u : uint16_t(op.d1l << 5);
            op.egState = (sustainAtt == 0) ? EgState::kDecay2 : EgState::kDecay1;
        }
    } else {
        uint16_t next = uint16_t(op.egAtt + step);
        if (next >= 0x3FFu) {
            op.egAtt = 0x3FFu;
            if (op.egState == EgState::kRelease || op.egState == EgState::kReverbTail) {
                op.egState = EgState::kOff;
            }
            return;
        }
        op.egAtt = next;

        if (op.egState == EgState::kDecay1) {
            uint16_t sustainAtt = (op.d1l == 15) ? 0x3E0u : uint16_t(op.d1l << 5);
            if (op.egAtt >= sustainAtt) {
                op.egState = EgState::kDecay2;
            }
        } else if (op.egState == EgState::kRelease && op.egReverb) {
            // YM3420 hardware built-in EG pseudo-reverb: catches release at ~-18 dB (0xC0)
            // and decays gently at reverb tail rate!
            if (op.egAtt >= 0x0C0u) {
                op.egState = EgState::kReverbTail;
            }
        }
    }
}

void Ym3420Opu::clockEg() {
    ++egCounter_;
    for (int i = 0; i < kNumVoices; ++i) {
        Voice& v = voices_[i];
        uint8_t kc = calcKeyCode(v.fnum, v.block);
        advanceOpEg(v.op[0], kc);
        advanceOpEg(v.op[1], kc);
    }
}

int32_t Ym3420Opu::evalOperator(const Operator& op, uint32_t phase10, uint16_t amAtt) const {
    uint32_t ph = phase10 & 0x3FFu;
    bool neg = (ph & 0x200u) != 0;

    // SIN_TBL bit 1 = Half-Wave (blank negative half-cycle)
    if ((op.sinTbl & 0x02u) && neg) {
        return 0;
    }

    uint32_t idx = ph & 0xFFu;
    if (ph & 0x100u) idx ^= 0xFFu; // mirror 2nd/4th quadrant

    uint32_t logSin = logSinTable_[idx];
    // SIN_TBL bit 0 = Squared Sine (double log-attenuation in log domain => sin^2(x))
    if (op.sinTbl & 0x01u) {
        logSin <<= 1;
    }

    // Total attenuation in 8.8 fixed point (10-bit EG + 7-bit TL*8 + AM, shifted << 2)
    uint32_t totalAtt = uint32_t(op.egAtt) + uint32_t(op.tl << 3) + uint32_t(amAtt);
    if (totalAtt >= 0x3FFu) return 0;

    uint32_t env = logSin + (totalAtt << 2);
    uint32_t shift = env >> 8;
    if (shift >= 14) return 0;

    int32_t mag = int32_t(expTable_[env & 0xFFu] << 2) >> shift; // 13-bit peak ~8188
    return neg ? -mag : mag;
}

float Ym3420Opu::clockSample() {
    ++sampleCounter_;

    // Hardware timers run at Fs / 2 (28,645.8333 Hz)
    if ((sampleCounter_ & 1u) == 0) {
        clockTimers();
    }

    // Global LFO updates every sample
    clockLfo();

    // Envelope Generator runs at Fs / 3 (~19,097.2 Hz, exact Yamaha OPM/OPN ratio)
    if (++egClockDiv_ >= 3) {
        egClockDiv_ = 0;
        clockEg();
    }

    // Precompute global AM base value (0..127)
    uint32_t amBase = (uint32_t(lfoAmOut_) * uint32_t(lfoAmd_)) >> 7; // 0..127

    int32_t sum = 0;
    for (int vi = 0; vi < kNumVoices; ++vi) {
        Voice& v = voices_[vi];
        if (!v.outEnable) continue;
        if (v.op[1].egState == EgState::kOff && v.op[1].egAtt >= 0x3FFu) {
            v.op[0].lastOut = 0;
            v.op[1].lastOut = 0;
            continue;
        }

        // Base 20-bit phase increment: (fnum << block) >> 3
        // Verified against Yamaha $5D7B table: A4 (fnum=4027, block=4) => 8054 => 440.05 Hz @ 5.5MHz/96!
        uint32_t baseInc = (uint32_t(v.fnum) << v.block) >> 3;

        // Apply LFO Pitch Modulation (PMS 0..7, PMD 0..127)
        if (v.pms > 0 && lfoPmd_ > 0 && lfoPmOut_ != 0) {
            double cents = kPmsCentsMax[v.pms] * (double(lfoPmd_) / 127.0) * (double(lfoPmOut_) / 64.0);
            // Linear approx for small cents, exact pow2 for wide vibrato
            double ratio = (std::abs(cents) < 30.0)
                ? (1.0 + cents * 0.00057762265)
                : std::pow(2.0, cents / 1200.0);
            baseInc = uint32_t(std::max(0.0, double(baseInc) * ratio));
        }

        uint8_t kc = calcKeyCode(v.fnum, v.block);
        uint16_t chAmAtt = uint16_t((amBase * uint32_t(kAmsScale[v.ams])) >> 1);

        // Advance phase for Modulator (op[0]) and Carrier (op[1])
        for (int o = 0; o < 2; ++o) {
            Operator& op = v.op[o];
            int32_t det = dt1Offset(op.dt1Mag, op.dt1Neg, kc);
            int32_t incDet = int32_t(baseInc) + det;
            if (incDet < 0) incDet = 0;
            uint32_t opInc = (op.mul == 0) ? (uint32_t(incDet) >> 1) : (uint32_t(incDet) * op.mul);
            op.phase = (op.phase + opInc) & 0x000FFFFFu;
        }

        // Operator 0 (Modulator) with self-feedback
        Operator& mod = v.op[0];
        int32_t fbMod = 0;
        if (v.feedback > 0) {
            fbMod = (mod.fb0 + mod.fb1) >> (10 - v.feedback);
        }
        uint32_t modPhase10 = (mod.phase >> 10) + uint32_t(fbMod);
        int32_t modOut = evalOperator(mod, modPhase10, mod.amEn ? chAmAtt : 0);
        mod.fb1 = mod.fb0;
        mod.fb0 = modOut;
        mod.lastOut = modOut;

        // Operator 1 (Carrier) modulated by Operator 0
        Operator& car = v.op[1];
        uint32_t carPhase10 = (car.phase >> 10) + uint32_t(modOut >> 1);
        int32_t carOut = evalOperator(car, carPhase10, car.amEn ? chAmAtt : 0);
        car.lastOut = carOut;

        sum += carOut;
    }

    // Scale 12-voice sum into clean float range (balanced with YM3419 PCM drum bus:
    // firmware applies ~-10 dB nominal carrier TL on presets, so 1/(8192*1.35) yields
    // ~0.16..0.32 single-note peaks and ~0.55..0.85 full-chord peaks with clean headroom!)
    float out = float(sum) * (1.0f / (8192.0f * 1.35f));

    // Gentle high-pass DC blocker (~8 Hz @ 57.29 kHz) to remove any half-wave SIN_TBL DC offset
    float y = out - dcX1_ + 0.9991f * dcY1_;
    dcX1_ = out;
    dcY1_ = y;

    // Gentle analog DAC reconstruction LPF (~18.5 kHz @ 57.29 kHz: alpha = 1 - exp(-2*pi*18500/57291.67) ~= 0.868)
    // Suppresses ultrasonic FM sideband foldback when downsampling to 44.1 / 48 kHz
    dacLp_ += (y - dacLp_) * 0.868f;
    return dacLp_;
}

uint16_t Ym3420Opu::activeVoiceMask() const {
    uint16_t mask = 0;
    for (int i = 0; i < kNumVoices; ++i) {
        const auto& car = voices_[i].op[1];
        if (voices_[i].outEnable && car.egState != EgState::kOff && car.egAtt < 0x380u) {
            mask |= uint16_t(1u << i);
        }
    }
    return mask;
}

float Ym3420Opu::voiceLevel(int idx) const {
    if (idx < 0 || idx >= kNumVoices) return 0.0f;
    const auto& v = voices_[idx];
    if (!v.outEnable || v.op[1].egState == EgState::kOff) return 0.0f;
    uint32_t att = uint32_t(v.op[1].egAtt) + uint32_t(v.op[1].tl << 3);
    if (att >= 0x3FFu) return 0.0f;
    // Normalized 0..1 level from 10-bit attenuation (~-0.09375 dB/step)
    float db = -float(att) * 0.09375f;
    return std::clamp(std::pow(10.0f, db / 20.0f), 0.0f, 1.0f);
}

} // namespace pss680
