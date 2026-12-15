#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace pss680 {

// Hardware-level Yamaha YM3419B ("RYP7") 32-Wave PCM Drum Synthesizer.
// Interfaces with external 256 KB parallel Wave ROM (XE405B00_wave.bin).
//
// Wave ROM header table ($00000..$00041): 33 little-endian 16-bit entries ptr[0..32]:
//   start_byte = (ptr[i] & ~1) * 8   (byte 0 is 0x00 header; PCM starts at start_byte + 1)
//   end_byte   = (ptr[i+1] & ~1) * 8
//   is_8bit    = (ptr[i] & 1) != 0   (1 = 8-bit linear signed, 0 = 12-bit packed signed)
//
// Native playback rate: 23,800 Hz (verified against reference lossless wave transcodes).
// CPU Bus Interface ($1000..$1002):
//   $1001: pan (bits 7..5, 0..7) | atten (bits 4..0, 0=0dB max, 31=mute)
//   $1002: wave_id (bits 5..0, 0..31) | flag (bit 6)
//   $1000: channel trigger (0..7) — latches $1001/$1002 and starts playback on channel!
class Ym3419Ryp7 {
public:
    static constexpr double kSampleRate  = 23800.0;
    static constexpr int    kNumChannels = 8;
    static constexpr int    kNumWaves    = 32;

    struct DecodedWave {
        std::vector<int16_t> samples; // exact 16-bit PCM matching hardware DAC
        bool is8Bit = false;
    };

    struct Channel {
        bool     active  = false;
        uint8_t  waveId  = 0;
        uint8_t  pan     = 3;     // 0..7 (0=hard L, 3/4=center, 7=hard R)
        uint8_t  atten   = 0x1F;  // 0..31 (0=loudest, 31=mute)
        double   pos     = 0.0;   // fractional sample position in wave
        float    gainL   = 0.0f;
        float    gainR   = 0.0f;
        uint64_t triggerSeq = 0;
    };

    Ym3419Ryp7() = default;

    bool loadWaveRom(const uint8_t* data, size_t size);
    void reset();

    // CPU memory-mapped writes ($1000..$1002 -> offset 0..2)
    void writeReg(uint8_t offset, uint8_t val);

    // Advance one sample at hostSampleRate and output stereo PCM mix
    void clockSample(double hostSampleRate, float& outL, float& outR);

    // Inspection / verification helpers
    bool hasWaveRom() const { return romLoaded_; }
    const DecodedWave& wave(int id) const { return waves_[id]; }
    const Channel& channel(int ch) const { return channels_[ch]; }
    uint8_t activeChannelMask() const;
    uint32_t lastTriggeredWaveMask() const { return recentWaveMask_; }
    void clearRecentWaveMask() { recentWaveMask_ = 0; }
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
