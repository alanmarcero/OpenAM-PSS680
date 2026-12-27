#pragma once

#include "PssMidiOutput.h"
#include "Pss680Params.h"
#include "emu/Pss680Board.h"
#include "emu/Pss680Names.h"
#include "emu/Pss680StandaloneFm.h"
#include "emu/Pss680Sysex.h"
#include "suite/AbSlots.h"
#include "suite/ExtendedSettings.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/LastSessionState.h"
#include "suite/LockFreeQueue.h"
#include "suite/MidiCcMapping.h"
#include "suite/ParameterUndo.h"
#include "suite/PatchBankManager.h"
#include "suite/SafetyLimiter.h"
#include "suite/StandaloneAudioBridge.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

struct DropClassification {
    bool anySupported = false;
    bool hasRom = false;
    bool hasSysex = false;
    bool hasMidi = false;
    bool hasPatch = false;
    bool hasZip = false;
    juce::String bannerText;
};

DropClassification classifyDroppedFiles(const juce::StringArray& files);

class OpenAmPss680Processor : public juce::AudioProcessor,
                              private juce::AudioProcessorValueTreeState::Listener,
                              private juce::Timer {
public:
    struct PresetEntry {
        std::string name;
        std::string category;
        pss680::VoicePatch patch;
    };

    struct PresetBank {
        std::string id;
        std::string name;
        bool readOnly = true;
        std::vector<PresetEntry> presets;
    };

    struct UiSnapshot {
        pss680::Pss680Board::PanelState panel{};
        std::array<float, 128> scopeL{};
        std::array<float, 128> scopeR{};
        std::array<bool, 61>   keysDown{};
        std::array<float, 8>   padGlow{};
        bool        romsLoaded    = false;
        float       pitchBend     = 0.0f;
        float       modWheel      = 0.0f;
        float       masterVolume  = 0.90f;
        float       limiterGrDb   = 0.0f;
        bool        clipped       = false;
        float       cpuLoadPct    = 0.0f;
        int         activeEditBank = 0;
        int         activeBankIdx = 0;
        int         activePatchIdx = 0;
        std::string patchDisplayName;
        std::string statusText;
    };

    OpenAmPss680Processor();
    ~OpenAmPss680Processor() override;

    // juce::AudioProcessor
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OpenAM-PSS680"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    // OP2 Release Rate 0 is EG rate 2: 640 steps of 4096 EG clocks at 19,097 Hz fall 60 dB in 137.3 s.
    // The EG reverb tail is never slower, and the stereo chorus has no feedback.
    double getTailLengthSeconds() const override { return 138.0; }

    int getNumPrograms() override { return 100; }
    int getCurrentProgram() override { return currentProgram_.load(std::memory_order_relaxed); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // ---- Bundled Preset & Bank Accessors ----
    int bankCount() const noexcept { return static_cast<int>(presetBanks_.size()); }
    std::string bankName(int bankIdx) const;
    int bankPatchCount(int bankIdx) const;
    std::string bankPatchName(int bankIdx, int patchIdx) const;
    int activeBankIndex() const noexcept { return activeBankIdx_.load(std::memory_order_relaxed); }
    int activePatchIndex() const noexcept { return activePatchIdx_.load(std::memory_order_relaxed); }
    std::string currentPatchDisplayName() const;
    void uiSelectBankAndPatch(int bankIdx, int patchIdx);
    void uiStepPatch(int delta);

    // ---- Lock-free Hardware & Parameter UI Actions ----
    void uiSelectVoice(int voice0to99);
    void uiSelectStyle(int style0to99);
    void uiSelectCustomBank(int bank1to5);
    void uiPressStoreToBank(int bank1to5);
    void uiPressVoiceMode();
    void uiPressStyleMode();
    void uiPressKeypadDigit(int digit0to9);
    void uiPressEffect(int effect0to5);
    void uiPressDrumPad(int pad0to7, float velocity01 = 0.85f);
    void uiSelectDrumSet(int set0to3);
    void uiPressStartStop();
    void uiPressSynchroStart();
    void uiPressSynchroBreak();
    void uiPressFillIn(int fill1to3);
    void uiPressDemo();
    void uiPressAccompMode(int mode0to2);
    void uiPressOrchMute(int orch0to3);
    void uiPressSynthButton(int hwBtn0to5);
    void uiPressFuncButton(int func0to6);
    void uiPressValueStep(int delta);
    void uiSetPitchBend(float bipolarMinus1ToPlus1);
    void uiSetModWheel(float norm0To1);
    void uiSetMasterVolume(float vol);
    void uiSetKeyboardKey(int key0to60, bool down, int velocity = 110);
    void uiClearAllKeys();
    void uiReboot(bool clearNvram = false);
    void uiTriggerBulkDump();
    void uiSetStatusHint(const char* text);
    void syncPendingUiStateOnMessageThread();
    void uiBeginParamGesture(const juce::String& id);
    void uiEndParamGesture(const juce::String& id);
    void uiSetParamValue(pss680::ParamId id, float plainVal);
    float uiGetParamValue(pss680::ParamId id) const noexcept;
    void pushUndoPoint(const char* tag = "edit");

    // Deep FM Voice SysEx Updates
    void uiUpdateDeepVoice(const pss680::VoicePatch& patch, int targetBank0to4 = -1);
    std::array<uint8_t, 32> uiReadActiveVoiceBytes() const;
    pss680::VoicePatch uiReadActiveVoicePatch() const;

    // ROM, SysEx, MIDI & NVRAM File Operations
    bool loadRomsFromFolderOrZip(const juce::File& fileOrDir);
    bool loadSysexFile(const juce::File& syxFile);
    bool saveCustomBankSysexFile(const juce::File& outFile, int bank0to4);
    bool exportNvramBackup(const juce::File& file);
    bool importNvramBackup(const juce::File& file);
    void autoDiscoverRoms();

    UiSnapshot getUiSnapshot() const;
    suite::HardwareRomInfo buildHardwareRomInfo() const;
    juce::AudioProcessorValueTreeState& apvts() { return apvts_; }

    // Shared Suite Layer API
    MidiCcMapping& midiCc() { return midiCc_; }
    suite::ExtendedSettings getExtendedSettings() const;
    void applyExtendedSettings(const suite::ExtendedSettings& next);
    suite::MtsEspClient& mtsClient() noexcept { return mtsEsp_; }
    suite::PatchBankManager& patchManager() noexcept { return patchManager_; }
    void rebuildPatchManagerBanks();
    bool loadPatchRecord(const suite::PatchRecord& rec);
    bool saveCurrentPatchToUserBank(const juce::String& name, const juce::String& bankId,
                                    const juce::String& category = {});
    void revertToSavedPatch();
    void initPatch();
    void mutateCurrentPatch(float amount);
    void copyPatchToClipboard();
    bool pastePatchFromClipboard();
    bool importPatchFile(const juce::File& file);
    bool exportPatchPackZip(const juce::File& destZip);
    bool createUserPatchBank(const juce::String& name);
    bool renameUserPatchBank(const juce::String& bankId, const juce::String& newName);
    bool duplicateUserPatchBank(const juce::String& bankId);
    bool deleteUserPatchBank(const juce::String& bankId);
    bool performUndo();
    bool performRedo();
    bool canUndo() const;
    bool canRedo() const;
    void selectAbSlot(int slot);
    void copyActiveAbSlot();
    int abActiveSlot() const noexcept { return abSlots_.activeSlot(); }
    bool isPatchDirty() const noexcept { return patchDirty_.load(std::memory_order_relaxed); }
    juce::File renderPreviewWav();
    juce::File renderSeqMidiClip();

    int savedEditorWidth() const noexcept { return savedEditorW_.load(std::memory_order_relaxed); }
    int savedEditorHeight() const noexcept { return savedEditorH_.load(std::memory_order_relaxed); }
    bool savedEditorExpanded() const noexcept { return savedEditorExpanded_.load(std::memory_order_relaxed); }
    void setSavedEditorSize(int w, int h) noexcept {
        savedEditorW_.store(w, std::memory_order_relaxed);
        savedEditorH_.store(h, std::memory_order_relaxed);
    }
    void setSavedEditorExpanded(bool expanded) noexcept {
        savedEditorExpanded_.store(expanded, std::memory_order_relaxed);
    }

    // Test-only seams (redirect storage away from ~/Documents and test try_to_lock miss cleanly)
    void setStorageRootForTest(const juce::File& tempRoot);
    std::unique_lock<std::mutex> lockBoardForTest() { return std::unique_lock<std::mutex>(boardMutex_); }
    suite::LastSessionState& lastSessionForTesting() noexcept { return lastSession_; }
    size_t pendingSysexTxCountForTest() const noexcept { return sysexTxFifo_.sizeApprox(); }
    const std::vector<PresetBank>& presetBanks() const noexcept { return presetBanks_; }

private:
    struct UiCmd {
        enum class Type : uint8_t {
            SelectVoice, SelectStyle, SelectCustomBank, StoreToBank,
            VoiceMode, StyleMode, KeypadDigit, Effect, DrumPad, DrumSet,
            StartStop, SynchroStart, SynchroBreak, FillIn, Demo,
            AccompMode, OrchMute, SynthBtn, FuncBtn, ValueStep,
            PitchBend, ModWheel, KeyState, ClearAllKeys, Reboot, BulkDump,
            ApplyVoicePatch, ApplyParam
        } type = Type::ClearAllKeys;
        int i1 = 0;
        int i2 = 0;
        float f1 = 0.0f;
        bool standaloneApplied = false;
    };

    struct UiSnapshotPod {
        std::array<uint8_t, 12> dispRegs{};
        char leftDisplay[8]{};
        char rightDisplay[8]{};
        bool voiceModeLed = true;
        bool styleModeLed = false;
        bool beatRedLed = false;
        bool beatGreenLed = false;
        bool synthDotLed = false;
        bool synchroLed = false;
        uint8_t effectLeds = 0;
        uint8_t bankLeds = 0;
        uint8_t seqLeds = 0;
        bool stereoChorusHw = false;
        uint8_t currentVoice = 0;
        uint8_t currentStyle = 0;
        uint8_t currentTempo = 120;
        uint8_t currentSynthParam = 9;
        uint8_t drumPadSet = 0;
        bool rhythmPlaying = false;
        bool demoPlaying = false;
        bool voiceSelectMode = true;
        uint8_t pitchBendAdc = 0x40;
        uint32_t activeFmVoices = 0;
        std::array<float, 24> fmVoiceLevels{};
        uint8_t activeDrumChans = 0;
        uint32_t recentDrumWaves = 0;
        float peakL = 0.0f;
        float peakR = 0.0f;
        std::array<uint8_t, 32> activeVoiceBytes{};
        std::array<float, 128> scopeL{};
        std::array<float, 128> scopeR{};
        std::array<bool, 61> keysDown{};
        std::array<float, 8> padGlow{};
        bool romsLoaded = false;
        float pitchBend = 0.0f;
        float modWheel = 0.0f;
        float masterVolume = 0.90f;
        float limiterGrDb = 0.0f;
        bool clipped = false;
        float cpuLoadPct = 0.0f;
        int activeEditBank = 0;
        int activeBankIdx = 0;
        int activePatchIdx = 0;
        pss680::VoicePatch standalonePatch{};
        float standaloneVibrato = 0.0f;
        float standaloneSustain = 0.0f;
        char patchDisplayName[96]{};
        char statusText[160]{};
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void parameterChanged(const juce::String& parameterID, float newValue) override;
    void timerCallback() override;
    void loadBundledPresetBanks();
    void syncApvtsFromVoicePatch(const pss680::VoicePatch& patch, bool respectLocks);
    void publishVoiceEffects();
    pss680::VoicePatch applyLockedParamsToPatch(pss680::VoicePatch patch) const;
    void syncStandaloneParamsFromApvtsLocked();
    bool tryLoadRomsFromZip(const juce::File& zipFile);
    bool importSysexVoicesFromMemory(const uint8_t* data, size_t len, const juce::String& sourceLabel, bool isMidiFile);
    bool importPresetZip(const juce::File& zipFile);
    void enqueueCmd(const UiCmd& cmd) noexcept;
    void drainUiCommandsLocked();
    void sendPendingRomVoiceLocked();
    void sendPendingRomVoiceSelectLocked();
    void emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing);
    void flushMidiOutLocked(juce::MidiBuffer& outMidi);
    void resetRomPolyTrackingLocked() noexcept;
    void sendAllTrackedNoteOffsLocked();
    void publishSnapshotLocked();
    void setStatusTextLocked(const char* text) noexcept;
    void setPatchDisplayNameLocked(const char* text) noexcept;
    juce::MemoryBlock capturePatchStateBlock();
    void applyPatchStateBlock(const juce::MemoryBlock& mb, bool preserveLocked = false);

    mutable std::mutex boardMutex_;
    pss680::Pss680Board board_;
    pss680::Pss680Board auxBoard_;
    pss680::Pss680StandaloneFmEngine standaloneFm_;
    pss680::VoicePatch pendingPatch_{};
    std::vector<PresetBank> presetBanks_;
    std::vector<float> monoScratchR_;
    std::vector<float> auxScratchL_;
    std::vector<float> auxScratchR_;
    pss680::LinearGainRamp masterGainRamp_{};
    double sampleRate_ = 48000.0;

    suite::SpscRing<UiCmd, 512> uiCmdFifo_;
    suite::SpscRing<uint8_t, 32768> sysexTxFifo_;
    suite::SpscRing<uint8_t, 32768> standaloneMidiOutFifo_;
    mutable suite::TripleBuffer<UiSnapshotPod> snapPodBuf_;

    std::atomic<int> currentProgram_{ 0 };
    std::atomic<int> activeEditBank_{ 0 };
    std::atomic<int> activeBankIdx_{ 0 };
    std::atomic<int> activePatchIdx_{ 0 };
    std::atomic<float> masterVolume_{ 0.90f };
    std::atomic<float> pitchBendAtomic_{ 0.0f };
    std::atomic<float> modWheelAtomic_{ 0.0f };
    std::atomic<bool> syncingParams_{ false };
    std::atomic<bool> pendingApvtsSync_{ false };
    std::atomic<bool> patchDirty_{ false };
    std::atomic<bool> hwChannelFilterTouched_{ false };
    std::atomic<int> savedEditorW_{ 0 };
    std::atomic<int> savedEditorH_{ 0 };
    std::atomic<bool> savedEditorExpanded_{ false };

    float pitchBendUi_ = 0.0f;
    float modWheelUi_ = 0.0f;
    bool  hostWasPlaying_ = false;
    double midiClockPhase_ = 0.0;
    float lastCpuPct_ = 0.0f;

    std::array<bool, 61>   uiKeysDown_{};
    std::array<bool, 61>   midiKeysDown_{};
    std::array<int8_t, 128> heldMidiMappedPitch_{};
    std::array<uint8_t, 128> heldMidiChan_{};
    std::array<int8_t, 128> heldMidiBoard_{};
    std::array<int, 2> romHeldCount_{};
    std::array<int, 2> romSustainedCount_{};
    bool romSustainDown_ = false;
    bool romCcPortamento_ = false;
    uint8_t hwSeqLeds_ = 0;
    uint8_t hwEffectLeds_ = 0;
    int auxSyncHoldSamples_ = 3840;
    int auxTailHoldSamples_ = 2400;
    int auxSyncSamples_ = 0;
    int auxTailSamples_ = 0;
    float auxPeakL_ = 0.0f;
    float auxPeakR_ = 0.0f;
    std::array<float, 8>   padGlow_{};
    std::array<float, 128> scopeL_{};
    std::array<float, 128> scopeR_{};
    int scopeWriteIdx_ = 0;

    char patchDisplayNameBuf_[96]{};
    char statusTextBuf_[160]{};
    juce::String loadedRomPath_;
    std::string loadedRomSha256_;
    uint32_t loadedRomCrc32_ = 0;

    juce::AudioProcessorValueTreeState apvts_;
    MidiCcMapping midiCc_{ apvts_ };
    std::array<const MidiCcMapping::Entry*, pss680::kParamCount> ccEntries_{};
    const MidiCcMapping::Entry* ccMasterVolume_ = nullptr;
    std::array<float, pss680::kParamCount> lastEffectiveVals_{};
    std::atomic<bool> effectiveValsInit_{ false };
    bool romVoiceSendPending_ = false;
    int romVoiceDumpBank_ = 0;
    int romVoiceDumpWaitSamples_ = 0;
    std::array<uint8_t, 32> romVoiceDumpBytes_{};
    int romVoiceSelectPending_ = -1;
    int romVoiceSelectSent_ = 0;
    int romVoiceSelectWaitSamples_ = 0;
    uint8_t lastRomVoice_ = 0xFFu;
    int romRestoreSettleSamples_ = 0;
    std::array<uint8_t, 32> lastRomVoiceBytes_{};
    suite::StateUndoManager undo_;
    suite::AbCompareSlots abSlots_;
    suite::ExtendedSettings extSettings_;
    mutable suite::TripleBuffer<suite::RtSettings> rtSettings_;
    suite::MtsEspClient mtsEsp_;
    suite::SafetyLimiter safetyLimiter_;
    struct AuxDelayLine {
        std::array<float, suite::SafetyLimiter::kRingSize> ringL{};
        std::array<float, suite::SafetyLimiter::kRingSize> ringR{};
        int pos = 0;

        void reset() noexcept {
            ringL.fill(0.0f);
            ringR.fill(0.0f);
            pos = 0;
        }

        void process(float* left, float* right, int numSamples) noexcept {
            if (!left || !right || numSamples <= 0)
                return;
            for (int i = 0; i < numSamples; ++i) {
                ringL[static_cast<size_t>(pos)] = left[i];
                ringR[static_cast<size_t>(pos)] = right[i];
                const int readPos = (pos - suite::SafetyLimiter::kLookaheadSamples) & suite::SafetyLimiter::kRingMask;
                left[i] = ringL[static_cast<size_t>(readPos)];
                right[i] = ringR[static_cast<size_t>(readPos)];
                pos = (pos + 1) & suite::SafetyLimiter::kRingMask;
            }
        }
    };
    AuxDelayLine fmAuxDelay_;
    AuxDelayLine drAuxDelay_;
    bool auxLookaheadActive_ = false;
    PssMidiOutput<32768> midiOut_;
    juce::MidiBuffer deferredMidi_;
    bool notesReleasedForBypass_ = false;
    suite::PatchBankManager patchManager_{ "OpenAM-PSS680" };
    juce::File userBanksRoot_;
    juce::MemoryBlock lastSavedBlock_;
    juce::MemoryBlock clipboardBlock_;
    suite::LastSessionState lastSession_{ *this, "OpenAM-PSS680" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAmPss680Processor)
};
