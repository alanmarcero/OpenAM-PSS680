#include "ui/Pss680EditorDeck.h"
#include <algorithm>
#include <cmath>

namespace pss680ui {

Pss680EditorDeck::Pss680EditorDeck(OpenAmPss680Processor& proc, const UiResources& res)
    : proc_(proc), res_(res) {
    rebuildSlots();
}

void Pss680EditorDeck::setOriginY(float yOffset) {
    if (std::abs(originY_ - yOffset) < 0.01f)
        return;
    originY_ = yOffset;
    rebuildSlots();
}

void Pss680EditorDeck::rebuildSlots() {
    slots_.clear();
    const float y0 = originY_;

    op1Card_       = {  16.0f, y0 + 12.0f, 696.0f, 254.0f };
    op2Card_       = { 728.0f, y0 + 12.0f, 696.0f, 254.0f };
    globalCard_    = {  16.0f, y0 + 276.0f, 502.0f, 210.0f };
    fxCard_        = { 530.0f, y0 + 276.0f, 428.0f, 210.0f };
    telemetryCard_ = { 970.0f, y0 + 276.0f, 454.0f, 210.0f };

    auto addKnob = [&](pss680::ParamId id, float cx, float cy, float sz, juce::Colour acc, bool bip = false) {
        const auto& sp = pss680::paramSpec(id);
        ControlSlot s;
        s.paramId = id;
        s.kind = ControlKind::Knob;
        s.bounds = { cx - sz * 0.5f, cy - sz * 0.5f, sz, sz };
        s.labelRect = { cx - 36.0f, cy - sz * 0.5f - 15.0f, 72.0f, 13.0f };
        s.label = sp.shortLabel;
        s.bipolar = bip;
        s.accent = acc;
        slots_.push_back(std::move(s));
    };

    auto addToggle = [&](pss680::ParamId id, juce::Rectangle<float> r, const juce::String& lbl, juce::Colour acc) {
        ControlSlot s;
        s.paramId = id;
        s.kind = ControlKind::Toggle;
        s.bounds = r;
        s.labelRect = r;
        s.label = lbl;
        s.accent = acc;
        slots_.push_back(std::move(s));
    };

    auto addSelector = [&](pss680::ParamId id, int optVal, juce::Rectangle<float> r, const juce::String& lbl, juce::Colour acc) {
        ControlSlot s;
        s.paramId = id;
        s.kind = ControlKind::SelectorOption;
        s.optionValue = optVal;
        s.bounds = r;
        s.labelRect = r;
        s.label = lbl;
        s.accent = acc;
        slots_.push_back(std::move(s));
    };

    auto buildOperator = [&](juce::Rectangle<float> card, juce::Rectangle<float>& envOut,
                             bool isOp2, juce::Colour acc) {
        const auto p = [&](pss680::ParamId op1Id, pss680::ParamId op2Id) {
            return isOp2 ? op2Id : op1Id;
        };

        // 4 SIN TBL waveform selector pads in header right
        const float wfW = 54.0f;
        const float wfH = 22.0f;
        const float wfY = card.getY() + 6.0f;
        const float wfX0 = card.getRight() - 4.0f * (wfW + 5.0f) - 8.0f;
        static constexpr const char* kWfLbl[4] = { "SINE", "SIN^2", "HALF", "HLF^2" };
        for (int w = 0; w < 4; ++w) {
            addSelector(p(pss680::ParamId::Op1Sin, pss680::ParamId::Op2Sin), w,
                        { wfX0 + float(w) * (wfW + 5.0f), wfY, wfW, wfH }, kWfLbl[w], acc);
        }

        // 2 rows x 6 knobs on left 474 px of card (78 px column pitch, zero overlap)
        const float colX0 = card.getX() + 44.0f;
        const float colStep = 77.0f;
        const float row1Y = card.getY() + 90.0f;
        const float row2Y = card.getY() + 194.0f;
        const float knobSz = 48.0f;

        addKnob(p(pss680::ParamId::Op1Mul,   pss680::ParamId::Op2Mul),   colX0 + 0.0f * colStep, row1Y, knobSz, acc);
        addKnob(p(pss680::ParamId::Op1Dt1,   pss680::ParamId::Op2Dt1),   colX0 + 1.0f * colStep, row1Y, knobSz, acc, true);
        addKnob(p(pss680::ParamId::Op1Tl,    pss680::ParamId::Op2Tl),    colX0 + 2.0f * colStep, row1Y, knobSz, acc);
        addKnob(p(pss680::ParamId::Op1Ar,    pss680::ParamId::Op2Ar),    colX0 + 3.0f * colStep, row1Y, knobSz, acc);
        addKnob(p(pss680::ParamId::Op1D1r,   pss680::ParamId::Op2D1r),   colX0 + 4.0f * colStep, row1Y, knobSz, acc);
        addKnob(p(pss680::ParamId::Op1D1l,   pss680::ParamId::Op2D1l),   colX0 + 5.0f * colStep, row1Y, knobSz, acc);

        addKnob(p(pss680::ParamId::Op1D2r,   pss680::ParamId::Op2D2r),   colX0 + 0.0f * colStep, row2Y, knobSz, acc);
        addKnob(p(pss680::ParamId::Op1Rr,    pss680::ParamId::Op2Rr),    colX0 + 1.0f * colStep, row2Y, knobSz, acc);
        addKnob(p(pss680::ParamId::Op1Srr,   pss680::ParamId::Op2Srr),   colX0 + 2.0f * colStep, row2Y, knobSz, acc);
        addKnob(p(pss680::ParamId::Op1Rks,   pss680::ParamId::Op2Rks),   colX0 + 3.0f * colStep, row2Y, knobSz, acc);
        addKnob(p(pss680::ParamId::Op1LksHi, pss680::ParamId::Op2LksHi), colX0 + 4.0f * colStep, row2Y, knobSz, acc);
        addKnob(p(pss680::ParamId::Op1LksLo, pss680::ParamId::Op2LksLo), colX0 + 5.0f * colStep, row2Y, knobSz, acc);

        // Right bay: ADSDR live curve + 2 hardware flag toggles (DT2 +600c, AM EN)
        envOut = { card.getRight() - 210.0f, card.getY() + 44.0f, 198.0f, 120.0f };
        addToggle(p(pss680::ParamId::Op1Dt2,  pss680::ParamId::Op2Dt2),
                  { envOut.getX(), envOut.getBottom() + 14.0f, 95.0f, 28.0f }, "DT2 +600c", acc);
        addToggle(p(pss680::ParamId::Op1AmEn, pss680::ParamId::Op2AmEn),
                  { envOut.getX() + 103.0f, envOut.getBottom() + 14.0f, 95.0f, 28.0f }, "AM ENABLE", acc);
    };

    buildOperator(op1Card_, op1EnvRect_, false, pal::kSilkGold);
    buildOperator(op2Card_, op2EnvRect_, true,  pal::kSilkBlue);

    // Bottom Left: FM Global & LFO (4 LFO Wave selectors in header + 2x4 knobs)
    {
        const float wfW = 46.0f;
        const float wfY = globalCard_.getY() + 6.0f;
        const float wfX0 = globalCard_.getRight() - 4.0f * (wfW + 4.0f) - 8.0f;
        static constexpr const char* kLfoNames[4] = { "SAW", "SQR", "TRI", "NSE" };
        for (int w = 0; w < 4; ++w) {
            addSelector(pss680::ParamId::LfoWave, w,
                        { wfX0 + float(w) * (wfW + 4.0f), wfY, wfW, 20.0f }, kLfoNames[w], pal::kSilkGold);
        }

        const float x0 = globalCard_.getX() + 62.0f;
        const float step = 124.0f;
        const float r1 = globalCard_.getY() + 80.0f;
        const float r2 = globalCard_.getY() + 166.0f;
        const float ks = 44.0f;
        addKnob(pss680::ParamId::Feedback,       x0 + 0.0f * step, r1, ks, pal::kSilkGold);
        addKnob(pss680::ParamId::Pms,            x0 + 1.0f * step, r1, ks, pal::kSilkGold);
        addKnob(pss680::ParamId::Ams,            x0 + 2.0f * step, r1, ks, pal::kSilkGold);
        addKnob(pss680::ParamId::Vdt,            x0 + 3.0f * step, r1, ks, pal::kSilkGold);
        addKnob(pss680::ParamId::LfoFreq,        x0 + 0.0f * step, r2, ks, pal::kSilkBlue);
        addKnob(pss680::ParamId::LfoPmd,         x0 + 1.0f * step, r2, ks, pal::kSilkBlue);
        addKnob(pss680::ParamId::LfoAmd,         x0 + 2.0f * step, r2, ks, pal::kSilkBlue);
        addKnob(pss680::ParamId::PitchBendRange, x0 + 3.0f * step, r2, ks, pal::kSilkBlue, true);
    }

    // Bottom Center: 6 Hardware Effects + Mixer (6 FX toggles + Analog LPF + 4 Knobs)
    {
        static constexpr pss680::ParamId kFxIds[6] = {
            pss680::ParamId::FxVibrato, pss680::ParamId::FxSustain, pss680::ParamId::FxReverb,
            pss680::ParamId::FxPortamento, pss680::ParamId::FxChorus, pss680::ParamId::FxDuet
        };
        static constexpr const char* kFxLabels[6] = {
            "VIBRATO", "SUSTAIN", "REVERB", "PORTAMENTO", "STEREO CHORUS", "DUET"
        };
        const float fxX0 = fxCard_.getX() + 12.0f;
        const float fxY0 = fxCard_.getY() + 40.0f;
        const float btnW = 128.0f;
        const float btnH = 26.0f;
        for (int i = 0; i < 6; ++i) {
            const int col = i % 3;
            const int row = i / 3;
            addToggle(kFxIds[i], { fxX0 + float(col) * (btnW + 8.0f), fxY0 + float(row) * (btnH + 8.0f), btnW, btnH },
                      kFxLabels[i], pal::kSilkRedBox);
        }

        const float knY = fxCard_.getY() + 158.0f;
        const float kx0 = fxCard_.getX() + 42.0f;
        const float kStep = 78.0f;
        addKnob(pss680::ParamId::PortamentoSpeed, kx0 + 0.0f * kStep, knY, 42.0f, pal::kSilkGold);
        addKnob(pss680::ParamId::FmLevel,         kx0 + 1.0f * kStep, knY, 42.0f, pal::kSilkBlue);
        addKnob(pss680::ParamId::DrumLevel,       kx0 + 2.0f * kStep, knY, 42.0f, pal::kSilkBlue);
        addKnob(pss680::ParamId::MasterVolume,    kx0 + 3.0f * kStep, knY, 42.0f, pal::kSilkGold);
        addToggle(pss680::ParamId::AnalogLpf, { fxCard_.getRight() - 78.0f, knY - 14.0f, 66.0f, 28.0f },
                  "LPF", pal::kSilkGold);
    }

    // Bottom Right: Live Silicon Telemetry Bay + WAV/MIDI drag targets
    wavRect_  = { telemetryCard_.getRight() - 134.0f, telemetryCard_.getY() + 6.0f, 58.0f, 20.0f };
    midiRect_ = { telemetryCard_.getRight() - 68.0f,  telemetryCard_.getY() + 6.0f, 58.0f, 20.0f };
}

float Pss680EditorDeck::normalizedValue(pss680::ParamId id) const noexcept {
    const auto& sp = pss680::paramSpec(id);
    const float val = proc_.uiGetParamValue(id);
    const float span = std::max(1e-5f, sp.maxVal - sp.minVal);
    return std::clamp((val - sp.minVal) / span, 0.0f, 1.0f);
}

void Pss680EditorDeck::setNormalizedValue(pss680::ParamId id, float norm01) {
    const auto& sp = pss680::paramSpec(id);
    const float n = std::clamp(norm01, 0.0f, 1.0f);
    float plain = sp.minVal + n * (sp.maxVal - sp.minVal);
    if (!sp.isFloat)
        plain = std::round(plain);
    setParamAndRefreshHover(id, plain);
}

int Pss680EditorDeck::hitTestSlot(juce::Point<float> logicalPt) const {
    for (size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].bounds.expanded(3.0f).contains(logicalPt))
            return static_cast<int>(i);
    }
    return -1;
}

void Pss680EditorDeck::drawCardFrame(juce::Graphics& g, juce::Rectangle<float> r,
                                     const juce::String& title, juce::Colour accent) const {
    g.setColour(juce::Colour(0xFF15181E));
    g.fillRoundedRectangle(r, 6.0f);
    g.setColour(juce::Colour(0xFF2B313D));
    g.drawRoundedRectangle(r, 6.0f, 1.0f);

    // Subtle header band with 1988 PSS-680 amber/blue accent rule
    g.setColour(juce::Colour(0xFF1D2129));
    g.fillRoundedRectangle(r.withHeight(32.0f), 6.0f);
    g.setColour(accent.withAlpha(0.75f));
    g.fillRect(r.getX() + 10.0f, r.getY() + 31.0f, r.getWidth() - 20.0f, 1.4f);

    g.setColour(accent);
    g.setFont(res_.condensedBold(13.5f));
    g.drawText(title, int(r.getX() + 12.0f), int(r.getY() + 4.0f), 280, 24, juce::Justification::centredLeft, false);
}

void Pss680EditorDeck::drawAdsdrCurve(juce::Graphics& g, juce::Rectangle<float> r,
                                      bool isOp2, juce::Colour accent) const {
    g.setColour(pal::kDisplayGlass);
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(juce::Colour(0xFF39181C));
    g.drawRoundedRectangle(r, 4.0f, 1.0f);

    // Subtle oscilloscope grid lines
    g.setColour(juce::Colour(0x20FF5040));
    for (int i = 1; i < 4; ++i) {
        const float gy = r.getY() + r.getHeight() * (float(i) / 4.0f);
        g.drawHorizontalLine(int(gy), r.getX() + 4.0f, r.getRight() - 4.0f);
    }

    const float ar  = proc_.uiGetParamValue(isOp2 ? pss680::ParamId::Op2Ar  : pss680::ParamId::Op1Ar) / 63.0f;
    const float d1r = proc_.uiGetParamValue(isOp2 ? pss680::ParamId::Op2D1r : pss680::ParamId::Op1D1r) / 63.0f;
    const float d1l = proc_.uiGetParamValue(isOp2 ? pss680::ParamId::Op2D1l : pss680::ParamId::Op1D1l) / 15.0f;
    const float d2r = proc_.uiGetParamValue(isOp2 ? pss680::ParamId::Op2D2r : pss680::ParamId::Op1D2r) / 63.0f;
    const float rr  = proc_.uiGetParamValue(isOp2 ? pss680::ParamId::Op2Rr  : pss680::ParamId::Op1Rr) / 15.0f;
    const float tl  = proc_.uiGetParamValue(isOp2 ? pss680::ParamId::Op2Tl  : pss680::ParamId::Op1Tl) / 99.0f;

    const auto b = r.reduced(10.0f, 18.0f);
    const float peakY = b.getBottom() - b.getHeight() * std::clamp(tl, 0.12f, 1.0f);
    const float susY  = b.getBottom() - (b.getBottom() - peakY) * (1.0f - d1l);
    const float endD2Y = susY + (b.getBottom() - susY) * std::clamp(d2r * 1.4f, 0.0f, 0.92f);

    const float x0 = b.getX();
    const float xA = x0 + (1.0f - ar) * (b.getWidth() * 0.24f) + 6.0f;
    const float xD1 = xA + (1.0f - d1r) * (b.getWidth() * 0.22f) + 12.0f;
    const float xD2 = xD1 + b.getWidth() * 0.28f;
    const float xR  = std::min(b.getRight(), xD2 + (1.0f - rr) * (b.getWidth() * 0.24f) + 8.0f);

    juce::Path env;
    env.startNewSubPath(x0, b.getBottom());
    env.lineTo(xA, peakY);
    env.lineTo(xD1, susY);
    env.lineTo(xD2, endD2Y);
    env.lineTo(xR, b.getBottom());

    juce::Path fill = env;
    fill.closeSubPath();
    g.setColour(accent.withAlpha(0.16f));
    g.fillPath(fill);

    g.setColour(accent.withAlpha(0.45f));
    g.strokePath(env, juce::PathStrokeType(3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(accent);
    g.strokePath(env, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setColour(pal::kSilkMuted);
    g.setFont(res_.condensedBold(9.5f));
    g.drawText("ADSDR ENVELOPE", int(r.getX() + 6.0f), int(r.getY() + 3.0f), 110, 12, juce::Justification::centredLeft, false);

    // Stage axis micro legends along envelope floor
    g.setColour(pal::kSilkMuted.withAlpha(0.70f));
    g.setFont(res_.mono(8.0f));
    g.drawText("A",  int(xA - 8.0f),  int(r.getBottom() - 13.0f), 16, 10, juce::Justification::centred, false);
    g.drawText("D1", int(xD1 - 10.0f), int(r.getBottom() - 13.0f), 20, 10, juce::Justification::centred, false);
    g.drawText("D2", int(xD2 - 10.0f), int(r.getBottom() - 13.0f), 20, 10, juce::Justification::centred, false);
    g.drawText("R",  int(std::min(xR, b.getRight() - 4.0f) - 8.0f), int(r.getBottom() - 13.0f), 16, 10,
               juce::Justification::centred, false);
}

void Pss680EditorDeck::drawTelemetryBay(juce::Graphics& g, juce::Rectangle<float> r,
                                        const OpenAmPss680Processor::UiSnapshot& snap) const {
    drawCardFrame(g, r, "LIVE SILICON TELEMETRY", pal::kSilkBlue);

    // Stereo oscilloscope in recessed crimson-dark glass
    const juce::Rectangle<float> scope(r.getX() + 12.0f, r.getY() + 40.0f, r.getWidth() - 24.0f, 78.0f);
    g.setColour(pal::kDisplayGlass);
    g.fillRoundedRectangle(scope, 4.0f);
    g.setColour(juce::Colour(0xFF39181C));
    g.drawRoundedRectangle(scope, 4.0f, 1.0f);

    const float cy = scope.getCentreY();
    g.setColour(juce::Colour(0x22FF4538));
    g.drawHorizontalLine(int(cy), scope.getX() + 3.0f, scope.getRight() - 3.0f);

    juce::Path pL, pR;
    for (int i = 0; i < 128; ++i) {
        const float x = scope.getX() + 4.0f + (scope.getWidth() - 8.0f) * (float(i) / 127.0f);
        const float yL = cy - std::clamp(snap.scopeL[size_t(i)], -1.0f, 1.0f) * (scope.getHeight() * 0.42f);
        const float yR = cy - std::clamp(snap.scopeR[size_t(i)], -1.0f, 1.0f) * (scope.getHeight() * 0.42f);
        if (i == 0) {
            pL.startNewSubPath(x, yL);
            pR.startNewSubPath(x, yR);
            continue;
        }
        pL.lineTo(x, yL);
        pR.lineTo(x, yR);
    }
    g.setColour(pal::kSilkBlue.withAlpha(0.75f));
    g.strokePath(pR, juce::PathStrokeType(1.2f));
    g.setColour(pal::kLedRedLit.withAlpha(0.35f));
    g.strokePath(pL, juce::PathStrokeType(3.2f));
    g.setColour(pal::kLedRedCore);
    g.strokePath(pL, juce::PathStrokeType(1.4f));

    // 24-Voice dual YM3420BF meter strip
    const float fmY = scope.getBottom() + 14.0f;
    g.setColour(pal::kSilkGold);
    g.setFont(res_.condensedBold(10.0f));
    g.drawText("YM3420BF 24-VOICE FM", int(r.getX() + 12.0f), int(fmY - 12.0f), 170, 12, juce::Justification::centredLeft, false);

    const float barW = 7.0f;
    const float barGap = 2.0f;
    const float barH = 34.0f;
    for (int v = 0; v < 24; ++v) {
        const juce::Rectangle<float> br(r.getX() + 12.0f + float(v) * (barW + barGap), fmY + 2.0f, barW, barH);
        g.setColour(juce::Colour(0xFF0B0D11));
        g.fillRoundedRectangle(br, 1.5f);
        const float lvl = std::clamp(snap.panel.fmVoiceLevels[size_t(v)], 0.0f, 1.0f);
        const bool active = (snap.panel.activeFmVoices & (1u << v)) != 0 || lvl > 0.02f;
        if (active) {
            const float fh = std::max(3.0f, br.getHeight() * lvl);
            const juce::Rectangle<float> fillR(br.getX() + 0.8f, br.getBottom() - fh, br.getWidth() - 1.6f, fh);
            // 3-tier GaAsP red optical bloom matching faceplate display & LEDs
            g.setColour(pal::kLedRedHalo.withAlpha(0.26f));
            g.fillRoundedRectangle(fillR.expanded(1.5f, 1.5f), 2.0f);
            g.setColour(pal::kLedRedLit);
            g.fillRoundedRectangle(fillR, 1.0f);
            g.setColour(pal::kLedRedCore.withAlpha(0.75f));
            g.fillRect(fillR.getX() + 1.0f, fillR.getY() + 1.0f, fillR.getWidth() - 2.0f, std::min(3.5f, fh * 0.45f));
        }
        g.setColour(juce::Colour(0xFF2B313D));
        g.drawRoundedRectangle(br, 1.5f, 0.7f);
    }

    // 8-Channel YM3419B PCM percussion strip
    const float drX0 = r.getX() + 244.0f;
    g.setColour(pal::kSilkBlue);
    g.drawText("YM3419B 8-CH PCM", int(drX0), int(fmY - 12.0f), 160, 12, juce::Justification::centredLeft, false);
    for (int c = 0; c < 8; ++c) {
        const bool act = (snap.panel.activeDrumChans & (1u << c)) != 0;
        const float cx = drX0 + 10.0f + float(c) * 23.0f;
        drawRedBloomLed(g, { cx, fmY + 18.0f }, 5.0f, act, act ? 0.95f : 0.0f);
        g.setColour(pal::kSilkMuted);
        g.setFont(res_.mono(8.5f));
        g.drawText(juce::String(c + 1), int(cx - 6.0f), int(fmY + 28.0f), 12, 10, juce::Justification::centred, false);
    }

    // Engine mode caption at bottom
    g.setColour(pal::kSilkMuted);
    g.setFont(res_.mono(9.5f));
    const juce::String modeTxt = snap.romsLoaded
        ? "HW MODE: 2x XE416D00 65C02 + 24V YM3420BF + YM3419B"
        : "STANDALONE: 2x YM3420BF 24V SILICON + STEREO CHORUS";
    g.drawText(modeTxt, int(r.getX() + 12.0f), int(r.getBottom() - 20.0f), int(r.getWidth() - 24.0f), 14,
               juce::Justification::centredLeft, true);
}

void Pss680EditorDeck::paint(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& snap) const {
    const juce::Rectangle<float> deckArea(8.0f, originY_, kDeckW - 16.0f, kDeckH - 8.0f);
    fillPolystyreneChassis(g, deckArea, res_, 10.0f);

    drawCardFrame(g, op1Card_, "OPERATOR 1 (MODULATOR)", pal::kSilkGold);
    drawCardFrame(g, op2Card_, "OPERATOR 2 (CARRIER)",   pal::kSilkBlue);

    // Subtle 2-Op FM signal coupler bridge across the gutter between OP1 and OP2 headers
    {
        const float gx = op1Card_.getRight();
        const float gy = op1Card_.getY() + 16.0f;
        const float gw = op2Card_.getX() - op1Card_.getRight();
        g.setColour(pal::kSilkGold.withAlpha(0.85f));
        g.drawHorizontalLine(int(gy), gx - 1.0f, gx + gw - 3.0f);
        juce::Path arr;
        arr.addTriangle(gx + gw - 5.0f, gy - 4.0f, gx + gw - 5.0f, gy + 4.0f, gx + gw + 1.0f, gy);
        g.fillPath(arr);
    }

    drawCardFrame(g, globalCard_, "FM GLOBAL & LFO",     pal::kSilkGold);
    drawCardFrame(g, fxCard_, "HARDWARE EFFECTS & MIXER", pal::kSilkRedBox);

    drawAdsdrCurve(g, op1EnvRect_, false, pal::kSilkGold);
    drawAdsdrCurve(g, op2EnvRect_, true,  pal::kSilkBlue);
    drawTelemetryBay(g, telemetryCard_, snap);

    for (size_t i = 0; i < slots_.size(); ++i) {
        const auto& s = slots_[i];
        const bool hov = (static_cast<int>(i) == hoveredSlot_);
        const float val = proc_.uiGetParamValue(s.paramId);

        if (s.kind == ControlKind::Knob) {
            g.setColour(pal::kSilkMuted);
            g.setFont(res_.condensedBold(10.0f));
            g.drawText(s.label, s.labelRect.toNearestInt(), juce::Justification::centred, false);

            drawRotaryKnob(g, s.bounds, normalizedValue(s.paramId), s.bipolar, s.accent, hov, false);

            const juce::String valStr(pss680::formatParamValue(s.paramId, val));
            g.setColour(pal::kSilkWhite);
            g.setFont(res_.mono(9.5f));
            g.drawText(valStr, int(s.bounds.getCentreX() - 34.0f), int(s.bounds.getBottom() + 4.0f),
                       68, 13, juce::Justification::centred, false);
            continue;
        }

        if (s.kind == ControlKind::Toggle) {
            bool on = (val >= 0.5f);
            if (snap.romsLoaded) {
                int fxBit = -1;
                switch (s.paramId) {
                    case pss680::ParamId::FxVibrato:    fxBit = 0; break;
                    case pss680::ParamId::FxSustain:    fxBit = 1; break;
                    case pss680::ParamId::FxReverb:     fxBit = 2; break;
                    case pss680::ParamId::FxPortamento: fxBit = 3; break;
                    case pss680::ParamId::FxChorus:     fxBit = 4; break;
                    case pss680::ParamId::FxDuet:       fxBit = 5; break;
                    default: break;
                }
                if (fxBit >= 0)
                    on = ((snap.panel.effectLeds & (1u << fxBit)) != 0) || (fxBit == 4 && snap.panel.stereoChorusHw);
            }
            drawElastomerButton(g, s.bounds, on ? pal::kCapDarkLit : pal::kCapDark, false, hov, 3.5f);
            drawRedBloomLed(g, { s.bounds.getX() + 12.0f, s.bounds.getCentreY() }, 3.4f, on, 0.95f);
            g.setColour(on ? juce::Colours::white : pal::kSilkWhite);
            g.setFont(res_.condensedBold(10.5f));
            g.drawText(s.label, int(s.bounds.getX() + 20.0f), int(s.bounds.getY()),
                       int(s.bounds.getWidth() - 24.0f), int(s.bounds.getHeight()),
                       juce::Justification::centredLeft, false);
            continue;
        }

        // SelectorOption (SIN TBL or LFO Wave)
        const bool active = (int(std::lround(val)) == s.optionValue);
        const bool isSin = (s.paramId == pss680::ParamId::Op1Sin || s.paramId == pss680::ParamId::Op2Sin);
        drawElastomerButton(g, s.bounds, active ? s.accent.withAlpha(0.75f) : pal::kCapDark, false, hov, 3.0f);
        if (isSin) {
            drawSinTblGlyph(g, s.bounds.reduced(3.0f, 2.0f), s.optionValue,
                            active ? juce::Colour(0xFF101318) : s.accent);
            continue;
        }
        g.setColour(active ? juce::Colour(0xFF101318) : pal::kSilkWhite);
        g.setFont(res_.condensedBold(10.0f));
        g.drawText(s.label, s.bounds.toNearestInt(), juce::Justification::centred, false);
    }
}

bool Pss680EditorDeck::handleMouseDown(juce::Point<float> logicalPt, const juce::MouseEvent& e) {
    const int idx = hitTestSlot(logicalPt);
    if (idx < 0)
        return false;
    const auto& s = slots_[static_cast<size_t>(idx)];

    if (isMenuTrigger(e)) {
        if (onRequestParamMenu)
            onRequestParamMenu(s.paramId, s.bounds);
        return true;
    }

    if (s.kind == ControlKind::Toggle) {
        const auto& sp = pss680::paramSpec(s.paramId);
        bool currentlyOn = (proc_.uiGetParamValue(s.paramId) >= 0.5f);
        const auto snap = proc_.getUiSnapshot();
        if (snap.romsLoaded) {
            int fxBit = -1;
            switch (s.paramId) {
                case pss680::ParamId::FxVibrato:    fxBit = 0; break;
                case pss680::ParamId::FxSustain:    fxBit = 1; break;
                case pss680::ParamId::FxReverb:     fxBit = 2; break;
                case pss680::ParamId::FxPortamento: fxBit = 3; break;
                case pss680::ParamId::FxChorus:     fxBit = 4; break;
                case pss680::ParamId::FxDuet:       fxBit = 5; break;
                default: break;
            }
            if (fxBit >= 0)
                currentlyOn = ((snap.panel.effectLeds & (1u << fxBit)) != 0) || (fxBit == 4 && snap.panel.stereoChorusHw);
        }
        const float next = currentlyOn ? 0.0f : 1.0f;
        proc_.uiBeginParamGesture(sp.apvtsId);
        setParamAndRefreshHover(s.paramId, next);
        proc_.uiEndParamGesture(sp.apvtsId);
        return true;
    }

    if (s.kind == ControlKind::SelectorOption) {
        const auto& sp = pss680::paramSpec(s.paramId);
        proc_.uiBeginParamGesture(sp.apvtsId);
        setParamAndRefreshHover(s.paramId, float(s.optionValue));
        proc_.uiEndParamGesture(sp.apvtsId);
        return true;
    }

    // Knob drag start with strict 1:1 gesture pairing and incremental delta tracking.
    draggingSlot_ = idx;
    dragLastY_ = logicalPt.y;
    dragAccumNorm_ = normalizedValue(s.paramId);
    proc_.uiBeginParamGesture(pss680::paramSpec(s.paramId).apvtsId);
    return true;
}

bool Pss680EditorDeck::handleMouseDrag(juce::Point<float> logicalPt, const juce::MouseEvent& e) {
    if (isMenuTrigger(e) || draggingSlot_ < 0 || draggingSlot_ >= static_cast<int>(slots_.size()))
        return false;
    const auto& s = slots_[static_cast<size_t>(draggingSlot_)];
    const float dy = dragLastY_ - logicalPt.y;
    dragLastY_ = logicalPt.y;
    const float scale = e.mods.isShiftDown() ? (0.22f / 140.0f) : (1.0f / 140.0f);
    dragAccumNorm_ = std::clamp(dragAccumNorm_ + dy * scale, 0.0f, 1.0f);
    setNormalizedValue(s.paramId, dragAccumNorm_);
    return true;
}

bool Pss680EditorDeck::handleMouseUp(juce::Point<float> /*logicalPt*/, const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
        return false;
    if (draggingSlot_ < 0)
        return false;
    endActiveGesture();
    return true;
}

void Pss680EditorDeck::endActiveGesture() {
    if (draggingSlot_ < 0 || draggingSlot_ >= static_cast<int>(slots_.size())) {
        draggingSlot_ = -1;
        return;
    }
    const auto id = slots_[static_cast<size_t>(draggingSlot_)].paramId;
    draggingSlot_ = -1;
    proc_.uiEndParamGesture(pss680::paramSpec(id).apvtsId);
}

bool Pss680EditorDeck::handleMouseDoubleClick(juce::Point<float> logicalPt, const juce::MouseEvent& e) {
    if (isMenuTrigger(e))
        return false;
    const int idx = hitTestSlot(logicalPt);
    if (idx < 0)
        return false;
    const auto& s = slots_[static_cast<size_t>(idx)];
    const auto& sp = pss680::paramSpec(s.paramId);
    if (draggingSlot_ == idx) {
        setParamAndRefreshHover(s.paramId, sp.defaultVal);
        endActiveGesture();
        return true;
    }
    endActiveGesture();
    proc_.uiBeginParamGesture(sp.apvtsId);
    setParamAndRefreshHover(s.paramId, sp.defaultVal);
    proc_.uiEndParamGesture(sp.apvtsId);
    return true;
}

void Pss680EditorDeck::setParamAndRefreshHover(pss680::ParamId id, float plain) {
    proc_.uiSetParamValue(id, plain);
    publishHover();
}

void Pss680EditorDeck::publishHover() {
    juce::String nextName;
    juce::String nextVal;
    int nextCc = -1;
    bool nextLocked = false;
    if (hoveredSlot_ >= 0 && hoveredSlot_ < static_cast<int>(slots_.size())) {
        const auto& s = slots_[static_cast<size_t>(hoveredSlot_)];
        const auto& sp = pss680::paramSpec(s.paramId);
        const float val = proc_.uiGetParamValue(s.paramId);
        nextName = sp.name;
        nextVal = pss680::formatParamValue(s.paramId, val);
        nextCc = proc_.midiCc().assignment(sp.apvtsId);
        nextLocked = proc_.midiCc().isLocked(sp.apvtsId);
    }
    if (nextName == lastHoverName_ && nextVal == lastHoverValue_
        && nextCc == lastHoverCc_ && nextLocked == lastHoverLocked_) {
        return;
    }
    lastHoverName_ = nextName;
    lastHoverValue_ = nextVal;
    lastHoverCc_ = nextCc;
    lastHoverLocked_ = nextLocked;
    if (onHoverChanged)
        onHoverChanged(nextName, nextVal, nextCc, nextLocked);
}

void Pss680EditorDeck::refreshHover() {
    if (hoveredSlot_ < 0)
        return;
    publishHover();
}

juce::String Pss680EditorDeck::tooltipForSlot(int slotIdx) const {
    if (slotIdx < 0 || slotIdx >= static_cast<int>(slots_.size()))
        return {};
    const auto& s = slots_[static_cast<size_t>(slotIdx)];
    const auto& sp = pss680::paramSpec(s.paramId);
    const float val = proc_.uiGetParamValue(s.paramId);
    juce::String tip = juce::String(sp.name) + ": " + juce::String(pss680::formatParamValue(s.paramId, val));
    const int cc = proc_.midiCc().assignment(sp.apvtsId);
    if (cc >= 0)
        tip += " [CC " + juce::String(cc) + "]";
    if (proc_.midiCc().isLocked(sp.apvtsId))
        tip += " [LOCKED]";
    if (s.kind == ControlKind::Knob)
        tip += " — Drag or scroll to adjust (Shift for fine; double-click to reset); Right/Alt-click for Lock / CC / Value";
    if (s.kind == ControlKind::Toggle)
        tip += " — Click to toggle; Right/Alt-click for Lock / CC / Value";
    if (s.kind == ControlKind::SelectorOption)
        tip += " — Click to select " + s.label + "; Right/Alt-click for Lock / CC / Value";
    return tip;
}

bool Pss680EditorDeck::handleMouseMove(juce::Point<float> logicalPt) {
    const int idx = hitTestSlot(logicalPt);
    if (idx == hoveredSlot_)
        return false;
    hoveredSlot_ = idx;
    publishHover();
    return true;
}

bool Pss680EditorDeck::handleMouseWheel(juce::Point<float> logicalPt, const juce::MouseEvent& e,
                                        const juce::MouseWheelDetails& wheel, bool scrollEnabled) {
    if (!scrollEnabled || wheel.deltaY == 0.0f || draggingSlot_ >= 0)
        return false;
    const int idx = hitTestSlot(logicalPt);
    if (idx < 0)
        return false;
    const auto& s = slots_[static_cast<size_t>(idx)];
    if (s.kind != ControlKind::Knob)
        return false;
    const auto& sp = pss680::paramSpec(s.paramId);
    const float dir = (wheel.deltaY > 0.0f) ? 1.0f : -1.0f;
    const float cur = proc_.uiGetParamValue(s.paramId);
    const float delta = sp.isFloat
        ? (e.mods.isShiftDown() ? 0.01f : 0.05f) * dir
        : (e.mods.isShiftDown() ? 1.0f : std::max(1.0f, std::round((sp.maxVal - sp.minVal) / 25.0f))) * dir;
    proc_.uiBeginParamGesture(sp.apvtsId);
    setParamAndRefreshHover(s.paramId, std::clamp(cur + delta, sp.minVal, sp.maxVal));
    proc_.uiEndParamGesture(sp.apvtsId);
    return true;
}

void Pss680EditorDeck::clearHover() {
    if (hoveredSlot_ == -1)
        return;
    hoveredSlot_ = -1;
    publishHover();
}

} // namespace pss680ui
