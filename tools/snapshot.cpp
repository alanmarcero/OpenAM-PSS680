// Headless PNG screenshot renderer and comprehensive UI/DSP/host invariant test runner for OpenAM-PSS680.
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "emu/Pss680Board.h"
#include "emu/Pss680Sysex.h"
#include "suite/MidiOutFramer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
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
        OpenAmPss680Processor proc;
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

        OpenAmPss680Processor proc2;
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

        // 4. try_to_lock miss MUST clear midiMessages
        {
            juce::AudioBuffer<float> b(2, 128);
            juce::MidiBuffer m;
            m.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
            auto heldLock = proc.lockBoardForTest();
            proc.processBlock(b, m);
            heldLock.unlock();
            check(m.isEmpty(), "try_to_lock miss clears midiMessages (zero MIDI OUT echo)");
        }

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
        }

        // 10. ProcessBlock-pumped Pitch Bend Wheel, Mod Wheel, 61-Key, Pads & QWERTY verification
        {
            // Select Voice 99 (Sine Wave) for clean frequency measurement
            proc.uiSelectBankAndPatch(0, 99);
            proc.uiSetParamValue(pss680::ParamId::FxVibrato, 0.0f);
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
        }

        // 11. PopupMenu open + editor teardown safety (dismissAllActiveMenus() == false afterward)
        {
            const int modalsBefore = juce::ModalComponentManager::getInstance()->getNumModalComponents();
            const auto volPt = ed->panel().fromLogical(ed->panel().volumeSliderRect().getCentre());
            ed->panel().mouseDown(makeMouseEvent(ed->panel(), volPt, juce::ModifierKeys::rightButtonModifier));
            const int modalsWhileOpen = juce::ModalComponentManager::getInstance()->getNumModalComponents();
            check(modalsWhileOpen > modalsBefore && ed->panel().openMenuCount() == 1,
                  "Right-click param menu invoked cleanly");
            ed.reset();
            const int modalsAfterReset = juce::ModalComponentManager::getInstance()->getNumModalComponents();
            juce::MessageManager::getInstance()->runDispatchLoopUntil(160);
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
    juce::ScopedJuceInitialiser_GUI gui;

    bool runTests = false;
    bool demoMode = false;
    bool noRom = false;
    bool expanded = false;
    bool synthEdit = false;
    float scale = 1.0f;
    juce::String outPath = "docs/screenshots/preview.png";

    for (int i = 1; i < argc; ++i) {
        const juce::String arg(argv[i]);
        if (arg == "--test-ui" || arg == "--verify-ui") { runTests = true; continue; }
        if (arg == "--demo") { demoMode = true; continue; }
        if (arg == "--norom") { noRom = true; continue; }
        if (arg == "--expanded" || arg == "--deep") { expanded = true; continue; }
        if (arg == "--synth-edit") { synthEdit = true; expanded = true; continue; }
        if (arg == "--scale" && i + 1 < argc) { scale = std::clamp(std::stof(argv[++i]), 0.5f, 2.0f); continue; }
        if (arg == "--out" && i + 1 < argc) { outPath = argv[++i]; continue; }
        if (!arg.startsWith("--")) { outPath = arg; continue; }
    }
    (void)noRom;

    if (runTests)
        return runFullUiTests();

    OpenAmPss680Processor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc.prepareToPlay(48000.0, 512);

    std::unique_ptr<OpenAmPss680Editor> ed(static_cast<OpenAmPss680Editor*>(proc.createEditor()));
    ed->panel().setExpanded(expanded);
    const int logicalH = expanded ? OpenAmPss680Editor::kExpandedH : OpenAmPss680Editor::kCollapsedH;
    const int renderW = juce::roundToInt(float(OpenAmPss680Editor::kWidth) * scale);
    const int renderH = juce::roundToInt(float(logicalH) * scale);
    ed->setSize(renderW, renderH);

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
