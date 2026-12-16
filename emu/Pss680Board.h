#pragma once
#include "dsp/StereoChorus.h"
#include "emu/Cpu65c02.h"
#include "emu/Ym3419Ryp7.h"
#include "emu/Ym3420Opu.h"
#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace pss680 {

// Complete hardware-level Yamaha PortaSound PSS-680 Mainboard Emulator.
//
// Executes the genuine 256 KB Yamaha XE416D00 65C02 firmware ROM and 256 KB XE405B00
// PCM drum wave ROM in lockstep across:
//   - Yamaha YM3420BF ("OPU"): 65C02 CPU + 12-voice 2-op FM synth + 4x 12-bit timers + MIDI UART
//   - Yamaha YM3419B ("RYP7"): 8-channel 32-wave 8/12-bit PCM drum synthesizer @ 23,800 Hz
//   - Yamaha XE415A0 Gate Array: ROM bank switching ($1800), panel switch matrix ($1801-$1802),
//     12-register 7-segment & LED driver ($1803-$180E), 7-bit pitch bend ADC ($1810)
//   - Toshiba TC5565APL-12 8 KB battery-backed SRAM ($2000-$3FFF)
//   - Analog Stereo Chorus controlled live by YM3420 Port D bit 0 ($031B & 0x01)
class Pss680Board {
public:
    static constexpr size_t kProgRomSize = 262144; // 256 KB (16 x 16 KB banks)
    static constexpr size_t kWaveRomSize = 262144; // 256 KB (32 PCM waves)
    static constexpr size_t kSramSize    = 8192;   // 8 KB ($2000..$3FFF)
    static constexpr int    kCpuCyclesPerFmSample = 32; // ~1.833 MHz 65C02 bus (5.5 MHz / 3)

    // Decoded hardware front-panel state snapshot (safe to copy to UI thread)
    struct PanelState {
        std::array<uint8_t, 12> dispRegs{};   // Raw $1803..$180E LED/7-segment latches
        std::string leftDisplay;              // 2-digit Voice/Style LED ("00".."99", "b1".."b5", "ch")
        std::string rightDisplay;             // 3-digit Tempo/Param/Error LED ("120", "0.31", "Err", "FUL")
        bool voiceModeLed   = true;           // dispRegs[0] bit 7
        bool styleModeLed   = false;          // dispRegs[1] bit 7
        bool beatRedLed     = false;          // dispRegs[5] bit 7 (beat 1)
        bool beatGreenLed   = false;          // dispRegs[4] bit 7 (beats 2..4)
        bool synthDotLed    = false;          // dispRegs[6] bit 7 (synth edit active)
        bool synchroLed     = false;          // dispRegs[11] bit 0
        uint8_t effectLeds  = 0;              // dispRegs[10] bits 0..5: Vib, Sus, Rev, Port, Chorus, Duet
        uint8_t bankLeds    = 0;              // dispRegs[9] bits 0..4: Custom Banks 1..5
        uint8_t seqLeds     = 0;              // dispRegs[8] bits 0..7: Song/Drummer/Track LEDs
        bool stereoChorusHw = false;          // Live Port D bit 0 ($031B & 0x01)

        // Firmware live RAM inspection (pure read-only telemetry)
        uint8_t currentVoice     = 0;         // $2585 / $2586 (0..99 or 250..254 = Custom 1..5)
        uint8_t currentStyle     = 0;         // $208A / $2586 style index
        uint8_t currentTempo     = 120;       // $25AC (40..240 BPM)
        uint8_t currentSynthParam= 9;         // $2587 (0..8 = Synth param, 9+ = Tempo/normal)
        uint8_t drumPadSet       = 0;         // $3F7F (0..3 = Set A..D)
        bool    rhythmPlaying    = false;     // ($2137 & 1) != 0
        bool    demoPlaying      = false;     // $249A != 0
        bool    voiceSelectMode  = true;      // $25B8 != 0
        uint8_t pitchBendAdc     = 0x40;      // 0..127 (0x40 = center)

        // Live sound engine meters
        uint16_t activeFmVoices  = 0;         // 12-bit active YM3420 voice mask
        std::array<float, 12> fmVoiceLevels{};
        uint8_t  activeDrumChans = 0;         // 8-bit active YM3419 channel mask
        uint32_t recentDrumWaves = 0;         // 32-bit triggered drum wave mask
        float    peakL           = 0.0f;
        float    peakR           = 0.0f;

        // Current edited/active voice FM parameters (read from live SRAM/ROM for visual inspector)
        std::array<uint8_t, 32> activeVoiceBytes{};
    };

    Pss680Board();

    bool loadRoms(const std::vector<uint8_t>& progRom, const std::vector<uint8_t>& waveRom);
    bool loadRomsFromDir(const std::string& dirPath);
    bool isLoaded() const { return romsLoaded_; }

    void prepare(double hostSampleRate);
    void reset(bool clearNvram = false);
    // Advance emulated CPU silently until cold-boot power-on sequence completes (~350 ms)
    void bootUntilReady(int maxMs = 450);

    // Render stereo audio while executing the real 65C02 firmware + YM3420 + YM3419 + Stereo Chorus
    void renderAudio(float* outL, float* outR, int numSamples);
    void renderAudioMulti(float* mainL, float* mainR,
                          float* fmOutL, float* fmOutR,
                          float* drumOutL, float* drumOutR,
                          int numSamples);

    // ---- Hardware Input Interfaces ----
    // 1. MIDI IN (feeds YM3420 UART RX @ 31,250 bps or Turbo mode -> firmware MIDI parser + SysEx!)
    void setTurboMidi(bool turbo) { turboMidi_ = turbo; }
    bool turboMidi() const { return turboMidi_; }
    void sendMidiByte(uint8_t byte);
    void sendMidiMessage(const uint8_t* data, size_t len);
    // Drain any MIDI OUT bytes transmitted by the firmware on UART TX ($0328)
    bool popMidiOutByte(uint8_t& outByte);

    // 2. Physical 11x8 Keyboard / Drum Pad / Transport Matrix ($0319/$031A -> $0318)
    //    Rows 0..10, bits 0..5 = 61 keys (MIDI 36..96, C2..C7)
    //    Bits 6..7 = Drum Pads, Mode/Set A-D, Start/Stop, Intro/Fill, Synchro, Tempo/Value +/-
    void setKeyMatrixBit(int row, int bit, bool pressed);
    void setKeyboardKey(int keyIndex0to60, bool pressed);
    void clearKeyboardMatrix();

    // 3. Physical 10x8 Front Panel Switch Matrix ($1801/$1802 -> $0318)
    void setPanelSwitch(int row, int bit, bool pressed);
    void pulsePanelSwitch(int row, int bit, int holdFmSamples = 2400, int delayFmSamples = 0);
    void pulseKeyMatrixBit(int row, int bit, int holdFmSamples = 2400, int delayFmSamples = 0);
    void clearPanelSwitches();

    // 4. Physical Pitch Bend Wheel ADC ($1810: 0..127, center = 64 / 0x40)
    void setPitchBendAdc(uint8_t adc0to127);
    void setPitchBendNormalized(float bipolarMinus1ToPlus1);

    // 5. High-level Hardware Convenience Controls (drive real physical switches / MIDI / SysEx)
    void pressEffectButton(int effectIdx0to5);    // 0:Vib 1:Sus 2:Rev 3:Port 4:Chorus 5:Duet
    void pressDrumPad(int padIdx0to7);            // 8 hand percussion pads (uses active Set A..D)
    void selectDrumSet(int setIdx0to3);           // 0:Set A, 1:Set B, 2:Set C, 3:Set D
    void pressKeypadDigit(int digit0to9, int delayFmSamples = 0);
    void pressVoiceMode();                        // Panel R4 B7 (Voice LED ON)
    void pressStyleMode();                        // Panel R4 B6 (Style LED ON)
    void selectVoiceNumber(int voice0to99);       // Selects Voice 00..99 via MIDI PC
    void selectStyleNumber(int style0to99);       // Enters Style mode & keys in 2 digits via real panel
    void selectCustomVoiceBank(int bank1to5);     // Custom Voice Banks 1..5
    void pressStoreToBank(int bank1to5);          // Holds STORE + presses Bank 1..5 to save edited patch
    void pressDemoButton();                       // Triggers built-in demo song
    void pressStartStop();                        // Rhythm Start / Stop (Key R6 B6)
    void pressSynchroStart();                     // Synchro Start (Key R6 B7)
    void pressIntroFill();                        // Intro / Ending (Key R7 B6)
    void pressFillIn(int fill1to3);               // Fill-In 1/2/3 (Key R7/R8/R9 B7)
    void pressAccompMode(int mode0to2);           // 0:Normal, 1:Single Finger, 2:Fingered (Panel R0 B5..7)
    void pressOrchMute(int orchIdx0to3);          // Orchestration mute buttons (R1 B6/7, R2 B6/7)
    void pressValueStep(int delta);               // Value / Tempo -1 / +1 (Key R10 B7 / B6)
    void pressSynthButton(int btn0to5);           // Digital Synthesizer 6 hardware buttons (R5 B0..5)
    void pressFuncButton(int func0to6);           // Tempo/Vol/Trans/Tune/MidiCh/MidiCtrl/Dump (R7 B0..6)
    void triggerBulkDump();                       // Sends full Yamaha SysEx bulk dump to MIDI OUT
    void triggerDirectDrumWave(int waveId0to31, uint8_t velocity = 110);

    // Yamaha PSS-680 MIDI SysEx Format 00 (32-byte Custom Voice Bank 0..4, 72-byte F0 43 76 00 ... F7)
    static std::vector<uint8_t> buildVoiceSysEx(int bank0to4, const std::array<uint8_t, 32>& voice32);
    static bool parseVoiceSysEx(const uint8_t* data, size_t len, int& outBank0to4, std::array<uint8_t, 32>& outVoice32);
    std::array<uint8_t, 32> readFactoryVoice(int voice0to99) const;
    std::array<uint8_t, 32> readCustomVoice(int bank0to4) const;
    void sendVoiceSysExToBank(int bank0to4, const std::array<uint8_t, 32>& voice32);

    // 6. NVRAM ($2000..$3FFF, 8 KB battery-backed SRAM) & Live Edit-Buffer save/restore
    const std::array<uint8_t, kSramSize>& sram() const { return sram_; }
    void loadSram(const uint8_t* data, size_t size);
    std::vector<uint8_t> saveLiveEditState() const;
    bool loadLiveEditState(const uint8_t* data, size_t size);

    // 7. Live Hardware Telemetry & Inspection
    PanelState getPanelState() const;
    const Cpu65c02&   cpu()  const { return cpu_; }
    const Ym3420Opu&  opu()  const { return opu_; }
    const Ym3419Ryp7& ryp7() const { return ryp7_; }
    uint8_t readSram(uint16_t addr) const { return (addr >= 0x2000 && addr < 0x4000) ? sram_[addr - 0x2000] : 0; }
    uint8_t readProgRom(size_t offset) const { return (offset < progRom_.size()) ? progRom_[offset] : 0xFF; }

    // Decode a single 7-segment byte ($1803..$1809) to readable ASCII character
    static char decode7Seg(uint8_t segByte);

private:
    uint8_t busRead(uint16_t addr);
    void    busWrite(uint16_t addr, uint8_t val);
    void    updateIrqLine();
    void    stepFmSample();
    void    tickPulses();

    struct TimedPulse {
        bool isKeyMatrix = false;
        int  row = 0;
        int  bit = 0;
        int  delaySamples = 0;
        int  remainingSamples = 0;
        bool active = false;
    };

    Cpu65c02     cpu_;
    Ym3420Opu    opu_;
    Ym3419Ryp7   ryp7_;
    StereoChorus chorus_;

    std::vector<uint8_t> progRom_;
    bool romsLoaded_ = false;

    std::array<uint8_t, 512>       internalRam_{}; // $0000..$01FF
    std::array<uint8_t, kSramSize> sram_{};        // $2000..$3FFF

    // Gate array & OPU I/O registers
    uint8_t romBank_     = 2;    // $1800 & 0x0F (default 2)
    uint8_t reg0300_     = 0;
    uint8_t portDirA_    = 0;    // $0310
    uint8_t portDirB_    = 0xFF; // $0311
    uint8_t portDirC_    = 0xFF; // $0312
    uint8_t portDirD_    = 0xFF; // $0313
    uint8_t keyStrobeLo_ = 0xFF; // $0319 (active-low rows 0..7)
    uint8_t keyStrobeHi_ = 0xFF; // $031A (active-low rows 8..10)
    uint8_t portD_       = 0x00; // $031B (bit 0 = Stereo Chorus!)
    uint8_t panelStrobeLo_ = 0;  // $1801 (active-high rows 0..7)
    uint8_t panelStrobeHi_ = 0;  // $1802 (active-high rows 8..9)
    std::array<uint8_t, 12> dispRegs_{}; // $1803..$180E
    uint8_t pitchBendAdc_ = 0x40; // $1810 (center)
    uint8_t batteryStatus_= 0x00; // $1811 (0 = healthy)

    // Switch matrices (bit = 1 means physically pressed)
    std::array<uint8_t, 11> keyMatrix_{};
    std::array<uint8_t, 10> panelMatrix_{};
    std::vector<TimedPulse> activePulses_;

    // MIDI UART ($0320/$0321/$0327/$0328 @ 31,250 bps or Turbo) — zero-alloc fixed circular rings
    static constexpr size_t kMidiRingCap = 16384;
    std::array<uint8_t, kMidiRingCap> midiRxRing_{};
    size_t midiRxHead_ = 0;
    size_t midiRxTail_ = 0;
    std::array<uint8_t, kMidiRingCap> midiTxRing_{};
    size_t midiTxHead_ = 0;
    size_t midiTxTail_ = 0;
    uint8_t uartRxByte_   = 0;
    bool    uartRxReady_  = false;
    uint8_t uartCtrl_     = 0x1A; // $0327 (bit 3 = RX IRQ, bit 2 = TX IRQ)
    int     uartRxTimer_  = 0;    // ~18 FM samples per 31.25kbps byte (320 us)
    int     uartTxTimer_  = 0;
    bool    turboMidi_    = false;

    // Resampling state between YM3420 native 57,291.67 Hz and host sample rate
    double hostSampleRate_ = 48000.0;
    double fmPhaseAccum_   = 0.0;
    float  fmPrevSample_   = 0.0f;
    float  fmCurrSample_   = 0.0f;
    float  meterPeakL_     = 0.0f;
    float  meterPeakR_     = 0.0f;
};

} // namespace pss680
