#pragma once

#include "PluginProcessor.h"
#include "suite/WavDragButton.h"
#include "ui/Pss680EditorDeck.h"
#include "ui/Pss680Look.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pss680ui {

// Picture-esque 1988 PSS-680 hardware faceplate + unified 34px utility bar
// + left-cheek Pitch/Mod wheels + 61 mini keys + 13 powder-blue apron pads + collapsible FM Editor Deck.
class Pss680Panel : public juce::Component,
                    public juce::SettableTooltipClient,
                    private juce::Timer {
public:
    static constexpr int kLogicalW   = 1440;
    static constexpr int kCollapsedH = 720;
    static constexpr int kExpandedH  = 1220;
    static constexpr int kTopBarH    = 34;

    struct NamedBox {
        juce::Rectangle<float> rect;
        juce::String id;
    };

    struct LabelFitItem {
        juce::String text;
        juce::Font font;
        float availableWidth = 0.0f;
        juce::String id;
    };

    explicit Pss680Panel(OpenAmPss680Processor& proc);
    ~Pss680Panel() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;
    void focusLost(FocusChangeType cause) override;

    void refreshSnapshot();
    void setInjectedSnapshot(const OpenAmPss680Processor::UiSnapshot& snap, bool enabled);
    void setQwertyCaptureEnabled(bool enabled);
    void setScrollWheelEnabled(bool enabled) noexcept { scrollWheelEnabled_ = enabled; }
    void setOverlayActive(bool active) noexcept { overlayActive_ = active; }

    bool isExpanded() const noexcept { return expanded_; }
    void setExpanded(bool expanded);
    int logicalHeight() const noexcept { return expanded_ ? kExpandedH : kCollapsedH; }

    // Cleanly releases held keys, QWERTY notes, spring-return Pitch Bend, and active gestures.
    void releaseAllPerformanceInputs();

    // Testable 25-key 1:1 QWERTY sync seam (Z..M, Q..I, no comma).
    void syncQwertyKeys(const std::function<bool(int)>& isKeyDownPred, juce::ModifierKeys mods);

    // Coordinate & geometry accessors for headless UI testing and verification.
    juce::Point<float> toLogical(juce::Point<float> componentPt) const;
    juce::Point<float> fromLogical(juce::Point<float> logicalPt) const;
    juce::Rectangle<int> logicalToScreenRect(juce::Rectangle<float> logicalRect) const;
    int openMenuCount() const noexcept { return openMenuCount_; }
    Pss680EditorDeck& editorDeck() noexcept { return editorDeck_; }
    const Pss680EditorDeck& editorDeck() const noexcept { return editorDeck_; }

    juce::Rectangle<float> pitchWheelRect() const noexcept { return pitchWheelRect_; }
    juce::Rectangle<float> modWheelRect() const noexcept { return modWheelRect_; }
    juce::Rectangle<float> volumeSliderRect() const noexcept { return volumeSliderRect_; }
    juce::Rectangle<float> keyboardRect() const noexcept { return keyboardRect_; }
    juce::Rectangle<float> editorToggleRect() const noexcept { return editorToggleRect_; }
    juce::Rectangle<float> bankSelectorRect() const noexcept { return bankBtnRect_; }
    juce::Rectangle<float> drumPadRect(int pad0to7) const noexcept;
    juce::Rectangle<float> drumSetRect(int set0to3) const noexcept;
    juce::Rectangle<float> effectButtonRect(int eff0to5) const noexcept;
    juce::Rectangle<float> synthButtonRect(int visual0to5) const noexcept;
    juce::Rectangle<float> funcButtonRect(int func0to6) const noexcept;
    juce::Rectangle<float> accompModeRect(int idx0to2) const noexcept;
    juce::Rectangle<float> hitZoneRect(const std::string& id) const noexcept;
    juce::String activeHoverStatus() const noexcept { return hoverStatusOverride_; }
    juce::String activeStatusHint() const noexcept { return statusHint_; }
    void showStatusHint(const juce::String& hint);
    std::vector<NamedBox> collectLayoutBoxes() const;
    std::vector<LabelFitItem> collectLabelFitItems() const;
    int hitTestKeyboardForTest(juce::Point<float> logicalPt) const { return hitTestKeyboard(logicalPt); }
    int lastMouseKeyVelocity() const noexcept { return lastKeyVel_; }
    int repaintCounter() const noexcept { return repaintCounter_; }

    // Callbacks wired by OpenAmPss680Editor
    std::function<void(bool expanded)> onToggleEditorExpanded;
    std::function<void()> onOpenPatchBrowser;
    std::function<void()> onOpenSettings;

private:
    struct HitZone {
        juce::Rectangle<float> rect;
        std::string id;
        std::function<void()> onClick;
        juce::String statusLabel;
        juce::String tooltip;
        bool hasParamMenu = false;
        pss680::ParamId menuParamId = pss680::ParamId::MasterVolume;
        bool isPatchStepBtn = false;
        int stepDelta = 0;
    };

    void timerCallback() override;
    void ensureStaticBackground(float physicalScale);
    void paintStaticFaceplate(juce::Graphics& g) const;
    void paintTopUtilityBar(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& s) const;
    void paintUpperDeckDynamic(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& s) const;
    void paintDisplayWindow(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& s) const;
    void paintWheels(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& s) const;
    void paintKeybed(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& s) const;
    void paintLowerPadApron(juce::Graphics& g, const OpenAmPss680Processor::UiSnapshot& s) const;

    void rebuildLayout();
    int hitTestKeyboard(juce::Point<float> pt) const;
    int computeKeyVelocity(float logicalY) const noexcept;
    void showBankPopupMenu();
    void showParamContextMenu(pss680::ParamId id, juce::Rectangle<float> logicalAnchor);
    void openRomChooser();
    void openSysexLoader();
    void openSysexSaver();
    void updateDragExportChildBounds();
    void describeZoneHover(const HitZone& z, juce::String& outStatus, juce::String& outTooltip) const;
    bool updateFaceplateHover(juce::Point<float> logicalPt);
    void refreshActiveHover();
    uint64_t computeVisualFingerprint(const OpenAmPss680Processor::UiSnapshot& s) const noexcept;
    void triggerRepaint();

    OpenAmPss680Processor& proc_;
    UiResources res_;
    Pss680PopupLookAndFeel popupLaf_;
    Pss680EditorDeck editorDeck_;

    OpenAmPss680Processor::UiSnapshot snap_;
    OpenAmPss680Processor::UiSnapshot injectedSnap_;
    bool injectedMode_ = false;
    bool expanded_ = false;
    bool qwertyEnabled_ = false;
    bool scrollWheelEnabled_ = true;
    bool overlayActive_ = false;

    // Physical-scale cached static polystyrene chassis + speakers + printed tables + silkscreen
    juce::Image staticBg_;
    float staticBgScale_ = 0.0f;
    bool staticBgExpanded_ = false;

    // Key geometry rects
    std::vector<HitZone> zones_;
    juce::Rectangle<float> leftSpeakerRect_;
    juce::Rectangle<float> rightSpeakerRect_;
    juce::Rectangle<float> voiceTableRect_;
    juce::Rectangle<float> styleTableRect_;
    juce::Rectangle<float> fmDiagramRect_;
    juce::Rectangle<float> midiChartRect_;
    juce::Rectangle<float> powerSliderRect_;
    juce::Rectangle<float> volumeSliderRect_;
    juce::Rectangle<float> displayWindowRect_;
    juce::Rectangle<float> wheelBayRect_;
    juce::Rectangle<float> pitchWheelRect_;
    juce::Rectangle<float> modWheelRect_;
    juce::Rectangle<float> keyboardRect_;
    juce::Rectangle<float> editorToggleRect_;
    juce::Rectangle<float> bankBtnRect_;
    juce::Rectangle<float> patchBannerRect_;
    juce::Rectangle<float> meterRect_;

    std::array<juce::Rectangle<float>, 5> rhythmPadRects_{};
    std::array<juce::Rectangle<float>, 8> handPercPadRects_{};
    std::array<juce::Rectangle<float>, 4> percSetRects_{};
    std::array<juce::Rectangle<float>, 6> effectBtnRects_{};
    std::array<juce::Rectangle<float>, 6> synthBtnRects_{};
    std::array<juce::Rectangle<float>, 7> funcBtnRects_{};
    std::array<juce::Rectangle<float>, 5> bankLedBtnRects_{};
    std::array<juce::Rectangle<float>, 3> accompModeRects_{};
    std::array<juce::Rectangle<float>, 4> orchBtnRects_{};

    // Interactive state
    std::string hoveredZoneId_;
    std::string pressedZoneId_;
    bool hoveredVolume_ = false;
    bool hoveredPitch_ = false;
    bool hoveredMod_ = false;
    int hoveredDrumPad_ = -1;
    int pressedDrumPad_ = -1;
    int heldMouseKey_ = -1;
    int lastKeyVel_ = 110;

    bool draggingVolume_ = false;
    bool draggingPitch_ = false;
    bool draggingMod_ = false;
    float dragLastY_ = 0.0f;
    float dragAccumVal_ = 0.0f;

    int stepHoldDelta_ = 0;
    int stepHoldTicks_ = 0;
    int openMenuCount_ = 0;
    int repaintCounter_ = 0;
    uint64_t lastVisualHash_ = 0;

    juce::String hoverStatusOverride_;
    juce::String statusHint_;
    int statusHintTicks_ = 0;
    juce::Point<float> lastMouseLogical_{ -1.0f, -1.0f };
    bool mouseInside_ = false;
    std::array<bool, 25> qwertyKeyActive_{};

    suite::WavDragButton wavDragBtn_{ "WAV" };
    suite::MidiDragButton midiDragBtn_{ "MID" };
    std::unique_ptr<juce::FileChooser> fileChooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Pss680Panel)
};

} // namespace pss680ui
