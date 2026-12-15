#include "PluginEditor.h"

OpenAmPss680Editor::OpenAmPss680Editor(OpenAmPss680Processor& proc)
    : AudioProcessorEditor(&proc), panel_(proc) {
    addAndMakeVisible(panel_);
    setResizable(true, true);
    setResizeLimits(960, 520, 2304, 1248);
    getConstrainer()->setFixedAspectRatio(double(pss680ui::Pss680Panel::kLogicalW) /
                                          double(pss680ui::Pss680Panel::kLogicalH));
    setSize(pss680ui::Pss680Panel::kLogicalW, pss680ui::Pss680Panel::kLogicalH);
}

void OpenAmPss680Editor::resized() {
    panel_.setBounds(getLocalBounds());
}
