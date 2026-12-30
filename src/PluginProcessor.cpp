#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Pss680PresetData.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif

namespace {

constexpr size_t kMaxZipUncompressedBytes = 16u * 1024u * 1024u;
// After a restore, the panel sync waits until the firmware input is idle for 0.1 s at 48 kHz.
constexpr int kRomRestoreSettleSamples = 4800;
// The firmware stores a dump in about 30 ms. The processor waits at most 1 s at 48 kHz.
constexpr int kRomDumpWaitSamples = 48000;
// The firmware loads a voice in about 20 ms. The processor waits at most 1 s at 48 kHz.
constexpr int kRomVoiceSelectWaitSamples = 48000;

// C^1-continuous soft-clip knee at +-0.88; linear (unity gain) below 0.88 so single-voice level is unchanged.
float softLimitMix(float x) noexcept {
    constexpr float kInvHeadroom = 1.0f / 0.12f;
    if (x > 0.88f)
        return 0.88f + 0.12f * std::tanh((x - 0.88f) * kInvHeadroom);
    if (x < -0.88f)
        return -0.88f + 0.12f * std::tanh((x + 0.88f) * kInvHeadroom);
    return x;
}

template <size_t N>
void copyCString(char (&dst)[N], const char* src) noexcept {
    if (!src) {
        dst[0] = '\0';
        return;
    }
    const size_t n = std::min(std::strlen(src), N - 1);
    std::memcpy(dst, src, n);
    dst[n] = '\0';
}

void setParamSynced(juce::AudioProcessorValueTreeState& apvts, const juce::String& id, float plainVal) {
    if (auto* p = apvts.getParameter(id))
        p->setValueNotifyingHost(p->convertTo0to1(plainVal));
}

bool findParamIdByString(const juce::String& idStr, pss680::ParamId& outId) noexcept {
    for (int i = 0; i < pss680::kParamCount; ++i) {
        if (idStr == pss680::kParamSpecs[static_cast<size_t>(i)].apvtsId) {
            outId = pss680::kParamSpecs[static_cast<size_t>(i)].id;
            return true;
        }
    }
    return false;
}

int fxIndexForParam(pss680::ParamId id) noexcept {
    switch (id) {
        case pss680::ParamId::FxVibrato:    return 0;
        case pss680::ParamId::FxSustain:    return 1;
        case pss680::ParamId::FxReverb:     return 2;
        case pss680::ParamId::FxPortamento: return 3;
        case pss680::ParamId::FxChorus:     return 4;
        case pss680::ParamId::FxDuet:       return 5;
        default:                            return -1;
    }
}

std::vector<std::string> splitLines(const char* data, int size) {
    std::vector<std::string> lines;
    if (!data || size <= 0)
        return lines;
    std::istringstream iss(std::string(data, size_t(size)));
    std::string line;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
            line.pop_back();
        if (!line.empty())
            lines.push_back(line);
    }
    return lines;
}

std::string formatFactoryName(int idx, const std::string& rawName) {
    char buf[96]{};
    std::snprintf(buf, sizeof(buf), "%02d %s", idx, rawName.c_str());
    return buf;
}

std::string inferCategoryFromName(const std::string& name) {
    return suite::mapNativeCategoryToStandard({}, juce::String(name)).toStdString();
}

} // namespace

DropClassification classifyDroppedFiles(const juce::StringArray& files) {
    DropClassification out;
    for (const auto& f : files) {
        const auto ext = juce::File(f).getFileExtension().toLowerCase().toStdString();
        const auto kind = pss680::classifyFileExtension(ext);
        if (kind == pss680::DroppedFileKind::Unsupported)
            continue;
        out.anySupported = true;
        if (kind == pss680::DroppedFileKind::RomBinary) out.hasRom = true;
        if (kind == pss680::DroppedFileKind::Sysex) out.hasSysex = true;
        if (kind == pss680::DroppedFileKind::Midi) out.hasMidi = true;
        if (kind == pss680::DroppedFileKind::PatchState) out.hasPatch = true;
        if (kind == pss680::DroppedFileKind::ArchiveZip) out.hasZip = true;
    }
    if (!out.anySupported)
        return out;
    if (out.hasRom && !out.hasSysex && !out.hasMidi) {
        out.bannerText = "DROP PSS-680 ROMS (XE416D00 + XE405B00)";
        return out;
    }
    if ((out.hasSysex || out.hasMidi) && !out.hasRom) {
        out.bannerText = "DROP PSS-680 SYSEX (.SYX / .MID) VOICE BANK";
        return out;
    }
    out.bannerText = "DROP PSS-680 SYSEX (.SYX / .MID), PATCH, OR ROM (.ZIP / .BIN)";
    return out;
}

OpenAmPss680Processor::OpenAmPss680Processor()
    : AudioProcessor(BusesProperties()
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)
                         .withOutput("FM Synth Out", juce::AudioChannelSet::stereo(), false)
                         .withOutput("RYP7 Drums Out", juce::AudioChannelSet::stereo(), false)),
      monoScratchR_(4096, 0.0f),
      auxScratchL_(4096, 0.0f),
      auxScratchR_(4096, 0.0f),
      apvts_(*this, nullptr, "PSS680_STATE", createParameterLayout()) {
    (void)suite::StandaloneAudioBridge::instance();
    heldMidiMappedPitch_.fill(-1);
    heldMidiChan_.fill(0);
    heldMidiBoard_.fill(-1);
    copyCString(statusTextBuf_, "Standalone YM3420BF FM Engine Ready (259 Open-Web Presets)");
    copyCString(patchDisplayNameBuf_, "00 Synth Brass");

    for (int i = 0; i < pss680::kParamCount; ++i) {
        const auto& sp = pss680::kParamSpecs[static_cast<size_t>(i)];
        apvts_.addParameterListener(sp.apvtsId, this);
        ccEntries_[static_cast<size_t>(i)] = midiCc_.findEntry(sp.apvtsId);
    }
    ccMasterVolume_ = midiCc_.findEntry("master_volume");

    userBanksRoot_ = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                         .getChildFile("Alan Marcero")
                         .getChildFile("OpenAM-PSS680")
                         .getChildFile("UserBanks");
    if (wrapperType != wrapperType_Undefined) {
        extSettings_.loadDefaults("OpenAM-PSS680");
        patchManager_.loadDatabase();
    }
    rtSettings_.publish(extSettings_.rt);

    loadBundledPresetBanks();
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (presetBanks_.size() > 6 && !presetBanks_[6].presets.empty()) {
            activeBankIdx_.store(6, std::memory_order_relaxed);
            activePatchIdx_.store(0, std::memory_order_relaxed);
            const auto& p0 = presetBanks_[6].presets[0].patch;
            standaloneFm_.setVoicePatch(p0, false);
            standaloneFm_.setCurrentVoiceIndex(0, true, 0);
            pendingPatch_ = p0;
            syncApvtsFromVoicePatch(p0, false);
            setPatchDisplayNameLocked(presetBanks_[6].presets[0].name.c_str());
        }
        for (int b = 0; b < 5; ++b) {
            if (presetBanks_.size() > 4 && size_t(b) < presetBanks_[4].presets.size()) {
                const auto& bp = presetBanks_[4].presets[static_cast<size_t>(b)].patch;
                standaloneFm_.setUserBank(b, bp);
                board_.writeCustomVoiceSram(b, bp.voice32());
                auxBoard_.writeCustomVoiceSram(b, bp.voice32());
            }
        }
    }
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
    startTimerHz(30);
}

OpenAmPss680Processor::~OpenAmPss680Processor() {
    stopTimer();
    lastSession_.shutdown();
    for (int i = 0; i < pss680::kParamCount; ++i)
        apvts_.removeParameterListener(pss680::kParamSpecs[static_cast<size_t>(i)].apvtsId, this);
}

juce::AudioProcessorValueTreeState::ParameterLayout OpenAmPss680Processor::createParameterLayout() {
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto op1Grp = std::make_unique<juce::AudioProcessorParameterGroup>("op1", "OP1 Modulator", "|");
    auto op2Grp = std::make_unique<juce::AudioProcessorParameterGroup>("op2", "OP2 Carrier", "|");
    auto glbGrp = std::make_unique<juce::AudioProcessorParameterGroup>("global", "FM Global & LFO", "|");
    auto fxGrp  = std::make_unique<juce::AudioProcessorParameterGroup>("effects", "Hardware Effects", "|");
    auto mixGrp = std::make_unique<juce::AudioProcessorParameterGroup>("output", "Mixer & Master", "|");
    auto selGrp = std::make_unique<juce::AudioProcessorParameterGroup>("select", "Voice, Style & Drum Set", "|");

    auto groupFor = [&](pss680::ParamGroup grp) -> juce::AudioProcessorParameterGroup& {
        switch (grp) {
            case pss680::ParamGroup::Op1:       return *op1Grp;
            case pss680::ParamGroup::Op2:       return *op2Grp;
            case pss680::ParamGroup::GlobalLfo: return *glbGrp;
            case pss680::ParamGroup::Effects:   return *fxGrp;
            case pss680::ParamGroup::Mixer:     return *mixGrp;
            default:                            return *selGrp;
        }
    };

    for (const auto& sp : pss680::kParamSpecs) {
        auto& target = groupFor(sp.group);
        if (sp.isBool) {
            target.addChild(std::make_unique<juce::AudioParameterBool>(
                juce::ParameterID{ sp.apvtsId, 1 }, sp.name, sp.defaultVal >= 0.5f));
            continue;
        }
        if (sp.isFloat) {
            auto fmt = [id = sp.id](float v, int) { return juce::String(pss680::formatParamValue(id, v)); };
            auto parseFloat = [lo = sp.minVal, hi = sp.maxVal](const juce::String& text) {
                auto s = text.trim();
                const bool hasPct = s.endsWithChar('%');
                if (hasPct)
                    s = s.dropLastCharacters(1).trim();
                float v = s.getFloatValue();
                if (hasPct || std::abs(v) > hi + 0.001f)
                    v *= 0.01f;
                return std::clamp(v, lo, hi);
            };
            target.addChild(std::make_unique<juce::AudioParameterFloat>(
                juce::ParameterID{ sp.apvtsId, 1 }, sp.name,
                juce::NormalisableRange<float>(sp.minVal, sp.maxVal, sp.step), sp.defaultVal,
                juce::AudioParameterFloatAttributes()
                    .withStringFromValueFunction(fmt)
                    .withValueFromStringFunction(parseFloat)));
            continue;
        }
        auto fmtInt = [id = sp.id](int v, int) { return juce::String(pss680::formatParamValue(id, float(v))); };
        auto parseInt = [id = sp.id, lo = int(std::lround(sp.minVal)), hi = int(std::lround(sp.maxVal))](const juce::String& text) {
            auto s = text.trim();
            if (id == pss680::ParamId::Op1Mul || id == pss680::ParamId::Op2Mul) {
                if (s.startsWithChar('x') || s.startsWithChar('X'))
                    s = s.substring(1).trim();
                if (s.startsWith("0.5") || s == ".5")
                    return 0;
            }
            if (id == pss680::ParamId::Op1Sin || id == pss680::ParamId::Op2Sin) {
                const auto u = s.toUpperCase();
                if (u == "SINE") return 0;
                if (u == "SIN^2" || u == "SIN2") return 1;
                if (u == "HALF") return 2;
                if (u == "HALF^2" || u == "HLF^2" || u == "HALF2") return 3;
            }
            if (id == pss680::ParamId::LfoWave) {
                const auto u = s.toUpperCase();
                if (u == "SAW") return 0;
                if (u == "SQR" || u == "SQUARE") return 1;
                if (u == "TRI" || u == "TRIANGLE") return 2;
                if (u == "NOISE" || u == "NSE") return 3;
            }
            if (id == pss680::ParamId::DrumSet) {
                auto u = s.toUpperCase();
                if (u.startsWith("SET"))
                    u = u.substring(3).trim();
                if (u == "A") return 0;
                if (u == "B") return 1;
                if (u == "C") return 2;
                if (u == "D") return 3;
            }
            if (s.startsWith("+/-"))
                s = s.substring(3).trim();
            if (s.endsWithIgnoreCase("ST"))
                s = s.dropLastCharacters(2).trim();
            return std::clamp(s.getIntValue(), lo, hi);
        };
        auto attrs = juce::AudioParameterIntAttributes().withStringFromValueFunction(fmtInt).withValueFromStringFunction(parseInt);
        if (sp.id == pss680::ParamId::Voice)
            attrs = attrs.withMeta(true);
        target.addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ sp.apvtsId, 1 }, sp.name,
            int(std::lround(sp.minVal)), int(std::lround(sp.maxVal)), int(std::lround(sp.defaultVal)),
            attrs));
    }

    layout.add(std::move(op1Grp));
    layout.add(std::move(op2Grp));
    layout.add(std::move(glbGrp));
    layout.add(std::move(fxGrp));
    layout.add(std::move(mixGrp));
    layout.add(std::move(selGrp));
    return layout;
}

void OpenAmPss680Processor::loadBundledPresetBanks() {
    presetBanks_.clear();

    auto loadBank = [&](const char* id, const char* name, bool readOnly,
                        const char* syxData, int syxSize,
                        const char* namesData, int namesSize, bool isFactory) {
        PresetBank bank;
        bank.id = id;
        bank.name = name;
        bank.readOnly = readOnly;
        const auto parsed = pss680::sysex::parseRawSysexStream(
            reinterpret_cast<const uint8_t*>(syxData), size_t(std::max(0, syxSize)));
        const auto names = splitLines(namesData, namesSize);
        for (size_t i = 0; i < parsed.voices.size(); ++i) {
            PresetEntry e;
            e.patch = parsed.voices[i];
            if (isFactory) {
                e.name = formatFactoryName(int(i), pss680::voiceName(int(i)));
                e.category = pss680::voiceCategory(int(i));
            }
            if (!isFactory) {
                e.name = (i < names.size()) ? names[i] : ("Voice " + std::to_string(i + 1));
                e.category = inferCategoryFromName(e.name);
            }
            bank.presets.push_back(std::move(e));
        }
        presetBanks_.push_back(std::move(bank));
    };

    loadBank("factory_voices", "PSS-680 Factory 00-99", true,
             Pss680PresetData::pss680_factory_100_syx, Pss680PresetData::pss680_factory_100_syxSize,
             Pss680PresetData::pss680_factory_100_names_txt, Pss680PresetData::pss680_factory_100_names_txtSize, true);
    loadBank("keri_100", "Keri Ferenc 100", true,
             Pss680PresetData::keri_ferenc_100_syx, Pss680PresetData::keri_ferenc_100_syxSize,
             Pss680PresetData::keri_ferenc_100_names_txt, Pss680PresetData::keri_ferenc_100_names_txtSize, false);
    loadBank("alfonse_34", "Alfonse Music 34", true,
             Pss680PresetData::alfonse_music_34_syx, Pss680PresetData::alfonse_music_34_syxSize,
             Pss680PresetData::alfonse_music_34_names_txt, Pss680PresetData::alfonse_music_34_names_txtSize, false);
    loadBank("gouldin84_25", "Gouldin84 25", true,
             Pss680PresetData::gouldin84_25_syx, Pss680PresetData::gouldin84_25_syxSize,
             Pss680PresetData::gouldin84_25_names_txt, Pss680PresetData::gouldin84_25_names_txtSize, false);

    // Bank 4: User Banks 1..5 seeded with 5 standout curated patches from Banks 1..3.
    PresetBank userSlots;
    userSlots.id = "hw_custom_banks";
    userSlots.name = "User Banks 1-5";
    userSlots.readOnly = false;
    const std::pair<size_t, size_t> seeds[5] = { {1, 0}, {1, 12}, {2, 0}, {2, 8}, {3, 0} };
    for (int s = 0; s < 5; ++s) {
        PresetEntry e;
        e.name = "Bank " + std::to_string(s + 1);
        e.category = "Lead";
        e.patch = pss680::VoicePatch::makeDefault(uint8_t(s));
        const auto [bi, pi] = seeds[s];
        if (bi < presetBanks_.size() && pi < presetBanks_[bi].presets.size()) {
            e.patch = presetBanks_[bi].presets[pi].patch;
            e.patch.setSlot(uint8_t(s));
            e.name = "Bank " + std::to_string(s + 1) + ": " + presetBanks_[bi].presets[pi].name;
            e.category = presetBanks_[bi].presets[pi].category;
        }
        userSlots.presets.push_back(std::move(e));
    }
    presetBanks_.push_back(std::move(userSlots));

    // Bank 5: Imported session .syx / .mid voices
    PresetBank imported;
    imported.id = "imported_syx";
    imported.name = "Imported";
    imported.readOnly = false;
    presetBanks_.push_back(std::move(imported));

    // Bank 6 (Default Bank in PatchBankManager & cold boot): Alan M Bank A (100 1-hop translated voices)
    loadBank("alan_m_bank_a", "Alan M Bank A", true,
             Pss680PresetData::Alan_M_PSS680_Bank_A_syx, Pss680PresetData::Alan_M_PSS680_Bank_A_syxSize,
             Pss680PresetData::Alan_M_PSS680_Bank_A_names_txt, Pss680PresetData::Alan_M_PSS680_Bank_A_names_txtSize, false);

    if (presetBanks_.size() > 6 && presetBanks_[6].presets.size() >= 5 && presetBanks_.size() > 4) {
        for (size_t s = 0; s < 5 && s < presetBanks_[4].presets.size(); ++s) {
            presetBanks_[4].presets[s].patch = presetBanks_[6].presets[s].patch;
            presetBanks_[4].presets[s].patch.setSlot(static_cast<uint8_t>(s));
            presetBanks_[4].presets[s].name = "Bank " + std::to_string(s + 1) + ": " + presetBanks_[6].presets[s].name;
            presetBanks_[4].presets[s].category = presetBanks_[6].presets[s].category;
        }
    }
}

pss680::VoicePatch OpenAmPss680Processor::applyLockedParamsToPatch(pss680::VoicePatch patch) const {
    for (const auto& sp : pss680::kParamSpecs) {
        if (!sp.inVoicePatch || !midiCc_.isLocked(sp.apvtsId))
            continue;
        if (auto* raw = apvts_.getRawParameterValue(sp.apvtsId))
            pss680::writePatchParam(patch, sp.id, int(std::lround(raw->load())));
    }
    return patch;
}

void OpenAmPss680Processor::syncApvtsFromVoicePatch(const pss680::VoicePatch& patch, bool respectLocks) {
    syncingParams_.store(true, std::memory_order_release);
    for (const auto& sp : pss680::kParamSpecs) {
        if (!sp.inVoicePatch)
            continue;
        if (respectLocks && midiCc_.isLocked(sp.apvtsId))
            continue;
        setParamSynced(apvts_, sp.apvtsId, float(pss680::readPatchParam(patch, sp.id)));
    }
    syncingParams_.store(false, std::memory_order_release);
}

// A bank-0 voice sets VIBRATO and SUSTAIN in the engine. Copy them to the parameters without a gesture.
// The next sync is a full resync, so it does not press the effect buttons in ROM mode.
void OpenAmPss680Processor::publishVoiceEffects() {
    syncingParams_.store(true, std::memory_order_release);
    const auto pod = snapPodBuf_.read();
    effectiveValsInit_.store(false, std::memory_order_release);
    setParamSynced(apvts_, "fx_vibrato", pod.standaloneVibrato);
    setParamSynced(apvts_, "fx_sustain", pod.standaloneSustain);
    syncingParams_.store(false, std::memory_order_release);
}

void OpenAmPss680Processor::syncStandaloneParamsFromApvtsLocked() {
    if (syncingParams_.load(std::memory_order_acquire))
        return;
    const bool first = !effectiveValsInit_.load(std::memory_order_acquire);
    const bool hw = board_.isLoaded();
    pss680::Pss680Board::PanelState hwPanel{};
    pss680::Pss680Board::PanelState auxPanel{};
    bool haveHwPanel = false;
    bool haveAuxPanel = false;

    for (int i = 0; i < pss680::kParamCount; ++i) {
        const auto& sp = pss680::kParamSpecs[static_cast<size_t>(i)];
        const float eff = midiCc_.valueForEntry(ccEntries_[static_cast<size_t>(i)]);
        const bool changed = first || (std::abs(eff - lastEffectiveVals_[static_cast<size_t>(i)]) > 1e-6f);
        if (!changed)
            continue;
        lastEffectiveVals_[static_cast<size_t>(i)] = eff;

        if (sp.group == pss680::ParamGroup::Select) {
            if (!first && sp.id == pss680::ParamId::DrumSet) {
                const int s = std::clamp(int(std::lround(eff)), 0, 3);
                standaloneFm_.setDrumSet(s);
                if (hw)
                    board_.selectDrumSet(s);
            }
            if (!first && sp.id == pss680::ParamId::Style) {
                const int st = std::clamp(int(std::lround(eff)), 0, 99);
                standaloneFm_.setCurrentStyleIndex(st);
                if (hw)
                    board_.selectStyleNumber(st);
            }
            if (!first && sp.id == pss680::ParamId::Voice && midiCc_.assignment("voice") >= 0) {
                const int v = std::clamp(int(std::lround(eff)), 0, 99);
                currentProgram_.store(v, std::memory_order_relaxed);
                activeBankIdx_.store(0, std::memory_order_relaxed);
                activePatchIdx_.store(v, std::memory_order_relaxed);
                if (!presetBanks_.empty() && size_t(v) < presetBanks_[0].presets.size()) {
                    const auto vp = applyLockedParamsToPatch(presetBanks_[0].presets[size_t(v)].patch);
                    standaloneFm_.setVoicePatch(vp, true);
                    standaloneFm_.setCurrentVoiceIndex(v, false, 0);
                    pendingPatch_ = vp;
                    setPatchDisplayNameLocked(presetBanks_[0].presets[size_t(v)].name.c_str());
                    pendingApvtsSync_.store(true, std::memory_order_release);
                }
                if (hw) {
                    romVoiceSendPending_ = false;
                    romVoiceSelectPending_ = v;
                    sendPendingRomVoiceSelectLocked();
                }
            }
            continue;
        }
        if (sp.inVoicePatch) {
            if (!first) {
                standaloneFm_.setParam(sp.id, eff);
                pendingPatch_ = standaloneFm_.activePatch();
                if (hw)
                    romVoiceSendPending_ = true;
            }
            continue;
        }

        standaloneFm_.setParam(sp.id, eff);
        if (sp.id == pss680::ParamId::PitchBendRange) {
            const int pbr = int(std::lround(eff));
            board_.setPitchBendRange(pbr);
            auxBoard_.setPitchBendRange(pbr);
        }
        if (hw && !first) {
            const int fxIdx = fxIndexForParam(sp.id);
            if (fxIdx >= 0) {
                if (!haveHwPanel) {
                    hwPanel = board_.getPanelState();
                    haveHwPanel = true;
                }
                const bool wantOn = (eff >= 0.5f);
                const bool curOn = ((hwPanel.effectLeds & (1u << fxIdx)) != 0)
                                || (fxIdx == 4 && hwPanel.stereoChorusHw);
                if (wantOn != curOn) {
                    board_.pressEffectButton(fxIdx);
                    if (wantOn) hwPanel.effectLeds |= uint8_t(1u << fxIdx);
                    if (!wantOn) hwPanel.effectLeds &= uint8_t(~(1u << fxIdx));
                    if (fxIdx == 4) hwPanel.stereoChorusHw = wantOn;
                }
                if (auxBoard_.isLoaded()) {
                    if (!haveAuxPanel) {
                        auxPanel = auxBoard_.getPanelState();
                        haveAuxPanel = true;
                    }
                    const bool auxOn = ((auxPanel.effectLeds & (1u << fxIdx)) != 0)
                                    || (fxIdx == 4 && auxPanel.stereoChorusHw);
                    if (wantOn != auxOn) {
                        auxBoard_.pressEffectButton(fxIdx);
                        if (wantOn) auxPanel.effectLeds |= uint8_t(1u << fxIdx);
                        if (!wantOn) auxPanel.effectLeds &= uint8_t(~(1u << fxIdx));
                        if (fxIdx == 4) auxPanel.stereoChorusHw = wantOn;
                        auxSyncSamples_ = auxSyncHoldSamples_;
                    }
                }
            }
        }
    }
    effectiveValsInit_.store(true, std::memory_order_release);
    sendPendingRomVoiceLocked();
}

void OpenAmPss680Processor::parameterChanged(const juce::String& parameterID, float newValue) {
    if (syncingParams_.load(std::memory_order_relaxed))
        return;

    pss680::ParamId id = pss680::ParamId::MasterVolume;
    if (!findParamIdByString(parameterID, id))
        return;

    if (id == pss680::ParamId::MasterVolume) {
        masterVolume_.store(std::clamp(newValue, 0.0f, 1.5f), std::memory_order_relaxed);
        UiCmd c;
        c.type = UiCmd::Type::ApplyParam;
        c.i1 = static_cast<int>(id);
        c.f1 = newValue;
        enqueueCmd(c);
        if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
            standaloneFm_.setParam(id, newValue);
            publishSnapshotLocked();
        }
        return;
    }
    if (id == pss680::ParamId::Voice) {
        uiSelectVoice(int(std::lround(newValue)));
        return;
    }
    if (id == pss680::ParamId::Style) {
        uiSelectStyle(int(std::lround(newValue)));
        return;
    }
    if (id == pss680::ParamId::DrumSet) {
        uiSelectDrumSet(int(std::lround(newValue)));
        return;
    }

    UiCmd c;
    c.type = UiCmd::Type::ApplyParam;
    c.i1 = static_cast<int>(id);
    c.f1 = newValue;
    enqueueCmd(c);

    // Mirror immediately into snapshot when lock is uncontended so UI stays synced when DAW is paused.
    // ROM SysEx delivery runs unconditionally in drainUiCommandsLocked() so edits never drop on lock contention.
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        standaloneFm_.setParam(id, newValue);
        if (id == pss680::ParamId::PitchBendRange) {
            const int pbr = int(std::lround(newValue));
            board_.setPitchBendRange(pbr);
            auxBoard_.setPitchBendRange(pbr);
        }
        pendingPatch_ = standaloneFm_.activePatch();
        publishSnapshotLocked();
    }
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAmPss680Processor::setStatusTextLocked(const char* text) noexcept {
    copyCString(statusTextBuf_, text);
}

void OpenAmPss680Processor::setPatchDisplayNameLocked(const char* text) noexcept {
    copyCString(patchDisplayNameBuf_, text);
}

void OpenAmPss680Processor::publishSnapshotLocked() {
    UiSnapshotPod pod;
    pod.romsLoaded = board_.isLoaded();
    pod.pitchBend = pitchBendAtomic_.load(std::memory_order_relaxed);
    pod.modWheel = modWheelAtomic_.load(std::memory_order_relaxed);
    pod.masterVolume = midiCc_.valueForEntry(ccMasterVolume_);
    pod.limiterGrDb = safetyLimiter_.gainReductionDb();
    pod.clipped = safetyLimiter_.clipped();
    pod.cpuLoadPct = lastCpuPct_;
    pod.activeEditBank = activeEditBank_.load(std::memory_order_relaxed);
    pod.activeBankIdx = activeBankIdx_.load(std::memory_order_relaxed);
    pod.activePatchIdx = activePatchIdx_.load(std::memory_order_relaxed);
    pod.standalonePatch = standaloneFm_.activePatch();
    pod.standaloneVibrato = standaloneFm_.getParam(pss680::ParamId::FxVibrato);
    pod.standaloneSustain = standaloneFm_.getParam(pss680::ParamId::FxSustain);
    copyCString(pod.patchDisplayName, patchDisplayNameBuf_);
    copyCString(pod.statusText, statusTextBuf_);
    pod.padGlow = padGlow_;

    const auto st = pod.romsLoaded ? board_.getPanelState() : standaloneFm_.getPanelState();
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
    if (pod.romsLoaded && auxBoard_.isLoaded()) {
        pod.activeFmVoices |= (uint32_t(auxBoard_.opu().activeVoiceMask()) << 12);
        for (int i = 0; i < pss680::Ym3420Opu::kNumVoices; ++i)
            pod.fmVoiceLevels[static_cast<size_t>(12 + i)] = auxBoard_.opu().voiceLevel(i);
        pod.peakL = std::max(pod.peakL, auxPeakL_);
        pod.peakR = std::max(pod.peakR, auxPeakR_);
    }
    pod.activeVoiceBytes = st.activeVoiceBytes;

    for (size_t i = 0; i < 61; ++i)
        pod.keysDown[i] = uiKeysDown_[i] || midiKeysDown_[i];
    for (int i = 0; i < 128; ++i) {
        const int idx = (scopeWriteIdx_ + i) & 127;
        pod.scopeL[size_t(i)] = scopeL_[size_t(idx)];
        pod.scopeR[size_t(i)] = scopeR_[size_t(idx)];
    }
    snapPodBuf_.publish(pod);
}

bool OpenAmPss680Processor::tryLoadRomsFromZip(const juce::File& zipFile) {
    if (!zipFile.existsAsFile())
        return false;
    juce::ZipFile zip(zipFile);
    if (zip.getNumEntries() == 0)
        return false;

    std::vector<uint8_t> prog;
    std::vector<uint8_t> wave;
    size_t totalRead = 0;
    for (int i = 0; i < zip.getNumEntries(); ++i) {
        const auto* entry = zip.getEntry(i);
        if (!entry)
            continue;
        const juce::String name = entry->filename.toLowerCase();
        const bool isProg = name.contains("xe416d00") || name.contains("prog.bin");
        const bool isWave = name.contains("xe405b00") || name.contains("wave.bin");
        if (!isProg && !isWave)
            continue;

        std::unique_ptr<juce::InputStream> stream(zip.createStreamForEntry(i));
        if (!stream)
            continue;
        juce::MemoryBlock mb;
        stream->readIntoMemoryBlock(mb);
        totalRead += mb.getSize();
        if (totalRead > kMaxZipUncompressedBytes)
            return false;
        if (isProg && mb.getSize() >= 0x10000) {
            prog.resize(mb.getSize());
            std::memcpy(prog.data(), mb.getData(), mb.getSize());
        }
        if (isWave && mb.getSize() >= 0x1000) {
            wave.resize(mb.getSize());
            std::memcpy(wave.data(), mb.getData(), mb.getSize());
        }
    }
    if (prog.empty() || wave.empty())
        return false;

    const std::string sha = suite::sha256Hex(prog.data(), prog.size());
    const uint32_t crc = suite::crc32(prog.data(), prog.size());

    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.loadRoms(prog, wave))
        return false;
    auxBoard_.loadRoms(prog, wave);
    board_.prepare(sampleRate_);
    auxBoard_.prepare(sampleRate_);
    midiOut_.reset();
    board_.bootUntilReady();
    auxBoard_.bootUntilReady();
    resetRomPolyTrackingLocked();
    if (auto* pbRaw = apvts_.getRawParameterValue("pitch_bend_range")) {
        const int pbr = int(std::lround(pbRaw->load()));
        board_.setPitchBendRange(pbr);
        auxBoard_.setPitchBendRange(pbr);
    }
    // Seed User Banks 1..5 in hardware SRAM with our curated banks.
    for (int b = 0; b < 5; ++b) {
        const auto v32 = standaloneFm_.userBank(b).voice32();
        board_.writeCustomVoiceSram(b, v32);
        auxBoard_.writeCustomVoiceSram(b, v32);
    }
    if (activeBankIdx_.load(std::memory_order_relaxed) != 0) {
        board_.selectCustomVoiceBank(1);
        auxBoard_.selectCustomVoiceBank(1);
        auxSyncSamples_ = auxSyncHoldSamples_;
    }
    loadedRomPath_ = zipFile.getFullPathName();
    loadedRomSha256_ = sha;
    loadedRomCrc32_ = crc;
    const auto msg = "Hardware ROMs loaded: " + zipFile.getFileName().toStdString();
    setStatusTextLocked(msg.c_str());
    publishSnapshotLocked();
    lastSession_.markDirty();
    return true;
}

bool OpenAmPss680Processor::loadRomsFromFolderOrZip(const juce::File& fileOrDir) {
    if (!fileOrDir.exists())
        return false;
    if (fileOrDir.isDirectory()) {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.loadRomsFromDir(fileOrDir.getFullPathName().toStdString()))
            return false;
        auxBoard_.loadRomsFromDir(fileOrDir.getFullPathName().toStdString());
        board_.prepare(sampleRate_);
        auxBoard_.prepare(sampleRate_);
        midiOut_.reset();
        board_.bootUntilReady();
        auxBoard_.bootUntilReady();
        resetRomPolyTrackingLocked();
        for (int b = 0; b < 5; ++b) {
            const auto v32 = standaloneFm_.userBank(b).voice32();
            board_.writeCustomVoiceSram(b, v32);
            auxBoard_.writeCustomVoiceSram(b, v32);
        }
        loadedRomPath_ = fileOrDir.getFullPathName();
        std::vector<uint8_t> hdr(pss680::Pss680Board::kProgRomSize);
        for (size_t i = 0; i < hdr.size(); ++i)
            hdr[i] = board_.readProgRom(i);
        loadedRomSha256_ = suite::sha256Hex(hdr.data(), hdr.size());
        loadedRomCrc32_ = suite::crc32(hdr.data(), hdr.size());
        const auto msg = "Hardware ROMs loaded: " + fileOrDir.getFileName().toStdString();
        setStatusTextLocked(msg.c_str());
        publishSnapshotLocked();
        lastSession_.markDirty();
        return true;
    }
    if (fileOrDir.hasFileExtension(".zip"))
        return tryLoadRomsFromZip(fileOrDir);
    if (fileOrDir.hasFileExtension(".bin;.rom"))
        return loadRomsFromFolderOrZip(fileOrDir.getParentDirectory());
    return false;
}

void OpenAmPss680Processor::autoDiscoverRoms() {
    const bool skipAutoRom = juce::SystemStats::getEnvironmentVariable("OPENAM_PSS680_NOROM", {}) == "1";
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    const auto exeDir = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
    const auto docsDir = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    const auto homeDir = juce::File::getSpecialLocation(juce::File::userHomeDirectory);

    const std::vector<juce::File> searchDirs = {
        cwd.getChildFile("roms"),
        cwd,
        exeDir.getChildFile("roms"),
        exeDir.getParentDirectory().getChildFile("roms"),
        exeDir.getParentDirectory().getParentDirectory().getChildFile("roms"),
        exeDir.getParentDirectory().getParentDirectory().getParentDirectory().getChildFile("roms"),
        docsDir.getChildFile("OpenAM-PSS680").getChildFile("roms"),
        homeDir.getChildFile("Development").getChildFile("OpenAM-PSS680").getChildFile("roms"),
    };

    for (const auto& dir : searchDirs) {
        if (skipAutoRom)
            break;
        if (dir.isDirectory() && loadRomsFromFolderOrZip(dir))
            return;
    }

    juce::Array<juce::File> dlZips;
    if (!skipAutoRom)
        homeDir.getChildFile("Downloads").findChildFiles(dlZips, juce::File::findFiles, false, "*pss680*.zip");
    for (const auto& zip : dlZips) {
        if (tryLoadRomsFromZip(zip))
            return;
    }

    std::lock_guard<std::mutex> lock(boardMutex_);
    setStatusTextLocked("Standalone FM Mode (259 Open-Web Presets) - Load XE416D00+XE405B00 ROMs for full hardware");
    publishSnapshotLocked();
}

void OpenAmPss680Processor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    int latency = 0;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        sampleRate_ = (sampleRate > 8000.0) ? sampleRate : 48000.0;
        const size_t scratchLen = static_cast<size_t>(std::clamp(samplesPerBlock, 4096, 65536));
        monoScratchR_.assign(scratchLen, 0.0f);
        auxScratchL_.assign(scratchLen, 0.0f);
        auxScratchR_.assign(scratchLen, 0.0f);
        board_.prepare(sampleRate_);
        auxBoard_.prepare(sampleRate_);
        auxSyncHoldSamples_ = std::max(1, int(std::lround(sampleRate_ * 0.08)));
        auxTailHoldSamples_ = std::max(1, int(std::lround(sampleRate_ * 0.05)));
        standaloneFm_.prepare(sampleRate_);
        masterGainRamp_.prepare(sampleRate_);
        safetyLimiter_.prepare(sampleRate_);
        fmAuxDelay_.reset();
        drAuxDelay_.reset();
        auxLookaheadActive_ = false;
        const auto mode = suite::SafetyLimiter::effectiveMode(extSettings_.rt.limiterMode, extSettings_.rt.zeroLatencyMode);
        safetyLimiter_.setMode(mode);
        latency = suite::SafetyLimiter::latencyForMode(mode);
        midiOut_.reset();
        midiClockPhase_ = 0.0;
        hostWasPlaying_ = false;
    }
    setLatencySamples(latency);
}

void OpenAmPss680Processor::releaseResources() {}

void OpenAmPss680Processor::reset() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    sendAllTrackedNoteOffsLocked();
    masterGainRamp_.snap();
    midiOut_.reset();
}

// JUCE ignores MIDI while the host bypasses the plugin, so release every note
// once at the start of a bypass. The firmware plays the note-offs on resume.
void OpenAmPss680Processor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    buffer.clear();
    if (notesReleasedForBypass_)
        return;
    std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock);
    if (!lock.owns_lock())
        return;
    deferredMidi_.clear();
    sendAllTrackedNoteOffsLocked();
    notesReleasedForBypass_ = true;
}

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

void OpenAmPss680Processor::resetRomPolyTrackingLocked() noexcept {
    heldMidiBoard_.fill(-1);
    romHeldCount_ = { 0, 0 };
    romSustainedCount_ = { 0, 0 };
    romSustainDown_ = false;
    romCcPortamento_ = false;
    auxSyncSamples_ = 0;
    auxTailSamples_ = 0;
    auxPeakL_ = 0.0f;
    auxPeakR_ = 0.0f;
}

void OpenAmPss680Processor::sendAllTrackedNoteOffsLocked() {
    for (int n = 0; n < 128; ++n) {
        const int8_t mapped = heldMidiMappedPitch_[static_cast<size_t>(n)];
        if (mapped < 0)
            continue;
        const uint8_t ch = heldMidiChan_[static_cast<size_t>(n)] & 0x0Fu;
        const uint8_t offMsg[3] = { uint8_t(0x80u | ch), uint8_t(mapped), 0u };
        const int8_t owner = heldMidiBoard_[static_cast<size_t>(n)];
        if (owner == 1)
            auxBoard_.sendMidiMessage(offMsg, 3);
        if (owner != 1)
            board_.sendMidiMessage(offMsg, 3);
        standaloneFm_.noteOff(int(mapped));
        heldMidiMappedPitch_[static_cast<size_t>(n)] = -1;
        heldMidiBoard_[static_cast<size_t>(n)] = -1;
    }
    for (int k = 0; k < 61; ++k) {
        if (!uiKeysDown_[static_cast<size_t>(k)])
            continue;
        board_.setKeyboardKey(k, false);
        standaloneFm_.noteOff(36 + k);
    }
    uiKeysDown_.fill(false);
    midiKeysDown_.fill(false);
    board_.allVoicesOff();
    auxBoard_.allVoicesOff();
    resetRomPolyTrackingLocked();
    standaloneFm_.allNotesOff(true);
    safetyLimiter_.reset();
    fmAuxDelay_.reset();
    drAuxDelay_.reset();
    auxLookaheadActive_ = false;
}

void OpenAmPss680Processor::drainUiCommandsLocked() {
    uint8_t sxByte = 0;
    bool sentSysex = false;
    while (sysexTxFifo_.pop(sxByte)) {
        board_.sendMidiByte(sxByte);
        auxBoard_.sendMidiByte(sxByte);
        sentSysex = true;
    }
    if (sentSysex && auxBoard_.isLoaded())
        auxSyncSamples_ = auxSyncHoldSamples_;

    UiCmd c;
    while (uiCmdFifo_.pop(c)) {
        switch (c.type) {
            case UiCmd::Type::SelectVoice: {
                const int v = std::clamp(c.i1, 0, 99);
                if (!presetBanks_.empty() && size_t(v) < presetBanks_[0].presets.size()) {
                    const auto vp = applyLockedParamsToPatch(presetBanks_[0].presets[size_t(v)].patch);
                    standaloneFm_.setVoicePatch(vp, true);
                    standaloneFm_.setCurrentVoiceIndex(v, false, 0);
                    setPatchDisplayNameLocked(presetBanks_[0].presets[size_t(v)].name.c_str());
                }
                if (board_.isLoaded()) {
                    const bool viaPanel = hwChannelFilterTouched_.load(std::memory_order_relaxed);
                    if (viaPanel) {
                        board_.selectVoiceViaPanel(v);
                        auxBoard_.selectVoiceViaPanel(v);
                    }
                    if (!viaPanel) {
                        board_.selectVoiceNumber(v);
                        auxBoard_.selectVoiceNumber(v);
                    }
                    auxSyncSamples_ = auxSyncHoldSamples_;
                }
                break;
            }
            case UiCmd::Type::SelectStyle:
                standaloneFm_.setCurrentStyleIndex(c.i1);
                if (board_.isLoaded())
                    board_.selectStyleNumber(c.i1);
                break;
            case UiCmd::Type::SelectCustomBank: {
                const int slot = std::clamp(c.i1 - 1, 0, 4);
                activeEditBank_.store(slot, std::memory_order_relaxed);
                const auto vp = applyLockedParamsToPatch(standaloneFm_.userBank(slot));
                standaloneFm_.setVoicePatch(vp, false);
                standaloneFm_.setCurrentVoiceIndex(0, true, slot);
                if (board_.isLoaded()) {
                    board_.selectCustomVoiceBank(c.i1);
                    auxBoard_.selectCustomVoiceBank(c.i1);
                    auxSyncSamples_ = auxSyncHoldSamples_;
                }
                break;
            }
            case UiCmd::Type::StoreToBank: {
                const int slot = std::clamp(c.i1 - 1, 0, 4);
                activeEditBank_.store(slot, std::memory_order_relaxed);
                standaloneFm_.setUserBank(slot, standaloneFm_.activePatch());
                if (presetBanks_.size() > 4 && size_t(slot) < presetBanks_[4].presets.size())
                    presetBanks_[4].presets[size_t(slot)].patch = standaloneFm_.activePatch();
                if (board_.isLoaded()) {
                    board_.pressStoreToBank(c.i1);
                    auxBoard_.pressStoreToBank(c.i1);
                    auxSyncSamples_ = auxSyncHoldSamples_;
                }
                setStatusTextLocked("Stored active FM voice to User Bank");
                break;
            }
            case UiCmd::Type::VoiceMode:
                standaloneFm_.setVoiceSelectMode(true);
                if (board_.isLoaded()) {
                    board_.pressVoiceMode();
                    auxBoard_.pressVoiceMode();
                    auxSyncSamples_ = auxSyncHoldSamples_;
                }
                break;
            case UiCmd::Type::StyleMode:
                standaloneFm_.setVoiceSelectMode(false);
                if (board_.isLoaded())
                    board_.pressStyleMode();
                break;
            case UiCmd::Type::KeypadDigit: {
                if (board_.isLoaded()) {
                    const bool inVoiceMode = (board_.readSram(0x25B8) != 0);
                    board_.pressKeypadDigit(c.i1);
                    if (inVoiceMode) {
                        auxBoard_.pressKeypadDigit(c.i1);
                        auxSyncSamples_ = auxSyncHoldSamples_;
                    }
                    break;
                }
                int completed = 0;
                bool isVoice = true;
                if (standaloneFm_.pressKeypadDigit(c.i1, completed, isVoice)) {
                    if (isVoice && !presetBanks_.empty() && size_t(completed) < presetBanks_[0].presets.size()) {
                        const auto vp = applyLockedParamsToPatch(presetBanks_[0].presets[size_t(completed)].patch);
                        standaloneFm_.setVoicePatch(vp, true);
                        standaloneFm_.setCurrentVoiceIndex(completed, false, 0);
                        pendingPatch_ = vp;
                        currentProgram_.store(completed, std::memory_order_relaxed);
                        activeBankIdx_.store(0, std::memory_order_relaxed);
                        activePatchIdx_.store(completed, std::memory_order_relaxed);
                        setPatchDisplayNameLocked(presetBanks_[0].presets[size_t(completed)].name.c_str());
                        pendingApvtsSync_.store(true, std::memory_order_release);
                    }
                }
                break;
            }
            case UiCmd::Type::Effect:
                standaloneFm_.toggleEffect(c.i1);
                if (board_.isLoaded()) {
                    board_.pressEffectButton(c.i1);
                    auxBoard_.pressEffectButton(c.i1);
                    auxSyncSamples_ = auxSyncHoldSamples_;
                }
                break;
            case UiCmd::Type::DrumPad:
                if (c.i1 >= 0 && c.i1 < 8) {
                    padGlow_[size_t(c.i1)] = 1.0f;
                    const int setIdx = int(standaloneFm_.getParam(pss680::ParamId::DrumSet));
                    standaloneFm_.triggerDrumPad(setIdx, c.i1, c.f1 > 0.0f ? c.f1 : 0.85f);
                    if (board_.isLoaded())
                        board_.pressDrumPad(c.i1);
                }
                break;
            case UiCmd::Type::DrumSet:
                standaloneFm_.setDrumSet(c.i1);
                if (board_.isLoaded())
                    board_.selectDrumSet(c.i1);
                break;
            case UiCmd::Type::StartStop:
                if (board_.isLoaded()) board_.pressStartStop();
                break;
            case UiCmd::Type::SynchroStart:
                if (board_.isLoaded()) board_.pressSynchroStart();
                break;
            case UiCmd::Type::SynchroBreak:
                if (board_.isLoaded()) board_.pressSynchroBreak();
                break;
            case UiCmd::Type::FillIn:
                if (board_.isLoaded()) board_.pressFillIn(c.i1);
                break;
            case UiCmd::Type::Demo:
                if (board_.isLoaded()) board_.pressDemoButton();
                break;
            case UiCmd::Type::AccompMode:
                standaloneFm_.setAccompMode(c.i1);
                if (board_.isLoaded()) board_.pressAccompMode(c.i1);
                break;
            case UiCmd::Type::OrchMute:
                if (!c.standaloneApplied)
                    standaloneFm_.toggleOrchMute(c.i1);
                if (board_.isLoaded()) board_.pressOrchMute(c.i1);
                break;
            case UiCmd::Type::SynthBtn:
                if (!c.standaloneApplied)
                    standaloneFm_.pressSynthButton(c.i1);
                if (board_.isLoaded()) {
                    board_.pressSynthButton(c.i1);
                    auxBoard_.pressSynthButton(c.i1);
                    auxSyncSamples_ = auxSyncHoldSamples_;
                }
                break;
            case UiCmd::Type::FuncBtn:
                if (c.i1 == 5)
                    hwChannelFilterTouched_.store(true, std::memory_order_relaxed);
                if (!c.standaloneApplied)
                    standaloneFm_.pressFuncButton(c.i1);
                if (board_.isLoaded()) {
                    board_.pressFuncButton(c.i1);
                    // Mirror pitch/level/MIDI-mode functions (1..5), never Tempo (0) or Bulk Dump (6).
                    if (c.i1 >= 1 && c.i1 <= 5) {
                        auxBoard_.pressFuncButton(c.i1);
                        auxSyncSamples_ = auxSyncHoldSamples_;
                    }
                }
                break;
            case UiCmd::Type::ValueStep:
                if (!c.standaloneApplied) {
                    standaloneFm_.stepValue(c.i1);
                    if (standaloneFm_.consumePendingBulkDump() && !board_.isLoaded()) {
                        std::array<pss680::VoicePatch, 5> banks{};
                        for (int b = 0; b < 5; ++b)
                            banks[size_t(b)] = standaloneFm_.userBank(b);
                        const auto dump = pss680::sysex::buildSyntheticBulkDump(banks);
                        for (uint8_t b : dump)
                            (void)standaloneMidiOutFifo_.push(b);
                        setStatusTextLocked("Queued 12-frame PSS-680 Bulk Dump");
                    }
                }
                if (board_.isLoaded()) {
                    const uint8_t syn = board_.readSram(0x2587);
                    board_.pressValueStep(c.i1);
                    if (syn != 9 && syn != 15) {
                        auxBoard_.pressValueStep(c.i1);
                        auxSyncSamples_ = auxSyncHoldSamples_;
                    }
                }
                break;
            case UiCmd::Type::PitchBend:
                pitchBendUi_ = std::clamp(c.f1, -1.0f, 1.0f);
                pitchBendAtomic_.store(pitchBendUi_, std::memory_order_relaxed);
                standaloneFm_.setPitchBend(pitchBendUi_);
                board_.setPitchBendNormalized(pitchBendUi_);
                auxBoard_.setPitchBendNormalized(pitchBendUi_);
                break;
            case UiCmd::Type::ModWheel: {
                modWheelUi_ = std::clamp(c.f1, 0.0f, 1.0f);
                modWheelAtomic_.store(modWheelUi_, std::memory_order_relaxed);
                standaloneFm_.setModWheel(modWheelUi_);
                if (board_.isLoaded()) {
                    const uint8_t cc1[3] = { 0xB0u, 1u, uint8_t(std::lround(modWheelUi_ * 127.0f)) };
                    board_.sendMidiMessage(cc1, 3);
                    auxBoard_.sendMidiMessage(cc1, 3);
                    auxSyncSamples_ = auxSyncHoldSamples_;
                }
                break;
            }
            case UiCmd::Type::KeyState:
                if (c.i1 >= 0 && c.i1 <= 60) {
                    const bool down = (c.i2 != 0);
                    uiKeysDown_[size_t(c.i1)] = down;
                    if (board_.isLoaded())
                        board_.setKeyboardKey(c.i1, down);
                    if (!board_.isLoaded()) {
                        const int vel = std::clamp(int(std::lround(c.f1)), 1, 127);
                        if (down) standaloneFm_.noteOn(36 + c.i1, vel);
                        if (!down) standaloneFm_.noteOff(36 + c.i1);
                    }
                }
                break;
            case UiCmd::Type::ClearAllKeys:
                sendAllTrackedNoteOffsLocked();
                break;
            case UiCmd::Type::Reboot:
                sendAllTrackedNoteOffsLocked();
                padGlow_.fill(0.0f);
                standaloneFm_.reset();
                if (board_.isLoaded()) {
                    board_.reset(c.i1 != 0);
                    auxBoard_.reset(c.i1 != 0);
                    midiOut_.reset();
                    board_.bootUntilReady();
                    auxBoard_.bootUntilReady();
                    resetRomPolyTrackingLocked();
                    setStatusTextLocked(c.i1 != 0 ? "Cold hardware reset (TC5565 SRAM cleared)"
                                                  : "Hardware warm reset complete");
                }
                break;
            case UiCmd::Type::BulkDump:
                if (board_.isLoaded()) {
                    board_.triggerBulkDump();
                    setStatusTextLocked("Triggered MIDI SysEx Bulk Dump -> MIDI OUT");
                }
                if (!board_.isLoaded()) {
                    std::array<pss680::VoicePatch, 5> banks{};
                    for (int b = 0; b < 5; ++b)
                        banks[size_t(b)] = standaloneFm_.userBank(b);
                    const auto dump = pss680::sysex::buildSyntheticBulkDump(banks);
                    for (uint8_t b : dump)
                        (void)standaloneMidiOutFifo_.push(b);
                    setStatusTextLocked("Queued 12-frame PSS-680 Bulk Dump");
                }
                break;
            case UiCmd::Type::ApplyVoicePatch:
                standaloneFm_.setVoicePatch(pendingPatch_, false);
                break;
            case UiCmd::Type::ApplyParam: {
                const auto pid = static_cast<pss680::ParamId>(c.i1);
                standaloneFm_.setParam(pid, c.f1);
                if (pid == pss680::ParamId::PitchBendRange) {
                    const int pbr = int(std::lround(c.f1));
                    board_.setPitchBendRange(pbr);
                    auxBoard_.setPitchBendRange(pbr);
                }
                const size_t idx = static_cast<size_t>(c.i1);
                if (idx < lastEffectiveVals_.size())
                    lastEffectiveVals_[idx] = c.f1;
                if (board_.isLoaded()) {
                    if (pss680::paramSpec(pid).inVoicePatch) {
                        pendingPatch_ = standaloneFm_.activePatch();
                        romVoiceSendPending_ = true;
                        break;
                    }
                    const int fxIdx = fxIndexForParam(pid);
                    if (fxIdx >= 0) {
                        const auto st = board_.getPanelState();
                        const bool wantOn = (c.f1 >= 0.5f);
                        const bool curOn = ((st.effectLeds & (1u << fxIdx)) != 0)
                                        || (fxIdx == 4 && st.stereoChorusHw);
                        if (wantOn != curOn)
                            board_.pressEffectButton(fxIdx);
                        if (auxBoard_.isLoaded()) {
                            const auto auxSt = auxBoard_.getPanelState();
                            const bool auxOn = ((auxSt.effectLeds & (1u << fxIdx)) != 0)
                                            || (fxIdx == 4 && auxSt.stereoChorusHw);
                            if (wantOn != auxOn) {
                                auxBoard_.pressEffectButton(fxIdx);
                                auxSyncSamples_ = auxSyncHoldSamples_;
                            }
                        }
                    }
                }
                break;
            }
        }
    }
    sendPendingRomVoiceLocked();
}

// The firmware loads a voice more slowly than automation can select one.
// So send only the latest selection, after the firmware shows the previous one.
void OpenAmPss680Processor::sendPendingRomVoiceSelectLocked() {
    if (romVoiceSelectPending_ < 0 || romVoiceSelectWaitSamples_ > 0 || !board_.isLoaded())
        return;
    romVoiceSelectSent_ = romVoiceSelectPending_;
    romVoiceSelectPending_ = -1;
    romVoiceSelectWaitSamples_ = kRomVoiceSelectWaitSamples;
    const bool viaPanel = hwChannelFilterTouched_.load(std::memory_order_relaxed);
    if (viaPanel) {
        board_.selectVoiceViaPanel(romVoiceSelectSent_);
        auxBoard_.selectVoiceViaPanel(romVoiceSelectSent_);
    }
    if (!viaPanel) {
        board_.selectVoiceNumber(romVoiceSelectSent_);
        auxBoard_.selectVoiceNumber(romVoiceSelectSent_);
    }
    auxSyncSamples_ = auxSyncHoldSamples_;
}

// Automation can send dumps faster than the firmware reads them. A dump that arrives while the firmware
// stores the previous one can leave a wrong voice playing. So send only the latest edit, after the store.
// A voice selection cancels a waiting edit.
void OpenAmPss680Processor::sendPendingRomVoiceLocked() {
    if (!romVoiceSendPending_ || romVoiceDumpWaitSamples_ > 0 || !board_.isLoaded() || !board_.isInputIdle())
        return;
    romVoiceSendPending_ = false;
    const int bank = std::clamp(activeEditBank_.load(std::memory_order_relaxed), 0, 4);
    romVoiceDumpBytes_ = standaloneFm_.activePatch().voice32();
    romVoiceDumpBank_ = bank;
    romVoiceDumpWaitSamples_ = kRomDumpWaitSamples;
    const auto syx = pss680::Pss680Board::buildVoiceSysEx(bank, romVoiceDumpBytes_);
    board_.sendMidiMessage(syx.data(), syx.size());
    auxBoard_.sendMidiMessage(syx.data(), syx.size());
    const auto st = board_.getPanelState();
    if (st.currentVoice < 250 || st.currentVoice > 254)
        board_.selectCustomVoiceBank(bank + 1);
    const uint8_t auxVoice = auxBoard_.readSram(0x2585);
    if (auxVoice < 250 || auxVoice > 254)
        auxBoard_.selectCustomVoiceBank(bank + 1);
    auxSyncSamples_ = auxSyncHoldSamples_;
}

void OpenAmPss680Processor::emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing) {
    if (playing && !hostWasPlaying_) {
        board_.sendMidiByte(0xFA);
        midiClockPhase_ = 0.0;
    }
    if (!playing && hostWasPlaying_)
        board_.sendMidiByte(0xFC);
    hostWasPlaying_ = playing;
    if (!playing)
        return;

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
    while (board_.popMidiOutByte(b))
        midiOut_.pushByte(b, 0, outMidi);
}

void OpenAmPss680Processor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    const auto t0 = std::chrono::steady_clock::now();

    const int numSamples = buffer.getNumSamples();
    buffer.clear();
    if (numSamples <= 0 || buffer.getNumChannels() <= 0) {
        // A VST3 host can send MIDI in a zero-sample call.
        for (const auto metadata : midiMessages)
            deferredMidi_.addEvent(metadata.data, metadata.numBytes, 0);
        midiMessages.clear();
        return;
    }

    // Clear incoming MIDI on try_to_lock miss after bounded pause-spin so incoming notes never echo to MIDI OUT.
    // Keep the events for the next block so a note-off is never lost.
    std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock);
    int retry = 0;
    while (!lock.owns_lock() && retry < 8) {
        int spin = 0;
        while (spin < 64) {
#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)
            _mm_pause();
#elif defined(__aarch64__)
            __asm__ __volatile__("yield" ::: "memory");
#endif
            ++spin;
        }
        (void)lock.try_lock();
        ++retry;
    }
    if (!lock.owns_lock()) {
        for (const auto metadata : midiMessages)
            deferredMidi_.addEvent(metadata.data, metadata.numBytes, 0);
        midiMessages.clear();
        return;
    }
    if (!deferredMidi_.isEmpty()) {
        deferredMidi_.addEvents(midiMessages, 0, -1, 0);
        midiMessages.swapWith(deferredMidi_);
        deferredMidi_.clear();
    }
    notesReleasedForBypass_ = false;

    const auto rt = rtSettings_.read();
    board_.setTurboMidi(rt.turboMidi);
    auxBoard_.setTurboMidi(rt.turboMidi);
    syncStandaloneParamsFromApvtsLocked();
    drainUiCommandsLocked();

    const bool useHardwareRoms = board_.isLoaded();
    const float fmMixLvl = standaloneFm_.getParam(pss680::ParamId::FmLevel);
    board_.setMixLevels(fmMixLvl, standaloneFm_.getParam(pss680::ParamId::DrumLevel));
    auxBoard_.setMixLevels(fmMixLvl, 0.0f);
    if (useHardwareRoms && rt.sendDawMidiClock) {
        double hostBpm = 120.0;
        bool hostPlaying = false;
        if (auto* ph = getPlayHead()) {
            if (const auto pos = ph->getPosition()) {
                if (const auto bpm = pos->getBpm())
                    hostBpm = *bpm;
                hostPlaying = pos->getIsPlaying();
            }
        }
        emitMidiClockIfNeededLocked(numSamples, hostBpm, hostPlaying);
    }

    // Bounds-check bus pointers directly against buffer.getNumChannels() so 1-ch buffers never read OOB.
    const int totalBufCh = buffer.getNumChannels();
    const int bus0Ch = getChannelCountOfBus(false, 0);
    const int mainCh = std::min(totalBufCh, std::max(1, bus0Ch));
    const bool isMonoMain = (mainCh < 2);
    float* outL = buffer.getWritePointer(0);
    float* outR = isMonoMain ? nullptr : buffer.getWritePointer(1);

    float* fmL = nullptr;
    float* fmR = nullptr;
    int chOff = std::max(mainCh, bus0Ch);
    const int bus1Ch = (getBusCount(false) > 1) ? getChannelCountOfBus(false, 1) : 0;
    if (getBusCount(false) > 1 && getBus(false, 1)->isEnabled() && bus1Ch >= 2 && chOff + 2 <= totalBufCh) {
        fmL = buffer.getWritePointer(chOff);
        fmR = buffer.getWritePointer(chOff + 1);
    }
    chOff += bus1Ch;
    float* drL = nullptr;
    float* drR = nullptr;
    const int bus2Ch = (getBusCount(false) > 2) ? getChannelCountOfBus(false, 2) : 0;
    if (getBusCount(false) > 2 && getBus(false, 2)->isEnabled() && bus2Ch >= 2 && chOff + 2 <= totalBufCh) {
        drL = buffer.getWritePointer(chOff);
        drR = buffer.getWritePointer(chOff + 1);
    }

    auto renderRaw = [&](int start, int len, float* rPtr) {
        if (useHardwareRoms) {
            board_.renderAudioMulti(outL + start, rPtr,
                                    fmL ? fmL + start : nullptr, fmR ? fmR + start : nullptr,
                                    drL ? drL + start : nullptr, drR ? drR + start : nullptr, len);
            const bool auxStep = auxBoard_.isLoaded()
                && (romHeldCount_[1] > 0 || romSustainedCount_[1] > 0
                    || auxBoard_.opu().activeVoiceMask() != 0
                    || !auxBoard_.isInputIdle()
                    || auxSyncSamples_ > 0 || auxTailSamples_ > 0);
            if (!auxStep) {
                auxPeakL_ *= 0.88f;
                auxPeakR_ *= 0.88f;
                if (auxPeakL_ < 1.0e-6f) auxPeakL_ = 0.0f;
                if (auxPeakR_ < 1.0e-6f) auxPeakR_ = 0.0f;
                return;
            }
            const int auxCap = static_cast<int>(auxScratchL_.size());
            float chunkPeakL = 0.0f;
            float chunkPeakR = 0.0f;
            int done = 0;
            while (done < len && auxCap > 0) {
                const int chunk = std::min(len - done, auxCap);
                float* aL = auxScratchL_.data();
                float* aR = auxScratchR_.data();
                auxBoard_.renderAudioMulti(aL, aR, nullptr, nullptr, nullptr, nullptr, chunk);
                for (int i = 0; i < chunk; ++i) {
                    const int dst = start + done + i;
                    chunkPeakL = std::max(chunkPeakL, std::abs(aL[i]));
                    chunkPeakR = std::max(chunkPeakR, std::abs(aR[i]));
                    outL[dst] = softLimitMix(outL[dst] + aL[i]);
                    if (rPtr)
                        rPtr[done + i] = softLimitMix(rPtr[done + i] + aR[i]);
                    if (fmL)
                        fmL[dst] = softLimitMix(fmL[dst] + aL[i]);
                    if (fmR)
                        fmR[dst] = softLimitMix(fmR[dst] + aR[i]);
                }
                done += chunk;
            }
            auxPeakL_ = std::max(chunkPeakL, auxPeakL_ * 0.88f);
            auxPeakR_ = std::max(chunkPeakR, auxPeakR_ * 0.88f);
            if (!auxBoard_.isInputIdle())
                auxSyncSamples_ = auxSyncHoldSamples_;
            if (auxBoard_.isInputIdle() && auxSyncSamples_ > 0)
                auxSyncSamples_ = std::max(0, auxSyncSamples_ - len);
            if (auxBoard_.opu().activeVoiceMask() != 0)
                auxTailSamples_ = auxTailHoldSamples_;
            if (auxBoard_.opu().activeVoiceMask() == 0 && auxTailSamples_ > 0)
                auxTailSamples_ = std::max(0, auxTailSamples_ - len);
            return;
        }
        standaloneFm_.renderAudioMulti(outL + start, rPtr,
                                       fmL ? fmL + start : nullptr, fmR ? fmR + start : nullptr,
                                       drL ? drL + start : nullptr, drR ? drR + start : nullptr, len);
    };

    auto renderSegment = [&](int start, int len) {
        if (len <= 0)
            return;
        if (!isMonoMain) {
            renderRaw(start, len, outR + start);
            return;
        }
        const int scratchCap = static_cast<int>(monoScratchR_.size());
        if (scratchCap <= 0) {
            renderRaw(start, len, nullptr);
            return;
        }
        int done = 0;
        while (done < len) {
            const int chunk = std::min(len - done, scratchCap);
            float* scratchR = monoScratchR_.data();
            renderRaw(start + done, chunk, scratchR);
            for (int i = 0; i < chunk; ++i)
                outL[start + done + i] = 0.5f * (outL[start + done + i] + scratchR[i]);
            done += chunk;
        }
    };

    auto handleMidi = [&](const juce::MidiMessage& msg, int sampleOffset) {
        const uint8_t* raw = msg.getRawData();
        const int rawSize = msg.getRawDataSize();
        if (!raw || rawSize <= 0)
            return;
        auto sendToBothBoards = [&](const uint8_t* data, size_t len) {
            board_.sendMidiMessage(data, len);
            if (auxBoard_.isLoaded()) {
                auxBoard_.sendMidiMessage(data, len);
                auxSyncSamples_ = auxSyncHoldSamples_;
            }
        };
        if (msg.isSysEx()) {
            if (useHardwareRoms)
                sendToBothBoards(raw, size_t(rawSize));
            pss680::VoicePatch vp;
            if (pss680::sysex::decode72(raw, size_t(rawSize), vp, true)) {
                const auto lockedVp = applyLockedParamsToPatch(vp);
                standaloneFm_.setVoicePatch(lockedVp, false);
                pendingPatch_ = lockedVp;
                if (vp.slot() < 5) {
                    standaloneFm_.setUserBank(int(vp.slot()), lockedVp);
                    if (presetBanks_.size() > 4 && size_t(vp.slot()) < presetBanks_[4].presets.size())
                        presetBanks_[4].presets[size_t(vp.slot())].patch = lockedVp;
                }
                pendingApvtsSync_.store(true, std::memory_order_release);
            }
            return;
        }
        if (rt.midiChannelFilter > 0 && msg.getChannel() != rt.midiChannelFilter)
            return;

        if (msg.isPitchWheel()) {
            const float norm = std::clamp((float(msg.getPitchWheelValue()) - 8192.0f) / 8192.0f, -1.0f, 1.0f);
            pitchBendUi_ = norm;
            pitchBendAtomic_.store(norm, std::memory_order_relaxed);
            standaloneFm_.setPitchBend(norm);
            if (useHardwareRoms) {
                const bool zeroMode00 = (board_.pitchBendRange() == 0 && board_.readSram(0x3F80) == 0);
                const uint8_t centered[3] = { raw[0], 0x00u, 0x40u };
                sendToBothBoards(zeroMode00 ? centered : raw, zeroMode00 ? 3u : size_t(rawSize));
            }
            return;
        }
        if (msg.isController()) {
            const int cc = msg.getControllerNumber();
            const int val = msg.getControllerValue();
            if (cc == 120 || cc == 123) {
                sendAllTrackedNoteOffsLocked();
                return;
            }
            if (cc == 121) {
                pitchBendUi_ = 0.0f;
                modWheelUi_ = 0.0f;
                pitchBendAtomic_.store(0.0f, std::memory_order_relaxed);
                modWheelAtomic_.store(0.0f, std::memory_order_relaxed);
                standaloneFm_.resetAllControllers();
                board_.setPitchBendNormalized(0.0f);
                auxBoard_.setPitchBendNormalized(0.0f);
                romSustainDown_ = false;
                romSustainedCount_ = { 0, 0 };
                romCcPortamento_ = false;
                midiCc_.clearPerformance();
                if (useHardwareRoms)
                    sendToBothBoards(raw, size_t(rawSize));
                return;
            }
            if (midiCc_.applyCc(cc, val)) {
                syncStandaloneParamsFromApvtsLocked();
                return;
            }
            if (cc == 1) {
                const float norm = float(std::clamp(val, 0, 127)) / 127.0f;
                modWheelUi_ = norm;
                modWheelAtomic_.store(norm, std::memory_order_relaxed);
                standaloneFm_.setModWheel(norm);
                if (useHardwareRoms)
                    sendToBothBoards(raw, size_t(rawSize));
                return;
            }
            if (cc == 64) {
                const int effVal = rt.sustainInverted ? (127 - val) : val;
                const bool down = (effVal >= 64);
                standaloneFm_.setSustainPedal(down);
                if (!down && romSustainDown_)
                    romSustainedCount_ = { 0, 0 };
                romSustainDown_ = down;
                if (useHardwareRoms) {
                    const uint8_t shaped[3] = { raw[0], 64u, uint8_t(effVal) };
                    sendToBothBoards(shaped, 3);
                }
                return;
            }
            if (cc == 65) {
                romCcPortamento_ = (val >= 64);
                standaloneFm_.setPortamentoSwitch(romCcPortamento_);
                if (useHardwareRoms)
                    sendToBothBoards(raw, size_t(rawSize));
                return;
            }
            if (useHardwareRoms)
                sendToBothBoards(raw, size_t(rawSize));
            return;
        }
        if (msg.isProgramChange()) {
            if (rt.ignoreProgramChange)
                return;
            midiCc_.clearPerformance();
            const int pc = std::clamp(msg.getProgramChangeNumber(), 0, 99);
            currentProgram_.store(pc, std::memory_order_relaxed);
            activeBankIdx_.store(0, std::memory_order_relaxed);
            activePatchIdx_.store(pc, std::memory_order_relaxed);
            if (!presetBanks_.empty() && size_t(pc) < presetBanks_[0].presets.size()) {
                const auto vp = applyLockedParamsToPatch(presetBanks_[0].presets[size_t(pc)].patch);
                standaloneFm_.setVoicePatch(vp, true);
                standaloneFm_.setCurrentVoiceIndex(pc, false, 0);
                pendingPatch_ = vp;
                setPatchDisplayNameLocked(presetBanks_[0].presets[size_t(pc)].name.c_str());
                pendingApvtsSync_.store(true, std::memory_order_release);
            }
            romVoiceSendPending_ = false;
            romVoiceSelectPending_ = -1;
            if (useHardwareRoms)
                sendToBothBoards(raw, size_t(rawSize));
            return;
        }
        if (msg.isNoteOn()) {
            const int inNote = std::clamp(msg.getNoteNumber(), 0, 127);
            const int mapped = suite::applyScaleLock(inNote, rt.scaleLockRoot,
                                                     static_cast<suite::ScaleLockType>(rt.scaleLockType));
            const uint8_t vel = static_cast<uint8_t>(suite::shapeVelocity127(msg.getVelocity(), rt.velocityCurve));
            if (heldMidiMappedPitch_[size_t(inNote)] >= 0) {
                const int oldPitch = heldMidiMappedPitch_[size_t(inNote)];
                const int8_t oldOwner = heldMidiBoard_[size_t(inNote)];
                const uint8_t oldCh = heldMidiChan_[size_t(inNote)] & 0x0Fu;
                const uint8_t offOld[3] = { uint8_t(0x80u | oldCh), uint8_t(oldPitch), 0u };
                if (useHardwareRoms) {
                    if (oldOwner == 1) {
                        auxBoard_.sendMidiMessage(offOld, 3);
                        auxSyncSamples_ = auxSyncHoldSamples_;
                        if (romHeldCount_[1] > 0) --romHeldCount_[1];
                    }
                    if (oldOwner != 1) {
                        board_.sendMidiMessage(offOld, 3);
                        if (oldOwner == 0 && oldCh != 15 && romHeldCount_[0] > 0) --romHeldCount_[0];
                    }
                }
                standaloneFm_.noteOff(oldPitch);
            }
            int targetBoard = 0;
            if (useHardwareRoms && auxBoard_.isLoaded()) {
                const bool isDrumCh = (msg.getChannel() == 16);
                const bool isAccompZone = ((hwSeqLeds_ & 0xC0u) != 0) && (mapped <= 54);
                const bool isPorta = ((hwEffectLeds_ & 0x08u) != 0) || romCcPortamento_;
                const int voiceMult = ((hwEffectLeds_ & 0x20u) != 0) ? 2 : 1;
                auto countBits12 = [](uint16_t mask) {
                    int n = 0;
                    for (; mask != 0; mask = uint16_t(mask & (mask - 1)))
                        ++n;
                    return n;
                };
                const int load0 = std::max((romHeldCount_[0] + romSustainedCount_[0]) * voiceMult,
                                           countBits12(board_.opu().activeVoiceMask()));
                const int load1 = std::max((romHeldCount_[1] + romSustainedCount_[1]) * voiceMult,
                                           countBits12(auxBoard_.opu().activeVoiceMask()));
                if (!isDrumCh && !isAccompZone && (!isPorta || load0 >= pss680::Ym3420Opu::kNumVoices) && load1 < load0)
                    targetBoard = 1;
            }
            heldMidiMappedPitch_[size_t(inNote)] = int8_t(mapped);
            heldMidiChan_[size_t(inNote)] = uint8_t((msg.getChannel() - 1) & 0x0F);
            heldMidiBoard_[size_t(inNote)] = int8_t(targetBoard);

            if (useHardwareRoms) {
                const uint8_t shaped[3] = { raw[0], uint8_t(mapped & 0x7F), vel };
                if (targetBoard == 1) {
                    auxBoard_.sendMidiMessage(shaped, 3);
                    auxSyncSamples_ = auxSyncHoldSamples_;
                    ++romHeldCount_[1];
                }
                if (targetBoard == 0) {
                    midiOut_.hostNoteOn(shaped, sampleOffset, sampleRate_);
                    board_.sendMidiMessage(shaped, 3);
                    if (msg.getChannel() != 16)
                        ++romHeldCount_[0];
                }
            }
            if (!useHardwareRoms)
                standaloneFm_.noteOn(mapped, vel);

            const int k = mapped - 36;
            if (k >= 0 && k < 61)
                midiKeysDown_[size_t(k)] = (vel > 0);
            return;
        }
        if (msg.isNoteOff(true)) {
            const int inNote = std::clamp(msg.getNoteNumber(), 0, 127);
            int releasePitch = heldMidiMappedPitch_[size_t(inNote)];
            const int8_t owner = heldMidiBoard_[size_t(inNote)];
            const uint8_t heldCh = heldMidiChan_[size_t(inNote)] & 0x0Fu;
            if (releasePitch < 0)
                releasePitch = inNote;
            heldMidiMappedPitch_[size_t(inNote)] = -1;
            heldMidiBoard_[size_t(inNote)] = -1;

            if (useHardwareRoms) {
                const uint8_t shaped[3] = { raw[0], uint8_t(releasePitch & 0x7F), raw[2] };
                if (owner == 1) {
                    auxBoard_.sendMidiMessage(shaped, 3);
                    auxSyncSamples_ = auxSyncHoldSamples_;
                    if (romHeldCount_[1] > 0) --romHeldCount_[1];
                    if (romSustainDown_) ++romSustainedCount_[1];
                }
                if (owner == 0) {
                    board_.sendMidiMessage(shaped, 3);
                    if (heldCh != 15 && romHeldCount_[0] > 0) --romHeldCount_[0];
                    if (heldCh != 15 && romSustainDown_) ++romSustainedCount_[0];
                }
                if (owner < 0) {
                    board_.sendMidiMessage(shaped, 3);
                    if (auxBoard_.isLoaded() && (auxBoard_.opu().activeVoiceMask() != 0 || romSustainedCount_[1] > 0)) {
                        auxBoard_.sendMidiMessage(shaped, 3);
                        auxSyncSamples_ = auxSyncHoldSamples_;
                    }
                }
            }
            if (!useHardwareRoms)
                standaloneFm_.noteOff(releasePitch);

            const int k = releasePitch - 36;
            if (k >= 0 && k < 61)
                midiKeysDown_[size_t(k)] = false;
            return;
        }
        if (useHardwareRoms) {
            // Mirror channel voice messages (e.g., Aftertouch) only; never send system realtime/clock to auxBoard_.
            if (raw[0] < 0xF0u) {
                sendToBothBoards(raw, size_t(rawSize));
                return;
            }
            board_.sendMidiMessage(raw, size_t(rawSize));
        }
    };

    int pos = 0;
    for (const auto metadata : midiMessages) {
        const int eventSample = std::clamp(metadata.samplePosition, pos, numSamples);
        if (eventSample > pos) {
            renderSegment(pos, eventSample - pos);
            pos = eventSample;
        }
        handleMidi(metadata.getMessage(), eventSample);
    }
    if (pos < numSamples)
        renderSegment(pos, numSamples - pos);

    if (useHardwareRoms) {
        if (romVoiceDumpWaitSamples_ > 0)
            romVoiceDumpWaitSamples_ = board_.readCustomVoice(romVoiceDumpBank_) == romVoiceDumpBytes_
                                           ? 0 : romVoiceDumpWaitSamples_ - numSamples;
        const auto hwSt = board_.getPanelState();
        hwSeqLeds_ = hwSt.seqLeds;
        hwEffectLeds_ = hwSt.effectLeds;
        if (romVoiceSelectWaitSamples_ > 0)
            romVoiceSelectWaitSamples_ = hwSt.currentVoice == romVoiceSelectSent_ ? 0
                                                                                  : romVoiceSelectWaitSamples_ - numSamples;
        sendPendingRomVoiceSelectLocked();
        if (romRestoreSettleSamples_ > 0) {
            lastRomVoice_ = hwSt.currentVoice;
            lastRomVoiceBytes_ = hwSt.activeVoiceBytes;
            romRestoreSettleSamples_ = board_.isInputIdle() ? romRestoreSettleSamples_ - numSamples
                                                            : kRomRestoreSettleSamples;
        }
        if (hwSt.currentVoice != lastRomVoice_ || hwSt.activeVoiceBytes != lastRomVoiceBytes_) {
            const bool voiceChanged = (hwSt.currentVoice != lastRomVoice_);
            lastRomVoice_ = hwSt.currentVoice;
            lastRomVoiceBytes_ = hwSt.activeVoiceBytes;
            // A waiting edit is newer than the firmware voice. While the firmware stores a dump, that User Bank
            // has old and new bytes.
            const bool storingDump = romVoiceDumpWaitSamples_ > 0 && hwSt.currentVoice == 250 + romVoiceDumpBank_;
            if (!romVoiceSendPending_ && !storingDump) {
                pss680::VoicePatch hwVp = standaloneFm_.activePatch();
                hwVp.setVoice32(hwSt.activeVoiceBytes);
                standaloneFm_.setVoicePatch(hwVp, false);
                pendingPatch_ = hwVp;
            }
            if (voiceChanged) {
                if (hwSt.currentVoice < 100 && !presetBanks_.empty()
                    && size_t(hwSt.currentVoice) < presetBanks_[0].presets.size()) {
                    currentProgram_.store(int(hwSt.currentVoice), std::memory_order_relaxed);
                    activeBankIdx_.store(0, std::memory_order_relaxed);
                    activePatchIdx_.store(int(hwSt.currentVoice), std::memory_order_relaxed);
                    setPatchDisplayNameLocked(presetBanks_[0].presets[size_t(hwSt.currentVoice)].name.c_str());
                } else if (hwSt.currentVoice >= 250 && hwSt.currentVoice <= 254) {
                    const int slot = int(hwSt.currentVoice - 250);
                    activeEditBank_.store(slot, std::memory_order_relaxed);
                    if (presetBanks_.size() > 4 && size_t(slot) < presetBanks_[4].presets.size()) {
                        activeBankIdx_.store(4, std::memory_order_relaxed);
                        activePatchIdx_.store(slot, std::memory_order_relaxed);
                        setPatchDisplayNameLocked(presetBanks_[4].presets[size_t(slot)].name.c_str());
                    }
                }
            }
            pendingApvtsSync_.store(true, std::memory_order_release);
        }
    }

    const float gain = midiCc_.valueForEntry(ccMasterVolume_);
    masterVolume_.store(gain, std::memory_order_relaxed);
    const int stride = std::max(1, numSamples / 32);
    for (int i = 0; i < numSamples; ++i) {
        const float g = masterGainRamp_.next(gain);
        outL[i] *= g;
        if (outR)
            outR[i] *= g;
        if ((i % stride) == 0) {
            scopeL_[size_t(scopeWriteIdx_)] = outL[i];
            scopeR_[size_t(scopeWriteIdx_)] = outR ? outR[i] : outL[i];
            scopeWriteIdx_ = (scopeWriteIdx_ + 1) & 127;
        }
    }

    safetyLimiter_.setMasterVolumeDb(rt.masterVolumeDb);
    const auto limMode = suite::SafetyLimiter::effectiveMode(rt.limiterMode, rt.zeroLatencyMode);
    safetyLimiter_.setMode(limMode);
    safetyLimiter_.setCeilingDb(rt.limiterCeilingDb);
    safetyLimiter_.process(outL, outR ? outR : outL, numSamples);

    const bool lookahead = (limMode == suite::SafetyLimiter::Mode::Lookahead);
    if (lookahead) {
        if (!auxLookaheadActive_) {
            fmAuxDelay_.reset();
            drAuxDelay_.reset();
        }
        auto alignAux = [&](AuxDelayLine& delay, float* l, float* r) {
            if (!l || !r) {
                delay.reset();
                return;
            }
            delay.process(l, r, numSamples);
        };
        alignAux(fmAuxDelay_, fmL, fmR);
        alignAux(drAuxDelay_, drL, drR);
    }
    auxLookaheadActive_ = lookahead;

    auto& bridge = suite::StandaloneAudioBridge::instance();
    bridge.mixMetronomeIfEnabled(outL, outR ? outR : outL, numSamples, sampleRate_);
    const float* tapPtrs[2] = { outL, outR ? outR : outL };
    bridge.tapAudioBlock(tapPtrs, 2, numSamples);

    const float decay = std::exp(-float(numSamples) / float(sampleRate_ * 0.14));
    for (float& g : padGlow_) {
        g *= decay;
        if (g < 0.01f)
            g = 0.0f;
    }

    midiMessages.clear();
    if (useHardwareRoms) {
        flushMidiOutLocked(midiMessages);
        midiOut_.endBlock(numSamples);
    }
    if (!useHardwareRoms) {
        uint8_t outByte = 0;
        while (standaloneMidiOutFifo_.pop(outByte))
            midiOut_.pushByte(outByte, 0, midiMessages);
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double blockUs = (static_cast<double>(numSamples) / sampleRate_) * 1e6;
    const double spentUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
    const float instantPct = (blockUs > 1.0)
        ? static_cast<float>(std::clamp(spentUs / blockUs * 100.0, 0.0, 100.0))
        : 0.0f;
    lastCpuPct_ = 0.85f * lastCpuPct_ + 0.15f * instantPct;

    publishSnapshotLocked();
}

juce::AudioProcessorEditor* OpenAmPss680Processor::createEditor() {
    return new OpenAmPss680Editor(*this);
}

void OpenAmPss680Processor::setCurrentProgram(int index) {
    const int v = std::clamp(index, 0, 99);
    uiSelectBankAndPatch(0, v);
}

const juce::String OpenAmPss680Processor::getProgramName(int index) {
    const int v = std::clamp(index, 0, 99);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%02d %s", v, pss680::voiceName(v));
    return buf;
}

std::string OpenAmPss680Processor::bankName(int bankIdx) const {
    if (bankIdx < 0 || bankIdx >= static_cast<int>(presetBanks_.size()))
        return "Factory";
    return presetBanks_[static_cast<size_t>(bankIdx)].name;
}

int OpenAmPss680Processor::bankPatchCount(int bankIdx) const {
    if (bankIdx < 0 || bankIdx >= static_cast<int>(presetBanks_.size()))
        return 0;
    return static_cast<int>(presetBanks_[static_cast<size_t>(bankIdx)].presets.size());
}

std::string OpenAmPss680Processor::bankPatchName(int bankIdx, int patchIdx) const {
    if (bankIdx < 0 || bankIdx >= static_cast<int>(presetBanks_.size()))
        return "00 Synth Brass";
    const auto& vec = presetBanks_[static_cast<size_t>(bankIdx)].presets;
    if (patchIdx < 0 || patchIdx >= static_cast<int>(vec.size()))
        return "Init";
    return vec[static_cast<size_t>(patchIdx)].name;
}

std::string OpenAmPss680Processor::currentPatchDisplayName() const {
    return getUiSnapshot().patchDisplayName;
}

void OpenAmPss680Processor::uiSelectBankAndPatch(int bankIdx, int patchIdx) {
    if (presetBanks_.empty())
        return;
    const int bi = std::clamp(bankIdx, 0, static_cast<int>(presetBanks_.size()) - 1);
    const auto& bank = presetBanks_[static_cast<size_t>(bi)];
    if (bank.presets.empty())
        return;
    const int pi = std::clamp(patchIdx, 0, static_cast<int>(bank.presets.size()) - 1);
    const auto& entry = bank.presets[static_cast<size_t>(pi)];

    activeBankIdx_.store(bi, std::memory_order_relaxed);
    activePatchIdx_.store(pi, std::memory_order_relaxed);

    const auto effectivePatch = applyLockedParamsToPatch(entry.patch);
    syncApvtsFromVoicePatch(effectivePatch, true);

    if (bi == 0) {
        currentProgram_.store(pi, std::memory_order_relaxed);
        syncingParams_.store(true, std::memory_order_relaxed);
        if (!midiCc_.isLocked("voice"))
            setParamSynced(apvts_, "voice", float(pi));
        syncingParams_.store(false, std::memory_order_relaxed);
    }

    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        pendingPatch_ = effectivePatch;
        romVoiceSendPending_ = false;
        romVoiceSelectPending_ = -1;
        standaloneFm_.setVoicePatch(effectivePatch, bi == 0);
        if (bi == 0)
            standaloneFm_.setCurrentVoiceIndex(pi, false, 0);
        if (bi == 4)
            standaloneFm_.setCurrentVoiceIndex(0, true, std::clamp(pi, 0, 4));
        if (bi != 0 && bi != 4)
            standaloneFm_.setCurrentVoiceIndex(std::clamp(pi, 0, 99), false, 0);

        if (board_.isLoaded()) {
            if (bi == 0) {
                romVoiceSelectPending_ = pi;
                sendPendingRomVoiceSelectLocked();
            }
            if (bi != 0) {
                const int targetSlot = (bi == 4) ? std::clamp(pi, 0, 4)
                                                 : std::clamp(activeEditBank_.load(std::memory_order_relaxed), 0, 4);
                const auto syx = pss680::Pss680Board::buildVoiceSysEx(targetSlot, effectivePatch.voice32());
                for (uint8_t b : syx)
                    (void)sysexTxFifo_.push(b);
                board_.selectCustomVoiceBank(targetSlot + 1);
                auxBoard_.selectCustomVoiceBank(targetSlot + 1);
                auxSyncSamples_ = auxSyncHoldSamples_;
            }
        }
        setPatchDisplayNameLocked(entry.name.c_str());
        publishSnapshotLocked();
    }
    if (bi == 0)
        publishVoiceEffects();

    patchDirty_.store(false, std::memory_order_relaxed);
    lastSession_.markDirty();
    pushUndoPoint("preset");
}

void OpenAmPss680Processor::uiStepPatch(int delta) {
    if (delta == 0 || presetBanks_.empty())
        return;
    const int bi = std::clamp(activeBankIdx_.load(std::memory_order_relaxed), 0, static_cast<int>(presetBanks_.size()) - 1);
    const int count = bankPatchCount(bi);
    if (count <= 0)
        return;
    const int cur = activePatchIdx_.load(std::memory_order_relaxed);
    const int next = ((cur + delta) % count + count) % count;
    uiSelectBankAndPatch(bi, next);
}

void OpenAmPss680Processor::getStateInformation(juce::MemoryBlock& destData) {
    juce::ValueTree root("OpenPSS680State");
    root.setProperty("version", 3, nullptr);
    root.addChild(apvts_.copyState(), -1, nullptr);

    std::vector<uint8_t> liveEdit(pss680::Pss680Board::kLiveEditSize);
    std::array<uint8_t, pss680::Pss680Board::kSramSize> sram{};
    pss680::VoicePatch activeVp{};
    suite::ExtendedSettings extCopy;
    juce::String romPathCopy;
    char patchNameCopy[96]{};
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        sram = board_.sram();
        board_.copyLiveEditState(liveEdit.data());
        activeVp = standaloneFm_.activePatch();
        extCopy = extSettings_;
        romPathCopy = loadedRomPath_;
        std::memcpy(patchNameCopy, patchDisplayNameBuf_, sizeof(patchNameCopy));
    }
    root.setProperty("romPath", romPathCopy, nullptr);
    root.setProperty("program", currentProgram_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("activeBank", activeBankIdx_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("activePatch", activePatchIdx_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("activeEditBank", activeEditBank_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("patchDisplayName", juce::String(patchNameCopy), nullptr);
    root.setProperty("editorWidth", savedEditorW_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("editorHeight", savedEditorH_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("editorExpanded", savedEditorExpanded_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("tc5565_nvram_b64", juce::Base64::toBase64(sram.data(), sram.size()), nullptr);
    root.setProperty("liveEditB64", juce::Base64::toBase64(liveEdit.data(), liveEdit.size()), nullptr);
    root.setProperty("activeVoice33B64", juce::Base64::toBase64(activeVp.bytes.data(), activeVp.bytes.size()), nullptr);

    midiCc_.writeState(root);
    if (auto abXml = abSlots_.toXml())
        root.addChild(juce::ValueTree::fromXml(*abXml), -1, nullptr);
    if (auto extXml = extCopy.toXml())
        root.addChild(juce::ValueTree::fromXml(*extXml), -1, nullptr);

    if (auto xml = root.createXml())
        copyXmlToBinary(*xml, destData);
}

void OpenAmPss680Processor::setStateInformation(const void* data, int sizeInBytes) {
    if (lastSession_.shouldIgnoreIncomingState())
        return;
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (!xml)
        return;
    juce::ValueTree root = juce::ValueTree::fromXml(*xml);
    if (!root.isValid())
        return;
    const bool isLegacyV1 = xml->hasTagName(apvts_.state.getType());
    if (!isLegacyV1 && !xml->hasTagName("OpenPSS680State"))
        return;

    {
        auto suppress = lastSession_.suppressMarkingDirty();

        bool prevLock = false;
        float prevMasterDb = 0.0f;
        int prevLimiterMode = 1;
        float prevCeilingDb = -0.3f;
        {
            std::lock_guard<std::mutex> lock(boardMutex_);
            prevLock = extSettings_.rt.lockMasterSection;
            prevMasterDb = extSettings_.rt.masterVolumeDb;
            prevLimiterMode = extSettings_.rt.limiterMode;
            prevCeilingDb = extSettings_.rt.limiterCeilingDb;
        }
        auto* masterVolParam = apvts_.getParameter("master_volume");
        const float prevMasterVolNorm = masterVolParam != nullptr ? masterVolParam->getValue() : 0.6f;

        const int stateVersion = isLegacyV1 ? 1 : int(root.getProperty("version", 2));
        auto clampLegacyPbRange = [stateVersion](juce::ValueTree& paramsTree) {
            if (stateVersion >= 3 || !paramsTree.isValid())
                return;
            int ci = 0;
            while (ci < paramsTree.getNumChildren()) {
                auto ch = paramsTree.getChild(ci);
                if (ch.hasType("PARAM") && ch.getProperty("id").toString() == "pitch_bend_range" && ch.hasProperty("value")) {
                    const double v = std::clamp(static_cast<double>(ch.getProperty("value")), 1.0, 12.0);
                    ch.setProperty("value", v, nullptr);
                }
                ++ci;
            }
        };
        syncingParams_.store(true, std::memory_order_relaxed);
        if (isLegacyV1) {
            juce::ValueTree cleanParams = root.createCopy();
            cleanParams.removeProperty("tc5565_nvram_b64", nullptr);
            clampLegacyPbRange(cleanParams);
            apvts_.replaceState(cleanParams);
        }
        if (!isLegacyV1) {
            if (auto paramsTree = root.getChildWithName(apvts_.state.getType()); paramsTree.isValid()) {
                auto copyTree = paramsTree.createCopy();
                clampLegacyPbRange(copyTree);
                apvts_.replaceState(copyTree);
            }
        }
        // Force discrete/bool JUCE parameters to resnap stored float value from restored APVTS state.
        for (const auto& sp : pss680::kParamSpecs) {
            if (auto* p = apvts_.getParameter(sp.apvtsId)) {
                if (auto* raw = apvts_.getRawParameterValue(sp.apvtsId))
                    p->setValue(p->convertTo0to1(raw->load()));
            }
        }
        if (prevLock && masterVolParam != nullptr)
            masterVolParam->setValueNotifyingHost(prevMasterVolNorm);
        syncingParams_.store(false, std::memory_order_relaxed);

        const juce::String savedRom = root.getProperty("romPath").toString();
        if (savedRom.isNotEmpty() && savedRom != loadedRomPath_) {
            const juce::File rf(savedRom);
            if (rf.exists())
                loadRomsFromFolderOrZip(rf);
        }

        const int savedProg = root.hasProperty("program")
            ? std::clamp(int(root.getProperty("program")), 0, 99)
            : std::clamp(int(std::lround(apvts_.getRawParameterValue("voice")->load())), 0, 99);
        const int savedBank = root.hasProperty("activeBank") ? int(root.getProperty("activeBank")) : 0;
        const int savedPatch = root.hasProperty("activePatch") ? int(root.getProperty("activePatch")) : savedProg;
        const int savedEditBank = root.hasProperty("activeEditBank") ? std::clamp(int(root.getProperty("activeEditBank")), 0, 4) : 0;

        const juce::String nvramB64 = isLegacyV1 ? xml->getStringAttribute("tc5565_nvram_b64")
                                                 : root.getProperty("tc5565_nvram_b64").toString();
        const juce::String liveB64 = root.getProperty("liveEditB64").toString();
        const juce::String vpB64 = root.getProperty("activeVoice33B64").toString();
        // v1 states use the JUCE MemoryBlock encoding. v2 states use standard Base64.
        auto decodeBlob = [isLegacyV1](const juce::String& text, juce::MemoryBlock& mb) {
            if (isLegacyV1)
                return mb.fromBase64Encoding(text);
            juce::MemoryOutputStream out(mb, false);
            return juce::Base64::convertFromBase64(out, text);
        };

        bool extRestored = false;
        auto restoredLimMode = suite::SafetyLimiter::Mode::SoftClip;
        float restoredLimCeil = prevCeilingDb;
        float restoredMasterDb = prevMasterDb;

        {
            std::lock_guard<std::mutex> lock(boardMutex_);
            if (nvramB64.isNotEmpty() && liveB64.isEmpty()) {
                juce::MemoryBlock mb;
                if (decodeBlob(nvramB64, mb) && mb.getSize() == pss680::Pss680Board::kSramSize) {
                    board_.loadSram(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
                    auxBoard_.loadSram(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
                    if (board_.isLoaded()) {
                        board_.reset(false);
                        auxBoard_.reset(false);
                        midiOut_.reset();
                        board_.bootUntilReady();
                        auxBoard_.bootUntilReady();
                        resetRomPolyTrackingLocked();
                    }
                }
            }
            // Safe warm-boot SRAM restore (never clobbers live 65C02 zero-page/stack or Custom Banks 250..254).
            bool liveRestored = false;
            if (liveB64.isNotEmpty()) {
                juce::MemoryBlock mb;
                if (decodeBlob(liveB64, mb)) {
                    liveRestored = board_.loadLiveEditState(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
                    auxBoard_.loadLiveEditState(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
                    resetRomPolyTrackingLocked();
                    if (auxBoard_.isLoaded())
                        auxSyncSamples_ = auxSyncHoldSamples_;
                }
            }

            currentProgram_.store(savedProg, std::memory_order_relaxed);
            activeEditBank_.store(savedEditBank, std::memory_order_relaxed);
            activeBankIdx_.store(std::clamp(savedBank, 0, std::max(0, bankCount() - 1)), std::memory_order_relaxed);
            activePatchIdx_.store(std::max(0, savedPatch), std::memory_order_relaxed);

            bool patchRestored = false;
            if (vpB64.isNotEmpty()) {
                juce::MemoryBlock mb;
                if (decodeBlob(vpB64, mb) && mb.getSize() == 33) {
                    pss680::VoicePatch vp;
                    std::memcpy(vp.bytes.data(), mb.getData(), 33);
                    standaloneFm_.setVoicePatch(vp, false);
                    pendingPatch_ = vp;
                    patchRestored = true;
                }
            }
            if (!patchRestored && !presetBanks_.empty() && size_t(savedProg) < presetBanks_[0].presets.size()) {
                standaloneFm_.setVoicePatch(presetBanks_[0].presets[size_t(savedProg)].patch, true);
                pendingPatch_ = presetBanks_[0].presets[size_t(savedProg)].patch;
            }
            if (!isLegacyV1) {
                if (stateVersion < 3) {
                    auto mappings = root.getChildWithName("MidiCcMappings");
                    int mi = 0;
                    while (mappings.isValid() && mi < mappings.getNumChildren()) {
                        auto m = mappings.getChild(mi);
                        if (m.hasType("Mapping") && m.getProperty("id").toString() == "pitch_bend_range") {
                            const double mn = std::clamp(static_cast<double>(m.getProperty("min", 0.0)), 0.0, 1.0);
                            const double mx = std::clamp(static_cast<double>(m.getProperty("max", 1.0)), 0.0, 1.0);
                            m.setProperty("min", (13.0 + 11.0 * mn) / 24.0, nullptr);
                            m.setProperty("max", (13.0 + 11.0 * mx) / 24.0, nullptr);
                        }
                        ++mi;
                    }
                }
                midiCc_.restoreState(root);
            }
            if (isLegacyV1)
                midiCc_.clearPerformance();
            // The SRAM and the engine have the voice. A full resync keeps the User Banks.
            if (liveRestored && patchRestored)
                effectiveValsInit_.store(false, std::memory_order_release);
            syncStandaloneParamsFromApvtsLocked();
            masterVolume_.store(apvts_.getRawParameterValue("master_volume")->load(), std::memory_order_relaxed);

            // Only send selectVoiceNumber when live state didn't already restore a Custom Bank (250..254).
            if (board_.isLoaded() && !liveRestored) {
                board_.selectVoiceNumber(savedProg);
                auxBoard_.selectVoiceNumber(savedProg);
                auxSyncSamples_ = auxSyncHoldSamples_;
            }
            // Keep the restored values. Ignore a waiting firmware report and the reports that the restore causes.
            romRestoreSettleSamples_ = board_.isLoaded() ? kRomRestoreSettleSamples : 0;
            pendingApvtsSync_.store(false, std::memory_order_release);

            if (!isLegacyV1) {
                if (auto abTree = root.getChildWithName("OpenAMAbCompare"); abTree.isValid()) {
                    if (auto abXml = abTree.createXml())
                        abSlots_.fromXml(abXml.get());
                }
                if (auto extTree = root.getChildWithName("OpenAMExtendedSettings"); extTree.isValid()) {
                    if (auto extXml = extTree.createXml()) {
                        suite::ExtendedSettings restored;
                        restored.fromXml(extXml.get());
                        if (prevLock) {
                            restored.rt.lockMasterSection = true;
                            restored.rt.masterVolumeDb = prevMasterDb;
                            restored.rt.limiterMode = prevLimiterMode;
                            restored.rt.limiterCeilingDb = prevCeilingDb;
                        }
                        extSettings_ = restored;
                        rtSettings_.publish(extSettings_.rt);
                        restoredLimMode = suite::SafetyLimiter::effectiveMode(extSettings_.rt.limiterMode, extSettings_.rt.zeroLatencyMode);
                        restoredLimCeil = extSettings_.rt.limiterCeilingDb;
                        restoredMasterDb = extSettings_.rt.masterVolumeDb;
                        extRestored = true;
                    }
                }
                if (root.hasProperty("patchDisplayName"))
                    setPatchDisplayNameLocked(root.getProperty("patchDisplayName").toString().toRawUTF8());
                if (root.hasProperty("editorWidth"))
                    savedEditorW_.store(int(root.getProperty("editorWidth")), std::memory_order_relaxed);
                if (root.hasProperty("editorHeight"))
                    savedEditorH_.store(int(root.getProperty("editorHeight")), std::memory_order_relaxed);
                if (root.hasProperty("editorExpanded"))
                    savedEditorExpanded_.store(bool(root.getProperty("editorExpanded")), std::memory_order_relaxed);
            }
            publishSnapshotLocked();
        }

        if (extRestored) {
            safetyLimiter_.setMode(restoredLimMode);
            safetyLimiter_.setCeilingDb(restoredLimCeil);
            safetyLimiter_.setMasterVolumeDb(restoredMasterDb);
            const int newLatency = suite::SafetyLimiter::latencyForMode(restoredLimMode);
            if (newLatency != getLatencySamples())
                setLatencySamples(newLatency);
        }
    }

    lastSavedBlock_ = capturePatchStateBlock();
    lastSession_.onExternalStateRestored();
}

void OpenAmPss680Processor::uiSelectVoice(int voice0to99) {
    uiSelectBankAndPatch(0, std::clamp(voice0to99, 0, 99));
}

void OpenAmPss680Processor::uiSelectStyle(int style0to99) {
    const int st = std::clamp(style0to99, 0, 99);
    syncingParams_.store(true, std::memory_order_relaxed);
    setParamSynced(apvts_, "style", float(st));
    syncingParams_.store(false, std::memory_order_relaxed);
    UiCmd c;
    c.type = UiCmd::Type::SelectStyle;
    c.i1 = st;
    enqueueCmd(c);
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        standaloneFm_.setCurrentStyleIndex(st);
        publishSnapshotLocked();
    }
}

void OpenAmPss680Processor::uiSelectCustomBank(int bank1to5) {
    if (bank1to5 < 1 || bank1to5 > 5)
        return;
    activeEditBank_.store(bank1to5 - 1, std::memory_order_relaxed);
    uiSelectBankAndPatch(4, bank1to5 - 1);
}

void OpenAmPss680Processor::uiPressStoreToBank(int bank1to5) {
    if (bank1to5 < 1 || bank1to5 > 5)
        return;
    activeEditBank_.store(bank1to5 - 1, std::memory_order_relaxed);
    UiCmd c;
    c.type = UiCmd::Type::StoreToBank;
    c.i1 = bank1to5;
    enqueueCmd(c);
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        const int slot = bank1to5 - 1;
        standaloneFm_.setUserBank(slot, standaloneFm_.activePatch());
        if (presetBanks_.size() > 4 && size_t(slot) < presetBanks_[4].presets.size())
            presetBanks_[4].presets[size_t(slot)].patch = standaloneFm_.activePatch();
        publishSnapshotLocked();
    }
    patchDirty_.store(false, std::memory_order_relaxed);
    lastSession_.markDirty();
    pushUndoPoint("store");
}

void OpenAmPss680Processor::uiPressVoiceMode() {
    UiCmd c; c.type = UiCmd::Type::VoiceMode; enqueueCmd(c);
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        standaloneFm_.setVoiceSelectMode(true);
        publishSnapshotLocked();
    }
}

void OpenAmPss680Processor::uiPressStyleMode() {
    UiCmd c; c.type = UiCmd::Type::StyleMode; enqueueCmd(c);
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        standaloneFm_.setVoiceSelectMode(false);
        publishSnapshotLocked();
    }
}

void OpenAmPss680Processor::uiPressKeypadDigit(int digit0to9) {
    UiCmd c; c.type = UiCmd::Type::KeypadDigit; c.i1 = digit0to9; enqueueCmd(c);
}

void OpenAmPss680Processor::uiPressEffect(int effect0to5) {
    if (effect0to5 < 0 || effect0to5 > 5)
        return;
    static constexpr pss680::ParamId kFxIds[6] = {
        pss680::ParamId::FxVibrato, pss680::ParamId::FxSustain, pss680::ParamId::FxReverb,
        pss680::ParamId::FxPortamento, pss680::ParamId::FxChorus, pss680::ParamId::FxDuet
    };
    const auto id = kFxIds[effect0to5];
    const auto snap = getUiSnapshot();
    const bool currentlyOn = snap.romsLoaded
        ? (((snap.panel.effectLeds & (1u << effect0to5)) != 0) || (effect0to5 == 4 && snap.panel.stereoChorusHw))
        : (uiGetParamValue(id) >= 0.5f);
    const float next = currentlyOn ? 0.0f : 1.0f;
    uiBeginParamGesture(pss680::paramSpec(id).apvtsId);
    uiSetParamValue(id, next);
    uiEndParamGesture(pss680::paramSpec(id).apvtsId);
    pushUndoPoint("fx");
}

void OpenAmPss680Processor::uiPressDrumPad(int pad0to7, float velocity01) {
    if (pad0to7 < 0 || pad0to7 > 7)
        return;
    UiCmd c;
    c.type = UiCmd::Type::DrumPad;
    c.i1 = pad0to7;
    c.f1 = std::clamp(velocity01, 0.2f, 1.0f);
    enqueueCmd(c);
}

void OpenAmPss680Processor::uiSelectDrumSet(int set0to3) {
    const int s = std::clamp(set0to3, 0, 3);
    syncingParams_.store(true, std::memory_order_relaxed);
    setParamSynced(apvts_, "drum_set", float(s));
    syncingParams_.store(false, std::memory_order_relaxed);
    UiCmd c; c.type = UiCmd::Type::DrumSet; c.i1 = s; enqueueCmd(c);
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        standaloneFm_.setDrumSet(s);
        publishSnapshotLocked();
    }
}

void OpenAmPss680Processor::uiPressStartStop() { UiCmd c; c.type = UiCmd::Type::StartStop; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressSynchroStart() { UiCmd c; c.type = UiCmd::Type::SynchroStart; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressSynchroBreak() { UiCmd c; c.type = UiCmd::Type::SynchroBreak; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressFillIn(int fill1to3) { UiCmd c; c.type = UiCmd::Type::FillIn; c.i1 = fill1to3; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressDemo() { UiCmd c; c.type = UiCmd::Type::Demo; enqueueCmd(c); }
void OpenAmPss680Processor::uiPressAccompMode(int mode0to2) {
    UiCmd c; c.type = UiCmd::Type::AccompMode; c.i1 = mode0to2; enqueueCmd(c);
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        standaloneFm_.setAccompMode(mode0to2);
        publishSnapshotLocked();
    }
}
void OpenAmPss680Processor::uiPressOrchMute(int orch0to3) {
    UiCmd c; c.type = UiCmd::Type::OrchMute; c.i1 = orch0to3;
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        standaloneFm_.toggleOrchMute(orch0to3);
        c.standaloneApplied = true;
        publishSnapshotLocked();
    }
    enqueueCmd(c);
}
void OpenAmPss680Processor::uiPressSynthButton(int hwBtn0to5) {
    UiCmd c; c.type = UiCmd::Type::SynthBtn; c.i1 = hwBtn0to5;
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        standaloneFm_.pressSynthButton(hwBtn0to5);
        c.standaloneApplied = true;
        publishSnapshotLocked();
    }
    enqueueCmd(c);
}
void OpenAmPss680Processor::uiPressFuncButton(int func0to6) {
    if (func0to6 == 5)
        hwChannelFilterTouched_.store(true, std::memory_order_relaxed);
    UiCmd c; c.type = UiCmd::Type::FuncBtn; c.i1 = func0to6;
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        standaloneFm_.pressFuncButton(func0to6);
        c.standaloneApplied = true;
        publishSnapshotLocked();
    }
    enqueueCmd(c);
}
void OpenAmPss680Processor::uiPressValueStep(int delta) {
    UiCmd c; c.type = UiCmd::Type::ValueStep; c.i1 = delta;
    bool triggerDump = false;
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        standaloneFm_.stepValue(delta);
        triggerDump = standaloneFm_.consumePendingBulkDump();
        c.standaloneApplied = true;
        syncApvtsFromVoicePatch(standaloneFm_.activePatch(), false);
        publishSnapshotLocked();
    }
    enqueueCmd(c);
    if (triggerDump)
        uiTriggerBulkDump();
    patchDirty_.store(true, std::memory_order_relaxed);
    pushUndoPoint("step");
}

void OpenAmPss680Processor::uiSetPitchBend(float bipolarMinus1ToPlus1) {
    const float v = std::clamp(bipolarMinus1ToPlus1, -1.0f, 1.0f);
    pitchBendAtomic_.store(v, std::memory_order_relaxed);
    UiCmd c; c.type = UiCmd::Type::PitchBend; c.f1 = v; enqueueCmd(c);
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        pitchBendUi_ = v;
        standaloneFm_.setPitchBend(v);
        board_.setPitchBendNormalized(v);
        auxBoard_.setPitchBendNormalized(v);
        publishSnapshotLocked();
    }
}

void OpenAmPss680Processor::uiSetModWheel(float norm0To1) {
    const float v = std::clamp(norm0To1, 0.0f, 1.0f);
    modWheelAtomic_.store(v, std::memory_order_relaxed);
    UiCmd c; c.type = UiCmd::Type::ModWheel; c.f1 = v; enqueueCmd(c);
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        modWheelUi_ = v;
        standaloneFm_.setModWheel(v);
        publishSnapshotLocked();
    }
}

void OpenAmPss680Processor::uiSetMasterVolume(float vol) {
    const float v = std::clamp(vol, 0.0f, 1.5f);
    masterVolume_.store(v, std::memory_order_relaxed);
    setParamSynced(apvts_, "master_volume", v);
}

void OpenAmPss680Processor::uiSetKeyboardKey(int key0to60, bool down, int velocity) {
    if (key0to60 < 0 || key0to60 > 60)
        return;
    UiCmd c;
    c.type = UiCmd::Type::KeyState;
    c.i1 = key0to60;
    c.i2 = down ? 1 : 0;
    c.f1 = float(std::clamp(velocity, 1, 127));
    enqueueCmd(c);
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        uiKeysDown_[size_t(key0to60)] = down;
        publishSnapshotLocked();
    }
}

void OpenAmPss680Processor::uiClearAllKeys() {
    midiCc_.clearPerformance();
    UiCmd c; c.type = UiCmd::Type::ClearAllKeys; enqueueCmd(c);
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        sendAllTrackedNoteOffsLocked();
        publishSnapshotLocked();
    }
}

void OpenAmPss680Processor::uiReboot(bool clearNvram) {
    UiCmd c; c.type = UiCmd::Type::Reboot; c.i1 = clearNvram ? 1 : 0; enqueueCmd(c);
}

void OpenAmPss680Processor::uiTriggerBulkDump() {
    UiCmd c; c.type = UiCmd::Type::BulkDump; enqueueCmd(c);
}

void OpenAmPss680Processor::uiSetStatusHint(const char* text) {
    if (std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock); lock.owns_lock()) {
        setStatusTextLocked(text);
        publishSnapshotLocked();
    }
}

// MIDI voice changes set a flag on the audio thread. Publish them here, also when no editor is open.
void OpenAmPss680Processor::timerCallback() {
    syncPendingUiStateOnMessageThread();
}

void OpenAmPss680Processor::syncPendingUiStateOnMessageThread() {
    if (!pendingApvtsSync_.exchange(false, std::memory_order_acq_rel))
        return;
    const auto pod = snapPodBuf_.read();
    const int bankIdx = activeBankIdx_.load(std::memory_order_relaxed);
    const int prog = currentProgram_.load(std::memory_order_relaxed);
    syncingParams_.store(true, std::memory_order_release);
    setParamSynced(apvts_, "fx_vibrato", pod.standaloneVibrato);
    setParamSynced(apvts_, "fx_sustain", pod.standaloneSustain);
    size_t spIdx = 0;
    while (spIdx < pss680::kParamSpecs.size()) {
        const auto& sp = pss680::kParamSpecs[spIdx];
        if (sp.inVoicePatch)
            setParamSynced(apvts_, sp.apvtsId, float(pss680::readPatchParam(pod.standalonePatch, sp.id)));
        ++spIdx;
    }
    if (bankIdx == 0 && prog >= 0 && prog < 100)
        setParamSynced(apvts_, "voice", float(prog));
    effectiveValsInit_.store(false, std::memory_order_release);
    syncingParams_.store(false, std::memory_order_release);
}

void OpenAmPss680Processor::uiBeginParamGesture(const juce::String& id) {
    if (auto* p = apvts_.getParameter(id))
        p->beginChangeGesture();
}

void OpenAmPss680Processor::uiEndParamGesture(const juce::String& id) {
    if (auto* p = apvts_.getParameter(id))
        p->endChangeGesture();
    pushUndoPoint("param");
}

void OpenAmPss680Processor::uiSetParamValue(pss680::ParamId id, float plainVal) {
    const auto& sp = pss680::paramSpec(id);
    const float clamped = std::clamp(plainVal, sp.minVal, sp.maxVal);
    midiCc_.clearOverride(sp.apvtsId);
    setParamSynced(apvts_, sp.apvtsId, clamped);
}

float OpenAmPss680Processor::uiGetParamValue(pss680::ParamId id) const noexcept {
    return midiCc_.valueFor(pss680::paramSpec(id).apvtsId);
}

void OpenAmPss680Processor::pushUndoPoint(const char* tag) {
    undo_.pushSnapshot(capturePatchStateBlock(), tag ? tag : "edit");
}

void OpenAmPss680Processor::uiUpdateDeepVoice(const pss680::VoicePatch& patch, int targetBank0to4) {
    const int bank = (targetBank0to4 >= 0 && targetBank0to4 <= 4)
        ? targetBank0to4
        : activeEditBank_.load(std::memory_order_relaxed);
    const auto effective = applyLockedParamsToPatch(patch);
    syncApvtsFromVoicePatch(effective, true);

    const auto syx = pss680::Pss680Board::buildVoiceSysEx(bank, effective.voice32());
    for (uint8_t b : syx)
        (void)sysexTxFifo_.push(b);

    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        pendingPatch_ = effective;
        standaloneFm_.setVoicePatch(effective, false);
        standaloneFm_.setUserBank(bank, effective);
        if (presetBanks_.size() > 4 && size_t(bank) < presetBanks_[4].presets.size())
            presetBanks_[4].presets[size_t(bank)].patch = effective;
        publishSnapshotLocked();
    }
    UiCmd c; c.type = UiCmd::Type::ApplyVoicePatch; enqueueCmd(c);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

std::array<uint8_t, 32> OpenAmPss680Processor::uiReadActiveVoiceBytes() const {
    return snapPodBuf_.read().activeVoiceBytes;
}

pss680::VoicePatch OpenAmPss680Processor::uiReadActiveVoicePatch() const {
    std::lock_guard<std::mutex> lock(boardMutex_);
    return standaloneFm_.activePatch();
}

bool OpenAmPss680Processor::importSysexVoicesFromMemory(const uint8_t* data, size_t len,
                                                        const juce::String& sourceLabel, bool isMidiFile) {
    const auto res = isMidiFile
        ? pss680::sysex::parseStandardMidiFile(data, len)
        : pss680::sysex::parseRawSysexStream(data, len);
    if (res.voices.empty())
        return false;

    const int importedBankIdx = 5;
    int firstImportedSlot = 0;
    if (presetBanks_.size() > size_t(importedBankIdx)) {
        auto& bank = presetBanks_[size_t(importedBankIdx)];
        firstImportedSlot = static_cast<int>(bank.presets.size());
        for (size_t i = 0; i < res.voices.size(); ++i) {
            PresetEntry e;
            e.patch = res.voices[i];
            e.name = (res.voices.size() == 1)
                ? sourceLabel.toStdString()
                : (sourceLabel.toStdString() + " #" + std::to_string(i + 1));
            e.category = inferCategoryFromName(e.name);
            bank.presets.push_back(std::move(e));
        }
    }

    if (board_.isLoaded()) {
        const auto syx = pss680::sysex::encode72(res.voices[0]);
        for (uint8_t b : syx)
            (void)sysexTxFifo_.push(b);
    }

    rebuildPatchManagerBanks();
    uiSelectBankAndPatch(importedBankIdx, firstImportedSlot);
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        const auto msg = "Imported " + std::to_string(res.voices.size()) + " FM voice(s) from "
                         + sourceLabel.toStdString();
        setStatusTextLocked(msg.c_str());
        publishSnapshotLocked();
    }
    return true;
}

bool OpenAmPss680Processor::loadSysexFile(const juce::File& syxFile) {
    if (!syxFile.existsAsFile())
        return false;
    juce::MemoryBlock mb;
    if (!syxFile.loadFileAsData(mb) || mb.getSize() < 8)
        return false;
    const auto* ptr = static_cast<const uint8_t*>(mb.getData());
    const bool isMid = pss680::sysex::isStandardMidiFile(ptr, mb.getSize())
                       || syxFile.hasFileExtension(".mid;.midi");
    return importSysexVoicesFromMemory(ptr, mb.getSize(), syxFile.getFileNameWithoutExtension(), isMid);
}

bool OpenAmPss680Processor::importPresetZip(const juce::File& zipFile) {
    if (!zipFile.existsAsFile())
        return false;
    juce::ZipFile zip(zipFile);
    if (zip.getNumEntries() == 0)
        return false;

    size_t totalBytes = 0;
    int importedCount = 0;
    for (int i = 0; i < zip.getNumEntries(); ++i) {
        const auto* entry = zip.getEntry(i);
        if (!entry || entry->filename.endsWithChar('/') || entry->filename.endsWithChar('\\'))
            continue;
        const auto lower = entry->filename.toLowerCase();
        const bool isSyx = lower.endsWith(".syx");
        const bool isMid = lower.endsWith(".mid") || lower.endsWith(".midi");
        if (!isSyx && !isMid)
            continue;
        std::unique_ptr<juce::InputStream> stream(zip.createStreamForEntry(i));
        if (!stream)
            continue;
        juce::MemoryBlock mb;
        stream->readIntoMemoryBlock(mb);
        totalBytes += mb.getSize();
        if (totalBytes > kMaxZipUncompressedBytes)
            break;
        const juce::String stem = juce::File(entry->filename).getFileNameWithoutExtension();
        if (importSysexVoicesFromMemory(static_cast<const uint8_t*>(mb.getData()), mb.getSize(), stem, isMid))
            ++importedCount;
    }
    return importedCount > 0;
}

bool OpenAmPss680Processor::saveCustomBankSysexFile(const juce::File& outFile, int bank0to4) {
    pss680::VoicePatch vp;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (board_.isLoaded()) {
            vp.setSlot(uint8_t(std::clamp(bank0to4, 0, 4)));
            vp.setVoice32(board_.readCustomVoice(bank0to4));
        }
        if (!board_.isLoaded()) {
            vp = standaloneFm_.activePatch();
            vp.setSlot(uint8_t(std::clamp(bank0to4, 0, 4)));
        }
    }
    const auto syx = pss680::sysex::encode72(vp);
    return outFile.replaceWithData(syx.data(), syx.size());
}

bool OpenAmPss680Processor::exportNvramBackup(const juce::File& file) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    const auto& sram = board_.sram();
    return file.replaceWithData(sram.data(), sram.size());
}

bool OpenAmPss680Processor::importNvramBackup(const juce::File& file) {
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() != pss680::Pss680Board::kSramSize)
        return false;
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.loadSram(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    auxBoard_.loadSram(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    if (board_.isLoaded()) {
        board_.reset(false);
        auxBoard_.reset(false);
        midiOut_.reset();
        board_.bootUntilReady();
        auxBoard_.bootUntilReady();
        resetRomPolyTrackingLocked();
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
    snap.modWheel = pod.modWheel;
    snap.masterVolume = pod.masterVolume;
    snap.limiterGrDb = pod.limiterGrDb;
    snap.clipped = pod.clipped;
    snap.cpuLoadPct = pod.cpuLoadPct;
    snap.activeEditBank = pod.activeEditBank;
    snap.activeBankIdx = pod.activeBankIdx;
    snap.activePatchIdx = pod.activePatchIdx;
    snap.patchDisplayName = pod.patchDisplayName;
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
    info.expectedFiles = "PSS-680: 256 KB Prog ROM (XE416D00) + 256 KB Wave ROM (XE405B00)";
    info.loadedPath = loadedRomPath_;
    info.sha256 = juce::String(loadedRomSha256_);
    info.crc32Hex = board_.isLoaded() ? juce::String::formatted("0x%08X", loadedRomCrc32_) : "";
    info.firmwareRevision = board_.isLoaded()
        ? "65C02 + YM3420BF + YM3419B Hardware Mode"
        : "Standalone YM3420BF FM Mode (259 Open-Web Presets)";
    info.dspTelemetry = juce::String::formatted(
        "2x YM3420BF 24v FM + Stereo Chorus | CPU Load %.1f%%", lastCpuPct_);
    return info;
}

suite::ExtendedSettings OpenAmPss680Processor::getExtendedSettings() const {
    std::lock_guard<std::mutex> lock(boardMutex_);
    return extSettings_;
}

void OpenAmPss680Processor::applyExtendedSettings(const suite::ExtendedSettings& next) {
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        extSettings_ = next;
        rtSettings_.publish(extSettings_.rt);
    }
    const auto mode = suite::SafetyLimiter::effectiveMode(next.rt.limiterMode, next.rt.zeroLatencyMode);
    safetyLimiter_.setMode(mode);
    safetyLimiter_.setCeilingDb(next.rt.limiterCeilingDb);
    safetyLimiter_.setMasterVolumeDb(next.rt.masterVolumeDb);
    const int newLatency = suite::SafetyLimiter::latencyForMode(mode);
    if (newLatency != getLatencySamples())
        setLatencySamples(newLatency);
    lastSession_.markDirty();
}

void OpenAmPss680Processor::setStorageRootForTest(const juce::File& tempRoot) {
    userBanksRoot_ = tempRoot.getChildFile("UserBanks");
    userBanksRoot_.createDirectory();
    patchManager_.setDatabaseFile(tempRoot.getChildFile("patch-db.json"));
    rebuildPatchManagerBanks();
}

void OpenAmPss680Processor::rebuildPatchManagerBanks() {
    std::vector<suite::BankRecord> banks;

    std::vector<size_t> bankOrder;
    if (presetBanks_.size() > 6)
        bankOrder.push_back(6);
    for (size_t bi = 0; bi < presetBanks_.size(); ++bi) {
        if (bi != 6)
            bankOrder.push_back(bi);
    }

    for (size_t ord = 0; ord < bankOrder.size(); ++ord) {
        const size_t bi = bankOrder[ord];
        const auto& src = presetBanks_[bi];
        suite::BankRecord b;
        b.id = juce::String(src.id);
        b.name = juce::String(src.name);
        b.kind = (bi == 4) ? suite::BankKind::HardwareRom
               : (bi == 5) ? suite::BankKind::User
                           : suite::BankKind::Factory;
        b.readOnly = src.readOnly;
        b.originalIndex = static_cast<int>(ord);

        for (size_t pi = 0; pi < src.presets.size(); ++pi) {
            const auto& pe = src.presets[pi];
            suite::PatchRecord r;
            r.uri = b.id + "::" + juce::String(static_cast<int>(pi)).paddedLeft('0', 3);
            r.bankId = b.id;
            r.bankIndex = static_cast<int>(ord);
            r.slotIndex = static_cast<int>(pi);
            r.name = juce::String(pe.name);
            // Store native category and map cleanly to Title-Case standard category.
            r.nativeCategory = juce::String(pe.category);
            r.stdCategory = suite::mapNativeCategoryToStandard(r.nativeCategory, r.name);
            r.readOnly = src.readOnly;
            r.contentHash = suite::fnv1a64(pe.patch.bytes.data() + 1, 32);
            b.patches.push_back(std::move(r));
        }
        banks.push_back(std::move(b));
    }

    auto scanFolder = [&](const juce::String& bankId, const juce::String& bankName, const juce::File& folder,
                          bool recursive = true, bool readOnly = false, bool skipIfEmpty = false) {
        const auto files = suite::PatchBankManager::collectPatchFiles(
            folder, ".pss680patch;.syx;.mid;.xml", patchManager_.zipCacheDirectory(), recursive);
        if (skipIfEmpty && files.empty())
            return;
        const int idx = static_cast<int>(banks.size());
        suite::BankRecord b;
        b.id = bankId;
        b.name = bankName;
        b.kind = suite::BankKind::User;
        b.readOnly = readOnly;
        b.originalIndex = idx;
        b.folderPath = folder;
        int slot = 0;
        for (const auto& f : files) {
            suite::PatchRecord rec;
            rec.uri = bankId + "::" + juce::String(slot) + "::" + f.getFileNameWithoutExtension();
            rec.bankId = bankId;
            rec.bankIndex = idx;
            rec.slotIndex = slot++;
            rec.name = f.getFileNameWithoutExtension();
            rec.nativeCategory = "User";
            rec.stdCategory = suite::mapNativeCategoryToStandard({}, rec.name);
            rec.readOnly = readOnly;
            rec.sourceFile = f;
            juce::MemoryBlock bytes;
            if (f.loadFileAsData(bytes) && bytes.getSize() > 0)
                rec.contentHash = suite::fnv1a64(bytes.getData(), bytes.getSize());
            b.patches.push_back(std::move(rec));
        }
        banks.push_back(std::move(b));
    };

    scanFolder("user_default", "User Patches", userBanksRoot_.getChildFile("User"));
    if (userBanksRoot_.isDirectory()) {
        // Non-recursive root scan picks up loose files/.zips without double-counting subfolders.
        scanFolder("user_root", "UserBanks Root", userBanksRoot_, false, false, true);
        auto dirs = userBanksRoot_.findChildFiles(juce::File::findDirectories, false);
        std::sort(dirs.begin(), dirs.end(), [](const juce::File& a, const juce::File& bDir) {
            return a.getFileName().compareNatural(bDir.getFileName()) < 0;
        });
        for (const auto& sub : dirs) {
            if (sub.getFileName() == "User")
                continue;
            scanFolder("user_" + sub.getFileName(), sub.getFileName(), sub);
        }
    }
    for (const auto& src : patchManager_.externalSources()) {
        if (!src.enabled)
            continue;
        const juce::File target(src.path);
        if (!target.exists())
            continue;
        scanFolder("ext_" + src.id, target.getFileNameWithoutExtension(), target, true, true);
    }
    patchManager_.setBanks(std::move(banks));
}

bool OpenAmPss680Processor::loadPatchRecord(const suite::PatchRecord& rec) {
    for (size_t bi = 0; bi < presetBanks_.size(); ++bi) {
        if (rec.bankId == juce::String(presetBanks_[bi].id)) {
            uiSelectBankAndPatch(static_cast<int>(bi), rec.slotIndex);
            patchManager_.recordRecent(rec.uri);
            return true;
        }
    }
    if (!rec.sourceFile.existsAsFile())
        return false;
    if (rec.sourceFile.hasFileExtension(".syx;.mid;.midi")) {
        if (!loadSysexFile(rec.sourceFile))
            return false;
        patchManager_.recordRecent(rec.uri);
        return true;
    }
    juce::MemoryBlock mb;
    if (!rec.sourceFile.loadFileAsData(mb) || mb.getSize() == 0)
        return false;
    applyPatchStateBlock(mb, true);
    patchDirty_.store(false, std::memory_order_relaxed);
    lastSession_.markDirty();
    pushUndoPoint("preset");
    patchManager_.recordRecent(rec.uri);
    return true;
}

bool OpenAmPss680Processor::saveCurrentPatchToUserBank(const juce::String& name, const juce::String& bankId,
                                                       const juce::String& category) {
    juce::File folder = userBanksRoot_.getChildFile("User");
    juce::String targetBankId = "user_default";
    for (const auto& b : patchManager_.banks()) {
        if (b.id == bankId && b.kind == suite::BankKind::User && b.folderPath.getFullPathName().isNotEmpty()) {
            folder = b.folderPath;
            targetBankId = b.id;
            break;
        }
    }
    folder.createDirectory();
    const auto safe = juce::File::createLegalFileName(name.trim().isEmpty() ? "Untitled" : name.trim());
    const juce::File dst = folder.getChildFile(safe + ".pss680patch");
    const auto mb = capturePatchStateBlock();
    if (!dst.replaceWithData(mb.getData(), mb.getSize()))
        return false;

    if (category.isNotEmpty() && category != "All") {
        const auto uri = targetBankId + "::" + safe;
        auto meta = patchManager_.metadataFor(uri);
        meta.customCategory = category;
        patchManager_.setMetadata(uri, meta);
    }

    lastSavedBlock_ = mb;
    patchDirty_.store(false, std::memory_order_relaxed);
    rebuildPatchManagerBanks();
    return true;
}

void OpenAmPss680Processor::revertToSavedPatch() {
    if (lastSavedBlock_.getSize() == 0)
        return;
    applyPatchStateBlock(lastSavedBlock_);
    patchDirty_.store(false, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAmPss680Processor::initPatch() {
    uiSelectBankAndPatch(0, 0);
    if (!getExtendedSettings().rt.lockMasterSection && !midiCc_.isLocked("master_volume"))
        setParamSynced(apvts_, "master_volume", 0.90f);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAmPss680Processor::mutateCurrentPatch(float amount) {
    suite::PatchBankManager::mutateApvtsParameters(
        apvts_, std::clamp(amount, 0.05f, 1.0f),
        [this](const juce::String& id) { return midiCc_.isLocked(id); },
        [](const juce::String& id) {
            return id == "master_volume" || id == "voice" || id == "style" || id == "drum_set";
        },
        static_cast<uint32_t>(juce::Time::getMillisecondCounter()));
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
    pushUndoPoint("mutate");
}

void OpenAmPss680Processor::copyPatchToClipboard() { clipboardBlock_ = capturePatchStateBlock(); }

bool OpenAmPss680Processor::pastePatchFromClipboard() {
    if (clipboardBlock_.getSize() == 0)
        return false;
    applyPatchStateBlock(clipboardBlock_, true);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
    pushUndoPoint("paste");
    return true;
}

bool OpenAmPss680Processor::importPatchFile(const juce::File& file) {
    if (!file.existsAsFile())
        return false;
    const auto ext = file.getFileExtension().toLowerCase().toStdString();
    const auto kind = pss680::classifyFileExtension(ext);
    if (kind == pss680::DroppedFileKind::Sysex || kind == pss680::DroppedFileKind::Midi)
        return loadSysexFile(file);
    if (kind == pss680::DroppedFileKind::RomBinary)
        return loadRomsFromFolderOrZip(file);
    if (kind == pss680::DroppedFileKind::ArchiveZip) {
        if (tryLoadRomsFromZip(file))
            return true;
        return importPresetZip(file);
    }
    if (kind == pss680::DroppedFileKind::PatchState) {
        juce::MemoryBlock mb;
        if (file.loadFileAsData(mb) && mb.getSize() > 0) {
            applyPatchStateBlock(mb, true);
            lastSession_.markDirty();
            pushUndoPoint("import");
            return true;
        }
    }
    return false;
}

bool OpenAmPss680Processor::exportPatchPackZip(const juce::File& destZip) {
    std::vector<juce::File> files;
    if (userBanksRoot_.isDirectory()) {
        for (const auto& f : userBanksRoot_.findChildFiles(juce::File::findFiles, true, "*.pss680patch;*.syx"))
            files.push_back(f);
    }
    juce::File tempSyx;
    if (files.empty()) {
        tempSyx = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("pss680_bank1.syx");
        if (saveCustomBankSysexFile(tempSyx, activeEditBank_.load(std::memory_order_relaxed)))
            files.push_back(tempSyx);
    }
    const bool ok = suite::PatchBankManager::exportFilesToZip(destZip, files);
    if (tempSyx != juce::File())
        tempSyx.deleteFile();
    return ok;
}

bool OpenAmPss680Processor::createUserPatchBank(const juce::String& name) {
    const auto safe = juce::File::createLegalFileName(name.trim());
    if (safe.isEmpty())
        return false;
    const bool ok = userBanksRoot_.getChildFile(safe).createDirectory().wasOk();
    rebuildPatchManagerBanks();
    return ok;
}

bool OpenAmPss680Processor::renameUserPatchBank(const juce::String& bankId, const juce::String& newName) {
    const auto safe = juce::File::createLegalFileName(newName.trim());
    if (safe.isEmpty())
        return false;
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
    if (bankId == "user_default")
        return false;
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
    t.setProperty("version", 3, nullptr);
    t.addChild(apvts_.copyState(), -1, nullptr);
    std::vector<uint8_t> live(pss680::Pss680Board::kLiveEditSize);
    pss680::VoicePatch vp{};
    char patchNameCopy[96]{};
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        board_.copyLiveEditState(live.data());
        vp = standaloneFm_.activePatch();
        std::memcpy(patchNameCopy, patchDisplayNameBuf_, sizeof(patchNameCopy));
    }
    t.setProperty("live", juce::MemoryBlock(live.data(), live.size()), nullptr);
    t.setProperty("vp33", juce::MemoryBlock(vp.bytes.data(), vp.bytes.size()), nullptr);
    t.setProperty("bank", activeBankIdx_.load(std::memory_order_relaxed), nullptr);
    t.setProperty("patch", activePatchIdx_.load(std::memory_order_relaxed), nullptr);
    t.setProperty("name", juce::String(patchNameCopy), nullptr);
    juce::MemoryBlock mb;
    juce::MemoryOutputStream mos(mb, false);
    t.writeToStream(mos);
    return mb;
}

void OpenAmPss680Processor::applyPatchStateBlock(const juce::MemoryBlock& mb, bool preserveLocked) {
    if (mb.getSize() == 0)
        return;
    auto t = juce::ValueTree::readFromData(mb.getData(), mb.getSize());
    if (!t.isValid())
        return;

    std::vector<std::pair<juce::RangedAudioParameter*, float>> preserved;
    if (preserveLocked) {
        bool lockMaster = false;
        {
            std::lock_guard<std::mutex> lock(boardMutex_);
            lockMaster = extSettings_.rt.lockMasterSection;
        }
        for (auto* p : getParameters()) {
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(p)) {
                const auto id = ranged->getParameterID();
                if (midiCc_.isLocked(id) || (lockMaster && id == "master_volume"))
                    preserved.emplace_back(ranged, ranged->getValue());
            }
        }
    }

    const int patchVersion = int(t.getProperty("version", 2));
    syncingParams_.store(true, std::memory_order_relaxed);
    if (auto paramsTree = t.getChildWithName(apvts_.state.getType()); paramsTree.isValid()) {
        auto copyTree = paramsTree.createCopy();
        if (patchVersion < 3) {
            int ci = 0;
            while (ci < copyTree.getNumChildren()) {
                auto ch = copyTree.getChild(ci);
                if (ch.hasType("PARAM") && ch.getProperty("id").toString() == "pitch_bend_range" && ch.hasProperty("value")) {
                    const double v = std::clamp(static_cast<double>(ch.getProperty("value")), 1.0, 12.0);
                    ch.setProperty("value", v, nullptr);
                }
                ++ci;
            }
        }
        apvts_.replaceState(copyTree);
    }
    for (const auto& sp : pss680::kParamSpecs) {
        if (auto* p = apvts_.getParameter(sp.apvtsId)) {
            if (auto* raw = apvts_.getRawParameterValue(sp.apvtsId))
                p->setValue(p->convertTo0to1(raw->load()));
        }
    }
    for (const auto& [ranged, val] : preserved)
        ranged->setValueNotifyingHost(val);
    syncingParams_.store(false, std::memory_order_relaxed);

    std::lock_guard<std::mutex> lock(boardMutex_);
    midiCc_.clearPerformance();
    if (const auto* lb = t.getProperty("live").getBinaryData(); lb != nullptr && lb->getSize() > 0) {
        board_.loadLiveEditState(static_cast<const uint8_t*>(lb->getData()), lb->getSize());
        auxBoard_.loadLiveEditState(static_cast<const uint8_t*>(lb->getData()), lb->getSize());
        resetRomPolyTrackingLocked();
        if (auxBoard_.isLoaded())
            auxSyncSamples_ = auxSyncHoldSamples_;
    }
    if (const auto* vp = t.getProperty("vp33").getBinaryData(); vp != nullptr && vp->getSize() == 33) {
        pss680::VoicePatch restored;
        std::memcpy(restored.bytes.data(), vp->getData(), 33);
        const pss680::VoicePatch beforeLock = restored;
        if (preserveLocked)
            restored = applyLockedParamsToPatch(restored);
        standaloneFm_.setVoicePatch(restored, false);
        pendingPatch_ = restored;
        if (preserveLocked && board_.isLoaded() && restored.bytes != beforeLock.bytes) {
            const int bank = std::clamp(activeEditBank_.load(std::memory_order_relaxed), 0, 4);
            const auto syx = pss680::Pss680Board::buildVoiceSysEx(bank, restored.voice32());
            for (uint8_t b : syx)
                (void)sysexTxFifo_.push(b);
            board_.selectCustomVoiceBank(bank + 1);
            auxBoard_.selectCustomVoiceBank(bank + 1);
            auxSyncSamples_ = auxSyncHoldSamples_;
        }
    }
    if (t.hasProperty("bank"))
        activeBankIdx_.store(std::clamp(int(t.getProperty("bank")), 0, std::max(0, bankCount() - 1)),
                             std::memory_order_relaxed);
    if (t.hasProperty("patch"))
        activePatchIdx_.store(std::max(0, int(t.getProperty("patch"))), std::memory_order_relaxed);
    if (t.hasProperty("name"))
        setPatchDisplayNameLocked(t.getProperty("name").toString().toRawUTF8());
    syncStandaloneParamsFromApvtsLocked();
    if (auto* mv = apvts_.getRawParameterValue("master_volume"))
        masterVolume_.store(mv->load(), std::memory_order_relaxed);
    publishSnapshotLocked();
}

bool OpenAmPss680Processor::performUndo() {
    juce::MemoryBlock state;
    if (!undo_.undo(state))
        return false;
    applyPatchStateBlock(state);
    lastSession_.markDirty();
    return true;
}

bool OpenAmPss680Processor::performRedo() {
    juce::MemoryBlock state;
    if (!undo_.redo(state))
        return false;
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
    // Isolated render via temporary engine copy so live board/audio state is never disturbed.
    constexpr double sr = 44100.0;
    constexpr int totalSamples = 44100 * 2;
    juce::AudioBuffer<float> out(2, totalSamples);
    out.clear();

    pss680::Pss680StandaloneFmEngine previewEng;
    previewEng.prepare(sr);
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        previewEng.setVoicePatch(standaloneFm_.activePatch(), false);
        for (const auto& sp : pss680::kParamSpecs) {
            if (!sp.inVoicePatch && sp.group != pss680::ParamGroup::Select)
                previewEng.setParam(sp.id, standaloneFm_.getParam(sp.id));
        }
    }

    const int notes[3] = { 60, 64, 67 };
    for (int n : notes)
        previewEng.noteOn(n, 108);
    previewEng.renderAudioMulti(out.getWritePointer(0), out.getWritePointer(1),
                                nullptr, nullptr, nullptr, nullptr, totalSamples / 2);
    for (int n : notes)
        previewEng.noteOff(n);
    previewEng.renderAudioMulti(out.getWritePointer(0) + totalSamples / 2,
                                out.getWritePointer(1) + totalSamples / 2,
                                nullptr, nullptr, nullptr, nullptr, totalSamples / 2);

    const juce::File dst = juce::File::getSpecialLocation(juce::File::tempDirectory)
                               .getChildFile("OpenAM-PSS680-Preview.wav");
    if (dst.existsAsFile())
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
    const int bpm = std::clamp(int(s.panel.currentTempo > 10 ? s.panel.currentTempo : 120), 40, 240);

    juce::MidiMessageSequence seq;
    seq.addEvent(juce::MidiMessage::tempoMetaEvent(60000000 / bpm), 0.0);
    seq.addEvent(juce::MidiMessage::programChange(1, std::clamp(currentProgram_.load(std::memory_order_relaxed), 0, 99)), 0.0);

    // Authentic PSS-680 MIDI Ch 16 percussion notes (Manual pp. 32-33: 45=Bass Drum, 52=Snare Low, 57=Hi-Hat Closed).
    constexpr int kDrumCh = 16;
    const int chords[2][4] = { { 48, 60, 64, 67 }, { 41, 57, 60, 65 } };
    for (int bar = 0; bar < 2; ++bar) {
        const double barStart = bar * 4.0 * tpq;
        for (int n : chords[bar]) {
            seq.addEvent(juce::MidiMessage::noteOn(1, n, static_cast<uint8_t>(100)), barStart);
            seq.addEvent(juce::MidiMessage::noteOff(1, n), barStart + 3.5 * tpq);
        }
        for (int step = 0; step < 8; ++step) {
            const double st = barStart + step * 0.5 * tpq;
            seq.addEvent(juce::MidiMessage::noteOn(kDrumCh, 57, static_cast<uint8_t>(86)), st);
            seq.addEvent(juce::MidiMessage::noteOff(kDrumCh, 57), st + 0.25 * tpq);
            if (step == 0 || step == 4) {
                seq.addEvent(juce::MidiMessage::noteOn(kDrumCh, 45, static_cast<uint8_t>(114)), st);
                seq.addEvent(juce::MidiMessage::noteOff(kDrumCh, 45), st + 0.25 * tpq);
            }
            if (step == 2 || step == 6) {
                seq.addEvent(juce::MidiMessage::noteOn(kDrumCh, 52, static_cast<uint8_t>(106)), st);
                seq.addEvent(juce::MidiMessage::noteOff(kDrumCh, 52), st + 0.25 * tpq);
            }
        }
    }
    seq.updateMatchedPairs();

    juce::MidiFile mf;
    mf.setTicksPerQuarterNote(tpq);
    mf.addTrack(seq);
    const juce::File dst = juce::File::getSpecialLocation(juce::File::tempDirectory)
                               .getChildFile("OpenAM-PSS680-Pattern.mid");
    if (dst.existsAsFile())
        dst.deleteFile();
    if (auto os = dst.createOutputStream())
        mf.writeTo(*os);
    return dst;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new OpenAmPss680Processor();
}
