// Headless PNG screenshot renderer and comprehensive UI/DSP/host invariant test runner for OpenAM-PSS680.
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "emu/Pss680Board.h"
#include "emu/Pss680Sysex.h"
#include "suite/MidiOutFramer.h"
#include "suite/WavDragButton.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace {

int gFails = 0;

void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok)
        ++gFails;
}

OpenAmPss680Processor::UiSnapshot makeDemoSnapshot(bool synthEditMode) {
    OpenAmPss680Processor::UiSnapshot s;
    s.romsLoaded = false;
    s.masterVolume = 0.90f;
    s.pitchBend = 0.0f;
    s.modWheel = synthEditMode ? 0.38f : 0.18f;
    s.activeBankIdx = 0;
    s.activePatchIdx = 0;
    s.patchDisplayName = synthEditMode ? "Bank 1: Synth Brass Edit" : "00 Synth Brass";
    s.statusText = "Standalone YM3420BF FM Mode (259 Open-Web Presets)";

    // Encode real 7-segment display registers so digits are genuinely lit with 3-tier GaAsP red bloom!
    if (synthEditMode) {
        s.panel.leftDisplay = "b1";
        s.panel.rightDisplay = "607";
        s.panel.dispRegs[1] = pss680::Pss680Board::encode7Seg('b') | 0x80u;
        s.panel.dispRegs[0] = pss680::Pss680Board::encode7Seg('1');
        s.panel.dispRegs[6] = pss680::Pss680Board::encode7Seg('6') | 0x80u;
        s.panel.dispRegs[5] = pss680::Pss680Board::encode7Seg('0');
        s.panel.dispRegs[4] = pss680::Pss680Board::encode7Seg('7');
        s.panel.voiceModeLed = true;
        s.panel.styleModeLed = false;
        s.panel.synthDotLed = true;
        s.panel.bankLeds = 0xC1u; // Bank 1 LED + Bass/Rhythm orch
        s.panel.currentVoice = 250;
        s.panel.currentSynthParam = 6;
    }
    if (!synthEditMode) {
        s.panel.leftDisplay = "00";
        s.panel.rightDisplay = "120";
        s.panel.dispRegs[1] = pss680::Pss680Board::encode7Seg('0') | 0x80u;
        s.panel.dispRegs[0] = pss680::Pss680Board::encode7Seg('0');
        s.panel.dispRegs[6] = pss680::Pss680Board::encode7Seg('1');
        s.panel.dispRegs[5] = pss680::Pss680Board::encode7Seg('2') | 0x80u;
        s.panel.dispRegs[4] = pss680::Pss680Board::encode7Seg('0');
        s.panel.voiceModeLed = true;
        s.panel.styleModeLed = false;
        s.panel.beatRedLed = true;
        s.panel.bankLeds = 0xC0u;
        s.panel.currentVoice = 0;
        s.panel.currentSynthParam = 9;
    }

    s.panel.seqLeds = 0x20u;     // NORMAL accomp mode
    s.panel.effectLeds = 0xD5u;  // Vibrato + Reverb + Stereo Chorus + Chord/Orch
    s.panel.stereoChorusHw = true;
    s.panel.currentStyle = 11;
    s.panel.currentTempo = 120;
    s.panel.drumPadSet = 1; // Set B (Bass drum, Snare hi, Hi-hat, Crash)
    s.panel.activeFmVoices = 0x03Fu;
    s.panel.activeDrumChans = 0x05u;
    s.panel.peakL = 0.62f;
    s.panel.peakR = 0.58f;
    for (int i = 0; i < 6; ++i)
        s.panel.fmVoiceLevels[size_t(i)] = 0.72f - float(i) * 0.08f;
    for (int n : { 12, 16, 19, 24, 28, 31 })
        s.keysDown[size_t(n)] = true;
    s.padGlow[0] = 0.85f;
    s.padGlow[5] = 0.55f;
    for (int i = 0; i < 128; ++i) {
        s.scopeL[size_t(i)] = 0.48f * std::sin(float(i) * 0.14f) + 0.18f * std::sin(float(i) * 0.28f);
        s.scopeR[size_t(i)] = 0.44f * std::sin(float(i) * 0.14f + 0.35f) + 0.16f * std::sin(float(i) * 0.28f);
    }
    return s;
}

juce::MouseEvent makeMouseEvent(juce::Component& comp, juce::Point<float> pos,
                                juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier,
                                int clicks = 1) {
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    return juce::MouseEvent(src, pos, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                            &comp, &comp, juce::Time::getCurrentTime(), pos,
                            juce::Time::getCurrentTime(), clicks, false);
}

class GestureRecorder final : public juce::AudioProcessorParameter::Listener {
public:
    explicit GestureRecorder(juce::AudioProcessor& proc) : proc_(proc) {
        for (auto* p : proc_.getParameters())
            p->addListener(this);
    }
    ~GestureRecorder() override {
        for (auto* p : proc_.getParameters())
            p->removeListener(this);
    }

    void reset() {
        begins = ends = valueWrites = nestedViolations = outOfGestureWrites = 0;
        openDepth.clear();
    }

    void parameterValueChanged(int parameterIndex, float) override {
        ++valueWrites;
        if (openDepth[parameterIndex] <= 0)
            ++outOfGestureWrites;
    }

    void parameterGestureChanged(int parameterIndex, bool gestureIsStarting) override {
        if (gestureIsStarting) {
            ++begins;
            if (openDepth[parameterIndex] > 0)
                ++nestedViolations;
            ++openDepth[parameterIndex];
            return;
        }
        ++ends;
        if (openDepth[parameterIndex] <= 0)
            ++nestedViolations;
        --openDepth[parameterIndex];
    }

    int begins = 0;
    int ends = 0;
    int valueWrites = 0;
    int nestedViolations = 0;
    int outOfGestureWrites = 0;

private:
    juce::AudioProcessor& proc_;
    std::map<int, int> openDepth;
};

double measureFreqHz(const std::vector<float>& buf, double sr) {
    const size_t start = buf.size() / 4;
    size_t firstCross = 0, lastCross = 0;
    int crossings = 0;
    for (size_t i = start + 1; i < buf.size(); ++i) {
        if (buf[i - 1] <= 0.0f && buf[i] > 0.0f) {
            if (crossings == 0) firstCross = i;
            lastCross = i;
            ++crossings;
        }
    }
    if (crossings < 6 || lastCross <= firstCross)
        return 0.0;
    return double(crossings - 1) * sr / double(lastCross - firstCross);
}

float pumpBlocks(OpenAmPss680Processor& proc, int numBlocks, juce::MidiBuffer* firstBlockMidi = nullptr,
                 std::vector<float>* captureL = nullptr) {
    juce::AudioBuffer<float> buf(2, 512);
    float peak = 0.0f;
    for (int b = 0; b < numBlocks; ++b) {
        buf.clear();
        juce::MidiBuffer m;
        if (b == 0 && firstBlockMidi != nullptr)
            m.swapWith(*firstBlockMidi);
        proc.processBlock(buf, m);
        const float* pL = buf.getReadPointer(0);
        const float* pR = buf.getReadPointer(1);
        for (int i = 0; i < 512; ++i) {
            peak = std::max(peak, std::max(std::abs(pL[i]), std::abs(pR[i])));
            if (captureL != nullptr)
                captureL->push_back(pL[i]);
        }
    }
    return peak;
}

int runFullUiTests() {
    std::printf("=== OpenAM-PSS680 Full Headless UI, Audio & Host Invariants ===\n");

    const juce::File tempRoot = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                    .getChildFile("openam_pss680_test_" + juce::String(juce::Time::getMillisecondCounter()));
    tempRoot.createDirectory();

    {
        auto procPtr = std::make_unique<OpenAmPss680Processor>();
        auto& proc = *procPtr;
        proc.setStorageRootForTest(tempRoot);
        proc.setPlayConfigDetails(0, 2, 48000.0, 512);
        proc.prepareToPlay(48000.0, 512);

        // 1. Multi-out buses + 259 bundled open-web presets
        check(proc.getBusCount(false) == 3, "Multi-output bus layout exposes 3 stereo buses");
        const int bundledTotal = proc.bankPatchCount(0) + proc.bankPatchCount(1)
                               + proc.bankPatchCount(2) + proc.bankPatchCount(3);
        check(bundledTotal == 259, "All 259 open-web presets pre-bundled in Pss680PresetData");
        check(proc.bankPatchCount(4) == 5, "User Banks 1..5 seeded on cold boot");

        // 2. Patch Browser Title-Case stdCategory filtering
        {
            suite::PatchQueryFilter q;
            q.bankId = "factory_voices";
            q.category = "Brass";
            const auto brassRes = proc.patchManager().query(q);
            q.category = "Keys";
            const auto keysRes = proc.patchManager().query(q);
            check(!brassRes.empty() && !keysRes.empty(),
                  "Patch Browser Title-Case stdCategory filters return factory voices");
        }

        // 3. v2 state separation + round-trip + v1 legacy restore
        proc.uiSelectBankAndPatch(1, 7); // Keri Ferenc bank #7
        proc.uiSetMasterVolume(1.12f);
        auto ext = proc.getExtendedSettings();
        ext.rt.ignoreProgramChange = true;
        ext.rt.sendDawMidiClock = false;
        proc.applyExtendedSettings(ext);

        juce::MemoryBlock stateV2;
        proc.getStateInformation(stateV2);
        auto xmlV2 = juce::AudioProcessor::getXmlFromBinary(stateV2.getData(), int(stateV2.getSize()));
        check(xmlV2 != nullptr && xmlV2->hasTagName("OpenPSS680State"), "v2 state uses <OpenPSS680State>");
        auto* paramsXml = xmlV2 ? xmlV2->getChildByName("PSS680_STATE") : nullptr;
        check(paramsXml != nullptr && !paramsXml->hasAttribute("tc5565_nvram_b64"),
              "NVRAM separated cleanly from APVTS XML");

        auto proc2Ptr = std::make_unique<OpenAmPss680Processor>();
        auto& proc2 = *proc2Ptr;
        proc2.setStorageRootForTest(tempRoot);
        proc2.setPlayConfigDetails(0, 2, 48000.0, 512);
        proc2.prepareToPlay(48000.0, 512);
        proc2.setStateInformation(stateV2.getData(), int(stateV2.getSize()));
        check(proc2.activeBankIndex() == 1 && proc2.activePatchIndex() == 7,
              "v2 state restores active bank & patch accurately");
        check(std::abs(proc2.apvts().getRawParameterValue("master_volume")->load() - 1.12f) < 0.02f,
              "v2 state restores master_volume accurately");
        check(!proc2.getExtendedSettings().rt.sendDawMidiClock, "DAW MIDI Clock defaults OFF");

        // v1 legacy restore
        juce::XmlElement legacy("PSS680_STATE");
        legacy.setAttribute("tc5565_nvram_b64", "");
        auto* pe = legacy.createNewChildElement("PARAM");
        pe->setAttribute("id", "master_volume");
        pe->setAttribute("value", 0.65);
        juce::MemoryBlock legMb;
        juce::AudioProcessor::copyXmlToBinary(legacy, legMb);
        proc2.setStateInformation(legMb.getData(), int(legMb.getSize()));
        check(std::abs(proc2.apvts().getRawParameterValue("master_volume")->load() - 0.65f) < 0.02f,
              "v1 legacy <PSS680_STATE> blob restores cleanly");

        // 3b. A factory voice sets VIBRATO and SUSTAIN, so a reloaded state sounds the same
        {
            auto fresh = [&] {
                auto p = std::make_unique<OpenAmPss680Processor>();
                p->setStorageRootForTest(tempRoot);
                p->setPlayConfigDetails(0, 2, 48000.0, 512);
                p->prepareToPlay(48000.0, 512);
                pumpBlocks(*p, 1);
                return p;
            };
            auto renderC4 = [](OpenAmPss680Processor& p) {
                std::vector<float> cap;
                juce::MidiBuffer on;
                on.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
                juce::MidiBuffer off;
                off.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
                pumpBlocks(p, 1);
                pumpBlocks(p, 47, &on, &cap);
                pumpBlocks(p, 47, &off, &cap);
                return cap;
            };
            auto fxIs = [](OpenAmPss680Processor& p, bool vibrato, bool sustain) {
                return (p.uiGetParamValue(pss680::ParamId::FxVibrato) >= 0.5f) == vibrato
                    && (p.uiGetParamValue(pss680::ParamId::FxSustain) >= 0.5f) == sustain;
            };
            // The envelope counter runs free, so both instances render the same number of blocks before the note.
            auto reloadDiff = [&](OpenAmPss680Processor& p, int blocksAhead) {
                const auto heard = renderC4(p);
                juce::MemoryBlock saved;
                p.getStateInformation(saved);
                auto reloaded = fresh();
                reloaded->setStateInformation(saved.getData(), int(saved.getSize()));
                pumpBlocks(*reloaded, blocksAhead);
                const auto replayed = renderC4(*reloaded);
                float maxDiff = 0.0f;
                for (size_t i = 0; i < heard.size(); ++i)
                    maxDiff = std::max(maxDiff, std::abs(heard[i] - replayed[i]));
                return maxDiff;
            };
            auto live = fresh();
            live->uiSelectBankAndPatch(0, 3);
            const bool pianoFx = fxIs(*live, false, false);
            live->uiSelectBankAndPatch(0, 37);
            const bool harpFx = fxIs(*live, false, true);
            const float maxDiff = reloadDiff(*live, 0);
            std::printf("    Piano 1 effects match=%d, Harp effects match=%d, reload max diff=%.6f\n",
                        int(pianoFx), int(harpFx), maxDiff);
            check(harpFx && pianoFx, "Selecting a factory voice sets VIBRATO and SUSTAIN to the voice's own settings");
            check(maxDiff < 1e-6f, "A state saved after a voice change plays back the same sound");

            // No editor is open here, so only the processor can publish the voice effects.
            auto midiLive = fresh();
            juce::MidiBuffer harpPc;
            harpPc.addEvent(juce::MidiMessage::programChange(1, 37), 0);
            pumpBlocks(*midiLive, 1, &harpPc);
            juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
            const bool midiHarpFx = fxIs(*midiLive, false, true);
            const float midiMaxDiff = reloadDiff(*midiLive, 1);
            std::printf("    MIDI Program Change: Harp effects match=%d, reload max diff=%.6f\n",
                        int(midiHarpFx), midiMaxDiff);
            check(midiHarpFx, "A MIDI Program Change sets VIBRATO and SUSTAIN with no editor open");
            check(midiMaxDiff < 1e-6f, "A state saved after a MIDI Program Change plays back the same sound");
        }

        // 3c. The longest release falls 60 dB inside the reported tail
        {
            auto p = std::make_unique<OpenAmPss680Processor>();
            p->setStorageRootForTest(tempRoot);
            p->setPlayConfigDetails(0, 2, 48000.0, 512);
            p->prepareToPlay(48000.0, 512);
            p->uiSetParamValue(pss680::ParamId::Op2Ar, 63.0f);
            p->uiSetParamValue(pss680::ParamId::Op2D1l, 0.0f);
            p->uiSetParamValue(pss680::ParamId::Op2D2r, 0.0f);
            p->uiSetParamValue(pss680::ParamId::Op2Rr, 0.0f);
            p->uiSetParamValue(pss680::ParamId::Op2Rks, 0.0f);
            p->uiSetParamValue(pss680::ParamId::FxSustain, 0.0f);
            pumpBlocks(*p, 2);
            juce::MidiBuffer on;
            on.addEvent(juce::MidiMessage::noteOn(1, 24, uint8_t(127)), 0);
            const float held = pumpBlocks(*p, 94, &on);
            juce::MidiBuffer off;
            off.addEvent(juce::MidiMessage::noteOff(1, 24), 0);
            pumpBlocks(*p, 1, &off);
            const double tail = p->getTailLengthSeconds();
            const int tailBlocks = int(tail * 48000.0 / 512.0);
            int lastLoud = 0;
            for (int b = 1; b <= tailBlocks + tailBlocks / 4; ++b)
                if (pumpBlocks(*p, 1) > held * 0.001f)
                    lastLoud = b;
            const double lastLoudSec = lastLoud * 512.0 / 48000.0;
            std::printf("    OP2 RR 0: held peak=%.4f, last block above -60 dB at %.1f s, tail=%.0f s\n",
                        held, lastLoudSec, tail);
            check(lastLoudSec > 60.0 && lastLoudSec <= tail, "The longest release falls 60 dB inside the reported tail");
        }

        // 3d. With the editor open, a restored ROM-mode state keeps its parameters and voice selection
        // The check needs the ROMs in ./roms.
        {
            const auto romDir = juce::File::getCurrentWorkingDirectory().getChildFile("roms");
            auto romProc = [&] {
                auto p = std::make_unique<OpenAmPss680Processor>();
                p->setStorageRootForTest(tempRoot);
                p->setPlayConfigDetails(0, 2, 48000.0, 512);
                p->prepareToPlay(48000.0, 512);
                if (!p->loadRomsFromFolderOrZip(romDir))
                    return std::unique_ptr<OpenAmPss680Processor>();
                pumpBlocks(*p, 40);
                return p;
            };
            auto runEditor = [](OpenAmPss680Processor& p, int steps) {
                for (int i = 0; i < steps; ++i) {
                    pumpBlocks(p, 4);
                    juce::MessageManager::getInstance()->runDispatchLoopUntil(40);
                }
            };
            // Returns -1 when the ROMs are missing.
            auto restoreChanges = [&](int savedVoice, bool edit, int loaderVoice) {
                auto saver = romProc();
                if (saver == nullptr)
                    return -1;
                saver->uiSelectBankAndPatch(0, savedVoice);
                pumpBlocks(*saver, 40);
                if (edit) {
                    saver->uiSetParamValue(pss680::ParamId::Op1Mul, 5.0f);
                    saver->uiSetParamValue(pss680::ParamId::FxSustain, 0.0f);
                    pumpBlocks(*saver, 40);
                }
                juce::MemoryBlock saved;
                saver->getStateInformation(saved);

                auto loader = romProc();
                std::unique_ptr<OpenAmPss680Editor> ed(static_cast<OpenAmPss680Editor*>(loader->createEditor()));
                loader->uiSelectBankAndPatch(0, loaderVoice);
                runEditor(*loader, 10);
                loader->setStateInformation(saved.getData(), int(saved.getSize()));
                runEditor(*loader, 24);
                int changed = 0;
                for (const auto& sp : pss680::kParamSpecs) {
                    const float before = saver->apvts().getRawParameterValue(sp.apvtsId)->load();
                    const float after = loader->apvts().getRawParameterValue(sp.apvtsId)->load();
                    if (std::abs(after - before) > 1e-4f) {
                        ++changed;
                        std::printf("      %s: saved %.2f, after %.2f\n", sp.name, before, after);
                    }
                }
                if (loader->activeBankIndex() != saver->activeBankIndex()
                    || loader->activePatchIndex() != saver->activePatchIndex())
                    ++changed;
                std::printf("    Voice %d (edited=%d) restored over voice %d: %d changes, bank/patch %d/%d -> %d/%d\n",
                            savedVoice, int(edit), loaderVoice, changed, saver->activeBankIndex(),
                            saver->activePatchIndex(), loader->activeBankIndex(), loader->activePatchIndex());
                return changed;
            };
            const int plain = restoreChanges(37, false, 3);
            const int edited = restoreChanges(37, true, 3);
            if (plain < 0)
                std::printf("    Skipped: no PSS-680 ROMs in ./roms\n");
            if (plain >= 0)
                check(plain == 0 && edited == 0,
                      "With the editor open, a restored ROM-mode state keeps its parameters and voice selection");

            // 3e. A restore keeps the User Banks and the voice selection
            auto liveState = [](const juce::MemoryBlock& state) {
                juce::MemoryBlock blob;
                if (auto xml = juce::AudioProcessor::getXmlFromBinary(state.getData(), int(state.getSize()))) {
                    juce::MemoryOutputStream out(blob, false);
                    juce::Base64::convertFromBase64(out, xml->getStringAttribute("liveEditB64"));
                }
                return blob;
            };
            if (plain >= 0) {
                auto saver = romProc();
                saver->uiSelectBankAndPatch(0, 37);
                pumpBlocks(*saver, 40);
                saver->uiSetParamValue(pss680::ParamId::Op1Mul, 5.0f);
                pumpBlocks(*saver, 40);
                saver->uiSelectBankAndPatch(0, 3);
                runEditor(*saver, 10);
                juce::MemoryBlock saved;
                saver->getStateInformation(saved);
                auto loader = romProc();
                loader->uiSelectBankAndPatch(0, 10);
                runEditor(*loader, 10);
                loader->setStateInformation(saved.getData(), int(saved.getSize()));
                runEditor(*loader, 24);
                juce::MemoryBlock restored;
                loader->getStateInformation(restored);
                const auto before = liveState(saved);
                const auto after = liveState(restored);
                const auto* b = static_cast<const uint8_t*>(before.getData());
                const auto* a = static_cast<const uint8_t*>(after.getData());
                // The SRAM ($2000) follows a 12-byte header. User Bank 1 is at $25B9.
                constexpr size_t kBank1 = 12 + 0x5B9;
                const bool sized = before.getSize() == after.getSize() && before.getSize() >= kBank1 + 32;
                const bool bankKept = sized && std::memcmp(b + kBank1, a + kBank1, 32) == 0;
                const int voiceBefore = sized ? b[5] : -1;
                const int voiceAfter = sized ? a[5] : -1;
                const bool selectionKept = loader->activeBankIndex() == saver->activeBankIndex()
                                        && loader->activePatchIndex() == saver->activePatchIndex();
                std::printf("    User Bank 1 kept=%d, firmware voice %d -> %d, bank/patch %d/%d -> %d/%d\n",
                            int(bankKept), voiceBefore, voiceAfter, saver->activeBankIndex(),
                            saver->activePatchIndex(), loader->activeBankIndex(), loader->activePatchIndex());
                check(bankKept && voiceBefore == voiceAfter && selectionKept,
                      "A restore keeps the User Banks and the voice selection");
            }

            // 3f. After OP1 MUL automation in ROM mode, a new note plays at its earlier level
            int firmwareVoice = -1;
            auto automatedLevels = [&](const char* paramId, int block, int waitBlocks) {
                auto p = romProc();
                p->setCurrentProgram(0);
                pumpBlocks(*p, 235);
                auto* param = p->apvts().getParameter(paramId);
                juce::Random rng(99);
                // Renders a 0.5 s C3 in the given block size and returns its RMS in dB.
                auto heldNote = [&](bool automate) {
                    juce::AudioBuffer<float> buf(2, block);
                    double sum = 0.0;
                    for (int i = 0; i < 24000 / block; ++i) {
                        if (automate)
                            param->setValueNotifyingHost(rng.nextFloat());
                        juce::MidiBuffer m;
                        if (i == 0)
                            m.addEvent(juce::MidiMessage::noteOn(1, 48, uint8_t(100)), 0);
                        if (i == 23040 / block)
                            m.addEvent(juce::MidiMessage::noteOff(1, 48), 0);
                        buf.clear();
                        p->processBlock(buf, m);
                        for (int j = 0; j < block; ++j)
                            sum += double(buf.getSample(0, j)) * double(buf.getSample(0, j));
                    }
                    return 10.0 * std::log10(sum / 24000.0 + 1e-30);
                };
                const float def = param->getValue();
                const double base = heldNote(false);
                heldNote(true);
                param->setValueNotifyingHost(def);
                pumpBlocks(*p, waitBlocks);
                const double after = heldNote(false);
                firmwareVoice = p->getUiSnapshot().panel.currentVoice;
                std::printf("    %s automation in %d-sample blocks: note before %.2f dB, %d blocks after %.2f dB\n", paramId,
                            block, base, waitBlocks, after);
                return std::abs(after - base);
            };
            if (plain >= 0) {
                const double fine = automatedLevels("op1_mul", 16, 28);
                const double coarse = automatedLevels("op1_mul", 512, 5);
                check(fine < 1.5 && coarse < 1.5, "After OP1 MUL automation in ROM mode, a new note plays at its earlier level");

                // 3g. A note 0.05 s after Voice automation plays the final voice at its earlier level.
                const double voiceFine = automatedLevels("voice", 16, 5);
                const int fineVoice = firmwareVoice;
                const double voiceCoarse = automatedLevels("voice", 512, 5);
                std::printf("    firmware voice after the notes: %d and %d\n", fineVoice, firmwareVoice);
                check(voiceFine < 1.5 && voiceCoarse < 1.5 && fineVoice == 0 && firmwareVoice == 0,
                      "After Voice automation in ROM mode, a new note plays the final voice at its earlier level");

                // 3h. The buttons under TEMPO select [9] TRANSPOSE, [a] TUNING and [b] MELODY VOL., top to bottom.
                auto paramSymbols = [&](OpenAmPss680Processor& p) {
                    std::unique_ptr<OpenAmPss680Editor> ed(static_cast<OpenAmPss680Editor*>(p.createEditor()));
                    std::array<juce::Rectangle<float>, 3> rects{ ed->panel().funcButtonRect(1), ed->panel().funcButtonRect(2),
                                                                 ed->panel().funcButtonRect(3) };
                    std::sort(rects.begin(), rects.end(), [](const auto& x, const auto& y) { return x.getY() < y.getY(); });
                    std::string symbols;
                    for (const auto& r : rects) {
                        const auto pt = ed->panel().fromLogical(r.getCentre());
                        ed->panel().mouseDown(makeMouseEvent(ed->panel(), pt));
                        ed->panel().mouseUp(makeMouseEvent(ed->panel(), pt));
                        runEditor(p, 6);
                        symbols += p.getUiSnapshot().panel.rightDisplay.substr(0, 1);
                    }
                    return symbols;
                };
                OpenAmPss680Processor fmOnly;
                fmOnly.setStorageRootForTest(tempRoot);
                fmOnly.setPlayConfigDetails(0, 2, 48000.0, 512);
                fmOnly.prepareToPlay(48000.0, 512);
                const auto romSymbols = paramSymbols(*romProc());
                const auto fmSymbols = paramSymbols(fmOnly);
                std::printf("    PARAMETER CHANGE symbols, top to bottom: ROM %s, no ROM %s\n", romSymbols.c_str(), fmSymbols.c_str());
                check(romSymbols == "9ab" && fmSymbols == "9ab",
                      "Each PARAMETER CHANGE button calls up the parameter printed on it");

                // 3i. SYNCHRO START/ENDING starts the rhythm with the next accompaniment key.
                // SYNCHRO BREAK switches its LED. The LED is on after a reset.
                auto startProc = romProc();
                pumpBlocks(*startProc, 235);
                startProc->uiPressSynchroStart();
                pumpBlocks(*startProc, 24);
                startProc->uiSetKeyboardKey(0, true, 100);
                pumpBlocks(*startProc, 24);
                const bool synchroStarts = startProc->getUiSnapshot().panel.rhythmPlaying;
                auto breakProc = romProc();
                pumpBlocks(*breakProc, 235);
                breakProc->uiPressSynchroBreak();
                pumpBlocks(*breakProc, 24);
                const bool breakLedOff = !breakProc->getUiSnapshot().panel.synchroLed;
                std::printf("    SYNCHRO START then C1: rhythm %d; SYNCHRO BREAK LED off: %d\n", int(synchroStarts), int(breakLedOff));
                check(synchroStarts && breakLedOff, "SYNCHRO START/ENDING and SYNCHRO BREAK drive their own firmware switches");

                // 3j. With no ROM, TRANSPOSE and TUNING light the firmware segments.
                auto signedSegments = [&](OpenAmPss680Processor& p) {
                    std::string segs;
                    for (const auto& [func, steps] : { std::pair{ 1, std::vector<int>{ 0, 1, -2, -11 } },
                                                       std::pair{ 2, std::vector<int>{ 0, -16 } } }) {
                        p.uiPressFuncButton(func);
                        pumpBlocks(p, 12);
                        for (int d : steps) {
                            for (int i = 0; i < std::abs(d); ++i) {
                                p.uiPressValueStep(d > 0 ? 1 : -1);
                                pumpBlocks(p, 12);
                            }
                            const auto regs = p.getUiSnapshot().panel.dispRegs;
                            char hex[8];
                            std::snprintf(hex, sizeof(hex), "%02X%02X%02X", regs[6] & 0x7F, regs[5] & 0x7F, regs[4] & 0x7F);
                            segs += std::string(hex) + " ";
                        }
                    }
                    return segs;
                };
                auto signedRom = romProc();
                pumpBlocks(*signedRom, 235);
                OpenAmPss680Processor signedFm;
                signedFm.setStorageRootForTest(tempRoot);
                signedFm.setPlayConfigDetails(0, 2, 48000.0, 512);
                signedFm.prepareToPlay(48000.0, 512);
                const auto romSegments = signedSegments(*signedRom);
                const auto fmSegments = signedSegments(signedFm);
                std::printf("    TRANSPOSE 0, 1, -1, -12 and TUNING 0, -16 segments:\n      ROM    %s\n      no ROM %s\n", romSegments.c_str(), fmSegments.c_str());
                check(romSegments == fmSegments, "With no ROM, TRANSPOSE and TUNING show signed values as the firmware does");

                // 3k. Hardware ROM mode stacks 2 boards for 24-voice polyphony while keeping board 1 idle on 1 note.
                auto polyRom = romProc();
                polyRom->uiSelectBankAndPatch(0, 99); // Sine Wave (sustained)
                pumpBlocks(*polyRom, 30);
                juce::MidiBuffer oneOn;
                oneOn.addEvent(juce::MidiMessage::noteOn(1, 69, uint8_t(110)), 0);
                const float onePeak = pumpBlocks(*polyRom, 12, &oneOn);
                const uint32_t oneMask = polyRom->getUiSnapshot().panel.activeFmVoices;
                juce::MidiBuffer oneOff;
                oneOff.addEvent(juce::MidiMessage::noteOff(1, 69), 0);
                pumpBlocks(*polyRom, 40, &oneOff);

                juce::MidiBuffer chord24On;
                for (int n = 48; n < 72; ++n)
                    chord24On.addEvent(juce::MidiMessage::noteOn(1, n, uint8_t(100)), 0);
                const float chord24Peak = pumpBlocks(*polyRom, 20, &chord24On);
                const uint32_t chord24Mask = polyRom->getUiSnapshot().panel.activeFmVoices;
                juce::MidiBuffer chord24Off;
                for (int n = 48; n < 72; ++n)
                    chord24Off.addEvent(juce::MidiMessage::noteOff(1, n), 0);
                pumpBlocks(*polyRom, 60, &chord24Off);
                const uint32_t after24Mask = polyRom->getUiSnapshot().panel.activeFmVoices;
                std::printf("    ROM 24-voice: single=0x%06X (peak=%.4f) chord24=0x%06X (peak=%.4f) released=0x%06X\n",
                            oneMask, onePeak, chord24Mask, chord24Peak, after24Mask);
                check((oneMask & 0x0FFFu) != 0u && (oneMask >> 12) == 0u && onePeak > 0.05f,
                      "ROM single note stays on board 0 while board 1 remains idle");
                check(chord24Mask == 0x00FFFFFFu && chord24Peak > 0.2f && after24Mask == 0u,
                      "ROM mode plays 24 simultaneous voices across both boards and releases cleanly");
            }
        }

        // 4. try_to_lock miss MUST clear midiMessages
        {
            juce::AudioBuffer<float> b(2, 128);
            juce::MidiBuffer m;
            m.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
            auto heldLock = proc.lockBoardForTest();
            proc.processBlock(b, m);
            heldLock.unlock();
            check(m.isEmpty(), "try_to_lock miss clears midiMessages (zero MIDI OUT echo)");
            juce::MidiBuffer off;
            off.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
            pumpBlocks(proc, 1, &off);
        }

        // A held note must go silent once its note-off reaches the processor in a block it skips.
        auto tailAfterRelease = [&](auto&& sendNoteOff) {
            auto pPtr = std::make_unique<OpenAmPss680Processor>();
            auto& p = *pPtr;
            p.setStorageRootForTest(tempRoot);
            p.setPlayConfigDetails(0, 2, 48000.0, 512);
            p.prepareToPlay(48000.0, 512);
            juce::MidiBuffer noteOn;
            noteOn.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
            const float held = pumpBlocks(p, 8, &noteOn);
            juce::AudioBuffer<float> b(2, 512);
            juce::MidiBuffer noteOff;
            noteOff.addEvent(juce::MidiMessage::noteOff(1, 60), 100);
            sendNoteOff(p, b, noteOff);
            pumpBlocks(p, 120);
            const float tail = pumpBlocks(p, 4);
            std::printf("    held=%.4f tail=%.6f\n", held, tail);
            return held > 0.05f && tail < 1e-4f;
        };
        check(tailAfterRelease([](OpenAmPss680Processor& p, juce::AudioBuffer<float>& b, juce::MidiBuffer& m) {
                  auto heldLock = p.lockBoardForTest();
                  p.processBlock(b, m);
              }),
              "Note-off in a try_to_lock miss block still releases the note");
        check(tailAfterRelease([](OpenAmPss680Processor& p, juce::AudioBuffer<float>& b, juce::MidiBuffer& m) {
                  p.processBlockBypassed(b, m);
              }),
              "Note-off sent while the host bypasses the plugin still releases the note");
        check(tailAfterRelease([](OpenAmPss680Processor& p, juce::AudioBuffer<float>&, juce::MidiBuffer& m) {
                  juce::AudioBuffer<float> empty(2, 0);
                  p.processBlock(empty, m);
              }),
              "Note-off in a zero-sample block still releases the note");

        // 5. File exports (.syx, .zip w/ temp cleanup, isolated WAV, Ch 16 MIDI clip)
        {
            const juce::File syxOut = tempRoot.getChildFile("export_test.syx");
            check(proc.saveCustomBankSysexFile(syxOut, 0) && syxOut.getSize() == 72,
                  "72-byte Format 00H .syx export succeeds");

            const juce::File zipOut = tempRoot.getChildFile("pack_test.zip");
            const juce::File leakedTmp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("pss680_bank1.syx");
            leakedTmp.deleteFile();
            check(proc.exportPatchPackZip(zipOut) && zipOut.existsAsFile() && !leakedTmp.existsAsFile(),
                  "exportPatchPackZip succeeds and cleans up temp pss680_bank1.syx");

            const juce::File wavOut = proc.renderPreviewWav();
            check(wavOut.existsAsFile() && wavOut.getSize() > 10000, "Isolated renderPreviewWav produces valid WAV");
            wavOut.deleteFile();

            const juce::File midOut = proc.renderSeqMidiClip();
            juce::MidiFile mf;
            bool hasCh16Drum = false;
            if (auto is = midOut.createInputStream(); is && mf.readFrom(*is)) {
                for (int t = 0; t < mf.getNumTracks(); ++t) {
                    const auto* trk = mf.getTrack(t);
                    for (int e = 0; e < trk->getNumEvents(); ++e) {
                        const auto& msg = trk->getEventPointer(e)->message;
                        if (msg.isNoteOn() && msg.getChannel() == 16
                            && msg.getNoteNumber() >= 0x26 && msg.getNoteNumber() <= 0x4F) {
                            hasCh16Drum = true;
                        }
                    }
                }
            }
            check(hasCh16Drum, "renderSeqMidiClip emits PSS-680 Ch 16 percussion notes (0x26..0x4F)");
            midOut.deleteFile();

            // classifyDroppedFiles check
            const auto clsSyx = classifyDroppedFiles({ "/tmp/test.syx" });
            const auto clsRom = classifyDroppedFiles({ "/tmp/xe416d00.bin" });
            const auto clsBad = classifyDroppedFiles({ "/tmp/readme.txt" });
            check(clsSyx.anySupported && clsSyx.hasSysex && clsRom.hasRom && !clsBad.anySupported,
                  "classifyDroppedFiles accurately classifies .syx, .bin, and rejects .txt");
        }

        // 6. Editor creation, expand/collapse, geometry non-overlap & GlyphArrangement text-fit
        std::unique_ptr<OpenAmPss680Editor> ed(static_cast<OpenAmPss680Editor*>(proc.createEditor()));
        check(ed != nullptr && !ed->getWantsKeyboardFocus() && !ed->panel().getWantsKeyboardFocus(),
              "QWERTY capture defaults OFF in plugin editor & panel");
        ed->setSize(OpenAmPss680Editor::kWidth, OpenAmPss680Editor::kCollapsedH);

        auto verifyGeometryAndText = [&](const char* stageName) {
            const auto boxes = ed->panel().collectLayoutBoxes();
            int overlaps = 0;
            for (size_t i = 0; i < boxes.size(); ++i) {
                for (size_t j = i + 1; j < boxes.size(); ++j) {
                    const auto inter = boxes[i].rect.getIntersection(boxes[j].rect);
                    if (inter.getWidth() > 0.5f && inter.getHeight() > 0.5f) {
                        std::printf("    OVERLAP (%s): %s vs %s\n", stageName,
                                    boxes[i].id.toRawUTF8(), boxes[j].id.toRawUTF8());
                        ++overlaps;
                    }
                }
            }
            check(overlaps == 0, stageName);

            const auto labels = ed->panel().collectLabelFitItems();
            int overflows = 0;
            for (const auto& item : labels) {
                juce::GlyphArrangement ga;
                ga.addLineOfText(item.font, item.text, 0.0f, 0.0f);
                const float w = ga.getBoundingBox(0, -1, false).getWidth();
                if (w > item.availableWidth + 2.0f) {
                    std::printf("    TEXT OVERFLOW (%s): '%s' width=%.1f > avail=%.1f\n",
                                stageName, item.text.toRawUTF8(), w, item.availableWidth);
                    ++overflows;
                }
            }
            check(overflows == 0, "GlyphArrangement text-fit passes with zero clipping");
        };

        verifyGeometryAndText("Collapsed faceplate geometry pairwise non-overlap");
        check(ed->panel().getBottom() == ed->getHeight() - OpenAmPss680Editor::kFooterH,
              "Collapsed editor reserves full 20 px version footer below faceplate");

        // Right-click & Alt-click on EDITOR toggle MUST NOT expand editor!
        {
            const auto edBtn = ed->panel().fromLogical(ed->panel().editorToggleRect().getCentre());
            ed->panel().mouseDown(makeMouseEvent(ed->panel(), edBtn, juce::ModifierKeys::rightButtonModifier));
            ed->panel().mouseDown(makeMouseEvent(ed->panel(), edBtn, juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier));
            check(!ed->panel().isExpanded(), "Right-click & Alt-click on EDITOR pill ignored");
            ed->panel().mouseDown(makeMouseEvent(ed->panel(), edBtn, juce::ModifierKeys::leftButtonModifier));
            ed->panel().mouseUp(makeMouseEvent(ed->panel(), edBtn, juce::ModifierKeys::leftButtonModifier));
            check(ed->panel().isExpanded(), "Left-click on EDITOR pill expands Full FM Editor Deck");
        }
        ed->setSize(OpenAmPss680Editor::kWidth, OpenAmPss680Editor::kExpandedH);
        verifyGeometryAndText("Expanded Full FM Editor Deck geometry pairwise non-overlap");
        check(ed->panel().getBottom() == ed->getHeight() - OpenAmPss680Editor::kFooterH,
              "Expanded editor reserves full 20 px version footer below FM Editor Deck");

        // 7. Every-control-slot Mouse Sweep + strict 1:1 GestureRecorder + Shift fine + deltaY==0 guard
        {
            GestureRecorder rec(proc);
            const auto& slots = ed->panel().editorDeck().controlSlots();
            check(slots.size() >= 45, "Editor Deck exposes all 33-byte FM + FX + Mixer control slots");

            for (const auto& sl : slots) {
                const auto pt = ed->panel().fromLogical(sl.bounds.getCentre());
                if (sl.kind == pss680ui::Pss680EditorDeck::ControlKind::Knob) {
                    ed->panel().mouseDown(makeMouseEvent(ed->panel(), pt));
                    ed->panel().mouseDrag(makeMouseEvent(ed->panel(), pt.translated(0.0f, -18.0f)));
                    ed->panel().mouseDrag(makeMouseEvent(ed->panel(), pt.translated(0.0f, -26.0f),
                                                         juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier));
                    ed->panel().mouseUp(makeMouseEvent(ed->panel(), pt.translated(0.0f, -26.0f)));
                    // Zero-delta wheel guard must emit zero gestures
                    juce::MouseWheelDetails zeroWheel{};
                    zeroWheel.deltaY = 0.0f;
                    ed->panel().mouseWheelMove(makeMouseEvent(ed->panel(), pt), zeroWheel);
                    // Double-click reset
                    ed->panel().mouseDoubleClick(makeMouseEvent(ed->panel(), pt, juce::ModifierKeys::leftButtonModifier, 2));
                    continue;
                }
                ed->panel().mouseDown(makeMouseEvent(ed->panel(), pt));
                ed->panel().mouseUp(makeMouseEvent(ed->panel(), pt));
            }

            // Also sweep faceplate VOLUME slider
            const auto volPt = ed->panel().fromLogical(ed->panel().volumeSliderRect().getCentre());
            ed->panel().mouseDown(makeMouseEvent(ed->panel(), volPt));
            ed->panel().mouseDrag(makeMouseEvent(ed->panel(), volPt.translated(0.0f, -20.0f)));
            ed->panel().mouseUp(makeMouseEvent(ed->panel(), volPt.translated(0.0f, -20.0f)));

            std::printf("  GestureRecorder: begins=%d ends=%d writes=%d nested=%d outOfGesture=%d\n",
                        rec.begins, rec.ends, rec.valueWrites, rec.nestedViolations, rec.outOfGestureWrites);
            check(rec.begins > 50 && rec.begins == rec.ends && rec.nestedViolations == 0 && rec.outOfGestureWrites == 0,
                  "Strict 1:1 beginChangeGesture/endChangeGesture pairing across every control slot");

            // No-processBlock snapshot persistence check
            proc.uiSetParamValue(pss680::ParamId::MasterVolume, 0.72f);
            ed->panel().refreshSnapshot();
            check(std::abs(proc.getUiSnapshot().masterVolume - 0.72f) < 0.02f,
                  "UI snapshot mirrors parameter change immediately without processBlock()");
        }

        // 8. Lock Param preservation across preset changes + Undo/Redo + A/B
        {
            proc.uiSetParamValue(pss680::ParamId::Feedback, 2.0f);
            proc.midiCc().setLocked("feedback", true);
            proc.uiSelectBankAndPatch(0, 0); // Synth Brass normally has FB=7
            check(int(std::lround(proc.uiGetParamValue(pss680::ParamId::Feedback))) == 2,
                  "Lock Param preserves feedback=2 across preset change");
            proc.midiCc().setLocked("feedback", false);

            proc.selectAbSlot(0);
            proc.uiSetParamValue(pss680::ParamId::Op1Ar, 15.0f);
            proc.copyActiveAbSlot();
            proc.selectAbSlot(1);
            proc.uiSetParamValue(pss680::ParamId::Op1Ar, 55.0f);
            proc.selectAbSlot(0);
            check(int(std::lround(proc.uiGetParamValue(pss680::ParamId::Op1Ar))) == 15,
                  "A/B compare slots isolate and restore patch edits");

            proc.pushUndoPoint("before_undo");
            proc.uiSetParamValue(pss680::ParamId::Op1Ar, 40.0f);
            proc.pushUndoPoint("after_undo");
            check(proc.canUndo() && proc.performUndo() && proc.canRedo() && proc.performRedo(),
                  "Undo / Redo round-trip cleanly");
        }

        // 9. Hover repaint gating + mouseExit clearing
        {
            const auto knobPt = ed->panel().fromLogical(ed->panel().editorDeck().controlSlots()[0].bounds.getCentre());
            ed->panel().mouseMove(makeMouseEvent(ed->panel(), knobPt));
            const int r0 = ed->panel().repaintCounter();
            ed->panel().mouseMove(makeMouseEvent(ed->panel(), knobPt.translated(1.0f, 0.0f)));
            const int r1 = ed->panel().repaintCounter();
            ed->panel().mouseExit(makeMouseEvent(ed->panel(), { -5.0f, -5.0f }));
            check(r1 == r0 && ed->panel().editorDeck().hoveredSlotIndex() == -1,
                  "Hover repaint gating skips redundant repaints & mouseExit clears hover");

            // A knob drag updates the hover readout.
            auto& deck = ed->panel().editorDeck();
            const auto slotId = deck.controlSlots()[0].paramId;
            const auto& slotSpec = pss680::paramSpec(slotId);
            const float slotValue = proc.uiGetParamValue(slotId);
            proc.uiSetParamValue(slotId, std::round((slotSpec.minVal + slotSpec.maxVal) / 2.0f));
            juce::String hoverValue;
            const auto panelHover = deck.onHoverChanged;
            deck.onHoverChanged = [&](const juce::String& name, const juce::String& value, int cc, bool locked) {
                hoverValue = value;
                panelHover(name, value, cc, locked);
            };
            ed->panel().mouseMove(makeMouseEvent(ed->panel(), knobPt));
            const auto hoverBefore = hoverValue;
            ed->panel().mouseDown(makeMouseEvent(ed->panel(), knobPt));
            ed->panel().mouseDrag(makeMouseEvent(ed->panel(), knobPt.translated(0.0f, -40.0f)));
            ed->panel().mouseUp(makeMouseEvent(ed->panel(), knobPt.translated(0.0f, -40.0f)));
            const juce::String shownValue(pss680::formatParamValue(slotId, proc.uiGetParamValue(slotId)));
            deck.onHoverChanged = panelHover;
            ed->panel().mouseExit(makeMouseEvent(ed->panel(), { -5.0f, -5.0f }));
            proc.uiSetParamValue(slotId, slotValue);
            std::printf("    hover readout %s -> %s after a drag to %s\n", hoverBefore.toRawUTF8(), hoverValue.toRawUTF8(),
                        shownValue.toRawUTF8());
            check(hoverValue == shownValue && hoverValue != hoverBefore, "The hover readout shows the knob value after a drag");
        }

        // 10. ProcessBlock-pumped Pitch Bend Wheel, Mod Wheel, 61-Key, Pads & QWERTY verification
        {
            // Select Voice 99 (Sine Wave) for clean frequency measurement
            proc.uiSelectBankAndPatch(0, 99);
            proc.uiSetParamValue(pss680::ParamId::FxVibrato, 0.0f);
            proc.uiSetParamValue(pss680::ParamId::FxPortamento, 0.0f);
            proc.uiSetParamValue(pss680::ParamId::FxChorus, 0.0f);
            proc.uiSetParamValue(pss680::ParamId::FxDuet, 0.0f);
            proc.uiSetParamValue(pss680::ParamId::PitchBendRange, 2.0f);

            // Pitch Bend wheel drag -> pump -> audible pitch increase -> mouseUp snaps 0.0f
            juce::MidiBuffer onA4;
            onA4.addEvent(juce::MidiMessage::noteOn(1, 69, uint8_t(118)), 0);
            std::vector<float> baseCap, bentCap;
            pumpBlocks(proc, 12, &onA4, &baseCap);
            const double hzBase = measureFreqHz(baseCap, 48000.0);

            const auto pbPt = ed->panel().fromLogical(ed->panel().pitchWheelRect().getCentre());
            ed->panel().mouseDown(makeMouseEvent(ed->panel(), pbPt));
            ed->panel().mouseDrag(makeMouseEvent(ed->panel(), pbPt.translated(0.0f, -50.0f)));
            pumpBlocks(proc, 12, nullptr, &bentCap);
            const double hzBent = measureFreqHz(bentCap, 48000.0);
            check(hzBent > hzBase * 1.04, "Pitch Bend wheel drag bends live pumped audio pitch upward");

            ed->panel().mouseUp(makeMouseEvent(ed->panel(), pbPt.translated(0.0f, -50.0f)));
            pumpBlocks(proc, 2);
            check(std::abs(proc.getUiSnapshot().pitchBend) < 0.01f, "Pitch Bend mouseUp springs back to 0.0");

            // PSS680-c10: negative Pitch Bend Range (-2 ST) reverses wheel polarity, and legacy v2 state migrates 1..12 -> +1..+12.
            proc.uiSetParamValue(pss680::ParamId::PitchBendRange, -2.0f);
            pumpBlocks(proc, 2);
            ed->panel().mouseDown(makeMouseEvent(ed->panel(), pbPt));
            ed->panel().mouseDrag(makeMouseEvent(ed->panel(), pbPt.translated(0.0f, -50.0f)));
            std::vector<float> negBentCap;
            pumpBlocks(proc, 12, nullptr, &negBentCap);
            const double hzNegBent = measureFreqHz(negBentCap, 48000.0);
            check(hzNegBent < hzBase * 0.96, "Negative Pitch Bend Range (-2 ST) bends live audio pitch downward on upward wheel drag");
            ed->panel().mouseUp(makeMouseEvent(ed->panel(), pbPt.translated(0.0f, -50.0f)));
            pumpBlocks(proc, 2);

            juce::MemoryBlock curSt;
            proc.getStateInformation(curSt);
            auto v2Xml = juce::AudioProcessor::getXmlFromBinary(curSt.getData(), static_cast<int>(curSt.getSize()));
            if (v2Xml != nullptr) {
                v2Xml->setAttribute("version", 2);
                if (auto* pXml = v2Xml->getChildByName(proc.apvts().state.getType())) {
                    int ci = 0;
                    while (ci < pXml->getNumChildElements()) {
                        auto* ch = pXml->getChildElement(ci);
                        if (ch->hasTagName("PARAM") && ch->getStringAttribute("id") == "pitch_bend_range")
                            ch->setAttribute("value", 7.0);
                        ++ci;
                    }
                }
                juce::MemoryBlock v2Mb;
                juce::AudioProcessor::copyXmlToBinary(*v2Xml, v2Mb);
                proc.setStateInformation(v2Mb.getData(), static_cast<int>(v2Mb.getSize()));
                auto* pbParam = proc.apvts().getParameter("pitch_bend_range");
                check(std::lround(proc.apvts().getRawParameterValue("pitch_bend_range")->load()) == 7
                          && pbParam != nullptr && pbParam->getText(pbParam->getValue(), 16) == "+7 ST",
                      "Legacy v2 state preserves Pitch Bend Range +7 ST");
            }
            proc.uiSetParamValue(pss680::ParamId::PitchBendRange, 2.0f);

            // Pitch Bend ignores scroll wheel, focusLost snaps 0.0, host MIDI PB syncs UI, CC 121 resets
            juce::MouseWheelDetails upWheel{};
            upWheel.deltaY = 1.0f;
            ed->panel().mouseWheelMove(makeMouseEvent(ed->panel(), pbPt), upWheel);
            check(std::abs(proc.getUiSnapshot().pitchBend) < 0.01f, "Pitch Bend ignores scroll wheel");

            juce::MidiBuffer hostPb;
            hostPb.addEvent(juce::MidiMessage::pitchWheel(1, 14000), 0);
            pumpBlocks(proc, 2, &hostPb);
            check(proc.getUiSnapshot().pitchBend > 0.5f, "Host MIDI Pitch Wheel syncs UI wheel");

            juce::MidiBuffer cc121;
            cc121.addEvent(juce::MidiMessage::controllerEvent(1, 121, 0), 0);
            pumpBlocks(proc, 2, &cc121);
            check(std::abs(proc.getUiSnapshot().pitchBend) < 0.01f, "CC 121 resets Pitch Bend to 0.0");

            // Mod Wheel drag + latch + 3 monotonic scroll ticks + double-click reset + host CC 1 + CC 121
            const auto mwPt = ed->panel().fromLogical(ed->panel().modWheelRect().getCentre());
            ed->panel().mouseDown(makeMouseEvent(ed->panel(), mwPt));
            ed->panel().mouseDrag(makeMouseEvent(ed->panel(), mwPt.translated(0.0f, -65.0f)));
            ed->panel().mouseUp(makeMouseEvent(ed->panel(), mwPt.translated(0.0f, -65.0f)));
            pumpBlocks(proc, 3);
            const float mwLatched = proc.getUiSnapshot().modWheel;
            check(mwLatched > 0.25f, "Mod Wheel stays latched (> 0.25) after mouseUp");

            ed->panel().mouseDoubleClick(makeMouseEvent(ed->panel(), mwPt, juce::ModifierKeys::leftButtonModifier, 2));
            pumpBlocks(proc, 2);
            check(proc.getUiSnapshot().modWheel < 0.01f, "Mod Wheel double-click resets to < 0.01");

            float mwTicks[3] = {};
            for (int t = 0; t < 3; ++t) {
                ed->panel().mouseWheelMove(makeMouseEvent(ed->panel(), mwPt), upWheel);
                pumpBlocks(proc, 1);
                mwTicks[t] = proc.getUiSnapshot().modWheel;
            }
            check(mwTicks[0] > 0.0f && mwTicks[1] > mwTicks[0] && mwTicks[2] > mwTicks[1],
                  "Mod Wheel 3 scroll ticks increase monotonically");

            juce::MidiBuffer hostCc1;
            hostCc1.addEvent(juce::MidiMessage::controllerEvent(1, 1, 100), 0);
            pumpBlocks(proc, 2, &hostCc1);
            check(proc.getUiSnapshot().modWheel > 0.7f, "Host MIDI CC 1 syncs UI Mod Wheel");

            juce::MidiBuffer cc121b;
            cc121b.addEvent(juce::MidiMessage::noteOff(1, 69), 0);
            cc121b.addEvent(juce::MidiMessage::controllerEvent(1, 121, 0), 0);
            pumpBlocks(proc, 2, &cc121b);
            check(proc.getUiSnapshot().modWheel < 0.01f, "CC 121 resets Mod Wheel to 0.0");

            // 61-Key Vertical Y Velocity + Off-Keybed Glissando Release
            const auto kbR = ed->panel().keyboardRect();
            const auto topKeyPt = ed->panel().fromLogical({ kbR.getX() + 400.0f, kbR.getY() + 18.0f });
            const auto botKeyPt = ed->panel().fromLogical({ kbR.getX() + 400.0f, kbR.getBottom() - 8.0f });
            ed->panel().mouseDown(makeMouseEvent(ed->panel(), topKeyPt));
            const int velTop = ed->panel().lastMouseKeyVelocity();
            ed->panel().mouseUp(makeMouseEvent(ed->panel(), topKeyPt));
            ed->panel().mouseDown(makeMouseEvent(ed->panel(), botKeyPt));
            const int velBot = ed->panel().lastMouseKeyVelocity();
            // Drag off keybed -> releases held note!
            ed->panel().mouseDrag(makeMouseEvent(ed->panel(), ed->panel().fromLogical({ kbR.getX() + 400.0f, kbR.getY() - 30.0f })));
            pumpBlocks(proc, 2);
            bool anyKeyStillDown = false;
            for (bool d : proc.getUiSnapshot().keysDown)
                if (d) anyKeyStillDown = true;
            ed->panel().mouseUp(makeMouseEvent(ed->panel(), ed->panel().fromLogical({ kbR.getX() + 400.0f, kbR.getY() - 30.0f })));
            check(velTop < 75 && velBot > 110 && !anyKeyStillDown,
                  "61-key vertical Y velocity (44..127) and off-keybed glissando release work");

            // All 8 Hand Percussion pads & Sets A-D
            proc.uiClearAllKeys();
            pumpBlocks(proc, 3);
            bool setsOk = true;
            float maxPadPeak = 0.0f;
            for (int st = 0; st < 4; ++st) {
                const auto sPt = ed->panel().fromLogical(ed->panel().drumSetRect(st).getCentre());
                ed->panel().mouseDown(makeMouseEvent(ed->panel(), sPt));
                ed->panel().mouseUp(makeMouseEvent(ed->panel(), sPt));
                pumpBlocks(proc, 1);
                if (int(proc.getUiSnapshot().panel.drumPadSet) != st)
                    setsOk = false;
                for (int p = 0; p < 2; ++p) {
                    const auto pPt = ed->panel().fromLogical(ed->panel().drumPadRect(p * 3).getCentre());
                    ed->panel().mouseDown(makeMouseEvent(ed->panel(), pPt));
                    ed->panel().mouseUp(makeMouseEvent(ed->panel(), pPt));
                    maxPadPeak = std::max(maxPadPeak, pumpBlocks(proc, 2));
                }
            }
            check(setsOk && maxPadPeak > 0.02f, "Percussion Sets A-D and Hand Percussion pads switch & sound cleanly");

            // QWERTY syncQwertyKeys: 'Q' -> MIDI 60 + audio, Cmd+C triggers 0 notes, releasing 'Q' while Cmd held still releases
            proc.uiSelectBankAndPatch(0, 0);
            proc.uiClearAllKeys();
            pumpBlocks(proc, 4);
            ed->panel().setQwertyCaptureEnabled(true);

            ed->panel().syncQwertyKeys([](int kc) { return kc == 'Q'; }, juce::ModifierKeys{});
            const float qPeak = pumpBlocks(proc, 6);
            const bool qDown = proc.getUiSnapshot().keysDown[24];
            check(qDown && qPeak > 0.01f, "QWERTY 'Q' triggers MIDI 60 (key 24) with audible FM output");

            // Releasing 'Q' while Cmd is held MUST still release key 24!
            ed->panel().syncQwertyKeys([](int) { return false; }, juce::ModifierKeys::commandModifier);
            pumpBlocks(proc, 2);
            check(!proc.getUiSnapshot().keysDown[24], "Releasing 'Q' while Cmd is held still releases MIDI 60");

            // Cmd+C triggers ZERO notes!
            ed->panel().syncQwertyKeys([](int kc) { return kc == 'C'; }, juce::ModifierKeys::commandModifier);
            pumpBlocks(proc, 2);
            check(!proc.getUiSnapshot().keysDown[16], "Cmd+C triggers zero QWERTY notes");

            // Scale-lock change mid-hold never strands a note + Panic silences cleanly
            auto scExt = proc.getExtendedSettings();
            scExt.rt.scaleLockType = int(suite::ScaleLockType::Major);
            proc.applyExtendedSettings(scExt);
            juce::MidiBuffer onDb;
            onDb.addEvent(juce::MidiMessage::noteOn(1, 61, uint8_t(110)), 0); // C#4 snaps to C4 (60)
            pumpBlocks(proc, 4, &onDb);
            scExt.rt.scaleLockType = int(suite::ScaleLockType::Off);
            proc.applyExtendedSettings(scExt);
            juce::MidiBuffer offDb;
            offDb.addEvent(juce::MidiMessage::noteOff(1, 61), 0); // Must release mapped C4 (60)!
            pumpBlocks(proc, 2, &offDb);
            check(!proc.getUiSnapshot().keysDown[24], "Scale-lock change mid-hold never strands mapped note");

            // Panic silences held note cleanly
            ed->panel().syncQwertyKeys([](int kc) { return kc == 'Q'; }, juce::ModifierKeys{});
            pumpBlocks(proc, 4);
            proc.uiClearAllKeys();
            const float postPanic = pumpBlocks(proc, 4);
            check(!proc.getUiSnapshot().keysDown[24] && postPanic < 0.005f, "Panic immediately silences held notes");

            // One ORCH, AR or VALUE + press acts once in standalone mode.
            const auto orchLeds = proc.getUiSnapshot().panel.bankLeds;
            proc.uiPressOrchMute(0);
            pumpBlocks(proc, 2);
            const bool orchToggled = proc.getUiSnapshot().panel.bankLeds != orchLeds;
            proc.uiPressOrchMute(0);
            proc.uiPressSynthButton(3);
            proc.uiPressSynthButton(0);
            pumpBlocks(proc, 2);
            const char firstAr = proc.getUiSnapshot().panel.rightDisplay[0];
            proc.uiPressSynthButton(0);
            pumpBlocks(proc, 2);
            const char secondAr = proc.getUiSnapshot().panel.rightDisplay[0];
            const float tl0 = proc.uiGetParamValue(pss680::ParamId::Op2Tl);
            proc.uiSetParamValue(pss680::ParamId::Op2Tl, 50.0f);
            proc.uiPressSynthButton(3);
            pumpBlocks(proc, 2);
            proc.uiPressValueStep(1);
            pumpBlocks(proc, 2);
            const int shownTl = std::atoi(proc.getUiSnapshot().panel.rightDisplay.c_str() + 1);
            const float stepTl = proc.uiGetParamValue(pss680::ParamId::Op2Tl);
            proc.uiSetParamValue(pss680::ParamId::Op2Tl, tl0);
            pumpBlocks(proc, 2);
            std::printf("    one press each: ORCH LED changed %d, AR shows %c then %c, OP2 TL 50 -> shown %d, parameter %.0f\n",
                        int(orchToggled), firstAr, secondAr, shownTl, stepTl);
            check(orchToggled && firstAr == '0' && secondAr == '1' && shownTl == 51 && stepTl == 51.0f,
                  "In standalone mode one ORCH, AR or VALUE + press acts one time");
        }

        // 11. Suite Backport Regressions: mono multi-bus & oversized mono chunking, lockMasterSection recall,
        //     locked user-patch/paste vs unblocked Undo/A-B, LastSessionState restore scope, WAV/MIDI overwrite
        {
            // 11a. Bounded multi-bus & oversized mono block chunking (128, 2048, and 8192 > 4096 scratch)
            {
                auto monoProcPtr = std::make_unique<OpenAmPss680Processor>();
                auto& monoProc = *monoProcPtr;
                monoProc.setStorageRootForTest(tempRoot);
                monoProc.setPlayConfigDetails(0, 2, 48000.0, 512);
                monoProc.prepareToPlay(48000.0, 512);
                monoProc.uiSelectBankAndPatch(0, 0);

                auto runMonoBlock = [&](int numSamples, const std::vector<std::pair<int, int>>& noteOns) {
                    juce::AudioBuffer<float> buf(1, numSamples);
                    juce::MidiBuffer midi;
                    for (const auto& [offset, note] : noteOns)
                        midi.addEvent(juce::MidiMessage::noteOn(1, note, uint8_t(110)), offset);
                    monoProc.processBlock(buf, midi);
                    bool allFinite = true;
                    float peakFirst = 0.0f;
                    float peakSecond = 0.0f;
                    const float* ch0 = buf.getReadPointer(0);
                    const int split = numSamples / 2;
                    for (int i = 0; i < numSamples; ++i) {
                        if (!std::isfinite(ch0[i]))
                            allFinite = false;
                        if (i < split)
                            peakFirst = std::max(peakFirst, std::abs(ch0[i]));
                        if (i >= split)
                            peakSecond = std::max(peakSecond, std::abs(ch0[i]));
                    }
                    return std::tuple<bool, float, float>{ allFinite, peakFirst, peakSecond };
                };

                const auto [finLate, pLateEarly, pLateAfter] = runMonoBlock(8192, { { 5000, 64 } });
                const auto [fin128, p128a, p128b] = runMonoBlock(128, { { 0, 60 } });
                const auto [fin2048, p2048a, p2048b] = runMonoBlock(2048, { { 0, 64 } });
                const auto [fin8192, p8192a, p8192b] = runMonoBlock(8192, { { 0, 60 }, { 5000, 67 } });
                check(finLate && pLateEarly < 1e-5f && pLateAfter > 1e-4f
                          && fin128 && (p128a > 1e-4f || p128b > 1e-4f)
                          && fin2048 && (p2048a > 1e-4f || p2048b > 1e-4f)
                          && fin8192 && p8192a > 1e-4f && p8192b > 1e-4f,
                      "1-channel mono buffers (128, 2048, oversized 8192) render finite sample-accurate audio across chunks with zero OOB");

                // Enable aux stereo bus 1 while passing undersized 1-ch buffer -> must not OOB
                auto buses = monoProc.getBusesLayout();
                buses.outputBuses.getReference(1) = juce::AudioChannelSet::stereo();
                if (monoProc.checkBusesLayoutSupported(buses))
                    monoProc.setBusesLayout(buses);
                const auto [finAux1ch, pAuxA, pAuxB] = runMonoBlock(512, { { 0, 62 } });
                check(finAux1ch && (pAuxA > 1e-4f || pAuxB > 1e-4f),
                      "Enabled aux stereo bus safely bounds against undersized 1-channel buffer");
            }

            // 11b. lockMasterSection preservation in setStateInformation (v2 & v1) + cold project recall
            {
                auto pUnlockedPtr = std::make_unique<OpenAmPss680Processor>();
                auto& pUnlocked = *pUnlockedPtr;
                pUnlocked.setStorageRootForTest(tempRoot);
                pUnlocked.setPlayConfigDetails(0, 2, 48000.0, 512);
                pUnlocked.prepareToPlay(48000.0, 512);
                pUnlocked.uiSetMasterVolume(1.25f);
                auto sUn = pUnlocked.getExtendedSettings();
                sUn.rt.lockMasterSection = false;
                sUn.rt.masterVolumeDb = 3.0f;
                sUn.rt.limiterMode = int(suite::SafetyLimiter::Mode::Off);
                sUn.rt.limiterCeilingDb = -0.1f;
                pUnlocked.applyExtendedSettings(sUn);
                juce::MemoryBlock blobUnlocked;
                pUnlocked.getStateInformation(blobUnlocked);

                auto pLockedPtr = std::make_unique<OpenAmPss680Processor>();
                auto& pLocked = *pLockedPtr;
                pLocked.setStorageRootForTest(tempRoot);
                pLocked.setPlayConfigDetails(0, 2, 48000.0, 512);
                pLocked.prepareToPlay(48000.0, 512);
                pLocked.uiSetMasterVolume(0.42f);
                auto sLk = pLocked.getExtendedSettings();
                sLk.rt.lockMasterSection = true;
                sLk.rt.masterVolumeDb = -6.0f;
                sLk.rt.limiterMode = int(suite::SafetyLimiter::Mode::Brickwall);
                sLk.rt.limiterCeilingDb = -1.5f;
                pLocked.applyExtendedSettings(sLk);
                juce::MemoryBlock blobLocked;
                pLocked.getStateInformation(blobLocked);

                // prevLock == true protects master section across incoming v2 blob
                pLocked.setStateInformation(blobUnlocked.getData(), int(blobUnlocked.getSize()));
                const auto afterV2 = pLocked.getExtendedSettings().rt;
                const float volAfterV2 = pLocked.apvts().getRawParameterValue("master_volume")->load();
                check(afterV2.lockMasterSection
                          && std::abs(afterV2.masterVolumeDb - (-6.0f)) < 0.05f
                          && afterV2.limiterMode == int(suite::SafetyLimiter::Mode::Brickwall)
                          && std::abs(afterV2.limiterCeilingDb - (-1.5f)) < 0.05f
                          && std::abs(volAfterV2 - 0.42f) < 0.02f,
                      "lockMasterSection (prevLock==true) preserves masterVolumeDb, limiterMode, ceiling, and APVTS master_volume across v2 recall");

                // prevLock == true also protects master_volume across legacy v1 blob
                pLocked.setStateInformation(legMb.getData(), int(legMb.getSize()));
                const float volAfterV1 = pLocked.apvts().getRawParameterValue("master_volume")->load();
                check(pLocked.getExtendedSettings().rt.lockMasterSection
                          && std::abs(volAfterV1 - 0.42f) < 0.02f,
                      "lockMasterSection (prevLock==true) preserves master section across legacy v1 recall");

                // prevLock == false cold project recall restores locked project's master values cleanly
                auto pColdPtr = std::make_unique<OpenAmPss680Processor>();
                auto& pCold = *pColdPtr;
                pCold.setStorageRootForTest(tempRoot);
                pCold.setPlayConfigDetails(0, 2, 48000.0, 512);
                pCold.prepareToPlay(48000.0, 512);
                pCold.setStateInformation(blobLocked.getData(), int(blobLocked.getSize()));
                const auto coldRt = pCold.getExtendedSettings().rt;
                const float coldVol = pCold.apvts().getRawParameterValue("master_volume")->load();
                check(coldRt.lockMasterSection
                          && std::abs(coldRt.masterVolumeDb - (-6.0f)) < 0.05f
                          && coldRt.limiterMode == int(suite::SafetyLimiter::Mode::Brickwall)
                          && std::abs(coldRt.limiterCeilingDb - (-1.5f)) < 0.05f
                          && std::abs(coldVol - 0.42f) < 0.02f,
                      "Cold project recall (prevLock==false) restores saved locked master section without clobbering");
            }

            // 11c. User patch load, clipboard paste & initPatch preserve locked master + locked params,
            //      while Undo/Redo/A-B remain unblocked
            {
                auto pPatchPtr = std::make_unique<OpenAmPss680Processor>();
                auto& pPatch = *pPatchPtr;
                pPatch.setStorageRootForTest(tempRoot);
                pPatch.setPlayConfigDetails(0, 2, 48000.0, 512);
                pPatch.prepareToPlay(48000.0, 512);

                pPatch.uiSetMasterVolume(1.15f);
                pPatch.uiSetParamValue(pss680::ParamId::Feedback, 7.0f);
                pPatch.uiSetParamValue(pss680::ParamId::Op1Ar, 20.0f);
                pPatch.uiSetParamValue(pss680::ParamId::FxChorus, 1.0f);
                pPatch.copyPatchToClipboard();
                check(pPatch.saveCurrentPatchToUserBank("LockTestPatch", "user_default", "Lead"),
                      "Saved user .pss680patch for lock preservation test");

                pPatch.uiSetMasterVolume(0.35f);
                pPatch.uiSetParamValue(pss680::ParamId::Feedback, 2.0f);
                pPatch.uiSetParamValue(pss680::ParamId::Op1Ar, 52.0f);
                pPatch.uiSetParamValue(pss680::ParamId::FxChorus, 0.0f);
                auto lk = pPatch.getExtendedSettings();
                lk.rt.lockMasterSection = true;
                pPatch.applyExtendedSettings(lk);
                pPatch.midiCc().setLocked("feedback", true);
                pPatch.midiCc().setLocked("fx_chorus", true);

                // Clipboard paste preserves locked master + locked params and updates unlocked op1_ar
                check(pPatch.pastePatchFromClipboard(), "pastePatchFromClipboard succeeds");
                const float pasteVol = pPatch.apvts().getRawParameterValue("master_volume")->load();
                const int pasteFbApvts = int(std::lround(pPatch.uiGetParamValue(pss680::ParamId::Feedback)));
                const int pasteFbPatch = pss680::readPatchParam(pPatch.uiReadActiveVoicePatch(), pss680::ParamId::Feedback);
                const int pasteCh = int(std::lround(pPatch.uiGetParamValue(pss680::ParamId::FxChorus)));
                const int pasteAr = int(std::lround(pPatch.uiGetParamValue(pss680::ParamId::Op1Ar)));
                check(std::abs(pasteVol - 0.35f) < 0.02f && pasteFbApvts == 2 && pasteFbPatch == 2
                          && pasteCh == 0 && pasteAr == 20,
                      "pastePatchFromClipboard preserves locked master_volume & locked params (APVTS + VoicePatch)");

                // User patch load (.pss680patch) preserves locked master + locked params and updates unlocked op1_ar
                pPatch.uiSetParamValue(pss680::ParamId::Op1Ar, 52.0f);
                suite::PatchRecord userRec;
                bool foundUserRec = false;
                for (const auto& b : pPatch.patchManager().banks()) {
                    if (b.id != "user_default")
                        continue;
                    for (const auto& r : b.patches) {
                        if (r.name == "LockTestPatch") {
                            userRec = r;
                            foundUserRec = true;
                            break;
                        }
                    }
                }
                check(foundUserRec && pPatch.loadPatchRecord(userRec), "loadPatchRecord loads saved user .pss680patch");
                const float loadVol = pPatch.apvts().getRawParameterValue("master_volume")->load();
                const int loadFbApvts = int(std::lround(pPatch.uiGetParamValue(pss680::ParamId::Feedback)));
                const int loadFbPatch = pss680::readPatchParam(pPatch.uiReadActiveVoicePatch(), pss680::ParamId::Feedback);
                const int loadCh = int(std::lround(pPatch.uiGetParamValue(pss680::ParamId::FxChorus)));
                const int loadAr = int(std::lround(pPatch.uiGetParamValue(pss680::ParamId::Op1Ar)));
                check(std::abs(loadVol - 0.35f) < 0.02f && loadFbApvts == 2 && loadFbPatch == 2
                          && loadCh == 0 && loadAr == 20,
                      "loadPatchRecord (.pss680patch) preserves locked master_volume & locked params (APVTS + VoicePatch)");

                // initPatch respects lockMasterSection
                pPatch.initPatch();
                check(std::abs(pPatch.apvts().getRawParameterValue("master_volume")->load() - 0.35f) < 0.02f,
                      "initPatch respects lockMasterSection");

                // Undo/Redo and A/B Compare remain unblocked even while locked
                pPatch.selectAbSlot(0);
                pPatch.uiSetMasterVolume(0.35f);
                pPatch.uiSetParamValue(pss680::ParamId::Feedback, 2.0f);
                pPatch.copyActiveAbSlot();
                pPatch.selectAbSlot(1);
                pPatch.uiSetMasterVolume(0.80f);
                pPatch.uiSetParamValue(pss680::ParamId::Feedback, 5.0f);
                pPatch.selectAbSlot(0);
                const bool ab0Ok = std::abs(pPatch.apvts().getRawParameterValue("master_volume")->load() - 0.35f) < 0.02f
                                   && int(std::lround(pPatch.uiGetParamValue(pss680::ParamId::Feedback))) == 2;
                pPatch.selectAbSlot(1);
                const bool ab1Ok = std::abs(pPatch.apvts().getRawParameterValue("master_volume")->load() - 0.80f) < 0.02f
                                   && int(std::lround(pPatch.uiGetParamValue(pss680::ParamId::Feedback))) == 5;
                check(ab0Ok && ab1Ok, "A/B compare remains unblocked on locked master_volume & locked feedback");

                pPatch.pushUndoPoint("locked_before");
                pPatch.uiSetMasterVolume(0.50f);
                pPatch.uiSetParamValue(pss680::ParamId::Feedback, 1.0f);
                pPatch.pushUndoPoint("locked_after");
                const bool undoRan = pPatch.performUndo();
                const bool undoOk = undoRan
                                    && std::abs(pPatch.apvts().getRawParameterValue("master_volume")->load() - 0.80f) < 0.02f
                                    && int(std::lround(pPatch.uiGetParamValue(pss680::ParamId::Feedback))) == 5;
                const bool redoRan = pPatch.performRedo();
                const bool redoOk = redoRan
                                    && std::abs(pPatch.apvts().getRawParameterValue("master_volume")->load() - 0.50f) < 0.02f
                                    && int(std::lround(pPatch.uiGetParamValue(pss680::ParamId::Feedback))) == 1;
                check(undoOk && redoOk, "Undo / Redo remain unblocked on locked master_volume & locked feedback");
            }

            // 11d. LastSessionState::onExternalStateRestored() runs outside suppressMarkingDirty() on v2 & v1 paths
            {
                const juce::File tmpSess = tempRoot.getChildFile("last_session_test.bin");
                bool dirtyAfterV1 = false;
                bool dirtyAfterV2 = false;
                bool flushedOk = false;
                {
                    auto pSessPtr = std::make_unique<OpenAmPss680Processor>();
                    auto& pSess = *pSessPtr;
                    pSess.setStorageRootForTest(tempRoot);
                    pSess.setPlayConfigDetails(0, 2, 48000.0, 512);
                    pSess.prepareToPlay(48000.0, 512);
                    std::unique_ptr<juce::AudioProcessorEditor> sessEd(pSess.createEditorIfNeeded());
                    check(pSess.getActiveEditor() != nullptr, "Active editor attached for LastSessionState restore test");
                    pSess.lastSessionForTesting().enableForTesting(tmpSess);
                    check(!pSess.lastSessionForTesting().isDirty(), "LastSessionState starts clean after enableForTesting");

                    pSess.setStateInformation(legMb.getData(), int(legMb.getSize()));
                    dirtyAfterV1 = pSess.lastSessionForTesting().isDirty();
                    pSess.lastSessionForTesting().flushIfDirty();

                    pSess.setStateInformation(stateV2.getData(), int(stateV2.getSize()));
                    dirtyAfterV2 = pSess.lastSessionForTesting().isDirty();
                    pSess.lastSessionForTesting().flushIfDirty();
                    flushedOk = !pSess.lastSessionForTesting().isDirty() && tmpSess.existsAsFile();
                    sessEd.reset();
                }

                check(dirtyAfterV1 && dirtyAfterV2 && flushedOk,
                      "LastSessionState::onExternalStateRestored() marks dirty outside suppressMarkingDirty() on v2 & v1 paths");

                // Restart recall from persisted session file after clean processor shutdown
                auto pRestartPtr = std::make_unique<OpenAmPss680Processor>();
                auto& pRestart = *pRestartPtr;
                pRestart.setStorageRootForTest(tempRoot);
                pRestart.setPlayConfigDetails(0, 2, 48000.0, 512);
                pRestart.prepareToPlay(48000.0, 512);
                pRestart.lastSessionForTesting().enableForTesting(tmpSess);
                check(pRestart.activeBankIndex() == 1 && pRestart.activePatchIndex() == 7,
                      "LastSessionState restart cleanly recalls persisted bank & patch");
            }

            // 11e. File overwrite truncation (WavDragButton, MidiDragButton, StandaloneAudioBridge)
            {
                juce::AudioBuffer<float> longWav(2, 4096);
                longWav.clear();
                juce::AudioBuffer<float> shortWav(2, 256);
                shortWav.clear();
                const auto wavFileLong = suite::WavDragButton::writeTempWav("pss680_trunc_test", longWav, 48000.0);
                const auto szWavLong = wavFileLong.getSize();
                const auto wavFileShort = suite::WavDragButton::writeTempWav("pss680_trunc_test", shortWav, 48000.0);
                const auto szWavShort = wavFileShort.getSize();
                wavFileShort.deleteFile();
                check(szWavLong > 10000 && szWavShort > 0 && szWavShort < szWavLong / 2,
                      "WavDragButton::writeTempWav deletes/truncates existing WAV before overwrite");

                juce::MidiMessageSequence longSeq, shortSeq;
                for (int i = 0; i < 24; ++i) {
                    longSeq.addEvent(juce::MidiMessage::noteOn(1, 60 + (i % 12), uint8_t(100)), i * 120.0);
                    longSeq.addEvent(juce::MidiMessage::noteOff(1, 60 + (i % 12)), i * 120.0 + 60.0);
                }
                shortSeq.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0.0);
                shortSeq.addEvent(juce::MidiMessage::noteOff(1, 60), 60.0);
                const auto midLong = suite::MidiDragButton::writeTempMidi("pss680_trunc_test", longSeq);
                const auto szMidLong = midLong.getSize();
                const auto midShort = suite::MidiDragButton::writeTempMidi("pss680_trunc_test", shortSeq);
                const auto szMidShort = midShort.getSize();
                midShort.deleteFile();
                check(szMidLong > szMidShort && szMidShort > 0,
                      "MidiDragButton::writeTempMidi deletes/truncates existing MIDI before overwrite");

                const juce::File recFile = tempRoot.getChildFile("standalone_rec_trunc.wav");
                std::vector<uint8_t> junk(32768, 0xAB);
                recFile.replaceWithData(junk.data(), junk.size());
                const bool started = suite::StandaloneAudioBridge::instance().startRecordingWav(recFile, 48000.0, 2);
                suite::StandaloneAudioBridge::instance().stopRecordingWav();
                check(started && recFile.existsAsFile() && recFile.getSize() < 1024,
                      "StandaloneAudioBridge::startRecordingWav deletes existing file before creating stream");

                // Also verify renderPreviewWav() & renderSeqMidiClip() truncate pre-existing oversized files
                const juce::File prevWav = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                               .getChildFile("OpenAM-PSS680-Preview.wav");
                std::vector<uint8_t> bigJunk(1024 * 1024, 0xCD);
                prevWav.replaceWithData(bigJunk.data(), bigJunk.size());
                const auto wrotePrev = proc.renderPreviewWav();
                const auto prevSize = wrotePrev.getSize();
                wrotePrev.deleteFile();
                check(prevSize > 10000 && prevSize < 600000,
                      "renderPreviewWav deletes/truncates pre-existing oversized WAV before overwrite");

                const juce::File prevMid = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                               .getChildFile("OpenAM-PSS680-Pattern.mid");
                prevMid.replaceWithData(junk.data(), junk.size());
                const auto wroteMid = proc.renderSeqMidiClip();
                const auto midSize = wroteMid.getSize();
                wroteMid.deleteFile();
                check(midSize > 64 && midSize < 4096,
                      "renderSeqMidiClip deletes/truncates pre-existing oversized MIDI before overwrite");
            }

            // 11f. Adversarial regressions: stereo-to-mono chorus downmix & 5-ch mono+aux routing,
            //      PDC latency preservation under lockMasterSection, stale MIDI CC override cleanup on v2/v1/patch load,
            //      foreign XML rejection, user patch undo/dirty/clamp, and synthetic-ROM hardware mode checks
            {
                // Stereo-to-mono chorus downmix accuracy & 5-ch (1 mono main + 2 FM + 2 Drums) routing
                {
                    auto pStereoPtr = std::make_unique<OpenAmPss680Processor>();
                    auto& pStereo = *pStereoPtr;
                    auto pMonoPtr = std::make_unique<OpenAmPss680Processor>();
                    auto& pMono = *pMonoPtr;
                    pStereo.setStorageRootForTest(tempRoot);
                    pMono.setStorageRootForTest(tempRoot);
                    pStereo.setPlayConfigDetails(0, 2, 48000.0, 512);
                    pStereo.prepareToPlay(48000.0, 512);
                    pMono.setPlayConfigDetails(0, 1, 48000.0, 512);
                    pMono.prepareToPlay(48000.0, 512);
                    pStereo.uiSelectBankAndPatch(0, 0);
                    pMono.uiSelectBankAndPatch(0, 0);
                    pStereo.uiSetParamValue(pss680::ParamId::FxChorus, 1.0f);
                    pMono.uiSetParamValue(pss680::ParamId::FxChorus, 1.0f);
                    auto extOff = pStereo.getExtendedSettings();
                    extOff.rt.limiterMode = int(suite::SafetyLimiter::Mode::Off);
                    pStereo.applyExtendedSettings(extOff);
                    pMono.applyExtendedSettings(extOff);

                    juce::AudioBuffer<float> stBuf(2, 512), moBuf(1, 512);
                    juce::MidiBuffer m1, m2;
                    m1.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(110)), 0);
                    m2.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(110)), 0);
                    pStereo.processBlock(stBuf, m1);
                    pMono.processBlock(moBuf, m2);

                    float maxDownmixErr = 0.0f;
                    float maxLrDiff = 0.0f;
                    for (int i = 0; i < 512; ++i) {
                        const float l = stBuf.getSample(0, i);
                        const float r = stBuf.getSample(1, i);
                        const float expectedMono = 0.5f * (l + r);
                        maxLrDiff = std::max(maxLrDiff, std::abs(l - r));
                        maxDownmixErr = std::max(maxDownmixErr, std::abs(moBuf.getSample(0, i) - expectedMono));
                    }
                    check(maxLrDiff > 1e-3f && maxDownmixErr < 1e-4f,
                          "Mono main bus downmixes stereo chorus as exact 0.5*(L+R) without dropping R");

                    // 5-channel layout: Bus 0 Mono (ch0) + Bus 1 Stereo FM (ch1..2) + Bus 2 Stereo Drums (ch3..4)
                    auto lay5 = pMono.getBusesLayout();
                    lay5.outputBuses.getReference(0) = juce::AudioChannelSet::mono();
                    lay5.outputBuses.getReference(1) = juce::AudioChannelSet::stereo();
                    lay5.outputBuses.getReference(2) = juce::AudioChannelSet::stereo();
                    const bool set5 = pMono.checkBusesLayoutSupported(lay5) && pMono.setBusesLayout(lay5);
                    juce::AudioBuffer<float> buf5(5, 512);
                    juce::MidiBuffer m5;
                    m5.addEvent(juce::MidiMessage::noteOn(1, 64, uint8_t(110)), 0);
                    pMono.uiPressDrumPad(0, 0.9f);
                    pMono.processBlock(buf5, m5);
                    float pkMain = 0.0f, pkFm = 0.0f, pkDr = 0.0f;
                    for (int i = 0; i < 512; ++i) {
                        pkMain = std::max(pkMain, std::abs(buf5.getSample(0, i)));
                        pkFm = std::max(pkFm, std::max(std::abs(buf5.getSample(1, i)), std::abs(buf5.getSample(2, i))));
                        pkDr = std::max(pkDr, std::max(std::abs(buf5.getSample(3, i)), std::abs(buf5.getSample(4, i))));
                    }
                    check(set5 && pkMain > 1e-4f && pkFm > 1e-4f && pkDr > 1e-4f,
                          "5-ch Mono Main + Stereo FM + Stereo Drums multi-bus layout routes all 3 buses cleanly");
                }

                // Lookahead PDC latency preserved under lockMasterSection and recalled on cold load
                {
                    auto pLaPtr = std::make_unique<OpenAmPss680Processor>();
                    auto& pLa = *pLaPtr;
                    pLa.setStorageRootForTest(tempRoot);
                    pLa.setPlayConfigDetails(0, 2, 48000.0, 512);
                    pLa.prepareToPlay(48000.0, 512);
                    auto sLa = pLa.getExtendedSettings();
                    sLa.rt.lockMasterSection = true;
                    sLa.rt.limiterMode = int(suite::SafetyLimiter::Mode::Lookahead);
                    pLa.applyExtendedSettings(sLa);
                    juce::MemoryBlock blobLa;
                    pLa.getStateInformation(blobLa);

                    // Incoming unlocked SoftClip (0 smp) must not clear locked Lookahead latency (64 smp)
                    pLa.setStateInformation(stateV2.getData(), int(stateV2.getSize()));
                    const int latLocked = pLa.getLatencySamples();

                    // Cold instance restores Lookahead latency (64 smp)
                    auto pColdLaPtr = std::make_unique<OpenAmPss680Processor>();
                    auto& pColdLa = *pColdLaPtr;
                    pColdLa.setStorageRootForTest(tempRoot);
                    pColdLa.setPlayConfigDetails(0, 2, 48000.0, 512);
                    pColdLa.prepareToPlay(48000.0, 512);
                    pColdLa.setStateInformation(blobLa.getData(), int(blobLa.getSize()));
                    const int latCold = pColdLa.getLatencySamples();
                    check(latLocked == suite::SafetyLimiter::kLookaheadSamples
                              && latCold == suite::SafetyLimiter::kLookaheadSamples,
                          "Lookahead PDC latency (64 smp) preserved under prevLock==true and restored on cold load");
                }

                // Stale MIDI CC performance overrides cleared before standaloneFm sync on v2, legacy v1, and patch load
                {
                    auto pCcPtr = std::make_unique<OpenAmPss680Processor>();
                    auto& pCc = *pCcPtr;
                    pCc.setStorageRootForTest(tempRoot);
                    pCc.setPlayConfigDetails(0, 2, 48000.0, 512);
                    pCc.prepareToPlay(48000.0, 512);
                    pCc.uiSetParamValue(pss680::ParamId::FxChorus, 0.0f);
                    pCc.uiSetMasterVolume(0.65f);
                    juce::MemoryBlock v2Dry;
                    pCc.getStateInformation(v2Dry);
                    pCc.copyPatchToClipboard();

                    pCc.midiCc().assignCc("fx_chorus", 74);
                    pCc.midiCc().assignCc("master_volume", 7);
                    pCc.midiCc().applyCc(74, 127); // runtime override fx_chorus = 1.0 while APVTS = 0.0
                    pCc.midiCc().applyCc(7, 10);   // runtime override master_volume ~0.12 while APVTS = 0.65

                    // Legacy v1 restore must clear stale CC overrides (not leave master_volume stuck at 0.12)
                    pCc.setStateInformation(legMb.getData(), int(legMb.getSize()));
                    const bool v1CcCleared = std::abs(pCc.midiCc().valueFor("master_volume") - 0.65f) < 0.02f
                                             && std::abs(pCc.getUiSnapshot().masterVolume - 0.65f) < 0.02f
                                             && pCc.midiCc().valueFor("fx_chorus") < 0.5f;
                    check(v1CcCleared, "Legacy v1 setStateInformation clears stale MIDI CC performance overrides");

                    // v2 restore must sync standaloneFm AFTER midiCc_.restoreState so chorus override doesn't leak
                    pCc.midiCc().assignCc("fx_chorus", 74);
                    pCc.midiCc().applyCc(74, 127);
                    pCc.setStateInformation(v2Dry.getData(), int(v2Dry.getSize()));
                    check(!pCc.getUiSnapshot().panel.stereoChorusHw && pCc.midiCc().valueFor("fx_chorus") < 0.5f,
                          "v2 setStateInformation clears stale MIDI CC overrides before standaloneFm sync");

                    // Clipboard paste / patch load must clear stale CC overrides on unlocked params
                    pCc.midiCc().assignCc("fx_chorus", 74);
                    pCc.midiCc().applyCc(74, 127);
                    pCc.pastePatchFromClipboard();
                    check(!pCc.getUiSnapshot().panel.stereoChorusHw && pCc.midiCc().valueFor("fx_chorus") < 0.5f,
                          "applyPatchStateBlock clears stale MIDI CC performance overrides on unlocked params");
                }

                // Foreign/unrelated XML root tag must be rejected without mutating state or CC mappings/locks
                {
                    auto pForPtr = std::make_unique<OpenAmPss680Processor>();
                    auto& pFor = *pForPtr;
                    pFor.setStorageRootForTest(tempRoot);
                    pFor.setPlayConfigDetails(0, 2, 48000.0, 512);
                    pFor.prepareToPlay(48000.0, 512);
                    pFor.uiSelectBankAndPatch(1, 7);
                    pFor.midiCc().assignCc("fx_chorus", 74);
                    pFor.midiCc().setLocked("feedback", true);

                    const juce::File foreignSess = tempRoot.getChildFile("foreign_sess.bin");
                    std::unique_ptr<juce::AudioProcessorEditor> fEd(pFor.createEditorIfNeeded());
                    pFor.lastSessionForTesting().enableForTesting(foreignSess);

                    juce::XmlElement foreign("ForeignPluginState");
                    foreign.setAttribute("foo", 42);
                    juce::MemoryBlock foreignMb;
                    juce::AudioProcessor::copyXmlToBinary(foreign, foreignMb);
                    pFor.setStateInformation(foreignMb.getData(), int(foreignMb.getSize()));
                    const bool foreignClean = !pFor.lastSessionForTesting().isDirty();
                    fEd.reset();
                    check(pFor.activeBankIndex() == 1 && pFor.activePatchIndex() == 7
                              && pFor.midiCc().assignment("fx_chorus") == 74
                              && pFor.midiCc().isLocked("feedback") && foreignClean,
                          "Foreign XML root tag is rejected cleanly without wiping bank/patch/CC/locks or dirtying session");
                }

                // User .pss680patch load clears dirty flag, pushes Undo point, and clamps OOB bank/patch metadata
                {
                    auto pUserPtr = std::make_unique<OpenAmPss680Processor>();
                    auto& pUser = *pUserPtr;
                    pUser.setStorageRootForTest(tempRoot);
                    pUser.setPlayConfigDetails(0, 2, 48000.0, 512);
                    pUser.prepareToPlay(48000.0, 512);
                    pUser.uiSetParamValue(pss680::ParamId::Op1Ar, 19.0f);
                    check(pUser.saveCurrentPatchToUserBank("UndoCleanPatch", "user_default", "Lead"),
                          "Saved UndoCleanPatch for undo/dirty regression");
                    pUser.uiSetParamValue(pss680::ParamId::Op1Ar, 47.0f);
                    pUser.pushUndoPoint("before_user_load");
                    check(pUser.isPatchDirty(), "Editing Op1Ar marks patch dirty before user patch load");

                    suite::PatchRecord rec;
                    bool found = false;
                    for (const auto& b : pUser.patchManager().banks()) {
                        for (const auto& r : b.patches) {
                            if (r.name == "UndoCleanPatch") { rec = r; found = true; break; }
                        }
                    }
                    check(found && pUser.loadPatchRecord(rec), "loadPatchRecord loads UndoCleanPatch");
                    const bool cleanAfterLoad = !pUser.isPatchDirty()
                                                && int(std::lround(pUser.uiGetParamValue(pss680::ParamId::Op1Ar))) == 19;
                    const bool undoRevertsLoad = pUser.performUndo()
                                                 && int(std::lround(pUser.uiGetParamValue(pss680::ParamId::Op1Ar))) == 47;
                    check(cleanAfterLoad && undoRevertsLoad,
                          "loadPatchRecord (.pss680patch) clears dirty flag and pushes Undo point");

                    // Out-of-range bank/patch metadata in external .pss680patch is safely clamped
                    juce::ValueTree badPatch("PSS680Patch");
                    badPatch.addChild(pUser.apvts().copyState(), -1, nullptr);
                    badPatch.setProperty("bank", 999, nullptr);
                    badPatch.setProperty("patch", -5, nullptr);
                    juce::MemoryBlock badMb;
                    { juce::MemoryOutputStream mos(badMb, false); badPatch.writeToStream(mos); }
                    const juce::File badFile = tempRoot.getChildFile("oob_meta.pss680patch");
                    badFile.replaceWithData(badMb.getData(), badMb.getSize());
                    check(pUser.importPatchFile(badFile)
                              && pUser.activeBankIndex() >= 0 && pUser.activeBankIndex() < pUser.bankCount()
                              && pUser.activePatchIndex() >= 0,
                          "importPatchFile (.pss680patch) clamps out-of-range bank/patch indices safely");
                }

                // Synthetic 65C02 ROM hardware-mode verification:
                // 1) applyPatchStateBlock(mb, true) with zero locked FM params queues 0 SysEx bytes (never clobbers Custom Bank)
                // 2) applyPatchStateBlock(mb, true) with locked FM param differing from patch queues exact 72-byte SysEx frame
                // 3) Hardware-mode oversized 8192-sample mono block & undersized 1-ch aux-enabled block run safely
                {
                    const juce::File synthRomDir = tempRoot.getChildFile("synth_roms");
                    synthRomDir.createDirectory();
                    std::vector<uint8_t> prog(pss680::Pss680Board::kProgRomSize, 0xEA); // NOP
                    // $8000: minimal 65C02 boot stub satisfying bootUntilReady() immediately:
                    //   LDA #$40; STA $2516; LDA #$09; STA $2587; LDA #$3F; STA $1803; STA $1804; STA $1809
                    const uint8_t bootCode[] = {
                        0xA9, 0x40, 0x8D, 0x16, 0x25,
                        0xA9, 0x09, 0x8D, 0x87, 0x25,
                        0xA9, 0x3F, 0x8D, 0x03, 0x18, 0x8D, 0x04, 0x18, 0x8D, 0x09, 0x18,
                        0xAD, 0x21, 0x03, 0x10, 0xFB, // $8015: poll RX ready
                        0xAD, 0x20, 0x03, 0xC9, 0x93, // read byte, compare with channel 4 note-on
                        0xD0, 0xF4,                   // BNE $8015
                        0xAD, 0x21, 0x03, 0x10, 0xFB, 0xAD, 0x20, 0x03, // wait for pitch
                        0xAD, 0x21, 0x03, 0x10, 0xFB, 0xAD, 0x20, 0x03  // wait for velocity
                    };
                    std::memcpy(prog.data(), bootCode, sizeof(bootCode));
                    // The keyboard transmits on channel 1. Return the played C and a local G.
                    size_t pc = sizeof(bootCode);
                    for (int byte : {0x90, 60, 90, 67, 90, 0x80, 60, 0, 67, 0}) {
                        prog[pc++] = 0xA9; prog[pc++] = uint8_t(byte);
                        prog[pc++] = 0x8D; prog[pc++] = 0x28; prog[pc++] = 0x03;
                    }
                    prog[pc++] = 0x4C; prog[pc++] = 0x15; prog[pc++] = 0x80;
                    prog[0x0080] = 0x40; // RTI at $8080
                    prog[0x7FFC] = 0x00; prog[0x7FFD] = 0x80; // Reset vector -> $8000
                    prog[0x7FFE] = 0x80; prog[0x7FFF] = 0x80; // IRQ vector   -> $8080
                    std::vector<uint8_t> wave(0x4000, 0x80);
                    synthRomDir.getChildFile("pss680_prog.bin").replaceWithData(prog.data(), prog.size());
                    synthRomDir.getChildFile("pss680_wave.bin").replaceWithData(wave.data(), wave.size());

                    auto pHwPtr = std::make_unique<OpenAmPss680Processor>();
                    auto& pHw = *pHwPtr;
                    pHw.setStorageRootForTest(tempRoot);
                    pHw.setPlayConfigDetails(0, 2, 48000.0, 512);
                    pHw.prepareToPlay(48000.0, 512);
                    const bool loaded = pHw.loadRomsFromFolderOrZip(synthRomDir);
                    check(loaded && pHw.getUiSnapshot().romsLoaded, "Synthetic 65C02 test ROM loads hardware mode");

                    // Pump 1 block to flush any initial FIFO state
                    pumpBlocks(pHw, 1);
                    // The first reply can arrive one block after a late note.
                    juce::AudioBuffer<float> audio(2, 8192);
                    juce::MidiBuffer notes, reply;
                    notes.addEvent(juce::MidiMessage::noteOn(4, 60, uint8_t(100)), 8191);
                    pHw.processBlock(audio, notes);
                    pHw.processBlock(audio, reply);
                    notes.addEvents(reply, 0, -1, 8192);
                    check(notes.getNumEvents() == 2 && (*notes.begin()).getMessage().getNoteNumber() == 67,
                          "MIDI OUT contains only the local G and its release");
                    pHw.uiSetParamValue(pss680::ParamId::Feedback, 6.0f);
                    pHw.copyPatchToClipboard();
                    pumpBlocks(pHw, 1);

                    // Case 1: Paste with zero locked FM params -> must queue 0 SysEx bytes (must NOT clobber custom bank)
                    pHw.pastePatchFromClipboard();
                    const size_t txUnlocked = pHw.pendingSysexTxCountForTest();
                    pumpBlocks(pHw, 1);

                    // Case 2: Lock feedback=1 (differs from clipboard feedback=6) -> paste MUST queue 72-byte SysEx frame
                    pHw.uiSetParamValue(pss680::ParamId::Feedback, 1.0f);
                    pumpBlocks(pHw, 1);
                    pHw.midiCc().setLocked("feedback", true);
                    pHw.pastePatchFromClipboard();
                    const size_t txLocked = pHw.pendingSysexTxCountForTest();
                    pumpBlocks(pHw, 1);
                    check(txUnlocked == 0 && txLocked == 72,
                          "HW ROM mode applyPatchStateBlock(preserveLocked=true) queues SysEx ONLY when locked FM param changed");

                    // Case 3: Hardware-mode oversized 8192-sample mono block + enabled aux bus against 1-ch buffer
                    auto hwLay = pHw.getBusesLayout();
                    hwLay.outputBuses.getReference(1) = juce::AudioChannelSet::stereo();
                    if (pHw.checkBusesLayoutSupported(hwLay))
                        pHw.setBusesLayout(hwLay);
                    juce::AudioBuffer<float> hwMono(1, 8192);
                    juce::MidiBuffer hwMidi;
                    hwMidi.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
                    hwMidi.addEvent(juce::MidiMessage::noteOn(1, 64, uint8_t(100)), 5000);
                    pHw.processBlock(hwMono, hwMidi);
                    bool hwFinite = true;
                    for (int i = 0; i < 8192; ++i)
                        if (!std::isfinite(hwMono.getSample(0, i))) hwFinite = false;
                    check(hwFinite, "HW ROM mode renders oversized 8192-sample 1-ch mono buffer with enabled aux bus safely");
                }
            }

            // 11g. SoftClip passes a -6 dBFS sine unchanged and holds a +6 dBFS sine under the ceiling
            {
                suite::SafetyLimiter lim;
                lim.prepare(48000.0);
                lim.setMode(suite::SafetyLimiter::Mode::SoftClip);
                std::vector<float> quiet(4800), loud(4800);
                for (size_t i = 0; i < quiet.size(); ++i) {
                    quiet[i] = 0.5f * float(std::sin(2.0 * juce::MathConstants<double>::pi * 1000.0 * double(i) / 48000.0));
                    loud[i] = 4.0f * quiet[i];
                }
                const std::vector<float> quietIn = quiet;
                lim.process(quiet.data(), quiet.data(), int(quiet.size()));
                lim.process(loud.data(), loud.data(), int(loud.size()));
                float maxChange = 0.0f, loudPeak = 0.0f;
                for (size_t i = 0; i < quiet.size(); ++i) {
                    maxChange = std::max(maxChange, std::abs(quiet[i] - quietIn[i]));
                    loudPeak = std::max(loudPeak, std::abs(loud[i]));
                }
                std::printf("    SoftClip: -6 dBFS max change=%.6f, +6 dBFS peak=%.4f\n", maxChange, loudPeak);
                check(maxChange == 0.0f && loudPeak <= std::pow(10.0f, lim.ceilingDb() * 0.05f),
                      "SoftClip passes -6 dBFS unchanged and holds +6 dBFS under the ceiling");
            }

            // 11h. Validators must not write the last-session file
            {
                const char* validators[] = { "auval", "auvaltool", "pluginval", "vst3plugintesthost" };
                check(std::all_of(std::begin(validators), std::end(validators), [](const char* exe) {
                          return suite::LastSessionState::isPluginHelperProcessName(exe);
                      }),
                      "LastSessionState stays off inside auval, auvaltool, pluginval and vst3plugintesthost");
            }

            // 11i. UI Bug-Bash Regressions (PSS680-c12..c16, ATC1-c11, compact 720x360 overlays, MenuGuard)
            {
                // PSS680-c12: Accompaniment labels include SINGLE FINGER & FINGERED
                const auto fitItems = ed->panel().collectLabelFitItems();
                const bool hasSingleFinger = std::any_of(fitItems.begin(), fitItems.end(), [](const auto& it) {
                    return it.text == "SINGLE FINGER";
                });
                const bool hasFingered = std::any_of(fitItems.begin(), fitItems.end(), [](const auto& it) {
                    return it.text == "FINGERED";
                });
                check(hasSingleFinger && hasFingered,
                      "PSS680-c12: Auto Accompaniment labels render SINGLE FINGER and FINGERED");

                // PSS680-c13: Standalone no-ROM [c] MIDI MODE, [d] RECEIVE CH. FILTER, [E] TRANSMIT CH. / BULK DUMP
                {
                    OpenAmPss680Processor pMidi;
                    pMidi.setStorageRootForTest(tempRoot);
                    pMidi.setPlayConfigDetails(0, 2, 48000.0, 512);
                    pMidi.prepareToPlay(48000.0, 512);
                    pumpBlocks(pMidi, 1);
                    const uint8_t tempoInit = pMidi.getUiSnapshot().panel.currentTempo;

                    pMidi.uiPressFuncButton(4); // [c] MIDI MODE
                    pumpBlocks(pMidi, 1);
                    const auto c0 = pMidi.getUiSnapshot().panel.rightDisplay;
                    pMidi.uiPressValueStep(+1);
                    pumpBlocks(pMidi, 1);
                    const auto c1 = pMidi.getUiSnapshot().panel.rightDisplay;

                    pMidi.uiPressFuncButton(5); // [d] RECEIVE CH. FILTER -> Ch 1 ON ("d-1")
                    pumpBlocks(pMidi, 1);
                    const auto dCh1On = pMidi.getUiSnapshot().panel.rightDisplay;
                    pMidi.uiPressValueStep(-1); // Mute Ch 1 -> "d 1"
                    pumpBlocks(pMidi, 1);
                    const auto dCh1Off = pMidi.getUiSnapshot().panel.rightDisplay;
                    pMidi.uiPressFuncButton(5); // Second [d] press -> steps once to Ch 2 ON ("d-2")
                    pumpBlocks(pMidi, 1);
                    const auto dCh2On = pMidi.getUiSnapshot().panel.rightDisplay;

                    pMidi.uiPressFuncButton(6); // [E] TRANSMIT CH. -> "E 1"
                    pumpBlocks(pMidi, 1);
                    const auto eCh1 = pMidi.getUiSnapshot().panel.rightDisplay;
                    pMidi.uiPressValueStep(+1); // -> "E 2"
                    pumpBlocks(pMidi, 1);
                    const auto eCh2 = pMidi.getUiSnapshot().panel.rightDisplay;
                    pMidi.uiPressFuncButton(6); // Second [E] press -> Bulk Dump standby ("Ebd")
                    pumpBlocks(pMidi, 1);
                    const auto eStby = pMidi.getUiSnapshot().panel.rightDisplay;
                    pMidi.uiPressValueStep(+1); // Confirm Bulk Dump -> emits 12-frame SysEx on MIDI OUT & exits standby ("E 2")
                    juce::AudioBuffer<float> dumpAudio(2, 512);
                    juce::MidiBuffer dumpOut;
                    pMidi.processBlock(dumpAudio, dumpOut);
                    const int dumpFrames = dumpOut.getNumEvents();
                    const auto eAfterDump = pMidi.getUiSnapshot().panel.rightDisplay;
                    const uint8_t tempoAfter = pMidi.getUiSnapshot().panel.currentTempo;

                    check(c0 == "c00" && c1 == "c99"
                              && dCh1On == "d-1" && dCh1Off == "d 1" && dCh2On == "d-2"
                              && eCh1 == "E 1" && eCh2 == "E 2" && eStby == "Ebd"
                              && eAfterDump == "E 2" && dumpFrames == 12
                              && tempoAfter == tempoInit,
                          "PSS680-c13: Standalone [c]/[d]/[E] display & edit c00/c99, d-1/d 1/d-2, E 1/E 2/Ebd (12-frame MIDI OUT dump) without mutating Tempo");
                }

                // PSS680-c14: Unwired SONG MEMORY / CUSTOM DRUMMER buttons display visible status hint
                {
                    auto clickZone = [&](const std::string& zid) {
                        const auto zr = ed->panel().hitZoneRect(zid);
                        const auto pt = ed->panel().fromLogical(zr.getCentre());
                        ed->panel().mouseDown(makeMouseEvent(ed->panel(), pt));
                        ed->panel().mouseUp(makeMouseEvent(ed->panel(), pt));
                        return ed->panel().activeStatusHint();
                    };
                    const auto hSmChord = clickZone("sm_chord_0");
                    const auto hSmRec = clickZone("sm_rec");
                    const auto hCdProg = clickZone("cd_prog");
                    const auto hCdPlay = clickZone("cd_play");
                    check(hSmChord.containsIgnoreCase("Song Memory")
                              && hSmRec.containsIgnoreCase("Song Memory")
                              && hCdProg.containsIgnoreCase("Custom Drummer")
                              && hCdPlay.containsIgnoreCase("Custom Drummer"),
                          "PSS680-c14: Clicking SONG MEMORY and CUSTOM DRUMMER buttons shows informative status hints");
                }

                // PSS680-c15: Comprehensive hover tooltips across faceplate & FM Editor Deck controls
                {
                    ed->setSize(OpenAmPss680Editor::kWidth, OpenAmPss680Editor::kExpandedH);
                    ed->panel().setExpanded(true);
                    const juce::Point<float> probePts[] = {
                        ed->panel().volumeSliderRect().getCentre(),
                        ed->panel().pitchWheelRect().getCentre(),
                        ed->panel().modWheelRect().getCentre(),
                        ed->panel().drumPadRect(0).getCentre(),
                        ed->panel().drumSetRect(1).getCentre(),
                        ed->panel().effectButtonRect(0).getCentre(),
                        ed->panel().synthButtonRect(0).getCentre(),
                        ed->panel().funcButtonRect(5).getCentre(),
                        ed->panel().accompModeRect(1).getCentre(),
                        ed->panel().hitZoneRect("sm_rec").getCentre(),
                        ed->panel().hitZoneRect("cd_prog").getCentre(),
                        ed->panel().hitZoneRect("top_bank").getCentre(),
                        ed->panel().keyboardRect().getCentre(),
                        ed->panel().editorDeck().controlSlots()[0].bounds.getCentre(),
                    };
                    bool allTipsNonEmpty = true;
                    for (const auto& lp : probePts) {
                        ed->panel().mouseMove(makeMouseEvent(ed->panel(), ed->panel().fromLogical(lp)));
                        if (ed->panel().getTooltip().trim().isEmpty())
                            allTipsNonEmpty = false;
                    }
                    check(allTipsNonEmpty,
                          "PSS680-c15: Faceplate buttons, wheels, pads, keys, and FM Editor Deck controls populate hover tooltips");
                }

                // PSS680-c16: Host automation & MIDI CC updates immediately refresh hovered FM Editor Deck readout
                {
                    const auto& deckSlots = ed->panel().editorDeck().controlSlots();
                    const auto mulIt = std::find_if(deckSlots.begin(), deckSlots.end(), [](const auto& sl) {
                        return sl.paramId == pss680::ParamId::Op1Mul;
                    });
                    check(mulIt != deckSlots.end(), "Found Op1Mul knob slot on FM Editor Deck");
                    if (mulIt != deckSlots.end()) {
                        const auto slotPt = ed->panel().fromLogical(mulIt->bounds.getCentre());
                        proc.uiSetParamValue(mulIt->paramId, 1.0f);
                        ed->panel().refreshSnapshot();
                        ed->panel().mouseMove(makeMouseEvent(ed->panel(), slotPt));
                        const auto beforeAuto = ed->panel().activeHoverStatus();

                        auto* mulParam = proc.apvts().getParameter(pss680::paramSpec(mulIt->paramId).apvtsId);
                        mulParam->setValueNotifyingHost(mulParam->convertTo0to1(4.0f));
                        ed->panel().refreshSnapshot();
                        const auto afterAuto = ed->panel().activeHoverStatus();

                        proc.midiCc().assignCc("op1_mul", 74);
                        proc.midiCc().applyCc(74, 127); // -> x15
                        ed->panel().refreshSnapshot();
                        const auto afterCc = ed->panel().activeHoverStatus();
                        proc.midiCc().assignCc("op1_mul", -1);
                        proc.uiSetParamValue(mulIt->paramId, 1.0f);
                        ed->panel().mouseExit(makeMouseEvent(ed->panel(), { -5.0f, -5.0f }));

                        check(beforeAuto.contains("x1") && afterAuto.contains("x4")
                                  && afterCc.contains("x15") && afterCc.contains("CC 74"),
                              "PSS680-c16: Host automation and MIDI CC immediately refresh hovered FM Editor Deck readout");
                    }
                }

                // ATC1-c11: Formatted text parameter parsing ("100%", "x0.5", "SIN^2", "-2 ST")
                {
                    const bool okVol = proc.midiCc().setParamFromText("master_volume", "100%");
                    const bool okMul = proc.midiCc().setParamFromText("op1_mul", "x0.5");
                    const bool okSin = proc.midiCc().setParamFromText("op1_sin", "SIN^2");
                    const bool okPb  = proc.midiCc().setParamFromText("pitch_bend_range", "-2 ST");
                    check(okVol && std::abs(proc.uiGetParamValue(pss680::ParamId::MasterVolume) - 1.0f) < 0.02f
                              && okMul && int(std::lround(proc.uiGetParamValue(pss680::ParamId::Op1Mul))) == 0
                              && okSin && int(std::lround(proc.uiGetParamValue(pss680::ParamId::Op1Sin))) == 1
                              && okPb  && int(std::lround(proc.uiGetParamValue(pss680::ParamId::PitchBendRange))) == -2,
                          "ATC1-c11: MidiCcMapping::setParamFromText parses formatted %, x0.5, waveform, and ST units");
                    proc.uiSetParamValue(pss680::ParamId::MasterVolume, 0.90f);
                    proc.uiSetParamValue(pss680::ParamId::Op1Mul, 1.0f);
                    proc.uiSetParamValue(pss680::ParamId::Op1Sin, 0.0f);
                    proc.uiSetParamValue(pss680::ParamId::PitchBendRange, 1.0f);
                }

                // Compact minimum-size overlay scaling, Esc dismissal, and MenuGuard right-click/Alt-click protection
                {
                    const int minH = juce::roundToInt(720.0 * double(OpenAmPss680Editor::kCollapsedH)
                                                      / double(OpenAmPss680Editor::kWidth));
                    ed->panel().setExpanded(false);
                    ed->setSize(720, minH);
                    ed->setBrowserOverlayVisible(true);
                    auto* br = ed->patchBrowserOverlay();
                    const auto brFit = br ? ed->getLocalArea(br, br->getLocalBounds()) : juce::Rectangle<int>{};
                    const bool browserFitsMin = br != nullptr && brFit.getRight() <= 720
                                                && brFit.getBottom() <= minH - OpenAmPss680Editor::kFooterH;

                    auto countProtectedButtons = [](juce::Component& root) {
                        int tested = 0;
                        int unwantedFires = 0;
                        std::function<void(juce::Component&)> walk = [&](juce::Component& c) {
                            if (auto* btn = dynamic_cast<juce::Button*>(&c)) {
                                auto savedClick = btn->onClick;
                                const bool savedToggle = btn->getToggleState();
                                int fired = 0;
                                btn->onClick = [&fired]() { ++fired; };
                                auto* comp = static_cast<juce::Component*>(btn);
                                const auto pt = btn->getLocalBounds().getCentre().toFloat();
                                comp->mouseDown(makeMouseEvent(*comp, pt, juce::ModifierKeys::rightButtonModifier));
                                comp->mouseUp(makeMouseEvent(*comp, pt, juce::ModifierKeys::rightButtonModifier));
                                comp->mouseDown(makeMouseEvent(*comp, pt, juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier));
                                comp->mouseUp(makeMouseEvent(*comp, pt, juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier));
                                if (fired != 0 || btn->getToggleState() != savedToggle)
                                    ++unwantedFires;
                                btn->setToggleState(savedToggle, juce::dontSendNotification);
                                btn->onClick = std::move(savedClick);
                                ++tested;
                            }
                            for (int i = 0; i < c.getNumChildComponents(); ++i)
                                walk(*c.getChildComponent(i));
                        };
                        walk(root);
                        return std::pair<int, int>{ tested, unwantedFires };
                    };

                    const auto [brBtns, brFires] = br ? countProtectedButtons(*br) : std::pair<int, int>{ 0, 1 };
                    const bool escClosesBrowser = ed->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))
                                                  && ed->patchBrowserOverlay() == nullptr;

                    ed->setSettingsOverlayVisible(true);
                    auto* sd = ed->settingsDialogOverlay();
                    const auto sdFit = sd ? ed->getLocalArea(sd, sd->getLocalBounds()) : juce::Rectangle<int>{};
                    const bool settingsFitsMin = sd != nullptr && sdFit.getRight() <= 720
                                                 && sdFit.getBottom() <= minH - OpenAmPss680Editor::kFooterH;
                    int sdBtns = 0;
                    int sdFires = 0;
                    if (sd != nullptr) {
                        for (int t = 0; t < sd->numSettingsTabs(); ++t) {
                            sd->setActiveSettingsTab(t);
                            const auto [cnt, fires] = countProtectedButtons(*sd);
                            sdBtns += cnt;
                            sdFires += fires;
                        }
                        sd->setActiveSettingsTab(0);
                    }
                    const bool escClosesSettings = ed->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))
                                                   && ed->settingsDialogOverlay() == nullptr;

                    ed->setSize(OpenAmPss680Editor::kWidth, OpenAmPss680Editor::kCollapsedH);
                    check(browserFitsMin && settingsFitsMin && escClosesBrowser && escClosesSettings,
                          "PatchBrowser and ExtendedSettings overlays scale cleanly above footer at minimum size and dismiss on Escape");
                    check(brBtns >= 35 && brFires == 0 && sdBtns >= 20 && sdFires == 0,
                          "Right-click and Alt-click are suppressed across all PatchBrowser and ExtendedSettings buttons");

                    // Wave 2: All 53 parameters round-trip getText <-> getValueForText & bare "0", CC overrides clear on reset/double-click
                    // even when APVTS is already at default, secondary right-button mouseUp keeps held key active, and closing PatchBrowser releases audition key 24.
                    bool allParamRtOk = true;
                    for (auto* baseParam : proc.getParameters()) {
                        auto* rp = dynamic_cast<juce::RangedAudioParameter*>(baseParam);
                        if (rp == nullptr) continue;
                        for (const float step : { 0.0f, 0.5f, 1.0f }) {
                            const auto txt = rp->getText(step, 64).trim();
                            const float parsed = rp->getValueForText(txt);
                            if (!std::isfinite(parsed) || rp->getText(std::clamp(parsed, 0.0f, 1.0f), 64).trim() != txt) {
                                std::printf("    PARAM RT FAIL %s: step=%.2f txt='%s' parsed=%.4f\n",
                                            rp->paramID.toRawUTF8(), step, txt.toRawUTF8(), parsed);
                                allParamRtOk = false;
                            }
                        }
                        if (!std::isfinite(rp->getValueForText("0")))
                            allParamRtOk = false;
                    }
                    check(allParamRtOk, "All 53 PSS-680 parameters round-trip getText <-> getValueForText and bare '0'");

                    proc.midiCc().resetParamToDefault("master_volume");
                    proc.midiCc().assignCc("master_volume", 7);
                    proc.midiCc().applyCc(7, 0);
                    const bool ccOverrode = proc.uiGetParamValue(pss680::ParamId::MasterVolume) < 0.05f;
                    const auto volPt = ed->panel().fromLogical(ed->panel().volumeSliderRect().getCentre());
                    ed->panel().mouseDoubleClick(makeMouseEvent(ed->panel(), volPt, juce::ModifierKeys::leftButtonModifier, 2));
                    const bool ccClearedByDblClick = std::abs(proc.uiGetParamValue(pss680::ParamId::MasterVolume) - 0.90f) < 0.02f;
                    proc.midiCc().assignCc("master_volume", -1);
                    check(ccOverrode && ccClearedByDblClick,
                          "Double-clicking volume slider clears active MIDI CC override even when APVTS is already at default");

                    const auto keyPt = ed->panel().fromLogical(ed->panel().keyboardRect().getCentre());
                    ed->panel().mouseDown(makeMouseEvent(ed->panel(), keyPt, juce::ModifierKeys::leftButtonModifier));
                    pumpBlocks(proc, 1);
                    bool keyHeld = false;
                    for (bool kd : proc.getUiSnapshot().keysDown) if (kd) keyHeld = true;
                    ed->panel().mouseUp(makeMouseEvent(ed->panel(), keyPt, juce::ModifierKeys::rightButtonModifier));
                    pumpBlocks(proc, 1);
                    bool stillHeldAfterRightUp = false;
                    for (bool kd : proc.getUiSnapshot().keysDown) if (kd) stillHeldAfterRightUp = true;
                    ed->panel().mouseDrag(makeMouseEvent(ed->panel(), { -20.0f, -20.0f }, juce::ModifierKeys::leftButtonModifier));
                    pumpBlocks(proc, 1);
                    bool heldAfterOffBed = false;
                    for (bool kd : proc.getUiSnapshot().keysDown) if (kd) heldAfterOffBed = true;
                    ed->panel().mouseUp(makeMouseEvent(ed->panel(), { -20.0f, -20.0f }, juce::ModifierKeys::leftButtonModifier));
                    check(keyHeld && stillHeldAfterRightUp && !heldAfterOffBed,
                          "Keybed ignores secondary right-button mouseUp and releases active key on off-keybed drag");

                    // Audition Note 60 (key 24) cleanup when closing PatchBrowser early before 450 ms timer expires
                    ed->setBrowserOverlayVisible(true);
                    if (auto* pb = ed->patchBrowserOverlay()) {
                        juce::Button* audBtn = nullptr;
                        std::function<void(juce::Component&)> findAud = [&](juce::Component& r) {
                            if (auto* b = dynamic_cast<juce::Button*>(&r); b != nullptr && b->getButtonText() == "Audition")
                                audBtn = b;
                            for (auto* s : r.getChildren()) findAud(*s);
                        };
                        findAud(*pb);
                        if (audBtn != nullptr)
                            audBtn->setToggleState(true, juce::dontSendNotification);
                        pb->keyPressed(juce::KeyPress(juce::KeyPress::downKey));
                        pumpBlocks(proc, 1);
                        const bool audStarted = proc.getUiSnapshot().keysDown[24];
                        ed->setBrowserOverlayVisible(false);
                        pumpBlocks(proc, 1);
                        const bool audReleased = !proc.getUiSnapshot().keysDown[24];
                        check(audStarted && audReleased,
                              "Closing PatchBrowser immediately releases active auto-audition Note 60 (key 24)");
                    }
                }
            }

            // 11j. Interactive MIDI Learn: arm, ignore CC 120/121/123, capture CC 64 and CC 65,
            //      immediate apply, flushHostNotification, unlearn, Esc banner cancel, and Voice/Style context menus.
            {
                proc.uiSetParamValue(pss680::ParamId::Op1Mul, 3.0f);
                pumpBlocks(proc, 1);
                auto* mulParam = proc.apvts().getParameter("op1_mul");
                const int baseChildren = ed->getNumChildComponents();
                proc.midiCc().startLearn("op1_mul", ed.get());
                const bool armedOk = proc.midiCc().isLearning("op1_mul")
                                     && mulParam != nullptr
                                     && proc.midiCc().learningDisplayName() == mulParam->getName(64)
                                     && ed->getNumChildComponents() == baseChildren + 1;

                juce::MidiBuffer modeMsgs;
                modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 120, 0), 0);
                modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 121, 0), 1);
                modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 123, 0), 2);
                pumpBlocks(proc, 1, &modeMsgs);
                const bool ignoredModeMsgs = proc.midiCc().isLearning("op1_mul")
                                             && proc.midiCc().assignment("op1_mul") == -1;

                juce::MidiBuffer learnCc64;
                learnCc64.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
                pumpBlocks(proc, 1, &learnCc64);
                const bool learnedCc64 = !proc.midiCc().isLearning()
                                         && proc.midiCc().assignment("op1_mul") == 64
                                         && proc.midiCc().hasMapping(64)
                                         && int(std::lround(proc.uiGetParamValue(pss680::ParamId::Op1Mul))) == 15
                                         && proc.midiCc().flushHostNotification()
                                         && !proc.midiCc().flushHostNotification();

                proc.midiCc().startLearn("op1_mul", ed.get());
                juce::MidiBuffer learnCc65;
                learnCc65.addEvent(juce::MidiMessage::controllerEvent(1, 65, 0), 0);
                pumpBlocks(proc, 1, &learnCc65);
                const bool learnedCc65 = !proc.midiCc().isLearning()
                                         && proc.midiCc().assignment("op1_mul") == 65
                                         && proc.midiCc().hasMapping(65)
                                         && int(std::lround(proc.uiGetParamValue(pss680::ParamId::Op1Mul))) == 0
                                         && proc.midiCc().flushHostNotification()
                                         && !proc.midiCc().hasMapping(64);

                proc.midiCc().assignCc("op1_mul", -1);
                pumpBlocks(proc, 1);
                const bool unlearnedOk = proc.midiCc().assignment("op1_mul") == -1
                                         && !proc.midiCc().hasMapping(65)
                                         && int(std::lround(proc.uiGetParamValue(pss680::ParamId::Op1Mul))) == 3;

                proc.midiCc().startLearn("op1_mul", ed.get());
                const bool escHandled = ed->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
                const bool cancelledOk = escHandled
                                         && !proc.midiCc().isLearning()
                                         && ed->getNumChildComponents() == baseChildren;

                const auto voicePt = ed->panel().fromLogical(ed->panel().hitZoneRect("sel_voice").getCentre());
                ed->panel().mouseDown(makeMouseEvent(ed->panel(), voicePt, juce::ModifierKeys::rightButtonModifier));
                const bool voiceMenuOk = ed->panel().openMenuCount() == 1;
                juce::PopupMenu::dismissAllActiveMenus();
                juce::MessageManager::getInstance()->runDispatchLoopUntil(450);

                const auto stylePt = ed->panel().fromLogical(ed->panel().hitZoneRect("sel_style").getCentre());
                ed->panel().mouseDown(makeMouseEvent(ed->panel(), stylePt, juce::ModifierKeys::rightButtonModifier));
                const bool styleMenuOk = ed->panel().openMenuCount() == 1;
                juce::PopupMenu::dismissAllActiveMenus();
                juce::MessageManager::getInstance()->runDispatchLoopUntil(450);

                proc.uiSetParamValue(pss680::ParamId::Op1Mul, 1.0f);
                check(armedOk && ignoredModeMsgs && learnedCc64 && learnedCc65
                          && unlearnedOk && cancelledOk && voiceMenuOk && styleMenuOk,
                      "MIDI Learn ignores CC 120/121/123, captures CC 64/65 with immediate apply, flushHostNotification, unlearn, Esc banner cancel, and Voice/Style menus");
            }
        }

        // 12. PopupMenu open + editor teardown safety (dismissAllActiveMenus() == false afterward)
        {
            const int modalsBefore = juce::ModalComponentManager::getInstance()->getNumModalComponents();
            const auto volPt = ed->panel().fromLogical(ed->panel().volumeSliderRect().getCentre());
            ed->panel().mouseDown(makeMouseEvent(ed->panel(), volPt, juce::ModifierKeys::rightButtonModifier));
            const int modalsWhileOpen = juce::ModalComponentManager::getInstance()->getNumModalComponents();
            check(modalsWhileOpen > modalsBefore && ed->panel().openMenuCount() == 1,
                  "Right-click param menu invoked cleanly");
            ed.reset();
            // Pump past JUCE's ~150 ms PopupMenu::Window fade-out timer before asserting activeMenuWindows is empty.
            juce::MessageManager::getInstance()->runDispatchLoopUntil(450);
            for (int waitMs = 450; waitMs < 2000; waitMs += 50) {
                if (juce::ModalComponentManager::getInstance()->getNumModalComponents() <= modalsBefore)
                    break;
                juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
            }
            const int modalsAfterReset = juce::ModalComponentManager::getInstance()->getNumModalComponents();
            check(modalsAfterReset == modalsBefore && !juce::PopupMenu::dismissAllActiveMenus(),
                  "Editor destructor cleanly dismisses all active PopupMenus");
        }
    }

    tempRoot.deleteRecursively();
    std::printf("=== OpenAM-PSS680 Headless UI Verify: %s (%d failures) ===\n",
                gFails == 0 ? "PASS" : "FAIL", gFails);
    return gFails == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
#if JUCE_LINUX
    juce::JUCEApplicationBase::createInstance = []() -> juce::JUCEApplicationBase* { return nullptr; };
#endif
    juce::ScopedJuceInitialiser_GUI gui;

    bool runTests = false;
    bool demoMode = false;
    bool noRom = false;
    bool expanded = false;
    bool synthEdit = false;
    int overlayKind = 0; // 1=browser, 2=settings
    float scale = 1.0f;
    juce::String outPath = "docs/screenshots/preview.png";

    for (int i = 1; i < argc; ++i) {
        const juce::String arg(argv[i]);
        if (arg == "--test-ui" || arg == "--verify-ui") { runTests = true; continue; }
        if (arg == "--demo") { demoMode = true; continue; }
        if (arg == "--norom") { noRom = true; continue; }
        if (arg == "--expanded" || arg == "--deep") { expanded = true; continue; }
        if (arg == "--synth-edit") { synthEdit = true; expanded = true; continue; }
        if (arg == "--overlay" && i + 1 < argc) { overlayKind = std::atoi(argv[++i]); continue; }
        if (arg == "--scale" && i + 1 < argc) { scale = std::clamp(std::stof(argv[++i]), 0.5f, 2.0f); continue; }
        if (arg == "--out" && i + 1 < argc) { outPath = argv[++i]; continue; }
        if (!arg.startsWith("--")) { outPath = arg; continue; }
    }
    if (noRom) {
#if JUCE_WINDOWS
        _putenv_s("OPENAM_PSS680_NOROM", "1");
#else
        setenv("OPENAM_PSS680_NOROM", "1", 1);
#endif
    }

    if (runTests)
        return runFullUiTests();

    auto procPtr = std::make_unique<OpenAmPss680Processor>();
    auto& proc = *procPtr;
    proc.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc.prepareToPlay(48000.0, 512);

    std::unique_ptr<OpenAmPss680Editor> ed(static_cast<OpenAmPss680Editor*>(proc.createEditor()));
    ed->panel().setExpanded(expanded);
    const int logicalH = expanded ? OpenAmPss680Editor::kExpandedH : OpenAmPss680Editor::kCollapsedH;
    const int renderW = juce::roundToInt(float(OpenAmPss680Editor::kWidth) * scale);
    const int renderH = juce::roundToInt(float(logicalH) * scale);
    ed->setSize(renderW, renderH);
    if (overlayKind == 1) ed->setBrowserOverlayVisible(true);
    if (overlayKind == 2) ed->setSettingsOverlayVisible(true);

    if (demoMode) {
        proc.uiSetParamValue(pss680::ParamId::FxVibrato, 1.0f);
        proc.uiSetParamValue(pss680::ParamId::FxSustain, 0.0f);
        proc.uiSetParamValue(pss680::ParamId::FxReverb, 1.0f);
        proc.uiSetParamValue(pss680::ParamId::FxPortamento, 0.0f);
        proc.uiSetParamValue(pss680::ParamId::FxChorus, 1.0f);
        proc.uiSetParamValue(pss680::ParamId::FxDuet, 0.0f);
        ed->panel().setInjectedSnapshot(makeDemoSnapshot(synthEdit), true);
    }
    if (!demoMode) {
        juce::MidiBuffer onChord;
        for (int n : { 48, 55, 60, 64, 67, 71 })
            onChord.addEvent(juce::MidiMessage::noteOn(1, n, uint8_t(112)), 0);
        pumpBlocks(proc, 12, &onChord);
        ed->panel().refreshSnapshot();
    }

    juce::Image img(juce::Image::ARGB, renderW, renderH, true);
    {
        juce::Graphics g(img);
        ed->paintEntireComponent(g, false);
    }
    const juce::File outFile = juce::File::isAbsolutePath(outPath)
                                   ? juce::File(outPath)
                                   : juce::File::getCurrentWorkingDirectory().getChildFile(outPath);
    outFile.getParentDirectory().createDirectory();
    outFile.deleteFile();
    juce::PNGImageFormat png;
    bool ok = false;
    if (auto os = outFile.createOutputStream())
        ok = png.writeImageToStream(img, *os);
    std::printf("Wrote screenshot (%dx%d): %s [%s]\n",
                img.getWidth(), img.getHeight(), outFile.getFullPathName().toRawUTF8(), ok ? "OK" : "FAIL");
    return ok ? 0 : 1;
}
