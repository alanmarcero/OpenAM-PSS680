#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

int midiDataBytesForStatus(uint8_t status) {
    switch (status & 0xF0u) {
        case 0x80: case 0x90: case 0xA0: case 0xB0: case 0xE0: return 2;
        case 0xC0: case 0xD0: return 1;
        default: return 0;
    }
}

} // namespace

OpenAmPss680Processor::OpenAmPss680Processor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts_(*this, nullptr, "PSS680_STATE", createParameterLayout()) {
    apvts_.addParameterListener("master_volume", this);
    apvts_.addParameterListener("voice", this);
    apvts_.addParameterListener("style", this);
    apvts_.addParameterListener("pitch_bend", this);
    apvts_.addParameterListener("drum_set", this);

    autoDiscoverRoms();
}

OpenAmPss680Processor::~OpenAmPss680Processor() {
    apvts_.removeParameterListener("master_volume", this);
    apvts_.removeParameterListener("voice", this);
    apvts_.removeParameterListener("style", this);
    apvts_.removeParameterListener("pitch_bend", this);
    apvts_.removeParameterListener("drum_set", this);
}

juce::AudioProcessorValueTreeState::ParameterLayout OpenAmPss680Processor::createParameterLayout() {
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "master_volume", 1 }, "Master Volume",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.01f), 0.90f));
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "voice", 1 }, "Voice", 0, 99, 0));
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "style", 1 }, "Style", 0, 99, 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "pitch_bend", 1 }, "Pitch Bend",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "drum_set", 1 }, "Drum Pad Set", 0, 3, 0));
    return { params.begin(), params.end() };
}

void OpenAmPss680Processor::parameterChanged(const juce::String& parameterID, float newValue) {
    if (parameterID == "master_volume") {
        masterVolume_.store(std::clamp(newValue, 0.0f, 1.5f));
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

    std::lock_guard<std::mutex> lock(boardMutex_);
    if (board_.loadRoms(prog, wave)) {
        board_.prepare(sampleRate_);
        board_.bootUntilReady();
        statusText_ = "ROMs loaded from " + zipFile.getFileName().toStdString() + " (XE416D00 + XE405B00)";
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
            statusText_ = "ROMs loaded from " + fileOrDir.getFileName().toStdString() + " (XE416D00 + XE405B00)";
            return true;
        }
        return false;
    }
    if (fileOrDir.hasFileExtension(".zip")) {
        return tryLoadRomsFromZip(fileOrDir);
    }
    // If user selected one of the .bin files inside a ROM directory, load from its parent folder
    if (fileOrDir.hasFileExtension(".bin;.rom")) {
        return loadRomsFromFolderOrZip(fileOrDir.getParentDirectory());
    }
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
        if (dir.isDirectory() && loadRomsFromFolderOrZip(dir)) {
            return;
        }
    }

    // Fallback: check user's Downloads folder for yamaha_pss680.zip
    auto dlZip = homeDir.getChildFile("Downloads").getChildFile("yamaha_pss680.zip");
    if (dlZip.existsAsFile() && tryLoadRomsFromZip(dlZip)) {
        return;
    }

    std::lock_guard<std::mutex> lock(boardMutex_);
    statusText_ = "ROMs not found — click LOAD ROMS (select roms/ folder or yamaha_pss680.zip)";
}

void OpenAmPss680Processor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    sampleRate_ = (sampleRate > 8000.0) ? sampleRate : 48000.0;
    board_.prepare(sampleRate_);
}

void OpenAmPss680Processor::releaseResources() {}

bool OpenAmPss680Processor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void OpenAmPss680Processor::flushMidiOut(juce::MidiBuffer& outMidi) {
    uint8_t b = 0;
    while (board_.popMidiOutByte(b)) {
        if (b == 0xF0u) {
            midiOutParseBuf_.clear();
            midiOutParseBuf_.push_back(b);
            midiOutInSysEx_ = true;
            continue;
        }
        if (midiOutInSysEx_) {
            midiOutParseBuf_.push_back(b);
            if (b == 0xF7u) {
                outMidi.addEvent(midiOutParseBuf_.data(), int(midiOutParseBuf_.size()), 0);
                midiOutParseBuf_.clear();
                midiOutInSysEx_ = false;
            } else if (midiOutParseBuf_.size() > 16384) {
                midiOutParseBuf_.clear();
                midiOutInSysEx_ = false;
            }
            continue;
        }
        if (b >= 0xF8u) {
            // Single-byte real-time message (e.g., Clock F8, Active Sensing FE)
            outMidi.addEvent(&b, 1, 0);
            continue;
        }
        if (b & 0x80u) {
            midiOutRunningStatus_ = b;
            midiOutParseBuf_.clear();
            midiOutParseBuf_.push_back(b);
            continue;
        }
        if (midiOutRunningStatus_ != 0) {
            if (midiOutParseBuf_.empty()) {
                midiOutParseBuf_.push_back(midiOutRunningStatus_);
            }
            midiOutParseBuf_.push_back(b);
            int need = midiDataBytesForStatus(midiOutRunningStatus_);
            if (need > 0 && int(midiOutParseBuf_.size()) >= 1 + need) {
                outMidi.addEvent(midiOutParseBuf_.data(), int(midiOutParseBuf_.size()), 0);
                midiOutParseBuf_.clear();
            }
        }
    }
}

void OpenAmPss680Processor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    if (buffer.getNumChannels() < 2 || numSamples <= 0) {
        buffer.clear();
        return;
    }

    float* outL = buffer.getWritePointer(0);
    float* outR = buffer.getWritePointer(1);

    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isLoaded()) {
        buffer.clear();
        midiMessages.clear();
        return;
    }

    // Feed sample-accurate incoming DAW MIDI directly into YM3420 UART RX
    int pos = 0;
    for (const auto metadata : midiMessages) {
        int eventSample = std::clamp(metadata.samplePosition, pos, numSamples);
        if (eventSample > pos) {
            board_.renderAudio(outL + pos, outR + pos, eventSample - pos);
            pos = eventSample;
        }
        const auto msg = metadata.getMessage();
        const uint8_t* raw = msg.getRawData();
        const int rawSize = msg.getRawDataSize();
        if (raw && rawSize > 0) {
            board_.sendMidiMessage(raw, size_t(rawSize));

            // Track live MIDI notes on 61-key display (MIDI 36..96 = C2..C7)
            if (msg.isNoteOn()) {
                int k = msg.getNoteNumber() - 36;
                if (k >= 0 && k < 61) midiKeysDown_[size_t(k)] = true;
            } else if (msg.isNoteOff()) {
                int k = msg.getNoteNumber() - 36;
                if (k >= 0 && k < 61) midiKeysDown_[size_t(k)] = false;
            } else if (msg.isAllNotesOff() || msg.isAllSoundOff()) {
                midiKeysDown_.fill(false);
            } else if (msg.isProgramChange()) {
                currentProgram_.store(std::clamp(msg.getProgramChangeNumber(), 0, 99));
            }
        }
    }

    if (pos < numSamples) {
        board_.renderAudio(outL + pos, outR + pos, numSamples - pos);
    }

    // Apply master volume + capture oscilloscope ring buffer
    const float gain = masterVolume_.load();
    const int stride = std::max(1, numSamples / 32);
    for (int i = 0; i < numSamples; ++i) {
        outL[i] *= gain;
        outR[i] *= gain;
        if ((i % stride) == 0) {
            scopeL_[size_t(scopeWriteIdx_)] = outL[i];
            scopeR_[size_t(scopeWriteIdx_)] = outR[i];
            scopeWriteIdx_ = (scopeWriteIdx_ + 1) & 127;
        }
    }

    // Decay pad glow LEDs gently per block
    const float decay = std::exp(-float(numSamples) / float(sampleRate_ * 0.14));
    for (float& g : padGlow_) {
        g *= decay;
        if (g < 0.01f) g = 0.0f;
    }

    // Replace input MIDI with real hardware MIDI OUT (UART TX)
    midiMessages.clear();
    flushMidiOut(midiMessages);
}

juce::AudioProcessorEditor* OpenAmPss680Processor::createEditor() {
    return new OpenAmPss680Editor(*this);
}

void OpenAmPss680Processor::setCurrentProgram(int index) {
    int v = std::clamp(index, 0, 99);
    currentProgram_.store(v);
    uiSelectVoice(v);
}

const juce::String OpenAmPss680Processor::getProgramName(int index) {
    int v = std::clamp(index, 0, 99);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%02d %s", v, pss680::voiceName(v));
    return buf;
}

void OpenAmPss680Processor::getStateInformation(juce::MemoryBlock& destData) {
    auto state = apvts_.copyState();
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    if (!xml) return;

    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (board_.isLoaded()) {
            const auto& sram = board_.sram();
            juce::MemoryBlock mb(sram.data(), sram.size());
            xml->setAttribute("tc5565_nvram_b64", mb.toBase64Encoding());
        }
    }
    copyXmlToBinary(*xml, destData);
}

void OpenAmPss680Processor::setStateInformation(const void* data, int sizeInBytes) {
    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
    if (!xml || !xml->hasTagName(apvts_.state.getType())) return;

    juce::String nvramB64 = xml->getStringAttribute("tc5565_nvram_b64");
    apvts_.replaceState(juce::ValueTree::fromXml(*xml));

    if (nvramB64.isNotEmpty()) {
        juce::MemoryBlock mb;
        if (mb.fromBase64Encoding(nvramB64) && mb.getSize() == pss680::Pss680Board::kSramSize) {
            std::lock_guard<std::mutex> lock(boardMutex_);
            if (board_.isLoaded()) {
                board_.loadSram(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
                board_.reset(false);
                board_.bootUntilReady();
            }
        }
    }
}

// ---- Hardware UI Actions ----

void OpenAmPss680Processor::uiSelectVoice(int voice0to99) {
    int v = std::clamp(voice0to99, 0, 99);
    currentProgram_.store(v);
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.selectVoiceNumber(v);
}

void OpenAmPss680Processor::uiSelectStyle(int style0to99) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.selectStyleNumber(style0to99);
}

void OpenAmPss680Processor::uiSelectCustomBank(int bank1to5) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (bank1to5 >= 1 && bank1to5 <= 5) {
        activeEditBank_ = bank1to5 - 1;
        board_.selectCustomVoiceBank(bank1to5);
    }
}

void OpenAmPss680Processor::uiPressStoreToBank(int bank1to5) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (bank1to5 >= 1 && bank1to5 <= 5) {
        activeEditBank_ = bank1to5 - 1;
        board_.pressStoreToBank(bank1to5);
        statusText_ = "Stored custom voice to Bank " + std::to_string(bank1to5);
    }
}

void OpenAmPss680Processor::uiPressVoiceMode() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressVoiceMode();
}

void OpenAmPss680Processor::uiPressStyleMode() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressStyleMode();
}

void OpenAmPss680Processor::uiPressKeypadDigit(int digit0to9) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressKeypadDigit(digit0to9);
}

void OpenAmPss680Processor::uiPressEffect(int effect0to5) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressEffectButton(effect0to5);
}

void OpenAmPss680Processor::uiPressDrumPad(int pad0to7) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (pad0to7 >= 0 && pad0to7 < 8) {
        padGlow_[size_t(pad0to7)] = 1.0f;
        board_.pressDrumPad(pad0to7);
    }
}

void OpenAmPss680Processor::uiSelectDrumSet(int set0to3) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.selectDrumSet(set0to3);
}

void OpenAmPss680Processor::uiPressStartStop() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressStartStop();
}

void OpenAmPss680Processor::uiPressSynchroStart() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressSynchroStart();
}

void OpenAmPss680Processor::uiPressIntroFill() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressIntroFill();
}

void OpenAmPss680Processor::uiPressFillIn(int fill1to3) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressFillIn(fill1to3);
}

void OpenAmPss680Processor::uiPressDemo() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressDemoButton();
}

void OpenAmPss680Processor::uiPressAccompMode(int mode0to2) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressAccompMode(mode0to2);
}

void OpenAmPss680Processor::uiPressOrchMute(int orch0to3) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressOrchMute(orch0to3);
}

void OpenAmPss680Processor::uiPressSynthButton(int btn0to5) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressSynthButton(btn0to5);
}

void OpenAmPss680Processor::uiPressFuncButton(int func0to6) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressFuncButton(func0to6);
}

void OpenAmPss680Processor::uiPressValueStep(int delta) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.pressValueStep(delta);
}

void OpenAmPss680Processor::uiSetPitchBend(float bipolarMinus1ToPlus1) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    pitchBendUi_ = std::clamp(bipolarMinus1ToPlus1, -1.0f, 1.0f);
    board_.setPitchBendNormalized(pitchBendUi_);
}

void OpenAmPss680Processor::uiSetMasterVolume(float vol) {
    masterVolume_.store(std::clamp(vol, 0.0f, 1.5f));
}

void OpenAmPss680Processor::uiSetKeyboardKey(int key0to60, bool down) {
    if (key0to60 < 0 || key0to60 > 60) return;
    std::lock_guard<std::mutex> lock(boardMutex_);
    uiKeysDown_[size_t(key0to60)] = down;
    board_.setKeyboardKey(key0to60, down);
}

void OpenAmPss680Processor::uiClearAllKeys() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    uiKeysDown_.fill(false);
    midiKeysDown_.fill(false);
    board_.clearKeyboardMatrix();
    uint8_t allOff[3] = { 0xB0, 123, 0 };
    board_.sendMidiMessage(allOff, 3);
}

void OpenAmPss680Processor::uiReboot(bool clearNvram) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isLoaded()) return;
    uiKeysDown_.fill(false);
    midiKeysDown_.fill(false);
    padGlow_.fill(0.0f);
    board_.reset(clearNvram);
    board_.bootUntilReady();
    statusText_ = clearNvram ? "Cold hardware reset (TC5565 SRAM cleared)" : "Hardware warm reset complete";
}

void OpenAmPss680Processor::uiTriggerBulkDump() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.triggerBulkDump();
    statusText_ = "Triggered MIDI SysEx Bulk Dump -> MIDI OUT";
}

void OpenAmPss680Processor::uiUpdateDeepVoice(const std::array<uint8_t, 32>& voice32, int targetBank0to4) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isLoaded()) return;
    int bank = (targetBank0to4 >= 0 && targetBank0to4 <= 4) ? targetBank0to4 : activeEditBank_;
    auto st = board_.getPanelState();
    if (st.currentVoice >= 250 && st.currentVoice <= 254 && targetBank0to4 < 0) {
        bank = st.currentVoice - 250;
    }
    activeEditBank_ = bank;
    board_.sendVoiceSysExToBank(bank, voice32);
    // Select that custom bank if not already selected (delayed slightly so SysEx finishes arriving)
    if (st.currentVoice != uint8_t(250 + bank)) {
        board_.pulsePanelSwitch(4, bank, 2200, 1800);
    }
    statusText_ = "Sent SysEx Format 00 (72 B) -> Custom Bank " + std::to_string(bank + 1);
}

std::array<uint8_t, 32> OpenAmPss680Processor::uiReadActiveVoiceBytes() const {
    std::lock_guard<std::mutex> lock(boardMutex_);
    return board_.getPanelState().activeVoiceBytes;
}

bool OpenAmPss680Processor::loadSysexFile(const juce::File& syxFile) {
    if (!syxFile.existsAsFile()) return false;
    juce::MemoryBlock mb;
    if (!syxFile.loadFileAsData(mb) || mb.getSize() < 8) return false;

    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isLoaded()) return false;
    board_.sendMidiMessage(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    statusText_ = "Sent SysEx (" + std::to_string(mb.getSize()) + " B) from " + syxFile.getFileName().toStdString();
    return true;
}

bool OpenAmPss680Processor::saveCustomBankSysexFile(const juce::File& outFile, int bank0to4) {
    std::array<uint8_t, 32> voice{};
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.isLoaded()) return false;
        voice = board_.readCustomVoice(bank0to4);
    }
    auto syx = pss680::Pss680Board::buildVoiceSysEx(bank0to4, voice);
    bool ok = outFile.replaceWithData(syx.data(), syx.size());
    if (ok) {
        std::lock_guard<std::mutex> lock(boardMutex_);
        statusText_ = "Saved Bank " + std::to_string(bank0to4 + 1) + " SysEx -> " + outFile.getFileName().toStdString();
    }
    return ok;
}

OpenAmPss680Processor::UiSnapshot OpenAmPss680Processor::getUiSnapshot() const {
    std::lock_guard<std::mutex> lock(boardMutex_);
    UiSnapshot snap;
    snap.romsLoaded = board_.isLoaded();
    snap.pitchBend = pitchBendUi_;
    snap.masterVolume = masterVolume_.load();
    snap.activeEditBank = activeEditBank_;
    snap.statusText = statusText_;
    snap.padGlow = padGlow_;

    if (snap.romsLoaded) {
        snap.panel = board_.getPanelState();
    } else {
        snap.panel.leftDisplay = "--";
        snap.panel.rightDisplay = "ROM";
    }

    for (size_t i = 0; i < 61; ++i) {
        snap.keysDown[i] = uiKeysDown_[i] || midiKeysDown_[i];
    }

    // Unwrap circular oscilloscope ring buffer in chronological order
    for (int i = 0; i < 128; ++i) {
        int idx = (scopeWriteIdx_ + i) & 127;
        snap.scopeL[size_t(i)] = scopeL_[size_t(idx)];
        snap.scopeR[size_t(i)] = scopeR_[size_t(idx)];
    }

    return snap;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new OpenAmPss680Processor();
}
