#include "emu/Ym3419Ryp7.h"
#include <algorithm>
#include <cmath>

namespace pss680 {

bool Ym3419Ryp7::loadWaveRom(const uint8_t* data, size_t size) {
    if (!data || size < 0x100) return false;

    std::array<uint16_t, kNumWaves + 1> ptrs{};
    for (int i = 0; i <= kNumWaves; ++i) {
        ptrs[i] = uint16_t(data[i * 2]) | (uint16_t(data[i * 2 + 1]) << 8);
    }

    for (int i = 0; i < kNumWaves; ++i) {
        uint16_t p0 = ptrs[i];
        uint16_t p1 = ptrs[i + 1];
        bool is8 = (p0 & 1u) != 0;
        size_t a0 = size_t(p0 & 0xFFFEu) * 8u;
        size_t a1 = size_t(p1 & 0xFFFEu) * 8u;
        if (a0 >= size || a1 > size || a1 <= a0 + 1) {
            waves_[i].samples.clear();
            waves_[i].is8Bit = is8;
            continue;
        }

        auto& out = waves_[i].samples;
        waves_[i].is8Bit = is8;
        out.clear();

        if (is8) {
            // 8-bit signed linear PCM (starts at a0 + 1 after 0x00 header byte)
            out.reserve(a1 - (a0 + 1));
            for (size_t pos = a0 + 1; pos < a1; ++pos) {
                uint8_t b = data[pos];
                int16_t s = static_cast<int16_t>((uint16_t(b) << 8) | uint16_t(b));
                out.push_back(s);
            }
        } else {
            // 12-bit packed signed PCM (starts at a0 + 1 after 0x00 header byte)
            // Every 3 bytes decode 2 samples:
            //   s0 = sign_ext12((b0 << 4) | (b1 & 0x0F)) << 4
            //   s1 = sign_ext12((b2 << 4) | (b1 >> 4))   << 4
            // A trailing 2-byte pair at the end decodes the final odd sample s0.
            size_t len = a1 - (a0 + 1);
            out.reserve((len * 2) / 3 + 2);
            size_t pos = a0 + 1;
            while (pos + 2 < a1) {
                uint8_t b0 = data[pos];
                uint8_t b1 = data[pos + 1];
                uint8_t b2 = data[pos + 2];
                int16_t s0 = static_cast<int16_t>(((uint16_t(b0) << 4) | uint16_t(b1 & 0x0Fu)) << 4);
                int16_t s1 = static_cast<int16_t>(((uint16_t(b2) << 4) | uint16_t(b1 >> 4)) << 4);
                out.push_back(s0);
                out.push_back(s1);
                pos += 3;
            }
            if (pos + 1 < a1) {
                uint8_t b0 = data[pos];
                uint8_t b1 = data[pos + 1];
                int16_t s0 = static_cast<int16_t>(((uint16_t(b0) << 4) | uint16_t(b1 & 0x0Fu)) << 4);
                out.push_back(s0);
            }
        }
    }

    romLoaded_ = true;
    reset();
    return true;
}

void Ym3419Ryp7::reset() {
    channels_.fill(Channel{});
    latchPanAtten_ = 0x1F;
    latchWave_ = 0x00;
    recentWaveMask_ = 0;
    triggerCount_ = 0;
}

void Ym3419Ryp7::computePanAttenGains(uint8_t pan, uint8_t atten, float& gainL, float& gainR) {
    if (atten >= 31) {
        gainL = 0.0f;
        gainR = 0.0f;
        return;
    }
    // Yamaha 5-bit logarithmic attenuation (~1.5 dB per step, 0 = 0 dB, 30 = -45 dB)
    float vol = std::pow(10.0f, (-1.5f * float(atten)) / 20.0f);

    // 3-bit stereo pan law (pan 0..7; firmware $C20E uses 1..6 with 3 & 4 centered!)
    // Map 0 -> full L, 3.5 -> center, 7 -> full R with equal-power curve
    float p = std::clamp(float(pan) / 7.0f, 0.0f, 1.0f);
    constexpr float kHalfPi = 1.57079632679f;
    gainL = vol * std::cos(p * kHalfPi);
    gainR = vol * std::sin(p * kHalfPi);
}

void Ym3419Ryp7::writeReg(uint8_t offset, uint8_t val) {
    if (offset == 1) {
        latchPanAtten_ = val;
    } else if (offset == 2) {
        latchWave_ = val;
    } else if (offset == 0) {
        int ch = val & 0x07;
        uint8_t pan   = (latchPanAtten_ >> 5) & 0x07u;
        uint8_t atten = latchPanAtten_ & 0x1Fu;
        uint8_t waveId = latchWave_ & 0x3Fu;

        Channel& c = channels_[ch];
        c.pan = pan;
        c.atten = atten;
        c.waveId = waveId;
        computePanAttenGains(pan, atten, c.gainL, c.gainR);

        if (atten >= 31 || !romLoaded_ || waveId >= kNumWaves || waves_[waveId].samples.empty()) {
            c.active = false;
            return;
        }
        c.active = true;
        c.pos = 0.0;
        c.triggerSeq = ++triggerCount_;
        recentWaveMask_ |= (1u << waveId);
    }
}

void Ym3419Ryp7::clockSample(double hostSampleRate, float& outL, float& outR) {
    outL = 0.0f;
    outR = 0.0f;
    if (!romLoaded_ || hostSampleRate <= 0.0) return;

    const double step = kSampleRate / hostSampleRate;

    for (int i = 0; i < kNumChannels; ++i) {
        Channel& c = channels_[i];
        if (!c.active) continue;

        const auto& smp = waves_[c.waveId].samples;
        const size_t n = smp.size();
        size_t idx = static_cast<size_t>(c.pos);
        if (idx >= n) {
            c.active = false;
            continue;
        }

        // Linear interpolation between adjacent 23.8 kHz ROM samples
        float frac = static_cast<float>(c.pos - double(idx));
        float s0 = float(smp[idx]) * (1.0f / 32768.0f);
        float s1 = (idx + 1 < n) ? (float(smp[idx + 1]) * (1.0f / 32768.0f)) : 0.0f;
        float s = s0 + (s1 - s0) * frac;

        outL += s * c.gainL;
        outR += s * c.gainR;

        c.pos += step;
        if (c.pos >= double(n)) {
            c.active = false;
        }
    }

    // Balance drum bus naturally against the 12-voice YM3420 FM bus
    constexpr float kDrumMix = 0.62f;
    outL *= kDrumMix;
    outR *= kDrumMix;
}

uint8_t Ym3419Ryp7::activeChannelMask() const {
    uint8_t mask = 0;
    for (int i = 0; i < kNumChannels; ++i) {
        if (channels_[i].active) mask |= uint8_t(1u << i);
    }
    return mask;
}

} // namespace pss680
