#include "emu/Pss680Board.h"
#include "emu/Pss680Sysex.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace pss680 {

namespace {

constexpr uint8_t kLiveStateMagic[4] = { 'P', '6', '8', 'L' };
constexpr uint8_t kLiveStateVersion = 2;

bool readBinaryFile(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open())
        return false;
    const auto sz = f.tellg();
    if (sz <= 0)
        return false;
    out.resize(size_t(sz));
    f.seekg(0, std::ios::beg);
    return bool(f.read(reinterpret_cast<char*>(out.data()), sz));
}

// C^1-continuous soft-clip knee at +-0.88 (0.12 * (1/0.12) = 1.0 slope match)
float softLimitSample(float x) {
    constexpr float kInvHeadroom = 1.0f / 0.12f;
    if (x > 0.88f)
        return 0.88f + 0.12f * std::tanh((x - 0.88f) * kInvHeadroom);
    if (x < -0.88f)
        return -0.88f + 0.12f * std::tanh((x + 0.88f) * kInvHeadroom);
    return x;
}

} // namespace

Pss680Board::Pss680Board() {
    cpu_.setBus(
        [this](uint16_t addr) -> uint8_t { return busRead(addr); },
        [this](uint16_t addr, uint8_t val) { busWrite(addr, val); });
    cpu_.setFastMemory(internalRam_.data(), sram_.data(), nullptr, nullptr);
    chorus_.prepare(hostSampleRate_);
}

bool Pss680Board::loadRoms(const std::vector<uint8_t>& progRom, const std::vector<uint8_t>& waveRom) {
    if (progRom.size() < 0x10000 || waveRom.size() < 0x1000)
        return false;
    progRom_.assign(kProgRomSize, 0xFF);
    std::memcpy(progRom_.data(), progRom.data(), std::min(progRom.size(), kProgRomSize));

    if (!ryp7_.loadWaveRom(waveRom.data(), waveRom.size()))
        return false;

    romsLoaded_ = true;
    reset(true);
    return true;
}

bool Pss680Board::loadRomsFromDir(const std::string& dirPath) {
    std::vector<uint8_t> prog, wave;
    const std::string sep = (!dirPath.empty() && (dirPath.back() == '/' || dirPath.back() == '\\')) ? "" : "/";

    const char* progNames[] = {
        "yamaha_pss680_XE416D00_prog.bin",
        "XE416D00_prog.bin",
        "pss680_prog.bin",
    };
    const char* waveNames[] = {
        "yamaha_pss680_XE405B00_wave.bin",
        "XE405B00_wave.bin",
        "pss680_wave.bin",
    };

    bool foundProg = false;
    for (const char* n : progNames) {
        if (readBinaryFile(dirPath + sep + n, prog)) {
            foundProg = true;
            break;
        }
    }
    bool foundWave = false;
    for (const char* n : waveNames) {
        if (readBinaryFile(dirPath + sep + n, wave)) {
            foundWave = true;
            break;
        }
    }
    if (!foundProg || !foundWave)
        return false;
    return loadRoms(prog, wave);
}

void Pss680Board::updateReconFilter() {
    const double fc = std::clamp(std::min(20000.0, 0.43 * hostSampleRate_), 3000.0, Ym3420Opu::kSampleRate * 0.44);
    const double w0 = 2.0 * 3.14159265358979323846 * fc / Ym3420Opu::kSampleRate;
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

void Pss680Board::prepare(double hostSampleRate) {
    hostSampleRate_ = (hostSampleRate > 8000.0) ? hostSampleRate : 48000.0;
    chorus_.prepare(hostSampleRate_);
    fmLevelRamp_.prepare(hostSampleRate_);
    drumLevelRamp_.prepare(hostSampleRate_);
    updateReconFilter();
}

void Pss680Board::reset(bool clearNvram) {
    internalRam_.fill(0);
    if (clearNvram) {
        sram_.fill(0);
        pitchBendRange_ = 1;
    }
    romBank_ = 2;
    reg0300_ = 0;
    portDirA_ = 0;
    portDirB_ = 0xFF;
    portDirC_ = 0xFF;
    portDirD_ = 0xFF;
    keyStrobeLo_ = 0xFF;
    keyStrobeHi_ = 0xFF;
    portD_ = 0x00;
    panelStrobeLo_ = 0;
    panelStrobeHi_ = 0;
    dispRegs_.fill(0);
    pitchBendAdc_ = 0x40;
    batteryStatus_ = 0x00;

    keyMatrix_.fill(0);
    panelMatrix_.fill(0);
    activePulseCount_ = 0;

    midiRxHead_ = midiRxTail_ = 0;
    midiTxHead_ = midiTxTail_ = 0;
    uartRxByte_ = 0;
    uartRxReady_ = false;
    uartCtrl_ = 0x1A;
    uartRxTimer_ = 0;
    uartTxTimer_ = 0;

    fmPhaseAccum_ = 0.0;
    cpuCycleDebt_ = 0;
    std::memset(fmHist_, 0, sizeof(fmHist_));
    recon1_.reset();
    recon2_.reset();
    updateReconFilter();
    meterPeakL_ = 0.0f;
    meterPeakR_ = 0.0f;

    opu_.reset();
    ryp7_.reset();
    chorus_.setEnabled(false);
    chorus_.reset();

    cpu_.setFastMemory(internalRam_.data(), sram_.data(), nullptr, nullptr);
    if (romsLoaded_) {
        const uint8_t* romBase = progRom_.data();
        cpu_.setFastMemory(internalRam_.data(), sram_.data(), romBase + size_t(romBank_) * 0x4000u, romBase);
        cpu_.reset();
    }
}

void Pss680Board::bootUntilReady(int maxMs) {
    if (!romsLoaded_)
        return;
    const int maxFmSamples = int(Ym3420Opu::kSampleRate * double(maxMs) / 1000.0);
    for (int i = 0; i < maxFmSamples; ++i) {
        stepFmSample();
        if (i > 12000 && readSram(0x2516) == 0x40u && readSram(0x2587) == 0x09u &&
            (dispRegs_[0] & 0x7Fu) != 0 && (dispRegs_[1] & 0x7Fu) != 0 && (dispRegs_[6] & 0x7Fu) != 0) {
            for (int j = 0; j < 2000; ++j)
                stepFmSample();
            break;
        }
    }
    std::memset(fmHist_, 0, sizeof(fmHist_));
    recon1_.reset();
    recon2_.reset();
    meterPeakL_ = 0.0f;
    meterPeakR_ = 0.0f;
}

void Pss680Board::loadSram(const uint8_t* data, size_t size) {
    if (!data || size == 0)
        return;
    std::memcpy(sram_.data(), data, std::min(size, kSramSize));
}

void Pss680Board::updateIrqLine() {
    const bool uartRxIrq = uartRxReady_ && ((uartCtrl_ & 0x08u) != 0);
    const bool uartTxIrq = (uartTxTimer_ == 0) && ((uartCtrl_ & 0x04u) != 0);
    cpu_.setIrqLine(opu_.irqPending() || uartRxIrq || uartTxIrq);
}

uint8_t Pss680Board::busRead(uint16_t addr) {
    if (addr < 0x0200u)
        return internalRam_[addr];
    if (addr < 0x0300u) {
        if (addr == 0x0200u)
            return opu_.readStatus();
        return opu_.rawReg(uint8_t(addr & 0xFFu));
    }
    if (addr < 0x0400u) {
        switch (addr) {
            case 0x0300: return reg0300_;
            case 0x0310: return portDirA_;
            case 0x0311: return portDirB_;
            case 0x0312: return portDirC_;
            case 0x0313: return portDirD_;
            case 0x0318: {
                uint8_t pressed = 0;
                for (int r = 0; r < 8; ++r) {
                    if ((keyStrobeLo_ & (1u << r)) == 0)
                        pressed |= keyMatrix_[static_cast<size_t>(r)];
                }
                for (int r = 0; r < 3; ++r) {
                    if ((keyStrobeHi_ & (1u << r)) == 0)
                        pressed |= keyMatrix_[static_cast<size_t>(8 + r)];
                }
                for (int r = 0; r < 8; ++r) {
                    if ((panelStrobeLo_ & (1u << r)) != 0)
                        pressed |= panelMatrix_[static_cast<size_t>(r)];
                }
                for (int r = 0; r < 2; ++r) {
                    if ((panelStrobeHi_ & (1u << r)) != 0)
                        pressed |= panelMatrix_[static_cast<size_t>(8 + r)];
                }
                return uint8_t(~pressed);
            }
            case 0x0319: return keyStrobeLo_;
            case 0x031A: return keyStrobeHi_;
            case 0x031B: return portD_;
            case 0x0320: {
                const uint8_t b = uartRxByte_;
                uartRxReady_ = false;
                updateIrqLine();
                return b;
            }
            case 0x0321: {
                uint8_t st = 0;
                if (uartRxReady_)
                    st |= 0x80u;
                if (uartTxTimer_ == 0)
                    st |= 0x20u;
                return st;
            }
            case 0x0327: return uartCtrl_;
            default: return 0xFF;
        }
    }
    if (addr >= 0x1800u && addr < 0x1820u) {
        if (addr == 0x1810u)
            return (pitchBendRange_ == 0) ? 0x40u : pitchBendAdc_;
        if (addr == 0x1811u)
            return batteryStatus_;
        return 0x00;
    }
    if (addr >= 0x2000u && addr < 0x4000u)
        return sram_[addr - 0x2000u];
    if (addr >= 0x4000u && addr < 0x8000u) {
        const size_t off = size_t(romBank_) * 0x4000u + size_t(addr - 0x4000u);
        return (off < progRom_.size()) ? progRom_[off] : 0xFF;
    }
    const size_t off = size_t(addr - 0x8000u);
    return (off < progRom_.size()) ? progRom_[off] : 0xFF;
}

void Pss680Board::busWrite(uint16_t addr, uint8_t val) {
    if (addr < 0x0200u) {
        internalRam_[addr] = val;
        return;
    }
    if (addr < 0x0300u) {
        opu_.writeReg(uint8_t(addr & 0xFFu), val);
        updateIrqLine();
        return;
    }
    if (addr < 0x0400u) {
        switch (addr) {
            case 0x0300: reg0300_ = val; return;
            case 0x0310: portDirA_ = val; return;
            case 0x0311: portDirB_ = val; return;
            case 0x0312: portDirC_ = val; return;
            case 0x0313: portDirD_ = val; return;
            case 0x0319: keyStrobeLo_ = val; return;
            case 0x031A: keyStrobeHi_ = val; return;
            case 0x031B:
                portD_ = val;
                chorus_.setEnabled((val & 0x01u) != 0);
                return;
            case 0x0327:
                uartCtrl_ = val;
                updateIrqLine();
                return;
            case 0x0328: {
                const size_t next = (midiTxHead_ + 1) & (kMidiRingCap - 1);
                if (next != midiTxTail_) {
                    midiTxRing_[midiTxHead_] = val;
                    midiTxHead_ = next;
                }
                uartTxTimer_ = turboMidi_ ? 1 : 18;
                updateIrqLine();
                return;
            }
            default: return;
        }
    }
    if (addr >= 0x1000u && addr <= 0x1002u) {
        ryp7_.writeReg(uint8_t(addr - 0x1000u), val);
        return;
    }
    if (addr >= 0x1800u && addr < 0x1820u) {
        if (addr == 0x1800u) {
            romBank_ = val & 0x0Fu;
            if (romsLoaded_)
                cpu_.setFastMemory(internalRam_.data(), sram_.data(), progRom_.data() + size_t(romBank_) * 0x4000u, progRom_.data());
            return;
        }
        if (addr == 0x1801u) {
            panelStrobeLo_ = val;
            return;
        }
        if (addr == 0x1802u) {
            panelStrobeHi_ = val;
            return;
        }
        if (addr >= 0x1803u && addr <= 0x180Eu)
            dispRegs_[addr - 0x1803u] = val;
        return;
    }
    if (addr >= 0x2000u && addr < 0x4000u)
        sram_[addr - 0x2000u] = val;
}

void Pss680Board::pushPulse(bool isKeyMatrix, int row, int bit, int holdFmSamples, int delayFmSamples) {
    if (activePulseCount_ >= kMaxActivePulses)
        return;
    TimedPulse p;
    p.isKeyMatrix = isKeyMatrix;
    p.row = row;
    p.bit = bit;
    p.remainingSamples = holdFmSamples;
    if (delayFmSamples <= 0) {
        p.delaySamples = 0;
        p.active = true;
        if (isKeyMatrix)
            setKeyMatrixBit(row, bit, true);
        if (!isKeyMatrix)
            setPanelSwitch(row, bit, true);
        activePulses_[activePulseCount_++] = p;
        return;
    }
    p.delaySamples = delayFmSamples;
    p.active = false;
    activePulses_[activePulseCount_++] = p;
}

void Pss680Board::tickPulses() {
    size_t i = 0;
    while (i < activePulseCount_) {
        TimedPulse& p = activePulses_[i];
        if (!p.active) {
            if (p.delaySamples > 0) {
                --p.delaySamples;
                ++i;
                continue;
            }
            p.active = true;
            if (p.isKeyMatrix)
                setKeyMatrixBit(p.row, p.bit, true);
            if (!p.isKeyMatrix)
                setPanelSwitch(p.row, p.bit, true);
        }
        if (--p.remainingSamples <= 0) {
            if (p.isKeyMatrix)
                setKeyMatrixBit(p.row, p.bit, false);
            if (!p.isKeyMatrix)
                setPanelSwitch(p.row, p.bit, false);
            activePulses_[i] = activePulses_[activePulseCount_ - 1];
            --activePulseCount_;
            continue;
        }
        ++i;
    }
}

void Pss680Board::stepFmSample() {
    tickPulses();

    if (uartTxTimer_ > 0)
        --uartTxTimer_;
    if (uartRxTimer_ > 0)
        --uartRxTimer_;
    if (!uartRxReady_ && uartRxTimer_ == 0 && midiRxHead_ != midiRxTail_) {
        uartRxByte_ = midiRxRing_[midiRxTail_];
        midiRxTail_ = (midiRxTail_ + 1) & (kMidiRingCap - 1);
        uartRxReady_ = true;
        uartRxTimer_ = turboMidi_ ? 1 : 18;
    }

    updateIrqLine();
    cpuCycleDebt_ += kCpuCyclesPerFmSample;
    while (cpuCycleDebt_ > 0)
        cpuCycleDebt_ -= cpu_.step();

    auto stepBq = [](MonoBiquad& bq, float x) -> float {
        float y = bq.b0 * x + bq.z1;
        bq.z1 = bq.b1 * x - bq.a1 * y + bq.z2;
        bq.z2 = bq.b2 * x - bq.a2 * y;
        return y;
    };
    float raw = opu_.clockSample();
    float filt = stepBq(recon2_, stepBq(recon1_, raw));
    fmHist_[0] = fmHist_[1]; fmHist_[1] = fmHist_[2]; fmHist_[2] = fmHist_[3]; fmHist_[3] = filt;
    updateIrqLine();
}

void Pss680Board::renderAudio(float* outL, float* outR, int numSamples) {
    renderAudioMulti(outL, outR, nullptr, nullptr, nullptr, nullptr, numSamples);
}

void Pss680Board::renderAudioMulti(float* mainL, float* mainR,
                                   float* fmOutL, float* fmOutR,
                                   float* drumOutL, float* drumOutR,
                                   int numSamples) {
    if (!romsLoaded_ || numSamples <= 0) {
        const size_t bytes = size_t(std::max(0, numSamples)) * sizeof(float);
        if (mainL) std::memset(mainL, 0, bytes);
        if (mainR) std::memset(mainR, 0, bytes);
        if (fmOutL) std::memset(fmOutL, 0, bytes);
        if (fmOutR) std::memset(fmOutR, 0, bytes);
        if (drumOutL) std::memset(drumOutL, 0, bytes);
        if (drumOutR) std::memset(drumOutR, 0, bytes);
        return;
    }

    const double fmStep = Ym3420Opu::kSampleRate / hostSampleRate_;
    float blockPeakL = 0.0f;
    float blockPeakR = 0.0f;

    for (int i = 0; i < numSamples; ++i) {
        fmPhaseAccum_ += fmStep;
        while (fmPhaseAccum_ >= 1.0) {
            fmPhaseAccum_ -= 1.0;
            stepFmSample();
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

        float drumL = 0.0f;
        float drumR = 0.0f;
        ryp7_.clockSample(hostSampleRate_, drumL, drumR);
        const float drumGain = drumLevelRamp_.next(drumLevel_);
        drumL *= drumGain;
        drumR *= drumGain;

        const float sL = softLimitSample(fmL + drumL);
        const float sR = softLimitSample(fmR + drumR);

        if (mainL) mainL[i] = sL;
        if (mainR) mainR[i] = sR;
        if (fmOutL) fmOutL[i] = softLimitSample(fmL);
        if (fmOutR) fmOutR[i] = softLimitSample(fmR);
        if (drumOutL) drumOutL[i] = softLimitSample(drumL);
        if (drumOutR) drumOutR[i] = softLimitSample(drumR);

        blockPeakL = std::max(blockPeakL, std::abs(sL));
        blockPeakR = std::max(blockPeakR, std::abs(sR));
    }

    meterPeakL_ = std::max(blockPeakL, meterPeakL_ * 0.88f);
    meterPeakR_ = std::max(blockPeakR, meterPeakR_ * 0.88f);
    auto flushDn = [](float& v) { if (std::abs(v) < 1.0e-24f) v = 0.0f; };
    flushDn(recon1_.z1); flushDn(recon1_.z2); flushDn(recon2_.z1); flushDn(recon2_.z2);
}

void Pss680Board::sendMidiByte(uint8_t byte) {
    const size_t next = (midiRxHead_ + 1) & (kMidiRingCap - 1);
    if (next == midiRxTail_)
        return;
    midiRxRing_[midiRxHead_] = byte;
    midiRxHead_ = next;
}

void Pss680Board::sendMidiMessage(const uint8_t* data, size_t len) {
    if (!data)
        return;
    for (size_t i = 0; i < len; ++i)
        sendMidiByte(data[i]);
}

bool Pss680Board::popMidiOutByte(uint8_t& outByte) {
    if (midiTxHead_ == midiTxTail_)
        return false;
    outByte = midiTxRing_[midiTxTail_];
    midiTxTail_ = (midiTxTail_ + 1) & (kMidiRingCap - 1);
    return true;
}

void Pss680Board::setKeyMatrixBit(int row, int bit, bool pressed) {
    if (row < 0 || row >= 11 || bit < 0 || bit >= 8)
        return;
    const uint8_t mask = uint8_t(1u << bit);
    if (pressed) {
        keyMatrix_[static_cast<size_t>(row)] |= mask;
        return;
    }
    keyMatrix_[static_cast<size_t>(row)] &= uint8_t(~mask);
}

void Pss680Board::setKeyboardKey(int keyIndex0to60, bool pressed) {
    if (keyIndex0to60 < 0 || keyIndex0to60 > 60)
        return;
    const int inv = 60 - keyIndex0to60;
    setKeyMatrixBit(inv / 6, inv % 6, pressed);
}

void Pss680Board::clearKeyboardMatrix() {
    for (int r = 0; r < 11; ++r)
        keyMatrix_[static_cast<size_t>(r)] &= 0xC0u;
}

void Pss680Board::allVoicesOff() {
    clearKeyboardMatrix();
    opu_.allKeysOff(true);
    ryp7_.allChannelsOff();
}

void Pss680Board::setPanelSwitch(int row, int bit, bool pressed) {
    if (row < 0 || row >= 10 || bit < 0 || bit >= 8)
        return;
    const uint8_t mask = uint8_t(1u << bit);
    if (pressed) {
        panelMatrix_[static_cast<size_t>(row)] |= mask;
        return;
    }
    panelMatrix_[static_cast<size_t>(row)] &= uint8_t(~mask);
}

void Pss680Board::pulsePanelSwitch(int row, int bit, int holdFmSamples, int delayFmSamples) {
    pushPulse(false, row, bit, holdFmSamples, delayFmSamples);
}

void Pss680Board::pulseKeyMatrixBit(int row, int bit, int holdFmSamples, int delayFmSamples) {
    pushPulse(true, row, bit, holdFmSamples, delayFmSamples);
}

void Pss680Board::clearPanelSwitches() {
    panelMatrix_.fill(0);
    activePulseCount_ = 0;
}

void Pss680Board::setPitchBendAdc(uint8_t adc0to127) {
    pitchBendAdc_ = adc0to127 & 0x7Fu;
}

void Pss680Board::setPitchBendNormalized(float bipolarMinus1ToPlus1) {
    const float v = std::clamp(bipolarMinus1ToPlus1, -1.0f, 1.0f);
    const int adc = int(std::lround(64.0f + v * 52.0f));
    setPitchBendAdc(uint8_t(std::clamp(adc, 0, 127)));
}

void Pss680Board::pressEffectButton(int effectIdx0to5) {
    if (effectIdx0to5 < 0 || effectIdx0to5 > 5)
        return;
    pulsePanelSwitch(6, effectIdx0to5);
}

void Pss680Board::pressDrumPad(int padIdx0to7) {
    if (padIdx0to7 < 0 || padIdx0to7 > 7)
        return;
    if (padIdx0to7 < 6) {
        pulseKeyMatrixBit(padIdx0to7, 6);
        return;
    }
    if (padIdx0to7 == 6) {
        pulseKeyMatrixBit(4, 7);
        return;
    }
    pulseKeyMatrixBit(5, 7);
}

void Pss680Board::selectDrumSet(int setIdx0to3) {
    if (setIdx0to3 < 0 || setIdx0to3 > 3)
        return;
    pulseKeyMatrixBit(setIdx0to3, 7);
}

void Pss680Board::pressKeypadDigit(int digit0to9, int delayFmSamples) {
    if (digit0to9 < 0 || digit0to9 > 9)
        return;
    const int row = (digit0to9 < 5) ? 0 : 1;
    const int bit = (digit0to9 < 5) ? digit0to9 : (digit0to9 - 5);
    pulsePanelSwitch(row, bit, 2200, delayFmSamples);
}

void Pss680Board::pressVoiceMode() { pulsePanelSwitch(4, 7, 2200); }
void Pss680Board::pressStyleMode() { pulsePanelSwitch(4, 6, 2200); }

void Pss680Board::selectVoiceNumber(int voice0to99) {
    const int v = std::clamp(voice0to99, 0, 99);
    const uint8_t pcMsg[2] = { 0xC0u, uint8_t(v) };
    sendMidiMessage(pcMsg, 2);
}

void Pss680Board::selectVoiceViaPanel(int voice0to99) {
    // Channel-independent hardware keypad fallback when [d] Receive Channel Filter blocks Ch 1.
    const int v = std::clamp(voice0to99, 0, 99);
    int t = 0;
    if (readSram(0x25B8) == 0) {
        pulsePanelSwitch(4, 7, 2200, t);
        t += 4400;
    }
    pressKeypadDigit(v / 10, t);
    t += 4400;
    pressKeypadDigit(v % 10, t);
}

void Pss680Board::selectStyleNumber(int style0to99) {
    const int st = std::clamp(style0to99, 0, 99);
    int t = 0;
    if (readSram(0x25B8) != 0) {
        pulsePanelSwitch(4, 6, 2200, t);
        t += 4400;
    }
    pressKeypadDigit(st / 10, t);
    t += 4400;
    pressKeypadDigit(st % 10, t);
}

void Pss680Board::selectCustomVoiceBank(int bank1to5) {
    if (bank1to5 < 1 || bank1to5 > 5)
        return;
    pulsePanelSwitch(4, bank1to5 - 1);
}

void Pss680Board::pressStoreToBank(int bank1to5) {
    if (bank1to5 < 1 || bank1to5 > 5)
        return;
    pulsePanelSwitch(4, 5, 5200, 0);
    pulsePanelSwitch(4, bank1to5 - 1, 2400, 1400);
}

void Pss680Board::pressDemoButton() { pulsePanelSwitch(1, 5); }
void Pss680Board::pressStartStop() { pulseKeyMatrixBit(6, 6); }
void Pss680Board::pressSynchroStart() { pulseKeyMatrixBit(7, 6); }
void Pss680Board::pressSynchroBreak() { pulseKeyMatrixBit(6, 7); }

void Pss680Board::pressFillIn(int fill1to3) {
    if (fill1to3 < 1 || fill1to3 > 3)
        return;
    pulseKeyMatrixBit(6 + fill1to3, 7);
}

void Pss680Board::pressAccompMode(int mode0to2) {
    if (mode0to2 == 0) { pulsePanelSwitch(0, 5); return; }
    if (mode0to2 == 1) { pulsePanelSwitch(0, 7); return; }
    if (mode0to2 == 2) { pulsePanelSwitch(0, 6); return; }
}

void Pss680Board::pressOrchMute(int orchIdx0to3) {
    if (orchIdx0to3 == 0) { pulsePanelSwitch(1, 6); return; }
    if (orchIdx0to3 == 1) { pulsePanelSwitch(1, 7); return; }
    if (orchIdx0to3 == 2) { pulsePanelSwitch(2, 6); return; }
    if (orchIdx0to3 == 3) { pulsePanelSwitch(2, 7); return; }
}

void Pss680Board::pressValueStep(int delta) {
    if (delta > 0) { pulseKeyMatrixBit(10, 6); return; }
    if (delta < 0) { pulseKeyMatrixBit(10, 7); return; }
}

void Pss680Board::pressSynthButton(int btn0to5) {
    if (btn0to5 < 0 || btn0to5 > 5)
        return;
    pulsePanelSwitch(5, btn0to5);
}

void Pss680Board::pressFuncButton(int func0to6) {
    if (func0to6 < 0 || func0to6 > 6)
        return;
    pulsePanelSwitch(7, func0to6);
}

void Pss680Board::triggerBulkDump() {
    int t = 0;
    if (readSram(0x2587) != 0x0Fu) {
        pulsePanelSwitch(7, 6, 2200, t);
        t += 4800;
    }
    pulsePanelSwitch(7, 6, 2200, t);
    t += 5600;
    pulseKeyMatrixBit(10, 6, 2400, t);
}

std::vector<uint8_t> Pss680Board::buildVoiceSysEx(int bank0to4, const std::array<uint8_t, 32>& voice32) {
    VoicePatch vp;
    vp.setSlot(uint8_t(std::clamp(bank0to4, 0, 4)));
    vp.setVoice32(voice32);
    const auto arr = sysex::encode72(vp);
    return std::vector<uint8_t>(arr.begin(), arr.end());
}

bool Pss680Board::parseVoiceSysEx(const uint8_t* data, size_t len, int& outBank0to4, std::array<uint8_t, 32>& outVoice32) {
    VoicePatch vp;
    if (!sysex::decode72(data, len, vp, false))
        return false;
    outBank0to4 = int(vp.slot());
    outVoice32 = vp.voice32();
    return true;
}

std::array<uint8_t, 32> Pss680Board::readFactoryVoice(int voice0to99) const {
    std::array<uint8_t, 32> out{};
    if (!romsLoaded_)
        return out;
    const int v = std::clamp(voice0to99, 0, 99);
    const size_t base = 3u * 0x4000u + (0x6ACBu - 0x4000u) + size_t(v) * 32u;
    if (base + 32 <= progRom_.size())
        std::memcpy(out.data(), &progRom_[base], 32);
    return out;
}

std::array<uint8_t, 32> Pss680Board::readCustomVoice(int bank0to4) const {
    std::array<uint8_t, 32> out{};
    const int slot = std::clamp(bank0to4, 0, 4);
    const size_t base = (0x25B9u - 0x2000u) + size_t(slot) * 32u;
    if (base + 32 <= sram_.size())
        std::memcpy(out.data(), &sram_[base], 32);
    return out;
}

void Pss680Board::writeCustomVoiceSram(int bank0to4, const std::array<uint8_t, 32>& voice32) {
    const int slot = std::clamp(bank0to4, 0, 4);
    const size_t base = (0x25B9u - 0x2000u) + size_t(slot) * 32u;
    if (base + 32 <= sram_.size())
        std::memcpy(&sram_[base], voice32.data(), 32);
}

void Pss680Board::sendVoiceSysExToBank(int bank0to4, const std::array<uint8_t, 32>& voice32) {
    const auto msg = buildVoiceSysEx(bank0to4, voice32);
    sendMidiMessage(msg.data(), msg.size());
}

void Pss680Board::triggerDirectDrumWave(int waveId0to31, uint8_t velocity) {
    if (waveId0to31 < 0 || waveId0to31 >= 32 || !romsLoaded_)
        return;
    for (int i = 0; i < 42; ++i) {
        if (progRom_[0xC22E - 0x8000 + size_t(i)] == uint8_t(waveId0to31)) {
            const uint8_t msg[3] = { 0x9Fu, uint8_t(0x26 + i), velocity };
            sendMidiMessage(msg, 3);
            return;
        }
    }
}

char Pss680Board::decode7Seg(uint8_t segByte) {
    switch (segByte & 0x7Fu) {
        case 0x00: return ' ';
        case 0x3F: return '0';
        case 0x06: return '1';
        case 0x5B: return '2';
        case 0x4F: return '3';
        case 0x66: return '4';
        case 0x6D: return '5';
        case 0x7D: return '6';
        case 0x27: return '7';
        case 0x7F: return '8';
        case 0x6F: return '9';
        case 0x5F: return 'a';
        case 0x7C: return 'b';
        case 0x58: return 'c';
        case 0x5E: return 'd';
        case 0x7B: return 'e';
        case 0x71: return 'F';
        case 0x3E: return 'U';
        case 0x77: return 'A';
        case 0x40: return '-';
        case 0x79: return 'E';
        case 0x50: return 'r';
        case 0x39: return 'C';
        case 0x74: return 'h';
        case 0x38: return 'L';
        default:   return '?';
    }
}

uint8_t Pss680Board::encode7Seg(char ch) {
    switch (ch) {
        case '0': return 0x3F;
        case '1': return 0x06;
        case '2': return 0x5B;
        case '3': return 0x4F;
        case '4': return 0x66;
        case '5': return 0x6D;
        case '6': return 0x7D;
        case '7': return 0x27;
        case '8': return 0x7F;
        case '9': return 0x6F;
        case 'a': return 0x5F;
        case 'b': return 0x7C;
        case 'c': return 0x58;
        case 'd': return 0x5E;
        case 'e': return 0x7B;
        case 'F': return 0x71;
        case 'U': return 0x3E;
        case 'A': return 0x77;
        case '-': return 0x40;
        case 'E': return 0x79;
        case 'r': return 0x50;
        case 'C': return 0x39;
        case 'h': return 0x74;
        case 'L': return 0x38;
        default:  return 0x00;
    }
}

void Pss680Board::setPitchBendRange(int semitones) {
    const int clamped = std::clamp(semitones, -12, 12);
    pitchBendRange_ = static_cast<int8_t>(clamped);
    // Firmware $41D5 executes DEC A on |range|; never store 0x00 in $259B..$25AB.
    const uint8_t raw = static_cast<uint8_t>(static_cast<int8_t>(clamped == 0 ? 1 : clamped));
    sram_[0x259Bu - 0x2000u] = raw;
    sram_[0x25AAu - 0x2000u] = raw;
    sram_[0x25ABu - 0x2000u] = raw;
    if (!romsLoaded_)
        return;
    if (clamped == 0 && sram_[0x3F80u - 0x2000u] == 0 && sram_[0x2516u - 0x2000u] != 0x40u) {
        sram_[0x24BEu - 0x2000u] = 0x40u;
        sram_[0x24BDu - 0x2000u] = 0x01u;
        return;
    }
    if (pitchBendAdc_ != 0x40u || sram_[0x2516u - 0x2000u] != 0x40u) {
        sram_[0x24BEu - 0x2000u] = sram_[0x2516u - 0x2000u];
        sram_[0x24BDu - 0x2000u] = 0x01u;
        if (pitchBendAdc_ != 0x40u)
            sram_[0x24B4u - 0x2000u] = 0xFFu;
    }
}

Pss680Board::PanelState Pss680Board::getPanelState() const {
    PanelState st;
    st.dispRegs = dispRegs_;

    st.leftDisplay.push_back(decode7Seg(dispRegs_[1]));
    st.leftDisplay.push_back(decode7Seg(dispRegs_[0]));

    st.rightDisplay.push_back(decode7Seg(dispRegs_[6]));
    st.rightDisplay.push_back(decode7Seg(dispRegs_[5]));
    st.rightDisplay.push_back(decode7Seg(dispRegs_[4]));

    st.styleModeLed   = (dispRegs_[0] & 0x80u) != 0;
    st.voiceModeLed   = (dispRegs_[1] & 0x80u) != 0;
    st.beatGreenLed   = (dispRegs_[4] & 0x80u) != 0;
    st.beatRedLed     = (dispRegs_[5] & 0x80u) != 0;
    st.synthDotLed    = (dispRegs_[6] & 0x80u) != 0;
    st.seqLeds        = dispRegs_[8];
    st.bankLeds       = dispRegs_[9];
    st.effectLeds     = dispRegs_[10];
    st.synchroLed     = (dispRegs_[11] & 0x04u) != 0;
    st.stereoChorusHw = chorus_.isEnabled();

    st.currentVoice      = readSram(0x2585);
    st.currentStyle      = readSram(0x2586);
    st.currentTempo      = readSram(0x25AC);
    st.currentSynthParam = readSram(0x2587);
    st.drumPadSet        = readSram(0x3F7F) & 0x03u;
    st.rhythmPlaying     = (readSram(0x2137) & 0x01u) != 0;
    st.demoPlaying       = readSram(0x249A) != 0;
    st.voiceSelectMode   = readSram(0x25B8) != 0;
    st.pitchBendAdc      = pitchBendAdc_;

    st.activeFmVoices = opu_.activeVoiceMask();
    for (int i = 0; i < 12; ++i)
        st.fmVoiceLevels[static_cast<size_t>(i)] = opu_.voiceLevel(i);
    st.activeDrumChans = ryp7_.activeChannelMask();
    st.recentDrumWaves = ryp7_.lastTriggeredWaveMask();
    st.peakL = meterPeakL_;
    st.peakR = meterPeakR_;

    if (!romsLoaded_)
        return st;

    const uint8_t v = st.currentVoice;
    if (v < 100) {
        st.activeVoiceBytes = readFactoryVoice(v);
        return st;
    }
    if (v >= 0xFAu && v <= 0xFEu) {
        st.activeVoiceBytes = readCustomVoice(v - 0xFAu);
        return st;
    }
    const size_t base = (0x25B9u - 0x2000u) + 5u * 32u;
    if (base + 32 <= sram_.size())
        std::memcpy(st.activeVoiceBytes.data(), &sram_[base], 32);
    return st;
}

std::vector<uint8_t> Pss680Board::saveLiveEditState() const {
    std::vector<uint8_t> out(kLiveEditSize);
    copyLiveEditState(out.data());
    return out;
}

void Pss680Board::copyLiveEditState(uint8_t* dst) const noexcept {
    // Store TC5565 SRAM + safe metadata only; never snapshot live 65C02 stack ($0000-$01FF) or romBank_.
    if (dst == nullptr)
        return;
    std::memcpy(dst, kLiveStateMagic, 4);
    dst[4] = kLiveStateVersion;
    dst[5] = readSram(0x2585);
    dst[6] = readSram(0x2586);
    dst[7] = readSram(0x25AC);
    dst[8] = readSram(0x3F7F) & 0x03u;
    dst[9] = dispRegs_[10];
    dst[10] = portD_;
    dst[11] = pitchBendAdc_;
    std::memcpy(dst + 12, sram_.data(), kSramSize);
}

bool Pss680Board::loadLiveEditState(const uint8_t* data, size_t size) {
    if (!data)
        return false;

    uint8_t restoredVoice = 0;
    uint8_t restoredPortD = 0;
    uint8_t restoredPb = 0x40;
    const uint8_t* sramSrc = nullptr;

    const bool isV2 = (size == 12 + kSramSize
                       && std::memcmp(data, kLiveStateMagic, 4) == 0
                       && data[4] == kLiveStateVersion);
    if (isV2) {
        restoredVoice = data[5];
        restoredPortD = data[10];
        restoredPb = data[11] & 0x7Fu;
        sramSrc = data + 12;
    }

    // Safely accept legacy 8719-byte blobs without overwriting live internalRam_ or romBank_.
    const size_t legacySize = kSramSize + internalRam_.size() + dispRegs_.size() + 3;
    if (!isV2 && size == legacySize) {
        sramSrc = data;
        restoredVoice = data[0x2585u - 0x2000u];
        restoredPortD = data[kSramSize + internalRam_.size() + dispRegs_.size()];
        restoredPb = data[kSramSize + internalRam_.size() + dispRegs_.size() + 2] & 0x7Fu;
    }

    if (!sramSrc)
        return false;

    std::memcpy(sram_.data(), sramSrc, kSramSize);
    pitchBendAdc_ = restoredPb;

    if (!romsLoaded_) {
        portD_ = restoredPortD;
        chorus_.setEnabled((portD_ & 0x01u) != 0);
        return true;
    }

    // Warm reset keeps 65C02 zero-page/stack and romBank_ coherent with PC/SP.
    reset(false);
    bootUntilReady();
    pitchBendAdc_ = restoredPb;
    portD_ = restoredPortD;
    chorus_.setEnabled((portD_ & 0x01u) != 0);

    if (restoredVoice >= 250 && restoredVoice <= 254) {
        selectCustomVoiceBank(int(restoredVoice - 249));
        return true;
    }
    if (restoredVoice < 100)
        selectVoiceNumber(int(restoredVoice));
    return true;
}

} // namespace pss680
