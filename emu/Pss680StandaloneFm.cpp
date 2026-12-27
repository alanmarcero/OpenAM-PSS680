#include "emu/Pss680StandaloneFm.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace pss680 {

namespace {

constexpr double kTwoPi = 6.28318530717958647692;

// C^1-continuous soft-clip knee at +-0.88 (0.12 * (1/0.12) = 1.0 slope match)
float softLimitSample(float x) {
    constexpr float kInvHeadroom = 1.0f / 0.12f;
    if (x > 0.88f)
        return 0.88f + 0.12f * std::tanh((x - 0.88f) * kInvHeadroom);
    if (x < -0.88f)
        return -0.88f + 0.12f * std::tanh((x + 0.88f) * kInvHeadroom);
    return x;
}

void computeFnumBlock(double midiNoteFloat, uint16_t& outFnum, uint8_t& outBlock) {
    const double clampedNote = std::clamp(midiNoteFloat, 0.0, 127.0);
    const double hz = 440.0 * std::pow(2.0, (clampedNote - 69.0) / 12.0);
    const double baseInc = hz * 1048576.0 / Ym3420Opu::kSampleRate;

    uint8_t blk = 0;
    double scaled = baseInc * 8.0;
    while (scaled > 8191.0 && blk < 7) {
        scaled *= 0.5;
        ++blk;
    }
    outBlock = blk;
    outFnum = uint16_t(std::clamp(int(std::lround(scaled)), 0, 8191));
}

int signedLksOffset(uint8_t lksByte, int midiNote) {
    // Clean-room signed Level Key Scaling curve centered at C3 (MIDI 60), step = 2 semitones from note 24..102.
    const int col = std::max(0, midiNote - 24) / 2;
    if (col < 18) {
        const int row = lksByte & 0x0F;
        if (row == 0)
            return 0;
        if (row <= 7) {
            const double peak = 22.0 * std::pow(double(8 - row) / 7.0, 1.3);
            const double shape = 1.0 - std::pow(double(col) / 18.0, 1.65);
            return -int(std::lround(peak * shape));
        }
        const double peak = 3.0 + 32.0 * std::pow(double(row - 8) / 7.0, 1.45);
        return int(std::lround(peak * (double(18 - col) / 18.0)));
    }

    const int row = (lksByte >> 4) & 0x0F;
    if (row == 0)
        return 0;
    const double x = double(std::min(col - 18, 21)) / 21.0;
    if (row <= 3) {
        const double peak = 11.0 * std::pow(double(4 - row) / 3.0, 1.3);
        return -int(std::lround(peak * x));
    }
    if (row <= 10) {
        const double peak = 35.0 * std::pow(double(row - 3) / 7.0, 1.35);
        return int(std::lround(peak * x));
    }
    const double peak = 10.0 * std::pow(3.5, double(row - 11) / 4.0);
    return int(std::lround(peak * std::pow(x, 2.15)));
}

uint8_t applyLksAndVelocity(uint8_t baseTl, uint8_t lksByte, int midiNote, int velocity, bool isCarrier) {
    int tl = int(baseTl & 0x7Fu);
    if (tl >= 127)
        return 0x7Fu;

    tl += signedLksOffset(lksByte, midiNote);

    if (isCarrier) {
        const int v = std::clamp(velocity, 1, 127);
        const float norm = float(v) / 127.0f;
        tl += int(std::lround((1.0f - norm) * 18.0f));
    }
    return uint8_t(std::clamp(tl, 0, 127));
}

// Below -9, the firmware shows a "-1" glyph in the tens digit. The display text marks it '?'.
constexpr uint8_t kMinusOneGlyph = 0x46;

void formatSigned(char (&buf)[8], char symbol, int value) {
    if (value <= -10)
        std::snprintf(buf, sizeof(buf), "%c?%d", symbol, -value % 10);
    else if (value < 0)
        std::snprintf(buf, sizeof(buf), "%c-%d", symbol, -value);
    else
        std::snprintf(buf, sizeof(buf), "%c%2d", symbol, value);
}

void encodeRightThreeDigits(const char* txt, std::array<uint8_t, 12>& dispRegs) {
    char c0 = ' ', c1 = ' ', c2 = ' ';
    const size_t len = std::strlen(txt);
    if (len >= 1) c2 = txt[len - 1];
    if (len >= 2) c1 = txt[len - 2];
    if (len >= 3) c0 = txt[len - 3];
    dispRegs[6] = uint8_t((dispRegs[6] & 0x80u) | Pss680Board::encode7Seg(c0));
    dispRegs[5] = uint8_t((dispRegs[5] & 0x80u) | (c1 == '?' ? kMinusOneGlyph : Pss680Board::encode7Seg(c1)));
    dispRegs[4] = uint8_t((dispRegs[4] & 0x80u) | Pss680Board::encode7Seg(c2));
}

void encodeLeftTwoDigits(const char* txt, std::array<uint8_t, 12>& dispRegs) {
    char c0 = ' ', c1 = ' ';
    const size_t len = std::strlen(txt);
    if (len >= 1) c1 = txt[len - 1];
    if (len >= 2) c0 = txt[len - 2];
    dispRegs[1] = uint8_t((dispRegs[1] & 0x80u) | Pss680Board::encode7Seg(c0));
    dispRegs[0] = uint8_t((dispRegs[0] & 0x80u) | Pss680Board::encode7Seg(c1));
}

} // namespace

Pss680StandaloneFmEngine::Pss680StandaloneFmEngine() {
    patch_ = VoicePatch::makeDefault(0);
    for (size_t i = 0; i < 5; ++i)
        userBanks_[i] = VoicePatch::makeDefault(uint8_t(i));
    prepare(48000.0);
    reset();
}

void Pss680StandaloneFmEngine::prepare(double hostSampleRate) {
    hostSampleRate_ = (hostSampleRate > 8000.0) ? hostSampleRate : 48000.0;
    chorus_.prepare(hostSampleRate_);
    fmLevelRamp_.prepare(hostSampleRate_);
    drumLevelRamp_.prepare(hostSampleRate_);
    const double fc = std::min(14500.0, hostSampleRate_ * 0.42);
    analogLpAlpha_ = float(1.0 - std::exp(-kTwoPi * fc / hostSampleRate_));
    const double rFc = std::clamp(std::min(20000.0, 0.43 * hostSampleRate_), 3000.0, Ym3420Opu::kSampleRate * 0.44);
    const double w0 = kTwoPi * rFc / Ym3420Opu::kSampleRate;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    auto design = [&](MonoBiquad& bq, double q) {
        const double alpha = sw / (2.0 * q);
        const double invA0 = 1.0 / (1.0 + alpha);
        bq.b0 = float(((1.0 - cw) * 0.5) * invA0);
        bq.b1 = float((1.0 - cw) * invA0);
        bq.b2 = bq.b0;
        bq.a1 = float((-2.0 * cw) * invA0);
        bq.a2 = float((1.0 - alpha) * invA0);
    };
    design(recon1_, 0.541196100146197);
    design(recon2_, 1.3065629648763766);
}

void Pss680StandaloneFmEngine::reset() {
    for (auto& chip : opu_)
        chip.reset();
    chorus_.setEnabled(fxChorus_);
    chorus_.reset();
    slots_.fill(VoiceSlot{});
    drumVoices_.fill(SynthDrumVoice{});
    fmPhaseAccum_ = 0.0;
    controlLeft_ = 0;
    std::memset(fmHist_, 0, sizeof(fmHist_));
    recon1_.reset();
    recon2_.reset();
    analogLpL_ = 0.0f;
    analogLpR_ = 0.0f;
    pitchBend_ = 0.0f;
    modWheel_ = 0.0f;
    sustainPedal_ = false;
    ccPortamento_ = false;
    hasLastNote_ = false;
    meterPeakL_ = 0.0f;
    meterPeakR_ = 0.0f;
    pendingKeypadTens_ = -1;
    bulkDumpStandby_ = false;
    pendingBulkDump_ = false;
    recentDrums_ = 0;
    writeGlobalLfoRegs();
}

void Pss680StandaloneFmEngine::setVoicePatch(const VoicePatch& patch, bool applyDefaultFx) {
    patch_ = patch;
    if (applyDefaultFx) {
        fxVibrato_ = (patch_.bytes[24] & 0x80u) != 0;
        fxSustain_ = (patch_.bytes[24] & 0x40u) != 0;
    }
    writeGlobalLfoRegs();
    for (int i = 0; i < kNumVoices; ++i) {
        if (slots_[static_cast<size_t>(i)].active)
            writeVoicePatchRegs(i, slots_[static_cast<size_t>(i)].midiNote, slots_[static_cast<size_t>(i)].velocity);
    }
}

void Pss680StandaloneFmEngine::setUserBank(int bank0to4, const VoicePatch& patch) {
    const size_t idx = static_cast<size_t>(std::clamp(bank0to4, 0, 4));
    userBanks_[idx] = patch;
    userBanks_[idx].setSlot(uint8_t(idx));
}

const VoicePatch& Pss680StandaloneFmEngine::userBank(int bank0to4) const noexcept {
    const size_t idx = static_cast<size_t>(std::clamp(bank0to4, 0, 4));
    return userBanks_[idx];
}

void Pss680StandaloneFmEngine::setParam(ParamId id, float value) {
    const auto& sp = paramSpec(id);
    if (sp.inVoicePatch) {
        writePatchParam(patch_, id, int(std::lround(value)));
        writeGlobalLfoRegs();
        for (int i = 0; i < kNumVoices; ++i) {
            if (slots_[static_cast<size_t>(i)].active)
                writeVoicePatchRegs(i, slots_[static_cast<size_t>(i)].midiNote, slots_[static_cast<size_t>(i)].velocity);
        }
        return;
    }

    switch (id) {
        case ParamId::LfoWave:
            lfoWave_ = std::clamp(int(std::lround(value)), 0, 3);
            writeGlobalLfoRegs();
            return;
        case ParamId::PitchBendRange: {
            pitchBendRange_ = std::clamp(int(std::lround(value)), -12, 12);
            size_t si = 0;
            while (si < slots_.size()) {
                if (slots_[si].active)
                    writeVoicePitch(static_cast<int>(si), slots_[si].currentNote);
                ++si;
            }
            return;
        }
        case ParamId::FxVibrato:
            fxVibrato_ = (value >= 0.5f);
            writeGlobalLfoRegs();
            return;
        case ParamId::FxSustain:
            fxSustain_ = (value >= 0.5f);
            return;
        case ParamId::FxReverb:
            fxReverb_ = (value >= 0.5f);
            return;
        case ParamId::FxPortamento:
            fxPortamento_ = (value >= 0.5f);
            return;
        case ParamId::PortamentoSpeed:
            portamentoSpeed_ = std::clamp(int(std::lround(value)), 1, 5);
            return;
        case ParamId::FxChorus:
            fxChorus_ = (value >= 0.5f);
            chorus_.setEnabled(fxChorus_);
            return;
        case ParamId::FxDuet:
            fxDuet_ = (value >= 0.5f);
            return;
        case ParamId::AnalogLpf:
            analogLpf_ = (value >= 0.5f);
            return;
        case ParamId::FmLevel:
            fmLevel_ = std::clamp(value, 0.0f, 1.5f);
            return;
        case ParamId::DrumLevel:
            drumLevel_ = std::clamp(value, 0.0f, 1.5f);
            return;
        case ParamId::MasterVolume:
            masterVolume_ = std::clamp(value, 0.0f, 1.5f);
            return;
        case ParamId::Voice:
            currentVoice_ = std::clamp(int(std::lround(value)), 0, 99);
            customBankActive_ = false;
            return;
        case ParamId::Style:
            currentStyle_ = std::clamp(int(std::lround(value)), 0, 99);
            return;
        case ParamId::DrumSet:
            drumSet_ = std::clamp(int(std::lround(value)), 0, 3);
            return;
        default:
            return;
    }
}

float Pss680StandaloneFmEngine::getParam(ParamId id) const noexcept {
    const auto& sp = paramSpec(id);
    if (sp.inVoicePatch)
        return float(readPatchParam(patch_, id));

    switch (id) {
        case ParamId::LfoWave:         return float(lfoWave_);
        case ParamId::PitchBendRange:  return float(pitchBendRange_);
        case ParamId::FxVibrato:       return fxVibrato_ ? 1.0f : 0.0f;
        case ParamId::FxSustain:       return fxSustain_ ? 1.0f : 0.0f;
        case ParamId::FxReverb:        return fxReverb_ ? 1.0f : 0.0f;
        case ParamId::FxPortamento:    return fxPortamento_ ? 1.0f : 0.0f;
        case ParamId::PortamentoSpeed: return float(portamentoSpeed_);
        case ParamId::FxChorus:        return fxChorus_ ? 1.0f : 0.0f;
        case ParamId::FxDuet:          return fxDuet_ ? 1.0f : 0.0f;
        case ParamId::AnalogLpf:       return analogLpf_ ? 1.0f : 0.0f;
        case ParamId::FmLevel:         return fmLevel_;
        case ParamId::DrumLevel:       return drumLevel_;
        case ParamId::MasterVolume:    return masterVolume_;
        case ParamId::Voice:           return float(currentVoice_);
        case ParamId::Style:           return float(currentStyle_);
        case ParamId::DrumSet:         return float(drumSet_);
        default:                       return 0.0f;
    }
}

void Pss680StandaloneFmEngine::writeGlobalLfoRegs() {
    // Combine base patch vibrato (ramped by VDT) with live CC 1 Mod Wheel depth.
    double maxVdtScale = 1.0;
    const int vdt = patch_.bytes[22] & 0x7F;
    if (vdt > 0) {
        double oldestAge = 0.0;
        for (const auto& s : slots_) {
            if (s.active && s.ageSec > oldestAge)
                oldestAge = s.ageSec;
        }
        const double delaySec = double(vdt) * 0.025;
        maxVdtScale = std::clamp(oldestAge / std::max(0.01, delaySec), 0.0, 1.0);
    }

    const double basePmd = fxVibrato_ ? (double(patch_.bytes[17] & 0x7Fu) * maxVdtScale) : 0.0;
    const double modPmd = double(modWheel_) * 96.0;
    const int effPmd = std::clamp(int(std::lround(basePmd + modPmd)), 0, 127);
    for (auto& chip : opu_) {
        chip.writeReg(0x16, patch_.bytes[19]);
        chip.writeReg(0x1E, uint8_t(lfoWave_ & 3));
        chip.writeReg(0x17, uint8_t(patch_.bytes[18] & 0x7Fu)); // AMD
        chip.writeReg(0x17, uint8_t(0x80u | uint8_t(effPmd)));
    }
}

void Pss680StandaloneFmEngine::writeVoicePitch(int voiceIdx, double fractionalMidiNote) {
    auto& chip = opu_[static_cast<size_t>(voiceIdx / Ym3420Opu::kNumVoices)];
    const int localIdx = voiceIdx % Ym3420Opu::kNumVoices;
    const int g = localIdx >> 1;
    const uint8_t sBit = (localIdx & 1) != 0 ? 0x80u : 0x00u;
    const double fineSemis = double(transpose_) + double(tuning_) * (3.13 / 100.0)
                           + double(pitchBend_) * double(pitchBendRange_);
    uint16_t fnum = 0;
    uint8_t block = 0;
    computeFnumBlock(fractionalMidiNote + fineSemis, fnum, block);
    chip.writeReg(uint8_t(0x28 + g), uint8_t(sBit | ((fnum >> 6) & 0x1Fu)));
    chip.writeReg(uint8_t(0x30 + g), uint8_t(sBit | (fnum & 0x3Fu)));
    chip.writeReg(uint8_t(0x38 + g), uint8_t(sBit | (((fnum >> 11) & 0x03u) << 5) | ((block & 0x07u) << 2)));
}

void Pss680StandaloneFmEngine::writeVoicePatchRegs(int voiceIdx, int midiNote, int velocity) {
    auto& chip = opu_[static_cast<size_t>(voiceIdx / Ym3420Opu::kNumVoices)];
    const int localIdx = voiceIdx % Ym3420Opu::kNumVoices;
    const int g = localIdx >> 1;
    const uint8_t sBit = (localIdx & 1) != 0 ? 0x80u : 0x00u;
    const uint8_t opBase = uint8_t(((localIdx & 1) != 0 ? 0x10 : 0x00) + g);
    const auto& b = patch_.bytes;

    // Ensure Mod Wheel (CC 1) yields audible vibrato even on patches whose PMS is 0.
    uint8_t pms = (b[16] >> 4) & 0x07u;
    if (modWheel_ > 0.01f && pms < 3)
        pms = 3;
    const uint8_t ams = b[16] & 0x03u;
    const uint8_t fb = (b[15] >> 3) & 0x07u;

    chip.writeReg(uint8_t(0x18 + g), uint8_t(sBit | (pms << 4) | ams));
    chip.writeReg(uint8_t(0x20 + g), uint8_t(sBit | 0x40u | (fb << 3)));

    const uint8_t modTl = applyLksAndVelocity(b[3], b[5], midiNote, velocity, false);
    const uint8_t carTl = applyLksAndVelocity(b[4], b[6], midiNote, velocity, true);
    const uint8_t revBit = fxReverb_ ? 0x80u : 0x00u;

    const uint8_t modRr = fxSustain_ ? uint8_t(b[20] & 0x0Fu) : uint8_t(b[13] & 0x0Fu);
    const uint8_t carRr = fxSustain_ ? uint8_t(b[21] & 0x0Fu) : uint8_t(b[14] & 0x0Fu);

    // Operator 0 (Modulator)
    chip.writeReg(uint8_t(0x40 + opBase), b[1]);
    chip.writeReg(uint8_t(0x60 + opBase), uint8_t((modTl & 0x7Fu) | revBit));
    chip.writeReg(uint8_t(0x80 + opBase), b[7]);
    chip.writeReg(uint8_t(0xA0 + opBase), b[9]);
    chip.writeReg(uint8_t(0xC0 + opBase), b[11]);
    chip.writeReg(uint8_t(0xE0 + opBase), uint8_t((b[13] & 0xF0u) | modRr));

    // Operator 1 (Carrier)
    chip.writeReg(uint8_t(0x48 + opBase), b[2]);
    chip.writeReg(uint8_t(0x68 + opBase), uint8_t((carTl & 0x7Fu) | revBit));
    chip.writeReg(uint8_t(0x88 + opBase), b[8]);
    chip.writeReg(uint8_t(0xA8 + opBase), b[10]);
    chip.writeReg(uint8_t(0xC8 + opBase), b[12]);
    chip.writeReg(uint8_t(0xE8 + opBase), uint8_t((b[14] & 0xF0u) | carRr));
}

int Pss680StandaloneFmEngine::allocateVoiceSlot(int midiNote) {
    // 1. Prefer silent/off slot
    for (int i = 0; i < kNumVoices; ++i) {
        const auto& s = slots_[static_cast<size_t>(i)];
        const auto& chip = opu_[static_cast<size_t>(i / Ym3420Opu::kNumVoices)];
        if (!s.active || chip.voice(i % Ym3420Opu::kNumVoices).op[1].egState == Ym3420Opu::EgState::kOff)
            return i;
    }
    // 2. Reuse released slot with same note
    for (int i = 0; i < kNumVoices; ++i) {
        if (!slots_[static_cast<size_t>(i)].keyDown && slots_[static_cast<size_t>(i)].midiNote == midiNote)
            return i;
    }
    // 3. Steal oldest released slot, then oldest active slot
    int bestRel = -1;
    uint64_t bestRelOrder = UINT64_MAX;
    int bestAny = 0;
    uint64_t bestAnyOrder = UINT64_MAX;
    for (int i = 0; i < kNumVoices; ++i) {
        const auto& s = slots_[static_cast<size_t>(i)];
        if (!s.keyDown && s.order < bestRelOrder) {
            bestRelOrder = s.order;
            bestRel = i;
        }
        if (s.order < bestAnyOrder) {
            bestAnyOrder = s.order;
            bestAny = i;
        }
    }
    return (bestRel >= 0) ? bestRel : bestAny;
}

void Pss680StandaloneFmEngine::triggerSingleSlot(int slotIdx, int midiNote, int velocity,
                                                 bool isDuetChild, int parentNote) {
    auto& chip = opu_[static_cast<size_t>(slotIdx / Ym3420Opu::kNumVoices)];
    const int localIdx = slotIdx % Ym3420Opu::kNumVoices;
    const int g = localIdx >> 1;
    const uint8_t offMask = (localIdx & 1) != 0 ? 0x18u : 0x60u;
    const int mateIdx = slotIdx ^ 1;
    const bool mateOn = slots_[static_cast<size_t>(mateIdx)].keyDown
                        || slots_[static_cast<size_t>(mateIdx)].sustained;
    // Key-off the target sub-voice first so retrigger resets attack cleanly.
    chip.writeReg(0x08, uint8_t((mateOn ? offMask : 0x00u) | uint8_t(g)));

    VoiceSlot& s = slots_[static_cast<size_t>(slotIdx)];
    const bool portaActive = (fxPortamento_ || ccPortamento_) && hasLastNote_ && !isDuetChild;
    s.active = true;
    s.keyDown = true;
    s.sustained = false;
    s.isDuetChild = isDuetChild;
    s.parentNote = parentNote;
    s.midiNote = midiNote;
    s.velocity = std::clamp(velocity, 1, 127);
    s.targetNote = double(midiNote);
    s.currentNote = portaActive ? lastPlayedNote_ : double(midiNote);
    s.ageSec = 0.0;
    s.order = ++noteSeq_;

    writeGlobalLfoRegs();
    writeVoicePatchRegs(slotIdx, midiNote, s.velocity);
    writeVoicePitch(slotIdx, s.currentNote);

    const uint8_t myMask = (localIdx & 1) != 0 ? 0x60u : 0x18u;
    const uint8_t combinedMask = uint8_t(myMask | (mateOn ? offMask : 0x00u));
    chip.writeReg(0x08, uint8_t(combinedMask | uint8_t(g)));
}

void Pss680StandaloneFmEngine::releaseSingleSlot(int slotIdx) {
    VoiceSlot& s = slots_[static_cast<size_t>(slotIdx)];
    s.keyDown = false;
    s.sustained = false;

    auto& chip = opu_[static_cast<size_t>(slotIdx / Ym3420Opu::kNumVoices)];
    const int localIdx = slotIdx % Ym3420Opu::kNumVoices;
    const int g = localIdx >> 1;
    const int mateIdx = slotIdx ^ 1;
    const bool mateOn = slots_[static_cast<size_t>(mateIdx)].keyDown
                        || slots_[static_cast<size_t>(mateIdx)].sustained;
    const uint8_t mateMask = (mateIdx & 1) != 0 ? 0x60u : 0x18u;
    chip.writeReg(0x08, uint8_t((mateOn ? mateMask : 0x00u) | uint8_t(g)));
}

void Pss680StandaloneFmEngine::noteOn(int midiNote, int velocity) {
    const int clampedNote = std::clamp(midiNote, 0, 127);
    if (velocity <= 0) {
        noteOff(clampedNote);
        return;
    }

    const int slot = allocateVoiceSlot(clampedNote);
    triggerSingleSlot(slot, clampedNote, velocity, false, clampedNote);
    lastPlayedNote_ = double(clampedNote);
    hasLastNote_ = true;

    if (fxDuet_ && clampedNote >= 4) {
        const int duetNote = clampedNote - 4;
        const int duetSlot = allocateVoiceSlot(duetNote);
        if (duetSlot != slot)
            triggerSingleSlot(duetSlot, duetNote, std::max(1, (velocity * 4) / 5), true, clampedNote);
    }
}

void Pss680StandaloneFmEngine::noteOff(int midiNote) {
    const int clampedNote = std::clamp(midiNote, 0, 127);
    for (int i = 0; i < kNumVoices; ++i) {
        VoiceSlot& s = slots_[static_cast<size_t>(i)];
        if (!s.keyDown)
            continue;
        const bool matchPrimary = (!s.isDuetChild && s.midiNote == clampedNote);
        const bool matchDuet = (s.isDuetChild && s.parentNote == clampedNote);
        if (!matchPrimary && !matchDuet)
            continue;
        if (sustainPedal_) {
            s.keyDown = false;
            s.sustained = true;
            continue;
        }
        releaseSingleSlot(i);
    }
}

void Pss680StandaloneFmEngine::allNotesOff(bool immediateSilence) {
    for (int i = 0; i < kNumVoices; ++i) {
        slots_[static_cast<size_t>(i)].keyDown = false;
        slots_[static_cast<size_t>(i)].sustained = false;
        if (immediateSilence)
            slots_[static_cast<size_t>(i)].active = false;
    }
    for (auto& chip : opu_) {
        for (int g = 0; g < 6; ++g)
            chip.writeReg(0x08, uint8_t(g));
    }
    if (immediateSilence) {
        for (auto& chip : opu_)
            chip.allKeysOff(true);
        drumVoices_.fill(SynthDrumVoice{});
        chorus_.reset();
        std::memset(fmHist_, 0, sizeof(fmHist_));
        recon1_.reset();
        recon2_.reset();
        analogLpL_ = 0.0f;
        analogLpR_ = 0.0f;
    }
}

void Pss680StandaloneFmEngine::setPitchBend(float bipolarMinus1ToPlus1) {
    pitchBend_ = std::clamp(bipolarMinus1ToPlus1, -1.0f, 1.0f);
    for (int i = 0; i < kNumVoices; ++i) {
        if (slots_[static_cast<size_t>(i)].active)
            writeVoicePitch(i, slots_[static_cast<size_t>(i)].currentNote);
    }
}

void Pss680StandaloneFmEngine::setModWheel(float norm0To1) {
    modWheel_ = std::clamp(norm0To1, 0.0f, 1.0f);
    writeGlobalLfoRegs();
    for (int i = 0; i < kNumVoices; ++i) {
        const auto& s = slots_[static_cast<size_t>(i)];
        if (!s.active)
            continue;
        auto& chip = opu_[static_cast<size_t>(i / Ym3420Opu::kNumVoices)];
        const int localIdx = i % Ym3420Opu::kNumVoices;
        const int g = localIdx >> 1;
        const uint8_t sBit = (localIdx & 1) != 0 ? 0x80u : 0x00u;
        uint8_t pms = (patch_.bytes[16] >> 4) & 0x07u;
        if (modWheel_ > 0.01f && pms < 3)
            pms = 3;
        chip.writeReg(uint8_t(0x18 + g), uint8_t(sBit | (pms << 4) | (patch_.bytes[16] & 0x03u)));
    }
}

void Pss680StandaloneFmEngine::setSustainPedal(bool down) {
    if (sustainPedal_ == down)
        return;
    sustainPedal_ = down;
    if (down)
        return;
    for (int i = 0; i < kNumVoices; ++i) {
        if (slots_[static_cast<size_t>(i)].sustained)
            releaseSingleSlot(i);
    }
}

void Pss680StandaloneFmEngine::setPortamentoSwitch(bool on) {
    ccPortamento_ = on;
}

void Pss680StandaloneFmEngine::resetAllControllers() {
    setPitchBend(0.0f);
    setModWheel(0.0f);
    setSustainPedal(false);
    ccPortamento_ = false;
}

void Pss680StandaloneFmEngine::triggerDrumPad(int set0to3, int pad0to7, float velocity01) {
    const int sIdx = std::clamp(set0to3, 0, 3);
    const int pIdx = std::clamp(pad0to7, 0, 7);
    const int waveId = sIdx * 8 + pIdx;

    // Closed Hi-Hat (Set B Pad 6 -> idx 5) damps Open Hi-Hat (Set B Pad 7 -> idx 6).
    if (sIdx == 1 && pIdx == 5)
        drumVoices_[6].active = false;

    // Lightweight synthesized percussion voice when proprietary Wave ROM is absent.
    struct DrumRecipe { float freq; float pDecay; float eDecay; float noise; float pan; };
    static constexpr DrumRecipe kRecipes[32] = {
        // Set A: Rim, Snare Lo, Tom Lo, Tom Mid, Tom Hi, Brush, Brush Hit, Ride
        { 520.0f, 0.992f, 0.9955f, 0.55f, 0.45f }, { 195.0f, 0.996f, 0.9982f, 0.65f, 0.50f },
        { 115.0f, 0.998f, 0.9988f, 0.12f, 0.35f }, { 160.0f, 0.998f, 0.9986f, 0.12f, 0.50f },
        { 225.0f, 0.998f, 0.9985f, 0.12f, 0.65f }, { 900.0f, 0.999f, 0.9980f, 0.92f, 0.45f },
        { 680.0f, 0.997f, 0.9975f, 0.85f, 0.55f }, { 3400.0f,0.9998f,0.9993f, 0.88f, 0.72f },
        // Set B: Bass Drum, Snare Hi, SynTom L/M/H, HH Closed, HH Open, Crash
        { 125.0f, 0.9935f,0.9986f, 0.08f, 0.50f }, { 230.0f, 0.996f, 0.9980f, 0.72f, 0.48f },
        { 170.0f, 0.9955f,0.9985f, 0.05f, 0.30f }, { 250.0f, 0.9955f,0.9984f, 0.05f, 0.50f },
        { 350.0f, 0.9955f,0.9983f, 0.05f, 0.70f }, { 4200.0f,0.9995f,0.9950f, 0.96f, 0.62f },
        { 3800.0f,0.9997f,0.9991f, 0.96f, 0.64f }, { 2900.0f,0.9998f,0.9995f, 0.94f, 0.75f },
        // Set C: Bongo L/H, Agogo L/H, Cuica L/H, Tambourine, Splash
        { 210.0f, 0.9985f,0.9980f, 0.08f, 0.38f }, { 320.0f, 0.9985f,0.9978f, 0.08f, 0.58f },
        { 620.0f, 0.9999f,0.9986f, 0.04f, 0.42f }, { 840.0f, 0.9999f,0.9985f, 0.04f, 0.58f },
        { 310.0f, 1.0004f,0.9982f, 0.15f, 0.45f }, { 490.0f, 1.0005f,0.9980f, 0.15f, 0.55f },
        { 4600.0f,0.9995f,0.9982f, 0.92f, 0.66f }, { 3600.0f,0.9997f,0.9992f, 0.92f, 0.72f },
        // Set D: Conga L/H, Timbale L/H, Cowbell, Cabasa, Hand Clap, Whistle
        { 175.0f, 0.9982f,0.9984f, 0.10f, 0.36f }, { 265.0f, 0.9982f,0.9982f, 0.10f, 0.62f },
        { 290.0f, 0.9988f,0.9983f, 0.18f, 0.40f }, { 420.0f, 0.9988f,0.9981f, 0.18f, 0.60f },
        { 580.0f, 0.9999f,0.9980f, 0.12f, 0.52f }, { 3900.0f,0.9995f,0.9976f, 0.95f, 0.60f },
        { 1100.0f,0.9970f,0.9975f, 0.90f, 0.50f }, { 2100.0f,0.9999f,0.9990f, 0.10f, 0.50f },
    };

    const auto& rc = kRecipes[waveId];
    auto& dv = drumVoices_[static_cast<size_t>(pIdx)];
    dv.active = true;
    dv.waveIdx = waveId;
    dv.phase = 0.0f;
    dv.freq = rc.freq;
    dv.pitchDecay = std::pow(rc.pDecay, float(48000.0 / hostSampleRate_));
    dv.env = std::clamp(velocity01, 0.2f, 1.0f) * 0.52f;
    dv.envDecay = std::pow(rc.eDecay, float(48000.0 / hostSampleRate_));
    dv.noiseMix = rc.noise;
    dv.gainL = std::cos(rc.pan * 1.5707963f);
    dv.gainR = std::sin(rc.pan * 1.5707963f);
    recentDrums_ |= (1u << waveId);
}

void Pss680StandaloneFmEngine::renderSynthDrumsSample(float& outL, float& outR) {
    outL = 0.0f;
    outR = 0.0f;
    for (auto& dv : drumVoices_) {
        if (!dv.active)
            continue;
        noiseState_ = noiseState_ * 1664525u + 1013904223u;
        const float white = (float(int32_t(noiseState_)) / 2147483648.0f);
        const float tone = std::sin(dv.phase * float(kTwoPi));
        const float sig = ((1.0f - dv.noiseMix) * tone + dv.noiseMix * white) * dv.env;
        outL += sig * dv.gainL;
        outR += sig * dv.gainR;

        dv.phase += dv.freq / float(hostSampleRate_);
        if (dv.phase >= 1.0f)
            dv.phase -= 1.0f;
        dv.freq = std::clamp(dv.freq * dv.pitchDecay, 42.0f, 8000.0f);
        dv.env *= dv.envDecay;
        if (dv.env < 1.0e-5f)
            dv.active = false;
    }
}

void Pss680StandaloneFmEngine::updateActiveVoicesControlRate(double dtSec) {
    const double glideRate = 4.0 + double(portamentoSpeed_) * 7.5;
    const double alpha = 1.0 - std::exp(-glideRate * dtSec);
    bool anyVdtActive = false;

    for (int i = 0; i < kNumVoices; ++i) {
        VoiceSlot& s = slots_[static_cast<size_t>(i)];
        if (!s.active)
            continue;
        s.ageSec += dtSec;
        const auto& chip = opu_[static_cast<size_t>(i / Ym3420Opu::kNumVoices)];
        if (chip.voice(i % Ym3420Opu::kNumVoices).op[1].egState == Ym3420Opu::EgState::kOff && !s.keyDown && !s.sustained) {
            s.active = false;
            continue;
        }
        if (std::abs(s.targetNote - s.currentNote) > 0.001) {
            s.currentNote += (s.targetNote - s.currentNote) * alpha;
            writeVoicePitch(i, s.currentNote);
        }
        if ((patch_.bytes[22] & 0x7Fu) != 0)
            anyVdtActive = true;
    }

    if (anyVdtActive)
        writeGlobalLfoRegs();
}

void Pss680StandaloneFmEngine::renderAudioMulti(float* mainL, float* mainR,
                                                float* fmOutL, float* fmOutR,
                                                float* drumOutL, float* drumOutR,
                                                int numSamples) {
    if (numSamples <= 0)
        return;

    constexpr int kControlBlock = 32;
    const double fmStep = Ym3420Opu::kSampleRate / hostSampleRate_;
    float blockPeakL = 0.0f;
    float blockPeakR = 0.0f;

    auto stepBq = [](MonoBiquad& bq, float x) -> float {
        float y = bq.b0 * x + bq.z1;
        bq.z1 = bq.b1 * x - bq.a1 * y + bq.z2;
        bq.z2 = bq.b2 * x - bq.a2 * y;
        return y;
    };
    for (int i = 0; i < numSamples; ++i) {
        // Keep the control grid across calls so the host block size cannot change the output.
        if (controlLeft_ == 0) {
            updateActiveVoicesControlRate(double(kControlBlock) / hostSampleRate_);
            controlLeft_ = kControlBlock;
        }
        --controlLeft_;
        fmPhaseAccum_ += fmStep;
        while (fmPhaseAccum_ >= 1.0) {
            fmPhaseAccum_ -= 1.0;
            const float fmSum = opu_[0].clockSample() + opu_[1].clockSample();
            const float filt = stepBq(recon2_, stepBq(recon1_, fmSum));
            fmHist_[0] = fmHist_[1]; fmHist_[1] = fmHist_[2]; fmHist_[2] = fmHist_[3]; fmHist_[3] = filt;
        }

        const float frac = static_cast<float>(fmPhaseAccum_);
        const float y0 = fmHist_[0], y1 = fmHist_[1], y2 = fmHist_[2], y3 = fmHist_[3];
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        const float fmMono = (((c3 * frac + c2) * frac + c1) * frac + y1) * fmLevelRamp_.next(fmLevel_);

        float fmL = 0.0f;
        float fmR = 0.0f;
        chorus_.processSample(fmMono, fmL, fmR);

        if (analogLpf_) {
            analogLpL_ += (fmL - analogLpL_) * analogLpAlpha_;
            analogLpR_ += (fmR - analogLpR_) * analogLpAlpha_;
            fmL = analogLpL_;
            fmR = analogLpR_;
        }

        float drL = 0.0f;
        float drR = 0.0f;
        renderSynthDrumsSample(drL, drR);
        const float drumGain = drumLevelRamp_.next(drumLevel_);
        drL *= drumGain;
        drR *= drumGain;

        const float sL = softLimitSample(fmL + drL);
        const float sR = softLimitSample(fmR + drR);

        if (mainL) mainL[i] = sL;
        if (mainR) mainR[i] = sR;
        if (fmOutL) fmOutL[i] = softLimitSample(fmL);
        if (fmOutR) fmOutR[i] = softLimitSample(fmR);
        if (drumOutL) drumOutL[i] = softLimitSample(drL);
        if (drumOutR) drumOutR[i] = softLimitSample(drR);

        blockPeakL = std::max(blockPeakL, std::abs(sL));
        blockPeakR = std::max(blockPeakR, std::abs(sR));
    }

    meterPeakL_ = std::max(blockPeakL, meterPeakL_ * 0.88f);
    meterPeakR_ = std::max(blockPeakR, meterPeakR_ * 0.88f);
}

void Pss680StandaloneFmEngine::setCurrentVoiceIndex(int voice0to99, bool isCustomBank, int bankSlot0to4) {
    customBankActive_ = isCustomBank;
    activeBankSlot_ = std::clamp(bankSlot0to4, 0, 4);
    voiceSelectMode_ = true;
    pendingKeypadTens_ = -1;
    if (!isCustomBank)
        currentVoice_ = std::clamp(voice0to99, 0, 99);
}

void Pss680StandaloneFmEngine::setCurrentStyleIndex(int style0to99) {
    currentStyle_ = std::clamp(style0to99, 0, 99);
    voiceSelectMode_ = false;
    pendingKeypadTens_ = -1;
}

void Pss680StandaloneFmEngine::setVoiceSelectMode(bool voiceMode) {
    voiceSelectMode_ = voiceMode;
    pendingKeypadTens_ = -1;
}

bool Pss680StandaloneFmEngine::pressKeypadDigit(int digit0to9, int& outCompletedValue, bool& outIsVoice) {
    if (digit0to9 < 0 || digit0to9 > 9)
        return false;
    if (pendingKeypadTens_ < 0) {
        pendingKeypadTens_ = digit0to9;
        customBankActive_ = false;
        return false;
    }
    const int value = pendingKeypadTens_ * 10 + digit0to9;
    pendingKeypadTens_ = -1;
    customBankActive_ = false;
    outCompletedValue = value;
    outIsVoice = voiceSelectMode_;
    if (voiceSelectMode_)
        currentVoice_ = value;
    else
        currentStyle_ = value;
    return true;
}

void Pss680StandaloneFmEngine::setDrumSet(int set0to3) {
    drumSet_ = std::clamp(set0to3, 0, 3);
}

void Pss680StandaloneFmEngine::toggleEffect(int eff0to5) {
    switch (eff0to5) {
        case 0: fxVibrato_ = !fxVibrato_; writeGlobalLfoRegs(); return;
        case 1: fxSustain_ = !fxSustain_; return;
        case 2: fxReverb_ = !fxReverb_; return;
        case 3: fxPortamento_ = !fxPortamento_; return;
        case 4: fxChorus_ = !fxChorus_; chorus_.setEnabled(fxChorus_); return;
        case 5: fxDuet_ = !fxDuet_; return;
        default: return;
    }
}

void Pss680StandaloneFmEngine::pressSynthButton(int hwBtn0to5) {
    bulkDumpStandby_ = false;
    // Hardware R5 B0..5 toggles between OP1/OP2 pairs for 0..2 and selects 8, 6, 7 for 3..5.
    if (hwBtn0to5 == 0) { currentSynthParam_ = (currentSynthParam_ == 0) ? 1 : 0; return; }
    if (hwBtn0to5 == 1) { currentSynthParam_ = (currentSynthParam_ == 2) ? 3 : 2; return; }
    if (hwBtn0to5 == 2) { currentSynthParam_ = (currentSynthParam_ == 4) ? 5 : 4; return; }
    if (hwBtn0to5 == 3) { currentSynthParam_ = 8; return; }
    if (hwBtn0to5 == 4) { currentSynthParam_ = 6; return; }
    if (hwBtn0to5 == 5) { currentSynthParam_ = 7; return; }
}

void Pss680StandaloneFmEngine::pressFuncButton(int func0to6) {
    if (func0to6 < 0 || func0to6 > 6)
        return;
    const int target = 9 + func0to6;
    if (target == 14) {
        if (currentSynthParam_ == 14)
            rxFilterCh_ = (std::clamp(rxFilterCh_, 1, 16) % 16) + 1;
        bulkDumpStandby_ = false;
        currentSynthParam_ = 14;
        return;
    }
    if (target == 15) {
        if (currentSynthParam_ == 15) {
            bulkDumpStandby_ = !bulkDumpStandby_;
            return;
        }
        bulkDumpStandby_ = false;
        currentSynthParam_ = 15;
        return;
    }
    bulkDumpStandby_ = false;
    currentSynthParam_ = target;
}

bool Pss680StandaloneFmEngine::consumePendingBulkDump() noexcept {
    const bool fire = pendingBulkDump_;
    pendingBulkDump_ = false;
    return fire;
}

void Pss680StandaloneFmEngine::stepValue(int delta) {
    if (delta == 0)
        return;
    const int d = (delta > 0) ? 1 : -1;
    switch (currentSynthParam_) {
        case 0: setParam(ParamId::Op1Ar,  float(readPatchParam(patch_, ParamId::Op1Ar) + d)); return;
        case 1: setParam(ParamId::Op2Ar,  float(readPatchParam(patch_, ParamId::Op2Ar) + d)); return;
        case 2: setParam(ParamId::Op1D2r, float(readPatchParam(patch_, ParamId::Op1D2r) + d)); return;
        case 3: setParam(ParamId::Op2D2r, float(readPatchParam(patch_, ParamId::Op2D2r) + d)); return;
        case 4: setParam(ParamId::Op1Mul, float(readPatchParam(patch_, ParamId::Op1Mul) + d)); return;
        case 5: setParam(ParamId::Op2Mul, float(readPatchParam(patch_, ParamId::Op2Mul) + d)); return;
        case 6: setParam(ParamId::Feedback, float(readPatchParam(patch_, ParamId::Feedback) + d)); return;
        case 7: setParam(ParamId::Op1Tl,  float(readPatchParam(patch_, ParamId::Op1Tl) + d)); return;
        case 8: setParam(ParamId::Op2Tl,  float(readPatchParam(patch_, ParamId::Op2Tl) + d)); return;
        case 9: currentTempo_ = std::clamp(currentTempo_ + d, 10, 240); return;
        case 10: transpose_ = std::clamp(transpose_ + d, -12, 12); return;
        case 11: tuning_ = std::clamp(tuning_ + d, -16, 16); return;
        case 12: melodyVol_ = std::clamp(melodyVol_ + d, 1, 9); return;
        case 13: midiMode99_ = !midiMode99_; return;
        case 14: {
            const uint16_t bit = uint16_t(1u << std::clamp(rxFilterCh_ - 1, 0, 15));
            rxFilterMask_ = (d > 0) ? uint16_t(rxFilterMask_ | bit) : uint16_t(rxFilterMask_ & ~bit);
            return;
        }
        case 15:
            if (bulkDumpStandby_) {
                if (d > 0) {
                    bulkDumpStandby_ = false;
                    pendingBulkDump_ = true;
                }
                return;
            }
            transmitCh_ = std::clamp(transmitCh_ + d, 1, 16);
            return;
        default: currentTempo_ = std::clamp(currentTempo_ + d, 10, 240); return;
    }
}

void Pss680StandaloneFmEngine::setAccompMode(int mode0to2) {
    accompMode_ = std::clamp(mode0to2, 0, 2);
}

void Pss680StandaloneFmEngine::toggleOrchMute(int orch0to3) {
    if (orch0to3 < 0 || orch0to3 > 3)
        return;
    orchMask_ ^= uint8_t(1u << orch0to3);
}

void Pss680StandaloneFmEngine::updateDisplayStrings(Pss680Board::PanelState& st) const {
    char lbuf[8]{};
    if (pendingKeypadTens_ >= 0) {
        std::snprintf(lbuf, sizeof(lbuf), "%d-", pendingKeypadTens_);
    } else if (customBankActive_) {
        std::snprintf(lbuf, sizeof(lbuf), "b%d", activeBankSlot_ + 1);
    } else {
        const int num = voiceSelectMode_ ? currentVoice_ : currentStyle_;
        std::snprintf(lbuf, sizeof(lbuf), "%02d", std::clamp(num, 0, 99));
    }
    st.leftDisplay = lbuf;
    encodeLeftTwoDigits(lbuf, st.dispRegs);

    char rbuf[8]{};
    bool isParamDot = true;
    switch (currentSynthParam_) {
        case 0: std::snprintf(rbuf, sizeof(rbuf), "0%02d", readPatchParam(patch_, ParamId::Op1Ar)); break;
        case 1: std::snprintf(rbuf, sizeof(rbuf), "1%02d", readPatchParam(patch_, ParamId::Op2Ar)); break;
        case 2: std::snprintf(rbuf, sizeof(rbuf), "2%02d", readPatchParam(patch_, ParamId::Op1D2r)); break;
        case 3: std::snprintf(rbuf, sizeof(rbuf), "3%02d", readPatchParam(patch_, ParamId::Op2D2r)); break;
        case 4: std::snprintf(rbuf, sizeof(rbuf), "4%02d", readPatchParam(patch_, ParamId::Op1Mul)); break;
        case 5: std::snprintf(rbuf, sizeof(rbuf), "5%02d", readPatchParam(patch_, ParamId::Op2Mul)); break;
        case 6: std::snprintf(rbuf, sizeof(rbuf), "6%02d", readPatchParam(patch_, ParamId::Feedback)); break;
        case 7: std::snprintf(rbuf, sizeof(rbuf), "7%02d", readPatchParam(patch_, ParamId::Op1Tl)); break;
        case 8: std::snprintf(rbuf, sizeof(rbuf), "8%02d", readPatchParam(patch_, ParamId::Op2Tl)); break;
        case 10: formatSigned(rbuf, '9', transpose_); break;
        case 11: formatSigned(rbuf, 'a', tuning_); break;
        case 12: std::snprintf(rbuf, sizeof(rbuf), "b %d", melodyVol_); break;
        case 13: std::snprintf(rbuf, sizeof(rbuf), midiMode99_ ? "c99" : "c00"); break;
        case 14: {
            const int ch = std::clamp(rxFilterCh_, 1, 16);
            const bool chOn = (rxFilterMask_ & uint16_t(1u << (ch - 1))) != 0;
            formatSigned(rbuf, 'd', chOn ? -ch : ch);
            break;
        }
        case 15:
            if (bulkDumpStandby_) {
                std::snprintf(rbuf, sizeof(rbuf), "Ebd");
                break;
            }
            formatSigned(rbuf, 'E', std::clamp(transmitCh_, 1, 16));
            break;
        default:
            std::snprintf(rbuf, sizeof(rbuf), "%3d", std::clamp(currentTempo_, 10, 240));
            isParamDot = false;
            break;
    }
    st.rightDisplay = rbuf;
    encodeRightThreeDigits(rbuf, st.dispRegs);

    st.voiceModeLed = voiceSelectMode_;
    st.styleModeLed = !voiceSelectMode_;
    st.synthDotLed = isParamDot;
    if (st.styleModeLed) st.dispRegs[0] |= 0x80u;
    if (st.voiceModeLed) st.dispRegs[1] |= 0x80u;
    if (st.synthDotLed)  st.dispRegs[6] |= 0x80u;
}

Pss680Board::PanelState Pss680StandaloneFmEngine::getPanelState() const {
    Pss680Board::PanelState st;
    updateDisplayStrings(st);

    uint8_t eff = 0;
    if (fxVibrato_)    eff |= 0x01u;
    if (fxSustain_)    eff |= 0x02u;
    if (fxReverb_)     eff |= 0x04u;
    if (fxPortamento_) eff |= 0x08u;
    if (fxChorus_)     eff |= 0x10u;
    if (fxDuet_)       eff |= 0x20u;
    if ((orchMask_ & 0x04u) != 0) eff |= 0x40u;
    if ((orchMask_ & 0x08u) != 0) eff |= 0x80u;
    st.effectLeds = eff;
    st.dispRegs[10] = eff;

    uint8_t bnk = customBankActive_ ? uint8_t(1u << activeBankSlot_) : 0x00u;
    if ((orchMask_ & 0x01u) != 0) bnk |= 0x40u;
    if ((orchMask_ & 0x02u) != 0) bnk |= 0x80u;
    st.bankLeds = bnk;
    st.dispRegs[9] = bnk;

    uint8_t seq = 0;
    if (accompMode_ == 0) seq |= 0x20u;
    if (accompMode_ == 1) seq |= 0x80u;
    if (accompMode_ == 2) seq |= 0x40u;
    st.seqLeds = seq;
    st.dispRegs[8] = seq;

    st.stereoChorusHw = chorus_.isEnabled();
    st.currentVoice = customBankActive_ ? uint8_t(250 + activeBankSlot_) : uint8_t(currentVoice_);
    st.currentStyle = uint8_t(currentStyle_);
    st.currentTempo = uint8_t(currentTempo_);
    st.currentSynthParam = uint8_t(currentSynthParam_);
    st.drumPadSet = uint8_t(drumSet_);
    st.voiceSelectMode = voiceSelectMode_;
    st.pitchBendAdc = uint8_t(std::clamp(int(std::lround(64.0f + pitchBend_ * 52.0f)), 0, 127));

    st.activeFmVoices = uint32_t(opu_[0].activeVoiceMask()) | (uint32_t(opu_[1].activeVoiceMask()) << 12);
    for (int i = 0; i < kNumVoices; ++i) {
        const auto& chip = opu_[static_cast<size_t>(i / Ym3420Opu::kNumVoices)];
        st.fmVoiceLevels[static_cast<size_t>(i)] = chip.voiceLevel(i % Ym3420Opu::kNumVoices);
    }

    uint8_t drumMask = 0;
    for (int i = 0; i < 8; ++i) {
        if (drumVoices_[static_cast<size_t>(i)].active)
            drumMask |= uint8_t(1u << i);
    }
    st.activeDrumChans = drumMask;
    st.recentDrumWaves = recentDrums_;
    st.peakL = meterPeakL_;
    st.peakR = meterPeakR_;
    st.activeVoiceBytes = patch_.voice32();
    return st;
}

} // namespace pss680
