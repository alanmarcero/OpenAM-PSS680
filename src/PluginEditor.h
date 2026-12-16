#pragma once

#include "PluginProcessor.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/PatchBrowserComponent.h"
#include "suite/SuiteToolbar.h"
#include "ui/Pss680Panel.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>

class OpenAmPss680Editor : public juce::AudioProcessorEditor,
                           public juce::FileDragAndDropTarget,
                           private juce::Timer {
public:
    static constexpr int kToolbarH = 28;
    static constexpr int kHoverH   = 20;
    static constexpr int kWidth    = pss680ui::Pss680Panel::kLogicalW;
    static constexpr int kHeight   = pss680ui::Pss680Panel::kLogicalH + kToolbarH + kHoverH;

    explicit OpenAmPss680Editor(OpenAmPss680Processor& proc);
    ~OpenAmPss680Editor() override;

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray&, int, int) override { dragHover_ = true; repaint(); }
    void fileDragExit(const juce::StringArray&) override { dragHover_ = false; repaint(); }
    void filesDropped(const juce::StringArray& files, int x, int y) override;
    bool keyPressed(const juce::KeyPress& key) override;

    pss680ui::Pss680Panel& panel() { return panel_; }
    void setBrowserOverlayVisible(bool show);
    void setSettingsOverlayVisible(bool show);

private:
    void timerCallback() override;
    void applyUiPreferences(const suite::ExtendedSettings& s);
    void togglePatchBrowserOverlay();
    void toggleExtendedSettingsOverlay();

    OpenAmPss680Processor& proc_;
    pss680ui::Pss680Panel panel_;
    std::unique_ptr<suite::SuiteToolbar> suiteToolbar_;
    suite::HoverInfoBar hoverBar_;
    std::unique_ptr<suite::PatchBrowserComponent> patchBrowser_;
    std::unique_ptr<suite::ExtendedSettingsDialog> settingsDialog_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
    juce::TooltipWindow tooltipWindow_{ this, 550 };
    suite::UiTheme uiTheme_ = suite::UiTheme::Original;
    bool showHoverBar_ = true;
    bool dragHover_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAmPss680Editor)
};
