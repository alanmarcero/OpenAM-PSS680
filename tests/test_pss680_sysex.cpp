#include "emu/Pss680Board.h"
#include "emu/Pss680Names.h"
#include "emu/Pss680Sysex.h"
#include "src/suite/MidiOutFramer.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using namespace pss680;

namespace {

int gFails = 0;

void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok)
        ++gFails;
}

std::vector<uint8_t> readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open())
        return {};
    const auto sz = f.tellg();
    if (sz <= 0)
        return {};
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(buf.data()), sz);
    return buf;
}

std::string findPresetsDir() {
    const char* candidates[] = {
        "presets",
        "../presets",
        "../../presets",
    };
    for (const char* c : candidates) {
        std::ifstream test(std::string(c) + "/pss680_factory_100.syx", std::ios::binary);
        if (test.is_open())
            return c;
    }
    return "presets";
}

std::vector<uint8_t> buildSmfWithSysex(const std::array<uint8_t, 72>& syx) {
    std::vector<uint8_t> track;
    // Delta 0, F0, length 71 (excluding leading F0), payload[1..71]
    track.push_back(0x00);
    track.push_back(0xF0);
    track.push_back(71);
    track.insert(track.end(), syx.begin() + 1, syx.end());
    // End of track meta event
    track.push_back(0x00);
    track.push_back(0xFF);
    track.push_back(0x2F);
    track.push_back(0x00);

    std::vector<uint8_t> smf = {
        'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96,
        'M', 'T', 'r', 'k',
        uint8_t((track.size() >> 24) & 0xFF),
        uint8_t((track.size() >> 16) & 0xFF),
        uint8_t((track.size() >> 8) & 0xFF),
        uint8_t(track.size() & 0xFF),
    };
    smf.insert(smf.end(), track.begin(), track.end());
    return smf;
}

} // namespace

int main() {
    std::printf("=== OpenAM-PSS680: Format 00H SysEx, Presets & Bulk Dump Verification ===\n");
    const std::string dir = findPresetsDir();

    struct BankSpec { const char* file; int expectedCount; };
    const BankSpec banks[4] = {
        { "/pss680_factory_100.syx", 100 },
        { "/keri_ferenc_100.syx",    100 },
        { "/alfonse_music_34.syx",    34 },
        { "/gouldin84_25.syx",        25 },
    };

    int totalVoices = 0;
    int exactRoundTrips = 0;
    std::set<std::array<uint8_t, 32>> uniquePayloads;
    std::array<VoicePatch, 5> sampleFive{};
    int fiveCollected = 0;

    for (const auto& bs : banks) {
        const auto raw = readFile(dir + bs.file);
        check(raw.size() == size_t(bs.expectedCount) * 72u, bs.file);
        if (raw.size() != size_t(bs.expectedCount) * 72u)
            continue;

        const auto parsed = sysex::parseRawSysexStream(raw.data(), raw.size());
        check(int(parsed.voices.size()) == bs.expectedCount && parsed.rejectedCount == 0,
              "Parsed all bank packets with zero rejections");

        for (size_t i = 0; i < parsed.voices.size(); ++i) {
            const auto& vp = parsed.voices[i];
            const auto reencoded = sysex::encode72(vp);
            if (std::memcmp(reencoded.data(), raw.data() + i * 72u, 72u) == 0)
                ++exactRoundTrips;
            uniquePayloads.insert(vp.voice32());
            if (fiveCollected < 5)
                sampleFive[size_t(fiveCollected++)] = vp;
            ++totalVoices;
        }
    }

    std::printf("  Total bundled voices=%d exactRoundTrips=%d unique32B=%zu\n",
                totalVoices, exactRoundTrips, uniquePayloads.size());
    check(totalVoices == 259, "Exactly 259 bundled open-web voices loaded");
    check(exactRoundTrips == 259, "All 259 voices decode and re-encode byte-for-byte identically");
    check(uniquePayloads.size() == 259, "All 259 voices have unique 32-byte payloads (0 duplicates)");

    // Verify PSS-680 00..99 factory order invariants (V00 Synth Brass, V99 Sine Wave)
    {
        const auto fac = readFile(dir + "/pss680_factory_100.syx");
        const auto parsed = sysex::parseRawSysexStream(fac.data(), fac.size());
        check(parsed.voices.size() == 100, "Factory bank has 100 voices");
        if (parsed.voices.size() == 100) {
            // V00 Synth Brass: FB=7 (0x78), Vibrato default ON (B[24] == 0x80)
            check(parsed.voices[0].bytes[15] == 0x78 && parsed.voices[0].bytes[24] == 0x80,
                  "Factory 00 Synth Brass matches 1988 PSS-680 order (FB=7, Vibrato ON)");
            // V99 Sine Wave: OP1 muted (TL == 0x7F), OP1/OP2 MUL=1, FB=0 (0x40)
            check(parsed.voices[99].bytes[3] == 0x7F && parsed.voices[99].bytes[15] == 0x40,
                  "Factory 99 Sine Wave matches 1988 PSS-680 order (OP1 muted 0x7F, FB=0)");
            check(std::strcmp(voiceName(0), "Synth Brass") == 0
                  && std::strcmp(voiceName(1), "Jazz Organ") == 0
                  && std::strcmp(voiceName(99), "Sine Wave") == 0,
                  "Factory catalog order matches 1988 PSS-680 (00 Synth Brass, 01 Jazz Organ, 99 Sine Wave)");
        }
    }

    // Verify strict rejection of Ctrlr nibble overflow bytes (> 0x0F, matching all 7 excluded Alfonse files)
    {
        const uint8_t badNibbles[7] = { 0x19, 0x3E, 0x47, 0x19, 0x6F, 0x4F, 0x4F };
        const size_t badOffsets[7] = { 20, 14, 16, 20, 20, 14, 14 };
        auto validPkt = sysex::encode72(sampleFive[0]);
        int rejectedAll = 0;
        for (int i = 0; i < 7; ++i) {
            auto corrupt = validPkt;
            corrupt[badOffsets[i]] = badNibbles[i];
            corrupt[70] = sysex::computeChecksum(corrupt.data() + 4, 66);
            VoicePatch out;
            if (!sysex::decode72(corrupt.data(), corrupt.size(), out, true))
                ++rejectedAll;
        }
        check(rejectedAll == 7, "Strict decoder rejects all 7 Ctrlr nibble-overflow patterns (> 0x0F)");

        auto badChk = validPkt;
        badChk[70] ^= 0x01;
        VoicePatch out;
        check(!sysex::decode72(badChk.data(), badChk.size(), out, true), "Rejects bad checksum");
        check(!sysex::decode72(validPkt.data(), 71, out, true), "Rejects truncated 71-byte packet");
    }

    // Verify 12-frame ~13,190 B full Bulk Dump through MidiOutFramer<32768> and Pss680Board 32768 B UART ring
    {
        const auto dump = sysex::buildSyntheticBulkDump(sampleFive);
        std::printf("  Full synthetic Bulk Dump size = %zu bytes\n", dump.size());
        check(dump.size() == 13190, "Full 12-frame Bulk Dump is exact 13,190 bytes");

        const auto parsed = sysex::parseRawSysexStream(dump.data(), dump.size());
        check(parsed.voices.size() == 5 && parsed.format01Count == 1
              && parsed.format02Count == 5 && parsed.format03Count == 1 && parsed.rejectedCount == 0,
              "Parsed all 12 Bulk Dump frames (5x00H, 1x01H, 5x02H, 1x03H) with zero drops");

        suite::MidiOutFramer<32768> framer;
        int framedMsgs = 0;
        size_t maxFramedSize = 0;
        framer.pushBytes(dump.data(), dump.size(), 0, [&](const uint8_t* /*raw*/, int len, int) {
            ++framedMsgs;
            if (size_t(len) > maxFramedSize)
                maxFramedSize = size_t(len);
        });
        check(framedMsgs == 12 && maxFramedSize == 10058,
              "MidiOutFramer<32768> frames all 12 Bulk Dump messages incl. 10,058 B Format 01H");

        check(Pss680Board::kMidiRingCap == 32768, "Pss680Board UART ring capacity is 32,768 bytes");
    }

    // Verify Standard MIDI File (.mid) SysEx extraction
    {
        const auto pkt = sysex::encode72(sampleFive[2]);
        const auto smf = buildSmfWithSysex(pkt);
        check(sysex::isStandardMidiFile(smf.data(), smf.size()), "Detects Standard MIDI File header MThd");
        const auto res = sysex::parseStandardMidiFile(smf.data(), smf.size());
        check(res.voices.size() == 1 && res.voices[0].bytes == sampleFive[2].bytes,
              "SMF (.mid) parser extracts Format 00H voice bit-for-bit");
    }

    std::printf("=== SysEx Verification Result: %s (%d failures) ===\n",
                gFails == 0 ? "PASS" : "FAIL", gFails);
    return gFails == 0 ? 0 : 1;
}
