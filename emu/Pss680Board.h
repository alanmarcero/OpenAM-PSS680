#pragma once
#include <cstddef>
#include "dsp/StereoChorus.h"
#include "emu/Cpu65c02.h"
#include "emu/Ym3419Ryp7.h"
#include "emu/Ym3420Opu.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace pss680 {

struct LinearGainRamp {
    float cur = -1.0f, target = 0.0f, step = 0.0f;
    int len = 240, left = 0;
    void prepare(double sr, float sec = 0.005f) noexcept {
        len = std::max(1, static_cast<int>(std::lround(std::max(1.0, sr) * double(sec))));
        cur = -1.0f;
        left = 0;
    }
    void snap() noexcept { cur = -1.0f; left = 0; }
    float next(float to) noexcept {
        if (cur < 0.0f) {
            cur = target = to;
            left = 0;
        } else if (std::fabs(to - target) > 0.0f) {
            target = to;
            step = (target - cur) / static_cast<float>(len);
            left = len;
        }
        if (left > 0)
            cur = (--left > 0) ? (cur + step) : target;
        return cur;
    }
};

// Hardware-level PSS-680 Mainboard Emulator.
// Executes XE416D00 65C02 firmware + XE405B00 PCM wave ROM across YM3420BF, YM3419B,
// XE415A0 Gate Array, TC5565APL-12 8 KB SRAM, and YM3420 Port D Stereo Chorus.
class Pss680Board {
public:
    static constexpr size_t kProgRomSize = 262144; // 256 KB (16 x 16 KB banks)
    static constexpr size_t kWaveRomSize = 262144; // 256 KB (32 PCM waves)
    static constexpr size_t kSramSize    = 8192;   // 8 KB ($2000..$3FFF)
    static constexpr size_t kLiveEditSize = 12 + kSramSize;
    static constexpr int    kCpuCyclesPerFmSample = 32;

    struct PanelState {
        std::array<uint8_t, 12> dispRegs{};   // Raw $1803..$180E LED/7-segment latches
        std::string leftDisplay;              // 2-digit Voice/Style ("00".."99", "b1".."b5")
        std::string rightDisplay;             // 3-digit Tempo/Parameter & Value ("120", "0.31")
        bool voiceModeLed   = true;           // dispRegs[1] bit 7
        bool styleModeLed   = false;          // dispRegs[0] bit 7
        bool beatRedLed     = false;          // dispRegs[5] bit 7 (left red beat dot)
        bool beatGreenLed   = false;          // dispRegs[4] bit 7 (right red beat dot on 1988 PSS-680)
        bool synthDotLed    = false;          // dispRegs[6] bit 7 (PARAMETER & VALUE dot)
        bool synchroLed     = false;          // dispRegs[11] bit 2 (0x04)
        uint8_t effectLeds  = 0;              // dispRegs[10] bits 0..5: Vib, Sus, Rev, Port, Chorus, Duet
        uint8_t bankLeds    = 0;              // dispRegs[9] bits 0..4: Custom Banks 1..5
        uint8_t seqLeds     = 0;              // dispRegs[8] bits 0..7: Accomp/Song/Track LEDs
        bool stereoChorusHw = false;          // Port D bit 0 ($031B & 0x01)

        uint8_t currentVoice      = 0;        // $2585 (0..99 or 250..254 = Custom 1..5)
        uint8_t currentStyle      = 0;        // $2586
        uint8_t currentTempo      = 120;      // $25AC
        uint8_t currentSynthParam = 9;        // $2587 (0..8 = Synth param, 9..15 = Func)
        uint8_t drumPadSet        = 0;        // $3F7F (0..3 = Set A..D)
        bool    rhythmPlaying     = false;    // ($2137 & 1) != 0
        bool    demoPlaying       = false;    // $249A != 0
        bool    voiceSelectMode   = true;     // $25B8 != 0
        uint8_t pitchBendAdc      = 0x40;     // 0..127 (0x40 = center)

        uint32_t activeFmVoices   = 0;
        std::array<float, 24> fmVoiceLevels{};
        uint8_t  activeDrumChans  = 0;
        uint32_t recentDrumWaves  = 0;
        float    peakL            = 0.0f;
        float    peakR            = 0.0f;

        std::array<uint8_t, 32> activeVoiceBytes{};
    };

    Pss680Board();

    bool loadRoms(const std::vector<uint8_t>& progRom, const std::vector<uint8_t>& waveRom);
    bool loadRomsFromDir(const std::string& dirPath);
    bool isLoaded() const { return romsLoaded_; }

    void prepare(double hostSampleRate);
    void reset(bool clearNvram = false);
    void bootUntilReady(int maxMs = 450);

    void renderAudio(float* outL, float* outR, int numSamples);
    void renderAudioMulti(float* mainL, float* mainR,
                          float* fmOutL, float* fmOutR,
                          float* drumOutL, float* drumOutR,
                          int numSamples);

    void setTurboMidi(bool turbo) { turboMidi_ = turbo; }
    bool turboMidi() const { return turboMidi_; }
    void setMixLevels(float fm, float drum) { fmLevel_ = fm; drumLevel_ = drum; }
    void sendMidiByte(uint8_t byte);
    void sendMidiMessage(const uint8_t* data, size_t len);
    // True when the firmware has read all MIDI input and no panel or key press is in progress.
    bool isInputIdle() const { return midiRxHead_ == midiRxTail_ && !uartRxReady_ && activePulseCount_ == 0; }
    bool popMidiOutByte(uint8_t& outByte);

    void setKeyMatrixBit(int row, int bit, bool pressed);
    void setKeyboardKey(int keyIndex0to60, bool pressed);
    void clearKeyboardMatrix();
    void allVoicesOff();

    void setPanelSwitch(int row, int bit, bool pressed);
    void pulsePanelSwitch(int row, int bit, int holdFmSamples = 2400, int delayFmSamples = 0);
    void pulseKeyMatrixBit(int row, int bit, int holdFmSamples = 2400, int delayFmSamples = 0);
    void clearPanelSwitches();

    void setPitchBendAdc(uint8_t adc0to127);
    void setPitchBendNormalized(float bipolarMinus1ToPlus1);
    void setPitchBendRange(int semitones);
    int pitchBendRange() const noexcept { return pitchBendRange_; }

    void pressEffectButton(int effectIdx0to5);
    void pressDrumPad(int padIdx0to7);
    void selectDrumSet(int setIdx0to3);
    void pressKeypadDigit(int digit0to9, int delayFmSamples = 0);
    void pressVoiceMode();
    void pressStyleMode();
    void selectVoiceNumber(int voice0to99);
    void selectVoiceViaPanel(int voice0to99);
    void selectStyleNumber(int style0to99);
    void selectCustomVoiceBank(int bank1to5);
    void pressStoreToBank(int bank1to5);
    void pressDemoButton();
    void pressStartStop();
    void pressSynchroStart();
    void pressSynchroBreak();
    void pressFillIn(int fill1to3);
    void pressAccompMode(int mode0to2);
    void pressOrchMute(int orchIdx0to3);
    void pressValueStep(int delta);
    void pressSynthButton(int btn0to5);
    void pressFuncButton(int func0to6);
    void triggerBulkDump();
    void triggerDirectDrumWave(int waveId0to31, uint8_t velocity = 110);

    static std::vector<uint8_t> buildVoiceSysEx(int bank0to4, const std::array<uint8_t, 32>& voice32);
    static bool parseVoiceSysEx(const uint8_t* data, size_t len, int& outBank0to4, std::array<uint8_t, 32>& outVoice32);
    std::array<uint8_t, 32> readFactoryVoice(int voice0to99) const;
    std::array<uint8_t, 32> readCustomVoice(int bank0to4) const;
    void writeCustomVoiceSram(int bank0to4, const std::array<uint8_t, 32>& voice32);
    void sendVoiceSysExToBank(int bank0to4, const std::array<uint8_t, 32>& voice32);

    const std::array<uint8_t, kSramSize>& sram() const { return sram_; }
    void loadSram(const uint8_t* data, size_t size);
    std::vector<uint8_t> saveLiveEditState() const;
    void copyLiveEditState(uint8_t* dst) const noexcept;
    bool loadLiveEditState(const uint8_t* data, size_t size);

    PanelState getPanelState() const;
    const Cpu65c02&   cpu()  const { return cpu_; }
    const Ym3420Opu&  opu()  const { return opu_; }
    const Ym3419Ryp7& ryp7() const { return ryp7_; }
    uint8_t readSram(uint16_t addr) const { return (addr >= 0x2000 && addr < 0x4000) ? sram_[addr - 0x2000] : 0; }
    uint8_t readInternalRam(uint16_t addr) const { return (addr < 0x0200u) ? internalRam_[addr] : 0; }
    uint8_t romBank() const { return romBank_; }
    uint8_t readProgRom(size_t offset) const { return (offset < progRom_.size()) ? progRom_[offset] : 0xFF; }

    static char decode7Seg(uint8_t segByte);
    static uint8_t encode7Seg(char ch);
    static constexpr size_t kMidiRingCap = 32768;

private:
    uint8_t busRead(uint16_t addr);
    void    busWrite(uint16_t addr, uint8_t val);
    void    updateIrqLine();
    void    stepFmSample();
    void    tickPulses();
    void    pushPulse(bool isKeyMatrix, int row, int bit, int holdFmSamples, int delayFmSamples);

    struct TimedPulse {
        bool isKeyMatrix = false;
        int  row = 0;
        int  bit = 0;
        int  delaySamples = 0;
        int  remainingSamples = 0;
        bool active = false;
    };

    static constexpr size_t kMaxActivePulses = 64;

    Cpu65c02     cpu_;
    Ym3420Opu    opu_;
    Ym3419Ryp7   ryp7_;
    StereoChorus chorus_;

    std::vector<uint8_t> progRom_;
    bool romsLoaded_ = false;

    std::array<uint8_t, 512>       internalRam_{}; // $0000..$01FF (never clobbered live!)
    std::array<uint8_t, kSramSize> sram_{};        // $2000..$3FFF

    uint8_t romBank_     = 2;
    uint8_t reg0300_     = 0;
    uint8_t portDirA_    = 0;
    uint8_t portDirB_    = 0xFF;
    uint8_t portDirC_    = 0xFF;
    uint8_t portDirD_    = 0xFF;
    uint8_t keyStrobeLo_ = 0xFF;
    uint8_t keyStrobeHi_ = 0xFF;
    uint8_t portD_       = 0x00;
    uint8_t panelStrobeLo_ = 0;
    uint8_t panelStrobeHi_ = 0;
    std::array<uint8_t, 12> dispRegs_{};
    uint8_t pitchBendAdc_ = 0x40;
    int8_t  pitchBendRange_ = 1;
    uint8_t batteryStatus_ = 0x00;

    std::array<uint8_t, 11> keyMatrix_{};
    std::array<uint8_t, 10> panelMatrix_{};
    std::array<TimedPulse, kMaxActivePulses> activePulses_{};
    size_t activePulseCount_ = 0;

    std::array<uint8_t, kMidiRingCap> midiRxRing_{};
    size_t midiRxHead_ = 0;
    size_t midiRxTail_ = 0;
    std::array<uint8_t, kMidiRingCap> midiTxRing_{};
    size_t midiTxHead_ = 0;
    size_t midiTxTail_ = 0;
    uint8_t uartRxByte_   = 0;
    bool    uartRxReady_  = false;
    uint8_t uartCtrl_     = 0x1A;
    int     uartRxTimer_  = 0;
    int     uartTxTimer_  = 0;
    bool    turboMidi_    = false;

    struct MonoBiquad {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;
        void reset() { z1 = z2 = 0.0f; }
    };
    void updateReconFilter();

    double hostSampleRate_ = 48000.0;
    double fmPhaseAccum_   = 0.0;
    int    cpuCycleDebt_   = 0;
    float  fmHist_[4]{};
    MonoBiquad recon1_{};
    MonoBiquad recon2_{};
    float  meterPeakL_     = 0.0f;
    float  meterPeakR_     = 0.0f;
    float  fmLevel_        = 1.0f;
    float  drumLevel_      = 1.0f;
    LinearGainRamp fmLevelRamp_{};
    LinearGainRamp drumLevelRamp_{};
};

} // namespace pss680
