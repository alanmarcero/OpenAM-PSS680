#pragma once
#include <cstddef>
#include "emu/Pss680Sysex.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace pss680 {

// Pure C++17 single-source-of-truth parameter catalog for OpenAM-PSS680.
// Maps all 33-byte YM3420 Format 00H voice fields, 6 hardware effects, and mixer controls.
enum class ParamId : int {
    // Operator 1 (Modulator)
    Op1Mul = 0,
    Op1Dt1,
    Op1Dt2,
    Op1Tl,
    Op1Sin,
    Op1Ar,
    Op1D1r,
    Op1D1l,
    Op1D2r,
    Op1Rr,
    Op1Srr,
    Op1Rks,
    Op1LksHi,
    Op1LksLo,
    Op1AmEn,

    // Operator 2 (Carrier)
    Op2Mul,
    Op2Dt1,
    Op2Dt2,
    Op2Tl,
    Op2Sin,
    Op2Ar,
    Op2D1r,
    Op2D1l,
    Op2D2r,
    Op2Rr,
    Op2Srr,
    Op2Rks,
    Op2LksHi,
    Op2LksLo,
    Op2AmEn,

    // FM Global & LFO
    Feedback,
    Pms,
    Ams,
    LfoFreq,
    LfoPmd,
    LfoAmd,
    LfoWave,
    Vdt,
    PitchBendRange,

    // 6 Hardware Effects + Portamento Speed
    FxVibrato,
    FxSustain,
    FxReverb,
    FxPortamento,
    PortamentoSpeed,
    FxChorus,
    FxDuet,

    // Mixer & Global
    AnalogLpf,
    FmLevel,
    DrumLevel,
    MasterVolume,

    // Hardware Selectors
    Voice,
    Style,
    DrumSet,

    kCount
};

enum class ParamGroup : uint8_t {
    Op1 = 0,
    Op2,
    GlobalLfo,
    Effects,
    Mixer,
    Select
};

struct ParamSpec {
    ParamId id;
    const char* apvtsId;
    const char* name;
    const char* shortLabel;
    ParamGroup group;
    float minVal;
    float maxVal;
    float defaultVal;
    float step;
    bool isBool;
    bool isFloat;
    bool inVoicePatch; // true if mapped into 33-byte Format 00H VoicePatch
};

inline constexpr int kParamCount = static_cast<int>(ParamId::kCount);

inline constexpr std::array<ParamSpec, kParamCount> kParamSpecs = {{
    // OP1 (Modulator)
    { ParamId::Op1Mul,   "op1_mul",    "OP1 Frequency Multiplier", "MUL",    ParamGroup::Op1,  0.0f,  15.0f,  1.0f, 1.0f, false, false, true },
    { ParamId::Op1Dt1,   "op1_dt1",    "OP1 Fine Detune (DT1)",    "DT1",    ParamGroup::Op1, -7.0f,   7.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::Op1Dt2,   "op1_dt2",    "OP1 Coarse Detune +600c",  "DT2",    ParamGroup::Op1,  0.0f,   1.0f,  0.0f, 1.0f, true,  false, true },
    { ParamId::Op1Tl,    "op1_tl",     "OP1 Mod Level (TL)",       "MOD LVL",ParamGroup::Op1,  0.0f,  99.0f, 71.0f, 1.0f, false, false, true },
    { ParamId::Op1Sin,   "op1_sin",    "OP1 Waveform (SIN TBL)",   "WAVE",   ParamGroup::Op1,  0.0f,   3.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::Op1Ar,    "op1_ar",     "OP1 Attack Rate",          "AR",     ParamGroup::Op1,  0.0f,  63.0f, 39.0f, 1.0f, false, false, true },
    { ParamId::Op1D1r,   "op1_d1r",    "OP1 Decay 1 Rate",         "D1R",    ParamGroup::Op1,  0.0f,  63.0f, 11.0f, 1.0f, false, false, true },
    { ParamId::Op1D1l,   "op1_d1l",    "OP1 Sustain Level (D1L)",  "D1L",    ParamGroup::Op1,  0.0f,  15.0f,  1.0f, 1.0f, false, false, true },
    { ParamId::Op1D2r,   "op1_d2r",    "OP1 Decay 2 Rate",         "D2R",    ParamGroup::Op1,  0.0f,  63.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::Op1Rr,    "op1_rr",     "OP1 Release Rate",         "RR",     ParamGroup::Op1,  0.0f,  15.0f,  7.0f, 1.0f, false, false, true },
    { ParamId::Op1Srr,   "op1_srr",    "OP1 Sustain Release",      "SRR",    ParamGroup::Op1,  0.0f,  15.0f,  3.0f, 1.0f, false, false, true },
    { ParamId::Op1Rks,   "op1_rks",    "OP1 Rate Key Scaling",     "RKS",    ParamGroup::Op1,  0.0f,   3.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::Op1LksHi, "op1_lks_hi", "OP1 Level Scale High",     "LKS HI", ParamGroup::Op1,  0.0f,  15.0f,  4.0f, 1.0f, false, false, true },
    { ParamId::Op1LksLo, "op1_lks_lo", "OP1 Level Scale Low",      "LKS LO", ParamGroup::Op1,  0.0f,  15.0f,  7.0f, 1.0f, false, false, true },
    { ParamId::Op1AmEn,  "op1_am_en",  "OP1 AM Sensitivity On",    "AM EN",  ParamGroup::Op1,  0.0f,   1.0f,  0.0f, 1.0f, true,  false, true },

    // OP2 (Carrier)
    { ParamId::Op2Mul,   "op2_mul",    "OP2 Frequency Multiplier", "MUL",    ParamGroup::Op2,  0.0f,  15.0f,  1.0f, 1.0f, false, false, true },
    { ParamId::Op2Dt1,   "op2_dt1",    "OP2 Fine Detune (DT1)",    "DT1",    ParamGroup::Op2, -7.0f,   7.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::Op2Dt2,   "op2_dt2",    "OP2 Coarse Detune +600c",  "DT2",    ParamGroup::Op2,  0.0f,   1.0f,  0.0f, 1.0f, true,  false, true },
    { ParamId::Op2Tl,    "op2_tl",     "OP2 Total Level (TL)",     "TOT LVL",ParamGroup::Op2,  0.0f,  99.0f, 79.0f, 1.0f, false, false, true },
    { ParamId::Op2Sin,   "op2_sin",    "OP2 Waveform (SIN TBL)",   "WAVE",   ParamGroup::Op2,  0.0f,   3.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::Op2Ar,    "op2_ar",     "OP2 Attack Rate",          "AR",     ParamGroup::Op2,  0.0f,  63.0f, 47.0f, 1.0f, false, false, true },
    { ParamId::Op2D1r,   "op2_d1r",    "OP2 Decay 1 Rate",         "D1R",    ParamGroup::Op2,  0.0f,  63.0f, 21.0f, 1.0f, false, false, true },
    { ParamId::Op2D1l,   "op2_d1l",    "OP2 Sustain Level (D1L)",  "D1L",    ParamGroup::Op2,  0.0f,  15.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::Op2D2r,   "op2_d2r",    "OP2 Decay 2 Rate",         "D2R",    ParamGroup::Op2,  0.0f,  63.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::Op2Rr,    "op2_rr",     "OP2 Release Rate",         "RR",     ParamGroup::Op2,  0.0f,  15.0f, 10.0f, 1.0f, false, false, true },
    { ParamId::Op2Srr,   "op2_srr",    "OP2 Sustain Release",      "SRR",    ParamGroup::Op2,  0.0f,  15.0f,  6.0f, 1.0f, false, false, true },
    { ParamId::Op2Rks,   "op2_rks",    "OP2 Rate Key Scaling",     "RKS",    ParamGroup::Op2,  0.0f,   3.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::Op2LksHi, "op2_lks_hi", "OP2 Level Scale High",     "LKS HI", ParamGroup::Op2,  0.0f,  15.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::Op2LksLo, "op2_lks_lo", "OP2 Level Scale Low",      "LKS LO", ParamGroup::Op2,  0.0f,  15.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::Op2AmEn,  "op2_am_en",  "OP2 AM Sensitivity On",    "AM EN",  ParamGroup::Op2,  0.0f,   1.0f,  0.0f, 1.0f, true,  false, true },

    // FM Global & LFO
    { ParamId::Feedback,       "feedback",         "OP1 Feedback Level",   "FEEDBACK", ParamGroup::GlobalLfo, 0.0f,   7.0f,  7.0f, 1.0f, false, false, true },
    { ParamId::Pms,            "pms",              "Pitch Mod Sensitivity","PMS",      ParamGroup::GlobalLfo, 0.0f,   7.0f,  2.0f, 1.0f, false, false, true },
    { ParamId::Ams,            "ams",              "Amp Mod Sensitivity",  "AMS",      ParamGroup::GlobalLfo, 0.0f,   3.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::LfoFreq,        "lfo_freq",         "LFO Speed",            "LFO FRQ",  ParamGroup::GlobalLfo, 0.0f, 255.0f, 46.0f, 1.0f, false, false, true },
    { ParamId::LfoPmd,         "lfo_pmd",          "LFO Pitch Depth",      "PMD",      ParamGroup::GlobalLfo, 0.0f, 127.0f, 31.0f, 1.0f, false, false, true },
    { ParamId::LfoAmd,         "lfo_amd",          "LFO Amp Depth",        "AMD",      ParamGroup::GlobalLfo, 0.0f, 127.0f, 11.0f, 1.0f, false, false, true },
    { ParamId::LfoWave,        "lfo_wave",         "LFO Waveform",         "LFO WAV",  ParamGroup::GlobalLfo, 0.0f,   3.0f,  2.0f, 1.0f, false, false, false },
    { ParamId::Vdt,            "vdt",              "Vibrato Delay Time",   "VDT",      ParamGroup::GlobalLfo, 0.0f, 127.0f,  0.0f, 1.0f, false, false, true },
    { ParamId::PitchBendRange, "pitch_bend_range", "Pitch Bend Range (ST)","PB RNG",   ParamGroup::GlobalLfo, -12.0f, 12.0f, 1.0f, 1.0f, false, false, false },

    // Hardware Effects
    { ParamId::FxVibrato,       "fx_vibrato",       "Vibrato",          "VIBRATO",  ParamGroup::Effects, 0.0f, 1.0f, 1.0f, 1.0f, true,  false, false },
    { ParamId::FxSustain,       "fx_sustain",       "Sustain",          "SUSTAIN",  ParamGroup::Effects, 0.0f, 1.0f, 0.0f, 1.0f, true,  false, false },
    { ParamId::FxReverb,        "fx_reverb",        "EG Reverb",        "REVERB",   ParamGroup::Effects, 0.0f, 1.0f, 0.0f, 1.0f, true,  false, false },
    { ParamId::FxPortamento,    "fx_portamento",    "Portamento",       "PORTA",    ParamGroup::Effects, 0.0f, 1.0f, 0.0f, 1.0f, true,  false, false },
    { ParamId::PortamentoSpeed, "portamento_speed", "Portamento Speed", "PRT SPD",  ParamGroup::Effects, 1.0f, 5.0f, 3.0f, 1.0f, false, false, false },
    { ParamId::FxChorus,        "fx_chorus",        "Stereo Chorus",    "CHORUS",   ParamGroup::Effects, 0.0f, 1.0f, 0.0f, 1.0f, true,  false, false },
    { ParamId::FxDuet,          "fx_duet",          "Duet",             "DUET",     ParamGroup::Effects, 0.0f, 1.0f, 0.0f, 1.0f, true,  false, false },

    // Mixer & Global
    { ParamId::AnalogLpf,    "analog_lpf",    "Analog Output LPF", "LPF",    ParamGroup::Mixer, 0.0f, 1.0f, 1.0f, 1.0f,  true,  false, false },
    { ParamId::FmLevel,      "fm_level",      "FM Synth Level",    "FM LVL", ParamGroup::Mixer, 0.0f, 1.5f, 1.0f, 0.01f, false, true,  false },
    { ParamId::DrumLevel,    "drum_level",    "PCM Drum Level",    "DRM LVL",ParamGroup::Mixer, 0.0f, 1.5f, 1.0f, 0.01f, false, true,  false },
    { ParamId::MasterVolume, "master_volume", "Master Volume",     "VOLUME", ParamGroup::Mixer, 0.0f, 1.5f, 0.90f,0.01f, false, true,  false },

    // Selectors
    { ParamId::Voice,   "voice",    "Voice",        "VOICE", ParamGroup::Select, 0.0f, 99.0f, 0.0f, 1.0f, false, false, false },
    { ParamId::Style,   "style",    "Style",        "STYLE", ParamGroup::Select, 0.0f, 99.0f, 0.0f, 1.0f, false, false, false },
    { ParamId::DrumSet, "drum_set", "Drum Pad Set", "SET",   ParamGroup::Select, 0.0f,  3.0f, 0.0f, 1.0f, false, false, false },
}};

inline const ParamSpec& paramSpec(ParamId id) noexcept {
    const int idx = std::clamp(static_cast<int>(id), 0, kParamCount - 1);
    return kParamSpecs[static_cast<size_t>(idx)];
}

inline int decodeSignedDt1(uint8_t regByte) noexcept {
    const int mag = (regByte >> 4) & 0x07;
    const bool neg = (regByte & 0x80u) != 0;
    return neg ? -mag : mag;
}

inline uint8_t encodeSignedDt1(uint8_t existingByte, int signedDt1) noexcept {
    const int clamped = std::clamp(signedDt1, -7, 7);
    const uint8_t mag = static_cast<uint8_t>(std::abs(clamped)) & 0x07u;
    const uint8_t sign = (clamped < 0) ? 0x80u : 0x00u;
    return uint8_t((existingByte & 0x0Fu) | (mag << 4) | sign);
}

inline int readPatchParam(const VoicePatch& p, ParamId id) noexcept {
    const auto& b = p.bytes;
    switch (id) {
        case ParamId::Op1Mul:   return b[1] & 0x0Fu;
        case ParamId::Op1Dt1:   return decodeSignedDt1(b[1]);
        case ParamId::Op1Dt2:   return (b[9] & 0x40u) != 0 ? 1 : 0;
        case ParamId::Op1Tl:    return std::clamp(99 - int(b[3] & 0x7Fu), 0, 99);
        case ParamId::Op1Sin:   return (b[11] >> 6) & 0x03u;
        case ParamId::Op1Ar:    return b[7] & 0x3Fu;
        case ParamId::Op1D1r:   return b[9] & 0x3Fu;
        case ParamId::Op1D1l:   return (b[13] >> 4) & 0x0Fu;
        case ParamId::Op1D2r:   return b[11] & 0x3Fu;
        case ParamId::Op1Rr:    return b[13] & 0x0Fu;
        case ParamId::Op1Srr:   return b[20] & 0x0Fu;
        case ParamId::Op1Rks:   return (b[7] >> 6) & 0x03u;
        case ParamId::Op1LksHi: return (b[5] >> 4) & 0x0Fu;
        case ParamId::Op1LksLo: return b[5] & 0x0Fu;
        case ParamId::Op1AmEn:  return (b[9] & 0x80u) != 0 ? 1 : 0;

        case ParamId::Op2Mul:   return b[2] & 0x0Fu;
        case ParamId::Op2Dt1:   return decodeSignedDt1(b[2]);
        case ParamId::Op2Dt2:   return (b[10] & 0x40u) != 0 ? 1 : 0;
        case ParamId::Op2Tl:    return std::clamp(99 - int(b[4] & 0x7Fu), 0, 99);
        case ParamId::Op2Sin:   return (b[12] >> 6) & 0x03u;
        case ParamId::Op2Ar:    return b[8] & 0x3Fu;
        case ParamId::Op2D1r:   return b[10] & 0x3Fu;
        case ParamId::Op2D1l:   return (b[14] >> 4) & 0x0Fu;
        case ParamId::Op2D2r:   return b[12] & 0x3Fu;
        case ParamId::Op2Rr:    return b[14] & 0x0Fu;
        case ParamId::Op2Srr:   return b[21] & 0x0Fu;
        case ParamId::Op2Rks:   return (b[8] >> 6) & 0x03u;
        case ParamId::Op2LksHi: return (b[6] >> 4) & 0x0Fu;
        case ParamId::Op2LksLo: return b[6] & 0x0Fu;
        case ParamId::Op2AmEn:  return (b[10] & 0x80u) != 0 ? 1 : 0;

        case ParamId::Feedback: return (b[15] >> 3) & 0x07u;
        case ParamId::Pms:      return (b[16] >> 4) & 0x07u;
        case ParamId::Ams:      return b[16] & 0x03u;
        case ParamId::LfoFreq:  return b[19];
        case ParamId::LfoPmd:   return b[17] & 0x7Fu;
        case ParamId::LfoAmd:   return b[18] & 0x7Fu;
        case ParamId::Vdt:      return b[22] & 0x7Fu;
        default:                return 0;
    }
}

// Writes one single parameter into VoicePatch while preserving all undocumented hardware bits.
inline void writePatchParam(VoicePatch& p, ParamId id, int val) noexcept {
    auto& b = p.bytes;
    switch (id) {
        case ParamId::Op1Mul:   b[1] = uint8_t((b[1] & 0xF0u) | uint8_t(std::clamp(val, 0, 15))); return;
        case ParamId::Op1Dt1:   b[1] = encodeSignedDt1(b[1], val); return;
        case ParamId::Op1Dt2:   b[9] = uint8_t((b[9] & ~0x40u) | (val != 0 ? 0x40u : 0x00u)); return;
        case ParamId::Op1Tl: {
            const int cl = std::clamp(val, 0, 99);
            const uint8_t raw = (cl == 0) ? 0x7Fu : uint8_t(99 - cl);
            b[3] = uint8_t((b[3] & 0x80u) | raw);
            return;
        }
        case ParamId::Op1Sin:   b[11] = uint8_t((b[11] & 0x3Fu) | uint8_t((std::clamp(val, 0, 3) & 3) << 6)); return;
        case ParamId::Op1Ar:    b[7]  = uint8_t((b[7]  & 0xC0u) | uint8_t(std::clamp(val, 0, 63))); return;
        case ParamId::Op1D1r:   b[9]  = uint8_t((b[9]  & 0xC0u) | uint8_t(std::clamp(val, 0, 63))); return;
        case ParamId::Op1D1l:   b[13] = uint8_t((b[13] & 0x0Fu) | uint8_t((std::clamp(val, 0, 15) & 0x0F) << 4)); return;
        case ParamId::Op1D2r:   b[11] = uint8_t((b[11] & 0xC0u) | uint8_t(std::clamp(val, 0, 63))); return;
        case ParamId::Op1Rr:    b[13] = uint8_t((b[13] & 0xF0u) | uint8_t(std::clamp(val, 0, 15))); return;
        case ParamId::Op1Srr:   b[20] = uint8_t((b[20] & 0xF0u) | uint8_t(std::clamp(val, 0, 15))); return;
        case ParamId::Op1Rks:   b[7]  = uint8_t((b[7]  & 0x3Fu) | uint8_t((std::clamp(val, 0, 3) & 3) << 6)); return;
        case ParamId::Op1LksHi: b[5]  = uint8_t((b[5]  & 0x0Fu) | uint8_t((std::clamp(val, 0, 15) & 0x0F) << 4)); return;
        case ParamId::Op1LksLo: b[5]  = uint8_t((b[5]  & 0xF0u) | uint8_t(std::clamp(val, 0, 15))); return;
        case ParamId::Op1AmEn:  b[9]  = uint8_t((b[9]  & ~0x80u) | (val != 0 ? 0x80u : 0x00u)); return;

        case ParamId::Op2Mul:   b[2] = uint8_t((b[2] & 0xF0u) | uint8_t(std::clamp(val, 0, 15))); return;
        case ParamId::Op2Dt1:   b[2] = encodeSignedDt1(b[2], val); return;
        case ParamId::Op2Dt2:   b[10] = uint8_t((b[10] & ~0x40u) | (val != 0 ? 0x40u : 0x00u)); return;
        case ParamId::Op2Tl: {
            const int cl = std::clamp(val, 0, 99);
            const uint8_t raw = (cl == 0) ? 0x7Fu : uint8_t(99 - cl);
            b[4] = uint8_t((b[4] & 0x80u) | raw);
            return;
        }
        case ParamId::Op2Sin:   b[12] = uint8_t((b[12] & 0x3Fu) | uint8_t((std::clamp(val, 0, 3) & 3) << 6)); return;
        case ParamId::Op2Ar:    b[8]  = uint8_t((b[8]  & 0xC0u) | uint8_t(std::clamp(val, 0, 63))); return;
        case ParamId::Op2D1r:   b[10] = uint8_t((b[10] & 0xC0u) | uint8_t(std::clamp(val, 0, 63))); return;
        case ParamId::Op2D1l:   b[14] = uint8_t((b[14] & 0x0Fu) | uint8_t((std::clamp(val, 0, 15) & 0x0F) << 4)); return;
        case ParamId::Op2D2r:   b[12] = uint8_t((b[12] & 0xC0u) | uint8_t(std::clamp(val, 0, 63))); return;
        case ParamId::Op2Rr:    b[14] = uint8_t((b[14] & 0xF0u) | uint8_t(std::clamp(val, 0, 15))); return;
        case ParamId::Op2Srr:   b[21] = uint8_t((b[21] & 0xF0u) | uint8_t(std::clamp(val, 0, 15))); return;
        case ParamId::Op2Rks:   b[8]  = uint8_t((b[8]  & 0x3Fu) | uint8_t((std::clamp(val, 0, 3) & 3) << 6)); return;
        case ParamId::Op2LksHi: b[6]  = uint8_t((b[6]  & 0x0Fu) | uint8_t((std::clamp(val, 0, 15) & 0x0F) << 4)); return;
        case ParamId::Op2LksLo: b[6]  = uint8_t((b[6]  & 0xF0u) | uint8_t(std::clamp(val, 0, 15))); return;
        case ParamId::Op2AmEn:  b[10] = uint8_t((b[10] & ~0x80u) | (val != 0 ? 0x80u : 0x00u)); return;

        case ParamId::Feedback: b[15] = uint8_t((b[15] & 0xC7u) | 0x40u | uint8_t((std::clamp(val, 0, 7) & 7) << 3)); return;
        case ParamId::Pms:      b[16] = uint8_t((b[16] & 0x8Fu) | 0x08u | uint8_t((std::clamp(val, 0, 7) & 7) << 4)); return;
        case ParamId::Ams:      b[16] = uint8_t((b[16] & 0xFCu) | 0x08u | uint8_t(std::clamp(val, 0, 3) & 3)); return;
        case ParamId::LfoFreq:  b[19] = uint8_t(std::clamp(val, 0, 255)); return;
        case ParamId::LfoPmd:   b[17] = uint8_t(0x80u | uint8_t(std::clamp(val, 0, 127))); return;
        case ParamId::LfoAmd:   b[18] = uint8_t(std::clamp(val, 0, 127) & 0x7Fu); return;
        case ParamId::Vdt:      b[22] = uint8_t((b[22] & 0x80u) | uint8_t(std::clamp(val, 0, 127))); return;
        default: return;
    }
}

inline std::string formatParamValue(ParamId id, float val) {
    char buf[32]{};
    const auto& sp = paramSpec(id);
    if (sp.isBool)
        return (val >= 0.5f) ? "ON" : "OFF";
    if (id == ParamId::Op1Mul || id == ParamId::Op2Mul) {
        const int m = int(std::lround(val));
        if (m == 0)
            return "x0.5";
        std::snprintf(buf, sizeof(buf), "x%d", m);
        return buf;
    }
    if (id == ParamId::Op1Dt1 || id == ParamId::Op2Dt1) {
        const int d = int(std::lround(val));
        std::snprintf(buf, sizeof(buf), "%+d", d);
        return buf;
    }
    if (id == ParamId::Op1Sin || id == ParamId::Op2Sin) {
        static constexpr const char* kW[4] = { "SINE", "SIN^2", "HALF", "HALF^2" };
        return kW[std::clamp(int(std::lround(val)), 0, 3)];
    }
    if (id == ParamId::LfoWave) {
        static constexpr const char* kL[4] = { "SAW", "SQR", "TRI", "NOISE" };
        return kL[std::clamp(int(std::lround(val)), 0, 3)];
    }
    if (id == ParamId::PitchBendRange) {
        const int r = std::clamp(int(std::lround(val)), -12, 12);
        std::snprintf(buf, sizeof(buf), r > 0 ? "+%d ST" : "%d ST", r);
        return buf;
    }
    if (id == ParamId::DrumSet) {
        static constexpr const char* kSets[4] = { "SET A", "SET B", "SET C", "SET D" };
        return kSets[std::clamp(int(std::lround(val)), 0, 3)];
    }
    if (sp.isFloat) {
        std::snprintf(buf, sizeof(buf), "%d%%", int(std::lround(val * 100.0f)));
        return buf;
    }
    std::snprintf(buf, sizeof(buf), "%d", int(std::lround(val)));
    return buf;
}

// Visual-order mapping of the 6 hardware Digital Synthesizer buttons to Pss680Board R5 B0..5.
// Hardware R5 B3 = TOTAL LEVEL [8], R5 B4 = F.B. LEVEL [6], R5 B5 = MOD. LEVEL [7].
inline constexpr int visualSynthButtonToHardwareIdx(int visualIdx0to5) noexcept {
    constexpr std::array<int, 6> kMap = { 0, 1, 2, 4, 5, 3 };
    if (visualIdx0to5 < 0 || visualIdx0to5 > 5)
        return 0;
    return kMap[static_cast<size_t>(visualIdx0to5)];
}

enum class DroppedFileKind : uint8_t {
    Unsupported = 0,
    Sysex,
    Midi,
    PatchState,
    RomBinary,
    ArchiveZip
};

inline DroppedFileKind classifyFileExtension(const std::string& lowerExt) noexcept {
    if (lowerExt == ".syx")
        return DroppedFileKind::Sysex;
    if (lowerExt == ".mid" || lowerExt == ".midi")
        return DroppedFileKind::Midi;
    if (lowerExt == ".pss680patch" || lowerExt == ".xml")
        return DroppedFileKind::PatchState;
    if (lowerExt == ".bin" || lowerExt == ".rom")
        return DroppedFileKind::RomBinary;
    if (lowerExt == ".zip")
        return DroppedFileKind::ArchiveZip;
    return DroppedFileKind::Unsupported;
}

} // namespace pss680
