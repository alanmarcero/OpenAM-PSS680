#include "PluginEditor.h"
#include <algorithm>
#include <cmath>

OpenAmPss680Editor::OpenAmPss680Editor(OpenAmPss680Processor& proc)
    : AudioProcessorEditor(&proc), proc_(proc), panel_(proc) {
    setWantsKeyboardFocus(false);
    addAndMakeVisible(panel_);

    panel_.onToggleEditorExpanded = [this](bool expanded) {
        setEditorExpanded(expanded);
    };
    panel_.onOpenPatchBrowser = [this] { togglePatchBrowserOverlay(); };
    panel_.onOpenSettings = [this] { toggleExtendedSettingsOverlay(); };

    applyUiPreferences(proc_.getExtendedSettings());

    const bool startExpanded = proc_.savedEditorExpanded();
    panel_.setExpanded(startExpanded);
    setResizable(true, true);
    updateResizeConstraints(startExpanded);

    const int logicalH = startExpanded ? kExpandedH : kCollapsedH;
    const int sw = proc_.savedEditorWidth();
    const int sh = proc_.savedEditorHeight();
    if (sw >= 720 && sh >= 360) {
        const int fittedW = computeFittedWidth(sw, kWidth, logicalH);
        const int fittedH = juce::roundToInt(double(fittedW) * double(logicalH) / double(kWidth));
        setSize(fittedW, fittedH);
    }
    if (sw < 720 || sh < 360) {
        const int fittedW = computeFittedWidth(kWidth, kWidth, logicalH);
        const int fittedH = juce::roundToInt(double(fittedW) * double(logicalH) / double(kWidth));
        setSize(fittedW, fittedH);
    }

    startTimerHz(20);
}

OpenAmPss680Editor::~OpenAmPss680Editor() {
    stopTimer();
    juce::PopupMenu::dismissAllActiveMenus();
    stopAuditionNote();
    panel_.releaseAllPerformanceInputs();
    fileChooser_.reset();
    patchBrowser_.reset();
    settingsDialog_.reset();
}

void OpenAmPss680Editor::stopAuditionNote() {
    if (!auditionKeyActive_)
        return;
    proc_.uiSetKeyboardKey(24, false, 0);
    auditionKeyActive_ = false;
    auditionTicksRemaining_ = 0;
}

void OpenAmPss680Editor::syncOverlayFocusState() {
    panel_.setOverlayActive(patchBrowser_ != nullptr || settingsDialog_ != nullptr);
}

int OpenAmPss680Editor::computeFittedWidth(int currentWidth, int logicalW, int logicalH) {
    int maxW = 2880;
    int maxH = kExpandedH * 2;
    if (auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
        const auto area = disp->userArea;
        if (area.getWidth() >= 720 && area.getHeight() >= 480) {
            maxW = int(double(area.getWidth()) * 0.94);
            maxH = int(double(area.getHeight()) * 0.90);
        }
    }
    const int maxWForHeight = int(std::floor(double(maxH) * double(logicalW) / double(std::max(1, logicalH))));
    const int capW = std::max(720, std::min(maxW, maxWForHeight));
    return std::clamp(currentWidth, 720, capW);
}

void OpenAmPss680Editor::updateResizeConstraints(bool expanded) {
    const int logicalH = expanded ? kExpandedH : kCollapsedH;
    const int minH = juce::roundToInt(720.0 * double(logicalH) / double(kWidth));
    const int maxH = juce::roundToInt(2880.0 * double(logicalH) / double(kWidth));
    setResizeLimits(720, minH, 2880, maxH);
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio(double(kWidth) / double(logicalH));
}

void OpenAmPss680Editor::setEditorExpanded(bool expanded) {
    panel_.setExpanded(expanded);
    proc_.setSavedEditorExpanded(expanded);
    updateResizeConstraints(expanded);

    const int logicalH = expanded ? kExpandedH : kCollapsedH;
    const int targetW = computeFittedWidth(getWidth() >= 720 ? getWidth() : kWidth, kWidth, logicalH);
    const int targetH = juce::roundToInt(double(targetW) * double(logicalH) / double(kWidth));
    setSize(targetW, targetH);
    resized();
    repaint();
}

void OpenAmPss680Editor::applyUiPreferences(const suite::ExtendedSettings& s) {
    setWantsKeyboardFocus(s.qwertyCaptureEnabled);
    panel_.setQwertyCaptureEnabled(s.qwertyCaptureEnabled);
    panel_.setScrollWheelEnabled(s.scrollWheelEnabled);
    tooltipWindow_.setMillisecondsBeforeTipAppears(s.tooltipsEnabled ? 550 : 1000000);
    repaint();
}

void OpenAmPss680Editor::setBrowserOverlayVisible(bool show) {
    if (show && !patchBrowser_) {
        togglePatchBrowserOverlay();
        return;
    }
    if (!show && patchBrowser_) {
        stopAuditionNote();
        patchBrowser_.reset();
        syncOverlayFocusState();
        repaint();
    }
}

void OpenAmPss680Editor::setSettingsOverlayVisible(bool show) {
    if (show && !settingsDialog_) {
        toggleExtendedSettingsOverlay();
        return;
    }
    if (!show && settingsDialog_) {
        settingsDialog_.reset();
        syncOverlayFocusState();
        repaint();
    }
}

void OpenAmPss680Editor::togglePatchBrowserOverlay() {
    if (patchBrowser_) {
        stopAuditionNote();
        patchBrowser_.reset();
        syncOverlayFocusState();
        repaint();
        return;
    }
    panel_.releaseAllPerformanceInputs();
    settingsDialog_.reset();
    proc_.rebuildPatchManagerBanks();

    suite::PatchBrowserComponent::Callbacks cb;
    cb.onLoadPatch = [this](const suite::PatchRecord& r) { proc_.loadPatchRecord(r); };
    // Timed auto-audition note-on/note-off (fixes stuck key 24 bug).
    cb.onAutoAudition = [this] {
        if (auditionKeyActive_)
            proc_.uiSetKeyboardKey(24, false, 0);
        proc_.uiSetKeyboardKey(24, true, 108);
        auditionKeyActive_ = true;
        auditionTicksRemaining_ = 9; // ~450 ms @ 20 Hz
    };
    cb.onStopAudition = [this] { stopAuditionNote(); };
    cb.onSavePatch = [this](const juce::String& name, const juce::String& cat) {
        const auto bankId = (patchBrowser_ != nullptr && patchBrowser_->selectedBankId().isNotEmpty())
            ? patchBrowser_->selectedBankId()
            : juce::String("user_default");
        proc_.saveCurrentPatchToUserBank(name, bankId, cat);
        if (patchBrowser_ != nullptr)
            patchBrowser_->reload();
    };
    cb.onSavePatchAs = cb.onSavePatch;
    cb.onRevertPatch = [this] { proc_.revertToSavedPatch(); };
    cb.onInitPatch = [this] { proc_.initPatch(); };
    cb.onMutatePatch = [this](float amt) { proc_.mutateCurrentPatch(amt); };
    cb.onCopyPatch = [this] { proc_.copyPatchToClipboard(); };
    cb.onPastePatch = [this] { proc_.pastePatchFromClipboard(); };
    cb.onImportFiles = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Import PSS-680 SysEx (.syx/.mid), Patches, or ROM ZIP",
            juce::File::getSpecialLocation(juce::File::userHomeDirectory),
            "*.syx;*.mid;*.midi;*.pss680patch;*.zip;*.bin;*.rom");
        juce::Component::SafePointer<OpenAmPss680Editor> safe(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectMultipleItems,
                                  [safe](const juce::FileChooser& fc) {
                                      if (safe == nullptr)
                                          return;
                                      for (const auto& f : fc.getResults())
                                          safe->proc_.importPatchFile(f);
                                      safe->proc_.rebuildPatchManagerBanks();
                                      if (safe->patchBrowser_)
                                          safe->patchBrowser_->reload();
                                  });
    };
    cb.onExportSyx = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Export PSS-680 Format 00H SysEx (.syx)",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("pss680_voice.syx"),
            "*.syx");
        juce::Component::SafePointer<OpenAmPss680Editor> safe(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe](const juce::FileChooser& fc) {
                                      if (safe == nullptr)
                                          return;
                                      const auto f = fc.getResult();
                                      if (f != juce::File())
                                          safe->proc_.saveCustomBankSysexFile(f, 0);
                                  });
    };
    cb.onExportZip = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Export PSS-680 Patch Pack (.zip)",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("OpenAM-PSS680-Pack.zip"),
            "*.zip");
        juce::Component::SafePointer<OpenAmPss680Editor> safe(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe](const juce::FileChooser& fc) {
                                      if (safe == nullptr)
                                          return;
                                      const auto f = fc.getResult();
                                      if (f != juce::File())
                                          safe->proc_.exportPatchPackZip(f);
                                  });
    };
    cb.onCreateUserBank = [this](const juce::String& n) { proc_.createUserPatchBank(n); if (patchBrowser_) patchBrowser_->reload(); };
    cb.onRenameUserBank = [this](const juce::String& id, const juce::String& n) { proc_.renameUserPatchBank(id, n); if (patchBrowser_) patchBrowser_->reload(); };
    cb.onDuplicateUserBank = [this](const juce::String& id) { proc_.duplicateUserPatchBank(id); if (patchBrowser_) patchBrowser_->reload(); };
    cb.onDeleteUserBank = [this](const juce::String& id) { proc_.deleteUserPatchBank(id); if (patchBrowser_) patchBrowser_->reload(); };
    cb.onRescan = [this] { proc_.rebuildPatchManagerBanks(); };
    cb.onClose = [this] { stopAuditionNote(); patchBrowser_.reset(); syncOverlayFocusState(); repaint(); };

    patchBrowser_ = std::make_unique<suite::PatchBrowserComponent>(proc_.patchManager(), std::move(cb));
    addAndMakeVisible(*patchBrowser_);
    syncOverlayFocusState();
    resized();
}

void OpenAmPss680Editor::toggleExtendedSettingsOverlay() {
    if (settingsDialog_) {
        settingsDialog_.reset();
        syncOverlayFocusState();
        repaint();
        return;
    }
    stopAuditionNote();
    panel_.releaseAllPerformanceInputs();
    patchBrowser_.reset();

    suite::ExtendedSettingsDialog::Callbacks cb;
    cb.onSettingsChanged = [this](const suite::ExtendedSettings& next) {
        proc_.applyExtendedSettings(next);
        applyUiPreferences(next);
    };
    cb.onSaveDefaults = [this]() { proc_.getExtendedSettings().saveDefaults("OpenAM-PSS680"); };
    cb.onSaveCcProfile = [this](const juce::File& f) { proc_.midiCc().saveProfile(f); };
    cb.onLoadCcProfile = [this](const juce::File& f) { proc_.midiCc().loadProfile(f); };
    cb.onClose = [this] { settingsDialog_.reset(); syncOverlayFocusState(); repaint(); };

    auto romInfo = proc_.buildHardwareRomInfo();
    romInfo.onBrowseRom = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Select PSS-680 ROM archive (.zip) or .bin file",
            juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*.zip;*.bin;*.rom");
        juce::Component::SafePointer<OpenAmPss680Editor> safe(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe](const juce::FileChooser& fc) {
                                      if (safe == nullptr)
                                          return;
                                      const auto f = fc.getResult();
                                      if (f.exists())
                                          safe->proc_.loadRomsFromFolderOrZip(f);
                                  });
    };
    romInfo.onBackupNvram = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Save PSS-680 TC5565 8KB SRAM Backup",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("pss680_nvram.bin"), "*.bin");
        juce::Component::SafePointer<OpenAmPss680Editor> safe(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe](const juce::FileChooser& fc) {
                                      if (safe == nullptr)
                                          return;
                                      const auto f = fc.getResult();
                                      if (f != juce::File())
                                          safe->proc_.exportNvramBackup(f);
                                  });
    };
    romInfo.onRestoreNvram = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Restore PSS-680 TC5565 8KB SRAM Backup",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.bin");
        juce::Component::SafePointer<OpenAmPss680Editor> safe(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe](const juce::FileChooser& fc) {
                                      if (safe == nullptr)
                                          return;
                                      const auto f = fc.getResult();
                                      if (f.existsAsFile())
                                          safe->proc_.importNvramBackup(f);
                                  });
    };

    settingsDialog_ = std::make_unique<suite::ExtendedSettingsDialog>(
        proc_.getExtendedSettings(), &proc_.midiCc(), &proc_.mtsClient(), romInfo, std::move(cb), "OpenAM-PSS680");
    addAndMakeVisible(*settingsDialog_);
    syncOverlayFocusState();
    resized();
}

void OpenAmPss680Editor::timerCallback() {
    if (!auditionKeyActive_)
        return;
    if (--auditionTicksRemaining_ <= 0) {
        proc_.uiSetKeyboardKey(24, false, 0);
        auditionKeyActive_ = false;
    }
}

void OpenAmPss680Editor::paint(juce::Graphics& g) {
    g.fillAll(pss680ui::pal::kStudioBg);

    const auto footer = getLocalBounds().removeFromBottom(kFooterH);
    g.setColour(pss680ui::pal::kTopBarBg);
    g.fillRect(footer);
    g.setColour(pss680ui::pal::kTopBarBorder);
    g.fillRect(footer.getX(), footer.getY(), footer.getWidth(), 1);

    g.setColour(pss680ui::pal::kSilkMuted.withAlpha(0.85f));
    g.setFont(juce::Font(juce::FontOptions(11.0f)));
    g.drawText("v" JucePlugin_VersionString,
               footer.reduced(8, 1).withTrimmedRight(18),
               juce::Justification::centredRight, false);
}

void OpenAmPss680Editor::paintOverChildren(juce::Graphics& g) {
    if (!dragHover_)
        return;
    const auto b = getLocalBounds().toFloat().reduced(10.0f);
    g.setColour(juce::Colour(0xD80D1016));
    g.fillRoundedRectangle(b, 10.0f);
    g.setColour(pss680ui::pal::kSilkBlue);
    g.drawRoundedRectangle(b, 10.0f, 2.5f);
    g.setFont(juce::Font(juce::FontOptions(20.0f).withStyle("Bold")));
    g.setColour(juce::Colours::white);
    g.drawText(dragBanner_.isNotEmpty() ? dragBanner_
                                       : "DROP PSS-680 SYSEX (.SYX / .MID), PATCH, OR ROM (.ZIP / .BIN)",
               b.toNearestInt(), juce::Justification::centred);
}

void OpenAmPss680Editor::resized() {
    proc_.setSavedEditorSize(getWidth(), getHeight());
    const auto contentArea = getLocalBounds().withTrimmedBottom(kFooterH);
    panel_.setBounds(contentArea);

    const int topBarPx = juce::roundToInt(double(pss680ui::Pss680Panel::kTopBarH)
                                          * double(contentArea.getHeight()) / double(panel_.logicalHeight()));
    const auto overlayArea = contentArea.withTrimmedTop(topBarPx);
    auto fitOverlay = [&](juce::Component& c, int minW, int minH) {
        c.setTransform({});
        if (overlayArea.getWidth() >= minW && overlayArea.getHeight() >= minH) {
            c.setBounds(overlayArea);
            return;
        }
        const float sx = static_cast<float>(overlayArea.getWidth()) / static_cast<float>(std::max(1, minW));
        const float sy = static_cast<float>(overlayArea.getHeight()) / static_cast<float>(std::max(1, minH));
        const float s = std::clamp(std::min(1.0f, std::min(sx, sy)), 0.45f, 1.0f);
        const int logicalW = std::max(minW, static_cast<int>(std::floor(static_cast<float>(overlayArea.getWidth()) / s)));
        const int logicalH = std::max(minH, static_cast<int>(std::floor(static_cast<float>(overlayArea.getHeight()) / s)));
        c.setBounds(0, 0, logicalW, logicalH);
        c.setTransform(juce::AffineTransform::scale(s).translated(static_cast<float>(overlayArea.getX()),
                                                                  static_cast<float>(overlayArea.getY())));
    };
    if (patchBrowser_)
        fitOverlay(*patchBrowser_, 760, 420);
    if (settingsDialog_)
        fitOverlay(*settingsDialog_, 760, 420);
}

bool OpenAmPss680Editor::isInterestedInFileDrag(const juce::StringArray& files) {
    return classifyDroppedFiles(files).anySupported;
}

void OpenAmPss680Editor::fileDragEnter(const juce::StringArray& files, int, int) {
    const auto cls = classifyDroppedFiles(files);
    dragHover_ = cls.anySupported;
    dragBanner_ = cls.bannerText;
    repaint();
}

void OpenAmPss680Editor::fileDragExit(const juce::StringArray&) {
    dragHover_ = false;
    dragBanner_.clear();
    repaint();
}

void OpenAmPss680Editor::filesDropped(const juce::StringArray& files, int, int) {
    dragHover_ = false;
    dragBanner_.clear();
    for (const auto& f : files)
        proc_.importPatchFile(juce::File(f));
    panel_.refreshSnapshot();
    repaint();
}

bool OpenAmPss680Editor::keyPressed(const juce::KeyPress& key) {
    if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
        return false;
    const bool overlayOpen = patchBrowser_ != nullptr || settingsDialog_ != nullptr;
    const bool textInputActive =
        dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr;
    if (key.isKeyCode(juce::KeyPress::escapeKey)) {
        if (proc_.midiCc().isLearning()) {
            proc_.midiCc().cancelLearn();
            return true;
        }
        if (patchBrowser_) {
            setBrowserOverlayVisible(false);
            return true;
        }
        if (settingsDialog_) {
            setSettingsOverlayVisible(false);
            return true;
        }
        stopAuditionNote();
        panel_.releaseAllPerformanceInputs();
        proc_.uiClearAllKeys();
        return true;
    }
    if (overlayOpen || textInputActive)
        return false;
    if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'Z' || key.getKeyCode() == 'z')) {
        if (key.getModifiers().isShiftDown()) {
            proc_.performRedo();
            return true;
        }
        proc_.performUndo();
        return true;
    }
    return false;
}
