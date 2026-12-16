#include "PluginEditor.h"
#include <algorithm>

OpenAmPss680Editor::OpenAmPss680Editor(OpenAmPss680Processor& proc)
    : AudioProcessorEditor(&proc), proc_(proc), panel_(proc) {
    setWantsKeyboardFocus(false);
    addAndMakeVisible(panel_);
    addAndMakeVisible(hoverBar_);

    panel_.onHoverInfo = [this](const juce::String& n, const juce::String& v, int cc, bool lck, bool lrn, const juce::String& d) {
        if (n.isEmpty()) hoverBar_.clearInfo();
        else             hoverBar_.setInfo(n, v, cc, lck, lrn, d);
    };

    suite::SuiteToolbar::Callbacks cb;
    cb.onPrevPatch = [this] {
        const int cur = proc_.getCurrentProgram();
        proc_.setCurrentProgram((cur + 99) % 100);
    };
    cb.onNextPatch = [this] {
        const int cur = proc_.getCurrentProgram();
        proc_.setCurrentProgram((cur + 1) % 100);
    };
    cb.onOpenBrowser = [this] { togglePatchBrowserOverlay(); };
    cb.onUndo = [this] { proc_.performUndo(); };
    cb.onRedo = [this] { proc_.performRedo(); };
    cb.onSelectAb = [this](int slot) { proc_.selectAbSlot(slot); };
    cb.onCopyAb = [this] { proc_.copyActiveAbSlot(); };
    cb.onPanic = [this] { proc_.uiClearAllKeys(); };
    cb.onMasterVolumeChanged = [this](float db) {
        auto s = proc_.getExtendedSettings();
        s.rt.masterVolumeDb = db;
        proc_.applyExtendedSettings(s);
    };
    cb.onLimiterModeChanged = [this](int mode) {
        auto s = proc_.getExtendedSettings();
        s.rt.limiterMode = mode;
        proc_.applyExtendedSettings(s);
    };
    cb.onMasterLockToggled = [this](bool locked) {
        auto s = proc_.getExtendedSettings();
        s.rt.lockMasterSection = locked;
        proc_.applyExtendedSettings(s);
    };
    cb.onRenderWav = [this]() -> juce::File { return proc_.renderPreviewWav(); };
    cb.onRenderMidi = [this]() -> juce::File { return proc_.renderSeqMidiClip(); };
    cb.onTogglePostFx = [this] {
        const auto next = (panel_.centerView() == pss680ui::Pss680Panel::CenterView::Hardware)
            ? pss680ui::Pss680Panel::CenterView::DeepSynth
            : pss680ui::Pss680Panel::CenterView::Hardware;
        panel_.setCenterView(next);
        if (suiteToolbar_)
            suiteToolbar_->setPostFxActive(next == pss680ui::Pss680Panel::CenterView::DeepSynth);
    };
    cb.onZoomSelected = [this](float factor) {
        if (factor <= 0.0f) {
            if (auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
                const auto area = disp->userArea;
                factor = std::min(static_cast<float>(area.getWidth() - 40) / static_cast<float>(kWidth),
                                  static_cast<float>(area.getHeight() - 60) / static_cast<float>(kHeight));
            } else {
                factor = 1.0f;
            }
        }
        factor = std::clamp(factor, 0.5f, 2.0f);
        setSize(juce::roundToInt(kWidth * factor), juce::roundToInt(kHeight * factor));
    };
    cb.onOpenSettings = [this] { toggleExtendedSettingsOverlay(); };

    suiteToolbar_ = std::make_unique<suite::SuiteToolbar>(std::move(cb), true, true, false);
    addAndMakeVisible(*suiteToolbar_);

    applyUiPreferences(proc_.getExtendedSettings());

    setResizable(true, true);
    setResizeLimits(720, 414, 2880, 1656);
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio(static_cast<double>(kWidth) / static_cast<double>(kHeight));

    const int sw = proc_.savedEditorWidth();
    const int sh = proc_.savedEditorHeight();
    if (sw >= 720 && sh >= 414) setSize(sw, sh);
    else                        setSize(kWidth, kHeight);

    startTimerHz(20);
}

OpenAmPss680Editor::~OpenAmPss680Editor() {
    stopTimer();
    fileChooser_.reset();
    patchBrowser_.reset();
    settingsDialog_.reset();
    suiteToolbar_.reset();
}

void OpenAmPss680Editor::applyUiPreferences(const suite::ExtendedSettings& s) {
    uiTheme_ = s.theme;
    showHoverBar_ = s.hoverBarEnabled;
    setWantsKeyboardFocus(s.qwertyCaptureEnabled);
    panel_.setQwertyCaptureEnabled(s.qwertyCaptureEnabled);
    panel_.setScrollWheelEnabled(s.scrollWheelEnabled);
    tooltipWindow_.setMillisecondsBeforeTipAppears(s.tooltipsEnabled ? 550 : 1000000);
    hoverBar_.setVisible(showHoverBar_);
    const auto th = suite::ToolbarTheme::forTheme(uiTheme_, juce::Colour(0xFF22C9C0));
    if (suiteToolbar_) suiteToolbar_->setTheme(th);
    hoverBar_.setTheme(th);
    resized();
    repaint();
}

void OpenAmPss680Editor::setBrowserOverlayVisible(bool show) {
    if (show && !patchBrowser_) { togglePatchBrowserOverlay(); return; }
    if (!show && patchBrowser_) { patchBrowser_.reset(); repaint(); }
}

void OpenAmPss680Editor::setSettingsOverlayVisible(bool show) {
    if (show && !settingsDialog_) { toggleExtendedSettingsOverlay(); return; }
    if (!show && settingsDialog_) { settingsDialog_.reset(); repaint(); }
}

void OpenAmPss680Editor::togglePatchBrowserOverlay() {
    if (patchBrowser_) { patchBrowser_.reset(); repaint(); return; }
    settingsDialog_.reset();
    proc_.rebuildPatchManagerBanks();

    suite::PatchBrowserComponent::Callbacks cb;
    cb.onLoadPatch = [this](const suite::PatchRecord& r) { proc_.loadPatchRecord(r); };
    cb.onAutoAudition = [this] { proc_.uiSetKeyboardKey(24, true); };
    cb.onSavePatch = [this](const juce::String& n, const juce::String&) {
        proc_.saveCurrentPatchToUserBank(n, "user_default");
    };
    cb.onSavePatchAs = cb.onSavePatch;
    cb.onRevertPatch = [this] { proc_.revertToSavedPatch(); };
    cb.onInitPatch = [this] { proc_.initPatch(); };
    cb.onMutatePatch = [this](float amt) { proc_.mutateCurrentPatch(amt); };
    cb.onCopyPatch = [this] { proc_.copyPatchToClipboard(); };
    cb.onPastePatch = [this] { proc_.pastePatchFromClipboard(); };
    cb.onImportFiles = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Import PSS-680 Patches / SysEx / ROM ZIP",
            juce::File::getSpecialLocation(juce::File::userHomeDirectory),
            "*.syx;*.pss680patch;*.zip;*.bin;*.rom");
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectMultipleItems,
                                  [this](const juce::FileChooser& fc) {
                                      for (const auto& f : fc.getResults()) proc_.importPatchFile(f);
                                      proc_.rebuildPatchManagerBanks();
                                      if (patchBrowser_) patchBrowser_->reload();
                                  });
    };
    cb.onExportSyx = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Export PSS-680 Custom Bank SysEx (.syx)",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("pss680_bank1.syx"),
            "*.syx");
        fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                                  [this](const juce::FileChooser& fc) {
                                      const auto f = fc.getResult();
                                      if (f != juce::File()) proc_.saveCustomBankSysexFile(f, 0);
                                  });
    };
    cb.onExportZip = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Export PSS-680 Patch Pack (.zip)",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("OpenAM-PSS680-Pack.zip"),
            "*.zip");
        fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                                  [this](const juce::FileChooser& fc) {
                                      const auto f = fc.getResult();
                                      if (f != juce::File()) proc_.exportPatchPackZip(f);
                                  });
    };
    cb.onCreateUserBank = [this](const juce::String& n) { proc_.createUserPatchBank(n); if (patchBrowser_) patchBrowser_->reload(); };
    cb.onRenameUserBank = [this](const juce::String& id, const juce::String& n) { proc_.renameUserPatchBank(id, n); if (patchBrowser_) patchBrowser_->reload(); };
    cb.onDuplicateUserBank = [this](const juce::String& id) { proc_.duplicateUserPatchBank(id); if (patchBrowser_) patchBrowser_->reload(); };
    cb.onDeleteUserBank = [this](const juce::String& id) { proc_.deleteUserPatchBank(id); if (patchBrowser_) patchBrowser_->reload(); };
    cb.onClose = [this] { patchBrowser_.reset(); repaint(); };

    patchBrowser_ = std::make_unique<suite::PatchBrowserComponent>(proc_.patchManager(), std::move(cb));
    addAndMakeVisible(*patchBrowser_);
    resized();
}

void OpenAmPss680Editor::toggleExtendedSettingsOverlay() {
    if (settingsDialog_) { settingsDialog_.reset(); repaint(); return; }
    patchBrowser_.reset();

    suite::ExtendedSettingsDialog::Callbacks cb;
    cb.onSettingsChanged = [this](const suite::ExtendedSettings& next) {
        proc_.applyExtendedSettings(next);
        applyUiPreferences(next);
    };
    cb.onSaveDefaults = [this]() { proc_.getExtendedSettings().saveDefaults("OpenAM-PSS680"); };
    cb.onClose = [this] { settingsDialog_.reset(); repaint(); };

    auto romInfo = proc_.buildHardwareRomInfo();
    romInfo.onBrowseRom = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Select yamaha_pss680.zip or ROM file",
            juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*.zip;*.bin;*.rom");
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [this](const juce::FileChooser& fc) {
                                      const auto f = fc.getResult();
                                      if (f.exists()) proc_.loadRomsFromFolderOrZip(f);
                                  });
    };
    romInfo.onBackupNvram = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Save PSS-680 TC5565 8KB SRAM Backup",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("pss680_nvram.bin"), "*.bin");
        fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                                  [this](const juce::FileChooser& fc) {
                                      const auto f = fc.getResult();
                                      if (f != juce::File()) proc_.exportNvramBackup(f);
                                  });
    };
    romInfo.onRestoreNvram = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Restore PSS-680 TC5565 8KB SRAM Backup",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.bin");
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [this](const juce::FileChooser& fc) {
                                      const auto f = fc.getResult();
                                      if (f.existsAsFile()) proc_.importNvramBackup(f);
                                  });
    };

    settingsDialog_ = std::make_unique<suite::ExtendedSettingsDialog>(
        proc_.getExtendedSettings(), &proc_.midiCc(), &proc_.mtsClient(), romInfo, std::move(cb), "OpenAM-PSS680");
    addAndMakeVisible(*settingsDialog_);
    resized();
}

void OpenAmPss680Editor::timerCallback() {
    if (!suiteToolbar_) return;
    const auto s = proc_.getUiSnapshot();
    const juce::String pName = proc_.getProgramName(proc_.getCurrentProgram());
    suiteToolbar_->setPatchDisplay(pName.isNotEmpty() ? pName : "00 Synth Brass", proc_.isPatchDirty());
    suiteToolbar_->setUndoState(proc_.canUndo(), proc_.canRedo());
    suiteToolbar_->setAbState(proc_.abActiveSlot());
    const auto& ext = proc_.getExtendedSettings();
    suiteToolbar_->setMasterState(ext.rt.masterVolumeDb, ext.rt.limiterMode, ext.rt.lockMasterSection);
    suiteToolbar_->setPostFxActive(panel_.centerView() == pss680ui::Pss680Panel::CenterView::DeepSynth);
    int voices = 0;
    for (int i = 0; i < 12; ++i) if (s.panel.activeFmVoices & (1u << i)) ++voices;
    suiteToolbar_->updateTelemetry(s.panel.peakL, s.panel.peakR, s.limiterGrDb, s.clipped, voices, s.cpuLoadPct);
}

void OpenAmPss680Editor::paint(juce::Graphics& g) {
    g.fillAll(suite::ToolbarTheme::forTheme(uiTheme_, juce::Colour(0xFF22C9C0)).bg);
}

void OpenAmPss680Editor::paintOverChildren(juce::Graphics& g) {
    if (!dragHover_) return;
    const auto b = getLocalBounds().toFloat().reduced(8.0f);
    g.setColour(juce::Colour(0xCC0A0D12));
    g.fillRoundedRectangle(b, 10.0f);
    g.setColour(juce::Colour(0xFF22C9C0));
    g.drawRoundedRectangle(b, 10.0f, 2.5f);
    g.setFont(juce::Font(juce::FontOptions(22.0f).withStyle("Bold")));
    g.setColour(juce::Colours::white);
    g.drawText("DROP YAMAHA PSS-680 ROM (.ZIP / .BIN) OR SYSEX (.SYX)",
               b.toNearestInt(), juce::Justification::centred);
}

void OpenAmPss680Editor::resized() {
    proc_.setSavedEditorSize(getWidth(), getHeight());
    auto area = getLocalBounds();
    if (suiteToolbar_) suiteToolbar_->setBounds(area.removeFromTop(kToolbarH));
    if (showHoverBar_) hoverBar_.setBounds(area.removeFromBottom(kHoverH));
    else               hoverBar_.setBounds(0, 0, 0, 0);
    panel_.setBounds(area);

    auto overlayArea = getLocalBounds().withTrimmedTop(kToolbarH);
    if (patchBrowser_) patchBrowser_->setBounds(overlayArea);
    if (settingsDialog_) settingsDialog_->setBounds(overlayArea);
}

bool OpenAmPss680Editor::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& f : files) {
        const auto ext = juce::File(f).getFileExtension().toLowerCase();
        if (ext == ".zip" || ext == ".bin" || ext == ".rom" || ext == ".syx" || ext == ".pss680patch") return true;
    }
    return false;
}

void OpenAmPss680Editor::filesDropped(const juce::StringArray& files, int, int) {
    dragHover_ = false;
    for (const auto& f : files) proc_.importPatchFile(juce::File(f));
    panel_.refreshSnapshot();
    repaint();
}

bool OpenAmPss680Editor::keyPressed(const juce::KeyPress& key) {
    if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'Z' || key.getKeyCode() == 'z')) {
        if (key.getModifiers().isShiftDown()) proc_.performRedo();
        else                                  proc_.performUndo();
        return true;
    }
    return false;
}
