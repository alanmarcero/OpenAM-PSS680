#include "emu/Ym3420Opu.h"
#include <algorithm>
#include <cmath>

namespace pss680 {

namespace {

constexpr uint8_t kEgIncTable[16][8] = {
    {0, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 1, 0, 0, 0, 0},
    {0, 0, 0, 1, 0, 0, 0, 1},
    {0, 1, 0, 1, 0, 0, 0, 1},
    {0, 1, 0, 1, 0, 1, 0, 1},
    {0, 1, 0, 1, 1, 1, 0, 1},
    {0, 1, 1, 1, 0, 1, 1, 1},
    {0, 1, 1, 1, 1, 1, 1, 1},
    {1, 1, 1, 1, 1, 1, 1, 1},
    {1, 1, 1, 2, 1, 1, 1, 2},
    {1, 2, 1, 2, 1, 2, 1, 2},
    {1, 2, 2, 2, 1, 2, 2, 2},
    {2, 2, 2, 2, 2, 2, 2, 2},
    {2, 2, 2, 4, 2, 2, 2, 4},
    {2, 4, 2, 4, 2, 4, 2, 4},
    {2, 4, 4, 4, 2, 4, 4, 4},
};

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
    if (mag == 0)
        return 0;
    const uint8_t kc = keyCode & 31u;
    int32_t delta = kDt1Base[std::min<uint8_t>(mag, 3)][kc];
    if (mag > 3) {
        static constexpr int kExtScale[4] = { 130, 165, 205, 255 };
        delta = (int32_t(kDt1Base[3][kc]) * kExtScale[mag - 4] + 50) / 100;
    }
    return neg ? -delta : delta;
}

constexpr double kPmsCentsMax[8] = { 0.0, 5.0, 10.0, 20.0, 45.0, 95.0, 250.0, 500.0 };
constexpr int kAmsScale[4] = { 0, 1, 2, 4 };

uint8_t egStepForRate(int rate, uint32_t egCounter) {
    if (rate < 2)
        return 0;
    if (rate < 4) {
        if ((egCounter & ((1u << 11) - 1u)) != 0)
            return 0;
        const uint8_t idx = uint8_t((egCounter >> 11) & 7u);
        return kEgIncTable[4 + (rate & 1)][idx];
    }
    if (rate < 48) {
        const int shift = 11 - (rate >> 2);
        if ((egCounter & ((1u << shift) - 1u)) != 0)
            return 0;
        const uint8_t idx = uint8_t((egCounter >> shift) & 7u);
        return kEgIncTable[4 + (rate & 3)][idx];
    }
    if (rate < 56) {
        const uint8_t idx = uint8_t(egCounter & 7u);
        return kEgIncTable[8 + (rate - 48)][idx];
    }
    if (rate < 60) {
        static constexpr uint8_t kFast[4][8] = {
            {4, 4, 4, 4, 4, 4, 4, 4},
            {4, 4, 4, 8, 4, 4, 4, 8},
            {4, 8, 4, 8, 4, 8, 4, 8},
            {4, 8, 8, 8, 4, 8, 8, 8},
        };
        const uint8_t idx = uint8_t(egCounter & 7u);
        return kFast[rate - 56][idx];
    }
    return 8;
}

int8_t trianglePmFromStep(uint8_t step) {
    if (step < 64)
        return int8_t(step);
    if (step < 192)
        return int8_t(127 - step);
    return int8_t(int(step) - 256);
}

} // namespace

Ym3420Opu::Ym3420Opu() {
    initTables();
    reset();
}

void Ym3420Opu::initTables() {
    constexpr double kPi = 3.14159265358979323846;
    for (int i = 0; i < 256; ++i) {
        const double s = std::sin((double(i) + 0.5) * (kPi * 0.5) / 256.0);
        const double log2val = -std::log2(s) * 256.0;
        logSinTable_[static_cast<size_t>(i)] = uint16_t(std::lround(log2val));
    }
    for (int i = 0; i < 256; ++i) {
        const double v = std::pow(2.0, -double(i + 1) / 256.0) * 2048.0;
        expTable_[static_cast<size_t>(i)] = uint16_t(std::lround(v));
    }
}

void Ym3420Opu::updateLfoInc() {
    // Precompute phase increment on register write to avoid per-sample std::pow().
    const uint8_t baseF = lfoFreq_ & 0x3Fu;
    double lfoHz = 0.08 * std::pow(2.0, double(baseF) / 7.5);
    if ((lfoFreq_ & 0x40u) != 0)
        lfoHz *= 1.35;
    if ((lfoFreq_ & 0x80u) != 0)
        lfoHz *= 1.50;
    const uint32_t inc = uint32_t(lfoHz * 16777216.0 / kSampleRate);
    lfoInc_ = (inc == 0) ? 1u : inc;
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
    updateLfoInc();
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

void Ym3420Opu::allKeysOff(bool immediateSilence) {
    if (immediateSilence) {
        dcX1_ = 0.0f;
        dcY1_ = 0.0f;
        dacLp_ = 0.0f;
    }
    for (auto& v : voices_) {
        for (int o = 0; o < 2; ++o) {
            v.op[o].keyOn = false;
            if (immediateSilence) {
                v.op[o].egAtt = 0x3FF;
                v.op[o].egState = EgState::kOff;
                v.op[o].fb0 = 0;
                v.op[o].fb1 = 0;
                v.op[o].lastOut = 0;
                continue;
            }
            if (v.op[o].egState != EgState::kOff)
                v.op[o].egState = (v.op[o].egReverb && v.op[o].egAtt >= 0x0C0u) ? EgState::kReverbTail : EgState::kRelease;
        }
    }
}

uint8_t Ym3420Opu::readStatus() {
    uint8_t st = 0;
    if (busyCycles_ > 0) {
        --busyCycles_;
        st |= 0x80u;
    }
    for (int t = 0; t < 4; ++t) {
        if (timers_[static_cast<size_t>(t)].overflow)
            st |= uint8_t(1u << t);
    }
    return st;
}

bool Ym3420Opu::irqPending() const {
    for (int t = 0; t < 4; ++t) {
        const auto& tm = timers_[static_cast<size_t>(t)];
        if (tm.overflow && tm.irqEnable)
            return true;
    }
    return false;
}

void Ym3420Opu::updateKeyOn(int voiceIdx, int opIdx, bool on) {
    Operator& op = voices_[static_cast<size_t>(voiceIdx)].op[opIdx];
    if (on && !op.keyOn) {
        op.keyOn = true;
        op.phase = 0;
        op.fb0 = 0;
        op.fb1 = 0;
        const auto& v = voices_[static_cast<size_t>(voiceIdx)];
        const uint8_t kc = calcKeyCode(v.fnum, v.block);
        if (op.ar == 0) {
            op.egState = EgState::kOff;
            return;
        }
        const int effAr = int(op.ar) + (kc >> (3 - op.rks));
        if (effAr >= 62) {
            op.egAtt = 0;
            op.egState = (op.d1l == 0) ? EgState::kDecay2 : EgState::kDecay1;
            return;
        }
        op.egState = EgState::kAttack;
        return;
    }
    if (!on && op.keyOn) {
        op.keyOn = false;
        if (op.egState != EgState::kOff)
            op.egState = (op.egReverb && op.egAtt >= 0x0C0u) ? EgState::kReverbTail : EgState::kRelease;
    }
}

void Ym3420Opu::writeReg(uint8_t reg, uint8_t val) {
    rawRegs_[reg] = val;
    // Keep busy flag clear because ROM write loops only poll 10 times.
    busyCycles_ = 0;

    if (reg == 0x01) {
        if ((val & 0x02u) != 0) {
            lfoPhaseAcc_ = 0;
            lfoStep_ = 0;
        }
        return;
    }
    if (reg == 0x08) {
        const int g = val & 0x07;
        if (g >= kNumGroups)
            return;
        const int v0 = g * 2;
        const int v1 = g * 2 + 1;
        updateKeyOn(v0, 0, (val & 0x08u) != 0);
        updateKeyOn(v0, 1, (val & 0x10u) != 0);
        updateKeyOn(v1, 0, (val & 0x20u) != 0);
        updateKeyOn(v1, 1, (val & 0x40u) != 0);
        return;
    }
    if (reg == 0x0A) {
        const size_t t = size_t((val >> 6) & 3);
        timers_[t].reload = uint16_t((timers_[t].reload & 0x003Fu) | ((uint16_t(val & 0x3Fu)) << 6));
        return;
    }
    if (reg == 0x0B) {
        const size_t t = size_t((val >> 6) & 3);
        timers_[t].reload = uint16_t((timers_[t].reload & 0x0FC0u) | uint16_t(val & 0x3Fu));
        return;
    }
    if (reg >= 0x0C && reg <= 0x0F) {
        Timer& tm = timers_[size_t(reg - 0x0C)];
        if ((val & 0x04u) != 0)
            tm.overflow = false;
        tm.irqEnable = (val & 0x02u) != 0;
        const bool run = (val & 0x01u) != 0;
        if (run && (!tm.running || (val & 0x04u) != 0))
            tm.counter = uint16_t(tm.reload + 2);
        tm.running = run;
        return;
    }
    if (reg >= 0x10 && reg <= 0x15) {
        groupMix_[size_t(reg - 0x10)] = val;
        return;
    }
    if (reg == 0x16) {
        lfoFreq_ = val;
        updateLfoInc();
        return;
    }
    if (reg == 0x17) {
        if ((val & 0x80u) != 0) {
            lfoPmd_ = val & 0x7Fu;
            return;
        }
        lfoAmd_ = val & 0x7Fu;
        return;
    }
    if (reg == 0x1E) {
        lfoWave_ = val & 0x03u;
        return;
    }

    if (reg >= 0x18 && reg <= 0x3F) {
        const int g = reg & 0x07;
        if (g >= kNumGroups)
            return;
        const int s = (val >> 7) & 1;
        Voice& v = voices_[size_t(g * 2 + s)];
        switch (reg & 0xF8u) {
            case 0x18:
                v.pms = (val >> 4) & 0x07u;
                v.ams = val & 0x03u;
                return;
            case 0x20:
                v.outEnable = (val & 0x40u) != 0;
                v.feedback  = (val >> 3) & 0x07u;
                return;
            case 0x28:
                v.fnum = uint16_t((v.fnum & 0x183Fu) | (uint16_t(val & 0x1Fu) << 6));
                return;
            case 0x30:
                v.fnum = uint16_t((v.fnum & 0x1FC0u) | uint16_t(val & 0x3Fu));
                return;
            case 0x38:
                v.fnum  = uint16_t((v.fnum & 0x07FFu) | (uint16_t((val >> 5) & 0x03u) << 11));
                v.block = (val >> 2) & 0x07u;
                return;
            default:
                return;
        }
    }

    if (reg < 0x40)
        return;
    const int g = reg & 0x07;
    if (g >= kNumGroups)
        return;
    const int opIdx = (reg >> 3) & 1;
    const int s     = (reg >> 4) & 1;
    Operator& op = voices_[size_t(g * 2 + s)].op[opIdx];
    switch (reg & 0xE0u) {
        case 0x40:
            op.mul    = val & 0x0Fu;
            op.dt1Mag = (val >> 4) & 0x07u;
            op.dt1Neg = (val & 0x80u) != 0;
            return;
        case 0x60:
            op.tl       = val & 0x7Fu;
            op.egReverb = (val & 0x80u) != 0;
            return;
        case 0x80:
            op.ar  = val & 0x3Fu;
            op.rks = (val >> 6) & 0x03u;
            return;
        case 0xA0:
            op.d1r  = val & 0x3Fu;
            op.dt2  = (val & 0x40u) != 0;
            op.amEn = (val & 0x80u) != 0;
            return;
        case 0xC0:
            op.d2r    = val & 0x3Fu;
            op.sinTbl = (val >> 6) & 0x03u;
            return;
        case 0xE0:
            op.rr  = val & 0x0Fu;
            op.d1l = (val >> 4) & 0x0Fu;
            return;
        default:
            return;
    }
}

void Ym3420Opu::clockTimers() {
    for (int t = 0; t < 4; ++t) {
        Timer& tm = timers_[static_cast<size_t>(t)];
        if (!tm.running)
            continue;
        if (tm.counter > 1) {
            --tm.counter;
            continue;
        }
        tm.overflow = true;
        tm.counter = uint16_t(tm.reload + 2);
    }
}

void Ym3420Opu::clockLfo() {
    lfoPhaseAcc_ = (lfoPhaseAcc_ + lfoInc_) & 0x00FFFFFFu;
    const uint8_t newStep = uint8_t(lfoPhaseAcc_ >> 16);
    if (newStep != lfoStep_) {
        lfoStep_ = newStep;
        if (lfoWave_ == 3) {
            const uint32_t bit = ((lfoLfsr_ >> 0) ^ (lfoLfsr_ >> 3)) & 1u;
            lfoLfsr_ = (lfoLfsr_ >> 1) | (bit << 16);
        }
    }

    switch (lfoWave_ & 3u) {
        case 0:
            lfoAmOut_ = uint8_t(lfoStep_ >> 1);
            lfoPmOut_ = int8_t((int(lfoStep_) >> 1) - 64);
            return;
        case 1:
            lfoAmOut_ = (lfoStep_ < 128) ? 127 : 0;
            lfoPmOut_ = (lfoStep_ < 128) ? 63 : -64;
            return;
        case 2:
            lfoAmOut_ = (lfoStep_ < 128) ? lfoStep_ : uint8_t(255 - lfoStep_);
            lfoPmOut_ = trianglePmFromStep(lfoStep_);
            return;
        default:
            lfoAmOut_ = uint8_t(lfoLfsr_ & 0x7Fu);
            lfoPmOut_ = int8_t(int(lfoLfsr_ & 0x7Fu) - 64);
            return;
    }
}

uint8_t Ym3420Opu::calcKeyCode(uint16_t fnum, uint8_t block) const {
    return uint8_t(((block & 0x07u) << 2) | ((fnum >> 11) & 0x03u));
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
        case EgState::kRelease:    baseRate = int(op.rr) * 4 + 2; break;
        case EgState::kReverbTail: baseRate = std::min(int(op.rr) * 4 + 2, 20); break;
        default: return;
    }

    if (baseRate == 0) {
        if (op.egState == EgState::kDecay1 && op.d1l == 0)
            op.egState = EgState::kDecay2;
        return;
    }

    const int ks = int(keyCode >> (3 - op.rks));
    const int rate = std::min(63, baseRate + ks);
    const uint8_t step = egStepForRate(rate, egCounter_);
    if (step == 0)
        return;

    if (op.egState == EgState::kAttack) {
        if (rate >= 62) {
            op.egAtt = 0;
        }
        if (rate < 62) {
            const int32_t delta = (~int32_t(op.egAtt) * int32_t(step)) >> 4;
            const int32_t next = int32_t(op.egAtt) + delta;
            op.egAtt = (next <= 0) ? 0 : uint16_t(next);
        }
        if (op.egAtt == 0) {
            const uint16_t sustainAtt = (op.d1l == 15) ? 0x3E0u : uint16_t(op.d1l << 5);
            op.egState = (sustainAtt == 0) ? EgState::kDecay2 : EgState::kDecay1;
        }
        return;
    }

    if (op.egState == EgState::kDecay1) {
        const uint16_t sustainAtt = (op.d1l == 15) ? 0x3E0u : uint16_t(op.d1l << 5);
        if (op.egAtt >= sustainAtt) {
            op.egState = EgState::kDecay2;
            return;
        }
    }

    const uint16_t next = uint16_t(op.egAtt + step);
    if (next >= 0x3FFu) {
        op.egAtt = 0x3FFu;
        if (op.egState == EgState::kDecay2 || op.egState == EgState::kRelease || op.egState == EgState::kReverbTail)
            op.egState = EgState::kOff;
        return;
    }
    op.egAtt = next;

    if (op.egState == EgState::kDecay1) {
        const uint16_t sustainAtt = (op.d1l == 15) ? 0x3E0u : uint16_t(op.d1l << 5);
        if (op.egAtt >= sustainAtt)
            op.egState = EgState::kDecay2;
        return;
    }
    if (op.egState == EgState::kRelease && op.egReverb && op.egAtt >= 0x0C0u) {
        // Hardware EG pseudo-reverb catches release near -18 dB and stretches tail decay.
        op.egState = EgState::kReverbTail;
    }
}

void Ym3420Opu::clockEg() {
    ++egCounter_;
    for (int i = 0; i < kNumVoices; ++i) {
        Voice& v = voices_[static_cast<size_t>(i)];
        const uint8_t kc = calcKeyCode(v.fnum, v.block);
        advanceOpEg(v.op[0], kc);
        advanceOpEg(v.op[1], kc);
    }
}

int32_t Ym3420Opu::evalOperator(const Operator& op, uint32_t phase10, uint16_t amAtt) const {
    const uint32_t ph = phase10 & 0x3FFu;
    const bool neg = (ph & 0x200u) != 0;
    if ((op.sinTbl & 0x02u) != 0 && neg)
        return 0;

    uint32_t idx = ph & 0xFFu;
    if ((ph & 0x100u) != 0)
        idx ^= 0xFFu;

    uint32_t logSin = logSinTable_[idx];
    if ((op.sinTbl & 0x01u) != 0)
        logSin <<= 1;

    if (op.egState == EgState::kOff && op.egAtt >= 0x3FFu)
        return 0;

    const uint32_t totalAtt = uint32_t(op.egAtt) + uint32_t(op.tl << 3) + uint32_t(amAtt);
    const uint32_t env = logSin + (totalAtt << 2);
    const uint32_t shift = env >> 8;
    if (shift >= 21)
        return 0;

    const int32_t mag = int32_t(expTable_[env & 0xFFu] << 9) >> shift;
    return neg ? -mag : mag;
}

float Ym3420Opu::clockSample() {
    ++sampleCounter_;

    if ((sampleCounter_ & 1u) == 0)
        clockTimers();

    clockLfo();

    if (++egClockDiv_ >= 3) {
        egClockDiv_ = 0;
        clockEg();
    }

    const uint32_t amBase = (uint32_t(lfoAmOut_) * uint32_t(lfoAmd_)) >> 7;
    int32_t sum = 0;

    for (int vi = 0; vi < kNumVoices; ++vi) {
        Voice& v = voices_[static_cast<size_t>(vi)];
        if (!v.outEnable)
            continue;
        if (v.op[1].egState == EgState::kOff && v.op[1].egAtt >= 0x3FFu) {
            v.op[0].lastOut = 0;
            v.op[1].lastOut = 0;
            continue;
        }

        // Full 23-bit phase increment (no >>3 truncation of low-note F-numbers)
        uint32_t baseInc = uint32_t(v.fnum) << v.block;
        if (v.pms > 0 && lfoPmd_ > 0 && lfoPmOut_ != 0) {
            const double cents = kPmsCentsMax[v.pms] * (double(lfoPmd_) / 127.0) * (double(lfoPmOut_) / 64.0);
            const double ratio = (std::abs(cents) < 30.0)
                ? (1.0 + cents * 0.00057762265)
                : std::exp2(cents * (1.0 / 1200.0));
            baseInc = uint32_t(std::max(0.0, double(baseInc) * ratio));
        }

        const uint8_t kc = calcKeyCode(v.fnum, v.block);
        const uint16_t chAmAtt = uint16_t((amBase * uint32_t(kAmsScale[v.ams])) >> 1);

        for (int o = 0; o < 2; ++o) {
            Operator& op = v.op[o];
            const int32_t det = dt1Offset(op.dt1Mag, op.dt1Neg, kc) << 3;
            const int32_t incDet = std::max<int32_t>(0, int32_t(baseInc) + det);
            uint32_t opInc = (op.mul == 0) ? (uint32_t(incDet) >> 1) : (uint32_t(incDet) * op.mul);
            if (op.dt2)
                opInc = uint32_t((uint64_t(opInc) * 92682u + 32768u) >> 16);
            op.phase = (op.phase + opInc) & 0x007FFFFFu;
        }

        Operator& mod = v.op[0];
        const int32_t fbMod = (v.feedback > 0) ? ((mod.fb0 + mod.fb1) >> (10 - v.feedback)) : 0;
        const uint32_t modPhase10 = (mod.phase >> 13) + uint32_t(fbMod);
        const int32_t modOut = evalOperator(mod, modPhase10, mod.amEn ? chAmAtt : 0) >> 7;
        mod.fb1 = mod.fb0;
        mod.fb0 = modOut;
        mod.lastOut = modOut;

        Operator& car = v.op[1];
        // modOut is 14-bit signed (±8168), so >>2 gives exact ±4*pi max mod index while carOut keeps 21-bit tail resolution
        const uint32_t carPhase10 = (car.phase >> 13) + uint32_t(modOut >> 2);
        const int32_t carOut = evalOperator(car, carPhase10, car.amEn ? chAmAtt : 0);
        car.lastOut = carOut >> 7;
        sum += carOut;
    }

    const float out = float(sum) * (1.0f / (8192.0f * 128.0f * 1.35f));
    float y = out - dcX1_ + 0.9991f * dcY1_;
    if (std::abs(y) < 1.0e-24f) y = 0.0f;
    dcX1_ = out;
    dcY1_ = y;

    dacLp_ += (y - dacLp_) * 0.868f;
    if (std::abs(dacLp_) < 1.0e-24f) dacLp_ = 0.0f;
    return dacLp_;
}

uint16_t Ym3420Opu::activeVoiceMask() const {
    uint16_t mask = 0;
    for (int i = 0; i < kNumVoices; ++i) {
        const auto& v = voices_[static_cast<size_t>(i)];
        const auto& car = v.op[1];
        if (v.outEnable && car.egState != EgState::kOff && car.egAtt < 0x3FFu)
            mask |= uint16_t(1u << i);
    }
    return mask;
}

float Ym3420Opu::voiceLevel(int idx) const {
    if (idx < 0 || idx >= kNumVoices)
        return 0.0f;
    const auto& v = voices_[static_cast<size_t>(idx)];
    if (!v.outEnable || v.op[1].egState == EgState::kOff || v.op[1].egAtt >= 0x3FFu)
        return 0.0f;
    const uint32_t att = uint32_t(v.op[1].egAtt) + uint32_t(v.op[1].tl << 3);
    const float db = -float(att) * 0.09375f;
    return std::clamp(std::pow(10.0f, db / 20.0f), 0.0f, 1.0f);
}

} // namespace pss680
