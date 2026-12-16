#include "ui/Pss680Panel.h"
#include "emu/Pss680Names.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace pss680ui {

namespace {

// Verified 1988 Yamaha PortaSound PSS-680 Color Palette
const juce::Colour kBgTop       (0xFF1E222A);
const juce::Colour kBgBot       (0xFF12151B);
const juce::Colour kTopBarBg    (0xFF0C0F14);
const juce::Colour kPanelBg     (0xFF171B22);
const juce::Colour kPanelBorder (0xFF2B3340);
const juce::Colour kYamahaRed   (0xFFE0423A);
const juce::Colour kYamahaTeal  (0xFF22C9C0);
const juce::Colour kYamahaCyan  (0xFF44F2E8);
const juce::Colour kYamahaAmber (0xFFE59D34);
const juce::Colour kYamahaBlue  (0xFF3A7DC2);
const juce::Colour kLedRed      (0xFFFF3628);
const juce::Colour kLedGreen    (0xFF39E87B);
const juce::Colour kTextBright  (0xFFF2F5F9);
const juce::Colour kTextMuted   (0xFF8C98AA);

// Standard QWERTY -> keyIndex (C3..E5 = indices 12..40 on 61-key C2..C7 keyboard)
int qwertyCharToSemitone(int upperChar) {
    switch (upperChar) {
        case 'Z': return 12; case 'S': return 13; case 'X': return 14; case 'D': return 15;
        case 'C': return 16; case 'V': return 17; case 'G': return 18; case 'B': return 19;
        case 'H': return 20; case 'N': return 21; case 'J': return 22; case 'M': return 23;
        case 'Q': return 24; case '2': return 25; case 'W': return 26; case '3': return 27;
        case 'E': return 28; case 'R': return 29; case '5': return 30; case 'T': return 31;
        case '6': return 32; case 'Y': return 33; case '7': return 34; case 'U': return 35;
        case 'I': return 36; case '9': return 37; case 'O': return 38; case '0': return 39;
        case 'P': return 40;
        default: return -1;
    }
}

bool isBlackKey(int noteInOctave) {
    return noteInOctave == 1 || noteInOctave == 3 || noteInOctave == 6 || noteInOctave == 8 || noteInOctave == 10;
}

// 100% ROM-verified ($C4BE..$C5BD) YM3420BF 2-Op FM SysEx Parameter Table
constexpr std::array<Pss680Panel::DeepParamSpec, 18> kDeepParams = {{
    // Row 0: OP1 MODULATOR (6 params)
    { "MOD WAVE", "OP1", 10, 0xC0, 6,  3, false, true  },
    { "MOD MUL",  "OP1",  0, 0x0F, 0, 15, false, false },
    { "MOD DT1",  "OP1",  0, 0x70, 4,  7, false, false },
    { "MOD LVL",  "OP1",  2, 0x7F, 0, 99, true,  false },
    { "MOD AR",   "OP1",  6, 0x3F, 0, 63, false, false },
    { "MOD D1R",  "OP1",  8, 0x3F, 0, 63, false, false },
    // Row 1: OP2 CARRIER (6 params)
    { "CAR WAVE", "OP2", 11, 0xC0, 6,  3, false, true  },
    { "CAR MUL",  "OP2",  1, 0x0F, 0, 15, false, false },
    { "CAR DT1",  "OP2",  1, 0x70, 4,  7, false, false },
    { "CAR LVL",  "OP2",  3, 0x7F, 0, 99, true,  false },
    { "CAR AR",   "OP2",  7, 0x3F, 0, 63, false, false },
    { "CAR D1R",  "OP2",  9, 0x3F, 0, 63, false, false },
    // Row 2: DECAY 2 / RELEASE / GLOBAL FM & LFO (6 params)
    { "MOD D2R",  "OP1", 10, 0x3F, 0, 63, false, false },
    { "CAR D2R",  "OP2", 11, 0x3F, 0, 63, false, false },
    { "MOD RR",   "OP1", 12, 0x0F, 0, 15, false, false },
    { "CAR RR",   "OP2", 13, 0x0F, 0, 15, false, false },
    { "FEEDBACK", "GLB", 14, 0x38, 3,  7, false, false },
    { "LFO PMS",  "GLB", 15, 0x70, 4,  7, false, false },
}};

// Precise bay coordinates (1440 x 780)
const juce::Rectangle<float> kBay1Brand  (14,   50, 302,  82);
const juce::Rectangle<float> kBay1Rhythm (14,  140, 302, 232);
const juce::Rectangle<float> kBay1Func   (14,  380, 302, 134);

const juce::Rectangle<float> kBay2Led    (326,  50, 336, 156);
const juce::Rectangle<float> kBay2Keypad (326, 214, 336, 158);
const juce::Rectangle<float> kBay2Fx     (326, 380, 336, 134);

const juce::Rectangle<float> kBay3Synth  (672,  50, 374, 322);
const juce::Rectangle<float> kBay3Banks  (672, 380, 374, 134);

const juce::Rectangle<float> kBay4Drums  (1056, 50, 370, 322);
const juce::Rectangle<float> kBay4Meters (1056,380, 370, 134);

} // namespace

Pss680Panel::Pss680Panel(OpenAmPss680Processor& proc) : proc_(proc) {
    setWantsKeyboardFocus(false);
    setOpaque(true);
    rebuildLayoutZones();
    refreshSnapshot();
    startTimerHz(30);
}

Pss680Panel::~Pss680Panel() {
    stopTimer();
}

void Pss680Panel::setInjectedSnapshot(const OpenAmPss680Processor::UiSnapshot& snap, bool enabled) {
    injectedSnap_ = snap;
    injectedMode_ = enabled;
    refreshSnapshot();
    repaint();
}

void Pss680Panel::setQwertyCaptureEnabled(bool enabled) {
    qwertyEnabled_ = enabled;
    setWantsKeyboardFocus(enabled);
}

void Pss680Panel::refreshSnapshot() {
    snap_ = injectedMode_ ? injectedSnap_ : proc_.getUiSnapshot();
}

void Pss680Panel::timerCallback() {
    refreshSnapshot();
    repaint();
}

juce::Point<float> Pss680Panel::toLogical(juce::Point<float> p) const {
    float sx = float(kLogicalW) / std::max(1.0f, float(getWidth()));
    float sy = float(kLogicalH) / std::max(1.0f, float(getHeight()));
    return { p.x * sx, p.y * sy };
}

void Pss680Panel::rebuildLayoutZones() {
    zones_.clear();
    auto addZone = [&](juce::Rectangle<float> r, const std::string& id, std::function<void()> fn,
                       bool onlyHw = false, bool onlyDeep = false) {
        zones_.push_back({ r, id, std::move(fn), onlyHw, onlyDeep });
    };

    // ---- Top Studio Utility Bar (y = 7..35) ----
    addZone({ 176, 7, 108, 28 }, "view_hw", [this]() { centerView_ = CenterView::Hardware; repaint(); });
    addZone({ 288, 7, 110, 28 }, "view_deep", [this]() { centerView_ = CenterView::DeepSynth; repaint(); });
    addZone({ 408, 7,  88, 28 }, "voice_browser", [this]() { showVoiceBrowser(); });
    addZone({ 500, 7,  88, 28 }, "style_browser", [this]() { showStyleBrowser(); });
    addZone({ 596, 7,  74, 28 }, "syx_load", [this]() { openSysexLoader(); });
    addZone({ 674, 7,  74, 28 }, "syx_save", [this]() { openSysexSaver(); });
    addZone({ 752, 7,  78, 28 }, "bulk_dump", [this]() { proc_.uiTriggerBulkDump(); });
    addZone({ 834, 7,  82, 28 }, "load_roms", [this]() { openRomChooser(); });
    addZone({ 920, 7,  60, 28 }, "reboot", [this]() { proc_.uiReboot(false); });
    masterKnobRect_ = { 1396, 5, 34, 34 };

    // ---- BAY 1: Rhythm Control & Auto-Bass-Chord ----
    addZone({  24, 170, 136, 40 }, "rhy_start", [this]() { proc_.uiPressStartStop(); });
    addZone({ 168, 170, 138, 40 }, "rhy_sync",  [this]() { proc_.uiPressSynchroStart(); });
    addZone({  24, 216, 136, 36 }, "rhy_intro", [this]() { proc_.uiPressIntroFill(); });
    addZone({ 168, 216, 138, 36 }, "rhy_demo",  [this]() { proc_.uiPressDemo(); });

    // Fill-In 1 / 2 / 3
    for (int f = 0; f < 3; ++f) {
        addZone({ 24.0f + f * 96.0f, 258, 90, 32 }, "fill_" + std::to_string(f + 1),
                [this, f]() { proc_.uiPressFillIn(f + 1); });
    }
    // Auto-Bass-Chord Mode: Normal (0), Single Finger (1), Fingered (2)
    for (int m = 0; m < 3; ++m) {
        addZone({ 24.0f + m * 96.0f, 296, 90, 32 }, "acc_" + std::to_string(m),
                [this, m]() { proc_.uiPressAccompMode(m); });
    }
    // Orchestration Mutes (Rhythm / Bass / Chord 1 / Chord 2)
    for (int o = 0; o < 4; ++o) {
        addZone({ 24.0f + o * 71.5f, 334, 67, 28 }, "orch_" + std::to_string(o),
                [this, o]() { proc_.uiPressOrchMute(o); });
    }

    // Function / MIDI Control buttons (2x3)
    for (int fn = 0; fn < 6; ++fn) {
        int c = fn % 3, r = fn / 3;
        addZone({ 24.0f + c * 96.0f, 412.0f + r * 48.0f, 90, 42 },
                "func_" + std::to_string(fn), [this, fn]() {
                    if (fn == 5) proc_.uiTriggerBulkDump();
                    else proc_.uiPressFuncButton(fn);
                });
    }

    // ---- BAY 2: Dual 7-Seg Display + Keypad + Effects ----
    // Clicking left half of display opens Voice browser; right half opens Style browser!
    addZone({ 336, 166, 158, 32 }, "disp_voice_pick", [this]() { showVoiceBrowser(); });
    addZone({ 498, 166, 154, 32 }, "disp_style_pick", [this]() { showStyleBrowser(); });

    addZone({ 336, 242,  78, 36 }, "mode_voice", [this]() { proc_.uiPressVoiceMode(); });
    addZone({ 420, 242,  78, 36 }, "mode_style", [this]() { proc_.uiPressStyleMode(); });
    addZone({ 506, 242,  68, 36 }, "val_dec",    [this]() { proc_.uiPressValueStep(-1); });
    addZone({ 582, 242,  70, 36 }, "val_inc",    [this]() { proc_.uiPressValueStep(+1); });

    for (int d = 0; d < 10; ++d) {
        int col = d % 5, row = d / 5;
        addZone({ 336.0f + col * 64.0f, 286.0f + row * 40.0f, 58, 34 },
                "digit_" + std::to_string(d), [this, d]() { proc_.uiPressKeypadDigit(d); });
    }

    // 6 Stereo Digital Effects (2x3)
    for (int e = 0; e < 6; ++e) {
        int col = e % 3, row = e / 3;
        addZone({ 336.0f + col * 107.0f, 412.0f + row * 48.0f, 101, 42 },
                "eff_" + std::to_string(e), [this, e]() { proc_.uiPressEffect(e); });
    }

    // ---- BAY 3: Digital Synthesizer (Hardware View vs Deep FM View) ----
    // Inline view-switch click on FM diagram!
    fmVisRect_ = { 684, 82, 350, 154 };
    addZone(fmVisRect_, "fm_vis_click", [this]() {
        centerView_ = CenterView::DeepSynth;
        repaint();
    }, true, false);

    // 6 Hardware Synth Parameter Buttons (2x3, Hardware View only)
    for (int i = 0; i < 6; ++i) {
        int col = i % 3, row = i / 3;
        addZone({ 684.0f + col * 118.0f, 246.0f + row * 58.0f, 112, 50 },
                "syn_" + std::to_string(i), [this, i]() { proc_.uiPressSynthButton(i); },
                true, false);
    }

    // 18 Deep FM SysEx Parameter Cells (3x6, Deep FM View only)
    for (int i = 0; i < 18; ++i) {
        int col = i % 6, row = i / 3; // wait: 3 rows of 6!
        row = i / 6;
        deepParamRects_[size_t(i)] = { 682.0f + col * 59.5f, 92.0f + row * 86.0f, 55.5f, 76.0f };
    }

    // Custom Voice Banks 1..5 + STORE (always visible at bottom of Bay 3)
    for (int b = 0; b < 5; ++b) {
        addZone({ 684.0f + b * 56.0f, 412.0f, 50, 44 },
                "bank_" + std::to_string(b + 1), [this, b]() { proc_.uiSelectCustomBank(b + 1); });
    }
    addZone({ 966.0f, 412.0f, 68, 44 }, "bank_store", [this]() {
        proc_.uiPressStoreToBank(snap_.activeEditBank + 1);
    });
    // Bottom quick banner button inside Bay 3 Banks
    addZone({ 684.0f, 466.0f, 350, 36 }, "deep_banner_btn", [this]() {
        centerView_ = (centerView_ == CenterView::Hardware) ? CenterView::DeepSynth : CenterView::Hardware;
        repaint();
    });

    // ---- BAY 4: Hand Percussion Drum Pads (Sets A..D + 8 Pads) ----
    for (int s = 0; s < 4; ++s) {
        addZone({ 1068.0f + s * 88.0f, 82.0f, 82, 34 },
                "dset_" + std::to_string(s), [this, s]() { proc_.uiSelectDrumSet(s); });
    }
    for (int p = 0; p < 8; ++p) {
        int col = p % 4, row = p / 4;
        addZone({ 1068.0f + col * 88.0f, 126.0f + row * 120.0f, 82, 110 },
                "pad_" + std::to_string(p), [this, p]() { proc_.uiPressDrumPad(p); });
    }

    // ---- Lower Deck: Pitch Bend Wheel + Octave/Panic + 61-Key Sculpted Keyboard ----
    pitchWheelRect_ = { 24, 540, 84, 152 };
    addZone({ 24, 700, 40, 24 }, "oct_down", [this]() { qwertyOctaveOffset_ = std::max(-1, qwertyOctaveOffset_ - 1); repaint(); });
    addZone({ 68, 700, 40, 24 }, "oct_up",   [this]() { qwertyOctaveOffset_ = std::min(2, qwertyOctaveOffset_ + 1); repaint(); });
    addZone({ 24, 728, 84, 22 }, "panic",    [this]() { proc_.uiClearAllKeys(); });

    keyboardRect_ = { 126, 530, 1300, 222 };
}

int Pss680Panel::readDeepParamValue(int idx, const std::array<uint8_t, 32>& vb) const {
    if (idx < 0 || idx >= int(kDeepParams.size())) return 0;
    const auto& sp = kDeepParams[size_t(idx)];
    int raw = int((vb[size_t(sp.byteIdx)] & sp.mask) >> sp.shift);
    if (sp.invertDisplay) {
        return std::clamp(99 - raw, 0, sp.maxVal);
    }
    return std::clamp(raw, 0, sp.maxVal);
}

void Pss680Panel::writeDeepParamValue(int idx, int newVal) {
    if (idx < 0 || idx >= int(kDeepParams.size())) return;
    const auto& sp = kDeepParams[size_t(idx)];
    auto vb = proc_.uiReadActiveVoiceBytes();
    int clamped = std::clamp(newVal, 0, sp.maxVal);
    int raw = sp.invertDisplay ? std::clamp(99 - clamped, 0, 127) : clamped;
    uint8_t cur = vb[size_t(sp.byteIdx)];
    vb[size_t(sp.byteIdx)] = uint8_t((cur & uint8_t(~sp.mask)) | ((uint8_t(raw) << sp.shift) & sp.mask));
    proc_.uiUpdateDeepVoice(vb);
}

// ---- Rendering Helpers ----

void Pss680Panel::drawSectionFrame(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title,
                                   juce::Colour accentCol, const juce::String& badge) const {
    // Recessed dark chassis plate
    g.setColour(juce::Colour(0x88000000));
    g.fillRoundedRectangle(r.translated(0, 1.5f), 7.0f);
    g.setGradientFill(juce::ColourGradient(kPanelBg.brighter(0.05f), r.getX(), r.getY(),
                                           kPanelBg.darker(0.08f), r.getX(), r.getBottom(), false));
    g.fillRoundedRectangle(r, 7.0f);

    // Subtle top accent silkscreen header strip
    if (title.isNotEmpty()) {
        juce::Rectangle<float> hdr(r.getX() + 1.0f, r.getY() + 1.0f, r.getWidth() - 2.0f, 22.0f);
        g.setGradientFill(juce::ColourGradient(accentCol.withAlpha(0.28f), hdr.getX(), hdr.getY(),
                                               accentCol.withAlpha(0.08f), hdr.getRight(), hdr.getY(), false));
        g.fillRoundedRectangle(hdr, 6.0f);
        g.setColour(accentCol);
        g.fillRect(r.getX() + 10.0f, r.getY() + 22.0f, r.getWidth() - 20.0f, 1.5f);

        g.setColour(accentCol.brighter(0.35f));
        g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
        g.drawText(title, r.getX() + 12.0f, r.getY() + 3.0f, r.getWidth() - 24.0f, 17.0f, juce::Justification::left);

        if (badge.isNotEmpty()) {
            g.setColour(kTextMuted.brighter(0.2f));
            g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
            g.drawText(badge, r.getX() + 12.0f, r.getY() + 3.0f, r.getWidth() - 24.0f, 17.0f, juce::Justification::right);
        }
    }

    g.setColour(kPanelBorder);
    g.drawRoundedRectangle(r.reduced(0.5f), 7.0f, 1.0f);
}

void Pss680Panel::drawLedDot(juce::Graphics& g, juce::Point<float> c, float radius, bool on, juce::Colour col) const {
    if (on) {
        g.setColour(col.withAlpha(0.28f));
        g.fillEllipse(c.x - radius * 2.2f, c.y - radius * 2.2f, radius * 4.4f, radius * 4.4f);
        g.setColour(col);
        g.fillEllipse(c.x - radius, c.y - radius, radius * 2.0f, radius * 2.0f);
        g.setColour(juce::Colours::white.withAlpha(0.75f));
        g.fillEllipse(c.x - radius * 0.4f, c.y - radius * 0.45f, radius * 0.7f, radius * 0.7f);
    } else {
        g.setColour(col.darker(0.82f).withAlpha(0.55f));
        g.fillEllipse(c.x - radius, c.y - radius, radius * 2.0f, radius * 2.0f);
        g.setColour(juce::Colour(0x44000000));
        g.drawEllipse(c.x - radius, c.y - radius, radius * 2.0f, radius * 2.0f, 0.8f);
    }
}

void Pss680Panel::drawTopPillButton(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& label,
                                    bool active, juce::Colour accentCol, bool hovered) const {
    juce::Colour bg = active ? accentCol.darker(0.55f) : juce::Colour(0xFF1A2029);
    if (hovered) bg = bg.brighter(0.14f);
    g.setColour(bg);
    g.fillRoundedRectangle(r, 5.0f);
    g.setColour(active ? accentCol : (hovered ? accentCol.withAlpha(0.65f) : juce::Colour(0xFF343E4E)));
    g.drawRoundedRectangle(r.reduced(0.5f), 5.0f, active ? 1.4f : 1.0f);
    g.setColour(active ? juce::Colours::white : juce::Colour(0xFFCDD6E4));
    g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    g.drawFittedText(label, r.reduced(3.0f, 1.0f).toNearestInt(), juce::Justification::centred, 1);
}

void Pss680Panel::drawMasterKnob(juce::Graphics& g, juce::Rectangle<float> r) const {
    const auto c = r.getCentre();
    const float rad = std::min(r.getWidth(), r.getHeight()) * 0.44f;
    const float norm = std::clamp(snap_.masterVolume / 1.5f, 0.0f, 1.0f);
    const float startAng = -2.35f;
    const float endAng   =  2.35f;
    const float curAng   = startAng + norm * (endAng - startAng);

    juce::Path bgArc, valArc;
    bgArc.addCentredArc(c.x, c.y, rad + 2.5f, rad + 2.5f, 0.0f, startAng, endAng, true);
    valArc.addCentredArc(c.x, c.y, rad + 2.5f, rad + 2.5f, 0.0f, startAng, curAng, true);
    g.setColour(juce::Colour(0xFF2B3442));
    g.strokePath(bgArc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(kYamahaCyan);
    g.strokePath(valArc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setGradientFill(juce::ColourGradient(juce::Colour(0xFF3E4756), c.x, c.y - rad,
                                           juce::Colour(0xFF1A1F28), c.x, c.y + rad, false));
    g.fillEllipse(c.x - rad, c.y - rad, rad * 2.0f, rad * 2.0f);
    g.setColour(juce::Colour(0x66FFFFFF));
    g.drawEllipse(c.x - rad, c.y - rad, rad * 2.0f, rad * 2.0f, 0.8f);

    float px = c.x + std::sin(curAng) * (rad * 0.68f);
    float py = c.y - std::cos(curAng) * (rad * 0.68f);
    g.setColour(kYamahaCyan);
    g.drawLine(c.x, c.y, px, py, 2.0f);
}

void Pss680Panel::drawTopBar(juce::Graphics& g) const {
    g.setColour(kTopBarBg);
    g.fillRect(0.0f, 0.0f, float(kLogicalW), 42.0f);
    g.setColour(juce::Colour(0xFF252D3A));
    g.fillRect(0.0f, 41.0f, float(kLogicalW), 1.0f);

    // Status LED + Plugin Badge
    drawLedDot(g, { 20.0f, 21.0f }, 4.5f, snap_.romsLoaded, snap_.romsLoaded ? kLedGreen : kLedRed);
    g.setColour(kTextBright);
    g.setFont(juce::FontOptions(14.0f, juce::Font::bold));
    g.drawText("OPENAM-PSS680", 32, 10, 140, 22, juce::Justification::left);

    // Utility pills
    drawTopPillButton(g, { 176, 7, 108, 28 }, "HARDWARE PANEL", centerView_ == CenterView::Hardware, kYamahaTeal, hoveredZoneId_ == "view_hw");
    drawTopPillButton(g, { 288, 7, 110, 28 }, "DEEP FM SYSEX",  centerView_ == CenterView::DeepSynth, kYamahaAmber, hoveredZoneId_ == "view_deep");
    drawTopPillButton(g, { 408, 7,  88, 28 }, "100 VOICES",     false, kYamahaBlue,  hoveredZoneId_ == "voice_browser");
    drawTopPillButton(g, { 500, 7,  88, 28 }, "100 STYLES",     false, kYamahaAmber, hoveredZoneId_ == "style_browser");
    drawTopPillButton(g, { 596, 7,  74, 28 }, "LOAD .SYX",      false, kYamahaTeal,  hoveredZoneId_ == "syx_load");
    drawTopPillButton(g, { 674, 7,  74, 28 }, "SAVE .SYX",      false, kYamahaTeal,  hoveredZoneId_ == "syx_save");
    drawTopPillButton(g, { 752, 7,  78, 28 }, "BULK DUMP",      false, kYamahaAmber, hoveredZoneId_ == "bulk_dump");
    if (snap_.romsLoaded) {
        juce::Rectangle<float> rr(834.0f, 7.0f, 82.0f, 28.0f);
        g.setColour(hoveredZoneId_ == "load_roms" ? juce::Colour(0xFF1E4432) : juce::Colour(0xFF143123));
        g.fillRoundedRectangle(rr, 5.0f);
        g.setColour(kLedGreen.withAlpha(0.75f));
        g.drawRoundedRectangle(rr.reduced(0.5f), 5.0f, 1.1f);
        drawLedDot(g, { 846.0f, 21.0f }, 3.0f, true, kLedGreen);
        g.setColour(kTextBright);
        g.setFont(juce::FontOptions(10.2f, juce::Font::bold));
        g.drawText("ROMS OK", 854, 8, 58, 26, juce::Justification::centredLeft);
    } else {
        drawTopPillButton(g, { 834, 7, 82, 28 }, "LOAD ROMS", true, kYamahaRed, hoveredZoneId_ == "load_roms");
    }
    drawTopPillButton(g, { 920, 7,  60, 28 }, "RESET",          false, kYamahaRed,   hoveredZoneId_ == "reboot");

    // 12-Voice YM3420 FM LEDs + 8-Channel YM3419 PCM LEDs
    g.setColour(kTextMuted.brighter(0.15f));
    g.setFont(juce::FontOptions(8.5f, juce::Font::bold));
    g.drawText("FM 12", 990, 6, 36, 12, juce::Justification::left);
    for (int i = 0; i < 12; ++i) {
        bool on = (snap_.panel.activeFmVoices & (1u << i)) != 0;
        drawLedDot(g, { 1028.0f + i * 11.5f, 12.0f }, 3.2f, on, kYamahaCyan);
    }
    g.setColour(kTextMuted.brighter(0.15f));
    g.setFont(juce::FontOptions(8.5f, juce::Font::bold));
    g.drawText("PCM 8", 990, 22, 36, 12, juce::Justification::left);
    for (int i = 0; i < 8; ++i) {
        bool on = (snap_.panel.activeDrumChans & (1u << i)) != 0;
        drawLedDot(g, { 1028.0f + i * 11.5f, 28.0f }, 3.2f, on, kYamahaAmber);
    }

    // Compact Live Stereo Oscilloscope in Top Bar
    juce::Rectangle<float> scopeRect(1176, 6, 158, 30);
    g.setColour(juce::Colour(0xFF070B0F));
    g.fillRoundedRectangle(scopeRect, 4.0f);
    g.setColour(juce::Colour(0xFF20343E));
    g.drawRoundedRectangle(scopeRect, 4.0f, 1.0f);
    g.setColour(juce::Colour(0x2838E8DC));
    g.drawHorizontalLine(int(scopeRect.getCentreY()), scopeRect.getX() + 3, scopeRect.getRight() - 3);

    juce::Path pL, pR;
    float midY = scopeRect.getCentreY();
    float amp = scopeRect.getHeight() * 0.44f;
    for (int i = 0; i < 128; ++i) {
        float px = scopeRect.getX() + 3.0f + (float(i) / 127.0f) * (scopeRect.getWidth() - 6.0f);
        float yL = midY - std::clamp(snap_.scopeL[size_t(i)] * 1.35f, -1.0f, 1.0f) * amp;
        float yR = midY - std::clamp(snap_.scopeR[size_t(i)] * 1.35f, -1.0f, 1.0f) * amp;
        if (i == 0) { pL.startNewSubPath(px, yL); pR.startNewSubPath(px, yR); }
        else        { pL.lineTo(px, yL);         pR.lineTo(px, yR); }
    }
    g.setColour(kYamahaAmber.withAlpha(0.75f));
    g.strokePath(pR, juce::PathStrokeType(1.1f));
    g.setColour(kYamahaCyan);
    g.strokePath(pL, juce::PathStrokeType(1.4f));

    // Master Volume Knob
    g.setColour(kTextMuted);
    g.setFont(juce::FontOptions(9.0f, juce::Font::bold));
    g.drawText("MASTER", 1342, 14, 50, 14, juce::Justification::right);
    drawMasterKnob(g, masterKnobRect_);
}

void Pss680Panel::drawBrandPlate(juce::Graphics& g, juce::Rectangle<float> r) const {
    drawSectionFrame(g, r, {}, kYamahaRed);

    // Authentic Yamaha PortaSound micro-perforated speaker-grille motif on left edge
    juce::Rectangle<float> grille(r.getX() + 10.0f, r.getY() + 10.0f, 34.0f, r.getHeight() - 20.0f);
    g.setColour(juce::Colour(0xFF0E1116));
    g.fillRoundedRectangle(grille, 4.0f);
    g.setColour(juce::Colour(0xFF2A313D));
    for (float gy = grille.getY() + 5.0f; gy < grille.getBottom() - 4.0f; gy += 5.5f) {
        for (float gx = grille.getX() + 5.0f; gx < grille.getRight() - 4.0f; gx += 5.5f) {
            g.fillEllipse(gx, gy, 2.2f, 2.2f);
        }
    }

    // Iconic 1988 YAMAHA PortaSound PSS-680 logotype
    float tx = r.getX() + 54.0f;
    g.setColour(kYamahaRed);
    g.setFont(juce::FontOptions(17.0f, juce::Font::bold));
    g.drawText("YAMAHA", tx, r.getY() + 10.0f, 92.0f, 22.0f, juce::Justification::left);

    g.setColour(kTextBright);
    g.setFont(juce::FontOptions(17.0f, juce::Font::bold));
    g.drawText("PSS-680", tx + 90.0f, r.getY() + 10.0f, 110.0f, 22.0f, juce::Justification::left);

    g.setColour(kYamahaTeal);
    g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    g.drawText("PortaSound  MUSIC STATION", tx, r.getY() + 33.0f, 230.0f, 16.0f, juce::Justification::left);

    // Signature 1988 Yamaha dual silkscreen accent bars
    g.setColour(kYamahaTeal);
    g.fillRect(tx, r.getY() + 53.0f, 148.0f, 2.0f);
    g.setColour(kYamahaAmber);
    g.fillRect(tx + 152.0f, r.getY() + 53.0f, 84.0f, 2.0f);

    g.setColour(kTextMuted);
    g.setFont(juce::FontOptions(9.0f, juce::Font::bold));
    g.drawText("YM3420BF FM  /  YM3419B PCM  /  65C02", tx, r.getY() + 60.0f, 240.0f, 14.0f, juce::Justification::left);
}

void Pss680Panel::draw7SegDigit(juce::Graphics& g, juce::Rectangle<float> r, uint8_t segMask, juce::Colour litCol) const {
    const float w = r.getWidth();
    const float h = r.getHeight();
    const float t = std::max(3.2f, w * 0.145f);
    const float x = r.getX() + w * 0.10f;
    const float y = r.getY() + h * 0.06f;
    const float sw = w * 0.80f;
    const float sh = h * 0.43f;
    const juce::Colour dimCol = litCol.withAlpha(0.09f);

    auto drawSeg = [&](bool on, juce::Rectangle<float> sr) {
        if (on) {
            g.setColour(litCol.withAlpha(0.24f));
            g.fillRoundedRectangle(sr.expanded(2.6f), t * 0.6f);
            g.setColour(litCol);
            g.fillRoundedRectangle(sr, t * 0.45f);
            g.setColour(juce::Colours::white.withAlpha(0.35f));
            g.fillRoundedRectangle(sr.reduced(t * 0.25f), t * 0.25f);
        } else {
            g.setColour(dimCol);
            g.fillRoundedRectangle(sr, t * 0.45f);
        }
    };

    // Authentic XE416D00 7-segment bit layout: a=0, b=1, c=2, d=3, e=4, f=5, g=6
    drawSeg((segMask & 0x01) != 0, { x + t * 0.6f, y, sw - t * 1.2f, t });
    drawSeg((segMask & 0x02) != 0, { x + sw - t, y + t * 0.55f, t, sh - t * 0.75f });
    drawSeg((segMask & 0x04) != 0, { x + sw - t, y + sh + t * 0.25f, t, sh - t * 0.75f });
    drawSeg((segMask & 0x08) != 0, { x + t * 0.6f, y + sh * 2.0f - t * 0.45f, sw - t * 1.2f, t });
    drawSeg((segMask & 0x10) != 0, { x, y + sh + t * 0.25f, t, sh - t * 0.75f });
    drawSeg((segMask & 0x20) != 0, { x, y + t * 0.55f, t, sh - t * 0.75f });
    drawSeg((segMask & 0x40) != 0, { x + t * 0.6f, y + sh - t * 0.35f, sw - t * 1.2f, t });
}

void Pss680Panel::drawLedDisplayBezel(juce::Graphics& g, juce::Rectangle<float> r) const {
    drawSectionFrame(g, r, "LED DISPLAY & PATCH READOUT", kYamahaRed, "CLICK NAMES TO BROWSE");

    // Recessed smoked burgundy-black acrylic glass
    juce::Rectangle<float> glass(r.getX() + 10.0f, r.getY() + 30.0f, r.getWidth() - 20.0f, 82.0f);
    g.setColour(juce::Colour(0xFF0A0608));
    g.fillRoundedRectangle(glass, 6.0f);
    g.setGradientFill(juce::ColourGradient(juce::Colour(0x16FFFFFF), glass.getX(), glass.getY(),
                                           juce::Colour(0x00FFFFFF), glass.getX(), glass.getY() + 26.0f, false));
    g.fillRoundedRectangle(glass.withHeight(28.0f), 6.0f);
    g.setColour(juce::Colour(0xFF3A282D));
    g.drawRoundedRectangle(glass, 6.0f, 1.2f);

    // Subtle vertical divider between Left 2-digit & Right 3-digit windows
    g.setColour(juce::Colour(0xFF22181B));
    g.drawVerticalLine(int(glass.getX() + 136.0f), glass.getY() + 8.0f, glass.getBottom() - 8.0f);

    // Left 2-digit (Voice / Style / Custom Bank)
    g.setColour(kTextMuted.withAlpha(0.8f));
    g.setFont(juce::FontOptions(8.5f, juce::Font::bold));
    g.drawText("VOICE / STYLE", glass.getX() + 10, glass.getY() + 4, 86, 11, juce::Justification::left);
    draw7SegDigit(g, { glass.getX() + 12, glass.getY() + 17, 36, 58 }, snap_.panel.dispRegs[1], kLedRed);
    draw7SegDigit(g, { glass.getX() + 52, glass.getY() + 17, 36, 58 }, snap_.panel.dispRegs[0], kLedRed);

    // Voice / Style mode LEDs inside left display window
    drawLedDot(g, { glass.getX() + 100, glass.getY() + 34 }, 3.5f, snap_.panel.voiceModeLed, kLedRed);
    g.setColour(snap_.panel.voiceModeLed ? kTextBright : kTextMuted);
    g.setFont(juce::FontOptions(8.0f, juce::Font::bold));
    g.drawText("VOICE", glass.getX() + 106, glass.getY() + 28, 30, 12, juce::Justification::left);

    drawLedDot(g, { glass.getX() + 100, glass.getY() + 56 }, 3.5f, snap_.panel.styleModeLed, kLedRed);
    g.setColour(snap_.panel.styleModeLed ? kTextBright : kTextMuted);
    g.drawText("STYLE", glass.getX() + 106, glass.getY() + 50, 30, 12, juce::Justification::left);

    // Right 3-digit (Tempo / Synth Param / Function)
    g.setColour(kTextMuted.withAlpha(0.8f));
    g.setFont(juce::FontOptions(8.5f, juce::Font::bold));
    g.drawText("TEMPO / SYNTH / PARAM", glass.getX() + 148, glass.getY() + 4, 155, 11, juce::Justification::left);
    draw7SegDigit(g, { glass.getX() + 150, glass.getY() + 17, 36, 58 }, snap_.panel.dispRegs[6], kLedRed);
    draw7SegDigit(g, { glass.getX() + 190, glass.getY() + 17, 36, 58 }, snap_.panel.dispRegs[5], kLedRed);
    draw7SegDigit(g, { glass.getX() + 230, glass.getY() + 17, 36, 58 }, snap_.panel.dispRegs[4], kLedRed);

    // Beat Red / Beat Green / Synth Dot LEDs on far right of glass
    drawLedDot(g, { glass.getX() + 278, glass.getY() + 28 }, 3.6f, snap_.panel.beatRedLed, kLedRed);
    g.setColour(snap_.panel.beatRedLed ? kTextBright : kTextMuted.brighter(0.1f));
    g.setFont(juce::FontOptions(7.8f, juce::Font::bold));
    g.drawText("BEAT", glass.getX() + 286, glass.getY() + 22, 30, 12, juce::Justification::left);

    drawLedDot(g, { glass.getX() + 278, glass.getY() + 46 }, 3.6f, snap_.panel.beatGreenLed, kLedGreen);
    g.setColour(snap_.panel.beatGreenLed ? kTextBright : kTextMuted.brighter(0.1f));
    g.setFont(juce::FontOptions(7.8f, juce::Font::bold));
    g.drawText("BAR", glass.getX() + 286, glass.getY() + 40, 30, 12, juce::Justification::left);

    drawLedDot(g, { glass.getX() + 278, glass.getY() + 64 }, 3.6f, snap_.panel.synthDotLed, kYamahaCyan);
    g.setColour(snap_.panel.synthDotLed ? kTextBright : kTextMuted.brighter(0.1f));
    g.setFont(juce::FontOptions(7.8f, juce::Font::bold));
    g.drawText("SYN", glass.getX() + 286, glass.getY() + 58, 30, 12, juce::Justification::left);

    // Bottom clickable Voice & Style OLED info pills
    juce::Rectangle<float> vPill(336, 166, 158, 32);
    juce::Rectangle<float> sPill(498, 166, 154, 32);
    bool hv = (hoveredZoneId_ == "disp_voice_pick");
    bool hs = (hoveredZoneId_ == "disp_style_pick");

    auto drawInfoPill = [&](juce::Rectangle<float> pr, const juce::String& tag, const juce::String& val,
                            juce::Colour acc, bool hov) {
        g.setColour(hov ? juce::Colour(0xFF1D2832) : juce::Colour(0xFF10151C));
        g.fillRoundedRectangle(pr, 4.0f);
        g.setColour(hov ? acc : acc.withAlpha(0.45f));
        g.drawRoundedRectangle(pr.reduced(0.5f), 4.0f, 1.0f);
        g.setColour(acc);
        g.setFont(juce::FontOptions(8.0f, juce::Font::bold));
        g.drawText(tag, pr.getX() + 6, pr.getY() + 2, pr.getWidth() - 12, 11, juce::Justification::left);
        g.setColour(kTextBright);
        g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
        g.drawFittedText(val, pr.reduced(6, 1).withTrimmedTop(12).toNearestInt(), juce::Justification::left, 1);
    };

    char vTag[32], sTag[32];
    if (snap_.panel.currentVoice >= 250 && snap_.panel.currentVoice <= 254)
        std::snprintf(vTag, sizeof(vTag), "CUSTOM BANK %d  [USER]", snap_.panel.currentVoice - 249);
    else
        std::snprintf(vTag, sizeof(vTag), "VOICE %02u  [%s]", snap_.panel.currentVoice, pss680::voiceCategory(snap_.panel.currentVoice));
    std::snprintf(sTag, sizeof(sTag), "STYLE %02u  |  %u BPM", snap_.panel.currentStyle, snap_.panel.currentTempo);

    drawInfoPill(vPill, vTag, snap_.romsLoaded ? pss680::voiceName(snap_.panel.currentVoice) : "No ROMs Loaded", kYamahaTeal, hv);
    drawInfoPill(sPill, sTag, snap_.romsLoaded ? pss680::styleName(snap_.panel.currentStyle) : "---", kYamahaAmber, hs);
}

void Pss680Panel::drawHardwareButton(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& mainLabel,
                                     const juce::String& subLabel, juce::Colour bodyCol, bool ledOn,
                                     juce::Colour ledCol, bool hovered, bool tallStyle) const {
    // Ground shadow
    g.setColour(juce::Colour(0xA0000000));
    g.fillRoundedRectangle(r.translated(0.0f, 2.0f), 4.5f);

    // Sculpted 3D anodized cap
    juce::Colour topCol = hovered ? bodyCol.brighter(0.20f) : bodyCol.brighter(0.09f);
    juce::Colour botCol = bodyCol.darker(0.22f);
    g.setGradientFill(juce::ColourGradient(topCol, r.getX(), r.getY(), botCol, r.getX(), r.getBottom(), false));
    g.fillRoundedRectangle(r, 4.5f);

    // Top specular bevel hairline
    g.setColour(juce::Colour(0x38FFFFFF));
    g.drawLine(r.getX() + 4.0f, r.getY() + 1.2f, r.getRight() - 4.0f, r.getY() + 1.2f, 1.0f);

    // Perimeter border (brightens when hovered or LED active)
    g.setColour(hovered ? kYamahaCyan : (ledOn ? ledCol.withAlpha(0.85f) : juce::Colour(0xFF3A4352)));
    g.drawRoundedRectangle(r.reduced(0.5f), 4.5f, (hovered || ledOn) ? 1.25f : 0.9f);

    // Authentic recessed rectangular LED lens at top center
    const float ledW = tallStyle ? 16.0f : 12.0f;
    const float ledH = 3.5f;
    juce::Rectangle<float> ledRect(r.getCentreX() - ledW * 0.5f, r.getY() + 4.0f, ledW, ledH);
    if (ledOn) {
        g.setColour(ledCol.withAlpha(0.32f));
        g.fillRoundedRectangle(ledRect.expanded(2.5f), 2.5f);
        g.setColour(ledCol);
        g.fillRoundedRectangle(ledRect, 1.5f);
        g.setColour(juce::Colours::white.withAlpha(0.55f));
        g.fillRoundedRectangle(ledRect.reduced(2.0f, 0.8f), 1.0f);
    } else if (subLabel.isNotEmpty() || tallStyle) {
        // Subtle unlit LED slot on illuminated buttons
        g.setColour(juce::Colour(0x55000000));
        g.fillRoundedRectangle(ledRect, 1.5f);
    }

    if (subLabel.isNotEmpty()) {
        g.setColour(kTextBright);
        g.setFont(juce::FontOptions(tallStyle ? 11.5f : 10.5f, juce::Font::bold));
        g.drawFittedText(mainLabel,
                         r.reduced(3.0f, 0.0f).withTrimmedTop(8.0f).withHeight(r.getHeight() * 0.44f).toNearestInt(),
                         juce::Justification::centred, 1);
        g.setColour(kTextMuted.brighter(0.18f));
        g.setFont(juce::FontOptions(8.2f, juce::Font::bold));
        g.drawFittedText(subLabel,
                         r.reduced(3.0f, 0.0f).withTrimmedTop(r.getHeight() * 0.58f).toNearestInt(),
                         juce::Justification::centred, 1);
    } else {
        g.setColour(kTextBright);
        g.setFont(juce::FontOptions(r.getHeight() >= 34.0f ? 12.0f : 10.5f, juce::Font::bold));
        g.drawFittedText(mainLabel, r.reduced(3.0f, 2.0f).toNearestInt(), juce::Justification::centred, 1);
    }
}

void Pss680Panel::drawMiniSinTblWave(juce::Graphics& g, juce::Rectangle<float> r, int sinTbl, juce::Colour col) const {
    g.setColour(juce::Colour(0xFF0A0F14));
    g.fillRoundedRectangle(r, 3.0f);
    g.setColour(col.withAlpha(0.22f));
    g.drawHorizontalLine(int(r.getCentreY()), r.getX() + 2, r.getRight() - 2);

    juce::Path wp;
    const int steps = 32;
    const float midY = r.getCentreY();
    const float amp = r.getHeight() * 0.38f;
    for (int i = 0; i <= steps; ++i) {
        float t = float(i) / float(steps);
        float s = std::sin(t * 6.2831853f);
        if ((sinTbl & 2) && s < 0.0f) s = 0.0f;
        if (sinTbl & 1) s = (s >= 0.0f) ? (s * s) : -(s * s);
        float px = r.getX() + 3.0f + t * (r.getWidth() - 6.0f);
        float py = midY - s * amp;
        if (i == 0) wp.startNewSubPath(px, py);
        else        wp.lineTo(px, py);
    }
    g.setColour(col);
    g.strokePath(wp, juce::PathStrokeType(1.5f));
}

void Pss680Panel::drawFmFlowVisualizer(juce::Graphics& g, juce::Rectangle<float> r) const {
    const auto& vb = snap_.panel.activeVoiceBytes;
    const int modWave = (vb[10] >> 6) & 3;
    const int carWave = (vb[11] >> 6) & 3;
    const int modMul  = vb[0] & 0x0F;
    const int carMul  = vb[1] & 0x0F;
    const int modLvl  = std::clamp(99 - int(vb[2] & 0x7F), 0, 99);
    const int carLvl  = std::clamp(99 - int(vb[3] & 0x7F), 0, 99);
    const int modAr   = vb[6] & 0x3F;
    const int carAr   = vb[7] & 0x3F;
    const int modD2r  = vb[10] & 0x3F;
    const int carD2r  = vb[11] & 0x3F;
    const int fb      = (vb[14] >> 3) & 7;

    bool hov = (hoveredZoneId_ == "fm_vis_click");
    g.setColour(juce::Colour(0xFF0A1016));
    g.fillRoundedRectangle(r, 6.0f);
    g.setColour(hov ? kYamahaCyan : juce::Colour(0xFF223C48));
    g.drawRoundedRectangle(r, 6.0f, hov ? 1.4f : 1.0f);

    // Subtle oscilloscope grid
    g.setColour(juce::Colour(0x1622C9C0));
    for (float gx = r.getX() + 35.0f; gx < r.getRight() - 10.0f; gx += 35.0f) {
        g.drawVerticalLine(int(gx), r.getY() + 6.0f, r.getBottom() - 6.0f);
    }

    // Header inside visualizer
    g.setColour(kYamahaTeal);
    g.setFont(juce::FontOptions(9.0f, juce::Font::bold));
    g.drawText("2-OP FM TOPOLOGY  (CLICK FOR DEEP SYSEX MATRIX)", r.getX() + 10, r.getY() + 4, 290, 12, juce::Justification::left);

    // Operator boxes: [OP1 MODULATOR] ---> [OP2 CARRIER] ---> OUT
    juce::Rectangle<float> op1Box(r.getX() + 16, r.getY() + 26, 134, 62);
    juce::Rectangle<float> op2Box(r.getX() + 186, r.getY() + 26, 134, 62);

    // Feedback self-loop arc around OP1
    if (fb > 0) {
        juce::Path fbPath;
        float topY = r.getY() + 20.0f;
        fbPath.startNewSubPath(op1Box.getRight() - 18, op1Box.getY());
        fbPath.lineTo(op1Box.getRight() - 18, topY);
        fbPath.lineTo(op1Box.getX() + 14, topY);
        fbPath.lineTo(op1Box.getX() + 14, op1Box.getY());
        g.setColour(kYamahaAmber.withAlpha(0.35f + 0.09f * float(fb)));
        g.strokePath(fbPath, juce::PathStrokeType(1.6f));
    }

    // Modulation arrow OP1 -> OP2
    g.setColour(kYamahaAmber);
    float midArrowY = op1Box.getCentreY();
    g.drawLine(op1Box.getRight(), midArrowY, op2Box.getX() - 4.0f, midArrowY, 2.0f);
    juce::Path arrow;
    arrow.addTriangle(op2Box.getX(), midArrowY, op2Box.getX() - 7, midArrowY - 4, op2Box.getX() - 7, midArrowY + 4);
    g.fillPath(arrow);

    // Output arrow OP2 -> OUT
    g.setColour(kYamahaCyan);
    g.drawLine(op2Box.getRight(), midArrowY, r.getRight() - 10.0f, midArrowY, 2.0f);

    auto drawOpCard = [&](juce::Rectangle<float> box, const juce::String& name, int wave, int mul, int lvl,
                          const juce::String& extra, juce::Colour col) {
        g.setColour(juce::Colour(0xFF121C25));
        g.fillRoundedRectangle(box, 5.0f);
        g.setColour(col.withAlpha(0.75f));
        g.drawRoundedRectangle(box, 5.0f, 1.2f);
        g.setColour(col);
        g.setFont(juce::FontOptions(9.0f, juce::Font::bold));
        g.drawText(name, box.getX() + 6, box.getY() + 3, 80, 12, juce::Justification::left);
        g.setColour(kTextBright);
        g.drawText(extra, box.getX() + 72, box.getY() + 3, 56, 12, juce::Justification::right);

        drawMiniSinTblWave(g, { box.getX() + 6, box.getY() + 18, 48, 24 }, wave, col);

        g.setColour(kTextMuted.brighter(0.25f));
        g.setFont(juce::FontOptions(9.0f, juce::Font::bold));
        char info[40];
        std::snprintf(info, sizeof(info), "MUL x%s  LVL %d", mul == 0 ? "0.5" : std::to_string(mul).c_str(), lvl);
        g.drawText(info, box.getX() + 58, box.getY() + 19, 72, 13, juce::Justification::left);
        g.setColour(col.withAlpha(0.85f));
        g.drawText(pss680::sinTblName(wave), box.getX() + 58, box.getY() + 33, 72, 12, juce::Justification::left);

        // Mini level bar at bottom of card
        float frac = float(lvl) / 99.0f;
        g.setColour(juce::Colour(0xFF0A0E13));
        g.fillRoundedRectangle(box.getX() + 6, box.getBottom() - 9, box.getWidth() - 12, 4, 2.0f);
        g.setColour(col);
        g.fillRoundedRectangle(box.getX() + 6, box.getBottom() - 9, (box.getWidth() - 12) * frac, 4, 2.0f);
    };

    drawOpCard(op1Box, "OP1 MOD", modWave, modMul, modLvl, "FB " + juce::String(fb), kYamahaAmber);
    drawOpCard(op2Box, "OP2 CAR", carWave, carMul, carLvl, "OUT", kYamahaCyan);

    // Live Dual ADSDR Envelope Preview Graph at bottom of visualizer
    juce::Rectangle<float> envRect(r.getX() + 16, r.getY() + 96, r.getWidth() - 32, 48);
    g.setColour(juce::Colour(0xFF070C10));
    g.fillRoundedRectangle(envRect, 4.0f);
    g.setColour(juce::Colour(0xFF1A2B36));
    g.drawRoundedRectangle(envRect, 4.0f, 0.8f);

    auto drawEnv = [&](int ar, int d1r, int d1l, int d2r, int rr, float scale, juce::Colour col) {
        float x0 = envRect.getX() + 6.0f;
        float w  = envRect.getWidth() - 12.0f;
        float yBot = envRect.getBottom() - 5.0f;
        float h  = (envRect.getHeight() - 12.0f) * std::clamp(scale, 0.15f, 1.0f);

        float atkW = w * (0.04f + 0.24f * (1.0f - float(ar) / 63.0f));
        float d1W  = w * (0.12f + 0.22f * (1.0f - float(d1r) / 63.0f));
        float susY = yBot - h * (1.0f - float(d1l) / 15.0f);
        float d2Drop = float(d2r) / 63.0f * h * 0.55f;
        float endSusY = std::min(yBot, susY + d2Drop);
        float relW = w * (0.06f + 0.20f * (1.0f - float(rr) / 15.0f));

        float x1 = x0 + atkW;
        float x2 = std::min(x0 + w * 0.60f, x1 + d1W);
        float x3 = x0 + w * 0.78f;
        float x4 = std::min(x0 + w, x3 + relW);

        juce::Path ep;
        ep.startNewSubPath(x0, yBot);
        ep.lineTo(x1, yBot - h);
        ep.lineTo(x2, susY);
        ep.lineTo(x3, endSusY);
        ep.lineTo(x4, yBot);

        g.setColour(col);
        g.strokePath(ep, juce::PathStrokeType(1.6f));
    };

    drawEnv(modAr, vb[8] & 0x3F, (vb[12] >> 4) & 0x0F, modD2r, vb[12] & 0x0F, float(modLvl) / 99.0f, kYamahaAmber.withAlpha(0.85f));
    drawEnv(carAr, vb[9] & 0x3F, (vb[13] >> 4) & 0x0F, carD2r, vb[13] & 0x0F, float(carLvl) / 99.0f, kYamahaCyan);

    g.setColour(kTextMuted);
    g.setFont(juce::FontOptions(8.0f, juce::Font::bold));
    g.drawText("EG ENVELOPE (AMBER: MOD / CYAN: CAR)", envRect.getX() + 6, envRect.getY() + 2, 220, 10, juce::Justification::left);
}

void Pss680Panel::drawDeepFmMatrix(juce::Graphics& g, juce::Rectangle<float> r) const {
    const auto& vb = snap_.panel.activeVoiceBytes;
    g.setColour(kTextMuted.brighter(0.12f));
    g.setFont(juce::FontOptions(8.8f, juce::Font::bold));
    g.drawText("DRAG VERTICALLY OR CLICK WAVE  |  72-BYTE SYSEX -> BANK " +
               juce::String(snap_.activeEditBank + 1),
               r.getX() + 12, r.getY() + 26, r.getWidth() - 24, 14, juce::Justification::left);

    for (int i = 0; i < 18; ++i) {
        const auto& sp = kDeepParams[size_t(i)];
        auto cr = deepParamRects_[size_t(i)];
        int val = readDeepParamValue(i, vb);
        bool hov = (hoveredDeepParam_ == i || draggingDeepParam_ == i);

        juce::Colour acc = (std::string(sp.group) == "OP1") ? kYamahaAmber
                         : (std::string(sp.group) == "OP2") ? kYamahaCyan : kYamahaTeal;

        g.setColour(hov ? juce::Colour(0xFF192732) : juce::Colour(0xFF0E151C));
        g.fillRoundedRectangle(cr, 5.0f);
        g.setColour(hov ? acc : acc.withAlpha(0.40f));
        g.drawRoundedRectangle(cr.reduced(0.5f), 5.0f, hov ? 1.4f : 1.0f);

        // Group badge bar at top
        g.setColour(acc.withAlpha(0.85f));
        g.fillRoundedRectangle(cr.getX() + 4, cr.getY() + 3, cr.getWidth() - 8, 2.5f, 1.0f);

        g.setColour(acc.brighter(0.2f));
        g.setFont(juce::FontOptions(8.2f, juce::Font::bold));
        g.drawFittedText(sp.label, cr.reduced(2, 0).withTrimmedTop(7).withHeight(13).toNearestInt(),
                         juce::Justification::centred, 1);

        if (sp.isWaveform) {
            drawMiniSinTblWave(g, { cr.getX() + 5, cr.getY() + 23, cr.getWidth() - 10, 26 }, val, acc);
            g.setColour(kTextBright);
            g.setFont(juce::FontOptions(8.2f, juce::Font::bold));
            g.drawFittedText(pss680::sinTblName(val),
                             cr.reduced(2, 0).withTrimmedTop(53).withHeight(14).toNearestInt(),
                             juce::Justification::centred, 1);
        } else {
            g.setColour(kTextBright);
            g.setFont(juce::FontOptions(17.0f, juce::Font::bold));
            g.drawText(juce::String(val), cr.reduced(2, 0).withTrimmedTop(24).withHeight(24).toNearestInt(),
                       juce::Justification::centred);

            // Progress bar
            float frac = float(val) / std::max(1.0f, float(sp.maxVal));
            juce::Rectangle<float> bar(cr.getX() + 6, cr.getBottom() - 13, cr.getWidth() - 12, 6);
            g.setColour(juce::Colour(0xFF070A0E));
            g.fillRoundedRectangle(bar, 2.5f);
            g.setColour(acc);
            g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * frac), 2.5f);
        }
    }
}

void Pss680Panel::drawDrumPadsBay(juce::Graphics& g) const {
    drawSectionFrame(g, kBay4Drums, "HAND PERCUSSION  |  YM3419B 12-BIT PCM", kYamahaAmber, "8 PADS x 4 SETS");

    static const char* kSetNames[4] = { "SET A", "SET B", "SET C", "SET D" };
    static const char* kSetSub[4]   = { "ACOUSTIC", "ROCK/ELEC", "LATIN 1", "LATIN 2" };
    for (int s = 0; s < 4; ++s) {
        bool active = (snap_.panel.drumPadSet == uint8_t(s));
        drawHardwareButton(g, { 1068.0f + s * 88.0f, 82.0f, 82, 34 },
                           kSetNames[s], kSetSub[s], juce::Colour(0xFF28303B),
                           active, kYamahaAmber, hoveredZoneId_ == "dset_" + std::to_string(s));
    }

    for (int p = 0; p < 8; ++p) {
        int col = p % 4, row = p / 4;
        juce::Rectangle<float> pr(1068.0f + col * 88.0f, 126.0f + row * 120.0f, 82, 110);
        float glow = snap_.padGlow[size_t(p)];
        bool hov = (hoveredZoneId_ == "pad_" + std::to_string(p));

        // Molded rubber pad recess shadow
        g.setColour(juce::Colour(0xAA000000));
        g.fillRoundedRectangle(pr.translated(0, 2.5f), 9.0f);

        // Tactile rubber pad surface with radial strike glow
        juce::Colour baseTop = juce::Colour(0xFF2A303B).interpolatedWith(kYamahaAmber, glow * 0.48f);
        juce::Colour baseBot = juce::Colour(0xFF1A1E25).interpolatedWith(kYamahaTeal, glow * 0.35f);
        if (hov) baseTop = baseTop.brighter(0.14f);
        g.setGradientFill(juce::ColourGradient(baseTop, pr.getX(), pr.getY(), baseBot, pr.getX(), pr.getBottom(), false));
        g.fillRoundedRectangle(pr, 9.0f);

        // Recessed rubber strike rim
        g.setColour(glow > 0.05f ? kYamahaAmber.withAlpha(0.95f) : (hov ? kYamahaCyan : juce::Colour(0xFF3E4756)));
        g.drawRoundedRectangle(pr.reduced(0.8f), 9.0f, glow > 0.05f ? 2.0f : 1.1f);
        g.setColour(juce::Colour(0x28FFFFFF));
        g.drawRoundedRectangle(pr.reduced(4.0f), 6.5f, 0.8f);

        // Circular acoustic drum target motif in center of pad
        auto c = juce::Point<float>(pr.getCentreX(), pr.getY() + 44.0f);
        float ringR = 22.0f;
        if (glow > 0.05f) {
            g.setColour(kYamahaAmber.withAlpha(glow * 0.35f));
            g.fillEllipse(c.x - ringR - 5, c.y - ringR - 5, (ringR + 5) * 2, (ringR + 5) * 2);
        }
        g.setColour(juce::Colour(0xFF11151B));
        g.fillEllipse(c.x - ringR, c.y - ringR, ringR * 2, ringR * 2);
        g.setColour(glow > 0.05f ? kYamahaAmber : juce::Colour(0xFF475264));
        g.drawEllipse(c.x - ringR, c.y - ringR, ringR * 2, ringR * 2, 1.4f);
        g.drawEllipse(c.x - ringR * 0.55f, c.y - ringR * 0.55f, ringR * 1.1f, ringR * 1.1f, 0.9f);

        // Pad index badge inside drum circle
        g.setColour(glow > 0.05f ? juce::Colours::white : kYamahaAmber.withAlpha(0.9f));
        g.setFont(juce::FontOptions(13.0f, juce::Font::bold));
        g.drawText(juce::String(p + 1), int(c.x - 14), int(c.y - 9), 28, 18, juce::Justification::centred);

        // Drum name silkscreen at bottom of pad
        g.setColour(kTextBright);
        g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
        g.drawFittedText(pss680::drumPadName(snap_.panel.drumPadSet, p),
                         pr.reduced(4.0f, 0.0f).withTrimmedTop(74.0f).withHeight(28.0f).toNearestInt(),
                         juce::Justification::centred, 2);
    }
}

void Pss680Panel::drawStereoVuAndSpecs(juce::Graphics& g, juce::Rectangle<float> r) const {
    drawSectionFrame(g, r, "STEREO OUTPUT & HARDWARE TELEMETRY", kYamahaTeal, "LIVE SILICON BUS");

    // Dual 18-segment LED Stereo VU Meters
    auto drawVuRow = [&](float y, const char* ch, float peak) {
        g.setColour(kTextMuted);
        g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
        g.drawText(ch, r.getX() + 12, y - 1, 16, 13, juce::Justification::left);
        float db = (peak > 1e-4f) ? (20.0f * std::log10(peak)) : -60.0f;
        float norm = std::clamp((db + 42.0f) / 42.0f, 0.0f, 1.0f);
        constexpr int kSegs = 22;
        int lit = int(std::round(norm * kSegs));
        float sx = r.getX() + 30.0f;
        float sw = (r.getWidth() - 44.0f) / float(kSegs);
        for (int i = 0; i < kSegs; ++i) {
            juce::Colour col = (i >= 18) ? kLedRed : (i >= 14 ? kYamahaAmber : kLedGreen);
            juce::Rectangle<float> seg(sx + i * sw, y, sw - 2.5f, 10.0f);
            g.setColour(i < lit ? col : col.withAlpha(0.13f));
            g.fillRoundedRectangle(seg, 2.0f);
        }
    };
    drawVuRow(r.getY() + 34.0f, "L", snap_.panel.peakL);
    drawVuRow(r.getY() + 50.0f, "R", snap_.panel.peakR);

    // Hardware Architecture Silicon Status Cards (2x2 grid)
    juce::Rectangle<float> cardsArea(r.getX() + 12, r.getY() + 68, r.getWidth() - 24, 56);
    float cw = (cardsArea.getWidth() - 8.0f) * 0.5f;
    float ch = 25.0f;
    auto drawSpecPill = [&](float x, float y, const juce::String& k, const juce::String& v, juce::Colour vc) {
        juce::Rectangle<float> pr(x, y, cw, ch);
        g.setColour(juce::Colour(0xFF10151C));
        g.fillRoundedRectangle(pr, 4.0f);
        g.setColour(juce::Colour(0xFF252E3C));
        g.drawRoundedRectangle(pr, 4.0f, 0.8f);
        g.setColour(kTextMuted);
        g.setFont(juce::FontOptions(8.5f, juce::Font::bold));
        g.drawText(k, x + 7, y + 6, 56, 13, juce::Justification::left);
        g.setColour(vc);
        g.drawText(v, x + 60, y + 6, cw - 66, 13, juce::Justification::right);
    };

    drawSpecPill(cardsArea.getX(), cardsArea.getY(), "CPU / ROM", "65C02  256 KB", kTextBright);
    drawSpecPill(cardsArea.getX() + cw + 8, cardsArea.getY(), "OPU FM", "YM3420 @ 57.3k", kYamahaCyan);
    drawSpecPill(cardsArea.getX(), cardsArea.getY() + 30, "RYP7 PCM", "YM3419 @ 23.8k", kYamahaAmber);
    drawSpecPill(cardsArea.getX() + cw + 8, cardsArea.getY() + 30, "CHORUS",
                 snap_.panel.stereoChorusHw ? "PORT D $031B ON" : "BYPASSED",
                 snap_.panel.stereoChorusHw ? kYamahaCyan : kTextMuted);
}

void Pss680Panel::drawPitchWheelWell(juce::Graphics& g, juce::Rectangle<float> r) const {
    drawSectionFrame(g, { 14, 524, 104, 232 }, "PITCH", kYamahaTeal);

    // Graduated scale ticks beside wheel
    for (int t = -2; t <= 2; ++t) {
        float ty = r.getCentreY() - float(t) * (r.getHeight() * 0.19f);
        g.setColour(t == 0 ? kYamahaCyan : kTextMuted.withAlpha(0.55f));
        g.drawHorizontalLine(int(ty), r.getX() + 2, r.getX() + 10);
        g.drawHorizontalLine(int(ty), r.getRight() - 10, r.getRight() - 2);
    }

    // Recessed slot
    juce::Rectangle<float> slot = r.reduced(14.0f, 10.0f);
    g.setColour(juce::Colour(0xFF07090C));
    g.fillRoundedRectangle(slot, 8.0f);
    g.setColour(juce::Colour(0xFF28303E));
    g.drawRoundedRectangle(slot, 8.0f, 1.2f);

    // 3D cylindrical shaded wheel with knurled horizontal ridges
    juce::Rectangle<float> wheel = slot.reduced(5.0f, 6.0f);
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xFF151920), wheel.getX(), wheel.getY(),
                                           juce::Colour(0xFF151920), wheel.getX(), wheel.getBottom(), false));
    g.fillRoundedRectangle(wheel, 5.0f);
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xFF3E4654), wheel.getX(), wheel.getCentreY() - 26,
                                           juce::Colour(0xFF1A2029), wheel.getX(), wheel.getBottom(), false));
    g.fillRoundedRectangle(wheel.reduced(1.0f), 4.5f);

    float ridgeSpacing = 7.0f;
    float centerY = wheel.getCentreY() - snap_.pitchBend * (wheel.getHeight() * 0.36f);
    for (float ry = wheel.getY() + 8.0f; ry < wheel.getBottom() - 8.0f; ry += ridgeSpacing) {
        g.setColour(juce::Colour(0x40000000));
        g.drawHorizontalLine(int(ry), wheel.getX() + 4, wheel.getRight() - 4);
    }

    // Glowing cyan center thumb notch
    juce::Rectangle<float> notch(wheel.getX() + 3.0f, centerY - 6.0f, wheel.getWidth() - 6.0f, 12.0f);
    g.setColour(juce::Colour(0xAA000000));
    g.fillRoundedRectangle(notch.translated(0, 1.5f), 3.0f);
    g.setColour(kYamahaTeal);
    g.fillRoundedRectangle(notch, 3.0f);
    g.setColour(kYamahaCyan);
    g.fillRect(notch.getX() + 4.0f, centerY - 1.0f, notch.getWidth() - 8.0f, 2.0f);

    // Octave - / + & Panic buttons below pitch wheel
    drawHardwareButton(g, { 24, 700, 40, 24 }, "OCT-", {}, juce::Colour(0xFF28303B),
                       qwertyOctaveOffset_ < 0, kYamahaCyan, hoveredZoneId_ == "oct_down");
    drawHardwareButton(g, { 68, 700, 40, 24 }, "OCT+", {}, juce::Colour(0xFF28303B),
                       qwertyOctaveOffset_ > 0, kYamahaCyan, hoveredZoneId_ == "oct_up");
    drawHardwareButton(g, { 24, 728, 84, 22 }, "ALL OFF", {}, juce::Colour(0xFF5A2528),
                       false, kLedRed, hoveredZoneId_ == "panic");
}

void Pss680Panel::drawKeyboard(juce::Graphics& g, juce::Rectangle<float> r) const {
    // Keybed dark surround frame
    juce::Rectangle<float> frame = r.expanded(4.0f, 6.0f);
    g.setColour(juce::Colour(0xFF0A0D12));
    g.fillRoundedRectangle(frame, 6.0f);
    g.setColour(kPanelBorder);
    g.drawRoundedRectangle(frame, 6.0f, 1.0f);

    // Classic crimson felt strip along top of keybed
    g.setColour(juce::Colour(0xFF6B161C));
    g.fillRect(r.getX(), r.getY() - 3.0f, r.getWidth(), 4.0f);

    const int numWhite = 36; // C2..C7
    const float wkW = r.getWidth() / float(numWhite);
    const float wkH = r.getHeight();
    const bool abcActive = (snap_.panel.seqLeds & 0xC0) != 0; // Single Finger or Fingered active

    // Draw 36 sculpted warm-ivory white keys
    int wIdx = 0;
    for (int k = 0; k < 61; ++k) {
        if (isBlackKey(k % 12)) continue;
        juce::Rectangle<float> kr(r.getX() + wIdx * wkW + 0.5f, r.getY() + 1.0f, wkW - 1.3f, wkH - 2.0f);
        bool down = snap_.keysDown[size_t(k)];

        if (down) {
            g.setGradientFill(juce::ColourGradient(kYamahaCyan, kr.getX(), kr.getY(),
                                                   kYamahaTeal.darker(0.12f), kr.getX(), kr.getBottom(), false));
        } else {
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xFFF7F8FA), kr.getX(), kr.getY(),
                                                   juce::Colour(0xFFDDE2EA), kr.getX(), kr.getBottom(), false));
        }
        g.fillRoundedRectangle(kr, 3.0f);

        // Top cast shadow under crimson felt
        g.setGradientFill(juce::ColourGradient(juce::Colour(0x40000000), kr.getX(), kr.getY(),
                                               juce::Colour(0x00000000), kr.getX(), kr.getY() + 12.0f, false));
        g.fillRect(kr.withHeight(12.0f));

        // Bottom ivory lip bevel
        g.setColour(down ? kYamahaTeal.darker(0.35f) : juce::Colour(0xFFB5BDC8));
        g.fillRoundedRectangle(kr.getX(), kr.getBottom() - 6.0f, kr.getWidth(), 6.0f, 2.5f);

        // Auto-Bass-Chord left-hand split zone indicator strip (C2..F#3, keys 0..18)
        if (abcActive && k <= 18) {
            g.setColour(kYamahaAmber.withAlpha(0.75f));
            g.fillRect(kr.getX() + 1.5f, kr.getY() + 2.0f, kr.getWidth() - 3.0f, 3.0f);
        }

        // C2..C7 octave markers
        if ((k % 12) == 0) {
            int oct = 2 + (k / 12);
            g.setColour(down ? juce::Colour(0xFF0A2424) : juce::Colour(0xFF566070));
            g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
            g.drawText("C" + juce::String(oct), kr.getX(), kr.getBottom() - 22.0f, kr.getWidth(), 14.0f, juce::Justification::centred);
        }
        ++wIdx;
    }

    // Draw 25 glossy sculpted ebony black keys
    wIdx = 0;
    for (int k = 0; k < 61; ++k) {
        if (!isBlackKey(k % 12)) { ++wIdx; continue; }
        float bw = wkW * 0.62f;
        float bh = wkH * 0.61f;
        float bx = r.getX() + wIdx * wkW - bw * 0.5f;
        juce::Rectangle<float> br(bx, r.getY() + 1.0f, bw, bh);
        bool down = snap_.keysDown[size_t(k)];

        // Cast shadow on white keys
        g.setColour(juce::Colour(0x55000000));
        g.fillRoundedRectangle(br.translated(2.0f, 3.0f), 3.0f);

        if (down) {
            g.setGradientFill(juce::ColourGradient(kYamahaCyan, br.getX(), br.getY(),
                                                   kYamahaTeal.darker(0.35f), br.getX(), br.getBottom(), false));
            g.fillRoundedRectangle(br, 3.0f);
        } else {
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xFF2E343E), br.getX(), br.getY(),
                                                   juce::Colour(0xFF0E1116), br.getX(), br.getBottom(), false));
            g.fillRoundedRectangle(br, 3.0f);
            // Glossy bevel front face of black key
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xFF3E4654), br.getX() + 2, br.getY() + 2,
                                                   juce::Colour(0xFF1A1E26), br.getX() + 2, br.getBottom() - 10, false));
            g.fillRoundedRectangle(br.reduced(2.2f, 2.0f).withTrimmedBottom(9.0f), 2.0f);
            g.setColour(juce::Colour(0x28FFFFFF));
            g.drawLine(br.getX() + 3.0f, br.getY() + 2.5f, br.getRight() - 3.0f, br.getY() + 2.5f, 1.0f);
        }
    }
}

void Pss680Panel::paint(juce::Graphics& g) {
    const float sx = float(getWidth()) / float(kLogicalW);
    const float sy = float(getHeight()) / float(kLogicalH);
    g.saveState();
    g.addTransform(juce::AffineTransform::scale(sx, sy));

    // Main brushed dark Yamaha PortaSound chassis
    g.setGradientFill(juce::ColourGradient(kBgTop, 0, 0, kBgBot, 0, float(kLogicalH), false));
    g.fillRect(0, 0, kLogicalW, kLogicalH);

    // 1. Top Studio Utility Bar
    drawTopBar(g);

    // 2. BAY 1: Brand Plate + Rhythm Control + Function/MIDI
    drawBrandPlate(g, kBay1Brand);

    drawSectionFrame(g, kBay1Rhythm, "RHYTHM & AUTO-ACCOMPANIMENT", kYamahaRed, "100 STYLES");
    drawHardwareButton(g, {  24, 170, 136, 40 }, "START / STOP", "RHYTHM", juce::Colour(0xFF9C2925),
                       snap_.panel.rhythmPlaying, kLedRed, hoveredZoneId_ == "rhy_start", true);
    drawHardwareButton(g, { 168, 170, 138, 40 }, "SYNCHRO", "START", juce::Colour(0xFF28303C),
                       snap_.panel.synchroLed, kLedRed, hoveredZoneId_ == "rhy_sync", true);
    drawHardwareButton(g, {  24, 216, 136, 36 }, "INTRO / END", {}, juce::Colour(0xFF28303C),
                       false, kLedRed, hoveredZoneId_ == "rhy_intro");
    drawHardwareButton(g, { 168, 216, 138, 36 }, "DEMO SONG", {}, juce::Colour(0xFF19535E),
                       snap_.panel.demoPlaying, kYamahaCyan, hoveredZoneId_ == "rhy_demo");

    static const char* kFillMain[3] = { "FILL 1", "FILL 2", "FILL 3" };
    static const char* kFillSub[3]  = { "VAR A", "VAR B", "BREAK" };
    for (int f = 0; f < 3; ++f) {
        drawHardwareButton(g, { 24.0f + f * 96.0f, 258, 90, 32 }, kFillMain[f], kFillSub[f],
                           juce::Colour(0xFF252C36), false, kYamahaAmber, hoveredZoneId_ == "fill_" + std::to_string(f + 1));
    }

    // Verified Auto-Bass-Chord LEDs: 0x20=Normal, 0x80=Single Finger, 0x40=Fingered
    const bool accLeds[3] = {
        (snap_.panel.seqLeds & 0x20) != 0,
        (snap_.panel.seqLeds & 0x80) != 0,
        (snap_.panel.seqLeds & 0x40) != 0
    };
    static const char* kAccMain[3] = { "NORMAL", "1-FINGER", "FINGERED" };
    for (int m = 0; m < 3; ++m) {
        drawHardwareButton(g, { 24.0f + m * 96.0f, 296, 90, 32 }, kAccMain[m], {},
                           juce::Colour(0xFF252C36), accLeds[m], kLedRed, hoveredZoneId_ == "acc_" + std::to_string(m));
    }

    // Orchestration Mutes (bnk 0x80/0x40, eff 0x80/0x40)
    const bool orchLeds[4] = {
        (snap_.panel.bankLeds & 0x80) != 0,
        (snap_.panel.bankLeds & 0x40) != 0,
        (snap_.panel.effectLeds & 0x80) != 0,
        (snap_.panel.effectLeds & 0x40) != 0
    };
    static const char* kOrchNames[4] = { "RHY", "BASS", "CHD 1", "CHD 2" };
    for (int o = 0; o < 4; ++o) {
        drawHardwareButton(g, { 24.0f + o * 71.5f, 334, 67, 28 }, kOrchNames[o], {},
                           juce::Colour(0xFF212832), orchLeds[o], kLedGreen, hoveredZoneId_ == "orch_" + std::to_string(o));
    }

    drawSectionFrame(g, kBay1Func, "FUNCTION & MIDI CONTROL", kYamahaBlue, "USE -/+ TO EDIT");
    static const char* kFuncMain[6] = { "TEMPO", "RHY VOL", "TRANSP", "TUNING", "MIDI CH", "BULK TX" };
    static const char* kFuncSub[6]  = { "40-240", "9 0..8", "A -12/+12", "B 0..15", "C 01..16", "SYSEX OUT" };
    for (int fn = 0; fn < 6; ++fn) {
        int c = fn % 3, row = fn / 3;
        bool active = (snap_.panel.currentSynthParam == uint8_t(9 + fn));
        drawHardwareButton(g, { 24.0f + c * 96.0f, 412.0f + row * 48.0f, 90, 42 },
                           kFuncMain[fn], kFuncSub[fn], juce::Colour(0xFF232C3A),
                           active, kYamahaBlue.brighter(0.3f), hoveredZoneId_ == "func_" + std::to_string(fn));
    }

    // 3. BAY 2: Dual 7-Segment LED Bezel + Keypad + 6 Effects
    drawLedDisplayBezel(g, kBay2Led);

    drawSectionFrame(g, kBay2Keypad, "VOICE / STYLE SELECT & DATA ENTRY", kYamahaBlue, "00-99 DIRECT");
    drawHardwareButton(g, { 336, 242, 78, 36 }, "VOICE", {}, juce::Colour(0xFF1F4E66),
                       snap_.panel.voiceModeLed, kLedRed, hoveredZoneId_ == "mode_voice", true);
    drawHardwareButton(g, { 420, 242, 78, 36 }, "STYLE", {}, juce::Colour(0xFF6B3E22),
                       snap_.panel.styleModeLed, kLedRed, hoveredZoneId_ == "mode_style", true);
    drawHardwareButton(g, { 506, 242, 68, 36 }, "- DEC", {}, juce::Colour(0xFF2C3442),
                       false, kYamahaCyan, hoveredZoneId_ == "val_dec");
    drawHardwareButton(g, { 582, 242, 70, 36 }, "+ INC", {}, juce::Colour(0xFF2C3442),
                       false, kYamahaCyan, hoveredZoneId_ == "val_inc");

    for (int d = 0; d < 10; ++d) {
        int col = d % 5, row = d / 5;
        drawHardwareButton(g, { 336.0f + col * 64.0f, 286.0f + row * 40.0f, 58, 34 },
                           juce::String(d), {}, juce::Colour(0xFF29313D),
                           false, kYamahaCyan, hoveredZoneId_ == "digit_" + std::to_string(d));
    }

    drawSectionFrame(g, kBay2Fx, "DIGITAL EFFECTS & STEREO CHORUS", kYamahaTeal, "HARDWARE DSP");
    static const char* kFxSub[6] = { "LFO PM", "EG REL", "OPU EG", "GLIDE", "HW $031B", "HARMONY" };
    for (int e = 0; e < 6; ++e) {
        int col = e % 3, row = e / 3;
        bool on = (snap_.panel.effectLeds & (1u << e)) != 0;
        juce::Colour body = (e == 4) ? juce::Colour(0xFF1A3A40) : juce::Colour(0xFF262D38);
        juce::Colour led  = (e == 4) ? kYamahaCyan : kLedRed;
        drawHardwareButton(g, { 336.0f + col * 107.0f, 412.0f + row * 48.0f, 101, 42 },
                           pss680::effectName(e), kFxSub[e], body, on, led,
                           hoveredZoneId_ == "eff_" + std::to_string(e));
    }

    // 4. BAY 3: Digital Synthesizer / Deep FM SysEx Matrix + Custom Banks
    drawSectionFrame(g, kBay3Synth,
                     centerView_ == CenterView::Hardware ? "DIGITAL SYNTHESIZER  |  YM3420BF 2-OP FM"
                                                         : "DEEP FM SYSEX MATRIX (HIDDEN YM3420 PARAMS)",
                     centerView_ == CenterView::Hardware ? kYamahaTeal : kYamahaAmber,
                     centerView_ == CenterView::Hardware ? "2-OP + 4 WAVES" : "F0 43 76 00 ... F7");

    if (centerView_ == CenterView::Hardware) {
        drawFmFlowVisualizer(g, fmVisRect_);

        const auto& vb = snap_.panel.activeVoiceBytes;
        char synSubBuf[6][24];
        std::snprintf(synSubBuf[0], 24, "AR %u / %u", unsigned(vb[6] & 0x3F), unsigned(vb[7] & 0x3F));
        std::snprintf(synSubBuf[1], 24, "D2R %u / %u", unsigned(vb[10] & 0x3F), unsigned(vb[11] & 0x3F));
        std::snprintf(synSubBuf[2], 24, "MUL x%u / x%u", unsigned(vb[0] & 0x0F), unsigned(vb[1] & 0x0F));
        std::snprintf(synSubBuf[3], 24, "CAR LVL %d", std::clamp(99 - int(vb[3] & 0x7F), 0, 99));
        std::snprintf(synSubBuf[4], 24, "OP1 FB %u / 7", unsigned((vb[14] >> 3) & 7));
        std::snprintf(synSubBuf[5], 24, "MOD LVL %d", std::clamp(99 - int(vb[2] & 0x7F), 0, 99));

        static const char* kSynMain[6] = { "SPECTRUM", "DECAY", "FREQUENCY", "TOTAL LVL", "FEEDBACK", "MOD LEVEL" };
        for (int i = 0; i < 6; ++i) {
            int col = i % 3, row = i / 3;
            bool active = (i == 0 && (snap_.panel.currentSynthParam == 0 || snap_.panel.currentSynthParam == 1)) ||
                          (i == 1 && (snap_.panel.currentSynthParam == 2 || snap_.panel.currentSynthParam == 3)) ||
                          (i == 2 && (snap_.panel.currentSynthParam == 4 || snap_.panel.currentSynthParam == 5)) ||
                          (i == 3 && snap_.panel.currentSynthParam == 8) ||
                          (i == 4 && snap_.panel.currentSynthParam == 6) ||
                          (i == 5 && snap_.panel.currentSynthParam == 7);
            drawHardwareButton(g, { 684.0f + col * 118.0f, 246.0f + row * 58.0f, 112, 50 },
                               kSynMain[i], synSubBuf[i], juce::Colour(0xFF1D3542),
                               active, kYamahaCyan, hoveredZoneId_ == "syn_" + std::to_string(i), true);
        }
    } else {
        drawDeepFmMatrix(g, kBay3Synth);
    }

    drawSectionFrame(g, kBay3Banks, "CUSTOM VOICE MEMORY (TC5565 8 KB NVRAM)", kYamahaAmber, "BANKS B1-B5");
    for (int b = 0; b < 5; ++b) {
        bool isBank = (snap_.panel.currentVoice == uint8_t(250 + b));
        drawHardwareButton(g, { 684.0f + b * 56.0f, 412.0f, 50, 44 },
                           "B" + juce::String(b + 1), "USER", juce::Colour(0xFF28303D),
                           isBank, kLedRed, hoveredZoneId_ == "bank_" + std::to_string(b + 1));
    }
    drawHardwareButton(g, { 966.0f, 412.0f, 68, 44 }, "STORE", "SAVE", juce::Colour(0xFF8C2724),
                       false, kLedRed, hoveredZoneId_ == "bank_store", true);

    // Quick toggle banner at bottom of Custom Voice Memory bay
    juce::Rectangle<float> banner(684.0f, 466.0f, 350.0f, 36.0f);
    bool bHov = (hoveredZoneId_ == "deep_banner_btn");
    g.setColour(bHov ? juce::Colour(0xFF1F3840) : juce::Colour(0xFF111C24));
    g.fillRoundedRectangle(banner, 5.0f);
    g.setColour(centerView_ == CenterView::DeepSynth ? kYamahaAmber : kYamahaTeal);
    g.drawRoundedRectangle(banner.reduced(0.5f), 5.0f, 1.1f);
    g.setColour(kTextBright);
    g.setFont(juce::FontOptions(9.8f, juce::Font::bold));
    g.drawText(centerView_ == CenterView::Hardware
                   ? "OPEN DEEP FM SYSEX EDITOR  |  SIN_TBL, DT1, D1R, D2R & RR"
                   : "RETURN TO 2-OP FM BLOCK DIAGRAM & HARDWARE SYNTH PANEL",
               banner.reduced(6.0f, 2.0f).toNearestInt(), juce::Justification::centred);

    // 5. BAY 4: 8 Hand Percussion Pads + Stereo VU & Hardware Telemetry
    drawDrumPadsBay(g);
    drawStereoVuAndSpecs(g, kBay4Meters);

    // 6. Lower Performance Deck: Pitch Bend Wheel + 61-Key Sculpted Keybed
    drawPitchWheelWell(g, pitchWheelRect_);
    drawKeyboard(g, keyboardRect_);

    // 7. Bottom Status Bar
    g.setColour(kTopBarBg);
    g.fillRect(0.0f, float(kLogicalH - 22), float(kLogicalW), 22.0f);
    g.setColour(juce::Colour(0xFF232B36));
    g.fillRect(0.0f, float(kLogicalH - 22), float(kLogicalW), 1.0f);
    g.setColour(kTextMuted);
    g.setFont(juce::FontOptions(10.0f));
    g.drawText(snap_.statusText, 16, kLogicalH - 19, 760, 16, juce::Justification::left);
    g.drawText("QWERTY: Z-M / Q-P  |  [ / ] OCTAVE (" + juce::String(qwertyOctaveOffset_ >= 0 ? "+" : "") +
               juce::String(qwertyOctaveOffset_) + ")  |  WHEEL: DATA +/-  |  MIDI + SYSEX ACTIVE",
               780, kLogicalH - 19, kLogicalW - 796, 16, juce::Justification::right);

    g.restoreState();
}

int Pss680Panel::hitTestKeyboard(juce::Point<float> pt) const {
    if (!keyboardRect_.contains(pt)) return -1;
    const float wkW = keyboardRect_.getWidth() / 36.0f;
    const float bw  = wkW * 0.62f;
    const float bh  = keyboardRect_.getHeight() * 0.61f;

    int wIdx = 0;
    for (int k = 0; k < 61; ++k) {
        if (!isBlackKey(k % 12)) { ++wIdx; continue; }
        juce::Rectangle<float> br(keyboardRect_.getX() + wIdx * wkW - bw * 0.5f,
                                  keyboardRect_.getY(), bw, bh);
        if (br.contains(pt)) return k;
    }
    wIdx = 0;
    for (int k = 0; k < 61; ++k) {
        if (isBlackKey(k % 12)) continue;
        juce::Rectangle<float> kr(keyboardRect_.getX() + wIdx * wkW, keyboardRect_.getY(), wkW, keyboardRect_.getHeight());
        if (kr.contains(pt)) return k;
        ++wIdx;
    }
    return -1;
}

void Pss680Panel::mouseDown(const juce::MouseEvent& e) {
    if (qwertyEnabled_) grabKeyboardFocus();
    auto pt = toLogical(e.position);

    if (masterKnobRect_.expanded(6.0f).contains(pt)) {
        if (e.mods.isPopupMenu() || e.mods.isAltDown()) {
            proc_.midiCc().showMenu("master_volume", *this);
            return;
        }
        proc_.uiBeginParamGesture("master_volume");
        draggingMaster_ = true;
        dragStartY_ = pt.y;
        dragStartMaster_ = snap_.masterVolume;
        return;
    }
    if (pitchWheelRect_.contains(pt)) {
        if (e.mods.isPopupMenu() || e.mods.isAltDown()) {
            proc_.midiCc().showMenu("pitch_bend", *this);
            return;
        }
        proc_.uiBeginParamGesture("pitch_bend");
        draggingPitch_ = true;
        float norm = -((pt.y - pitchWheelRect_.getCentreY()) / (pitchWheelRect_.getHeight() * 0.38f));
        proc_.uiSetPitchBend(norm);
        return;
    }

    int k = hitTestKeyboard(pt);
    if (k >= 0) {
        heldMouseKey_ = k;
        proc_.uiSetKeyboardKey(k, true);
        return;
    }

    if (centerView_ == CenterView::DeepSynth) {
        const auto& vb = snap_.panel.activeVoiceBytes;
        for (int i = 0; i < 18; ++i) {
            if (deepParamRects_[size_t(i)].contains(pt)) {
                draggingDeepParam_ = i;
                dragStartY_ = pt.y;
                dragStartDeepVal_ = readDeepParamValue(i, vb);
                if (kDeepParams[size_t(i)].isWaveform) {
                    writeDeepParamValue(i, (dragStartDeepVal_ + 1) & 3);
                }
                return;
            }
        }
    }

    for (const auto& z : zones_) {
        if (z.onlyHardwareView && centerView_ != CenterView::Hardware) continue;
        if (z.onlyDeepView && centerView_ != CenterView::DeepSynth) continue;
        if (z.rect.contains(pt)) {
            if (z.onClick) z.onClick();
            return;
        }
    }
}

void Pss680Panel::mouseDrag(const juce::MouseEvent& e) {
    auto pt = toLogical(e.position);
    const float fineScale = e.mods.isShiftDown() ? 0.25f : 1.0f;
    if (draggingMaster_) {
        float delta = ((dragStartY_ - pt.y) / 110.0f) * fineScale;
        proc_.uiSetMasterVolume(std::clamp(dragStartMaster_ + delta * 1.5f, 0.0f, 1.5f));
        return;
    }
    if (draggingPitch_) {
        float norm = -((pt.y - pitchWheelRect_.getCentreY()) / (pitchWheelRect_.getHeight() * 0.38f));
        proc_.uiSetPitchBend(norm);
        return;
    }
    if (draggingDeepParam_ >= 0 && !kDeepParams[size_t(draggingDeepParam_)].isWaveform) {
        int maxV = kDeepParams[size_t(draggingDeepParam_)].maxVal;
        float delta = ((dragStartY_ - pt.y) / 120.0f) * fineScale;
        int nextVal = std::clamp(dragStartDeepVal_ + int(std::lround(delta * float(maxV))), 0, maxV);
        writeDeepParamValue(draggingDeepParam_, nextVal);
        return;
    }
    if (heldMouseKey_ >= 0) {
        int k = hitTestKeyboard(pt);
        if (k >= 0 && k != heldMouseKey_) {
            proc_.uiSetKeyboardKey(heldMouseKey_, false);
            heldMouseKey_ = k;
            proc_.uiSetKeyboardKey(heldMouseKey_, true);
        }
    }
}

void Pss680Panel::mouseUp(const juce::MouseEvent&) {
    if (draggingPitch_) {
        draggingPitch_ = false;
        proc_.uiSetPitchBend(0.0f);
        proc_.uiEndParamGesture("pitch_bend");
    }
    if (draggingMaster_) {
        draggingMaster_ = false;
        proc_.uiEndParamGesture("master_volume");
    }
    draggingDeepParam_ = -1;
    if (heldMouseKey_ >= 0) {
        proc_.uiSetKeyboardKey(heldMouseKey_, false);
        heldMouseKey_ = -1;
    }
}

void Pss680Panel::mouseDoubleClick(const juce::MouseEvent& e) {
    auto pt = toLogical(e.position);
    if (masterKnobRect_.expanded(6.0f).contains(pt)) {
        proc_.uiSetMasterVolume(0.90f);
        return;
    }
    if (pitchWheelRect_.contains(pt)) {
        proc_.uiSetPitchBend(0.0f);
        return;
    }
    if (centerView_ == CenterView::DeepSynth) {
        for (int i = 0; i < 18; ++i) {
            if (deepParamRects_[size_t(i)].contains(pt)) {
                writeDeepParamValue(i, kDeepParams[size_t(i)].isWaveform ? 0 : kDeepParams[size_t(i)].maxVal / 2);
                return;
            }
        }
    }
}

void Pss680Panel::mouseMove(const juce::MouseEvent& e) {
    auto pt = toLogical(e.position);
    std::string nextHover;
    int nextDeep = -1;

    if (onHoverInfo) {
        if (masterKnobRect_.expanded(6.0f).contains(pt)) {
            auto& cc = proc_.midiCc();
            onHoverInfo("Master Volume", juce::String(juce::roundToInt(snap_.masterVolume * 100.0f)) + "%",
                        cc.assignment("master_volume"), cc.isLocked("master_volume"),
                        cc.isLearning("master_volume"), "PSS-680 analog output level (double-click to reset)");
        } else if (pitchWheelRect_.contains(pt)) {
            auto& cc = proc_.midiCc();
            onHoverInfo("Pitch Bend Wheel", juce::String::formatted("%+.0f%%", snap_.pitchBend * 100.0f),
                        cc.assignment("pitch_bend"), cc.isLocked("pitch_bend"),
                        cc.isLearning("pitch_bend"), "Gate Array $1810 ADC pitch bender");
        } else {
            onHoverInfo({}, {}, -1, false, false, {});
        }
    }

    if (centerView_ == CenterView::DeepSynth) {
        for (int i = 0; i < 18; ++i) {
            if (deepParamRects_[size_t(i)].contains(pt)) { nextDeep = i; break; }
        }
    }
    for (const auto& z : zones_) {
        if (z.onlyHardwareView && centerView_ != CenterView::Hardware) continue;
        if (z.onlyDeepView && centerView_ != CenterView::DeepSynth) continue;
        if (z.rect.contains(pt)) { nextHover = z.id; break; }
    }
    if (nextHover != hoveredZoneId_ || nextDeep != hoveredDeepParam_) {
        hoveredZoneId_ = nextHover;
        hoveredDeepParam_ = nextDeep;
        repaint();
    }
}

void Pss680Panel::mouseExit(const juce::MouseEvent&) {
    if (onHoverInfo) onHoverInfo({}, {}, -1, false, false, {});
}

void Pss680Panel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!scrollWheelEnabled_) return;
    if (std::abs(wheel.deltaY) < 0.01f) return;
    auto pt = toLogical(e.position);
    int step = (wheel.deltaY > 0.0f) ? +1 : -1;

    if (masterKnobRect_.expanded(12.0f).contains(pt)) {
        proc_.uiSetMasterVolume(snap_.masterVolume + float(step) * 0.06f);
        return;
    }
    if (centerView_ == CenterView::DeepSynth) {
        for (int i = 0; i < 18; ++i) {
            if (deepParamRects_[size_t(i)].contains(pt)) {
                int cur = readDeepParamValue(i, snap_.panel.activeVoiceBytes);
                writeDeepParamValue(i, cur + step);
                return;
            }
        }
    }
    proc_.uiPressValueStep(step);
}

bool Pss680Panel::keyPressed(const juce::KeyPress& key) {
    if (!qwertyEnabled_) return false;
    int ch = std::toupper(key.getKeyCode());
    if (ch == '[') { qwertyOctaveOffset_ = std::max(-1, qwertyOctaveOffset_ - 1); repaint(); return true; }
    if (ch == ']') { qwertyOctaveOffset_ = std::min(2, qwertyOctaveOffset_ + 1); repaint(); return true; }
    int semi = qwertyCharToSemitone(ch);
    if (semi >= 0 && ch < 256 && !qwertyDown_[size_t(ch)]) {
        int k = std::clamp(semi + qwertyOctaveOffset_ * 12, 0, 60);
        qwertyDown_[size_t(ch)] = true;
        proc_.uiSetKeyboardKey(k, true);
        return true;
    }
    return false;
}

bool Pss680Panel::keyStateChanged(bool /*isKeyDown*/) {
    if (!qwertyEnabled_) return false;
    for (int ch = 32; ch < 127; ++ch) {
        if (qwertyDown_[size_t(ch)] && !juce::KeyPress::isKeyCurrentlyDown(ch)) {
            qwertyDown_[size_t(ch)] = false;
            int semi = qwertyCharToSemitone(ch);
            if (semi >= 0) {
                int k = std::clamp(semi + qwertyOctaveOffset_ * 12, 0, 60);
                proc_.uiSetKeyboardKey(k, false);
            }
        }
    }
    return true;
}

void Pss680Panel::showVoiceBrowser() {
    juce::PopupMenu root;
    for (int grp = 0; grp < 10; ++grp) {
        juce::PopupMenu sub;
        for (int i = 0; i < 10; ++i) {
            int idx = grp * 10 + i;
            char label[64];
            std::snprintf(label, sizeof(label), "%02d  %s  [%s]", idx, pss680::voiceName(idx), pss680::voiceCategory(idx));
            sub.addItem(idx + 1, label, true, snap_.panel.currentVoice == uint8_t(idx));
        }
        char grpTitle[32];
        std::snprintf(grpTitle, sizeof(grpTitle), "Voices %02d-%02d", grp * 10, grp * 10 + 9);
        root.addSubMenu(grpTitle, sub);
    }
    root.showMenuAsync(juce::PopupMenu::Options(), [this](int result) {
        if (result >= 1 && result <= 100) proc_.uiSelectVoice(result - 1);
    });
}

void Pss680Panel::showStyleBrowser() {
    juce::PopupMenu root;
    for (int grp = 0; grp < 10; ++grp) {
        juce::PopupMenu sub;
        for (int i = 0; i < 10; ++i) {
            int idx = grp * 10 + i;
            char label[64];
            std::snprintf(label, sizeof(label), "%02d  %s", idx, pss680::styleName(idx));
            sub.addItem(idx + 1, label, true, snap_.panel.currentStyle == uint8_t(idx));
        }
        char grpTitle[32];
        std::snprintf(grpTitle, sizeof(grpTitle), "Styles %02d-%02d", grp * 10, grp * 10 + 9);
        root.addSubMenu(grpTitle, sub);
    }
    root.showMenuAsync(juce::PopupMenu::Options(), [this](int result) {
        if (result >= 1 && result <= 100) proc_.uiSelectStyle(result - 1);
    });
}

void Pss680Panel::openRomChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select yamaha_pss680.zip or XE416D00/XE405B00 ROM file",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory),
        "*.zip;*.bin;*.rom");
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& fc) {
            auto f = fc.getResult();
            if (f.exists()) proc_.loadRomsFromFolderOrZip(f);
        });
}

void Pss680Panel::openSysexLoader() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Load Yamaha PSS-680 SysEx (.syx)",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*.syx");
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& fc) {
            auto f = fc.getResult();
            if (f.existsAsFile()) proc_.loadSysexFile(f);
        });
}

void Pss680Panel::openSysexSaver() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Save Custom Voice Bank SysEx (.syx)",
        juce::File::getSpecialLocation(juce::File::userDesktopDirectory).getChildFile("pss680_bank1.syx"), "*.syx");
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& fc) {
            auto f = fc.getResult();
            if (f != juce::File()) proc_.saveCustomBankSysexFile(f, snap_.activeEditBank);
        });
}

} // namespace pss680ui
