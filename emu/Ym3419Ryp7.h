#pragma once
#include <cstddef>
#include <array>
#include <cstdint>
#include <vector>

namespace pss680 {

// Hardware-level Yamaha YM3419B ("RYP7") 32-Wave PCM Drum Synthesizer.
// Interfaces with external 256 KB parallel Wave ROM (XE405B00_wave.bin).
// Native playback rate: 23,800 Hz. $1002 bit 6 selects half-speed playback.
class Ym3419Ryp7 {
public:
    static constexpr double kSampleRate  = 23800.0;
    static constexpr int    kNumChannels = 8;
    static constexpr int    kNumWaves    = 32;

    struct DecodedWave {
        std::vector<int16_t> samples;
        bool is8Bit = false;
    };

    struct Channel {
        bool     active    = false;
        bool     halfSpeed = false; // $1002 bit 6
        uint8_t  waveId    = 0;
        uint8_t  pan       = 3;
        uint8_t  atten     = 0x1F;
        double   pos       = 0.0;
        float    gainL     = 0.0f;
        float    gainR     = 0.0f;
        uint64_t triggerSeq = 0;
    };

    Ym3419Ryp7() = default;

    bool loadWaveRom(const uint8_t* data, size_t size);
    void reset();
    void allChannelsOff();

    void writeReg(uint8_t offset, uint8_t val);
    void clockSample(double hostSampleRate, float& outL, float& outR);

    bool hasWaveRom() const { return romLoaded_; }
    const DecodedWave& wave(int id) const { return waves_[static_cast<size_t>(id)]; }
    const Channel& channel(int ch) const { return channels_[static_cast<size_t>(ch)]; }
    uint8_t  activeChannelMask() const;
    uint32_t lastTriggeredWaveMask() const { return recentWaveMask_; }
    void     clearRecentWaveMask() { recentWaveMask_ = 0; }
    uint64_t triggerCount() const { return triggerCount_; }

private:
    static void computePanAttenGains(uint8_t pan, uint8_t atten, float& gainL, float& gainR);

    std::array<DecodedWave, kNumWaves> waves_{};
    std::array<Channel, kNumChannels>  channels_{};
    bool     romLoaded_      = false;
    uint8_t  latchPanAtten_  = 0x1F;
    uint8_t  latchWave_      = 0x00;
    uint32_t recentWaveMask_ = 0;
    uint64_t triggerCount_   = 0;
};

} // namespace pss680
