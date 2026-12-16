#include "emu/Ym3419Ryp7.h"
#include <algorithm>
#include <cmath>

namespace pss680 {

namespace {

void decodeWave8Bit(const uint8_t* data, size_t start, size_t end, std::vector<int16_t>& out) {
    out.reserve(end - start);
    for (size_t pos = start; pos < end; ++pos) {
        const uint8_t b = data[pos];
        out.push_back(static_cast<int16_t>((uint16_t(b) << 8) | uint16_t(b)));
    }
}

void decodeWave12Bit(const uint8_t* data, size_t start, size_t end, std::vector<int16_t>& out) {
    const size_t len = end - start;
    out.reserve((len * 2) / 3 + 2);
    size_t pos = start;
    while (pos + 2 < end) {
        const uint8_t b0 = data[pos];
        const uint8_t b1 = data[pos + 1];
        const uint8_t b2 = data[pos + 2];
        const int16_t s0 = static_cast<int16_t>(((uint16_t(b0) << 4) | uint16_t(b1 & 0x0Fu)) << 4);
        const int16_t s1 = static_cast<int16_t>(((uint16_t(b2) << 4) | uint16_t(b1 >> 4)) << 4);
        out.push_back(s0);
        out.push_back(s1);
        pos += 3;
    }
    if (pos + 1 < end) {
        const uint8_t b0 = data[pos];
        const uint8_t b1 = data[pos + 1];
        const int16_t s0 = static_cast<int16_t>(((uint16_t(b0) << 4) | uint16_t(b1 & 0x0Fu)) << 4);
        out.push_back(s0);
    }
}

} // namespace

bool Ym3419Ryp7::loadWaveRom(const uint8_t* data, size_t size) {
    if (!data || size < 0x100)
        return false;

    std::array<uint16_t, kNumWaves + 1> ptrs{};
    for (int i = 0; i <= kNumWaves; ++i) {
        ptrs[static_cast<size_t>(i)] = uint16_t(data[i * 2]) | (uint16_t(data[i * 2 + 1]) << 8);
    }

    for (int i = 0; i < kNumWaves; ++i) {
        const uint16_t p0 = ptrs[static_cast<size_t>(i)];
        const uint16_t p1 = ptrs[static_cast<size_t>(i + 1)];
        const bool is8 = (p0 & 1u) != 0;
        const size_t a0 = size_t(p0 & 0xFFFEu) * 8u;
        const size_t a1 = size_t(p1 & 0xFFFEu) * 8u;
        auto& waveSlot = waves_[static_cast<size_t>(i)];
        waveSlot.is8Bit = is8;
        waveSlot.samples.clear();

        if (a0 >= size || a1 > size || a1 <= a0 + 1)
            continue;
        if (is8) {
            decodeWave8Bit(data, a0 + 1, a1, waveSlot.samples);
            continue;
        }
        decodeWave12Bit(data, a0 + 1, a1, waveSlot.samples);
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

void Ym3419Ryp7::allChannelsOff() {
    for (auto& c : channels_)
        c.active = false;
}

void Ym3419Ryp7::computePanAttenGains(uint8_t pan, uint8_t atten, float& gainL, float& gainR) {
    if (atten >= 31) {
        gainL = 0.0f;
        gainR = 0.0f;
        return;
    }
    const float vol = std::pow(10.0f, (-1.5f * float(atten)) / 20.0f);
    const float p = std::clamp(float(pan) / 7.0f, 0.0f, 1.0f);
    constexpr float kHalfPi = 1.57079632679f;
    gainL = vol * std::cos(p * kHalfPi);
    gainR = vol * std::sin(p * kHalfPi);
}

void Ym3419Ryp7::writeReg(uint8_t offset, uint8_t val) {
    if (offset == 1) {
        latchPanAtten_ = val;
        return;
    }
    if (offset == 2) {
        latchWave_ = val;
        return;
    }
    if (offset != 0)
        return;

    const int ch = val & 0x07;
    const uint8_t pan   = (latchPanAtten_ >> 5) & 0x07u;
    const uint8_t atten = latchPanAtten_ & 0x1Fu;
    const uint8_t waveId = latchWave_ & 0x3Fu;
    const bool halfSpeed = (latchWave_ & 0x40u) != 0;

    Channel& c = channels_[static_cast<size_t>(ch)];
    c.pan = pan;
    c.atten = atten;
    c.waveId = waveId;
    c.halfSpeed = halfSpeed;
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

void Ym3419Ryp7::clockSample(double hostSampleRate, float& outL, float& outR) {
    outL = 0.0f;
    outR = 0.0f;
    if (!romLoaded_ || hostSampleRate <= 0.0)
        return;

    const double step = kSampleRate / hostSampleRate;

    for (int i = 0; i < kNumChannels; ++i) {
        Channel& c = channels_[static_cast<size_t>(i)];
        if (!c.active)
            continue;

        const auto& smp = waves_[c.waveId].samples;
        const size_t n = smp.size();
        const size_t idx = static_cast<size_t>(c.pos);
        if (idx >= n) {
            c.active = false;
            continue;
        }

        const float frac = static_cast<float>(c.pos - double(idx));
        const float s0 = float(smp[idx]) * (1.0f / 32768.0f);
        const float s1 = (idx + 1 < n) ? (float(smp[idx + 1]) * (1.0f / 32768.0f)) : 0.0f;
        const float s = s0 + (s1 - s0) * frac;

        outL += s * c.gainL;
        outR += s * c.gainR;

        c.pos += c.halfSpeed ? (step * 0.5) : step;
        if (c.pos >= double(n))
            c.active = false;
    }

    constexpr float kDrumMix = 0.62f;
    outL *= kDrumMix;
    outR *= kDrumMix;
}

uint8_t Ym3419Ryp7::activeChannelMask() const {
    uint8_t mask = 0;
    for (int i = 0; i < kNumChannels; ++i) {
        if (channels_[static_cast<size_t>(i)].active)
            mask |= uint8_t(1u << i);
    }
    return mask;
}

} // namespace pss680
