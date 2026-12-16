#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

template <size_t N>
void copyCString(char (&dst)[N], const char* src) noexcept {
    if (!src) { dst[0] = '\0'; return; }
    const size_t n = std::min(std::strlen(src), N - 1);
    std::memcpy(dst, src, n);
    dst[n] = '\0';
}

void setParamSynced(juce::AudioProcessorValueTreeState& apvts, const juce::String& id, float plainVal) {
    if (auto* p = apvts.getParameter(id))
        p->setValueNotifyingHost(p->convertTo0to1(plainVal));
}

} // namespace

OpenAmPss680Processor::OpenAmPss680Processor()
    : AudioProcessor(BusesProperties()
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)
                         .withOutput("FM Synth Out", juce::AudioChannelSet::stereo(), false)
                         .withOutput("RYP7 Drums Out", juce::AudioChannelSet::stereo(), false)),
      apvts_(*this, nullptr, "PSS680_STATE", createParameterLayout()) {
    (void)suite::StandaloneAudioBridge::instance();
    copyCString(statusTextBuf_, "Searching for Yamaha PSS-680 ROMs...");

    apvts_.addParameterListener("master_volume", this);
    apvts_.addParameterListener("voice", this);
    apvts_.addParameterListener("style", this);
    apvts_.addParameterListener("pitch_bend", this);
    apvts_.addParameterListener("drum_set", this);

    userBanksRoot_ = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                         .getChildFile("Alan Marcero")
                         .getChildFile("OpenAM-PSS680")
                         .getChildFile("UserBanks");
    if (wrapperType != wrapperType_Undefined) {
        extSettings_.loadDefaults("OpenAM-PSS680");
        patchManager_.loadDatabase();
    }
    rtSettings_.publish(extSettings_.rt);

    autoDiscoverRoms();
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        publishSnapshotLocked();
    }

    lastSavedBlock_ = capturePatchStateBlock();
    abSlots_.captureCurrentIntoActive(lastSavedBlock_);
    undo_.reset(lastSavedBlock_);
    rebuildPatchManagerBanks();
    lastSession_.initialize();
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        startTimerHz(5);
}

OpenAmPss680Processor::~OpenAmPss680Processor() {
    stopTimer();
    lastSession_.shutdown();
    apvts_.removeParameterListener("master_volume", this);
    apvts_.removeParameterListener("voice", this);
    apvts_.removeParameterListener("style", this);
    apvts_.removeParameterListener("pitch_bend", this);
    apvts_.removeParameterListener("drum_set", this);
}

void OpenAmPss680Processor::timerCallback() {
    undo_.pushSnapshot(capturePatchStateBlock(), "panel");
}

juce::AudioProcessorValueTreeState::ParameterLayout OpenAmPss680Processor::createParameterLayout() {
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    auto pctFmt = [](float v, int) { return juce::String(juce::roundToInt(v * 100.0f)) + "%"; };

    auto outGrp = std::make_unique<juce::AudioProcessorParameterGroup>("output", "Master & Performance", "|");
    outGrp->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "master_volume", 1 }, "Master Volume",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.01f), 0.90f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt)));
    outGrp->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "pitch_bend", 1 }, "Pitch Bend",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) {
            return juce::String::formatted("%+.0f%%", v * 100.0f);
        })));
    layout.add(std::move(outGrp));

    auto selGrp = std::make_unique<juce::AudioProcessorParameterGroup>("select", "Voice, Style & Drum Set", "|");
    selGrp->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "voice", 1 }, "Voice", 0, 99, 0));
    selGrp->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "style", 1 }, "Style", 0, 99, 0));
    selGrp->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "drum_set", 1 }, "Drum Pad Set", 0, 3, 0));
    layout.add(std::move(selGrp));

    return layout;
}

void OpenAmPss680Processor::parameterChanged(const juce::String& parameterID, float newValue) {
    if (parameterID == "master_volume") {
        masterVolume_.store(std::clamp(newValue, 0.0f, 1.5f), std::memory_order_relaxed);
    } else if (parameterID == "voice") {
        uiSelectVoice(int(std::lround(newValue)));
    } else if (parameterID == "style") {
        uiSelectStyle(int(std::lround(newValue)));
    } else if (parameterID == "pitch_bend") {
        uiSetPitchBend(newValue);
    } else if (parameterID == "drum_set") {
        uiSelectDrumSet(int(std::lround(newValue)));
    }
}

void OpenAmPss680Processor::setStatusTextLocked(const char* text) noexcept {
    copyCString(statusTextBuf_, text);
}

void OpenAmPss680Processor::publishSnapshotLocked() {
    UiSnapshotPod pod;
    pod.romsLoaded = board_.isLoaded();
    pod.pitchBend = pitchBendUi_;
    pod.masterVolume = masterVolume_.load(std::memory_order_relaxed);
    pod.limiterGrDb = safetyLimiter_.gainReductionDb();
    pod.clipped = safetyLimiter_.clipped();
    pod.cpuLoadPct = lastCpuPct_;
    pod.activeEditBank = activeEditBank_;
    copyCString(pod.statusText, statusTextBuf_);
    pod.padGlow = padGlow_;

    if (pod.romsLoaded) {
        const auto st = board_.getPanelState();
        pod.dispRegs = st.dispRegs;
        copyCString(pod.leftDisplay, st.leftDisplay.c_str());
        copyCString(pod.rightDisplay, st.rightDisplay.c_str());
        pod.voiceModeLed = st.voiceModeLed;
        pod.styleModeLed = st.styleModeLed;
        pod.beatRedLed = st.beatRedLed;
        pod.beatGreenLed = st.beatGreenLed;
        pod.synthDotLed = st.synthDotLed;
        pod.synchroLed = st.synchroLed;
        pod.effectLeds = st.effectLeds;
        pod.bankLeds = st.bankLeds;
        pod.seqLeds = st.seqLeds;
        pod.stereoChorusHw = st.stereoChorusHw;
        pod.currentVoice = st.currentVoice;
        pod.currentStyle = st.currentStyle;
        pod.currentTempo = st.currentTempo;
        pod.currentSynthParam = st.currentSynthParam;
        pod.drumPadSet = st.drumPadSet;
        pod.rhythmPlaying = st.rhythmPlaying;
        pod.demoPlaying = st.demoPlaying;
        pod.voiceSelectMode = st.voiceSelectMode;
        pod.pitchBendAdc = st.pitchBendAdc;
        pod.activeFmVoices = st.activeFmVoices;
        pod.fmVoiceLevels = st.fmVoiceLevels;
        pod.activeDrumChans = st.activeDrumChans;
        pod.recentDrumWaves = st.recentDrumWaves;
        pod.peakL = st.peakL;
        pod.peakR = st.peakR;
        pod.activeVoiceBytes = st.activeVoiceBytes;
    } else {
        copyCString(pod.leftDisplay, "--");
        copyCString(pod.rightDisplay, "ROM");
    }

    for (size_t i = 0; i < 61; ++i) pod.keysDown[i] = uiKeysDown_[i] || midiKeysDown_[i];
    for (int i = 0; i < 128; ++i) {
        const int idx = (scopeWriteIdx_ + i) & 127;
        pod.scopeL[size_t(i)] = scopeL_[size_t(idx)];
        pod.scopeR[size_t(i)] = scopeR_[size_t(idx)];
    }
    snapPodBuf_.publish(pod);
}

bool OpenAmPss680Processor::tryLoadRomsFromZip(const juce::File& zipFile) {
    if (!zipFile.existsAsFile()) return false;
    juce::ZipFile zip(zipFile);
    if (zip.getNumEntries() == 0) return false;

    std::vector<uint8_t> prog, wave;
    for (int i = 0; i < zip.getNumEntries(); ++i) {
        const auto* entry = zip.getEntry(i);
        if (!entry) continue;
        juce::String name = entry->filename.toLowerCase();
        bool isProg = name.contains("xe416d00") || name.contains("prog.bin");
        bool isWave = name.contains("xe405b00") || name.contains("wave.bin");
        if (!isProg && !isWave) continue;

        std::unique_ptr<juce::InputStream> stream(zip.createStreamForEntry(i));
        if (!stream) continue;
        juce::MemoryBlock mb;
        stream->readIntoMemoryBlock(mb);
        if (isProg && mb.getSize() >= 0x10000) {
            prog.resize(mb.getSize());
            std::memcpy(prog.data(), mb.getData(), mb.getSize());
        } else if (isWave && mb.getSize() >= 0x1000) {
            wave.resize(mb.getSize());
            std::memcpy(wave.data(), mb.getData(), mb.getSize());
        }
    }
    if (prog.empty() || wave.empty()) return false;

    const std::string sha = suite::sha256Hex(prog.data(), prog.size());
    const uint32_t crc = suite::crc32(prog.data(), prog.size());

    std::lock_guard<std::mutex> lock(boardMutex_);
    if (board_.loadRoms(prog, wave)) {
        board_.prepare(sampleRate_);
        board_.bootUntilReady();
        loadedRomPath_ = zipFile.getFullPathName();
        loadedRomSha256_ = sha;
        loadedRomCrc32_ = crc;
        const auto msg = "ROMs loaded from " + zipFile.getFileName().toStdString() + " (XE416D00 + XE405B00)";
        setStatusTextLocked(msg.c_str());
        publishSnapshotLocked();
        lastSession_.markDirty();
        return true;
    }
    return false;
}

bool OpenAmPss680Processor::loadRomsFromFolderOrZip(const juce::File& fileOrDir) {
    if (!fileOrDir.exists()) return false;
    if (fileOrDir.isDirectory()) {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (board_.loadRomsFromDir(fileOrDir.getFullPathName().toStdString())) {
            board_.prepare(sampleRate_);
            board_.bootUntilReady();
            loadedRomPath_ = fileOrDir.getFullPathName();
            std::vector<uint8_t> hdr(pss680::Pss680Board::kProgRomSize);
            for (size_t i = 0; i < hdr.size(); ++i) hdr[i] = board_.readProgRom(i);
            loadedRomSha256_ = suite::sha256Hex(hdr.data(), hdr.size());
            loadedRomCrc32_ = suite::crc32(hdr.data(), hdr.size());
            const auto msg = "ROMs loaded from " + fileOrDir.getFileName().toStdString() + " (XE416D00 + XE405B00)";
            setStatusTextLocked(msg.c_str());
            publishSnapshotLocked();
            lastSession_.markDirty();
            return true;
        }
        return false;
    }
    if (fileOrDir.hasFileExtension(".zip")) return tryLoadRomsFromZip(fileOrDir);
    if (fileOrDir.hasFileExtension(".bin;.rom")) return loadRomsFromFolderOrZip(fileOrDir.getParentDirectory());
    return false;
}

void OpenAmPss680Processor::autoDiscoverRoms() {
    auto cwd = juce::File::getCurrentWorkingDirectory();
    auto exeDir = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
    auto docsDir = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    auto homeDir = juce::File::getSpecialLocation(juce::File::userHomeDirectory);

    std::vector<juce::File> searchDirs = {
        cwd.getChildFile("roms"),
        cwd,
        exeDir.getChildFile("roms"),
        exeDir.getParentDirectory().getChildFile("roms"),
        exeDir.getParentDirectory().getParentDirectory().getChildFile("roms"),
        exeDir.getParentDirectory().getParentDirectory().getParentDirectory().getChildFile("roms"),
        exeDir.getParentDirectory().getParentDirectory().getParentDirectory().getParentDirectory().getChildFile("roms"),
        docsDir.getChildFile("OpenAM-PSS680").getChildFile("roms"),
        homeDir.getChildFile("Development").getChildFile("OpenAM-PSS680").getChildFile("roms"),
    };

    for (const auto& dir : searchDirs) {
        if (dir.isDirectory() && loadRomsFromFolderOrZip(dir)) return;
    }

    auto dlZip = homeDir.getChildFile("Downloads").getChildFile("yamaha_pss680.zip");
    if (dlZip.existsAsFile() && tryLoadRomsFromZip(dlZip)) return;

    std::lock_guard<std::mutex> lock(boardMutex_);
    setStatusTextLocked("ROMs not found - click LOAD ROMS (select roms/ folder or yamaha_pss680.zip)");
    publishSnapshotLocked();
}

void OpenAmPss680Processor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    sampleRate_ = (sampleRate > 8000.0) ? sampleRate : 48000.0;
    board_.prepare(sampleRate_);
    safetyLimiter_.prepare(sampleRate_);
    midiOutFramer_.reset();
    midiClockPhase_ = 0.0;
    hostWasPlaying_ = false;
    setLatencySamples(safetyLimiter_.latencySamples());
}

void OpenAmPss680Processor::releaseResources() {}

bool OpenAmPss680Processor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::stereo() && mainOut != juce::AudioChannelSet::mono())
        return false;
    for (int bus = 1; bus < layouts.outputBuses.size(); ++bus) {
        const auto ch = layouts.outputBuses[bus];
        if (!ch.isDisabled() && ch != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

void OpenAmPss680Processor::enqueueCmd(const UiCmd& cmd) noexcept {
    (void)uiCmdFifo_.push(cmd);
}

void OpenAmPss680Processor::drainUiCommandsLocked() {
    uint8_t sxByte = 0;
    while (sysexTxFifo_.pop(sxByte))
        board_.sendMidiByte(sxByte);

    UiCmd c;
    while (uiCmdFifo_.pop(c)) {
        switch (c.type) {
            case UiCmd::Type::SelectVoice:
                board_.selectVoiceNumber(c.i1);
                break;
            case UiCmd::Type::SelectStyle:
                board_.selectStyleNumber(c.i1);
                break;
            case UiCmd::Type::SelectCustomBank:
                activeEditBank_ = std::clamp(c.i1 - 1, 0, 4);
                board_.selectCustomVoiceBank(c.i1);
                break;
            case UiCmd::Type::StoreToBank:
                activeEditBank_ = std::clamp(c.i1 - 1, 0, 4);
                board_.pressStoreToBank(c.i1);
                setStatusTextLocked("Stored custom voice to Bank");
                break;
            case UiCmd::Type::VoiceMode: board_.pressVoiceMode(); break;
            case UiCmd::Type::StyleMode: board_.pressStyleMode(); break;
            case UiCmd::Type::KeypadDigit: board_.pressKeypadDigit(c.i1); break;
            case UiCmd::Type::Effect: board_.pressEffectButton(c.i1); break;
            case UiCmd::Type::DrumPad:
                if (c.i1 >= 0 && c.i1 < 8) {
                    padGlow_[size_t(c.i1)] = 1.0f;
                    board_.pressDrumPad(c.i1);
                }
                break;
            case UiCmd::Type::DrumSet: board_.selectDrumSet(c.i1); break;
            case UiCmd::Type::StartStop: board_.pressStartStop(); break;
            case UiCmd::Type::SynchroStart: board_.pressSynchroStart(); break;
            case UiCmd::Type::IntroFill: board_.pressIntroFill(); break;
            case UiCmd::Type::FillIn: board_.pressFillIn(c.i1); break;
            case UiCmd::Type::Demo: board_.pressDemoButton(); break;
            case UiCmd::Type::AccompMode: board_.pressAccompMode(c.i1); break;
            case UiCmd::Type::OrchMute: board_.pressOrchMute(c.i1); break;
            case UiCmd::Type::SynthBtn: board_.pressSynthButton(c.i1); break;
            case UiCmd::Type::FuncBtn: board_.pressFuncButton(c.i1); break;
            case UiCmd::Type::ValueStep: board_.pressValueStep(c.i1); break;
            case UiCmd::Type::PitchBend:
                pitchBendUi_ = std::clamp(c.f1, -1.0f, 1.0f);
                board_.setPitchBendNormalized(pitchBendUi_);
                break;
            case UiCmd::Type::KeyState:
                if (c.i1 >= 0 && c.i1 <= 60) {
                    uiKeysDown_[size_t(c.i1)] = (c.i2 != 0);
                    board_.setKeyboardKey(c.i1, c.i2 != 0);
                }
                break;
            case UiCmd::Type::ClearAllKeys: {
                uiKeysDown_.fill(false);
                midiKeysDown_.fill(false);
                board_.clearKeyboardMatrix();
                uint8_t allOff[3] = { 0xB0, 123, 0 };
                uint8_t allSnd[3] = { 0xB0, 120, 0 };
                board_.sendMidiMessage(allOff, 3);
                board_.sendMidiMessage(allSnd, 3);
                safetyLimiter_.reset();
                break;
            }
            case UiCmd::Type::Reboot:
                if (board_.isLoaded()) {
                    uiKeysDown_.fill(false);
                    midiKeysDown_.fill(false);
                    padGlow_.fill(0.0f);
                    board_.reset(c.i1 != 0);
                    board_.bootUntilReady();
                    setStatusTextLocked(c.i1 != 0 ? "Cold hardware reset (TC5565 SRAM cleared)"
                                                  : "Hardware warm reset complete");
                }
                break;
            case UiCmd::Type::BulkDump:
                board_.triggerBulkDump();
                setStatusTextLocked("Triggered MIDI SysEx Bulk Dump -> MIDI OUT");
                break;
        }
    }
}

void OpenAmPss680Processor::emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing) {
    if (playing && !hostWasPlaying_) {
        board_.sendMidiByte(0xFA);
        midiClockPhase_ = 0.0;
    } else if (!playing && hostWasPlaying_) {
        board_.sendMidiByte(0xFC);
    }
    hostWasPlaying_ = playing;
    if (!playing) return;

    const double safeBpm = std::clamp(std::isfinite(bpm) ? bpm : 120.0, 20.0, 300.0);
    const double clocksPerSample = (safeBpm * 24.0) / (60.0 * sampleRate_);
    midiClockPhase_ += clocksPerSample * static_cast<double>(numSamples);
    while (midiClockPhase_ >= 1.0) {
        board_.sendMidiByte(0xF8);
        midiClockPhase_ -= 1.0;
    }
}

void OpenAmPss680Processor::flushMidiOutLocked(juce::MidiBuffer& outMidi) {
    uint8_t b = 0;
    while (board_.popMidiOutByte(b)) {
        if (b == 0xFE) continue; // skip Active Sensing spam
        midiOutFramer_.pushByteToMidiBuffer(b, 0, outMidi);
    }
}

void OpenAmPss680Processor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    const auto t0 = std::chrono::steady_clock::now();

    const int numSamples = buffer.getNumSamples();
    buffer.clear();
    if (numSamples <= 0 || buffer.getNumChannels() <= 0) return;

    std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock);
    if (!lock.owns_lock()) return;

    const auto rt = rtSettings_.read();
    board_.setTurboMidi(rt.turboMidi);
    drainUiCommandsLocked();

    if (!board_.isLoaded()) {
        midiMessages.clear();
        publishSnapshotLocked();
        return;
    }

    double hostBpm = 120.0;
    bool hostPlaying = false;
    if (auto* ph = getPlayHead()) {
        if (const auto pos = ph->getPosition()) {
            if (const auto bpm = pos->getBpm()) hostBpm = *bpm;
            hostPlaying = pos->getIsPlaying();
        }
    }
    emitMidiClockIfNeededLocked(numSamples, hostBpm, hostPlaying);

    auto mainBuf = getBusBuffer(buffer, false, 0);
    float* outL = mainBuf.getWritePointer(0);
    float* outR = mainBuf.getNumChannels() > 1 ? mainBuf.getWritePointer(1) : nullptr;

    float* fmL = nullptr;
    float* fmR = nullptr;
    if (getBusCount(false) > 1 && getBus(false, 1)->isEnabled()) {
        auto fmBus = getBusBuffer(buffer, false, 1);
        if (fmBus.getNumChannels() >= 2) {
            fmL = fmBus.getWritePointer(0);
            fmR = fmBus.getWritePointer(1);
        }
    }
    float* drL = nullptr;
    float* drR = nullptr;
    if (getBusCount(false) > 2 && getBus(false, 2)->isEnabled()) {
        auto drBus = getBusBuffer(buffer, false, 2);
        if (drBus.getNumChannels() >= 2) {
            drL = drBus.getWritePointer(0);
            drR = drBus.getWritePointer(1);
        }
    }

    auto handleMidi = [&](const juce::MidiMessage& msg) {
        const uint8_t* raw = msg.getRawData();
        const int rawSize = msg.getRawDataSize();
        if (!raw || rawSize <= 0) return;
        if (msg.isSysEx()) {
            board_.sendMidiMessage(raw, size_t(rawSize));
            return;
        }
        if (rt.midiChannelFilter > 0 && msg.getChannel() != rt.midiChannelFilter) return;

        if (msg.isController()) {
            const int cc = msg.getControllerNumber();
            const int val = msg.getControllerValue();
            if (cc == 120 || cc == 123) {
                midiKeysDown_.fill(false);
                board_.sendMidiMessage(raw, size_t(rawSize));
                if (cc == 120) safetyLimiter_.reset();
                return;
            }
            if (cc == 121) {
                pitchBendUi_ = 0.0f;
                board_.setPitchBendNormalized(0.0f);
                midiCc_.clearPerformance();
                board_.sendMidiMessage(raw, size_t(rawSize));
                return;
            }
            if (cc == 64 && rt.sustainInverted) {
                uint8_t inv[3] = { raw[0], 64u, uint8_t(127 - val) };
                board_.sendMidiMessage(inv, 3);
                return;
            }
            if (midiCc_.applyCc(cc, val)) return;
            board_.sendMidiMessage(raw, size_t(rawSize));
            return;
        }
        if (msg.isProgramChange()) {
            if (rt.ignoreProgramChange) return;
            midiCc_.clearPerformance();
            currentProgram_.store(std::clamp(msg.getProgramChangeNumber(), 0, 99), std::memory_order_relaxed);
            board_.sendMidiMessage(raw, size_t(rawSize));
            return;
        }
        if (msg.isNoteOn()) {
            const int note = suite::applyScaleLock(msg.getNoteNumber(), rt.scaleLockRoot,
                                                   static_cast<suite::ScaleLockType>(rt.scaleLockType));
            const uint8_t vel = static_cast<uint8_t>(suite::shapeVelocity127(msg.getVelocity(), rt.velocityCurve));
            uint8_t shaped[3] = { raw[0], uint8_t(note & 0x7F), vel };
            board_.sendMidiMessage(shaped, 3);
            const int k = note - 36;
            if (k >= 0 && k < 61) midiKeysDown_[size_t(k)] = (vel > 0);
            return;
        }
        if (msg.isNoteOff(true)) {
            const int note = suite::applyScaleLock(msg.getNoteNumber(), rt.scaleLockRoot,
                                                   static_cast<suite::ScaleLockType>(rt.scaleLockType));
            uint8_t shaped[3] = { raw[0], uint8_t(note & 0x7F), raw[2] };
            board_.sendMidiMessage(shaped, 3);
            const int k = note - 36;
            if (k >= 0 && k < 61) midiKeysDown_[size_t(k)] = false;
            return;
        }
        board_.sendMidiMessage(raw, size_t(rawSize));
    };

    int pos = 0;
    for (const auto metadata : midiMessages) {
        const int eventSample = std::clamp(metadata.samplePosition, pos, numSamples);
        if (eventSample > pos) {
            const int len = eventSample - pos;
            board_.renderAudioMulti(outL + pos, outR ? outR + pos : nullptr,
                                    fmL ? fmL + pos : nullptr, fmR ? fmR + pos : nullptr,
                                    drL ? drL + pos : nullptr, drR ? drR + pos : nullptr, len);
            pos = eventSample;
        }
        handleMidi(metadata.getMessage());
    }
    if (pos < numSamples) {
        const int len = numSamples - pos;
        board_.renderAudioMulti(outL + pos, outR ? outR + pos : nullptr,
                                fmL ? fmL + pos : nullptr, fmR ? fmR + pos : nullptr,
                                drL ? drL + pos : nullptr, drR ? drR + pos : nullptr, len);
    }

    const float gain = midiCc_.valueFor("master_volume");
    const int stride = std::max(1, numSamples / 32);
    for (int i = 0; i < numSamples; ++i) {
        outL[i] *= gain;
        if (outR) outR[i] *= gain;
        if ((i % stride) == 0) {
            scopeL_[size_t(scopeWriteIdx_)] = outL[i];
            scopeR_[size_t(scopeWriteIdx_)] = outR ? outR[i] : outL[i];
            scopeWriteIdx_ = (scopeWriteIdx_ + 1) & 127;
        }
    }

    safetyLimiter_.setMasterVolumeDb(rt.masterVolumeDb);
    safetyLimiter_.setMode(static_cast<suite::SafetyLimiter::Mode>(rt.limiterMode));
    safetyLimiter_.setCeilingDb(rt.limiterCeilingDb);
    safetyLimiter_.process(outL, outR ? outR : outL, numSamples);

    auto& bridge = suite::StandaloneAudioBridge::instance();
    bridge.mixMetronomeIfEnabled(outL, outR ? outR : outL, numSamples, sampleRate_);
    const float* tapPtrs[2] = { outL, outR ? outR : outL };
    bridge.tapAudioBlock(tapPtrs, 2, numSamples);

    const float decay = std::exp(-float(numSamples) / float(sampleRate_ * 0.14));
    for (float& g : padGlow_) {
        g *= decay;
        if (g < 0.01f) g = 0.0f;
    }

    midiMessages.clear();
    flushMidiOutLocked(midiMessages);

    const auto t1 = std::chrono::steady_clock::now();
    const double blockUs = (static_cast<double>(numSamples) / sampleRate_) * 1e6;
    const double spentUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
    const float instantPct = (blockUs > 1.0) ? static_cast<float>(std::clamp(spentUs / blockUs * 100.0, 0.0, 100.0)) : 0.0f;
    lastCpuPct_ = 0.85f * lastCpuPct_ + 0.15f * instantPct;

    publishSnapshotLocked();
}

juce::AudioProcessorEditor* OpenAmPss680Processor::createEditor() {
    return new OpenAmPss680Editor(*this);
}

void OpenAmPss680Processor::setCurrentProgram(int index) {
    const int v = std::clamp(index, 0, 99);
    currentProgram_.store(v, std::memory_order_relaxed);
    uiSelectVoice(v);
}

const juce::String OpenAmPss680Processor::getProgramName(int index) {
    const int v = std::clamp(index, 0, 99);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%02d %s", v, pss680::voiceName(v));
    return buf;
}

void OpenAmPss680Processor::getStateInformation(juce::MemoryBlock& destData) {
    // Clean v2 wrapper <OpenPSS680State> separating tc5565_nvram_b64 / liveEditB64 / romPath / program from APVTS XML!
    juce::ValueTree root("OpenPSS680State");
    root.setProperty("version", 2, nullptr);
    root.addChild(apvts_.copyState(), -1, nullptr);

    std::vector<uint8_t> liveEdit;
    std::array<uint8_t, pss680::Pss680Board::kSramSize> sram{};
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        sram = board_.sram();
        liveEdit = board_.saveLiveEditState();
        root.setProperty("romPath", loadedRomPath_, nullptr);
        root.setProperty("program", currentProgram_.load(std::memory_order_relaxed), nullptr);
        root.setProperty("editorWidth", savedEditorW_.load(std::memory_order_relaxed), nullptr);
        root.setProperty("editorHeight", savedEditorH_.load(std::memory_order_relaxed), nullptr);
    }
    root.setProperty("tc5565_nvram_b64", juce::Base64::toBase64(sram.data(), sram.size()), nullptr);
    root.setProperty("liveEditB64", juce::Base64::toBase64(liveEdit.data(), liveEdit.size()), nullptr);

    midiCc_.writeState(root);
    if (auto abXml = abSlots_.toXml()) root.addChild(juce::ValueTree::fromXml(*abXml), -1, nullptr);
    if (auto extXml = extSettings_.toXml()) root.addChild(juce::ValueTree::fromXml(*extXml), -1, nullptr);

    if (auto xml = root.createXml())
        copyXmlToBinary(*xml, destData);
}

void OpenAmPss680Processor::setStateInformation(const void* data, int sizeInBytes) {
    if (lastSession_.shouldIgnoreIncomingState()) return;
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (!xml) return;

    {
        auto suppress = lastSession_.suppressMarkingDirty();
        const bool isLegacyV1 = xml->hasTagName(apvts_.state.getType());
        juce::ValueTree root = juce::ValueTree::fromXml(*xml);
        if (!root.isValid()) return;

        if (isLegacyV1) {
            juce::ValueTree cleanParams = root.createCopy();
            cleanParams.removeProperty("tc5565_nvram_b64", nullptr);
            apvts_.replaceState(cleanParams);
        } else {
            if (auto paramsTree = root.getChildWithName(apvts_.state.getType()); paramsTree.isValid())
                apvts_.replaceState(paramsTree.createCopy());
        }

        const juce::String savedRom = root.getProperty("romPath").toString();
        if (savedRom.isNotEmpty() && savedRom != loadedRomPath_) {
            const juce::File rf(savedRom);
            if (rf.exists()) loadRomsFromFolderOrZip(rf);
        }

        const int savedProg = root.hasProperty("program")
            ? std::clamp(int(root.getProperty("program")), 0, 99)
            : std::clamp(int(std::lround(apvts_.getRawParameterValue("voice")->load())), 0, 99);
        const juce::String nvramB64 = isLegacyV1 ? xml->getStringAttribute("tc5565_nvram_b64")
                                                 : root.getProperty("tc5565_nvram_b64").toString();
        const juce::String liveB64 = root.getProperty("liveEditB64").toString();

        {
            std::lock_guard<std::mutex> lock(boardMutex_);
            if (nvramB64.isNotEmpty()) {
                juce::MemoryBlock mb;
                if (mb.fromBase64Encoding(nvramB64) && mb.getSize() == pss680::Pss680Board::kSramSize) {
                    board_.loadSram(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
                    if (board_.isLoaded()) {
                        board_.reset(false);
                        board_.bootUntilReady();
                    }
                }
            }
            // Restore live unsaved edit buffer & currentProgram_ AFTER bootUntilReady()!
            if (liveB64.isNotEmpty()) {
                juce::MemoryBlock mb;
                if (mb.fromBase64Encoding(liveB64))
                    board_.loadLiveEditState(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
            }
            currentProgram_.store(savedProg, std::memory_order_relaxed);
            if (board_.isLoaded()) board_.selectVoiceNumber(savedProg);

            if (!isLegacyV1) {
                midiCc_.restoreState(root);
                if (auto abTree = root.getChildWithName("OpenAMAbCompare"); abTree.isValid()) {
                    if (auto abXml = abTree.createXml()) abSlots_.fromXml(abXml.get());
                }
                if (auto extTree = root.getChildWithName("OpenAMExtendedSettings"); extTree.isValid()) {
                    if (auto extXml = extTree.createXml()) {
                        suite::ExtendedSettings restored;
                        restored.fromXml(extXml.get());
                        extSettings_ = restored;
                        rtSettings_.publish(extSettings_.rt);
                    }
                }
                if (root.hasProperty("editorWidth"))
                    savedEditorW_.store(int(root.getProperty("editorWidth")), std::memory_order_relaxed);
                if (root.hasProperty("editorHeight"))
                    savedEditorH_.store(int(root.getProperty("editorHeight")), std::memory_order_relaxed);
            }
            publishSnapshotLocked();
        }
    }

    lastSavedBlock_ = capturePatchStateBlock();
    lastSession_.onExternalStateRestored();
}

// ---- Lock-free Hardware UI Actions ----
void OpenAmPss680Processor::uiSelectVoice(int voice0to99) {
    const int v = std::clamp(voice0to99, 0, 99);
    currentProgram_.store(v, std::memory_order_relaxed);
    UiCmd c; c.type = UiCmd::Type::SelectVoice; c.i1 = v; enqueueCmd(c);
    patchDirty_.store(false, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAmPss680Processor::uiSelectStyle(int style0to99) {
    UiCmd c; c.type = UiCmd::Type::SelectStyle; c.i1 = std::clamp(style0to99, 0, 99); enqueueCmd(c);
}

void OpenAmPss680Processor::uiSelectCustomBank(int bank1to5) {
    if (bank1to5 < 1 || bank1to5 > 5) return;
    UiCmd c; c.type = UiCmd::Type::SelectCustomBank; c.i1 = bank1to5; enqueueCmd(c);
}

void OpenAmPss680Processor::uiPressStoreToBank(int bank1to5) {
    if (bank1to5 < 1 || bank1to5 > 5) return;
    UiCmd c; c.type = UiCmd::Type::StoreToBank; c.i1 = bank1to5; enqueueCmd(c);
    patchDirty_.store(false, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAmPss680Processor::uiPressVoiceMode() { UiCmd c; c.type = UiCmd::Type::VoiceMode; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressStyleMode() { UiCmd c; c.type = UiCmd::Type::StyleMode; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressKeypadDigit(int digit0to9) { UiCmd c; c.type = UiCmd::Type::KeypadDigit; c.i1 = digit0to9; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressEffect(int effect0to5) { UiCmd c; c.type = UiCmd::Type::Effect; c.i1 = effect0to5; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressDrumPad(int pad0to7) { UiCmd c; c.type = UiCmd::Type::DrumPad; c.i1 = pad0to7; enqueueCmd(c); }
void OpenAmPss680Processor::uiSelectDrumSet(int set0to3) { UiCmd c; c.type = UiCmd::Type::DrumSet; c.i1 = set0to3; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressStartStop() { UiCmd c; c.type = UiCmd::Type::StartStop; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressSynchroStart() { UiCmd c; c.type = UiCmd::Type::SynchroStart; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressIntroFill() { UiCmd c; c.type = UiCmd::Type::IntroFill; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressFillIn(int fill1to3) { UiCmd c; c.type = UiCmd::Type::FillIn; c.i1 = fill1to3; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressDemo() { UiCmd c; c.type = UiCmd::Type::Demo; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressAccompMode(int mode0to2) { UiCmd c; c.type = UiCmd::Type::AccompMode; c.i1 = mode0to2; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressOrchMute(int orch0to3) { UiCmd c; c.type = UiCmd::Type::OrchMute; c.i1 = orch0to3; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressSynthButton(int btn0to5) { UiCmd c; c.type = UiCmd::Type::SynthBtn; c.i1 = btn0to5; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressFuncButton(int func0to6) { UiCmd c; c.type = UiCmd::Type::FuncBtn; c.i1 = func0to6; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressValueStep(int delta) { UiCmd c; c.type = UiCmd::Type::ValueStep; c.i1 = delta; enqueueCmd(c); patchDirty_.store(true, std::memory_order_relaxed); }

void OpenAmPss680Processor::uiSetPitchBend(float bipolarMinus1ToPlus1) {
    const float v = std::clamp(bipolarMinus1ToPlus1, -1.0f, 1.0f);
    UiCmd c; c.type = UiCmd::Type::PitchBend; c.f1 = v; enqueueCmd(c);
}

void OpenAmPss680Processor::uiSetMasterVolume(float vol) {
    const float v = std::clamp(vol, 0.0f, 1.5f);
    masterVolume_.store(v, std::memory_order_relaxed);
    setParamSynced(apvts_, "master_volume", v);
}

void OpenAmPss680Processor::uiSetKeyboardKey(int key0to60, bool down) {
    if (key0to60 < 0 || key0to60 > 60) return;
    UiCmd c; c.type = UiCmd::Type::KeyState; c.i1 = key0to60; c.i2 = down ? 1 : 0; enqueueCmd(c);
}

void OpenAmPss680Processor::uiClearAllKeys() {
    midiCc_.clearPerformance();
    UiCmd c; c.type = UiCmd::Type::ClearAllKeys; enqueueCmd(c);
}

void OpenAmPss680Processor::uiReboot(bool clearNvram) {
    UiCmd c; c.type = UiCmd::Type::Reboot; c.i1 = clearNvram ? 1 : 0; enqueueCmd(c);
}

void OpenAmPss680Processor::uiTriggerBulkDump() {
    UiCmd c; c.type = UiCmd::Type::BulkDump; enqueueCmd(c);
}

void OpenAmPss680Processor::uiBeginParamGesture(const juce::String& id) {
    if (auto* p = apvts_.getParameter(id)) p->beginChangeGesture();
}

void OpenAmPss680Processor::uiEndParamGesture(const juce::String& id) {
    if (auto* p = apvts_.getParameter(id)) p->endChangeGesture();
}

void OpenAmPss680Processor::uiUpdateDeepVoice(const std::array<uint8_t, 32>& voice32, int targetBank0to4) {
    int bank = (targetBank0to4 >= 0 && targetBank0to4 <= 4) ? targetBank0to4 : activeEditBank_;
    const auto syx = pss680::Pss680Board::buildVoiceSysEx(bank, voice32);
    for (uint8_t b : syx) (void)sysexTxFifo_.push(b);
    UiCmd sel; sel.type = UiCmd::Type::SelectCustomBank; sel.i1 = bank + 1; enqueueCmd(sel);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

std::array<uint8_t, 32> OpenAmPss680Processor::uiReadActiveVoiceBytes() const {
    return snapPodBuf_.read().activeVoiceBytes;
}

bool OpenAmPss680Processor::loadSysexFile(const juce::File& syxFile) {
    if (!syxFile.existsAsFile()) return false;
    juce::MemoryBlock mb;
    if (!syxFile.loadFileAsData(mb) || mb.getSize() < 8) return false;
    const auto* ptr = static_cast<const uint8_t*>(mb.getData());
    for (size_t i = 0; i < mb.getSize(); ++i) (void)sysexTxFifo_.push(ptr[i]);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
    return true;
}

bool OpenAmPss680Processor::saveCustomBankSysexFile(const juce::File& outFile, int bank0to4) {
    std::array<uint8_t, 32> voice{};
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        voice = board_.readCustomVoice(bank0to4);
    }
    const auto syx = pss680::Pss680Board::buildVoiceSysEx(bank0to4, voice);
    return outFile.replaceWithData(syx.data(), syx.size());
}

bool OpenAmPss680Processor::exportNvramBackup(const juce::File& file) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    const auto& sram = board_.sram();
    return file.replaceWithData(sram.data(), sram.size());
}

bool OpenAmPss680Processor::importNvramBackup(const juce::File& file) {
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() != pss680::Pss680Board::kSramSize) return false;
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.loadSram(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    if (board_.isLoaded()) {
        board_.reset(false);
        board_.bootUntilReady();
    }
    publishSnapshotLocked();
    lastSession_.markDirty();
    return true;
}

OpenAmPss680Processor::UiSnapshot OpenAmPss680Processor::getUiSnapshot() const {
    const auto pod = snapPodBuf_.read();
    UiSnapshot snap;
    snap.romsLoaded = pod.romsLoaded;
    snap.pitchBend = pod.pitchBend;
    snap.masterVolume = pod.masterVolume;
    snap.limiterGrDb = pod.limiterGrDb;
    snap.clipped = pod.clipped;
    snap.cpuLoadPct = pod.cpuLoadPct;
    snap.activeEditBank = pod.activeEditBank;
    snap.statusText = pod.statusText;
    snap.padGlow = pod.padGlow;
    snap.keysDown = pod.keysDown;
    snap.scopeL = pod.scopeL;
    snap.scopeR = pod.scopeR;

    snap.panel.dispRegs = pod.dispRegs;
    snap.panel.leftDisplay = pod.leftDisplay;
    snap.panel.rightDisplay = pod.rightDisplay;
    snap.panel.voiceModeLed = pod.voiceModeLed;
    snap.panel.styleModeLed = pod.styleModeLed;
    snap.panel.beatRedLed = pod.beatRedLed;
    snap.panel.beatGreenLed = pod.beatGreenLed;
    snap.panel.synthDotLed = pod.synthDotLed;
    snap.panel.synchroLed = pod.synchroLed;
    snap.panel.effectLeds = pod.effectLeds;
    snap.panel.bankLeds = pod.bankLeds;
    snap.panel.seqLeds = pod.seqLeds;
    snap.panel.stereoChorusHw = pod.stereoChorusHw;
    snap.panel.currentVoice = pod.currentVoice;
    snap.panel.currentStyle = pod.currentStyle;
    snap.panel.currentTempo = pod.currentTempo;
    snap.panel.currentSynthParam = pod.currentSynthParam;
    snap.panel.drumPadSet = pod.drumPadSet;
    snap.panel.rhythmPlaying = pod.rhythmPlaying;
    snap.panel.demoPlaying = pod.demoPlaying;
    snap.panel.voiceSelectMode = pod.voiceSelectMode;
    snap.panel.pitchBendAdc = pod.pitchBendAdc;
    snap.panel.activeFmVoices = pod.activeFmVoices;
    snap.panel.fmVoiceLevels = pod.fmVoiceLevels;
    snap.panel.activeDrumChans = pod.activeDrumChans;
    snap.panel.recentDrumWaves = pod.recentDrumWaves;
    snap.panel.peakL = pod.peakL;
    snap.panel.peakR = pod.peakR;
    snap.panel.activeVoiceBytes = pod.activeVoiceBytes;
    return snap;
}

suite::HardwareRomInfo OpenAmPss680Processor::buildHardwareRomInfo() const {
    std::lock_guard<std::mutex> lock(boardMutex_);
    suite::HardwareRomInfo info;
    info.isHardwareEmulator = true;
    info.expectedFiles = "Yamaha PSS-680: 256 KB Prog ROM (XE416D00) + 256 KB Wave ROM (XE405B00) or yamaha_pss680.zip";
    info.loadedPath = loadedRomPath_;
    info.sha256 = juce::String(loadedRomSha256_);
    info.crc32Hex = board_.isLoaded() ? juce::String::formatted("0x%08X", loadedRomCrc32_) : "";
    info.firmwareRevision = board_.isLoaded() ? "YM3420BF OPU + YM3419B RYP7 Online" : "No ROM Loaded";
    info.dspTelemetry = juce::String::formatted(
        "65C02 @ 1.833 MHz + YM3420BF 12v FM + YM3419B 32-Wave PCM | Load %.1f%%", lastCpuPct_);
    return info;
}

void OpenAmPss680Processor::applyExtendedSettings(const suite::ExtendedSettings& next) {
    extSettings_ = next;
    rtSettings_.publish(extSettings_.rt);
    safetyLimiter_.setMode(static_cast<suite::SafetyLimiter::Mode>(extSettings_.rt.limiterMode));
    safetyLimiter_.setCeilingDb(extSettings_.rt.limiterCeilingDb);
    safetyLimiter_.setMasterVolumeDb(extSettings_.rt.masterVolumeDb);
    setLatencySamples(safetyLimiter_.latencySamples());
    lastSession_.markDirty();
}

void OpenAmPss680Processor::rebuildPatchManagerBanks() {
    std::vector<suite::BankRecord> banks;
    {
        suite::BankRecord b;
        b.id = "factory_voices";
        b.name = "PSS-680 Factory Voices (00-99)";
        b.kind = suite::BankKind::Factory;
        b.readOnly = true;
        b.originalIndex = 0;
        for (int v = 0; v < 100; ++v) {
            suite::PatchRecord r;
            r.uri = "factory_voices::" + juce::String(v).paddedLeft('0', 2);
            r.bankId = b.id;
            r.bankIndex = 0;
            r.slotIndex = v;
            r.name = juce::String(v).paddedLeft('0', 2) + " " + juce::String(pss680::voiceName(v));
            r.stdCategory = juce::String(pss680::voiceCategory(v));
            r.readOnly = true;
            r.contentHash = suite::fnv1a64(r.uri.toRawUTF8(), r.uri.getNumBytesAsUTF8());
            b.patches.push_back(std::move(r));
        }
        banks.push_back(std::move(b));
    }
    {
        suite::BankRecord b;
        b.id = "hw_custom_banks";
        b.name = "Custom SRAM Banks (1-5)";
        b.kind = suite::BankKind::HardwareRom;
        b.readOnly = false;
        b.originalIndex = 1;
        for (int s = 0; s < 5; ++s) {
            suite::PatchRecord r;
            r.uri = "hw_custom_banks::" + juce::String(s + 1);
            r.bankId = b.id;
            r.bankIndex = 1;
            r.slotIndex = s;
            r.name = "Custom Bank " + juce::String(s + 1);
            r.stdCategory = "Lead";
            r.readOnly = false;
            r.contentHash = suite::fnv1a64(r.uri.toRawUTF8(), r.uri.getNumBytesAsUTF8());
            b.patches.push_back(std::move(r));
        }
        banks.push_back(std::move(b));
    }

    auto scanFolder = [&](const juce::String& bankId, const juce::String& bankName, const juce::File& folder, int idx) {
        suite::BankRecord b;
        b.id = bankId;
        b.name = bankName;
        b.kind = suite::BankKind::User;
        b.readOnly = false;
        b.originalIndex = idx;
        b.folderPath = folder;
        if (folder.isDirectory()) {
            auto files = folder.findChildFiles(juce::File::findFiles, false, "*.pss680patch;*.syx;*.xml");
            files.sort();
            int slot = 0;
            for (const auto& f : files) {
                suite::PatchRecord rec;
                rec.uri = bankId + "::" + f.getFileNameWithoutExtension();
                rec.bankId = bankId;
                rec.bankIndex = idx;
                rec.slotIndex = slot++;
                rec.name = f.getFileNameWithoutExtension();
                rec.stdCategory = "Keys";
                rec.readOnly = false;
                rec.sourceFile = f;
                juce::MemoryBlock bytes;
                if (f.loadFileAsData(bytes) && bytes.getSize() > 0)
                    rec.contentHash = suite::fnv1a64(bytes.getData(), bytes.getSize());
                b.patches.push_back(std::move(rec));
            }
        }
        banks.push_back(std::move(b));
    };

    scanFolder("user_default", "User Patches", userBanksRoot_.getChildFile("User"), 2);
    if (userBanksRoot_.isDirectory()) {
        int idx = 3;
        for (const auto& sub : userBanksRoot_.findChildFiles(juce::File::findDirectories, false)) {
            if (sub.getFileName() == "User") continue;
            scanFolder("user_" + sub.getFileName(), sub.getFileName(), sub, idx++);
        }
    }
    patchManager_.setBanks(std::move(banks));
}

bool OpenAmPss680Processor::loadPatchRecord(const suite::PatchRecord& rec) {
    if (rec.bankId == "factory_voices") {
        uiSelectVoice(rec.slotIndex);
        patchManager_.recordRecent(rec.uri);
        return true;
    }
    if (rec.bankId == "hw_custom_banks") {
        uiSelectCustomBank(rec.slotIndex + 1);
        patchManager_.recordRecent(rec.uri);
        return true;
    }
    if (rec.sourceFile.existsAsFile()) {
        if (rec.sourceFile.hasFileExtension(".syx")) {
            if (loadSysexFile(rec.sourceFile)) {
                patchManager_.recordRecent(rec.uri);
                return true;
            }
            return false;
        }
        juce::MemoryBlock mb;
        if (rec.sourceFile.loadFileAsData(mb) && mb.getSize() > 0) {
            applyPatchStateBlock(mb);
            patchManager_.recordRecent(rec.uri);
            return true;
        }
    }
    return false;
}

bool OpenAmPss680Processor::saveCurrentPatchToUserBank(const juce::String& name, const juce::String& bankId) {
    juce::File folder = userBanksRoot_.getChildFile("User");
    for (const auto& b : patchManager_.banks()) {
        if (b.id == bankId && b.kind == suite::BankKind::User && b.folderPath.getFullPathName().isNotEmpty()) {
            folder = b.folderPath;
            break;
        }
    }
    folder.createDirectory();
    const auto safe = juce::File::createLegalFileName(name.trim().isEmpty() ? "Untitled" : name.trim());
    const juce::File dst = folder.getChildFile(safe + ".pss680patch");
    const auto mb = capturePatchStateBlock();
    if (!dst.replaceWithData(mb.getData(), mb.getSize())) return false;
    lastSavedBlock_ = mb;
    patchDirty_.store(false, std::memory_order_relaxed);
    rebuildPatchManagerBanks();
    return true;
}

void OpenAmPss680Processor::revertToSavedPatch() {
    if (lastSavedBlock_.getSize() > 0) applyPatchStateBlock(lastSavedBlock_);
}

void OpenAmPss680Processor::initPatch() {
    uiSelectVoice(0);
    setParamSynced(apvts_, "master_volume", 0.90f);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAmPss680Processor::mutateCurrentPatch(float amount) {
    suite::PatchBankManager::mutateApvtsParameters(
        apvts_, std::clamp(amount, 0.05f, 1.0f),
        [this](const juce::String& id) { return midiCc_.isLocked(id); },
        [this](const juce::String& id) {
            return (extSettings_.rt.lockMasterSection && id == "master_volume") || id == "pitch_bend";
        },
        static_cast<uint32_t>(juce::Time::getMillisecondCounter()));
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAmPss680Processor::copyPatchToClipboard() { clipboardBlock_ = capturePatchStateBlock(); }
bool OpenAmPss680Processor::pastePatchFromClipboard() {
    if (clipboardBlock_.getSize() == 0) return false;
    applyPatchStateBlock(clipboardBlock_);
    return true;
}

bool OpenAmPss680Processor::importPatchFile(const juce::File& file) {
    if (!file.existsAsFile()) return false;
    const auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".syx") return loadSysexFile(file);
    if (ext == ".zip" || ext == ".bin" || ext == ".rom") return loadRomsFromFolderOrZip(file);
    juce::MemoryBlock mb;
    if (file.loadFileAsData(mb) && mb.getSize() > 0) {
        applyPatchStateBlock(mb);
        return true;
    }
    return false;
}

bool OpenAmPss680Processor::exportPatchPackZip(const juce::File& destZip) {
    std::vector<juce::File> files;
    if (userBanksRoot_.isDirectory()) {
        for (const auto& f : userBanksRoot_.findChildFiles(juce::File::findFiles, true, "*.pss680patch;*.syx"))
            files.push_back(f);
    }
    if (files.empty()) {
        juce::File tmp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("pss680_bank1.syx");
        if (saveCustomBankSysexFile(tmp, activeEditBank_)) files.push_back(tmp);
    }
    return suite::PatchBankManager::exportFilesToZip(destZip, files);
}

bool OpenAmPss680Processor::createUserPatchBank(const juce::String& name) {
    const auto safe = juce::File::createLegalFileName(name.trim());
    if (safe.isEmpty()) return false;
    const bool ok = userBanksRoot_.getChildFile(safe).createDirectory().wasOk();
    rebuildPatchManagerBanks();
    return ok;
}

bool OpenAmPss680Processor::renameUserPatchBank(const juce::String& bankId, const juce::String& newName) {
    const auto safe = juce::File::createLegalFileName(newName.trim());
    if (safe.isEmpty()) return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id == bankId && b.kind == suite::BankKind::User && b.folderPath.isDirectory()) {
            const bool ok = b.folderPath.moveFileTo(b.folderPath.getParentDirectory().getChildFile(safe));
            rebuildPatchManagerBanks();
            return ok;
        }
    }
    return false;
}

bool OpenAmPss680Processor::duplicateUserPatchBank(const juce::String& bankId) {
    for (const auto& b : patchManager_.banks()) {
        if (b.id == bankId && b.kind == suite::BankKind::User && b.folderPath.isDirectory()) {
            const auto dst = b.folderPath.getParentDirectory().getChildFile(b.folderPath.getFileName() + " Copy");
            const bool ok = b.folderPath.copyDirectoryTo(dst);
            rebuildPatchManagerBanks();
            return ok;
        }
    }
    return false;
}

bool OpenAmPss680Processor::deleteUserPatchBank(const juce::String& bankId) {
    if (bankId == "user_default") return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id == bankId && b.kind == suite::BankKind::User && b.folderPath.isDirectory()) {
            const bool ok = b.folderPath.deleteRecursively();
            rebuildPatchManagerBanks();
            return ok;
        }
    }
    return false;
}

juce::MemoryBlock OpenAmPss680Processor::capturePatchStateBlock() {
    juce::ValueTree t("PSS680Patch");
    t.addChild(apvts_.copyState(), -1, nullptr);
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        const auto live = board_.saveLiveEditState();
        t.setProperty("live", juce::MemoryBlock(live.data(), live.size()), nullptr);
    }
    juce::MemoryBlock mb;
    juce::MemoryOutputStream mos(mb, false);
    t.writeToStream(mos);
    return mb;
}

void OpenAmPss680Processor::applyPatchStateBlock(const juce::MemoryBlock& mb) {
    if (mb.getSize() == 0) return;
    auto t = juce::ValueTree::readFromData(mb.getData(), mb.getSize());
    if (!t.isValid()) return;
    if (auto paramsTree = t.getChildWithName(apvts_.state.getType()); paramsTree.isValid())
        apvts_.replaceState(paramsTree.createCopy());
    if (const auto* lb = t.getProperty("live").getBinaryData(); lb != nullptr && lb->getSize() > 0) {
        std::lock_guard<std::mutex> lock(boardMutex_);
        board_.loadLiveEditState(static_cast<const uint8_t*>(lb->getData()), lb->getSize());
        publishSnapshotLocked();
    }
}

bool OpenAmPss680Processor::performUndo() {
    juce::MemoryBlock state;
    if (!undo_.undo(state)) return false;
    applyPatchStateBlock(state);
    lastSession_.markDirty();
    return true;
}

bool OpenAmPss680Processor::performRedo() {
    juce::MemoryBlock state;
    if (!undo_.redo(state)) return false;
    applyPatchStateBlock(state);
    lastSession_.markDirty();
    return true;
}

bool OpenAmPss680Processor::canUndo() const { return undo_.canUndo(); }
bool OpenAmPss680Processor::canRedo() const { return undo_.canRedo(); }

void OpenAmPss680Processor::selectAbSlot(int slot) {
    abSlots_.selectSlot(
        slot,
        [this]() { return capturePatchStateBlock(); },
        [this](const juce::MemoryBlock& mb) { applyPatchStateBlock(mb); });
    lastSession_.markDirty();
}

void OpenAmPss680Processor::copyActiveAbSlot() {
    abSlots_.copyActiveToOther([this]() { return capturePatchStateBlock(); });
    lastSession_.markDirty();
}

juce::File OpenAmPss680Processor::renderPreviewWav() {
    constexpr double sr = 44100.0;
    constexpr int totalSamples = 44100 * 2;
    juce::AudioBuffer<float> out(2, totalSamples);
    out.clear();
    bool renderedHw = false;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (board_.isLoaded()) {
            const int keys[3] = { 24, 28, 31 };
            for (int k : keys) board_.setKeyboardKey(k, true);
            board_.renderAudio(out.getWritePointer(0), out.getWritePointer(1), totalSamples / 2);
            for (int k : keys) board_.setKeyboardKey(k, false);
            board_.renderAudio(out.getWritePointer(0) + totalSamples / 2,
                               out.getWritePointer(1) + totalSamples / 2, totalSamples / 2);
            renderedHw = true;
        }
    }
    if (!renderedHw) {
        for (int i = 0; i < totalSamples; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(sr);
            const float env = std::exp(-t * 2.0f);
            const float mod = std::sin(6.2831853f * 523.25f * t) * 1.6f * env;
            const float s = 0.25f * env * std::sin(6.2831853f * 261.63f * t + mod);
            out.setSample(0, i, s);
            out.setSample(1, i, s);
        }
    }
    const juce::File dst = juce::File::getSpecialLocation(juce::File::tempDirectory)
                               .getChildFile("OpenAM-PSS680-Preview.wav");
    dst.deleteFile();
    juce::WavAudioFormat wav;
    if (std::unique_ptr<juce::OutputStream> os = dst.createOutputStream()) {
        auto opts = juce::AudioFormatWriterOptions().withSampleRate(sr).withNumChannels(2).withBitsPerSample(24);
        if (auto writer = wav.createWriterFor(os, opts))
            writer->writeFromAudioSampleBuffer(out, 0, totalSamples);
    }
    return dst;
}

juce::File OpenAmPss680Processor::renderSeqMidiClip() {
    constexpr int tpq = 480;
    const auto s = getUiSnapshot();
    const int bpm = std::clamp(int(s.panel.currentTempo > 30 ? s.panel.currentTempo : 120), 40, 240);

    juce::MidiMessageSequence seq;
    seq.addEvent(juce::MidiMessage::tempoMetaEvent(60000000 / bpm), 0.0);
    seq.addEvent(juce::MidiMessage::programChange(1, std::clamp(currentProgram_.load(std::memory_order_relaxed), 0, 99)), 0.0);

    const int chords[2][4] = { { 48, 60, 64, 67 }, { 41, 57, 60, 65 } };
    for (int bar = 0; bar < 2; ++bar) {
        const double barStart = bar * 4.0 * tpq;
        for (int n : chords[bar]) {
            seq.addEvent(juce::MidiMessage::noteOn(1, n, static_cast<uint8_t>(100)), barStart);
            seq.addEvent(juce::MidiMessage::noteOff(1, n), barStart + 3.5 * tpq);
        }
        for (int step = 0; step < 8; ++step) {
            const double st = barStart + step * 0.5 * tpq;
            seq.addEvent(juce::MidiMessage::noteOn(10, 42, static_cast<uint8_t>(86)), st);
            seq.addEvent(juce::MidiMessage::noteOff(10, 42), st + 0.25 * tpq);
            if (step == 0 || step == 4) {
                seq.addEvent(juce::MidiMessage::noteOn(10, 36, static_cast<uint8_t>(114)), st);
                seq.addEvent(juce::MidiMessage::noteOff(10, 36), st + 0.25 * tpq);
            }
            if (step == 2 || step == 6) {
                seq.addEvent(juce::MidiMessage::noteOn(10, 38, static_cast<uint8_t>(106)), st);
                seq.addEvent(juce::MidiMessage::noteOff(10, 38), st + 0.25 * tpq);
            }
        }
    }
    seq.updateMatchedPairs();

    juce::MidiFile mf;
    mf.setTicksPerQuarterNote(tpq);
    mf.addTrack(seq);
    const juce::File dst = juce::File::getSpecialLocation(juce::File::tempDirectory)
                               .getChildFile("OpenAM-PSS680-Pattern.mid");
    dst.deleteFile();
    if (auto os = dst.createOutputStream()) mf.writeTo(*os);
    return dst;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new OpenAmPss680Processor();
}
