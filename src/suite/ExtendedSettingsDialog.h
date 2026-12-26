/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include "ExtendedSettings.h"
#include "MidiCcMapping.h"
#include "StandaloneAudioBridge.h"
#include "SuiteToolbar.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <vector>

namespace suite
{

struct HardwareRomInfo
{
    bool isHardwareEmulator = false;
    juce::String expectedFiles;
    juce::String loadedPath;
    juce::String sha256;
    juce::String crc32Hex;
    juce::String firmwareRevision;
    juce::String dspTelemetry;
    std::function<void()> onBrowseRom;
    std::function<void()> onBackupNvram;
    std::function<void()> onRestoreNvram;
};

// Settings overlay exposing only live-wired controls for OpenAM-PSS680 (zero no-op widgets).
class ExtendedSettingsDialog final : public juce::Component
{
public:
    struct Callbacks
    {
        std::function<void(const ExtendedSettings &)> onSettingsChanged;
        std::function<void()> onSaveDefaults;
        std::function<void(const juce::File &)> onLoadScala;
        std::function<void(const juce::File &)> onLoadKbm;
        std::function<void(const juce::File &)> onLoadTun;
        std::function<void()> onResetTuning;
        std::function<void(const juce::File &)> onSaveCcProfile;
        std::function<void(const juce::File &)> onLoadCcProfile;
        std::function<void()> onClose;
    };

    ExtendedSettingsDialog(ExtendedSettings initial,
                           MidiCcMapping *midiCc,
                           const MtsEspClient *mts,
                           const HardwareRomInfo &hwInfo,
                           Callbacks cb,
                           const juce::String &pluginName = "OpenAM-PSS680")
        : settings_(std::move(initial)),
          midiCc_(midiCc),
          mts_(mts),
          hwInfo_(hwInfo),
          cb_(std::move(cb)),
          pluginName_(pluginName)
    {
        (void)mts_;
        setTitle("Settings");
        setDescription("Audio, MIDI, Scale Lock, Interface, and Hardware ROM Settings");

        closeBtn_.setButtonText("Close");
        closeBtn_.onClick = [this]() {
            setVisible(false);
            if (cb_.onClose)
                cb_.onClose();
        };
        addAndMakeVisible(closeBtn_);

        tabs_.setTabBarDepth(28);
        tabs_.addTab("Audio & Clock", juce::Colour(0xff1e222a), buildAudioTab(), true);
        tabs_.addTab("MIDI & Scale", juce::Colour(0xff1e222a), buildMidiTab(), true);
        tabs_.addTab("Interface & HW", juce::Colour(0xff1e222a), buildInterfaceTab(), true);
        tabs_.addTab("Guide", juce::Colour(0xff1e222a), buildGuideTab(), true);
        addAndMakeVisible(tabs_);
    }

    void setTheme(const ToolbarTheme &t)
    {
        theme_ = t;
        repaint();
    }

    int numSettingsTabs() const noexcept { return tabs_.getNumTabs(); }
    void setActiveSettingsTab(int idx) { tabs_.setCurrentTabIndex(idx, false); }

    void paint(juce::Graphics &g) override
    {
        g.fillAll(theme_.bg.withAlpha(0.98f));
        g.setColour(theme_.border);
        g.drawRect(getLocalBounds().toFloat(), 1.5f);
        g.setColour(theme_.ink);
        g.setFont(juce::FontOptions(14.0f, juce::Font::bold));
        g.drawText(pluginName_.toUpperCase() + " SETTINGS", 12, 8, 380, 24, juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced(10);
        auto top = r.removeFromTop(28);
        closeBtn_.setBounds(top.removeFromRight(68));
        r.removeFromTop(6);
        tabs_.setBounds(r);
    }

private:
    void emitChange()
    {
        if (cb_.onSettingsChanged)
            cb_.onSettingsChanged(settings_);
    }

    juce::Component *buildAudioTab()
    {
        auto *page = new juce::Component();
        int y = 12;

        auto addToggle = [&](const juce::String &label, bool val, std::function<void(bool)> fn) {
            auto *tb = new MenuGuard<juce::ToggleButton>(label);
            tb->setToggleState(val, juce::dontSendNotification);
            tb->onClick = [tb, cbFn = std::move(fn)]() { cbFn(tb->getToggleState()); };
            tb->setBounds(12, y, 320, 24);
            page->addAndMakeVisible(tb);
            y += 28;
        };

        auto addCombo = [&](const juce::String &label, const juce::StringArray &items, int curIdx, std::function<void(int)> fn) {
            auto *lbl = new juce::Label({}, label);
            lbl->setBounds(12, y, 150, 24);
            page->addAndMakeVisible(lbl);
            auto *cb = new juce::ComboBox();
            for (int i = 0; i < items.size(); ++i)
                cb->addItem(items[i], i + 1);
            cb->setSelectedId(curIdx + 1, juce::dontSendNotification);
            cb->onChange = [cb, cbFn = std::move(fn)]() { cbFn(cb->getSelectedId() - 1); };
            cb->setBounds(166, y, 170, 24);
            page->addAndMakeVisible(cb);
            y += 30;
        };

        addCombo("Safety Limiter:", {"Off", "Soft Clip (0 smp)", "Brickwall (0 smp)", "Lookahead (64 smp)"},
                 settings_.rt.limiterMode, [this](int idx) { settings_.rt.limiterMode = idx; emitChange(); });

        auto *ceilLbl = new juce::Label({}, "Limiter Ceiling (dB):");
        ceilLbl->setBounds(12, y, 150, 24);
        page->addAndMakeVisible(ceilLbl);
        auto *ceilSlider = new MenuGuard<juce::Slider>(juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
        ceilSlider->setRange(-6.0, 0.0, 0.1);
        ceilSlider->setValue(settings_.rt.limiterCeilingDb, juce::dontSendNotification);
        ceilSlider->setBounds(166, y, 170, 24);
        ceilSlider->onValueChange = [this, ceilSlider]() {
            settings_.rt.limiterCeilingDb = static_cast<float>(ceilSlider->getValue());
            emitChange();
        };
        page->addAndMakeVisible(ceilSlider);
        y += 32;

        addToggle("Turbo MIDI UART (faster than 31.25 kbps)", settings_.rt.turboMidi, [this](bool v) {
            settings_.rt.turboMidi = v;
            emitChange();
        });
        addToggle("Send DAW MIDI Clock to PSS-680 (Off by default)", settings_.rt.sendDawMidiClock, [this](bool v) {
            settings_.rt.sendDawMidiClock = v;
            emitChange();
        });

        auto &bridge = StandaloneAudioBridge::instance();
        const int rightX = 360;
        if (auto *dm = bridge.getDeviceManager()) {
            auto *hdr = new juce::Label({}, "Standalone Audio / MIDI Device (RT Latency: "
                                                + juce::String(bridge.currentRoundTripLatencyMs(), 1) + " ms)");
            hdr->setBounds(rightX, 8, 360, 22);
            page->addAndMakeVisible(hdr);

            static constexpr int kBufs[5] = {32, 64, 128, 256, 512};
            for (int i = 0; i < 5; ++i) {
                auto *b = new MenuGuard<juce::TextButton>(juce::String(kBufs[i]));
                b->setBounds(rightX + i * 50, 34, 46, 22);
                b->onClick = [sz = kBufs[i], hdr]() {
                    const auto err = StandaloneAudioBridge::instance().setBufferSizeSafe(sz);
                    hdr->setText(err.isEmpty()
                                     ? ("Standalone Audio (RT Latency: "
                                        + juce::String(StandaloneAudioBridge::instance().currentRoundTripLatencyMs(), 1) + " ms)")
                                     : ("Rolled back: " + err),
                                 juce::dontSendNotification);
                };
                page->addAndMakeVisible(b);
            }

            auto *testBtn = new MenuGuard<juce::TextButton>("Test Output");
            testBtn->setBounds(rightX + 256, 34, 96, 22);
            testBtn->onClick = []() { StandaloneAudioBridge::instance().triggerTestOutput(); };
            page->addAndMakeVisible(testBtn);

            auto *selector = new juce::AudioDeviceSelectorComponent(*dm, 0, 2, 1, 2, true, true, true, false);
            selector->setBounds(rightX, 66, 360, 270);
            page->addAndMakeVisible(selector);
            return page;
        }

        auto *info = new juce::Label({}, "Audio device and buffer size are managed by your host DAW.\n"
                                         "Run the Standalone app for direct ASIO / WASAPI / CoreAudio / JACK setup.");
        info->setBounds(rightX, 14, 340, 80);
        page->addAndMakeVisible(info);
        return page;
    }

    juce::Component *buildMidiTab()
    {
        auto *page = new juce::Component();
        int y = 12;

        auto *pcIgn = new MenuGuard<juce::ToggleButton>("Ignore Incoming MIDI Program Changes");
        pcIgn->setToggleState(settings_.rt.ignoreProgramChange, juce::dontSendNotification);
        pcIgn->setBounds(12, y, 310, 24);
        pcIgn->onClick = [this, pcIgn]() { settings_.rt.ignoreProgramChange = pcIgn->getToggleState(); emitChange(); };
        page->addAndMakeVisible(pcIgn);
        y += 28;

        auto *chLbl = new juce::Label({}, "MIDI Input Channel:");
        chLbl->setBounds(12, y, 150, 24);
        page->addAndMakeVisible(chLbl);
        auto *chBox = new juce::ComboBox();
        chBox->addItem("Omni (All 1-16)", 1);
        for (int ch = 1; ch <= 16; ++ch)
            chBox->addItem("Channel " + juce::String(ch), ch + 1);
        chBox->setSelectedId(settings_.rt.midiChannelFilter + 1, juce::dontSendNotification);
        chBox->setBounds(166, y, 165, 24);
        chBox->onChange = [this, chBox]() { settings_.rt.midiChannelFilter = chBox->getSelectedId() - 1; emitChange(); };
        page->addAndMakeVisible(chBox);
        y += 30;

        auto *velLbl = new juce::Label({}, "Velocity Curve:");
        velLbl->setBounds(12, y, 150, 24);
        page->addAndMakeVisible(velLbl);
        auto *velSlider = new MenuGuard<juce::Slider>(juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
        velSlider->setRange(-1.0, 1.0, 0.05);
        velSlider->setValue(settings_.rt.velocityCurve, juce::dontSendNotification);
        velSlider->setBounds(166, y, 180, 24);
        velSlider->onValueChange = [this, velSlider]() {
            settings_.rt.velocityCurve = static_cast<float>(velSlider->getValue());
            emitChange();
        };
        page->addAndMakeVisible(velSlider);
        y += 30;

        auto *susInv = new MenuGuard<juce::ToggleButton>("Invert Sustain Pedal Polarity (CC 64)");
        susInv->setToggleState(settings_.rt.sustainInverted, juce::dontSendNotification);
        susInv->setBounds(12, y, 300, 24);
        susInv->onClick = [this, susInv]() { settings_.rt.sustainInverted = susInv->getToggleState(); emitChange(); };
        page->addAndMakeVisible(susInv);
        y += 32;

        auto *rootLbl = new juce::Label({}, "Scale Lock Root:");
        rootLbl->setBounds(12, y, 150, 24);
        page->addAndMakeVisible(rootLbl);
        auto *rootBox = new juce::ComboBox();
        static constexpr const char *kNotes[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        for (int i = 0; i < 12; ++i)
            rootBox->addItem(kNotes[i], i + 1);
        rootBox->setSelectedId(settings_.rt.scaleLockRoot + 1, juce::dontSendNotification);
        rootBox->setBounds(166, y, 165, 24);
        rootBox->onChange = [this, rootBox]() { settings_.rt.scaleLockRoot = rootBox->getSelectedId() - 1; emitChange(); };
        page->addAndMakeVisible(rootBox);
        y += 30;

        auto *scaleLbl = new juce::Label({}, "Scale Lock Mode:");
        scaleLbl->setBounds(12, y, 150, 24);
        page->addAndMakeVisible(scaleLbl);
        auto *scaleBox = new juce::ComboBox();
        const juce::StringArray scales{"Off", "Major", "Minor", "Dorian", "Phrygian", "Lydian", "Mixolydian",
                                       "Pentatonic", "Minor Pent", "Harmonic Min", "Whole Tone", "Blues"};
        for (int i = 0; i < scales.size(); ++i)
            scaleBox->addItem(scales[i], i + 1);
        scaleBox->setSelectedId(settings_.rt.scaleLockType + 1, juce::dontSendNotification);
        scaleBox->setBounds(166, y, 165, 24);
        scaleBox->onChange = [this, scaleBox]() { settings_.rt.scaleLockType = scaleBox->getSelectedId() - 1; emitChange(); };
        page->addAndMakeVisible(scaleBox);

        const int rx = 380;
        auto *saveProf = new MenuGuard<juce::TextButton>("Save CC Profile");
        saveProf->setBounds(rx, 14, 130, 26);
        saveProf->onClick = [this]() {
            if (!cb_.onSaveCcProfile)
                return;
            fileChooser_ = std::make_unique<juce::FileChooser>("Save CC Controller Profile",
                juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.oamcc");
            juce::Component::SafePointer<ExtendedSettingsDialog> safe(this);
            fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [safe](const juce::FileChooser &fc) {
                    if (safe == nullptr)
                        return;
                    const auto f = fc.getResult();
                    if (f != juce::File() && safe->cb_.onSaveCcProfile)
                        safe->cb_.onSaveCcProfile(f);
                });
        };
        page->addAndMakeVisible(saveProf);

        auto *loadProf = new MenuGuard<juce::TextButton>("Load CC Profile");
        loadProf->setBounds(rx + 140, 14, 130, 26);
        loadProf->onClick = [this]() {
            if (!cb_.onLoadCcProfile)
                return;
            fileChooser_ = std::make_unique<juce::FileChooser>("Load CC Controller Profile",
                juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.oamcc");
            juce::Component::SafePointer<ExtendedSettingsDialog> safe(this);
            fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [safe](const juce::FileChooser &fc) {
                    if (safe == nullptr)
                        return;
                    const auto f = fc.getResult();
                    if (f.existsAsFile() && safe->cb_.onLoadCcProfile)
                        safe->cb_.onLoadCcProfile(f);
                });
        };
        page->addAndMakeVisible(loadProf);

        if (midiCc_ != nullptr) {
            const auto maps = midiCc_->allMappings(true);
            juce::String summary = "Active CC Mappings (" + juce::String(static_cast<int>(maps.size())) + "):\n";
            for (size_t i = 0; i < std::min<size_t>(maps.size(), 10); ++i)
                summary += maps[i].paramName + " -> CC " + juce::String(maps[i].cc) + "\n";
            auto *ccLbl = new juce::Label({}, summary);
            ccLbl->setJustificationType(juce::Justification::topLeft);
            ccLbl->setBounds(rx, 50, 320, 220);
            page->addAndMakeVisible(ccLbl);
        }
        return page;
    }

    juce::Component *buildInterfaceTab()
    {
        auto *page = new juce::Component();
        int y = 12;

        auto addToggle = [&](const juce::String &txt, bool val, std::function<void(bool)> fn) {
            auto *tb = new MenuGuard<juce::ToggleButton>(txt);
            tb->setToggleState(val, juce::dontSendNotification);
            tb->setBounds(12, y, 330, 24);
            tb->onClick = [tb, cbFn = std::move(fn)]() { cbFn(tb->getToggleState()); };
            page->addAndMakeVisible(tb);
            y += 28;
        };

        addToggle("Capture QWERTY Computer Keyboard (off by default in DAW)", settings_.qwertyCaptureEnabled,
                  [this](bool v) { settings_.qwertyCaptureEnabled = v; emitChange(); });
        addToggle("Enable Mouse Scroll-Wheel on Controls", settings_.scrollWheelEnabled,
                  [this](bool v) { settings_.scrollWheelEnabled = v; emitChange(); });
        addToggle("Show Tooltips", settings_.tooltipsEnabled,
                  [this](bool v) { settings_.tooltipsEnabled = v; emitChange(); });
        y += 8;

        auto *saveDefBtn = new MenuGuard<juce::TextButton>("Save as Default Preferences");
        saveDefBtn->setBounds(12, y, 220, 26);
        saveDefBtn->onClick = [this]() { if (cb_.onSaveDefaults) cb_.onSaveDefaults(); };
        page->addAndMakeVisible(saveDefBtn);

        if (hwInfo_.isHardwareEmulator) {
            const int rx = 360;
            auto *romHdr = new juce::Label({}, "Hardware ROM / Firmware / NVRAM Manager");
            romHdr->setBounds(rx, 10, 340, 22);
            page->addAndMakeVisible(romHdr);

            const juce::String details =
                "Expected: " + hwInfo_.expectedFiles + "\n"
                "Loaded: " + (hwInfo_.loadedPath.isEmpty() ? juce::String("(None - Standalone FM active)") : hwInfo_.loadedPath) + "\n"
                "Status: " + hwInfo_.firmwareRevision + "\n"
                "CRC32: " + hwInfo_.crc32Hex + "\n"
                "SHA-256: " + hwInfo_.sha256 + "\n"
                "Telemetry: " + hwInfo_.dspTelemetry;
            auto *romLbl = new juce::Label({}, details);
            romLbl->setFont(juce::FontOptions(12.0f));
            romLbl->setJustificationType(juce::Justification::topLeft);
            romLbl->setBounds(rx, 34, 340, 164);
            page->addAndMakeVisible(romLbl);

            auto *brBtn = new MenuGuard<juce::TextButton>("Load ROM...");
            brBtn->setBounds(rx, 204, 105, 24);
            brBtn->onClick = [this]() { if (hwInfo_.onBrowseRom) hwInfo_.onBrowseRom(); };
            page->addAndMakeVisible(brBtn);

            auto *bkBtn = new MenuGuard<juce::TextButton>("Backup NVRAM");
            bkBtn->setBounds(rx + 112, 204, 112, 24);
            bkBtn->onClick = [this]() { if (hwInfo_.onBackupNvram) hwInfo_.onBackupNvram(); };
            page->addAndMakeVisible(bkBtn);

            auto *rsBtn = new MenuGuard<juce::TextButton>("Restore NVRAM");
            rsBtn->setBounds(rx + 230, 204, 112, 24);
            rsBtn->onClick = [this]() { if (hwInfo_.onRestoreNvram) hwInfo_.onRestoreNvram(); };
            page->addAndMakeVisible(rsBtn);
        }
        return page;
    }

    juce::Component *buildGuideTab()
    {
        struct GuidePage final : public juce::Component
        {
            juce::TextEditor editor;
            GuidePage()
            {
                editor.setMultiLine(true);
                editor.setReadOnly(true);
                editor.setText(
                    "OPENAM-PSS680 QUICK-START GUIDE\n\n"
                    "- Standalone FM Mode runs all 259 pre-bundled open-web PSS-680 voices on cold boot via real YM3420BF silicon + Stereo Chorus with zero ROMs required.\n"
                    "- Supply your own XE416D00 + XE405B00 ROMs via LOAD ROM or drag-and-drop for full 65C02 firmware, 100 Rhythm Styles, and YM3419B 32-wave PCM percussion.\n"
                    "- Click EDITOR in the top utility bar to expand or collapse the full 33-byte YM3420 FM Parameter Editor Deck.\n"
                    "- Right-click or Alt-click any parameter control for Lock Param, CC Assignment (with Wiggle MIDI Learn), and Value selection.\n"
                    "- Hold Shift while dragging wheels or controls for fine adjustment; double-click to reset.\n"
                    "- Cmd/Ctrl+Z and Cmd/Ctrl+Shift+Z: Undo / Redo edits. Esc or PANIC silences all active notes.\n"
                    "- Drag & Drop .syx, .mid, .pss680patch, .zip, or ROM files directly onto the plugin window.\n",
                    false);
                addAndMakeVisible(editor);
            }
            void resized() override { editor.setBounds(getLocalBounds().reduced(10)); }
        };
        return new GuidePage();
    }

    class GuardedTabs final : public juce::TabbedComponent
    {
    public:
        using juce::TabbedComponent::TabbedComponent;
        juce::TabBarButton *createTabButton(const juce::String &tabName, int) override
        {
            return new MenuGuard<juce::TabBarButton>(tabName, getTabbedButtonBar());
        }
    };

    ExtendedSettings settings_;
    MidiCcMapping *midiCc_ = nullptr;
    const MtsEspClient *mts_ = nullptr;
    HardwareRomInfo hwInfo_;
    Callbacks cb_;
    juce::String pluginName_;
    ToolbarTheme theme_;

    MenuGuard<juce::TextButton> closeBtn_;
    GuardedTabs tabs_{juce::TabbedButtonBar::TabsAtTop};
    std::unique_ptr<juce::FileChooser> fileChooser_;
};

} // namespace suite
