#pragma once

#include "PluginProcessor.h"
#include "ui/Pss680Panel.h"
#include <juce_audio_processors/juce_audio_processors.h>

class OpenAmPss680Editor : public juce::AudioProcessorEditor {
public:
    explicit OpenAmPss680Editor(OpenAmPss680Processor& proc);
    ~OpenAmPss680Editor() override = default;

    void resized() override;
    pss680ui::Pss680Panel& panel() { return panel_; }

private:
    pss680ui::Pss680Panel panel_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAmPss680Editor)
};
