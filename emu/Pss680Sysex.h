#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pss680 {

// Full 33-byte logical payload of a Yamaha PSS-680 Format 00H voice dump:
// bytes[0] = bank slot (0..4), bytes[1..32] = YM3420 32-byte voice structure.
// Keeping all 33 bytes preserves undocumented hardware bits on round-trip.
struct VoicePatch {
    std::array<uint8_t, 33> bytes{};

    uint8_t slot() const noexcept { return bytes[0]; }
    void setSlot(uint8_t s) noexcept { bytes[0] = s; }

    std::array<uint8_t, 32> voice32() const noexcept {
        std::array<uint8_t, 32> out{};
        for (size_t i = 0; i < 32; ++i)
            out[i] = bytes[i + 1];
        return out;
    }

    void setVoice32(const std::array<uint8_t, 32>& v32) noexcept {
        for (size_t i = 0; i < 32; ++i)
            bytes[i + 1] = v32[i];
    }

    static VoicePatch makeDefault(uint8_t bankSlot = 0) noexcept {
        VoicePatch p;
        p.bytes.fill(0);
        p.bytes[0]  = bankSlot;
        p.bytes[1]  = 0x01; // OP1 MUL=1
        p.bytes[2]  = 0x01; // OP2 MUL=1
        p.bytes[3]  = 0x1C; // OP1 TL=28
        p.bytes[4]  = 0x14; // OP2 TL=20
        p.bytes[5]  = 0x47; // OP1 LKS
        p.bytes[6]  = 0x00; // OP2 LKS
        p.bytes[7]  = 0x27; // OP1 AR=39
        p.bytes[8]  = 0x2F; // OP2 AR=47
        p.bytes[9]  = 0x0B; // OP1 D1R=11
        p.bytes[10] = 0x15; // OP2 D1R=21
        p.bytes[11] = 0x00; // OP1 SIN=0, D2R=0
        p.bytes[12] = 0x00; // OP2 SIN=0, D2R=0
        p.bytes[13] = 0x17; // OP1 D1L=1, RR=7
        p.bytes[14] = 0x0A; // OP2 D1L=0, RR=10
        p.bytes[15] = 0x78; // HW outEnable(0x40) | FB=7
        p.bytes[16] = 0x28; // PMS=2 | HW flag(0x08) | AMS=0
        p.bytes[17] = 0x9F; // LFO PMD=31
        p.bytes[18] = 0x0B; // LFO AMD=11
        p.bytes[19] = 0x2E; // LFO Freq
        p.bytes[20] = 0xF3; // OP1 SRR=3
        p.bytes[21] = 0xF6; // OP2 SRR=6
        p.bytes[22] = 0x00; // VDT=0
        p.bytes[24] = 0x80; // Default Vibrato ON
        return p;
    }
};

struct SysexParseResult {
    std::vector<VoicePatch> voices;
    int format01Count = 0; // Song Memory Melody
    int format02Count = 0; // Song Memory Chords
    int format03Count = 0; // Custom Drummer
    int rejectedCount = 0;
};

namespace sysex {

inline constexpr size_t kVoiceSysexSize = 72;

// Yamaha 7-bit two's-complement checksum over 66 MSB-first data nibbles.
uint8_t computeChecksum(const uint8_t* data, size_t count) noexcept;

// Encode a 33-byte VoicePatch into a strict 72-byte Format 00H packet.
std::array<uint8_t, kVoiceSysexSize> encode72(const VoicePatch& patch) noexcept;

// Decode a strict 72-byte Format 00H packet; rejects any nibble > 0x0F or bad checksum.
bool decode72(const uint8_t* data, size_t len, VoicePatch& outPatch, bool acceptAnySlot = true) noexcept;

// Parse concatenated .syx files or 12-frame PSS-680 Bulk Dumps (00H/01H/02H/03H).
SysexParseResult parseRawSysexStream(const uint8_t* data, size_t len);

// Detect and extract Yamaha PSS-680 SysEx frames from Standard MIDI Files (.mid).
bool isStandardMidiFile(const uint8_t* data, size_t len) noexcept;
SysexParseResult parseStandardMidiFile(const uint8_t* data, size_t len);

// Build a synthetic 12-frame ~13,190 B PSS-680 Bulk Dump (5x00H + 1x01H + 5x02H + 1x03H).
std::vector<uint8_t> buildSyntheticBulkDump(const std::array<VoicePatch, 5>& banks);

} // namespace sysex
} // namespace pss680
