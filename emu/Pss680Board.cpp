#include "emu/Pss680Board.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace pss680 {

namespace {

bool readBinaryFile(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) return false;
    auto sz = f.tellg();
    if (sz <= 0) return false;
    out.resize(size_t(sz));
    f.seekg(0, std::ios::beg);
    return bool(f.read(reinterpret_cast<char*>(out.data()), sz));
}

} // namespace

Pss680Board::Pss680Board() {
    cpu_.setBus(
        [this](uint16_t addr) -> uint8_t { return busRead(addr); },
        [this](uint16_t addr, uint8_t val) { busWrite(addr, val); });
    chorus_.prepare(hostSampleRate_);
}

bool Pss680Board::loadRoms(const std::vector<uint8_t>& progRom, const std::vector<uint8_t>& waveRom) {
    if (progRom.size() < 0x10000 || waveRom.size() < 0x1000) {
        return false;
    }
    progRom_.assign(kProgRomSize, 0xFF);
    std::memcpy(progRom_.data(), progRom.data(), std::min(progRom.size(), kProgRomSize));

    if (!ryp7_.loadWaveRom(waveRom.data(), waveRom.size())) {
        return false;
    }

    romsLoaded_ = true;
    reset(true);
    return true;
}

bool Pss680Board::loadRomsFromDir(const std::string& dirPath) {
    std::vector<uint8_t> prog, wave;
    std::string sep = (!dirPath.empty() && (dirPath.back() == '/' || dirPath.back() == '\\')) ? "" : "/";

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
        if (readBinaryFile(dirPath + sep + n, prog)) { foundProg = true; break; }
    }
    bool foundWave = false;
    for (const char* n : waveNames) {
        if (readBinaryFile(dirPath + sep + n, wave)) { foundWave = true; break; }
    }
    if (!foundProg || !foundWave) return false;
    return loadRoms(prog, wave);
}

void Pss680Board::prepare(double hostSampleRate) {
    hostSampleRate_ = (hostSampleRate > 8000.0) ? hostSampleRate : 48000.0;
    chorus_.prepare(hostSampleRate_);
}

void Pss680Board::reset(bool clearNvram) {
    internalRam_.fill(0);
    if (clearNvram) {
        sram_.fill(0);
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
    activePulses_.clear();

    midiRxHead_ = midiRxTail_ = 0;
    midiTxHead_ = midiTxTail_ = 0;
    uartRxByte_ = 0;
    uartRxReady_ = false;
    uartCtrl_ = 0x1A;
    uartRxTimer_ = 0;
    uartTxTimer_ = 0;

    fmPhaseAccum_ = 0.0;
    fmPrevSample_ = 0.0f;
    fmCurrSample_ = 0.0f;
    meterPeakL_ = 0.0f;
    meterPeakR_ = 0.0f;

    opu_.reset();
    ryp7_.reset();
    chorus_.setEnabled(false);
    chorus_.reset();

    if (romsLoaded_) {
        cpu_.reset();
    }
}

void Pss680Board::bootUntilReady(int maxMs) {
    if (!romsLoaded_) return;
    int maxFmSamples = int(Ym3420Opu::kSampleRate * double(maxMs) / 1000.0);
    for (int i = 0; i < maxFmSamples; ++i) {
        stepFmSample();
        // Wait until power-on init completes, left 7-seg displays '00', AND the main loop
        // has sampled the pitch bend ADC ($435B -> $2516 == 0x40 -> right display '120', $2587 == 9).
        if (i > 12000 && readSram(0x2516) == 0x40u && readSram(0x2587) == 0x09u &&
            (dispRegs_[0] & 0x7Fu) != 0 && (dispRegs_[1] & 0x7Fu) != 0 && (dispRegs_[6] & 0x7Fu) != 0) {
            for (int j = 0; j < 2000; ++j) stepFmSample();
            break;
        }
    }
    fmPrevSample_ = 0.0f;
    fmCurrSample_ = 0.0f;
    meterPeakL_ = 0.0f;
    meterPeakR_ = 0.0f;
}

void Pss680Board::loadSram(const uint8_t* data, size_t size) {
    if (!data || size == 0) return;
    std::memcpy(sram_.data(), data, std::min(size, kSramSize));
}

void Pss680Board::updateIrqLine() {
    bool uartRxIrq = uartRxReady_ && ((uartCtrl_ & 0x08u) != 0);
    bool uartTxIrq = (uartTxTimer_ == 0) && ((uartCtrl_ & 0x04u) != 0);
    bool irq = opu_.irqPending() || uartRxIrq || uartTxIrq;
    cpu_.setIrqLine(irq);
}

uint8_t Pss680Board::busRead(uint16_t addr) {
    // $0000..$01FF: Internal 512B OPU RAM (Zero Page + Stack)
    if (addr < 0x0200u) {
        return internalRam_[addr];
    }
    // $0200..$02FF: YM3420 OPU FM Status ($0200)
    if (addr < 0x0300u) {
        if (addr == 0x0200u) {
            return opu_.readStatus();
        }
        return opu_.rawReg(uint8_t(addr & 0xFFu));
    }
    // $0300..$03FF: YM3420 Internal Peripherals (GPIO + MIDI UART)
    if (addr < 0x0400u) {
        switch (addr) {
            case 0x0300: return reg0300_;
            case 0x0310: return portDirA_;
            case 0x0311: return portDirB_;
            case 0x0312: return portDirC_;
            case 0x0313: return portDirD_;
            case 0x0318: {
                // Shared active-LOW open-drain return bus for Keyboard ($0319/$031A active-low)
                // and Front Panel ($1801/$1802 active-high) matrices!
                uint8_t pressed = 0;
                // Keyboard matrix rows 0..7 (active-LOW in keyStrobeLo_)
                for (int r = 0; r < 8; ++r) {
                    if ((keyStrobeLo_ & (1u << r)) == 0) {
                        pressed |= keyMatrix_[r];
                    }
                }
                // Keyboard matrix rows 8..10 (active-LOW in keyStrobeHi_)
                for (int r = 0; r < 3; ++r) {
                    if ((keyStrobeHi_ & (1u << r)) == 0) {
                        pressed |= keyMatrix_[8 + r];
                    }
                }
                // Panel switch matrix rows 0..7 (active-HIGH in panelStrobeLo_)
                for (int r = 0; r < 8; ++r) {
                    if ((panelStrobeLo_ & (1u << r)) != 0) {
                        pressed |= panelMatrix_[r];
                    }
                }
                // Panel switch matrix rows 8..9 (active-HIGH in panelStrobeHi_)
                for (int r = 0; r < 2; ++r) {
                    if ((panelStrobeHi_ & (1u << r)) != 0) {
                        pressed |= panelMatrix_[8 + r];
                    }
                }
                return uint8_t(~pressed);
            }
            case 0x0319: return keyStrobeLo_;
            case 0x031A: return keyStrobeHi_;
            case 0x031B: return portD_;
            case 0x0320: {
                // MIDI UART RX data register
                uint8_t b = uartRxByte_;
                uartRxReady_ = false;
                updateIrqLine();
                return b;
            }
            case 0x0321: {
                // MIDI UART Status: bit7=RX ready, bit6=RX error (0), bit5=TX empty
                uint8_t st = 0;
                if (uartRxReady_) st |= 0x80u;
                if (uartTxTimer_ == 0) st |= 0x20u;
                return st;
            }
            case 0x0327: return uartCtrl_;
            default: return 0xFF;
        }
    }
    // $1800..$181F: External Custom Gate Array (XE415A0)
    if (addr >= 0x1800u && addr < 0x1820u) {
        if (addr == 0x1810u) return pitchBendAdc_;
        if (addr == 0x1811u) return batteryStatus_;
        return 0x00;
    }
    // $2000..$3FFF: 8 KB External SRAM (TC5565APL-12)
    if (addr >= 0x2000u && addr < 0x4000u) {
        return sram_[addr - 0x2000u];
    }
    // $4000..$7FFF: 16 KB Banked ROM Window ($1800 selects bank 0..15)
    if (addr >= 0x4000u && addr < 0x8000u) {
        size_t off = size_t(romBank_) * 0x4000u + size_t(addr - 0x4000u);
        return (off < progRom_.size()) ? progRom_[off] : 0xFF;
    }
    // $8000..$FFFF: 32 KB Fixed ROM (progRom[0x00000..0x07FFF])
    size_t off = size_t(addr - 0x8000u);
    return (off < progRom_.size()) ? progRom_[off] : 0xFF;
}

void Pss680Board::busWrite(uint16_t addr, uint8_t val) {
    // $0000..$01FF: Internal 512B OPU RAM
    if (addr < 0x0200u) {
        internalRam_[addr] = val;
        return;
    }
    // $0200..$02FF: YM3420 OPU FM Registers & Timers
    if (addr < 0x0300u) {
        opu_.writeReg(uint8_t(addr & 0xFFu), val);
        updateIrqLine();
        return;
    }
    // $0300..$03FF: YM3420 Internal Peripherals
    if (addr < 0x0400u) {
        switch (addr) {
            case 0x0300: reg0300_ = val; break;
            case 0x0310: portDirA_ = val; break;
            case 0x0311: portDirB_ = val; break;
            case 0x0312: portDirC_ = val; break;
            case 0x0313: portDirD_ = val; break;
            case 0x0319: keyStrobeLo_ = val; break;
            case 0x031A: keyStrobeHi_ = val; break;
            case 0x031B:
                portD_ = val;
                // Bit 0 physically switches the analog Stereo Chorus circuit on the PSS-680 PCB!
                chorus_.setEnabled((val & 0x01u) != 0);
                break;
            case 0x0327:
                uartCtrl_ = val;
                updateIrqLine();
                break;
            case 0x0328: {
                // MIDI UART TX byte @ 31,250 bps (or 1 FM sample in Turbo mode)
                const size_t next = (midiTxHead_ + 1) & (kMidiRingCap - 1);
                if (next != midiTxTail_) {
                    midiTxRing_[midiTxHead_] = val;
                    midiTxHead_ = next;
                }
                uartTxTimer_ = turboMidi_ ? 1 : 18;
                updateIrqLine();
                break;
            }
            default:
                break;
        }
        return;
    }
    // $1000..$1002: YM3419B (RYP7) PCM Drum Sound Chip
    if (addr >= 0x1000u && addr <= 0x1002u) {
        ryp7_.writeReg(uint8_t(addr - 0x1000u), val);
        return;
    }
    // $1800..$181F: External Custom Gate Array (XE415A0)
    if (addr >= 0x1800u && addr < 0x1820u) {
        if (addr == 0x1800u) {
            romBank_ = val & 0x0Fu;
        } else if (addr == 0x1801u) {
            panelStrobeLo_ = val;
        } else if (addr == 0x1802u) {
            panelStrobeHi_ = val;
        } else if (addr >= 0x1803u && addr <= 0x180Eu) {
            dispRegs_[addr - 0x1803u] = val;
        }
        return;
    }
    // $2000..$3FFF: 8 KB External SRAM (TC5565APL-12)
    if (addr >= 0x2000u && addr < 0x4000u) {
        sram_[addr - 0x2000u] = val;
        return;
    }
}

void Pss680Board::tickPulses() {
    if (activePulses_.empty()) return;
    for (auto it = activePulses_.begin(); it != activePulses_.end(); ) {
        if (!it->active) {
            if (it->delaySamples > 0) {
                --it->delaySamples;
                ++it;
                continue;
            }
            it->active = true;
            if (it->isKeyMatrix) setKeyMatrixBit(it->row, it->bit, true);
            else                 setPanelSwitch(it->row, it->bit, true);
        }
        if (--it->remainingSamples <= 0) {
            if (it->isKeyMatrix) setKeyMatrixBit(it->row, it->bit, false);
            else                 setPanelSwitch(it->row, it->bit, false);
            it = activePulses_.erase(it);
        } else {
            ++it;
        }
    }
}

void Pss680Board::stepFmSample() {
    tickPulses();

    // Pace MIDI UART RX/TX at authentic 31,250 bps (320 us/byte ~= 18.33 FM samples @ 57,291.67 Hz)
    if (uartTxTimer_ > 0) {
        --uartTxTimer_;
    }
    if (uartRxTimer_ > 0) {
        --uartRxTimer_;
    }
    if (!uartRxReady_ && uartRxTimer_ == 0 && midiRxHead_ != midiRxTail_) {
        uartRxByte_ = midiRxRing_[midiRxTail_];
        midiRxTail_ = (midiRxTail_ + 1) & (kMidiRingCap - 1);
        uartRxReady_ = true;
        uartRxTimer_ = turboMidi_ ? 1 : 18;
    }

    // Run 65C02 CPU for 1 FM sample period (~32 CPU cycles @ 1.833 MHz)
    updateIrqLine();
    int budget = kCpuCyclesPerFmSample;
    while (budget > 0) {
        budget -= cpu_.step();
    }

    // Clock YM3420 OPU FM engine + hardware timers
    fmPrevSample_ = fmCurrSample_;
    fmCurrSample_ = opu_.clockSample();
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

    auto softLimit = [](float x) -> float {
        if (x > 0.88f)  return 0.88f + 0.12f * std::tanh((x - 0.88f) * 4.0f);
        if (x < -0.88f) return -0.88f + 0.12f * std::tanh((x + 0.88f) * 4.0f);
        return x;
    };

    for (int i = 0; i < numSamples; ++i) {
        fmPhaseAccum_ += fmStep;
        while (fmPhaseAccum_ >= 1.0) {
            fmPhaseAccum_ -= 1.0;
            stepFmSample();
        }

        float frac = static_cast<float>(fmPhaseAccum_);
        float fmMono = fmPrevSample_ + (fmCurrSample_ - fmPrevSample_) * frac;

        float fmL = 0.0f, fmR = 0.0f;
        chorus_.processSample(fmMono, fmL, fmR);

        float drumL = 0.0f, drumR = 0.0f;
        ryp7_.clockSample(hostSampleRate_, drumL, drumR);

        float sL = softLimit(fmL + drumL);
        float sR = softLimit(fmR + drumR);

        if (mainL) mainL[i] = sL;
        if (mainR) mainR[i] = sR;
        if (fmOutL) fmOutL[i] = softLimit(fmL);
        if (fmOutR) fmOutR[i] = softLimit(fmR);
        if (drumOutL) drumOutL[i] = softLimit(drumL);
        if (drumOutR) drumOutR[i] = softLimit(drumR);

        blockPeakL = std::max(blockPeakL, std::abs(sL));
        blockPeakR = std::max(blockPeakR, std::abs(sR));
    }

    meterPeakL_ = std::max(blockPeakL, meterPeakL_ * 0.88f);
    meterPeakR_ = std::max(blockPeakR, meterPeakR_ * 0.88f);
}

// ---- Hardware Inputs ----

void Pss680Board::sendMidiByte(uint8_t byte) {
    const size_t next = (midiRxHead_ + 1) & (kMidiRingCap - 1);
    if (next != midiRxTail_) {
        midiRxRing_[midiRxHead_] = byte;
        midiRxHead_ = next;
    }
}

void Pss680Board::sendMidiMessage(const uint8_t* data, size_t len) {
    if (!data) return;
    for (size_t i = 0; i < len; ++i) {
        sendMidiByte(data[i]);
    }
}

bool Pss680Board::popMidiOutByte(uint8_t& outByte) {
    if (midiTxHead_ == midiTxTail_) return false;
    outByte = midiTxRing_[midiTxTail_];
    midiTxTail_ = (midiTxTail_ + 1) & (kMidiRingCap - 1);
    return true;
}

void Pss680Board::setKeyMatrixBit(int row, int bit, bool pressed) {
    if (row < 0 || row >= 11 || bit < 0 || bit >= 8) return;
    if (pressed) keyMatrix_[row] |= uint8_t(1u << bit);
    else         keyMatrix_[row] &= uint8_t(~(1u << bit));
}

void Pss680Board::setKeyboardKey(int keyIndex0to60, bool pressed) {
    if (keyIndex0to60 < 0 || keyIndex0to60 > 60) return;
    // Verified bit-exact from ROM Bank 3 $47D6 (Row 0 bit 0 = MIDI 96 C7 .. Row 10 bit 0 = MIDI 36 C2):
    int inv = 60 - keyIndex0to60;
    int row = inv / 6;
    int bit = inv % 6;
    setKeyMatrixBit(row, bit, pressed);
}

void Pss680Board::clearKeyboardMatrix() {
    for (int r = 0; r < 11; ++r) {
        keyMatrix_[r] &= 0xC0u; // preserve non-key switch bits 6..7 if held
    }
}

void Pss680Board::setPanelSwitch(int row, int bit, bool pressed) {
    if (row < 0 || row >= 10 || bit < 0 || bit >= 8) return;
    if (pressed) panelMatrix_[row] |= uint8_t(1u << bit);
    else         panelMatrix_[row] &= uint8_t(~(1u << bit));
}

void Pss680Board::pulsePanelSwitch(int row, int bit, int holdFmSamples, int delayFmSamples) {
    if (delayFmSamples <= 0) {
        setPanelSwitch(row, bit, true);
        activePulses_.push_back({ false, row, bit, 0, holdFmSamples, true });
    } else {
        activePulses_.push_back({ false, row, bit, delayFmSamples, holdFmSamples, false });
    }
}

void Pss680Board::pulseKeyMatrixBit(int row, int bit, int holdFmSamples, int delayFmSamples) {
    if (delayFmSamples <= 0) {
        setKeyMatrixBit(row, bit, true);
        activePulses_.push_back({ true, row, bit, 0, holdFmSamples, true });
    } else {
        activePulses_.push_back({ true, row, bit, delayFmSamples, holdFmSamples, false });
    }
}

void Pss680Board::clearPanelSwitches() {
    panelMatrix_.fill(0);
    activePulses_.clear();
}

void Pss680Board::setPitchBendAdc(uint8_t adc0to127) {
    pitchBendAdc_ = adc0to127 & 0x7Fu;
}

void Pss680Board::setPitchBendNormalized(float bipolarMinus1ToPlus1) {
    float v = std::clamp(bipolarMinus1ToPlus1, -1.0f, 1.0f);
    // Map -1..+1 across ADC table $4F79 active region (15..113, center 64)
    int adc = int(std::lround(64.0f + v * 52.0f));
    setPitchBendAdc(uint8_t(std::clamp(adc, 0, 127)));
}

// ---- High-Level Hardware Controls (verified directly from ROM disassembly!) ----

void Pss680Board::pressEffectButton(int effectIdx0to5) {
    // Row 6 ($2018), bits 0..5 -> $DF40:
    // 0: Vibrato, 1: Sustain, 2: Reverb, 3: Portamento, 4: Stereo Chorus, 5: Duet
    if (effectIdx0to5 < 0 || effectIdx0to5 > 5) return;
    pulsePanelSwitch(6, effectIdx0to5);
}

void Pss680Board::pressDrumPad(int padIdx0to7) {
    // Verified from $E1F4..$E272:
    //   Pads 0..5: keyMatrix rows 0..5 bit 6 ($40)
    //   Pad 6: keyMatrix row 4 bit 7 ($80)  ($BE1B,X with X=4 -> $BE1F = $40 = bit 6!)
    //   Pad 7: keyMatrix row 5 bit 7 ($80)  ($BE1B,X with X=5 -> $BE20 = $80 = bit 7!)
    if (padIdx0to7 < 0 || padIdx0to7 > 7) return;
    if (padIdx0to7 < 6) {
        pulseKeyMatrixBit(padIdx0to7, 6);
    } else if (padIdx0to7 == 6) {
        pulseKeyMatrixBit(4, 7);
    } else {
        pulseKeyMatrixBit(5, 7);
    }
}

void Pss680Board::selectDrumSet(int setIdx0to3) {
    // Verified from $E1D3..$E1F3:
    //   keyMatrix rows 0..3 bit 7 ($80) -> sets $3F7F = 0..3 (Percussion Set A/B/C/D!)
    if (setIdx0to3 < 0 || setIdx0to3 > 3) return;
    pulseKeyMatrixBit(setIdx0to3, 7);
}

void Pss680Board::pressKeypadDigit(int digit0to9, int delayFmSamples) {
    if (digit0to9 < 0 || digit0to9 > 9) return;
    int row = (digit0to9 < 5) ? 0 : 1;
    int bit = (digit0to9 < 5) ? digit0to9 : (digit0to9 - 5);
    pulsePanelSwitch(row, bit, 2200, delayFmSamples);
}

void Pss680Board::pressVoiceMode() {
    pulsePanelSwitch(4, 7, 2200);
}

void Pss680Board::pressStyleMode() {
    pulsePanelSwitch(4, 6, 2200);
}

void Pss680Board::selectVoiceNumber(int voice0to99) {
    // Send genuine MIDI Program Change on channel 1 (0xC0, voice)
    int v = std::clamp(voice0to99, 0, 99);
    uint8_t pcMsg[2] = { 0xC0u, uint8_t(v) };
    sendMidiMessage(pcMsg, 2);
}

void Pss680Board::selectStyleNumber(int style0to99) {
    int st = std::clamp(style0to99, 0, 99);
    int tens = st / 10;
    int ones = st % 10;
    // Queue authentic physical button sequence: STYLE -> TENS -> ONES
    // Each hold = 2200 FM samples (~38 ms), gap = 2200 FM samples (~38 ms)
    int t = 0;
    if (readSram(0x25B8) != 0) {
        pulsePanelSwitch(4, 6, 2200, t);
        t += 4400;
    }
    pressKeypadDigit(tens, t);
    t += 4400;
    pressKeypadDigit(ones, t);
}

void Pss680Board::selectCustomVoiceBank(int bank1to5) {
    // Verified from $DB7B ($2014 bits 0..4 -> $DB13 -> Voice Banks 1..5!)
    if (bank1to5 < 1 || bank1to5 > 5) return;
    pulsePanelSwitch(4, bank1to5 - 1);
}

void Pss680Board::pressStoreToBank(int bank1to5) {
    // Real PSS-680 hardware: hold STORE (Panel R4 B5) while pressing Voice Bank 1..5 (Panel R4 B0..4)
    if (bank1to5 < 1 || bank1to5 > 5) return;
    pulsePanelSwitch(4, 5, 5200, 0);
    pulsePanelSwitch(4, bank1to5 - 1, 2400, 1400);
}

void Pss680Board::pressDemoButton() {
    // Verified from $E7FA ($200E bit 5 = Row 1 bit 5 -> toggles built-in Demo Song!)
    pulsePanelSwitch(1, 5);
}

void Pss680Board::pressStartStop() {
    // Verified from $E9B1 ($2068 bit 6 = keyMatrix row 6 bit 6 -> Start/Stop!)
    pulseKeyMatrixBit(6, 6);
}

void Pss680Board::pressSynchroStart() {
    // Verified from $E9D1 ($2068 bit 7 = keyMatrix row 6 bit 7 -> Synchro Start!)
    pulseKeyMatrixBit(6, 7);
}

void Pss680Board::pressIntroFill() {
    // Verified from $E973 ($206A bit 6 = keyMatrix row 7 bit 6 -> Intro / Ending!)
    pulseKeyMatrixBit(7, 6);
}

void Pss680Board::pressFillIn(int fill1to3) {
    // Verified from $EB3A ($206A/$206C/$206E bit 7 = keyMatrix rows 7, 8, 9 bit 7 -> Fill-In 1/2/3!)
    if (fill1to3 < 1 || fill1to3 > 3) return;
    pulseKeyMatrixBit(6 + fill1to3, 7);
}

void Pss680Board::pressAccompMode(int mode0to2) {
    // Verified from ROM $CE3B/$CE4D:
    //   0 = Normal        -> Panel R0 B5 (seq LED 0x20, $259A = 0)
    //   1 = Single Finger -> Panel R0 B7 (seq LED 0x80, $259A = 2, accepts >=1 left-hand key!)
    //   2 = Fingered      -> Panel R0 B6 (seq LED 0x40, $259A = 1, requires >=3 left-hand keys!)
    if (mode0to2 == 0)      pulsePanelSwitch(0, 5);
    else if (mode0to2 == 1) pulsePanelSwitch(0, 7);
    else if (mode0to2 == 2) pulsePanelSwitch(0, 6);
}

void Pss680Board::pressOrchMute(int orchIdx0to3) {
    // Verified live: R1 B6, R1 B7 (bnk LEDs), R2 B6, R2 B7 (eff LEDs bits 6..7)
    if (orchIdx0to3 == 0) pulsePanelSwitch(1, 6);
    else if (orchIdx0to3 == 1) pulsePanelSwitch(1, 7);
    else if (orchIdx0to3 == 2) pulsePanelSwitch(2, 6);
    else if (orchIdx0to3 == 3) pulsePanelSwitch(2, 7);
}

void Pss680Board::pressValueStep(int delta) {
    // Verified from $DBCA ($2070 bits 6 & 7 = keyMatrix row 10 bit 6 = + / bit 7 = -)
    if (delta > 0)      pulseKeyMatrixBit(10, 6);
    else if (delta < 0) pulseKeyMatrixBit(10, 7);
}

void Pss680Board::pressSynthButton(int btn0to5) {
    // Verified from $DB92 ($2016 bits 0..5 = Row 5 bits 0..5 -> 6 Digital Synth buttons!)
    // 0:Attack(0/1), 1:Decay(2/3), 2:Freq(4/5), 3:TotalLvl(8), 4:Feedback(6), 5:ModLvl(7)
    if (btn0to5 < 0 || btn0to5 > 5) return;
    pulsePanelSwitch(5, btn0to5);
}

void Pss680Board::pressFuncButton(int func0to6) {
    // Verified live: Panel R7 B0..6 -> Tempo(9), RhyVol(10), Trans(11), Tune(12), MidiCh(13), MidiCtrl(14), Dump(15)
    if (func0to6 < 0 || func0to6 > 6) return;
    pulsePanelSwitch(7, func0to6);
}

void Pss680Board::triggerBulkDump() {
    // Verified from ROM $E8A9..$E939:
    // 1st press Panel R7 B6 -> selects MIDI Bulk Dump mode ($2587 = 0x0F, 'e 1')
    // 2nd press Panel R7 B6 -> enters Bulk Dump confirmation wait loop ($E8EA..$E90D)
    // Press Key R10 B6 ('+') -> executes $B98F full Yamaha SysEx bulk dump on UART TX ($0328)!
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
    // Exact Yamaha PSS-680 SysEx Format 00 (verified from ROM $B8F3..$B941):
    // F0 43 76 00 <slotHi> <slotLo> <64 nibbles for 32 bytes> <checksum> F7
    int slot = std::clamp(bank0to4, 0, 4);
    std::vector<uint8_t> msg;
    msg.reserve(72);
    msg.push_back(0xF0);
    msg.push_back(0x43);
    msg.push_back(0x76);
    msg.push_back(0x00);

    uint8_t sum = 0;
    auto pushByte = [&](uint8_t b) {
        uint8_t hi = (b >> 4) & 0x0Fu;
        uint8_t lo = b & 0x0Fu;
        sum = uint8_t((sum + hi) & 0x7Fu);
        msg.push_back(hi);
        sum = uint8_t((sum + lo) & 0x7Fu);
        msg.push_back(lo);
    };

    pushByte(uint8_t(slot));
    for (uint8_t b : voice32) {
        pushByte(b);
    }
    uint8_t chk = uint8_t((~sum + 1u) & 0x7Fu);
    msg.push_back(chk);
    msg.push_back(0xF7);
    return msg;
}

bool Pss680Board::parseVoiceSysEx(const uint8_t* data, size_t len, int& outBank0to4, std::array<uint8_t, 32>& outVoice32) {
    if (!data || len != 72) return false;
    if (data[0] != 0xF0 || data[1] != 0x43 || data[2] != 0x76 || data[3] != 0x00 || data[71] != 0xF7) {
        return false;
    }
    uint8_t sum = 0;
    for (size_t i = 4; i < 70; ++i) {
        if (data[i] > 0x0F) return false;
        sum = uint8_t((sum + data[i]) & 0x7Fu);
    }
    uint8_t expectedChk = uint8_t((~sum + 1u) & 0x7Fu);
    if (data[70] != expectedChk) return false;

    int slot = int((data[4] << 4) | data[5]);
    if (slot < 0 || slot > 4) return false;
    outBank0to4 = slot;
    for (size_t i = 0; i < 32; ++i) {
        outVoice32[i] = uint8_t((data[6 + i * 2] << 4) | data[7 + i * 2]);
    }
    return true;
}

std::array<uint8_t, 32> Pss680Board::readFactoryVoice(int voice0to99) const {
    std::array<uint8_t, 32> out{};
    if (!romsLoaded_) return out;
    int v = std::clamp(voice0to99, 0, 99);
    size_t base = 3u * 0x4000u + (0x6ACBu - 0x4000u) + size_t(v) * 32u;
    if (base + 32 <= progRom_.size()) {
        std::memcpy(out.data(), &progRom_[base], 32);
    }
    return out;
}

std::array<uint8_t, 32> Pss680Board::readCustomVoice(int bank0to4) const {
    std::array<uint8_t, 32> out{};
    int slot = std::clamp(bank0to4, 0, 4);
    size_t base = (0x25B9u - 0x2000u) + size_t(slot) * 32u;
    if (base + 32 <= sram_.size()) {
        std::memcpy(out.data(), &sram_[base], 32);
    }
    return out;
}

void Pss680Board::sendVoiceSysExToBank(int bank0to4, const std::array<uint8_t, 32>& voice32) {
    auto msg = buildVoiceSysEx(bank0to4, voice32);
    sendMidiMessage(msg.data(), msg.size());
}

void Pss680Board::triggerDirectDrumWave(int waveId0to31, uint8_t velocity) {
    // Trigger drum via standard MIDI channel 16 (0x9F) drum note lookup from firmware table $C22E,
    // or directly on YM3419 if auditioning a specific raw ROM wave!
    if (waveId0to31 < 0 || waveId0to31 >= 32) return;
    // Find matching MIDI drum note in ROM $C22E..$C257 (notes 0x26..0x4F)
    if (romsLoaded_) {
        for (int i = 0; i < 42; ++i) {
            if (progRom_[0xC22E - 0x8000 + i] == uint8_t(waveId0to31)) {
                uint8_t msg[3] = { 0x9Fu, uint8_t(0x26 + i), velocity };
                sendMidiMessage(msg, 3);
                return;
            }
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

Pss680Board::PanelState Pss680Board::getPanelState() const {
    PanelState st;
    st.dispRegs = dispRegs_;

    // Left 2-digit display: digit 1 (tens = dispRegs[1]), digit 0 (ones = dispRegs[0])
    st.leftDisplay.push_back(decode7Seg(dispRegs_[1]));
    st.leftDisplay.push_back(decode7Seg(dispRegs_[0]));

    // Right 3-digit display: digit 6 (hundreds), digit 5 (tens), digit 4 (ones)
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

    // Read-only live firmware RAM telemetry
    st.currentVoice      = readSram(0x2585);
    st.currentStyle      = readSram(0x2586);
    st.currentTempo      = readSram(0x25AC);
    st.currentSynthParam = readSram(0x2587);
    st.drumPadSet        = readSram(0x3F7F) & 0x03u;
    st.rhythmPlaying     = (readSram(0x2137) & 0x01u) != 0;
    st.demoPlaying       = readSram(0x249A) != 0;
    st.voiceSelectMode   = readSram(0x25B8) != 0;
    st.pitchBendAdc      = pitchBendAdc_;

    st.activeFmVoices  = opu_.activeVoiceMask();
    for (int i = 0; i < 12; ++i) {
        st.fmVoiceLevels[i] = opu_.voiceLevel(i);
    }
    st.activeDrumChans = ryp7_.activeChannelMask();
    st.recentDrumWaves = ryp7_.lastTriggeredWaveMask();
    st.peakL = meterPeakL_;
    st.peakR = meterPeakR_;

    // Copy active voice's 32 FM parameter bytes (from ROM Bank 3 $6ACB for 0..99, or SRAM $25B9 for custom 250..254)
    if (romsLoaded_) {
        uint8_t v = st.currentVoice;
        if (v < 100) {
            st.activeVoiceBytes = readFactoryVoice(v);
        } else if (v >= 0xFAu && v <= 0xFEu) {
            st.activeVoiceBytes = readCustomVoice(v - 0xFAu);
        } else {
            // Live edit buffer (slot 5 at $25B9 + 5*32 = $2659)
            size_t base = (0x25B9u - 0x2000u) + 5u * 32u;
            if (base + 32 <= sram_.size()) {
                std::memcpy(st.activeVoiceBytes.data(), &sram_[base], 32);
            }
        }
    }

    return st;
}

std::vector<uint8_t> Pss680Board::saveLiveEditState() const {
    // 8192B TC5565 SRAM + 512B internal RAM + 12B dispRegs + 1B portD + 1B romBank + 1B pitchBendAdc = 8719 bytes
    std::vector<uint8_t> out;
    out.reserve(kSramSize + internalRam_.size() + dispRegs_.size() + 3);
    out.insert(out.end(), sram_.begin(), sram_.end());
    out.insert(out.end(), internalRam_.begin(), internalRam_.end());
    out.insert(out.end(), dispRegs_.begin(), dispRegs_.end());
    out.push_back(portD_);
    out.push_back(romBank_);
    out.push_back(pitchBendAdc_);
    return out;
}

bool Pss680Board::loadLiveEditState(const uint8_t* data, size_t size) {
    const size_t expected = kSramSize + internalRam_.size() + dispRegs_.size() + 3;
    if (!data || size != expected) return false;
    size_t off = 0;
    std::memcpy(sram_.data(), data + off, kSramSize); off += kSramSize;
    std::memcpy(internalRam_.data(), data + off, internalRam_.size()); off += internalRam_.size();
    std::memcpy(dispRegs_.data(), data + off, dispRegs_.size()); off += dispRegs_.size();
    portD_ = data[off++];
    chorus_.setEnabled((portD_ & 0x01u) != 0);
    romBank_ = data[off++] & 0x0Fu;
    pitchBendAdc_ = data[off++] & 0x7Fu;
    return true;
}

} // namespace pss680
