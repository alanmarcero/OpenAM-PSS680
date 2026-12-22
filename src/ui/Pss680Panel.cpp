#include "ui/Pss680Panel.h"
#include "emu/Pss680Board.h"
#include "emu/Pss680Names.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace pss680ui {

namespace {

// 25-key 1:1 QWERTY map (Z..M lower octave C3..B3, Q..I upper octave C4..C5; no comma key).
struct QwertyEntry {
    int keyCode;
    int keyIndex0to60; // key 24 = MIDI 60 (C4)
};

constexpr std::array<QwertyEntry, 25> kQwertyMap = {{
    { 'Z', 12 }, { 'S', 13 }, { 'X', 14 }, { 'D', 15 }, { 'C', 16 },
    { 'V', 17 }, { 'G', 18 }, { 'B', 19 }, { 'H', 20 }, { 'N', 21 }, { 'J', 22 }, { 'M', 23 },
    { 'Q', 24 }, { '2', 25 }, { 'W', 26 }, { '3', 27 }, { 'E', 28 },
    { 'R', 29 }, { '5', 30 }, { 'T', 31 }, { '6', 32 }, { 'Y', 33 }, { '7', 34 }, { 'U', 35 }, { 'I', 36 },
}};

// Authentic optical black-key stagger offsets (matching OpenAM-SP SHIFT[12]).
constexpr float kBlackShift[12] = {
    0.0f, -0.18f, 0.0f, 0.18f, 0.0f, 0.0f,
    -0.22f, 0.0f, 0.0f, 0.0f, 0.22f, 0.0f
};

bool isBlackSemi(int semi) noexcept {
    return semi == 1 || semi == 3 || semi == 6 || semi == 8 || semi == 10;
}

int whiteKeyCountBefore(int keyIdx) noexcept {
    int count = 0;
    for (int i = 0; i < keyIdx; ++i) {
        if (!isBlackSemi(i % 12))
            ++count;
    }
    return count;
}

uint64_t hashMix(uint64_t h, uint64_t v) noexcept {
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

} // namespace

Pss680Panel::Pss680Panel(OpenAmPss680Processor& proc)
    : proc_(proc), popupLaf_(res_), editorDeck_(proc, res_) {
    setWantsKeyboardFocus(false);
    setOpaque(true);

    editorDeck_.setOriginY(float(kCollapsedH));
    editorDeck_.onRequestParamMenu = [this](pss680::ParamId id, juce::Rectangle<float> r) {
        showParamContextMenu(id, r);
    };
    editorDeck_.onHoverChanged = [this](const juce::String& name, const juce::String& val, int cc, bool) {
        juce::String next;
        if (name.isNotEmpty()) {
            next = name + ": " + val;
            if (cc >= 0)
                next += "  [CC " + juce::String(cc) + "]";
        }
        if (next != hoverStatusOverride_) {
            hoverStatusOverride_ = next;
            triggerRepaint();
        }
    };

    wavDragBtn_.renderWavFile = [this]() { return proc_.renderPreviewWav(); };
    midiDragBtn_.renderMidiFile = [this]() { return proc_.renderSeqMidiClip(); };
    wavDragBtn_.setTooltip("Drag rendered FM preview WAV to DAW");
    midiDragBtn_.setTooltip("Drag PSS-680 Ch 16 MIDI pattern clip to DAW");
    wavDragBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF232833));
    wavDragBtn_.setColour(juce::TextButton::textColourOffId, pal::kSilkWhite);
    midiDragBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF232833));
    midiDragBtn_.setColour(juce::TextButton::textColourOffId, pal::kSilkWhite);
    addChildComponent(wavDragBtn_);
    addChildComponent(midiDragBtn_);

    rebuildLayout();
    snap_ = proc_.getUiSnapshot();
    startTimerHz(30);
}

Pss680Panel::~Pss680Panel() {
    stopTimer();
    releaseAllPerformanceInputs();
    juce::PopupMenu::dismissAllActiveMenus();
    fileChooser_.reset();
}

void Pss680Panel::triggerRepaint() {
    ++repaintCounter_;
    repaint();
}

void Pss680Panel::setExpanded(bool expanded) {
    if (expanded_ == expanded)
        return;
    expanded_ = expanded;
    staticBgExpanded_ = !expanded_; // force static background rebuild
    wavDragBtn_.setVisible(expanded_);
    midiDragBtn_.setVisible(expanded_);
    updateDragExportChildBounds();
    triggerRepaint();
}

void Pss680Panel::setQwertyCaptureEnabled(bool enabled) {
    if (qwertyEnabled_ == enabled)
        return;
    qwertyEnabled_ = enabled;
    setWantsKeyboardFocus(enabled);
    if (!enabled)
        releaseAllPerformanceInputs();
}

void Pss680Panel::refreshSnapshot() {
    snap_ = proc_.getUiSnapshot();
    lastVisualHash_ = computeVisualFingerprint(snap_);
    triggerRepaint();
}

void Pss680Panel::setInjectedSnapshot(const OpenAmPss680Processor::UiSnapshot& snap, bool enabled) {
    injectedSnap_ = snap;
    injectedMode_ = enabled;
    triggerRepaint();
}

juce::Point<float> Pss680Panel::toLogical(juce::Point<float> p) const {
    const float w = std::max(1.0f, float(getWidth()));
    const float h = std::max(1.0f, float(getHeight()));
    return { p.x * float(kLogicalW) / w, p.y * float(logicalHeight()) / h };
}

juce::Point<float> Pss680Panel::fromLogical(juce::Point<float> pt) const {
    return { pt.x * float(getWidth()) / float(kLogicalW),
             pt.y * float(getHeight()) / float(logicalHeight()) };
}

juce::Rectangle<int> Pss680Panel::logicalToScreenRect(juce::Rectangle<float> logicalRect) const {
    const auto tl = fromLogical(logicalRect.getTopLeft());
    const auto br = fromLogical(logicalRect.getBottomRight());
    const juce::Rectangle<int> localR(int(std::floor(tl.x)), int(std::floor(tl.y)),
                                      std::max(1, int(std::ceil(br.x - tl.x))),
                                      std::max(1, int(std::ceil(br.y - tl.y))));
    return localAreaToGlobal(localR);
}

void Pss680Panel::resized() {
    updateDragExportChildBounds();
}

void Pss680Panel::updateDragExportChildBounds() {
    if (!expanded_) {
        wavDragBtn_.setVisible(false);
        midiDragBtn_.setVisible(false);
        return;
    }
    wavDragBtn_.setVisible(true);
    midiDragBtn_.setVisible(true);
    auto place = [this](juce::Component& c, juce::Rectangle<float> lr) {
        const auto tl = fromLogical(lr.getTopLeft());
        const auto br = fromLogical(lr.getBottomRight());
        c.setBounds(int(std::round(tl.x)), int(std::round(tl.y)),
                    std::max(12, int(std::round(br.x - tl.x))),
                    std::max(12, int(std::round(br.y - tl.y))));
    };
    place(wavDragBtn_, editorDeck_.wavDragRect());
    place(midiDragBtn_, editorDeck_.midiDragRect());
}

void Pss680Panel::rebuildLayout() {
    zones_.clear();

    // ---- Unified 34px Top Studio Utility Bar ----
    auto addTopBtn = [&](juce::Rectangle<float> r, const std::string& id, std::function<void()> fn,
                         bool isStep = false, int stepDelta = 0) {
        HitZone z;
        z.rect = r;
        z.id = id;
        z.onClick = std::move(fn);
        z.isPatchStepBtn = isStep;
        z.stepDelta = stepDelta;
        zones_.push_back(std::move(z));
    };

    bankBtnRect_     = { 144.0f, 5.0f, 152.0f, 24.0f };
    patchBannerRect_ = { 326.0f, 5.0f, 194.0f, 24.0f };
    editorToggleRect_= { 1104.0f, 5.0f, 84.0f, 24.0f };
    meterRect_       = { 1330.0f, 6.0f, 98.0f, 22.0f };

    addTopBtn(bankBtnRect_, "top_bank", [this] { showBankPopupMenu(); });
    addTopBtn({ 300.0f, 5.0f, 24.0f, 24.0f }, "top_prev", [this] { proc_.uiStepPatch(-1); }, true, -1);
    addTopBtn(patchBannerRect_, "top_browser", [this] { if (onOpenPatchBrowser) onOpenPatchBrowser(); });
    addTopBtn({ 522.0f, 5.0f, 24.0f, 24.0f }, "top_next", [this] { proc_.uiStepPatch(+1); }, true, +1);

    addTopBtn({ 710.0f, 5.0f, 74.0f, 24.0f }, "top_load_rom", [this] { openRomChooser(); });
    addTopBtn({ 788.0f, 5.0f, 58.0f, 24.0f }, "top_import",   [this] { openSysexLoader(); });
    addTopBtn({ 850.0f, 5.0f, 48.0f, 24.0f }, "top_save",     [this] { openSysexSaver(); });
    addTopBtn({ 902.0f, 5.0f, 48.0f, 24.0f }, "top_dump",     [this] { proc_.uiTriggerBulkDump(); });
    addTopBtn({ 956.0f, 5.0f, 22.0f, 24.0f }, "top_ab_a",     [this] { proc_.selectAbSlot(0); });
    addTopBtn({ 980.0f, 5.0f, 22.0f, 24.0f }, "top_ab_b",     [this] { proc_.selectAbSlot(1); });
    addTopBtn({ 1004.0f, 5.0f, 32.0f, 24.0f }, "top_ab_cpy",  [this] { proc_.copyActiveAbSlot(); });
    addTopBtn({ 1042.0f, 5.0f, 26.0f, 24.0f }, "top_undo",    [this] { proc_.performUndo(); });
    addTopBtn({ 1070.0f, 5.0f, 28.0f, 24.0f }, "top_redo",    [this] { proc_.performRedo(); });
    addTopBtn(editorToggleRect_, "top_editor", [this] {
        setExpanded(!expanded_);
        if (onToggleEditorExpanded)
            onToggleEditorExpanded(expanded_);
    });
    addTopBtn({ 1194.0f, 5.0f, 68.0f, 24.0f }, "top_settings", [this] { if (onOpenSettings) onOpenSettings(); });
    addTopBtn({ 1268.0f, 5.0f, 56.0f, 24.0f }, "top_panic",    [this] { releaseAllPerformanceInputs(); proc_.uiClearAllKeys(); });

    // ---- Tier 1: Speakers + Reference Tables + Upper Control Deck ----
    leftSpeakerRect_  = {   20.0f, 50.0f, 182.0f, 304.0f };
    rightSpeakerRect_ = { 1238.0f, 50.0f, 182.0f, 304.0f };

    voiceTableRect_   = {  210.0f, 48.0f, 344.0f, 146.0f };
    styleTableRect_   = {  560.0f, 48.0f, 368.0f, 146.0f };
    fmDiagramRect_    = {  936.0f, 48.0f, 150.0f, 146.0f };
    midiChartRect_    = { 1094.0f, 48.0f, 136.0f, 146.0f };

    powerSliderRect_  = { 216.0f, 224.0f, 28.0f, 114.0f };
    volumeSliderRect_ = { 250.0f, 224.0f, 30.0f, 114.0f };
    displayWindowRect_= { 646.0f, 204.0f, 192.0f, 94.0f };

    auto addBtn = [&](juce::Rectangle<float> r, const std::string& id, std::function<void()> fn,
                      bool hasMenu = false, pss680::ParamId menuId = pss680::ParamId::MasterVolume) {
        HitZone z;
        z.rect = r;
        z.id = id;
        z.onClick = std::move(fn);
        z.hasParamMenu = hasMenu;
        z.menuParamId = menuId;
        zones_.push_back(std::move(z));
    };

    // POWER slider click (warm reset in HW mode)
    addBtn(powerSliderRect_, "power_sw", [this] { proc_.uiReboot(false); });

    // AUTO ACCOMPANIMENT (x = 290..404, y = 200..352)
    accompModeRects_[0] = { 296.0f, 236.0f, 46.0f, 18.0f }; // NORMAL
    accompModeRects_[2] = { 350.0f, 236.0f, 46.0f, 18.0f }; // FINGERED
    accompModeRects_[1] = { 296.0f, 268.0f, 46.0f, 18.0f }; // SINGLE FINGER
    addBtn(accompModeRects_[0], "acc_norm", [this] { proc_.uiPressAccompMode(0); });
    addBtn(accompModeRects_[1], "acc_sngl", [this] { proc_.uiPressAccompMode(1); });
    addBtn(accompModeRects_[2], "acc_fngr", [this] { proc_.uiPressAccompMode(2); });

    orchBtnRects_[0] = { 296.0f, 304.0f, 46.0f, 16.0f }; // BASS
    orchBtnRects_[1] = { 350.0f, 304.0f, 46.0f, 16.0f }; // RHYTHM
    orchBtnRects_[2] = { 296.0f, 332.0f, 46.0f, 16.0f }; // CHORD
    orchBtnRects_[3] = { 350.0f, 332.0f, 46.0f, 16.0f }; // ORCHESTRA
    for (int i = 0; i < 4; ++i)
        addBtn(orchBtnRects_[size_t(i)], "orch_" + std::to_string(i), [this, i] { proc_.uiPressOrchMute(i); });

    // SONG MEMORY (x = 410..536, y = 200..352): CHORD 1..5, MELODY 1..5, RECORD
    for (int i = 0; i < 5; ++i) {
        const float by = 228.0f + float(i) * 24.5f;
        addBtn({ 418.0f, by, 34.0f, 15.0f }, "sm_chord_" + std::to_string(i),
               [this] { proc_.uiSetStatusHint("Song Memory Chord tracks require hardware sequencer"); });
        addBtn({ 464.0f, by, 34.0f, 15.0f }, "sm_mel_" + std::to_string(i),
               [this] { proc_.uiSetStatusHint("Song Memory Melody tracks require hardware sequencer"); });
    }
    addBtn({ 506.0f, 228.0f, 26.0f, 22.0f }, "sm_rec",
           [this] { proc_.uiSetStatusHint("Song Memory Record requires hardware sequencer"); });

    // EFFECT (x = 544..638, y = 200..352): 5 vertical + DUET beside VIBRATO
    static constexpr pss680::ParamId kFxParamIds[6] = {
        pss680::ParamId::FxVibrato, pss680::ParamId::FxSustain, pss680::ParamId::FxReverb,
        pss680::ParamId::FxPortamento, pss680::ParamId::FxChorus, pss680::ParamId::FxDuet
    };
    for (int i = 0; i < 5; ++i) {
        effectBtnRects_[size_t(i)] = { 552.0f, 228.0f + float(i) * 24.5f, 36.0f, 15.0f };
        addBtn(effectBtnRects_[size_t(i)], "fx_" + std::to_string(i), [this, i] { proc_.uiPressEffect(i); },
               true, kFxParamIds[i]);
    }
    effectBtnRects_[5] = { 600.0f, 228.0f, 34.0f, 15.0f }; // DUET beside VIBRATO
    addBtn(effectBtnRects_[5], "fx_5", [this] { proc_.uiPressEffect(5); }, true, kFxParamIds[5]);

    // VALUE - / + directly below Display Window
    addBtn({ 696.0f, 318.0f, 34.0f, 22.0f }, "val_minus", [this] { proc_.uiPressValueStep(-1); });
    addBtn({ 754.0f, 318.0f, 34.0f, 22.0f }, "val_plus",  [this] { proc_.uiPressValueStep(+1); });

    // VOICE / STYLE SELECT (x = 846..944): VOICE & STYLE top, 0 under VOICE, 1-9 in 3x3
    addBtn({ 850.0f, 224.0f, 42.0f, 20.0f }, "sel_voice", [this] { proc_.uiPressVoiceMode(); });
    addBtn({ 898.0f, 224.0f, 42.0f, 20.0f }, "sel_style", [this] { proc_.uiPressStyleMode(); });
    addBtn({ 850.0f, 256.0f, 26.0f, 16.0f }, "kp_0", [this] { proc_.uiPressKeypadDigit(0); });
    for (int d = 1; d <= 9; ++d) {
        const int row = (d - 1) / 3;
        const int col = (d - 1) % 3;
        addBtn({ 850.0f + float(col) * 32.0f, 282.0f + float(row) * 24.0f, 26.0f, 16.0f },
               "kp_" + std::to_string(d), [this, d] { proc_.uiPressKeypadDigit(d); });
    }

    // DIGITAL SYNTHESIZER (x = 950..1098): BANK 1..5 vertical + STORE + 6 FM buttons (wired via visual->hw!)
    for (int b = 0; b < 5; ++b) {
        bankLedBtnRects_[size_t(b)] = { 958.0f, 228.0f + float(b) * 24.5f, 34.0f, 15.0f };
        addBtn(bankLedBtnRects_[size_t(b)], "bank_" + std::to_string(b + 1),
               [this, b] { proc_.uiSelectCustomBank(b + 1); });
    }
    addBtn({ 1004.0f, 224.0f, 38.0f, 20.0f }, "synth_store",
           [this] { proc_.uiPressStoreToBank(snap_.activeEditBank + 1); });

    // 2 cols x 3 rows: visual 0..2 = Col 1 (AR, DR, FREQ), visual 3..5 = Col 2 (FB [6]->4, MOD [7]->5, TOT [8]->3)
    for (int v = 0; v < 6; ++v) {
        const int col = v / 3;
        const int row = v % 3;
        const int hwIdx = pss680::visualSynthButtonToHardwareIdx(v);
        synthBtnRects_[size_t(v)] = { 1004.0f + float(col) * 48.0f, 264.0f + float(row) * 28.0f, 38.0f, 18.0f };
        addBtn(synthBtnRects_[size_t(v)], "synth_btn_" + std::to_string(v),
               [this, hwIdx] { proc_.uiPressSynthButton(hwIdx); });
    }

    // PARAMETER CHANGE + DEMO + MIDI (x = 1106..1228): All 7 R7 B0..6 func buttons incl. [d] -> func 5!
    // Col 1 (PARAMETER CHANGE): TEMPO(0), [9] TRANSPOSE(2), [a] TUNING(3), [b] MELODY VOL.(1)
    funcBtnRects_[0] = { 1112.0f, 224.0f, 44.0f, 18.0f }; // TEMPO
    funcBtnRects_[2] = { 1112.0f, 264.0f, 44.0f, 18.0f }; // [9] TRANSPOSE
    funcBtnRects_[3] = { 1112.0f, 292.0f, 44.0f, 18.0f }; // [a] TUNING
    funcBtnRects_[1] = { 1112.0f, 320.0f, 44.0f, 18.0f }; // [b] MELODY VOL.

    // Col 2 (DEMO + MIDI): DEMO top (golden-yellow), then [c] MIDI MODE(4), [d] RX CH FILTER(5), [E] TX/DUMP(6)
    addBtn({ 1172.0f, 222.0f, 46.0f, 20.0f }, "demo_btn", [this] { proc_.uiPressDemo(); });
    funcBtnRects_[4] = { 1172.0f, 264.0f, 46.0f, 18.0f }; // [c] MIDI MODE
    funcBtnRects_[5] = { 1172.0f, 292.0f, 46.0f, 18.0f }; // [d] RECEIVE CH FILTER
    funcBtnRects_[6] = { 1172.0f, 320.0f, 46.0f, 18.0f }; // [E] TX CH / BULK DUMP

    for (int f = 0; f < 7; ++f)
        addBtn(funcBtnRects_[size_t(f)], "func_" + std::to_string(f), [this, f] { proc_.uiPressFuncButton(f); });

    // ---- Tier 2: Left-Cheek Pitch/Mod Wheel Bay + 61-Key Mini Keybed ----
    wheelBayRect_   = {  16.0f, 368.0f, 118.0f, 192.0f };
    pitchWheelRect_ = {  24.0f, 404.0f,  46.0f, 138.0f };
    modWheelRect_   = {  80.0f, 404.0f,  46.0f, 138.0f };
    keyboardRect_   = { 142.0f, 396.0f, 1278.0f, 166.0f };

    // ---- Tier 3: Lower-Front Apron (Custom Drummer + 13 Powder-Blue Pads + Percussion Set A-D) ----
    addBtn({ 28.0f, 594.0f, 62.0f, 22.0f }, "cd_prog",
           [this] { proc_.uiSetStatusHint("Custom Drummer Prog/End requires hardware sequencer"); });
    addBtn({ 102.0f, 594.0f, 62.0f, 22.0f }, "cd_play",
           [this] { proc_.uiSetStatusHint("Custom Drummer Play requires hardware sequencer"); });

    const float padY = 592.0f;
    const float padW = 70.0f;
    const float padH = 64.0f;
    const float padStep = 79.0f;

    // Left 5 RHYTHM CONTROL powder-blue pads (x = 200..590)
    for (int i = 0; i < 5; ++i) {
        rhythmPadRects_[size_t(i)] = { 200.0f + float(i) * padStep, padY, padW, padH };
        if (i == 0) addBtn(rhythmPadRects_[0], "rhy_start",  [this] { proc_.uiPressStartStop(); });
        if (i == 1) addBtn(rhythmPadRects_[1], "rhy_sync",   [this] { proc_.uiPressSynchroStart(); });
        if (i == 2) addBtn(rhythmPadRects_[2], "rhy_fill1",  [this] { proc_.uiPressFillIn(1); });
        if (i == 3) addBtn(rhythmPadRects_[3], "rhy_fill2",  [this] { proc_.uiPressFillIn(2); });
        if (i == 4) addBtn(rhythmPadRects_[4], "rhy_fill3",  [this] { proc_.uiPressFillIn(3); });
    }

    // Right 8 HAND PERCUSSION powder-blue pads (x = 616..1244)
    for (int p = 0; p < 8; ++p)
        handPercPadRects_[size_t(p)] = { 616.0f + float(p) * padStep, padY, padW, padH };

    // Far Right: PERCUSSION SET A / B / C / D stacked thin horizontal buttons + SYNCHRO BREAK
    for (int s = 0; s < 4; ++s) {
        percSetRects_[size_t(s)] = { 1340.0f, 592.0f + float(s) * 16.5f, 74.0f, 13.5f };
        addBtn(percSetRects_[size_t(s)], "perc_set_" + std::to_string(s),
               [this, s] { proc_.uiSelectDrumSet(s); }, true, pss680::ParamId::DrumSet);
    }
    addBtn({ 1272.0f, 626.0f, 58.0f, 24.0f }, "synchro_brk", [this] { proc_.uiPressIntroFill(); });
}

void Pss680Panel::ensureStaticBackground(float physicalScale) {
    const float clampedScale = std::clamp(physicalScale, 1.0f, 3.0f);
    const int targetW = std::max(1, int(std::lround(float(kLogicalW) * clampedScale)));
    const int targetH = std::max(1, int(std::lround(float(logicalHeight()) * clampedScale)));

    if (staticBg_.isValid() && staticBg_.getWidth() == targetW && staticBg_.getHeight() == targetH
        && std::abs(staticBgScale_ - clampedScale) < 0.01f && staticBgExpanded_ == expanded_) {
        return;
    }

    staticBgScale_ = clampedScale;
    staticBgExpanded_ = expanded_;
    staticBg_ = juce::Image(juce::Image::ARGB, targetW, targetH, true);
    juce::Graphics bg(staticBg_);
    bg.addTransform(juce::AffineTransform::scale(clampedScale));
    paintStaticFaceplate(bg);
}

void Pss680Panel::paintStaticFaceplate(juce::Graphics& g) const {
    g.fillAll(pal::kStudioBg);

    // Main molded matte-charcoal polystyrene enclosure (y = 38..714)
    const juce::Rectangle<float> chassis(8.0f, 38.0f, float(kLogicalW) - 16.0f, 676.0f);
    fillPolystyreneChassis(g, chassis, res_, 10.0f);

    // Twin 8-slat broad stepped horizontal speakers (left & right full upper deck height)
    drawSteppedSpeakerGrille(g, leftSpeakerRect_, 8);
    drawSteppedSpeakerGrille(g, rightSpeakerRect_, 8);

    // ---- Top Printed Reference Strip (Directly on Dark Matte-Charcoal Polystyrene) ----
    // 1. VOICE LIST (00-99, 5 columns x 20 rows)
    {
        g.setColour(pal::kSilkBlue);
        g.setFont(res_.condensedBold(10.0f));
        g.drawText("VOICE LIST", int(voiceTableRect_.getX()), int(voiceTableRect_.getY()), 120, 12,
                   juce::Justification::centredLeft, false);
        g.setColour(pal::kSilkBlue.withAlpha(0.45f));
        g.fillRect(voiceTableRect_.getX(), voiceTableRect_.getY() + 12.0f, voiceTableRect_.getWidth(), 0.9f);

        const float colW = voiceTableRect_.getWidth() / 5.0f;
        const float rowH = (voiceTableRect_.getHeight() - 15.0f) / 20.0f;
        g.setFont(res_.condensedBold(7.1f));
        for (int i = 0; i < 100; ++i) {
            const int col = i / 20;
            const int row = i % 20;
            const float x = voiceTableRect_.getX() + float(col) * colW;
            const float y = voiceTableRect_.getY() + 14.0f + float(row) * rowH;
            char num[4];
            std::snprintf(num, sizeof(num), "%02d", i);
            g.setColour(pal::kSilkBlue.brighter(0.12f));
            g.drawText(num, int(x), int(y), 11, int(rowH) + 1, juce::Justification::centredLeft, false);
            g.setColour(pal::kSilkWhite.withAlpha(0.92f));
            g.drawText(pss680::voiceName(i), int(x + 11.5f), int(y), int(colW - 12.5f), int(rowH) + 1,
                       juce::Justification::centredLeft, true);
        }
    }

    // 2. STYLE LIST (00-99, 5 columns x 20 rows)
    {
        g.setColour(pal::kSilkBlue);
        g.setFont(res_.condensedBold(10.0f));
        g.drawText("STYLE LIST", int(styleTableRect_.getX()), int(styleTableRect_.getY()), 120, 12,
                   juce::Justification::centredLeft, false);
        g.setColour(pal::kSilkBlue.withAlpha(0.45f));
        g.fillRect(styleTableRect_.getX(), styleTableRect_.getY() + 12.0f, styleTableRect_.getWidth(), 0.9f);

        const float colW = styleTableRect_.getWidth() / 5.0f;
        const float rowH = (styleTableRect_.getHeight() - 15.0f) / 20.0f;
        g.setFont(res_.condensedBold(6.55f));
        for (int i = 0; i < 100; ++i) {
            const int col = i / 20;
            const int row = i % 20;
            const float x = styleTableRect_.getX() + float(col) * colW;
            const float y = styleTableRect_.getY() + 14.0f + float(row) * rowH;
            char num[4];
            std::snprintf(num, sizeof(num), "%02d", i);
            g.setColour(pal::kSilkBlue.brighter(0.12f));
            g.drawText(num, int(x), int(y), 10, int(rowH) + 1, juce::Justification::centredLeft, false);
            g.setColour(pal::kSilkWhite.withAlpha(0.92f));
            g.drawText(pss680::styleName(i), int(x + 10.5f), int(y), int(colW - 11.5f), int(rowH) + 1,
                       juce::Justification::centredLeft, true);
        }
    }

    // 3. 2-Op FM DIGITAL SYNTHESIZER Flowchart
    {
        g.setColour(pal::kSilkBlue);
        g.setFont(res_.condensedBold(9.5f));
        g.drawText("DIGITAL SYNTHESIZER", int(fmDiagramRect_.getX()), int(fmDiagramRect_.getY()), 148, 12,
                   juce::Justification::centredLeft, false);
        g.setColour(pal::kSilkBlue.withAlpha(0.45f));
        g.fillRect(fmDiagramRect_.getX(), fmDiagramRect_.getY() + 12.0f, fmDiagramRect_.getWidth(), 0.9f);

        const float x0 = fmDiagramRect_.getX() + 3.0f;
        const float y0 = fmDiagramRect_.getY() + 20.0f;
        const juce::Rectangle<float> op1Box(x0 + 2.0f, y0 + 24.0f, 44.0f, 34.0f);
        const juce::Rectangle<float> op2Box(x0 + 74.0f, y0 + 24.0f, 44.0f, 34.0f);

        g.setColour(pal::kSilkWhite.withAlpha(0.78f));
        g.drawRect(op1Box, 1.0f);
        g.drawRect(op2Box, 1.0f);
        g.setFont(res_.condensedBold(8.5f));
        g.drawText("OP 1\nMOD", op1Box.toNearestInt(), juce::Justification::centred, false);
        g.drawText("OP 2\nCAR", op2Box.toNearestInt(), juce::Justification::centred, false);

        // Feedback loop above OP1 with [6] and return arrow into OP1
        juce::Path fb;
        fb.startNewSubPath(op1Box.getRight() - 7.0f, op1Box.getY());
        fb.lineTo(op1Box.getRight() - 7.0f, op1Box.getY() - 12.0f);
        fb.lineTo(op1Box.getX() + 7.0f, op1Box.getY() - 12.0f);
        fb.lineTo(op1Box.getX() + 7.0f, op1Box.getY() - 1.0f);
        g.strokePath(fb, juce::PathStrokeType(1.0f));
        juce::Path fbArr;
        fbArr.addTriangle(op1Box.getX() + 4.5f, op1Box.getY() - 4.5f,
                          op1Box.getX() + 9.5f, op1Box.getY() - 4.5f,
                          op1Box.getX() + 7.0f, op1Box.getY());
        g.fillPath(fbArr);
        drawRedIndexBadge(g, { op1Box.getCentreX() - 7.0f, op1Box.getY() - 19.0f, 14.0f, 11.0f }, "6", res_);

        // OP1 -> [7] -> OP2 -> [8] -> mini speaker cone
        const float midY = op1Box.getCentreY();
        g.setColour(pal::kSilkWhite.withAlpha(0.78f));
        g.drawHorizontalLine(int(midY), op1Box.getRight(), op2Box.getX() - 3.0f);
        juce::Path arr1;
        arr1.addTriangle(op2Box.getX() - 4.0f, midY - 2.6f, op2Box.getX() - 4.0f, midY + 2.6f, op2Box.getX(), midY);
        g.fillPath(arr1);

        const float spkX = fmDiagramRect_.getRight() - 10.0f;
        g.drawHorizontalLine(int(midY), op2Box.getRight(), spkX - 2.0f);
        juce::Path spk;
        spk.startNewSubPath(spkX - 2.0f, midY - 2.2f);
        spk.lineTo(spkX + 1.0f, midY - 2.2f);
        spk.lineTo(spkX + 5.5f, midY - 5.8f);
        spk.lineTo(spkX + 5.5f, midY + 5.8f);
        spk.lineTo(spkX + 1.0f, midY + 2.2f);
        spk.lineTo(spkX - 2.0f, midY + 2.2f);
        spk.closeSubPath();
        g.strokePath(spk, juce::PathStrokeType(1.0f));

        drawRedIndexBadge(g, { op1Box.getRight() + 7.0f, midY - 14.0f, 14.0f, 11.0f }, "7", res_);
        drawRedIndexBadge(g, { op2Box.getRight() + 3.0f, midY - 14.0f, 14.0f, 11.0f }, "8", res_);

        // Parameter range summary below diagram
        g.setColour(pal::kSilkMuted);
        g.setFont(res_.mono(7.2f));
        g.drawText("[0][1] ATTACK  0~63", int(x0), int(y0 + 68.0f), 146, 11, juce::Justification::centredLeft, false);
        g.drawText("[2][3] DECAY   0~63", int(x0), int(y0 + 80.0f), 146, 11, juce::Justification::centredLeft, false);
        g.drawText("[4][5] FREQ    1~16", int(x0), int(y0 + 92.0f), 146, 11, juce::Justification::centredLeft, false);
        g.drawText("[6]0~7  [7][8] 0~99", int(x0), int(y0 + 104.0f), 146, 11, juce::Justification::centredLeft, false);
    }

    // 4. MIDI OUT CHANNEL Chart
    {
        g.setColour(pal::kSilkBlue);
        g.setFont(res_.condensedBold(9.5f));
        g.drawText("MIDI OUT CHANNEL", int(midiChartRect_.getX()), int(midiChartRect_.getY()), 140, 12,
                   juce::Justification::centredLeft, false);
        g.setColour(pal::kSilkBlue.withAlpha(0.45f));
        g.fillRect(midiChartRect_.getX(), midiChartRect_.getY() + 12.0f, midiChartRect_.getWidth(), 0.9f);

        static constexpr const char* kMidiRows[8] = {
            "MANUAL     CH 1~16",
            "MELODY     CH 1~16",
            "AUTO ACCOMP:",
            "  CHORD    CH 11",
            "  ORCH 1   CH 12",
            "  ORCH 2   CH 13",
            "  ORCH 3   CH 14",
            "  BASS 15 / RHY 16",
        };
        g.setFont(res_.mono(7.8f));
        for (int i = 0; i < 8; ++i) {
            g.setColour(i == 2 ? pal::kSilkGold : pal::kSilkWhite.withAlpha(0.84f));
            g.drawText(kMidiRows[i], int(midiChartRect_.getX() + 2.0f),
                       int(midiChartRect_.getY() + 18.0f + float(i) * 14.5f),
                       int(midiChartRect_.getWidth() - 4.0f), 13, juce::Justification::centredLeft, false);
        }
    }

    // Horizontal divider between Reference Print Strip and Upper Control Deck
    g.setColour(juce::Colour(0xFF111318));
    g.fillRect(212.0f, 196.0f, 1016.0f, 1.5f);

    // ---- Upper Control Deck Section Headers & Static Silkscreen ----
    auto drawSectionTitle = [&](float x, float w, const char* title) {
        g.setColour(pal::kSilkGold);
        g.setFont(res_.condensedBold(9.5f));
        g.drawText(title, int(x), 200, int(w), 12, juce::Justification::centred, false);
        g.setColour(pal::kSilkGold.withAlpha(0.50f));
        g.fillRect(x + 2.0f, 212.0f, w - 4.0f, 1.0f);
    };

    drawSectionTitle(214.0f,  68.0f, "PWR / VOL");
    drawSectionTitle(290.0f, 112.0f, "AUTO ACCOMPANIMENT");
    drawSectionTitle(410.0f, 124.0f, "SONG MEMORY");
    drawSectionTitle(544.0f,  94.0f, "EFFECT");
    drawSectionTitle(846.0f,  96.0f, "VOICE / STYLE");
    drawSectionTitle(950.0f, 148.0f, "DIGITAL SYNTHESIZER");
    drawSectionTitle(1106.0f, 56.0f, "PARAM");
    drawSectionTitle(1168.0f, 56.0f, "DEMO/MIDI");

    // Vertical slider silkscreen legends (POWER ON/OFF, VOLUME MAX..MIN ticks)
    g.setColour(pal::kSilkWhite);
    g.setFont(res_.condensedBold(7.8f));
    g.drawText("ON",  int(powerSliderRect_.getX()), int(powerSliderRect_.getY() - 10.0f), 28, 10, juce::Justification::centred, false);
    g.drawText("OFF", int(powerSliderRect_.getX()), int(powerSliderRect_.getBottom() + 1.0f), 28, 10, juce::Justification::centred, false);
    g.drawText("MAX", int(volumeSliderRect_.getX()), int(volumeSliderRect_.getY() - 10.0f), 30, 10, juce::Justification::centred, false);
    g.drawText("MIN", int(volumeSliderRect_.getX()), int(volumeSliderRect_.getBottom() + 1.0f), 30, 10, juce::Justification::centred, false);
    g.setColour(pal::kSilkMuted.withAlpha(0.65f));
    for (int t = 0; t <= 4; ++t) {
        const float ty = volumeSliderRect_.getY() + 12.0f + float(t) * ((volumeSliderRect_.getHeight() - 24.0f) / 4.0f);
        g.drawHorizontalLine(int(ty), volumeSliderRect_.getX() - 2.0f, volumeSliderRect_.getX() + 4.0f);
        g.drawHorizontalLine(int(ty), volumeSliderRect_.getRight() - 4.0f, volumeSliderRect_.getRight() + 2.0f);
    }

    // VALUE silkscreen cleanly centered between display bottom chamfer and -/+ buttons
    g.setColour(pal::kSilkWhite);
    g.setFont(res_.condensedBold(8.5f));
    g.drawText("VALUE", 722, 304, 40, 10, juce::Justification::centred, false);

    // Molded horizontal step groove between Upper Deck and Performance Deck
    g.setColour(juce::Colour(0xFF0A0C0F));
    g.fillRect(14.0f, 358.0f, float(kLogicalW) - 28.0f, 3.0f);
    g.setColour(juce::Colour(0x22FFFFFF));
    g.fillRect(14.0f, 361.0f, float(kLogicalW) - 28.0f, 1.0f);

    // ---- Left-Cheek Wheel Bay Frame & Silkscreen ----
    g.setColour(juce::Colour(0xFF171A20));
    g.fillRoundedRectangle(wheelBayRect_, 5.0f);
    g.setColour(juce::Colour(0xFF2D333E));
    g.drawRoundedRectangle(wheelBayRect_, 5.0f, 1.0f);

    g.setColour(pal::kSilkWhite);
    g.setFont(res_.condensedBold(9.5f));
    g.drawText("PITCH", int(pitchWheelRect_.getX()), 374, int(pitchWheelRect_.getWidth()), 12, juce::Justification::centred, false);
    g.drawText("MOD",   int(modWheelRect_.getX()),   374, int(modWheelRect_.getWidth()),   12, juce::Justification::centred, false);

    g.setColour(pal::kSilkMuted);
    g.setFont(res_.condensedBold(7.5f));
    g.drawText("UP",   int(pitchWheelRect_.getX()), 390, int(pitchWheelRect_.getWidth()), 11, juce::Justification::centred, false);
    g.drawText("DOWN", int(pitchWheelRect_.getX()), 544, int(pitchWheelRect_.getWidth()), 11, juce::Justification::centred, false);
    g.drawText("MAX",  int(modWheelRect_.getX()),   390, int(modWheelRect_.getWidth()),   11, juce::Justification::centred, false);
    g.drawText("0",    int(modWheelRect_.getX()),   544, int(modWheelRect_.getWidth()),   11, juce::Justification::centred, false);
    // Center detent ticks
    g.setColour(pal::kSilkWhite.withAlpha(0.7f));
    g.drawHorizontalLine(int(pitchWheelRect_.getCentreY()), pitchWheelRect_.getX() - 4.0f, pitchWheelRect_.getX() - 1.0f);
    g.drawHorizontalLine(int(pitchWheelRect_.getCentreY()), pitchWheelRect_.getRight() + 1.0f, pitchWheelRect_.getRight() + 4.0f);
    g.drawHorizontalLine(int(modWheelRect_.getCentreY()), modWheelRect_.getRight() + 1.0f, modWheelRect_.getRight() + 4.0f);

    // ---- Keybed Overhang Silkscreen (No Fake Red Felt!) ----
    g.setColour(juce::Colour(0xFF15181E));
    g.fillRect(keyboardRect_.getX(), 366.0f, keyboardRect_.getWidth(), 30.0f);
    g.setColour(juce::Colour(0xFF0A0C0F));
    g.fillRect(keyboardRect_.getX(), 394.0f, keyboardRect_.getWidth(), 3.0f);

    const float whiteW = keyboardRect_.getWidth() / 36.0f;
    // Authentic PSS-680 blue legends over first 4 white keys (C1..F1)
    static constexpr const char* kKeyCmds[4] = { "CLEAR", "ACCENT", "ROLL", "ALL CLR" };
    g.setColour(pal::kSilkBlue);
    g.setFont(res_.condensedBold(7.8f));
    for (int i = 0; i < 4; ++i) {
        g.drawText(kKeyCmds[i], int(keyboardRect_.getX() + float(i) * whiteW), 368, int(whiteW), 11,
                   juce::Justification::centred, false);
    }

    // White note letters C D E F G A B C D E F G over lower 12 white keys
    static constexpr const char* kNoteLtr[12] = { "C", "D", "E", "F", "G", "A", "B", "C", "D", "E", "F", "G" };
    g.setColour(pal::kSilkWhite.withAlpha(0.86f));
    g.setFont(res_.condensedBold(8.5f));
    for (int i = 0; i < 12; ++i) {
        g.drawText(kNoteLtr[i], int(keyboardRect_.getX() + float(i) * whiteW), 381, int(whiteW), 12,
                   juce::Justification::centred, false);
    }

    // 19-key C1-F#2 Auto Accompaniment split marker (F#2 sits at boundary after 11th white key F2 -> index 11)
    const float splitX = keyboardRect_.getX() + 11.0f * whiteW;
    g.setColour(pal::kSilkGold);
    g.fillRect(splitX - 1.0f, 368.0f, 2.0f, 26.0f);
    g.setColour(pal::kSilkGold.withAlpha(0.45f));
    g.fillRect(keyboardRect_.getX() + 4.0f * whiteW + 4.0f, 379.0f, 7.0f * whiteW - 8.0f, 0.9f);
    g.fillRect(splitX + 4.0f, 379.0f, keyboardRect_.getRight() - splitX - 10.0f, 0.9f);
    g.setColour(pal::kSilkGold);
    g.setFont(res_.condensedBold(8.6f));
    g.drawText("AUTO ACCOMPANIMENT (C1-F#2)", int(keyboardRect_.getX() + 4.0f * whiteW), 367,
               int(7.0f * whiteW - 6.0f), 11, juce::Justification::centredRight, false);
    g.drawText("MELODY SECTION (G2-C6)", int(splitX + 6.0f), 367, 220, 11,
               juce::Justification::centredLeft, false);

    // ---- Signature Lower-Front Apron Silkscreen (BELOW 61 Keys) ----
    g.setColour(juce::Colour(0xFF0A0C0F));
    g.fillRect(14.0f, 566.0f, float(kLogicalW) - 28.0f, 2.5f);
    g.setColour(juce::Colour(0x20FFFFFF));
    g.fillRect(14.0f, 568.5f, float(kLogicalW) - 28.0f, 1.0f);

    // Far-left CUSTOM DRUMMER header & iconic YAMAHA / hollow PortaSound PSS-680 brand mark
    g.setColour(pal::kSilkGold);
    g.setFont(res_.condensedBold(9.5f));
    g.drawText("CUSTOM DRUMMER", 24, 574, 150, 12, juce::Justification::centredLeft, false);

#if defined(PSS680_TRADEMARK_FREE) && PSS680_TRADEMARK_FREE
    g.setColour(pal::kYamahaGold);
    g.setFont(res_.displayBrand(19.0f));
    g.drawText("OpenAM", 24, 648, 160, 24, juce::Justification::centredLeft, false);
    g.setColour(pal::kSilkBlue);
    g.setFont(res_.semiCondensedBold(14.5f));
    g.drawText("PSS-680 FM", 24, 673, 160, 18, juce::Justification::centredLeft, false);
#else
    g.setColour(pal::kYamahaGold);
    g.setFont(res_.displayBrand(19.5f));
    g.drawText("YAMAHA", 24, 648, 160, 24, juce::Justification::centredLeft, false);
    // Authentic hollow-outlined powder-blue PortaSound signature lettering
    {
        juce::GlyphArrangement ga;
        ga.addLineOfText(res_.semiCondensedBold(14.5f), "PortaSound", 24.0f, 687.0f);
        juce::Path outline;
        ga.createPath(outline);
        g.setColour(pal::kSilkBlue.withAlpha(0.18f));
        g.fillPath(outline);
        g.setColour(pal::kSilkBlue.brighter(0.18f));
        g.strokePath(outline, juce::PathStrokeType(0.95f));
    }
    g.setColour(pal::kSilkWhite);
    g.setFont(res_.condensedBold(15.0f));
    g.drawText("PSS-680", 110, 673, 72, 17, juce::Justification::centredLeft, false);
#endif
    g.setColour(pal::kSilkBlue.withAlpha(0.88f));
    g.setFont(res_.condensedBold(7.8f));
    g.drawText("STEREO  PCM RHYTHM  MIDI  FM VOICE BANK", 24, 694, 168, 12, juce::Justification::centredLeft, false);

    // Apron Group Headers over the 13 Powder-Blue Pads
    g.setColour(pal::kSilkGold);
    g.setFont(res_.condensedBold(10.0f));
    g.drawText("RHYTHM CONTROL", 200, 574, 386, 12, juce::Justification::centred, false);
    g.setColour(pal::kSilkGold.withAlpha(0.45f));
    g.fillRect(200.0f, 586.0f, 386.0f, 1.0f);

    g.setColour(pal::kSilkGold);
    g.drawText("HAND PERCUSSION", 616, 574, 624, 12, juce::Justification::centred, false);
    g.setColour(pal::kSilkGold.withAlpha(0.45f));
    g.fillRect(616.0f, 586.0f, 624.0f, 1.0f);

    // Far-right PERCUSSION SET header + crisp white italic Music STATION brand mark
    g.setColour(pal::kSilkGold);
    g.setFont(res_.condensedBold(9.5f));
    g.drawText("PERCUSSION SET", 1326, 574, 92, 12, juce::Justification::centredRight, false);
    g.setColour(pal::kSilkWhite);
    g.setFont(res_.boldItalic(18.5f));
    g.drawText("Music", 1268, 668, 66, 22, juce::Justification::centredRight, false);
    g.setFont(res_.condensedBold(14.5f));
    g.drawText("STATION", 1338, 671, 78, 19, juce::Justification::centredLeft, false);
}

void Pss680Panel::paintTopUtilityBar(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& s) const {
    g.setColour(pal::kTopBarBg);
    g.fillRect(0.0f, 0.0f, float(kLogicalW), float(kTopBarH));
    g.setColour(pal::kTopBarBorder);
    g.fillRect(0.0f, float(kTopBarH - 1), float(kLogicalW), 1.0f);

    // Left badge
    g.setColour(pal::kYamahaGold);
    g.setFont(res_.displayBrand(11.5f));
    g.drawText("OpenAM-PSS680", 12, 4, 128, 26, juce::Justification::centredLeft, false);

    // Bank selector pill with vector dropdown chevron
    drawTopUtilityPill(g, bankBtnRect_, {}, false, hoveredZoneId_ == "top_bank", pal::kSilkBlue, res_);
    g.setColour(pal::kSilkWhite);
    g.setFont(res_.semiCondensedBold(11.2f));
    g.drawText(proc_.bankName(s.activeBankIdx),
               bankBtnRect_.reduced(7.0f, 0.0f).withTrimmedRight(12.0f).toNearestInt(),
               juce::Justification::centredLeft, true);
    drawChevronIcon(g, { bankBtnRect_.getRight() - 10.0f, bankBtnRect_.getCentreY() }, 6.0f, false, pal::kSilkBlue);

    // Stepper < Patch >
    drawTopUtilityPill(g, { 300.0f, 5.0f, 24.0f, 24.0f }, "<", false, hoveredZoneId_ == "top_prev", pal::kSilkBlue, res_);
    const juce::String patchTxt = ((!injectedMode_ && proc_.isPatchDirty()) ? "* " : "")
                                + juce::String(s.patchDisplayName.empty() ? "00 Synth Brass" : s.patchDisplayName);
    drawTopUtilityPill(g, patchBannerRect_, patchTxt, false, hoveredZoneId_ == "top_browser", pal::kSilkGold, res_);
    drawTopUtilityPill(g, { 522.0f, 5.0f, 24.0f, 24.0f }, ">", false, hoveredZoneId_ == "top_next", pal::kSilkBlue, res_);

    // Compact status / live hover telemetry pill
    const juce::Rectangle<float> stPill(552.0f, 5.0f, 152.0f, 24.0f);
    g.setColour(juce::Colour(0xFF101318));
    g.fillRoundedRectangle(stPill, 4.0f);
    g.setColour(juce::Colour(0xFF282E3A));
    g.drawRoundedRectangle(stPill, 4.0f, 1.0f);
    if (hoverStatusOverride_.isNotEmpty()) {
        g.setColour(pal::kSilkGold);
        g.setFont(res_.mono(10.0f));
        g.drawText(hoverStatusOverride_, stPill.reduced(5.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft, true);
    }
    if (hoverStatusOverride_.isEmpty()) {
        g.setColour(s.romsLoaded ? juce::Colour(0xFF56D996) : pal::kSilkBlue);
        g.fillEllipse(stPill.getX() + 7.0f, stPill.getCentreY() - 3.0f, 6.0f, 6.0f);
        g.setColour(pal::kSilkWhite);
        g.setFont(res_.condensedBold(10.5f));
        g.drawText(s.romsLoaded ? "65C02 HW ROM" : "FM STANDALONE",
                   int(stPill.getX() + 17.0f), int(stPill.getY()), int(stPill.getWidth() - 20.0f), int(stPill.getHeight()),
                   juce::Justification::centredLeft, false);
    }

    // Right studio actions
    drawTopUtilityPill(g, { 710.0f, 5.0f, 74.0f, 24.0f }, "LOAD ROM", s.romsLoaded, hoveredZoneId_ == "top_load_rom", pal::kSilkBlue, res_);
    drawTopUtilityPill(g, { 788.0f, 5.0f, 58.0f, 24.0f }, "IMPORT", false, hoveredZoneId_ == "top_import", pal::kSilkBlue, res_);
    drawTopUtilityPill(g, { 850.0f, 5.0f, 48.0f, 24.0f }, "SAVE", false, hoveredZoneId_ == "top_save", pal::kSilkBlue, res_);
    drawTopUtilityPill(g, { 902.0f, 5.0f, 48.0f, 24.0f }, "DUMP", false, hoveredZoneId_ == "top_dump", pal::kSilkGold, res_);

    const int ab = proc_.abActiveSlot();
    drawTopUtilityPill(g, { 956.0f, 5.0f, 22.0f, 24.0f }, "A", ab == 0, hoveredZoneId_ == "top_ab_a", pal::kSilkGold, res_);
    drawTopUtilityPill(g, { 980.0f, 5.0f, 22.0f, 24.0f }, "B", ab == 1, hoveredZoneId_ == "top_ab_b", pal::kSilkGold, res_);
    drawTopUtilityPill(g, { 1004.0f, 5.0f, 32.0f, 24.0f }, ab == 0 ? "A>B" : "B>A", false, hoveredZoneId_ == "top_ab_cpy", pal::kSilkGold, res_);

    const juce::Rectangle<float> undoR(1042.0f, 5.0f, 26.0f, 24.0f);
    const juce::Rectangle<float> redoR(1070.0f, 5.0f, 28.0f, 24.0f);
    drawTopUtilityPill(g, undoR, {}, proc_.canUndo(), hoveredZoneId_ == "top_undo", pal::kSilkBlue, res_);
    drawTopUtilityPill(g, redoR, {}, proc_.canRedo(), hoveredZoneId_ == "top_redo", pal::kSilkBlue, res_);
    drawUndoRedoIcon(g, undoR, false, proc_.canUndo() ? juce::Colours::white : pal::kSilkMuted);
    drawUndoRedoIcon(g, redoR, true,  proc_.canRedo() ? juce::Colours::white : pal::kSilkMuted);

    drawTopUtilityPill(g, editorToggleRect_, {}, expanded_, hoveredZoneId_ == "top_editor", pal::kSilkGold, res_);
    g.setColour(expanded_ ? juce::Colours::white : pal::kSilkWhite);
    g.setFont(res_.semiCondensedBold(11.5f));
    g.drawText("EDITOR", editorToggleRect_.reduced(8.0f, 0.0f).withTrimmedRight(12.0f).toNearestInt(),
               juce::Justification::centredLeft, false);
    drawChevronIcon(g, { editorToggleRect_.getRight() - 12.0f, editorToggleRect_.getCentreY() },
                    6.2f, expanded_, expanded_ ? pal::kSilkGold : pal::kSilkWhite);
    drawTopUtilityPill(g, { 1194.0f, 5.0f, 68.0f, 24.0f }, "SETTINGS", false, hoveredZoneId_ == "top_settings", pal::kSilkBlue, res_);
    drawTopUtilityPill(g, { 1268.0f, 5.0f, 56.0f, 24.0f }, "PANIC", false, hoveredZoneId_ == "top_panic", pal::kCapCoral, res_);

    // Compact 12-segment stereo LED bar meter
    g.setColour(juce::Colour(0xFF0C0E12));
    g.fillRoundedRectangle(meterRect_, 3.0f);
    g.setColour(juce::Colour(0xFF2B313E));
    g.drawRoundedRectangle(meterRect_, 3.0f, 1.0f);
    const float barW = meterRect_.getWidth() - 10.0f;
    constexpr int kSegs = 12;
    const float segGap = 1.6f;
    const float segW = (barW - float(kSegs - 1) * segGap) / float(kSegs);
    auto drawBar = [&](float y, float pk) {
        const float n = std::clamp(pk, 0.0f, 1.0f);
        for (int i = 0; i < kSegs; ++i) {
            const float thresh = float(i + 1) / float(kSegs);
            const bool lit = (n >= thresh - 0.05f && n > 0.01f);
            const float sx = meterRect_.getX() + 5.0f + float(i) * (segW + segGap);
            const juce::Colour col = (i >= 10) ? pal::kCapCoral : (i >= 8) ? pal::kSilkGold : juce::Colour(0xFF4CD384);
            g.setColour(lit ? col : juce::Colour(0xFF1A1F28));
            g.fillRoundedRectangle(sx, y, segW, 5.0f, 1.0f);
        }
    };
    drawBar(meterRect_.getY() + 4.0f, s.panel.peakL);
    drawBar(meterRect_.getY() + 12.0f, s.panel.peakR);
}

void Pss680Panel::paintDisplayWindow(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& s) const {
    const auto r = displayWindowRect_;
    // Deep recessed charcoal bezel
    g.setColour(juce::Colour(0xFF08090C));
    g.fillRoundedRectangle(r.expanded(2.5f), 5.0f);
    g.setColour(juce::Colour(0x32FFFFFF));
    g.drawRoundedRectangle(r.expanded(2.8f), 5.5f, 1.0f);

    // Smoked dark-crimson acrylic interior (clipped cleanly so 3-tier red optical bloom stays in-cavity)
    juce::ColourGradient glass(
        juce::Colour(0xFF1B0609), r.getX(), r.getY(),
        juce::Colour(0xFF0E0204), r.getRight(), r.getBottom(), false);
    g.setGradientFill(glass);
    g.fillRoundedRectangle(r, 3.5f);

    {
        juce::Graphics::ScopedSaveState clipGlass(g);
        juce::Path glassPath;
        glassPath.addRoundedRectangle(r, 3.5f);
        g.reduceClipRegion(glassPath);

        // Top-left headers inside smoked acrylic window
        g.setColour(pal::kSilkWhite.withAlpha(0.80f));
        g.setFont(res_.condensedBold(7.5f));
        g.drawText("VOICE / STYLE", int(r.getX() + 6.0f), int(r.getY() + 4.0f), 74, 10, juce::Justification::centred, false);
        g.drawText("TEMPO / PARAM & VALUE", int(r.getX() + 82.0f), int(r.getY() + 4.0f), 104, 10, juce::Justification::centred, false);

        // Left 2-digit slanted 7-segment LEDs (dispRegs[1] tens, dispRegs[0] ones)
        const float digY = r.getY() + 18.0f;
        const float digW = 28.0f;
        const float digH = 46.0f;
        draw7SegDigitWithBloom(g, { r.getX() + 14.0f, digY, digW, digH }, s.panel.dispRegs[1] & 0x7Fu, true);
        draw7SegDigitWithBloom(g, { r.getX() + 46.0f, digY, digW, digH }, s.panel.dispRegs[0] & 0x7Fu, true);

        // Subtle vertical divider inside window
        g.setColour(juce::Colour(0x30FFFFFF));
        g.drawVerticalLine(int(r.getX() + 82.0f), r.getY() + 15.0f, r.getBottom() - 15.0f);

        // Right 3-digit slanted 7-segment LEDs (dispRegs[6] hundreds, [5] tens, [4] ones)
        draw7SegDigitWithBloom(g, { r.getX() + 90.0f,  digY, digW, digH }, s.panel.dispRegs[6] & 0x7Fu, true);
        draw7SegDigitWithBloom(g, { r.getX() + 122.0f, digY, digW, digH }, s.panel.dispRegs[5] & 0x7Fu, true);
        draw7SegDigitWithBloom(g, { r.getX() + 154.0f, digY, digW, digH }, s.panel.dispRegs[4] & 0x7Fu, true);

        // Authentic 5 built-in GaAsP RED decimal/mode/beat dots along bottom of digits
        const float dotY = r.getY() + 70.0f;
        drawRedDecimalDot(g, { r.getX() + 36.0f,  dotY }, 2.6f, s.panel.voiceModeLed);
        drawRedDecimalDot(g, { r.getX() + 68.0f,  dotY }, 2.6f, s.panel.styleModeLed);
        drawRedDecimalDot(g, { r.getX() + 114.0f, dotY }, 2.6f, s.panel.synthDotLed);
        drawRedDecimalDot(g, { r.getX() + 146.0f, dotY }, 2.6f, s.panel.beatRedLed);
        drawRedDecimalDot(g, { r.getX() + 178.0f, dotY }, 2.6f, s.panel.beatGreenLed);

        // Crisp bottom micro captions under red dots + authentic elbow leader ticks
        g.setColour(pal::kSilkWhite.withAlpha(0.32f));
        g.drawVerticalLine(int(r.getX() + 36.0f), dotY + 4.0f, r.getY() + 78.0f);
        g.drawVerticalLine(int(r.getX() + 68.0f), dotY + 4.0f, r.getY() + 78.0f);
        g.drawVerticalLine(int(r.getX() + 114.0f), dotY + 4.0f, r.getY() + 78.0f);
        g.drawLine(r.getX() + 146.0f, dotY + 4.0f, r.getX() + 156.0f, r.getY() + 78.0f, 0.75f);
        g.drawLine(r.getX() + 178.0f, dotY + 4.0f, r.getX() + 168.0f, r.getY() + 78.0f, 0.75f);

        g.setColour(pal::kSilkWhite.withAlpha(0.78f));
        g.setFont(res_.condensedBold(6.8f));
        g.drawText("VOICE", int(r.getX() + 20.0f), int(r.getY() + 79.0f), 32, 9, juce::Justification::centred, false);
        g.drawText("STYLE", int(r.getX() + 52.0f), int(r.getY() + 79.0f), 32, 9, juce::Justification::centred, false);
        g.drawText("PARAM", int(r.getX() + 97.0f), int(r.getY() + 79.0f), 34, 9, juce::Justification::centred, false);
        g.drawText("BEAT",  int(r.getX() + 138.0f), int(r.getY() + 79.0f), 48, 9, juce::Justification::centred, false);

        // Subtle diagonal acrylic studio reflection across top half
        juce::ColourGradient sheen(
            juce::Colour(0x16FFFFFF), r.getX(), r.getY(),
            juce::Colour(0x00FFFFFF), r.getX() + r.getWidth() * 0.45f, r.getY() + r.getHeight() * 0.55f, false);
        g.setGradientFill(sheen);
        g.fillRoundedRectangle(r.reduced(1.0f), 3.0f);
    }
}

void Pss680Panel::paintUpperDeckDynamic(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& s) const {
    // Active highlight indicator inside Voice / Style top printed tables
    if (s.panel.currentVoice < 100) {
        const float colW = voiceTableRect_.getWidth() / 5.0f;
        const float rowH = (voiceTableRect_.getHeight() - 15.0f) / 20.0f;
        const int col = s.panel.currentVoice / 20;
        const int row = s.panel.currentVoice % 20;
        g.setColour(pal::kSilkGold.withAlpha(0.24f));
        g.fillRoundedRectangle(voiceTableRect_.getX() + float(col) * colW,
                               voiceTableRect_.getY() + 14.0f + float(row) * rowH, colW - 1.0f, rowH, 1.5f);
    }
    if (s.panel.currentStyle < 100) {
        const float colW = styleTableRect_.getWidth() / 5.0f;
        const float rowH = (styleTableRect_.getHeight() - 15.0f) / 20.0f;
        const int col = s.panel.currentStyle / 20;
        const int row = s.panel.currentStyle % 20;
        g.setColour(pal::kSilkBlue.withAlpha(0.22f));
        g.fillRoundedRectangle(styleTableRect_.getX() + float(col) * colW,
                               styleTableRect_.getY() + 14.0f + float(row) * rowH, colW - 1.0f, rowH, 1.5f);
    }

    // 1. Vertical POWER & VOLUME sliders
    drawVerticalSlider(g, powerSliderRect_, 1.0f, pal::kCapCoral, hoveredZoneId_ == "power_sw");
    const float volNorm = std::clamp(proc_.uiGetParamValue(pss680::ParamId::MasterVolume) / 1.5f, 0.0f, 1.0f);
    drawVerticalSlider(g, volumeSliderRect_, volNorm, pal::kSilkWhite, hoveredVolume_ || draggingVolume_);

    // 2. AUTO ACCOMPANIMENT buttons + 7 red bloom LEDs
    static constexpr const char* kAccLbls[3] = { "NORMAL", "SINGLE", "FINGER" };
    const bool accLeds[3] = {
        (s.panel.seqLeds & 0x20u) != 0,
        (s.panel.seqLeds & 0x80u) != 0,
        (s.panel.seqLeds & 0x40u) != 0
    };
    for (int i = 0; i < 3; ++i) {
        const auto r = accompModeRects_[size_t(i)];
        const std::string id = (i == 0) ? "acc_norm" : (i == 1) ? "acc_sngl" : "acc_fngr";
        drawElastomerButton(g, r, pal::kCapGrey, pressedZoneId_ == id, hoveredZoneId_ == id);
        drawRedBloomLed(g, { r.getX() + 6.0f, r.getY() - 5.5f }, 2.6f, accLeds[i]);
        g.setColour(pal::kSilkWhite);
        g.setFont(res_.condensedBold(7.2f));
        g.drawText(kAccLbls[i], int(r.getX() + 11.0f), int(r.getY() - 10.5f), int(r.getWidth() - 10.0f), 9,
                   juce::Justification::centredLeft, false);
    }

    static constexpr const char* kOrchLbls[4] = { "BASS", "RHYTHM", "CHORD", "ORCH" };
    const bool orchLeds[4] = {
        (s.panel.bankLeds & 0x40u) != 0, (s.panel.bankLeds & 0x80u) != 0,
        (s.panel.effectLeds & 0x40u) != 0, (s.panel.effectLeds & 0x80u) != 0
    };
    for (int i = 0; i < 4; ++i) {
        const auto r = orchBtnRects_[size_t(i)];
        const std::string id = "orch_" + std::to_string(i);
        drawElastomerButton(g, r, pal::kCapGrey, pressedZoneId_ == id, hoveredZoneId_ == id);
        drawRedBloomLed(g, { r.getX() + 6.0f, r.getY() - 5.0f }, 2.4f, orchLeds[i]);
        g.setColour(pal::kSilkWhite);
        g.setFont(res_.condensedBold(7.0f));
        g.drawText(kOrchLbls[i], int(r.getX() + 11.0f), int(r.getY() - 9.5f), int(r.getWidth() - 10.0f), 9,
                   juce::Justification::centredLeft, false);
    }

    // 3. SONG MEMORY (CHORD 1..5, MELODY 1..5 + coral-red RECORD)
    g.setColour(pal::kSilkMuted);
    g.setFont(res_.condensedBold(7.2f));
    g.drawText("CHORD",  416, 215, 38, 9, juce::Justification::centred, false);
    g.drawText("MELODY", 462, 215, 38, 9, juce::Justification::centred, false);
    g.drawText("REC",    504, 215, 30, 9, juce::Justification::centred, false);
    for (int i = 0; i < 5; ++i) {
        const float by = 228.0f + float(i) * 24.5f;
        const juce::Rectangle<float> cR(418.0f, by, 34.0f, 15.0f);
        const juce::Rectangle<float> mR(464.0f, by, 34.0f, 15.0f);
        drawElastomerButton(g, cR, pal::kCapGrey, pressedZoneId_ == ("sm_chord_" + std::to_string(i)), hoveredZoneId_ == ("sm_chord_" + std::to_string(i)));
        drawElastomerButton(g, mR, pal::kCapGrey, pressedZoneId_ == ("sm_mel_" + std::to_string(i)), hoveredZoneId_ == ("sm_mel_" + std::to_string(i)));
        drawRedBloomLed(g, { cR.getX() - 4.5f, cR.getCentreY() }, 2.3f, false);
        drawRedBloomLed(g, { mR.getX() - 4.5f, mR.getCentreY() }, 2.3f, false);
        g.setColour(juce::Colour(0xFF1A1D24));
        g.setFont(res_.condensedBold(9.0f));
        g.drawText(juce::String(i + 1), cR.toNearestInt(), juce::Justification::centred, false);
        g.drawText(juce::String(i + 1), mR.toNearestInt(), juce::Justification::centred, false);
    }
    drawElastomerButton(g, { 506.0f, 228.0f, 26.0f, 22.0f }, pal::kCapCoral, pressedZoneId_ == "sm_rec", hoveredZoneId_ == "sm_rec");
    drawRedBloomLed(g, { 519.0f, 258.0f }, 2.6f, false);

    // 4. EFFECT (6 vertical/side light-grey buttons + 6 live red bloom LEDs)
    static constexpr const char* kEffShort[6] = { "VIBRATO", "SUSTAIN", "REVERB", "PORTA", "CHORUS", "DUET" };
    for (int i = 0; i < 6; ++i) {
        const auto r = effectBtnRects_[size_t(i)];
        const std::string id = "fx_" + std::to_string(i);
        const bool lit = (s.panel.effectLeds & (1u << i)) != 0 || (i == 4 && s.panel.stereoChorusHw);
        drawElastomerButton(g, r, pal::kCapGrey, pressedZoneId_ == id, hoveredZoneId_ == id);
        drawRedBloomLed(g, { r.getX() + 5.0f, r.getY() - 4.8f }, 2.4f, lit);
        g.setColour(pal::kSilkWhite);
        g.setFont(res_.condensedBold(6.9f));
        g.drawText(kEffShort[i], int(r.getX() + 10.0f), int(r.getY() - 9.2f), 46, 9,
                   juce::Justification::centredLeft, false);
    }

    // 5. Recessed Smoked Red-Acrylic Display Window + VALUE - / +
    paintDisplayWindow(g, s);
    drawElastomerButton(g, { 696.0f, 318.0f, 34.0f, 22.0f }, pal::kCapDark, pressedZoneId_ == "val_minus", hoveredZoneId_ == "val_minus");
    drawElastomerButton(g, { 754.0f, 318.0f, 34.0f, 22.0f }, pal::kCapDark, pressedZoneId_ == "val_plus", hoveredZoneId_ == "val_plus");
    g.setColour(pal::kSilkWhite);
    g.setFont(res_.condensedBold(14.0f));
    g.drawText("-", 696, 318, 34, 22, juce::Justification::centred, false);
    g.drawText("+", 754, 318, 34, 22, juce::Justification::centred, false);

    // 6. VOICE / STYLE SELECT (powder-blue VOICE/STYLE + 0 under VOICE + 1..9)
    drawElastomerButton(g, { 850.0f, 224.0f, 42.0f, 20.0f }, pal::kCapBlue, pressedZoneId_ == "sel_voice", hoveredZoneId_ == "sel_voice");
    drawElastomerButton(g, { 898.0f, 224.0f, 42.0f, 20.0f }, pal::kCapBlue, pressedZoneId_ == "sel_style", hoveredZoneId_ == "sel_style");
    g.setColour(juce::Colour(0xFF10131A));
    g.setFont(res_.condensedBold(8.5f));
    g.drawText("VOICE", 850, 224, 42, 20, juce::Justification::centred, false);
    g.drawText("STYLE", 898, 224, 42, 20, juce::Justification::centred, false);

    auto drawKeypadBtn = [&](juce::Rectangle<float> r, int d) {
        const std::string id = "kp_" + std::to_string(d);
        drawElastomerButton(g, r, pal::kCapGrey, pressedZoneId_ == id, hoveredZoneId_ == id);
        g.setColour(pal::kSilkBlue);
        g.setFont(res_.condensedBold(8.0f));
        g.drawText(juce::String(d), int(r.getX()), int(r.getY() - 9.0f), int(r.getWidth()), 9,
                   juce::Justification::centred, false);
    };
    drawKeypadBtn({ 850.0f, 256.0f, 26.0f, 16.0f }, 0);
    for (int d = 1; d <= 9; ++d) {
        const int row = (d - 1) / 3;
        const int col = (d - 1) % 3;
        drawKeypadBtn({ 850.0f + float(col) * 32.0f, 282.0f + float(row) * 24.0f, 26.0f, 16.0f }, d);
    }

    // 7. DIGITAL SYNTHESIZER (BANK 1..5 + coral STORE + 6 dark FM buttons w/ coral index boxes)
    for (int b = 0; b < 5; ++b) {
        const auto r = bankLedBtnRects_[size_t(b)];
        const std::string id = "bank_" + std::to_string(b + 1);
        const bool lit = (s.panel.bankLeds & (1u << b)) != 0;
        drawElastomerButton(g, r, pal::kCapGrey, pressedZoneId_ == id, hoveredZoneId_ == id);
        drawRedBloomLed(g, { r.getX() - 4.5f, r.getCentreY() }, 2.4f, lit);
        g.setColour(juce::Colour(0xFF1A1D24));
        g.setFont(res_.condensedBold(8.5f));
        g.drawText("B" + juce::String(b + 1), r.toNearestInt(), juce::Justification::centred, false);
    }
    drawElastomerButton(g, { 1004.0f, 224.0f, 38.0f, 20.0f }, pal::kCapCoral,
                        pressedZoneId_ == "synth_store", hoveredZoneId_ == "synth_store");
    g.setColour(juce::Colours::white);
    g.setFont(res_.condensedBold(8.2f));
    g.drawText("STORE", 1004, 224, 38, 20, juce::Justification::centred, false);

    static constexpr const char* kSynLbls[6] = { "ATTACK", "DECAY", "FREQ", "F.B. LVL", "MOD LVL", "TOT LVL" };
    static constexpr const char* kSynIdx[6]  = { "01", "23", "45", "6", "7", "8" };
    for (int v = 0; v < 6; ++v) {
        const auto r = synthBtnRects_[size_t(v)];
        const std::string id = "synth_btn_" + std::to_string(v);
        drawElastomerButton(g, r, pal::kCapDark, pressedZoneId_ == id, hoveredZoneId_ == id);
        g.setColour(pal::kSilkWhite);
        g.setFont(res_.condensedBold(6.8f));
        g.drawText(kSynLbls[v], int(r.getX() - 2.0f), int(r.getY() - 9.5f), int(r.getWidth() + 4.0f), 9,
                   juce::Justification::centred, false);
        drawRedIndexBadge(g, { r.getCentreX() - 8.5f, r.getCentreY() - 5.5f, 17.0f, 11.0f }, kSynIdx[v], res_);
    }

    // 8. PARAMETER CHANGE + Golden-Yellow DEMO + MIDI ([c], [d], [E])
    static constexpr const char* kFuncLbls[7] = { "TEMPO", "MEL VOL", "TRANSP", "TUNING", "MIDI MD", "RX FILT", "TX/DUMP" };
    static constexpr const char* kFuncIdx[7]  = { "T", "b", "9", "a", "c", "d", "E" };
    for (int f = 0; f < 7; ++f) {
        const auto r = funcBtnRects_[size_t(f)];
        const std::string id = "func_" + std::to_string(f);
        drawElastomerButton(g, r, pal::kCapDark, pressedZoneId_ == id, hoveredZoneId_ == id);
        g.setColour(pal::kSilkWhite);
        g.setFont(res_.condensedBold(6.8f));
        g.drawText(kFuncLbls[f], int(r.getX() - 2.0f), int(r.getY() - 9.5f), int(r.getWidth() + 4.0f), 9,
                   juce::Justification::centred, false);
        if (f > 0)
            drawRedIndexBadge(g, { r.getCentreX() - 7.5f, r.getCentreY() - 5.5f, 15.0f, 11.0f }, kFuncIdx[f], res_);
    }

    drawElastomerButton(g, { 1172.0f, 222.0f, 46.0f, 20.0f }, pal::kCapYellow,
                        pressedZoneId_ == "demo_btn", hoveredZoneId_ == "demo_btn");
    g.setColour(juce::Colour(0xFF1A1812));
    g.setFont(res_.condensedBold(9.0f));
    g.drawText("DEMO", 1172, 222, 46, 20, juce::Justification::centred, false);
}

void Pss680Panel::paintWheels(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& s) const {
    const float pbNorm = std::clamp(0.5f + s.pitchBend * 0.5f, 0.0f, 1.0f);
    const float modNorm = std::clamp(s.modWheel, 0.0f, 1.0f);
    drawSerratedWheel(g, pitchWheelRect_, pbNorm, true, pal::kSilkWhite, hoveredPitch_ || draggingPitch_);
    drawSerratedWheel(g, modWheelRect_, modNorm, false, pal::kSilkBlue, hoveredMod_ || draggingMod_);
}

void Pss680Panel::paintKeybed(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& s) const {
    const auto r = keyboardRect_;
    g.setColour(juce::Colour(0xFF0A0C0F));
    g.fillRect(r.expanded(2.0f, 1.0f));

    const float whiteW = r.getWidth() / 36.0f;
    const float blackW = whiteW * 0.62f;
    const float blackH = r.getHeight() * 0.60f;

    // 1. Sculpted 36 neutral-white keys
    int wIdx = 0;
    for (int k = 0; k < 61; ++k) {
        if (isBlackSemi(k % 12))
            continue;
        const bool down = s.keysDown[size_t(k)];
        const juce::Rectangle<float> kr(r.getX() + float(wIdx) * whiteW + 0.6f, r.getY(),
                                        whiteW - 1.2f, r.getHeight() - (down ? 1.0f : 4.0f));
        juce::ColourGradient kg(
            down ? juce::Colour(0xFFD5E2F5) : pal::kKeyWhiteTop, kr.getX(), kr.getY(),
            down ? juce::Colour(0xFFB3C9E6) : pal::kKeyWhiteBot, kr.getX(), kr.getBottom(), false);
        g.setGradientFill(kg);
        g.fillRoundedRectangle(kr, 2.2f);

        // Front skirt thickness under unpressed key
        if (!down) {
            g.setColour(juce::Colour(0xFFAEB5C0));
            g.fillRect(kr.getX() + 0.5f, kr.getBottom() - 2.0f, kr.getWidth() - 1.0f, 4.5f);
        }
        // Recessed top-edge overhang cast shadow under matte-charcoal lip
        juce::ColourGradient lipSh(juce::Colour(0x76000000), kr.getX(), kr.getY(),
                                   juce::Colour(0x00000000), kr.getX(), kr.getY() + 8.5f, false);
        g.setGradientFill(lipSh);
        g.fillRect(kr.getX(), kr.getY(), kr.getWidth(), 8.5f);

        // Subtle translucent active-key lip indicator (never neon blocks)
        if (down) {
            g.setColour((k <= 18 ? pal::kSilkGold : pal::kSilkBlue).withAlpha(0.70f));
            g.fillRoundedRectangle(kr.getX() + 3.0f, kr.getBottom() - 9.0f, kr.getWidth() - 6.0f, 4.0f, 1.5f);
        }

        // Subtle key divider hairline
        g.setColour(juce::Colour(0x36000000));
        g.drawRect(kr, 0.7f);
        ++wIdx;
    }

    // 2. 25 staggered glossy jet-black sharps (SHIFT[12])
    for (int k = 0; k < 61; ++k) {
        const int semi = k % 12;
        if (!isBlackSemi(semi))
            continue;
        const bool down = s.keysDown[size_t(k)];
        const int prevW = whiteKeyCountBefore(k);
        const float cx = r.getX() + float(prevW) * whiteW + kBlackShift[semi] * blackW;
        const juce::Rectangle<float> br(cx - blackW * 0.5f, r.getY(), blackW, blackH - (down ? 1.5f : 0.0f));

        // Grounded cast shadow to down-right onto white keys
        g.setColour(juce::Colour(0x66000000));
        g.fillRoundedRectangle(br.translated(2.2f, 3.0f), 2.0f);

        juce::ColourGradient bg(
            down ? juce::Colour(0xFF34455E) : pal::kKeyBlackTop, br.getX(), br.getY(),
            down ? juce::Colour(0xFF1B2738) : pal::kKeyBlackBot, br.getRight(), br.getBottom(), false);
        g.setGradientFill(bg);
        g.fillRoundedRectangle(br, 2.0f);

        // Glossy top facet highlight & sculpted beveled front nose
        const auto facet = br.reduced(2.2f, 3.0f).withTrimmedBottom(8.0f);
        g.setColour(juce::Colour(down ? 0x26FFFFFF : 0x38FFFFFF));
        g.fillRoundedRectangle(facet, 1.2f);
        g.setColour(juce::Colour(down ? 0x24FFFFFF : 0x42FFFFFF));
        g.fillRect(br.getX() + 2.0f, br.getBottom() - 8.0f, br.getWidth() - 4.0f, 1.3f);
        if (down) {
            g.setColour((k <= 18 ? pal::kSilkGold : pal::kSilkBlue).withAlpha(0.85f));
            g.fillRoundedRectangle(br.getX() + 3.0f, br.getBottom() - 6.0f, br.getWidth() - 6.0f, 3.0f, 1.0f);
        }
    }
}

void Pss680Panel::paintLowerPadApron(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& s) const {
    // Far-Left CUSTOM DRUMMER buttons + 2 red bloom LEDs
    drawElastomerButton(g, { 28.0f, 594.0f, 62.0f, 22.0f }, pal::kCapBlue,
                        pressedZoneId_ == "cd_prog", hoveredZoneId_ == "cd_prog");
    drawElastomerButton(g, { 102.0f, 594.0f, 62.0f, 22.0f }, pal::kCapGrey,
                        pressedZoneId_ == "cd_play", hoveredZoneId_ == "cd_play");
    drawRedBloomLed(g, { 35.0f, 626.0f }, 2.6f, false);
    drawRedBloomLed(g, { 109.0f, 626.0f }, 2.6f, false);
    g.setColour(juce::Colour(0xFF101318));
    g.setFont(res_.condensedBold(8.0f));
    g.drawText("PROG/END", 28, 594, 62, 22, juce::Justification::centred, false);
    g.drawText("PLAY",     102, 594, 62, 22, juce::Justification::centred, false);

    // 5 Left RHYTHM CONTROL uniformly powder-blue square rubber pads
    static constexpr const char* kRhyLabels[5] = {
        "START / STOP", "SYNCHRO", "INTRO / FILL 1", "INTRO / FILL 2", "INTRO / FILL 3"
    };
    static constexpr const char* kRhyIds[5] = {
        "rhy_start", "rhy_sync", "rhy_fill1", "rhy_fill2", "rhy_fill3"
    };
    for (int i = 0; i < 5; ++i) {
        const auto pr = rhythmPadRects_[size_t(i)];
        const bool isAct = (i == 0 && s.panel.rhythmPlaying) || (i == 1 && s.panel.synchroLed);
        const juce::Colour dotCol = (i < 2) ? pal::kCapCoral : pal::kSilkWhite;
        drawPowderBluePad(g, pr, pressedZoneId_ == kRhyIds[i], hoveredZoneId_ == kRhyIds[i],
                          isAct ? 0.55f : 0.0f, true, dotCol);
        g.setColour(pal::kSilkWhite);
        g.setFont(res_.condensedBold(8.2f));
        g.drawText(kRhyLabels[i], int(pr.getX() - 4.0f), int(pr.getBottom() + 5.0f),
                   int(pr.getWidth() + 8.0f), 12, juce::Justification::centred, false);
    }

    // 8 Right HAND PERCUSSION uniformly powder-blue square rubber pads + active Set legend
    const int activeSet = std::clamp(int(s.panel.drumPadSet), 0, 3);
    for (int p = 0; p < 8; ++p) {
        const auto pr = handPercPadRects_[size_t(p)];
        drawPowderBluePad(g, pr, pressedDrumPad_ == p, hoveredDrumPad_ == p,
                          s.padGlow[size_t(p)], false, pal::kSilkWhite);

        // Pad index top-left corner subtle embossed numeral
        g.setColour(juce::Colour(0xFF1A304E).withAlpha(0.75f));
        g.setFont(res_.condensedBold(9.5f));
        g.drawText(juce::String(p + 1), int(pr.getX() + 5.0f), int(pr.getY() + 3.5f), 14, 11,
                   juce::Justification::centredLeft, false);

        // Minimalist 1988 Yamaha PortaSound percussion pictogram centered on pad cushion
        const juce::Rectangle<float> iconBox(pr.getCentreX() - 16.0f, pr.getY() + 12.0f, 32.0f, 26.0f);
        drawDrumPictogram(g, iconBox, activeSet, p, juce::Colour(0xFF16253C).withAlpha(0.78f));

        // Active Set short instrument legend cleanly printed inside bottom cushion & full name beneath pad
        g.setColour(juce::Colour(0xFF152640));
        g.setFont(res_.condensedBold(9.0f));
        g.drawText(pss680::drumPadShortName(activeSet, p), int(pr.getX() + 3.0f), int(pr.getBottom() - 17.5f),
                   int(pr.getWidth() - 6.0f), 13, juce::Justification::centred, false);

        // 4-set compact legend directly below each pad, highlighting active Set A/B/C/D
        g.setColour((activeSet == 1 || activeSet == 2) ? pal::kSilkBlue : pal::kSilkWhite);
        g.setFont(res_.condensedBold(8.2f));
        g.drawText(pss680::drumPadName(activeSet, p), int(pr.getX() - 4.0f), int(pr.getBottom() + 5.0f),
                   int(pr.getWidth() + 8.0f), 12, juce::Justification::centred, true);

        // Subtle 4-dot set position strip showing Sets A..D at a glance
        for (int row = 0; row < 4; ++row) {
            const float dx = pr.getCentreX() - 13.0f + float(row) * 8.5f;
            const float dy = pr.getBottom() + 21.0f;
            const bool isRow = (row == activeSet);
            g.setColour(isRow ? pal::kSilkGold : juce::Colour(0xFF414957));
            g.fillRoundedRectangle(dx, dy, 5.5f, 3.0f, 1.0f);
        }
    }

    // Far-Right PERCUSSION SET A / B / C / D + SYNCHRO BREAK
    static constexpr const char* kSetLetters[4] = { "SET A", "SET B", "SET C", "SET D" };
    for (int st = 0; st < 4; ++st) {
        const auto r = percSetRects_[size_t(st)];
        const std::string id = "perc_set_" + std::to_string(st);
        const bool sel = (activeSet == st);
        const juce::Colour col = (st == 1 || st == 2) ? pal::kCapBlue : pal::kCapGrey;
        drawElastomerButton(g, r, sel ? col.brighter(0.18f) : col, pressedZoneId_ == id, hoveredZoneId_ == id, 2.0f);
        if (sel)
            drawRedBloomLed(g, { r.getX() - 5.5f, r.getCentreY() }, 2.3f, true);
        g.setColour(juce::Colour(0xFF10141C));
        g.setFont(res_.condensedBold(8.2f));
        g.drawText(kSetLetters[st], r.toNearestInt(), juce::Justification::centred, false);
    }

    const juce::Rectangle<float> sbRect(1272.0f, 626.0f, 58.0f, 24.0f);
    drawElastomerButton(g, sbRect, pal::kCapGrey, pressedZoneId_ == "synchro_brk", hoveredZoneId_ == "synchro_brk");
    drawRedBloomLed(g, { sbRect.getCentreX(), sbRect.getY() - 6.0f }, 2.6f, s.panel.synchroLed);
    g.setColour(juce::Colour(0xFF141820));
    g.setFont(res_.condensedBold(7.8f));
    g.drawText("SYNC BRK", sbRect.toNearestInt(), juce::Justification::centred, false);
}

void Pss680Panel::paint(juce::Graphics& g) {
    const auto& s = injectedMode_ ? injectedSnap_ : snap_;

    // Effective physical scale accounts for both HiDPI backing and headless 2x software renders
    const float physScale = std::max(g.getInternalContext().getPhysicalPixelScaleFactor(),
                                     float(getWidth()) / float(kLogicalW));
    ensureStaticBackground(physScale);

    const float sx = float(getWidth()) / float(kLogicalW);
    const float sy = float(getHeight()) / float(logicalHeight());
    g.addTransform(juce::AffineTransform::scale(sx, sy));

    g.drawImage(staticBg_, juce::Rectangle<float>(0.0f, 0.0f, float(kLogicalW), float(logicalHeight())));

    paintTopUtilityBar(g, s);
    paintUpperDeckDynamic(g, s);
    paintWheels(g, s);
    paintKeybed(g, s);
    paintLowerPadApron(g, s);

    if (expanded_)
        editorDeck_.paint(g, s);
}

int Pss680Panel::hitTestKeyboard(juce::Point<float> pt) const {
    if (!keyboardRect_.contains(pt))
        return -1;
    const float whiteW = keyboardRect_.getWidth() / 36.0f;
    const float blackW = whiteW * 0.62f;
    const float blackH = keyboardRect_.getHeight() * 0.60f;

    // Check staggered black keys first (front layer)
    if (pt.y <= keyboardRect_.getY() + blackH) {
        for (int k = 0; k < 61; ++k) {
            const int semi = k % 12;
            if (!isBlackSemi(semi))
                continue;
            const int prevW = whiteKeyCountBefore(k);
            const float cx = keyboardRect_.getX() + float(prevW) * whiteW + kBlackShift[semi] * blackW;
            const juce::Rectangle<float> br(cx - blackW * 0.5f, keyboardRect_.getY(), blackW, blackH);
            if (br.contains(pt))
                return k;
        }
    }

    // White keys
    const int wi = std::clamp(int((pt.x - keyboardRect_.getX()) / whiteW), 0, 35);
    int cur = 0;
    for (int k = 0; k < 61; ++k) {
        if (isBlackSemi(k % 12))
            continue;
        if (cur == wi)
            return k;
        ++cur;
    }
    return -1;
}

int Pss680Panel::computeKeyVelocity(float logicalY) const noexcept {
    const float norm = std::clamp((logicalY - keyboardRect_.getY()) / std::max(1.0f, keyboardRect_.getHeight()), 0.0f, 1.0f);
    return std::clamp(int(std::lround(44.0f + norm * 83.0f)), 44, 127);
}

void Pss680Panel::showBankPopupMenu() {
    juce::PopupMenu menu;
    menu.setLookAndFeel(&popupLaf_);
    const int curBank = proc_.activeBankIndex();
    for (int i = 0; i < proc_.bankCount(); ++i) {
        const int cnt = proc_.bankPatchCount(i);
        const juce::String lbl = juce::String(proc_.bankName(i)) + " (" + juce::String(cnt) + ")";
        menu.addItem(i + 1, lbl, cnt > 0, i == curBank);
    }

    ++openMenuCount_;
    juce::Component::SafePointer<Pss680Panel> safe(this);
    menu.showMenuAsync(
        juce::PopupMenu::Options()
            .withTargetScreenArea(logicalToScreenRect(bankBtnRect_))
            .withDeletionCheck(*this),
        [safe](int choice) {
            if (safe == nullptr)
                return;
            safe->openMenuCount_ = std::max(0, safe->openMenuCount_ - 1);
            if (choice > 0)
                safe->proc_.uiSelectBankAndPatch(choice - 1, 0);
        });
}

void Pss680Panel::showParamContextMenu(pss680::ParamId id, juce::Rectangle<float> logicalAnchor) {
    ++openMenuCount_;
    juce::Component::SafePointer<Pss680Panel> safe(this);
    const auto screenRect = logicalToScreenRect(logicalAnchor);
    proc_.midiCc().showMenu(
        pss680::paramSpec(id).apvtsId, *this, &popupLaf_, screenRect,
        [safe]() {
            if (safe != nullptr)
                safe->openMenuCount_ = std::max(0, safe->openMenuCount_ - 1);
        });
}

void Pss680Panel::mouseDown(const juce::MouseEvent& e) {
    const auto pt = toLogical(e.position);

    // 1. Editor Deck (when expanded)
    if (expanded_ && pt.y >= float(kCollapsedH)) {
        if (editorDeck_.handleMouseDown(pt, e)) {
            triggerRepaint();
            return;
        }
    }

    // 2. Vertical VOLUME slider (supports strict 3-item Right/Alt menu & 1:1 gestures)
    if (volumeSliderRect_.expanded(4.0f).contains(pt)) {
        if (isMenuTrigger(e)) {
            showParamContextMenu(pss680::ParamId::MasterVolume, volumeSliderRect_);
            return;
        }
        draggingVolume_ = true;
        dragLastY_ = pt.y;
        dragAccumVal_ = proc_.uiGetParamValue(pss680::ParamId::MasterVolume);
        proc_.uiBeginParamGesture("master_volume");
        triggerRepaint();
        return;
    }

    // 3. Pitch Bend & Modulation Wheels (never fire on Right/Alt menu trigger)
    if (pitchWheelRect_.expanded(4.0f).contains(pt)) {
        if (isMenuTrigger(e))
            return;
        draggingPitch_ = true;
        dragLastY_ = pt.y;
        dragAccumVal_ = snap_.pitchBend;
        triggerRepaint();
        return;
    }
    if (modWheelRect_.expanded(4.0f).contains(pt)) {
        if (isMenuTrigger(e))
            return;
        draggingMod_ = true;
        dragLastY_ = pt.y;
        dragAccumVal_ = snap_.modWheel;
        triggerRepaint();
        return;
    }

    // 4. 61-Key Keybed (ignore Right/Alt menu trigger)
    if (keyboardRect_.contains(pt)) {
        if (isMenuTrigger(e))
            return;
        const int key = hitTestKeyboard(pt);
        if (key >= 0) {
            heldMouseKey_ = key;
            lastKeyVel_ = computeKeyVelocity(pt.y);
            proc_.uiSetKeyboardKey(key, true, lastKeyVel_);
            triggerRepaint();
        }
        return;
    }

    // 5. 8 Hand Percussion Powder-Blue Pads (Y-axis velocity!)
    for (int p = 0; p < 8; ++p) {
        if (!handPercPadRects_[size_t(p)].contains(pt))
            continue;
        if (isMenuTrigger(e))
            return;
        pressedDrumPad_ = p;
        const auto r = handPercPadRects_[size_t(p)];
        const float vel01 = std::clamp(0.45f + 0.55f * ((pt.y - r.getY()) / std::max(1.0f, r.getHeight())), 0.4f, 1.0f);
        proc_.uiPressDrumPad(p, vel01);
        triggerRepaint();
        return;
    }

    // 6. Clickable top printed 100-Voice and 100-Style tables
    if (!isMenuTrigger(e) && voiceTableRect_.withTrimmedTop(14.0f).contains(pt)) {
        const float colW = voiceTableRect_.getWidth() / 5.0f;
        const float rowH = (voiceTableRect_.getHeight() - 15.0f) / 20.0f;
        const int col = std::clamp(int((pt.x - voiceTableRect_.getX()) / colW), 0, 4);
        const int row = std::clamp(int((pt.y - (voiceTableRect_.getY() + 14.0f)) / rowH), 0, 19);
        proc_.uiSelectVoice(col * 20 + row);
        triggerRepaint();
        return;
    }
    if (!isMenuTrigger(e) && styleTableRect_.withTrimmedTop(14.0f).contains(pt)) {
        const float colW = styleTableRect_.getWidth() / 5.0f;
        const float rowH = (styleTableRect_.getHeight() - 15.0f) / 20.0f;
        const int col = std::clamp(int((pt.x - styleTableRect_.getX()) / colW), 0, 4);
        const int row = std::clamp(int((pt.y - (styleTableRect_.getY() + 14.0f)) / rowH), 0, 19);
        proc_.uiSelectStyle(col * 20 + row);
        triggerRepaint();
        return;
    }

    // 7. Panel & Top Bar HitZones (strict Right-click/Alt-click guard!)
    for (const auto& z : zones_) {
        if (!z.rect.contains(pt))
            continue;
        if (isMenuTrigger(e)) {
            if (z.hasParamMenu)
                showParamContextMenu(z.menuParamId, z.rect);
            return;
        }
        pressedZoneId_ = z.id;
        if (z.isPatchStepBtn) {
            stepHoldDelta_ = z.stepDelta;
            stepHoldTicks_ = 0;
        }
        if (z.onClick)
            z.onClick();
        triggerRepaint();
        return;
    }
}

void Pss680Panel::mouseDrag(const juce::MouseEvent& e) {
    if (isMenuTrigger(e))
        return;
    const auto pt = toLogical(e.position);

    if (expanded_ && editorDeck_.isDragging()) {
        if (editorDeck_.handleMouseDrag(pt, e))
            triggerRepaint();
        return;
    }
    if (draggingVolume_) {
        const float dy = dragLastY_ - pt.y;
        dragLastY_ = pt.y;
        const float scale = e.mods.isShiftDown() ? (0.22f / 110.0f) : (1.0f / 110.0f);
        dragAccumVal_ = std::clamp(dragAccumVal_ + dy * scale * 1.5f, 0.0f, 1.5f);
        proc_.uiSetParamValue(pss680::ParamId::MasterVolume, dragAccumVal_);
        triggerRepaint();
        return;
    }
    if (draggingPitch_) {
        const float dy = dragLastY_ - pt.y;
        dragLastY_ = pt.y;
        const float scale = e.mods.isShiftDown() ? (0.25f / 65.0f) : (1.0f / 65.0f);
        dragAccumVal_ = std::clamp(dragAccumVal_ + dy * scale, -1.0f, 1.0f);
        proc_.uiSetPitchBend(dragAccumVal_);
        snap_.pitchBend = dragAccumVal_;
        triggerRepaint();
        return;
    }
    if (draggingMod_) {
        const float dy = dragLastY_ - pt.y;
        dragLastY_ = pt.y;
        const float scale = e.mods.isShiftDown() ? (0.22f / 110.0f) : (1.0f / 110.0f);
        dragAccumVal_ = std::clamp(dragAccumVal_ + dy * scale, 0.0f, 1.0f);
        proc_.uiSetModWheel(dragAccumVal_);
        snap_.modWheel = dragAccumVal_;
        triggerRepaint();
        return;
    }
    if (heldMouseKey_ >= 0) {
        const int nextKey = hitTestKeyboard(pt);
        if (nextKey != heldMouseKey_) {
            proc_.uiSetKeyboardKey(heldMouseKey_, false, 0);
            heldMouseKey_ = nextKey;
            if (heldMouseKey_ >= 0) {
                lastKeyVel_ = computeKeyVelocity(pt.y);
                proc_.uiSetKeyboardKey(heldMouseKey_, true, lastKeyVel_);
            }
            triggerRepaint();
        }
    }
}

void Pss680Panel::mouseUp(const juce::MouseEvent& e) {
    const auto pt = toLogical(e.position);
    stepHoldDelta_ = 0;
    stepHoldTicks_ = 0;

    if (editorDeck_.handleMouseUp(pt, e))
        triggerRepaint();

    if (draggingVolume_) {
        draggingVolume_ = false;
        proc_.uiEndParamGesture("master_volume");
        triggerRepaint();
    }
    if (draggingPitch_) {
        draggingPitch_ = false;
        proc_.uiSetPitchBend(0.0f);
        snap_.pitchBend = 0.0f;
        triggerRepaint();
    }
    if (draggingMod_) {
        draggingMod_ = false;
        triggerRepaint();
    }
    if (heldMouseKey_ >= 0) {
        proc_.uiSetKeyboardKey(heldMouseKey_, false, 0);
        heldMouseKey_ = -1;
        triggerRepaint();
    }
    if (pressedDrumPad_ >= 0 || !pressedZoneId_.empty()) {
        pressedDrumPad_ = -1;
        pressedZoneId_.clear();
        triggerRepaint();
    }
}

void Pss680Panel::mouseDoubleClick(const juce::MouseEvent& e) {
    if (isMenuTrigger(e))
        return;
    const auto pt = toLogical(e.position);

    if (expanded_ && pt.y >= float(kCollapsedH)) {
        if (editorDeck_.handleMouseDoubleClick(pt, e)) {
            triggerRepaint();
            return;
        }
    }
    if (volumeSliderRect_.expanded(4.0f).contains(pt)) {
        if (draggingVolume_) {
            draggingVolume_ = false;
            proc_.uiSetParamValue(pss680::ParamId::MasterVolume, 0.90f);
            proc_.uiEndParamGesture("master_volume");
            triggerRepaint();
            return;
        }
        proc_.uiBeginParamGesture("master_volume");
        proc_.uiSetParamValue(pss680::ParamId::MasterVolume, 0.90f);
        proc_.uiEndParamGesture("master_volume");
        triggerRepaint();
        return;
    }
    if (pitchWheelRect_.expanded(4.0f).contains(pt)) {
        proc_.uiSetPitchBend(0.0f);
        snap_.pitchBend = 0.0f;
        triggerRepaint();
        return;
    }
    if (modWheelRect_.expanded(4.0f).contains(pt)) {
        proc_.uiSetModWheel(0.0f);
        snap_.modWheel = 0.0f;
        triggerRepaint();
        return;
    }
}

void Pss680Panel::mouseMove(const juce::MouseEvent& e) {
    const auto pt = toLogical(e.position);

    bool changed = false;
    if (expanded_ && pt.y >= float(kCollapsedH)) {
        changed = editorDeck_.handleMouseMove(pt);
    }
    if (!expanded_ || pt.y < float(kCollapsedH)) {
        if (editorDeck_.hoveredSlotIndex() >= 0) {
            editorDeck_.clearHover();
            changed = true;
        }
    }

    const bool nextVol = volumeSliderRect_.expanded(4.0f).contains(pt);
    const bool nextPb  = pitchWheelRect_.expanded(4.0f).contains(pt);
    const bool nextMod = modWheelRect_.expanded(4.0f).contains(pt);

    int nextPad = -1;
    for (int p = 0; p < 8; ++p) {
        if (handPercPadRects_[size_t(p)].contains(pt)) {
            nextPad = p;
            break;
        }
    }

    std::string nextZone;
    for (const auto& z : zones_) {
        if (z.rect.contains(pt)) {
            nextZone = z.id;
            break;
        }
    }

    if (nextVol != hoveredVolume_ || nextPb != hoveredPitch_ || nextMod != hoveredMod_
        || nextPad != hoveredDrumPad_ || nextZone != hoveredZoneId_) {
        hoveredVolume_ = nextVol;
        hoveredPitch_ = nextPb;
        hoveredMod_ = nextMod;
        hoveredDrumPad_ = nextPad;
        hoveredZoneId_ = nextZone;
        changed = true;
    }

    if (changed)
        triggerRepaint();
}

void Pss680Panel::mouseExit(const juce::MouseEvent& /*e*/) {
    bool changed = false;
    if (editorDeck_.hoveredSlotIndex() >= 0) {
        editorDeck_.clearHover();
        changed = true;
    }
    if (hoveredVolume_ || hoveredPitch_ || hoveredMod_ || hoveredDrumPad_ >= 0 || !hoveredZoneId_.empty()) {
        hoveredVolume_ = false;
        hoveredPitch_ = false;
        hoveredMod_ = false;
        hoveredDrumPad_ = -1;
        hoveredZoneId_.clear();
        changed = true;
    }
    if (!hoverStatusOverride_.isEmpty()) {
        hoverStatusOverride_.clear();
        changed = true;
    }
    if (changed)
        triggerRepaint();
}

void Pss680Panel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!scrollWheelEnabled_ || wheel.deltaY == 0.0f)
        return;
    const auto pt = toLogical(e.position);

    // Pitch Bend wheel intentionally ignores mouse scroll (spring-return safety).
    if (pitchWheelRect_.expanded(4.0f).contains(pt))
        return;

    if (modWheelRect_.expanded(4.0f).contains(pt)) {
        const float step = e.mods.isShiftDown() ? 0.01f : 0.05f;
        const float dir = (wheel.deltaY > 0.0f) ? 1.0f : -1.0f;
        const float next = std::clamp(snap_.modWheel + dir * step, 0.0f, 1.0f);
        proc_.uiSetModWheel(next);
        snap_.modWheel = next;
        triggerRepaint();
        return;
    }

    if (volumeSliderRect_.expanded(4.0f).contains(pt)) {
        if (draggingVolume_)
            return;
        const float step = e.mods.isShiftDown() ? 0.01f : 0.05f;
        const float dir = (wheel.deltaY > 0.0f) ? 1.0f : -1.0f;
        const float cur = proc_.uiGetParamValue(pss680::ParamId::MasterVolume);
        proc_.uiBeginParamGesture("master_volume");
        proc_.uiSetParamValue(pss680::ParamId::MasterVolume, std::clamp(cur + dir * step, 0.0f, 1.5f));
        proc_.uiEndParamGesture("master_volume");
        triggerRepaint();
        return;
    }

    if (patchBannerRect_.contains(pt)) {
        proc_.uiStepPatch(wheel.deltaY > 0.0f ? -1 : +1);
        triggerRepaint();
        return;
    }

    if (expanded_ && pt.y >= float(kCollapsedH)) {
        if (editorDeck_.handleMouseWheel(pt, e, wheel, scrollWheelEnabled_))
            triggerRepaint();
    }
}

void Pss680Panel::syncQwertyKeys(const std::function<bool(int)>& isKeyDownPred, juce::ModifierKeys mods) {
    const bool blockNewNotes = mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown();
    bool changed = false;

    for (size_t i = 0; i < kQwertyMap.size(); ++i) {
        const bool downNow = isKeyDownPred(kQwertyMap[i].keyCode);
        const bool wasDown = qwertyKeyActive_[i];
        // Always release a held note even if Cmd/Ctrl/Alt is currently held.
        if (wasDown && !downNow) {
            qwertyKeyActive_[i] = false;
            proc_.uiSetKeyboardKey(kQwertyMap[i].keyIndex0to60, false, 0);
            changed = true;
            continue;
        }
        if (!wasDown && downNow && !blockNewNotes) {
            qwertyKeyActive_[i] = true;
            proc_.uiSetKeyboardKey(kQwertyMap[i].keyIndex0to60, true, 110);
            changed = true;
        }
    }
    if (changed)
        triggerRepaint();
}

bool Pss680Panel::keyPressed(const juce::KeyPress& key) {
    if (key.isKeyCode(juce::KeyPress::escapeKey)) {
        releaseAllPerformanceInputs();
        proc_.uiClearAllKeys();
        return true;
    }
    if (!qwertyEnabled_)
        return false;
    if (key.getModifiers().isCommandDown() || key.getModifiers().isCtrlDown() || key.getModifiers().isAltDown())
        return false;

    const int code = juce::CharacterFunctions::toUpperCase(key.getKeyCode());
    for (size_t i = 0; i < kQwertyMap.size(); ++i) {
        if (kQwertyMap[i].keyCode != code)
            continue;
        if (!qwertyKeyActive_[i]) {
            qwertyKeyActive_[i] = true;
            proc_.uiSetKeyboardKey(kQwertyMap[i].keyIndex0to60, true, 110);
            triggerRepaint();
        }
        return true;
    }
    return false;
}

bool Pss680Panel::keyStateChanged(bool /*isKeyDown*/) {
    if (!qwertyEnabled_)
        return false;
    syncQwertyKeys(
        [](int kc) { return juce::KeyPress::isKeyCurrentlyDown(kc); },
        juce::ModifierKeys::getCurrentModifiersRealtime());
    return false;
}

void Pss680Panel::focusLost(FocusChangeType /*cause*/) {
    releaseAllPerformanceInputs();
}

void Pss680Panel::releaseAllPerformanceInputs() {
    editorDeck_.endActiveGesture();
    if (draggingVolume_) {
        draggingVolume_ = false;
        proc_.uiEndParamGesture("master_volume");
    }
    if (draggingPitch_ || std::abs(snap_.pitchBend) > 1e-4f) {
        draggingPitch_ = false;
        proc_.uiSetPitchBend(0.0f);
        snap_.pitchBend = 0.0f;
    }
    if (heldMouseKey_ >= 0) {
        proc_.uiSetKeyboardKey(heldMouseKey_, false, 0);
        heldMouseKey_ = -1;
    }
    for (size_t i = 0; i < kQwertyMap.size(); ++i) {
        if (!qwertyKeyActive_[i])
            continue;
        qwertyKeyActive_[i] = false;
        proc_.uiSetKeyboardKey(kQwertyMap[i].keyIndex0to60, false, 0);
    }
    stepHoldDelta_ = 0;
    stepHoldTicks_ = 0;
    pressedDrumPad_ = -1;
    pressedZoneId_.clear();
}

uint64_t Pss680Panel::computeVisualFingerprint(const OpenAmPss680Processor::UiSnapshot& s) const noexcept {
    uint64_t h = 14695981039346656037ULL;
    h = hashMix(h, uint64_t(s.romsLoaded ? 1 : 0));
    h = hashMix(h, uint64_t(s.activeBankIdx * 1000 + s.activePatchIdx));
    h = hashMix(h, uint64_t(s.panel.activeFmVoices));
    h = hashMix(h, uint64_t(s.panel.activeDrumChans));
    h = hashMix(h, uint64_t(s.panel.effectLeds) | (uint64_t(s.panel.bankLeds) << 8)
                   | (uint64_t(s.panel.seqLeds) << 16) | (uint64_t(s.panel.drumPadSet) << 24));
    for (uint8_t d : s.panel.dispRegs)
        h = hashMix(h, d);
    h = hashMix(h, uint64_t(std::lround(s.pitchBend * 1000.0f) + 2000));
    h = hashMix(h, uint64_t(std::lround(s.modWheel * 1000.0f)));
    h = hashMix(h, uint64_t(std::lround(s.masterVolume * 1000.0f)));
    h = hashMix(h, uint64_t(std::lround(s.panel.peakL * 200.0f)));
    h = hashMix(h, uint64_t(std::lround(s.panel.peakR * 200.0f)));
    for (size_t i = 0; i < 61; ++i)
        if (s.keysDown[i]) h = hashMix(h, i + 77);
    for (size_t i = 0; i < 8; ++i)
        h = hashMix(h, uint64_t(std::lround(s.padGlow[i] * 100.0f)));
    for (uint8_t b : s.panel.activeVoiceBytes)
        h = hashMix(h, b);
    for (char c : s.patchDisplayName)
        h = hashMix(h, uint64_t(static_cast<unsigned char>(c)));
    h = hashMix(h, uint64_t(s.activeEditBank));
    h = hashMix(h, uint64_t(std::lround(proc_.uiGetParamValue(pss680::ParamId::FmLevel) * 1000.0f)));
    h = hashMix(h, uint64_t(std::lround(proc_.uiGetParamValue(pss680::ParamId::DrumLevel) * 1000.0f)));
    h = hashMix(h, uint64_t(std::lround(proc_.uiGetParamValue(pss680::ParamId::PortamentoSpeed) * 10.0f)));
    h = hashMix(h, uint64_t(proc_.uiGetParamValue(pss680::ParamId::AnalogLpf) >= 0.5f ? 1 : 0));
    h = hashMix(h, uint64_t(proc_.midiCc().revision()));
    h = hashMix(h, uint64_t(proc_.isPatchDirty() ? 1 : 0));
    h = hashMix(h, uint64_t(proc_.abActiveSlot()));
    h = hashMix(h, uint64_t((proc_.canUndo() ? 1 : 0) | (proc_.canRedo() ? 2 : 0)));
    return h;
}

void Pss680Panel::timerCallback() {
    proc_.syncPendingUiStateOnMessageThread();
    if (stepHoldDelta_ != 0) {
        ++stepHoldTicks_;
        if (stepHoldTicks_ > 12 && (stepHoldTicks_ % 3) == 0)
            proc_.uiStepPatch(stepHoldDelta_);
    }

    if (injectedMode_)
        return;

    const auto next = proc_.getUiSnapshot();
    const uint64_t hash = computeVisualFingerprint(next);
    if (hash == lastVisualHash_)
        return;
    snap_ = next;
    lastVisualHash_ = hash;
    triggerRepaint();
}

void Pss680Panel::openRomChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select Yamaha PSS-680 ROM folder, yamaha_pss680.zip, or .bin file",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*.zip;*.bin;*.rom");
    juce::Component::SafePointer<Pss680Panel> safe(this);
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
            | juce::FileBrowserComponent::canSelectDirectories,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            if (f.exists())
                safe->proc_.loadRomsFromFolderOrZip(f);
        });
}

void Pss680Panel::openSysexLoader() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Import PSS-680 SysEx (.syx), MIDI (.mid), or Patch Pack (.zip)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.syx;*.mid;*.midi;*.zip;*.pss680patch");
    juce::Component::SafePointer<Pss680Panel> safe(this);
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            if (f.existsAsFile())
                safe->proc_.importPatchFile(f);
        });
}

void Pss680Panel::openSysexSaver() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Save Active FM Voice as Yamaha PSS-680 Format 00H SysEx (.syx)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("pss680_voice.syx"),
        "*.syx");
    juce::Component::SafePointer<Pss680Panel> safe(this);
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            if (f != juce::File())
                safe->proc_.saveCustomBankSysexFile(f, safe->snap_.activeEditBank);
        });
}

juce::Rectangle<float> Pss680Panel::drumPadRect(int pad0to7) const noexcept {
    return handPercPadRects_[static_cast<size_t>(std::clamp(pad0to7, 0, 7))];
}

juce::Rectangle<float> Pss680Panel::drumSetRect(int set0to3) const noexcept {
    return percSetRects_[static_cast<size_t>(std::clamp(set0to3, 0, 3))];
}

juce::Rectangle<float> Pss680Panel::effectButtonRect(int eff0to5) const noexcept {
    return effectBtnRects_[static_cast<size_t>(std::clamp(eff0to5, 0, 5))];
}

juce::Rectangle<float> Pss680Panel::synthButtonRect(int visual0to5) const noexcept {
    return synthBtnRects_[static_cast<size_t>(std::clamp(visual0to5, 0, 5))];
}

juce::Rectangle<float> Pss680Panel::funcButtonRect(int func0to6) const noexcept {
    return funcBtnRects_[static_cast<size_t>(std::clamp(func0to6, 0, 6))];
}

std::vector<Pss680Panel::NamedBox> Pss680Panel::collectLayoutBoxes() const {
    std::vector<NamedBox> out;
    out.push_back({ leftSpeakerRect_, "left_speaker" });
    out.push_back({ rightSpeakerRect_, "right_speaker" });
    out.push_back({ voiceTableRect_, "voice_table" });
    out.push_back({ styleTableRect_, "style_table" });
    out.push_back({ fmDiagramRect_, "fm_diagram" });
    out.push_back({ midiChartRect_, "midi_chart" });
    out.push_back({ powerSliderRect_, "power_slider" });
    out.push_back({ volumeSliderRect_, "volume_slider" });
    out.push_back({ displayWindowRect_, "display_window" });
    out.push_back({ pitchWheelRect_, "pitch_wheel" });
    out.push_back({ modWheelRect_, "mod_wheel" });
    out.push_back({ keyboardRect_, "keyboard_61" });
    for (int i = 0; i < 5; ++i)
        out.push_back({ rhythmPadRects_[size_t(i)], "rhythm_pad_" + juce::String(i) });
    for (int i = 0; i < 8; ++i)
        out.push_back({ handPercPadRects_[size_t(i)], "hand_perc_pad_" + juce::String(i) });
    for (int i = 0; i < 4; ++i)
        out.push_back({ percSetRects_[size_t(i)], "perc_set_" + juce::String(i) });
    for (const auto& z : zones_) {
        if (z.id.rfind("top_", 0) == 0)
            out.push_back({ z.rect, juce::String(z.id) });
    }
    if (expanded_) {
        for (size_t i = 0; i < editorDeck_.controlSlots().size(); ++i) {
            const auto& sl = editorDeck_.controlSlots()[i];
            out.push_back({ sl.bounds, "deck_" + juce::String(int(i)) + "_" + sl.label });
        }
    }
    return out;
}

std::vector<Pss680Panel::LabelFitItem> Pss680Panel::collectLabelFitItems() const {
    std::vector<LabelFitItem> items;
    items.push_back({ "OpenAM-PSS680", res_.displayBrand(11.5f), 128.0f, "top_brand" });
    items.push_back({ "LOAD ROM", res_.semiCondensedBold(11.5f), 68.0f, "top_load_rom" });
    items.push_back({ "EDITOR v", res_.semiCondensedBold(11.5f), 78.0f, "top_editor" });
    items.push_back({ "SETTINGS", res_.semiCondensedBold(11.5f), 62.0f, "top_settings" });
    items.push_back({ "PANIC", res_.semiCondensedBold(11.5f), 50.0f, "top_panic" });
    items.push_back({ "RHYTHM CONTROL", res_.condensedBold(10.0f), 386.0f, "apron_rhy" });
    items.push_back({ "HAND PERCUSSION", res_.condensedBold(10.0f), 624.0f, "apron_perc" });
    items.push_back({ "AUTO ACCOMPANIMENT", res_.condensedBold(9.5f), 112.0f, "sec_accomp" });
    items.push_back({ "DIGITAL SYNTHESIZER", res_.condensedBold(9.5f), 148.0f, "sec_synth" });
    if (expanded_) {
        for (const auto& sl : editorDeck_.controlSlots()) {
            if (sl.kind == Pss680EditorDeck::ControlKind::Knob)
                items.push_back({ sl.label, res_.condensedBold(10.0f), sl.labelRect.getWidth(), "deck_lbl_" + sl.label });
        }
    }
    return items;
}

} // namespace pss680ui
