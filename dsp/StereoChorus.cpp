#include <cstddef>
#include "dsp/StereoChorus.h"
#include <algorithm>
#include <cmath>

namespace pss680 {

void StereoChorus::prepare(double sampleRate) {
    sampleRate_ = (sampleRate > 8000.0) ? sampleRate : 48000.0;
    // Allocate >= 30 ms delay buffer (power of 2)
    int needed = int(sampleRate_ * 0.035) + 16;
    int sz = 64;
    while (sz < needed) sz <<= 1;
    buf_.assign(size_t(sz), 0.0f);
    writePos_ = 0;

    // 10 ms clickless crossfade coefficient
    mixCoeff_ = float(1.0 - std::exp(-1.0 / (0.008 * sampleRate_)));
    // 0.85 Hz smooth triangle LFO (classic Yamaha PortaSound Stereo Symphonic rate)
    lfoInc_ = 0.85 / sampleRate_;
    // Analog BBD reconstruction ~9 kHz 1-pole LPF
    constexpr double kTwoPi = 6.283185307179586;
    double fc = std::min(9000.0, sampleRate_ * 0.42);
    lpAlpha_ = float(1.0 - std::exp(-kTwoPi * fc / sampleRate_));
    reset();
}

void StereoChorus::reset() {
    std::fill(buf_.begin(), buf_.end(), 0.0f);
    writePos_ = 0;
    mix_ = enabled_ ? 1.0f : 0.0f;
    lfoPhase_ = 0.0;
    lpL_ = 0.0f;
    lpR_ = 0.0f;
}

float StereoChorus::readDelay(float delaySamples) const {
    const int mask = int(buf_.size()) - 1;
    const float maxDelay = float(buf_.size() - 4);
    const float d = std::clamp(delaySamples, 2.0f, maxDelay);
    float rpos = float(writePos_) - d;
    while (rpos < 0.0f) rpos += float(buf_.size());
    const int ip = int(rpos);
    const float frac = rpos - float(ip);
    const float y0 = buf_[size_t((ip - 1) & mask)];
    const float y1 = buf_[size_t(ip & mask)];
    const float y2 = buf_[size_t((ip + 1) & mask)];
    const float y3 = buf_[size_t((ip + 2) & mask)];
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * frac + c2) * frac + c1) * frac + y1;
}

void StereoChorus::processSample(float monoIn, float& outL, float& outR) {
    if (buf_.empty()) {
        outL = monoIn;
        outR = monoIn;
        return;
    }

    const int mask = int(buf_.size()) - 1;
    buf_[size_t(writePos_)] = monoIn;

    // Smooth enable/disable crossfade
    float target = enabled_ ? 1.0f : 0.0f;
    mix_ += (target - mix_) * mixCoeff_;
    if (mix_ < 1e-5f && !enabled_) {
        mix_ = 0.0f;
        writePos_ = (writePos_ + 1) & mask;
        outL = monoIn;
        outR = monoIn;
        return;
    }

    // Dual opposing-phase smooth triangle-sine hybrid LFO (avoids harsh turnaround)
    lfoPhase_ += lfoInc_;
    if (lfoPhase_ >= 1.0) lfoPhase_ -= 1.0;

    auto triWave = [](double ph) -> float {
        double t = (ph < 0.5) ? (ph * 4.0 - 1.0) : (3.0 - ph * 4.0);
        // Gentle rounding at triangle peaks like analog RC integrator LFO
        return float(0.85 * t + 0.15 * std::sin(ph * 6.283185307179586));
    };

    const float modL = triWave(lfoPhase_);
    // triWave(ph + 0.5) == -triWave(ph) exactly (both triangle and sine are odd half-wave symmetric)
    const float modR = -modL;

    float delL = float((0.0068 + 0.0022 * double(modL)) * sampleRate_);
    float delR = float((0.0068 + 0.0022 * double(modR)) * sampleRate_);

    float wetL = readDelay(delL);
    float wetR = readDelay(delR);

    // Analog BBD low-pass warmth
    lpL_ += (wetL - lpL_) * lpAlpha_;
    lpR_ += (wetR - lpR_) * lpAlpha_;
    if (std::abs(lpL_) < 1.0e-24f) lpL_ = 0.0f;
    if (std::abs(lpR_) < 1.0e-24f) lpR_ = 0.0f;

    // Classic Yamaha Stereo Chorus mix (dry + ~45% opposing wet L/R, unity-compensated)
    float dryGain = 1.0f - 0.18f * mix_;
    float wetGain = 0.52f * mix_;
    outL = monoIn * dryGain + lpL_ * wetGain;
    outR = monoIn * dryGain - lpR_ * wetGain; // opposing phase inversion for authentic wide stereo image!

    writePos_ = (writePos_ + 1) & mask;
}

} // namespace pss680
