#pragma once
#include "dsp/StereoChorus.h"
#include "emu/Pss680Board.h"
#include "emu/Pss680Sysex.h"
#include "src/Pss680Params.h"
#include <array>
#include <cstdint>

namespace pss680 {

// Pure C++17 standalone 24-voice FM (2x YM3420BF) + Stereo Chorus + fallback percussion engine.
// Drives real Ym3420Opu hardware silicon directly from 33-byte Format 00H patches
// whenever proprietary ROMs are not supplied.
class Pss680StandaloneFmEngine {
public:
    static constexpr int kNumChips  = 2;
    static constexpr int kNumVoices = kNumChips * Ym3420Opu::kNumVoices;

    Pss680StandaloneFmEngine();

    void prepare(double hostSampleRate);
    void reset();

    void setVoicePatch(const VoicePatch& patch, bool applyDefaultFx = false);
    const VoicePatch& activePatch() const noexcept { return patch_; }

    void setUserBank(int bank0to4, const VoicePatch& patch);
    const VoicePatch& userBank(int bank0to4) const noexcept;

    void setParam(ParamId id, float value);
    float getParam(ParamId id) const noexcept;

    void noteOn(int midiNote, int velocity);
    void noteOff(int midiNote);
    void allNotesOff(bool immediateSilence = false);

    void setPitchBend(float bipolarMinus1ToPlus1);
    float pitchBend() const noexcept { return pitchBend_; }

    void setModWheel(float norm0To1);
    float modWheel() const noexcept { return modWheel_; }

    void setSustainPedal(bool down);
    void setPortamentoSwitch(bool on);
    void resetAllControllers();

    void triggerDrumPad(int set0to3, int pad0to7, float velocity01 = 0.85f);

    // Panel state controls when operating in ROM-less Standalone FM mode
    void setCurrentVoiceIndex(int voice0to99, bool isCustomBank = false, int bankSlot0to4 = 0);
    void setCurrentStyleIndex(int style0to99);
    void setVoiceSelectMode(bool voiceMode);
    bool pressKeypadDigit(int digit0to9, int& outCompletedValue, bool& outIsVoice);
    void setDrumSet(int set0to3);
    void toggleEffect(int eff0to5);
    void stepValue(int delta);
    void pressSynthButton(int hwBtn0to5);
    void pressFuncButton(int func0to6);
    void setAccompMode(int mode0to2);
    void toggleOrchMute(int orch0to3);
    bool consumePendingBulkDump() noexcept;

    void renderAudioMulti(float* mainL, float* mainR,
                          float* fmOutL, float* fmOutR,
                          float* drumOutL, float* drumOutR,
                          int numSamples);

    Pss680Board::PanelState getPanelState() const;
    const Ym3420Opu& opu(int chipIdx = 0) const noexcept {
        return opu_[static_cast<size_t>(std::clamp(chipIdx, 0, kNumChips - 1))];
    }

private:
    struct VoiceSlot {
        bool   active      = false;
        bool   keyDown     = false;
        bool   sustained   = false;
        bool   isDuetChild = false;
        int    parentNote  = -1;
        int    midiNote    = 60;
        int    velocity    = 100;
        double currentNote = 60.0;
        double targetNote  = 60.0;
        double ageSec      = 0.0;
        uint64_t order     = 0;
    };

    struct SynthDrumVoice {
        bool  active = false;
        int   waveIdx = 0;
        float phase = 0.0f;
        float freq = 100.0f;
        float pitchDecay = 0.995f;
        float env = 0.0f;
        float envDecay = 0.995f;
        float noiseMix = 0.0f;
        float gainL = 0.5f;
        float gainR = 0.5f;
    };

    void writeVoicePitch(int voiceIdx, double fractionalMidiNote);
    void writeVoicePatchRegs(int voiceIdx, int midiNote, int velocity);
    void writeGlobalLfoRegs();
    void updateActiveVoicesControlRate(double dtSec);
    int  allocateVoiceSlot(int midiNote);
    void triggerSingleSlot(int slotIdx, int midiNote, int velocity, bool isDuetChild, int parentNote);
    void releaseSingleSlot(int slotIdx);
    void renderSynthDrumsSample(float& outL, float& outR);
    void updateDisplayStrings(Pss680Board::PanelState& st) const;

    std::array<Ym3420Opu, kNumChips> opu_{};
    StereoChorus chorus_;
    VoicePatch patch_{};
    std::array<VoicePatch, 5> userBanks_{};
    std::array<VoiceSlot, kNumVoices> slots_{};
    std::array<SynthDrumVoice, 8> drumVoices_{};

    struct MonoBiquad {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;
        void reset() { z1 = z2 = 0.0f; }
    };
    double hostSampleRate_ = 48000.0;
    double fmPhaseAccum_   = 0.0;
    int    controlLeft_    = 0;
    float  fmHist_[4]{};
    MonoBiquad recon1_{};
    MonoBiquad recon2_{};
    float  analogLpL_      = 0.0f;
    float  analogLpR_      = 0.0f;
    float  analogLpAlpha_  = 0.72f;
    uint32_t noiseState_   = 0x12345678u;
    uint64_t noteSeq_      = 0;

    float  pitchBend_       = 0.0f;
    float  modWheel_        = 0.0f;
    int    pitchBendRange_  = 1;
    int    lfoWave_         = 2;
    bool   sustainPedal_    = false;
    bool   ccPortamento_    = false;
    double lastPlayedNote_  = 60.0;
    bool   hasLastNote_     = false;

    bool  fxVibrato_        = true;
    bool  fxSustain_        = false;
    bool  fxReverb_         = false;
    bool  fxPortamento_     = false;
    int   portamentoSpeed_  = 3;
    bool  fxChorus_         = false;
    bool  fxDuet_           = false;

    bool  analogLpf_        = true;
    float fmLevel_          = 1.0f;
    float drumLevel_        = 1.0f;
    LinearGainRamp fmLevelRamp_{};
    LinearGainRamp drumLevelRamp_{};
    float masterVolume_     = 0.90f;

    int   currentVoice_     = 0;
    int   currentStyle_     = 0;
    int   currentTempo_     = 120;
    int   currentSynthParam_= 9;
    int   transpose_        = 0;
    int   tuning_           = 0;
    int   melodyVol_        = 8;
    bool  midiMode99_       = false;
    int   rxFilterCh_       = 1;
    uint16_t rxFilterMask_  = 0xFFFFu;
    int   transmitCh_       = 1;
    bool  bulkDumpStandby_  = false;
    bool  pendingBulkDump_  = false;
    int   drumSet_          = 0;
    int   accompMode_       = 0;
    uint8_t orchMask_       = 0x0Fu;
    bool  voiceSelectMode_  = true;
    int   pendingKeypadTens_= -1;
    bool  customBankActive_ = false;
    int   activeBankSlot_   = 0;
    uint32_t recentDrums_   = 0;

    float meterPeakL_       = 0.0f;
    float meterPeakR_       = 0.0f;
};

} // namespace pss680
