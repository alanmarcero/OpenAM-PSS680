#pragma once

#include "PluginProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pss680ui {

class Pss680Panel : public juce::Component,
                    private juce::Timer {
public:
    static constexpr int kLogicalW = 1440;
    static constexpr int kLogicalH = 780;

    enum class CenterView {
        Hardware = 0,
        DeepSynth = 1
    };

    struct DeepParamSpec {
        const char* label;
        const char* group; // "OP1", "OP2", "GLB"
        int byteIdx;
        uint8_t mask;
        uint8_t shift;
        int maxVal;
        bool invertDisplay; // true for TL (99 - raw)
        bool isWaveform;
    };

    explicit Pss680Panel(OpenAmPss680Processor& proc);
    ~Pss680Panel() override;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;

    void refreshSnapshot();
    void setInjectedSnapshot(const OpenAmPss680Processor::UiSnapshot& snap, bool enabled);
    void setQwertyCaptureEnabled(bool enabled);
    void setScrollWheelEnabled(bool enabled) noexcept { scrollWheelEnabled_ = enabled; }
    void setCenterView(CenterView v) { centerView_ = v; repaint(); }
    CenterView centerView() const { return centerView_; }

    std::function<void(const juce::String&, const juce::String&, int, bool, bool, const juce::String&)> onHoverInfo;

private:
    struct HitZone {
        juce::Rectangle<float> rect;
        std::string id;
        std::function<void()> onClick;
        bool onlyHardwareView = false;
        bool onlyDeepView = false;
    };

    void timerCallback() override;
    juce::Point<float> toLogical(juce::Point<float> p) const;
    int hitTestKeyboard(juce::Point<float> pt) const;
    void rebuildLayoutZones();
    void showVoiceBrowser();
    void showStyleBrowser();
    void openRomChooser();
    void openSysexLoader();
    void openSysexSaver();
    int readDeepParamValue(int idx, const std::array<uint8_t, 32>& vb) const;
    void writeDeepParamValue(int idx, int newVal);

    // Drawing primitives (1988 Yamaha PortaSound PSS-680 studio industrial aesthetic)
    void drawSectionFrame(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title,
                          juce::Colour accentCol, const juce::String& badge = {}) const;
    void drawTopBar(juce::Graphics& g) const;
    void drawBrandPlate(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawLedDisplayBezel(juce::Graphics& g, juce::Rectangle<float> r) const;
    void draw7SegDigit(juce::Graphics& g, juce::Rectangle<float> r, uint8_t segMask, juce::Colour litCol) const;
    void drawLedDot(juce::Graphics& g, juce::Point<float> c, float radius, bool on, juce::Colour col) const;
    void drawHardwareButton(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& mainLabel,
                            const juce::String& subLabel, juce::Colour bodyCol, bool ledOn = false,
                            juce::Colour ledCol = juce::Colour(0xFFFF3A2E), bool hovered = false,
                            bool tallStyle = false) const;
    void drawTopPillButton(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& label,
                           bool active, juce::Colour accentCol, bool hovered) const;
    void drawFmFlowVisualizer(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawMiniSinTblWave(juce::Graphics& g, juce::Rectangle<float> r, int sinTbl, juce::Colour col) const;
    void drawDeepFmMatrix(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawDrumPadsBay(juce::Graphics& g) const;
    void drawStereoVuAndSpecs(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawPitchWheelWell(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawKeyboard(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawMasterKnob(juce::Graphics& g, juce::Rectangle<float> r) const;

    OpenAmPss680Processor& proc_;
    OpenAmPss680Processor::UiSnapshot snap_;
    OpenAmPss680Processor::UiSnapshot injectedSnap_;
    bool injectedMode_ = false;
    bool qwertyEnabled_ = false;
    bool scrollWheelEnabled_ = true;
    CenterView centerView_ = CenterView::Hardware;

    std::vector<HitZone> zones_;
    juce::Rectangle<float> masterKnobRect_;
    juce::Rectangle<float> pitchWheelRect_;
    juce::Rectangle<float> keyboardRect_;
    juce::Rectangle<float> fmVisRect_;
    std::array<juce::Rectangle<float>, 18> deepParamRects_;

    std::string hoveredZoneId_;
    int hoveredDeepParam_ = -1;
    int heldMouseKey_ = -1;
    bool draggingPitch_ = false;
    bool draggingMaster_ = false;
    int draggingDeepParam_ = -1;
    float dragStartY_ = 0.0f;
    float dragStartMaster_ = 0.90f;
    int dragStartDeepVal_ = 0;

    std::array<bool, 256> qwertyDown_{};
    int qwertyOctaveOffset_ = 0;

    std::unique_ptr<juce::FileChooser> fileChooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Pss680Panel)
};

} // namespace pss680ui
