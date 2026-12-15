// Headless PNG screenshot & live visual verification tool for OpenAM-PSS680.
// Boots the genuine 256 KB Yamaha XE416D00 65C02 firmware + 256 KB XE405B00 PCM wave ROM,
// renders live chords, Stereo Chorus, Digital Synth Deep FM editing, and Rhythm/Drum Pads into high-res PNGs.
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include <cstdio>
#include <memory>

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;
    juce::String heroPath = (argc > 1) ? juce::String(argv[1]) : "docs/screenshots/preview.png";

    OpenAmPss680Processor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc.prepareToPlay(48000.0, 512);

    juce::AudioBuffer<float> buf(2, 512);
    auto pumpBlocks = [&](int numBlocks, juce::MidiBuffer* midi = nullptr) {
        for (int b = 0; b < numBlocks; ++b) {
            buf.clear();
            juce::MidiBuffer m;
            if (b == 0 && midi != nullptr) m = *midi;
            proc.processBlock(buf, m);
        }
    };

    auto renderPng = [&](const juce::String& path, pss680ui::Pss680Panel::CenterView view) -> bool {
        float peak = std::max(buf.getMagnitude(0, 512), buf.getMagnitude(1, 512));
        auto snap = proc.getUiSnapshot();
        std::printf("Snapshot [%s]: L='%s' R='%s' voice=%u(%s) style=%u(%s) eff=0x%02X chorus=%d fm=0x%03X pcm=0x%02X peak=%.4f\n",
                    path.toRawUTF8(), snap.panel.leftDisplay.c_str(), snap.panel.rightDisplay.c_str(),
                    snap.panel.currentVoice, pss680::voiceName(snap.panel.currentVoice),
                    snap.panel.currentStyle, pss680::styleName(snap.panel.currentStyle),
                    snap.panel.effectLeds, snap.panel.stereoChorusHw, snap.panel.activeFmVoices,
                    snap.panel.activeDrumChans, peak);

        std::unique_ptr<OpenAmPss680Editor> ed(static_cast<OpenAmPss680Editor*>(proc.createEditor()));
        ed->setSize(pss680ui::Pss680Panel::kLogicalW, pss680ui::Pss680Panel::kLogicalH);
        ed->panel().setCenterView(view);
        ed->panel().refreshSnapshot();

        juce::Image img(juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true);
        {
            juce::Graphics g(img);
            ed->paintEntireComponent(g, false);
        }

        juce::File outFile = juce::File::getCurrentWorkingDirectory().getChildFile(path);
        outFile.getParentDirectory().createDirectory();
        juce::FileOutputStream fos(outFile);
        if (!fos.openedOk()) {
            std::printf("ERROR: failed to open %s\n", outFile.getFullPathName().toRawUTF8());
            return false;
        }
        fos.setPosition(0);
        fos.truncate();
        juce::PNGImageFormat png;
        bool ok = png.writeImageToStream(img, fos);
        std::printf("Wrote screenshot (%dx%d): %s [%s]\n",
                    img.getWidth(), img.getHeight(), outFile.getFullPathName().toRawUTF8(),
                    ok ? "OK" : "FAIL");
        return ok;
    };

    // 1. Hero shot: Voice 00 (Synth Brass) + Stereo Chorus + Reverb + lush Cmaj9 chord + live stereo scope & VU!
    proc.uiSelectVoice(0);
    pumpBlocks(12);
    proc.uiPressEffect(2); // Reverb ON
    pumpBlocks(12);
    proc.uiPressEffect(4); // Stereo Chorus ON ($031B bit 0!)
    pumpBlocks(12);

    juce::MidiBuffer chord;
    const int notes[] = { 48, 55, 60, 64, 67, 71 }; // C3 G3 C4 E4 G4 B4
    for (int n : notes) {
        chord.addEvent(juce::MidiMessage::noteOn(1, n, uint8_t(112)), 0);
    }
    pumpBlocks(16, &chord);
    proc.uiPressDrumPad(0);
    proc.uiPressDrumPad(7);
    pumpBlocks(3);
    bool ok1 = renderPng(heroPath, pss680ui::Pss680Panel::CenterView::Hardware);

    // 2. Deep FM / Hidden YM3420 SysEx Editor view (Voice 72 Synth Lead 1 + Feedback '604' on LED!)
    proc.uiClearAllKeys();
    pumpBlocks(12);
    proc.uiSelectVoice(72); // Synth Lead 1 (SIN_TBL = HALF SIN^2, FB=4, MUL=7)
    pumpBlocks(12);
    proc.uiPressSynthButton(4); // Feedback -> displays '604' on right LED!
    pumpBlocks(12);
    juce::MidiBuffer leadChord;
    for (int n : { 53, 60, 65, 69, 72 }) {
        leadChord.addEvent(juce::MidiMessage::noteOn(1, n, uint8_t(112)), 0);
    }
    pumpBlocks(16, &leadChord);
    bool ok2 = renderPng("docs/screenshots/deep_fm_editor.png", pss680ui::Pss680Panel::CenterView::DeepSynth);

    // 3. Rhythm + Single Finger Auto-Bass-Chord + Drum Pads Set B (Rock/Electronic) live active!
    proc.uiClearAllKeys();
    pumpBlocks(10);
    proc.uiPressFuncButton(0); // Return right LED to Tempo '120'
    pumpBlocks(10);
    proc.uiPressAccompMode(1); // Single Finger Auto-Bass-Chord ON!
    pumpBlocks(12);
    proc.uiSelectStyle(11); // Techno Rock 1
    pumpBlocks(38);
    proc.uiSelectDrumSet(1); // Set B (Rock / Electronic)
    pumpBlocks(12);
    proc.uiPressStartStop(); // Live Rhythm engine running!
    pumpBlocks(12);
    proc.uiSetKeyboardKey(0, true);  // C2 left-hand Single Finger chord!
    proc.uiSetKeyboardKey(31, true); // G4 right-hand melody!
    pumpBlocks(22);
    proc.uiPressDrumPad(0); // Bass Drum impact glow
    proc.uiPressDrumPad(7); // Crash Cymbal impact glow
    pumpBlocks(3);
    bool ok3 = renderPng("docs/screenshots/rhythm_drums.png", pss680ui::Pss680Panel::CenterView::Hardware);

    return (ok1 && ok2 && ok3) ? 0 : 1;
}
