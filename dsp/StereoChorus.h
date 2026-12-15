#pragma once
#include <vector>

namespace pss680 {

// Analog Stereo Chorus circuit on the Yamaha PSS-680 analog board,
// switched directly by YM3420 Port D bit 0 ($031B & 0x01).
// Uses dual opposing-phase triangle-modulated BBD-style delay lines (~6.5 ms +/- 2.1 ms @ 0.85 Hz)
// with gentle analog LPF (~9 kHz) and clickless 10 ms enable/disable crossfade.
class StereoChorus {
public:
    StereoChorus() = default;

    void prepare(double sampleRate);
    void reset();
    void setEnabled(bool enabled) { enabled_ = enabled; }
    bool isEnabled() const { return enabled_; }

    void processSample(float monoIn, float& outL, float& outR);

private:
    float readDelay(float delaySamples) const;

    double sampleRate_ = 48000.0;
    std::vector<float> buf_;
    int   writePos_  = 0;
    bool  enabled_   = false;
    float mix_       = 0.0f;
    float mixCoeff_  = 0.002f;
    double lfoPhase_ = 0.0;
    double lfoInc_   = 0.0;
    float lpL_       = 0.0f;
    float lpR_       = 0.0f;
    float lpAlpha_   = 0.5f;
};

} // namespace pss680
