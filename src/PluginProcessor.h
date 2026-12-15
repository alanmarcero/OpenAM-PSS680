#pragma once

#include "emu/Pss680Board.h"
#include "emu/Pss680Names.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

class OpenAmPss680Processor : public juce::AudioProcessor,
                              private juce::AudioProcessorValueTreeState::Listener {
public:
    struct UiSnapshot {
        pss680::Pss680Board::PanelState panel{};
        std::array<float, 128> scopeL{};
        std::array<float, 128> scopeR{};
        std::array<bool, 61>   keysDown{};
        std::array<float, 8>   padGlow{};
        bool        romsLoaded   = false;
        float       pitchBend    = 0.0f;
        float       masterVolume = 0.90f;
        int         activeEditBank = 0; // 0..4 (Custom Bank 1..5)
        std::string statusText;
    };

    OpenAmPss680Processor();
    ~OpenAmPss680Processor() override;

    // juce::AudioProcessor
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OpenAM-PSS680"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }

    int getNumPrograms() override { return 100; }
    int getCurrentProgram() override { return currentProgram_.load(); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // ---- Hardware UI Actions (thread-safe, called from GUI / Snapshot tool) ----
    void uiSelectVoice(int voice0to99);
    void uiSelectStyle(int style0to99);
    void uiSelectCustomBank(int bank1to5);
    void uiPressStoreToBank(int bank1to5);
    void uiPressVoiceMode();
    void uiPressStyleMode();
    void uiPressKeypadDigit(int digit0to9);
    void uiPressEffect(int effect0to5);
    void uiPressDrumPad(int pad0to7);
    void uiSelectDrumSet(int set0to3);
    void uiPressStartStop();
    void uiPressSynchroStart();
    void uiPressIntroFill();
    void uiPressFillIn(int fill1to3);
    void uiPressDemo();
    void uiPressAccompMode(int mode0to2);
    void uiPressOrchMute(int orch0to3);
    void uiPressSynthButton(int btn0to5);
    void uiPressFuncButton(int func0to6);
    void uiPressValueStep(int delta);
    void uiSetPitchBend(float bipolarMinus1ToPlus1);
    void uiSetMasterVolume(float vol);
    void uiSetKeyboardKey(int key0to60, bool down);
    void uiClearAllKeys();
    void uiReboot(bool clearNvram = false);
    void uiTriggerBulkDump();

    // Deep FM Synth / Hidden YM3420 Parameter Editor (via real Yamaha SysEx Format 00!)
    void uiUpdateDeepVoice(const std::array<uint8_t, 32>& voice32, int targetBank0to4 = -1);
    std::array<uint8_t, 32> uiReadActiveVoiceBytes() const;

    // ROM & SysEx File Operations
    bool loadRomsFromFolderOrZip(const juce::File& fileOrDir);
    bool loadSysexFile(const juce::File& syxFile);
    bool saveCustomBankSysexFile(const juce::File& outFile, int bank0to4);
    void autoDiscoverRoms();

    UiSnapshot getUiSnapshot() const;
    juce::AudioProcessorValueTreeState& apvts() { return apvts_; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void parameterChanged(const juce::String& parameterID, float newValue) override;
    bool tryLoadRomsFromZip(const juce::File& zipFile);
    void flushMidiOut(juce::MidiBuffer& outMidi);

    mutable std::mutex boardMutex_;
    pss680::Pss680Board board_;
    double sampleRate_ = 48000.0;

    std::atomic<int> currentProgram_{ 0 };
    std::atomic<float> masterVolume_{ 0.90f };
    float pitchBendUi_ = 0.0f;
    int   activeEditBank_ = 0;

    std::array<bool, 61>  uiKeysDown_{};
    std::array<bool, 61>  midiKeysDown_{};
    std::array<float, 8>  padGlow_{};
    std::array<float, 128> scopeL_{};
    std::array<float, 128> scopeR_{};
    int scopeWriteIdx_ = 0;

    // MIDI OUT byte parser buffer for reconstructing JUCE MidiMessages (incl. SysEx)
    std::vector<uint8_t> midiOutParseBuf_;
    bool midiOutInSysEx_ = false;
    uint8_t midiOutRunningStatus_ = 0;

    std::string statusText_ = "Searching for Yamaha PSS-680 ROMs...";
    juce::AudioProcessorValueTreeState apvts_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAmPss680Processor)
};
