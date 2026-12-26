#pragma once

#include "PluginProcessor.h"
#include "Pss680Params.h"
#include "suite/WavDragButton.h"
#include "ui/Pss680Look.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <vector>

namespace pss680ui {

// Collapsible PSS-680-styled Full FM Parameter Editor Deck (1440 x 500 logical).
// Exposes all 33-byte YM3420BF parameters, hardware effects, mixer, and live silicon telemetry.
class Pss680EditorDeck {
public:
    static constexpr float kDeckW = 1440.0f;
    static constexpr float kDeckH = 500.0f;

    enum class ControlKind : uint8_t {
        Knob = 0,
        Toggle,
        SelectorOption
    };

    struct ControlSlot {
        pss680::ParamId paramId = pss680::ParamId::Op1Mul;
        ControlKind kind = ControlKind::Knob;
        int optionValue = 0; // used when kind == SelectorOption
        juce::Rectangle<float> bounds;
        juce::Rectangle<float> labelRect;
        juce::String label;
        bool bipolar = false;
        juce::Colour accent;
    };

    struct LayoutBox {
        juce::Rectangle<float> rect;
        juce::String id;
    };

    explicit Pss680EditorDeck(OpenAmPss680Processor& proc, const UiResources& res);

    void setOriginY(float yOffset);
    float originY() const noexcept { return originY_; }

    void paint(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& snap) const;

    bool handleMouseDown(juce::Point<float> logicalPt, const juce::MouseEvent& e);
    bool handleMouseDrag(juce::Point<float> logicalPt, const juce::MouseEvent& e);
    bool handleMouseUp(juce::Point<float> logicalPt, const juce::MouseEvent& e);
    bool handleMouseDoubleClick(juce::Point<float> logicalPt, const juce::MouseEvent& e);
    bool handleMouseMove(juce::Point<float> logicalPt);
    bool handleMouseWheel(juce::Point<float> logicalPt, const juce::MouseEvent& e,
                          const juce::MouseWheelDetails& wheel, bool scrollEnabled);
    void clearHover();
    void refreshHover();
    void endActiveGesture();

    bool isDragging() const noexcept { return draggingSlot_ >= 0; }
    int hoveredSlotIndex() const noexcept { return hoveredSlot_; }
    juce::String tooltipForSlot(int slotIdx) const;
    const std::vector<ControlSlot>& controlSlots() const noexcept { return slots_; }
    juce::Rectangle<float> wavDragRect() const noexcept { return wavRect_; }
    juce::Rectangle<float> midiDragRect() const noexcept { return midiRect_; }

    std::function<void(pss680::ParamId, juce::Rectangle<float>)> onRequestParamMenu;
    std::function<void(const juce::String& label, const juce::String& value, int cc, bool locked)> onHoverChanged;

private:
    void rebuildSlots();
    int hitTestSlot(juce::Point<float> logicalPt) const;
    float normalizedValue(pss680::ParamId id) const noexcept;
    void setNormalizedValue(pss680::ParamId id, float norm01);
    void setParamAndRefreshHover(pss680::ParamId id, float plain);
    void publishHover();
    void drawCardFrame(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title,
                       juce::Colour accent) const;
    void drawAdsdrCurve(juce::Graphics& g, juce::Rectangle<float> r, bool isOp2, juce::Colour accent) const;
    void drawTelemetryBay(juce::Graphics& g, juce::Rectangle<float> r,
                          const OpenAmPss680Processor::UiSnapshot& snap) const;

    OpenAmPss680Processor& proc_;
    const UiResources& res_;
    float originY_ = 720.0f;

    std::vector<ControlSlot> slots_;
    juce::Rectangle<float> op1Card_;
    juce::Rectangle<float> op2Card_;
    juce::Rectangle<float> op1EnvRect_;
    juce::Rectangle<float> op2EnvRect_;
    juce::Rectangle<float> globalCard_;
    juce::Rectangle<float> fxCard_;
    juce::Rectangle<float> telemetryCard_;
    juce::Rectangle<float> wavRect_;
    juce::Rectangle<float> midiRect_;

    int hoveredSlot_ = -1;
    int draggingSlot_ = -1;
    float dragLastY_ = 0.0f;
    float dragAccumNorm_ = 0.0f;

    juce::String lastHoverName_;
    juce::String lastHoverValue_;
    int lastHoverCc_ = -2;
    bool lastHoverLocked_ = false;
};

} // namespace pss680ui
