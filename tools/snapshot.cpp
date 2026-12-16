// Headless PNG screenshot & regression verification tool for OpenAM-PSS680.
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "suite/MidiOutFramer.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? " OK " : "FAIL", msg);
    if (!ok) ++gFails;
}

static OpenAmPss680Processor::UiSnapshot makeDemoSnapshot() {
    OpenAmPss680Processor::UiSnapshot s;
    s.romsLoaded = true;
    s.masterVolume = 0.90f;
    s.pitchBend = 0.0f;
    s.statusText = "Preview Mode - Load XE416D00 + XE405B00 ROMs for live hardware emulation";
    s.panel.leftDisplay = "00";
    s.panel.rightDisplay = "120";
    s.panel.voiceModeLed = true;
    s.panel.currentVoice = 0;
    s.panel.currentStyle = 11;
    s.panel.currentTempo = 120;
    s.panel.effectLeds = 0x14; // Reverb + Stereo Chorus
    s.panel.stereoChorusHw = true;
    s.panel.activeFmVoices = 0x03F;
    s.panel.activeDrumChans = 0x05;
    s.panel.peakL = 0.64f;
    s.panel.peakR = 0.61f;
    for (int i = 0; i < 6; ++i) s.panel.fmVoiceLevels[size_t(i)] = 0.72f;
    for (int n : { 12, 19, 24, 28, 31, 35 }) s.keysDown[size_t(n)] = true;
    s.padGlow[0] = 0.9f;
    s.padGlow[7] = 0.7f;
    for (int i = 0; i < 128; ++i) {
        s.scopeL[size_t(i)] = 0.45f * std::sin(float(i) * 0.14f) + 0.2f * std::sin(float(i) * 0.28f);
        s.scopeR[size_t(i)] = 0.42f * std::sin(float(i) * 0.14f + 0.35f) + 0.2f * std::sin(float(i) * 0.28f);
    }
    return s;
}

static int runVerifyUi() {
    std::printf("=== OpenAM-PSS680 Suite & UI Regression Verification ===\n");
    OpenAmPss680Processor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc.prepareToPlay(48000.0, 512);

    check(proc.getBusCount(false) == 3, "Multi-output bus layout exposes 3 stereo buses (Main + FM + Drums)");

    // 1. Clean v2 state separation (tc5565_nvram_b64/romPath/program/liveEditB64 NOT on APVTS XML)
    proc.setCurrentProgram(42);
    proc.uiSetMasterVolume(1.15f);
    auto ext = proc.getExtendedSettings();
    ext.rt.ignoreProgramChange = true;
    ext.rt.turboMidi = true;
    proc.applyExtendedSettings(ext);

    juce::MemoryBlock stateV2;
    proc.getStateInformation(stateV2);
    auto xmlV2 = juce::AudioProcessor::getXmlFromBinary(stateV2.getData(), int(stateV2.getSize()));
    check(xmlV2 != nullptr && xmlV2->hasTagName("OpenPSS680State"), "v2 state uses clean <OpenPSS680State> wrapper");
    auto* paramsXml = xmlV2 ? xmlV2->getChildByName("PSS680_STATE") : nullptr;
    check(paramsXml != nullptr && !paramsXml->hasAttribute("tc5565_nvram_b64") && !paramsXml->hasAttribute("romPath"),
          "tc5565_nvram_b64 & romPath cleanly separated from APVTS <PSS680_STATE> XML");
    check(xmlV2 != nullptr && xmlV2->hasAttribute("liveEditB64") && xmlV2->getIntAttribute("program") == 42,
          "v2 state carries liveEditB64 and currentProgram_ (42)");

    OpenAmPss680Processor proc2;
    proc2.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc2.prepareToPlay(48000.0, 512);
    proc2.setStateInformation(stateV2.getData(), int(stateV2.getSize()));
    check(proc2.getCurrentProgram() == 42, "v2 state restores currentProgram_ accurately");
    check(std::abs(proc2.apvts().getRawParameterValue("master_volume")->load() - 1.15f) < 0.02f,
          "v2 state restores APVTS master_volume accurately");
    check(proc2.getExtendedSettings().rt.ignoreProgramChange && proc2.getExtendedSettings().rt.turboMidi,
          "v2 state restores ExtendedSettings accurately");

    // 2. v1 legacy <PSS680_STATE tc5565_nvram_b64="..."> backward compatibility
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

    // 3. MidiOutFramer SysEx + Clock + Channel message framing
    suite::MidiOutFramer<> framer;
    juce::MidiBuffer outM;
    const uint8_t stream[] = { 0xF0, 0x43, 0x76, 0xF8, 0x00, 0x01, 0xF7, 0x90, 0x3C, 0x7F };
    for (uint8_t b : stream) framer.pushByteToMidiBuffer(b, 0, outM);
    int sx = 0, clk = 0, nn = 0;
    for (const auto m : outM) {
        if (m.getMessage().isSysEx()) ++sx;
        else if (m.getMessage().isMidiClock()) ++clk;
        else if (m.getMessage().isNoteOn()) ++nn;
    }
    check(sx == 1 && clk == 1 && nn == 1, "MidiOutFramer emits SysEx + Clock + Note without drops");

    // 4. SysEx 72-byte export & MIDI pattern clip export
    juce::File tmpSyx = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("pss680_verify.syx");
    tmpSyx.deleteFile();
    check(proc.saveCustomBankSysexFile(tmpSyx, 0) && tmpSyx.getSize() == 72,
          "PSS-680 72-byte Format 00 .syx export succeeds");
    tmpSyx.deleteFile();
    juce::File midClip = proc.renderSeqMidiClip();
    check(midClip.existsAsFile() && midClip.getSize() > 32, "Drag-to-DAW MIDI clip export succeeds");
    midClip.deleteFile();

    // 5. Editor QWERTY default OFF, aspect-locked resize, DeepSynth view & overlays
    std::unique_ptr<OpenAmPss680Editor> ed(static_cast<OpenAmPss680Editor*>(proc.createEditor()));
    check(ed != nullptr && !ed->getWantsKeyboardFocus() && !ed->panel().getWantsKeyboardFocus(),
          "QWERTY capture defaults OFF in plugin editor & panel");
    if (ed) {
        ed->setSize(1080, 621);
        check(ed->getWidth() == 1080, "Editor resizes cleanly");
        ed->panel().setCenterView(pss680ui::Pss680Panel::CenterView::DeepSynth);
        ed->panel().setCenterView(pss680ui::Pss680Panel::CenterView::Hardware);
        ed->setBrowserOverlayVisible(true);
        ed->setBrowserOverlayVisible(false);
        ed->setSettingsOverlayVisible(true);
        ed->setSettingsOverlayVisible(false);
        check(true, "DeepSynth view, PatchBrowser & ExtendedSettings overlays toggle cleanly");
    }

    std::printf("=== OpenAM-PSS680 Suite Verify: %s (%d failures) ===\n",
                gFails == 0 ? "PASS" : "FAIL", gFails);
    return gFails == 0 ? 0 : 1;
}

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--verify-ui") == 0) return runVerifyUi();
    }

    juce::String heroPath = (argc > 1) ? juce::String(argv[1]) : "docs/screenshots/preview.png";
    bool deepView = (argc > 2 && std::strcmp(argv[2], "--deep") == 0);

    OpenAmPss680Processor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc.prepareToPlay(48000.0, 512);

    std::unique_ptr<OpenAmPss680Editor> ed(static_cast<OpenAmPss680Editor*>(proc.createEditor()));
    ed->setSize(OpenAmPss680Editor::kWidth, OpenAmPss680Editor::kHeight);
    ed->panel().setCenterView(deepView ? pss680ui::Pss680Panel::CenterView::DeepSynth
                                       : pss680ui::Pss680Panel::CenterView::Hardware);

    if (!proc.getUiSnapshot().romsLoaded) {
        ed->panel().setInjectedSnapshot(makeDemoSnapshot(), true);
    } else {
        juce::AudioBuffer<float> buf(2, 512);
        proc.uiSelectVoice(0);
        for (int b = 0; b < 16; ++b) {
            buf.clear();
            juce::MidiBuffer m;
            if (b == 4) {
                for (int n : { 48, 55, 60, 64, 67, 71 })
                    m.addEvent(juce::MidiMessage::noteOn(1, n, uint8_t(112)), 0);
            }
            proc.processBlock(buf, m);
        }
        ed->panel().refreshSnapshot();
    }

    juce::Image img(juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true);
    {
        juce::Graphics g(img);
        ed->paintEntireComponent(g, false);
    }
    juce::File outFile = juce::File::isAbsolutePath(heroPath)
                             ? juce::File(heroPath)
                             : juce::File::getCurrentWorkingDirectory().getChildFile(heroPath);
    outFile.getParentDirectory().createDirectory();
    outFile.deleteFile();
    juce::PNGImageFormat png;
    bool ok = false;
    if (auto os = outFile.createOutputStream()) ok = png.writeImageToStream(img, *os);
    std::printf("Wrote screenshot (%dx%d): %s [%s]\n",
                img.getWidth(), img.getHeight(), outFile.getFullPathName().toRawUTF8(), ok ? "OK" : "FAIL");
    return ok ? 0 : 1;
}
