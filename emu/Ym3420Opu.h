#pragma once
#include <array>
#include <cstdint>

namespace pss680 {

// Hardware-level Yamaha YM3420BF ("OPU") 12-voice, 2-operator FM Tone Generator
// + 4 x 12-bit hardware timers + global LFO.
//
// Master clock: 5.500 MHz
// Native FM sample rate: 5,500,000 / 96 = 57,291.6667 Hz
// Hardware timer clock:  5,500,000 / 192 = 28,645.8333 Hz
//
// 12 voices are organized as 6 hardware groups (g = 0..5) x 2 sub-voices (s = 0..1),
// logical voice index v = g * 2 + s (0..11), each having 2 operators (0=Modulator, 1=Carrier).
class Ym3420Opu {
public:
    static constexpr double kMasterClock = 5500000.0;
    static constexpr double kSampleRate  = kMasterClock / 96.0;   // 57,291.6667 Hz
    static constexpr double kTimerRate   = kMasterClock / 192.0;  // 28,645.8333 Hz
    static constexpr int    kNumVoices   = 12;
    static constexpr int    kNumGroups   = 6;

    enum class EgState : uint8_t {
        kOff = 0,
        kAttack,
        kDecay1,
        kDecay2,
        kRelease,
        kReverbTail,
    };

    struct Operator {
        // Latched register fields
        uint8_t mul      = 1;     // $40/$48 bits 3..0 (0 => 0.5x, 1..15 => 1x..15x)
        uint8_t dt1Mag   = 0;     // $40/$48 bits 6..4 (0..7)
        bool    dt1Neg   = false; // $40/$48 bit 7
        uint8_t tl       = 0x7F;  // $60/$68 bits 6..0 (0..127, 0.75 dB/step)
        bool    egReverb = false; // $60/$68 bit 7 (hardware EG pseudo-reverb tail)
        uint8_t rks      = 0;     // $80/$88 bits 7..6 (0..3)
        uint8_t ar       = 0;     // $80/$88 bits 5..0 (0..63)
        bool    amEn     = false; // $A0/$A8 bit 7
        uint8_t d1r      = 0;     // $A0/$A8 bits 5..0 (0..63)
        uint8_t sinTbl   = 0;     // $C0/$C8 bits 7..6 (0=Sine, 1=Sin^2, 2=HalfSin, 3=HalfSin^2)
        uint8_t d2r      = 0;     // $C0/$C8 bits 5..0 (0..63)
        uint8_t d1l      = 0;     // $E0/$E8 bits 7..4 (0..15)
        uint8_t rr       = 8;     // $E0/$E8 bits 3..0 (0..15)

        // Live synthesis state
        uint32_t phase   = 0;     // 20-bit phase accumulator (top 10 bits = wave index)
        uint16_t egAtt   = 0x3FF; // 10-bit envelope attenuation (0=max, 1023=silent)
        EgState  egState = EgState::kOff;
        bool     keyOn   = false;
        int32_t  fb0     = 0;
        int32_t  fb1     = 0;
        int32_t  lastOut = 0;
    };

    struct Voice {
        uint16_t fnum      = 0;     // 13-bit F-Number (0..8191)
        uint8_t  block     = 0;     // 3-bit octave block (0..7)
        uint8_t  feedback  = 0;     // 3-bit modulator feedback (0..7)
        bool     outEnable = false; // $20 bit 6
        uint8_t  pms       = 0;     // $18 bits 6..4 (0..7)
        uint8_t  ams       = 0;     // $18 bits 1..0 (0..3)
        Operator op[2];             // op[0] = Modulator, op[1] = Carrier
    };

    struct Timer {
        uint16_t reload    = 0x011D; // 12-bit reload value
        uint16_t counter   = 0x011D;
        bool     running   = false;
        bool     irqEnable = false;
        bool     overflow  = false;
    };

    Ym3420Opu();

    void reset();

    // Memory-mapped register bus ($0200..$02FF -> reg 0x00..0xFF)
    uint8_t readStatus();
    void    writeReg(uint8_t reg, uint8_t val);

    // Returns true if any enabled hardware timer has overflowed (drives 65C02 /IRQ)
    bool irqPending() const;

    // Advance one native FM sample (57,291.6667 Hz) and return mono float output (-1..+1 nominal)
    float clockSample();

    // Inspection helpers for UI telemetry & verification tests
    const Voice& voice(int idx) const { return voices_[idx]; }
    uint16_t activeVoiceMask() const;
    float    voiceLevel(int idx) const;
    uint8_t  rawReg(uint8_t reg) const { return rawRegs_[reg]; }
    const Timer& timer(int idx) const { return timers_[idx]; }

private:
    void initTables();
    void updateKeyOn(int voiceIdx, int opIdx, bool on);
    void clockTimers();
    void clockLfo();
    void clockEg();
    int32_t evalOperator(const Operator& op, uint32_t phase10, uint16_t amAtt) const;
    uint8_t calcKeyCode(uint16_t fnum, uint8_t block) const;
    void advanceOpEg(Operator& op, uint8_t keyCode);

    std::array<Voice, kNumVoices> voices_{};
    std::array<Timer, 4>          timers_{};
    std::array<uint8_t, 6>        groupMix_{};
    std::array<uint8_t, 256>      rawRegs_{};

    // Global LFO ($16 freq, $17 AMD/PMD, $1E waveform)
    uint8_t  lfoFreq_     = 0x2E;
    uint8_t  lfoAmd_      = 0x0B;
    uint8_t  lfoPmd_      = 0x1F;
    uint8_t  lfoWave_     = 0x02; // 2 = triangle
    uint32_t lfoPhaseAcc_ = 0;    // 24-bit accumulator
    uint8_t  lfoStep_     = 0;    // 0..255
    uint8_t  lfoAmOut_    = 0;    // 0..127
    int8_t   lfoPmOut_    = 0;    // -64..+63
    uint32_t lfoLfsr_     = 0x1FFFFu;

    uint32_t sampleCounter_ = 0;
    uint32_t egClockDiv_    = 0;
    uint32_t egCounter_     = 0;
    uint8_t  busyCycles_    = 0;

    // DC blocking filter + gentle 18.5 kHz analog DAC reconstruction LPF on FM output
    float dcX1_  = 0.0f;
    float dcY1_  = 0.0f;
    float dacLp_ = 0.0f;

    // Yamaha log-sine (quarter wave, 256 entries) and exp (256 entries) lookup tables
    std::array<uint16_t, 256> logSinTable_{};
    std::array<uint16_t, 256> expTable_{};
};

} // namespace pss680
