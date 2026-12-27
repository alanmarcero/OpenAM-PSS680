#pragma once

#include "PluginProcessor.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/PatchBrowserComponent.h"
#include "ui/Pss680Panel.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>

class OpenAmPss680Editor : public juce::AudioProcessorEditor,
                           public juce::FileDragAndDropTarget,
                           private juce::Timer {
public:
    static constexpr int kWidth          = pss680ui::Pss680Panel::kLogicalW;
    static constexpr int kFooterH        = 20;
    static constexpr int kCollapsedH     = pss680ui::Pss680Panel::kCollapsedH + kFooterH;
    static constexpr int kExpandedH      = pss680ui::Pss680Panel::kExpandedH + kFooterH;
    static constexpr int kHeight         = kCollapsedH;

    explicit OpenAmPss680Editor(OpenAmPss680Processor& proc);
    ~OpenAmPss680Editor() override;

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int, int) override;
    void fileDragExit(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;
    bool keyPressed(const juce::KeyPress& key) override;

    pss680ui::Pss680Panel& panel() { return panel_; }
    suite::PatchBrowserComponent* patchBrowserOverlay() noexcept { return patchBrowser_.get(); }
    suite::ExtendedSettingsDialog* settingsDialogOverlay() noexcept { return settingsDialog_.get(); }
    void setEditorExpanded(bool expanded);
    void setBrowserOverlayVisible(bool show);
    void setSettingsOverlayVisible(bool show);
    static int computeFittedWidth(int currentWidth, int logicalW, int logicalH);

private:
    void timerCallback() override;
    void stopAuditionNote();
    void syncOverlayFocusState();
    void applyUiPreferences(const suite::ExtendedSettings& s);
    void updateResizeConstraints(bool expanded);
    void togglePatchBrowserOverlay();
    void toggleExtendedSettingsOverlay();

    OpenAmPss680Processor& proc_;
    pss680ui::Pss680Panel panel_;
    std::unique_ptr<suite::PatchBrowserComponent> patchBrowser_;
    std::unique_ptr<suite::ExtendedSettingsDialog> settingsDialog_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
    juce::TooltipWindow tooltipWindow_{ this, 550 };

    bool dragHover_ = false;
    juce::String dragBanner_;
    bool auditionKeyActive_ = false;
    int auditionTicksRemaining_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAmPss680Editor)
};
