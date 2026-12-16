#include "emu/Pss680Sysex.h"
#include <algorithm>
#include <cstring>

namespace pss680::sysex {

namespace {

bool verifyFormatPacketChecksum(const uint8_t* frame, size_t len) noexcept {
    if (!frame || len < 7)
        return false;
    if (frame[0] != 0xF0 || frame[1] != 0x43 || frame[2] != 0x76 || frame[len - 1] != 0xF7)
        return false;
    const size_t dataLen = len - 6;
    for (size_t i = 0; i < dataLen; ++i) {
        if (frame[4 + i] > 0x0F)
            return false;
    }
    const uint8_t expected = computeChecksum(frame + 4, dataLen);
    return frame[len - 2] == expected;
}

void classifyFrame(const uint8_t* frame, size_t len, SysexParseResult& out) {
    if (!frame || len < 7)
        return;
    if (frame[0] != 0xF0 || frame[1] != 0x43 || frame[2] != 0x76 || frame[len - 1] != 0xF7)
        return;

    const uint8_t fmt = frame[3];
    if (fmt == 0x00) {
        VoicePatch vp;
        if (decode72(frame, len, vp, true)) {
            out.voices.push_back(vp);
            return;
        }
        ++out.rejectedCount;
        return;
    }
    if (fmt == 0x01) {
        if (verifyFormatPacketChecksum(frame, len)) {
            ++out.format01Count;
            return;
        }
        ++out.rejectedCount;
        return;
    }
    if (fmt == 0x02) {
        if (verifyFormatPacketChecksum(frame, len)) {
            ++out.format02Count;
            return;
        }
        ++out.rejectedCount;
        return;
    }
    if (fmt == 0x03) {
        if (verifyFormatPacketChecksum(frame, len)) {
            ++out.format03Count;
            return;
        }
        ++out.rejectedCount;
        return;
    }
}

uint32_t readBe32(const uint8_t* p) noexcept {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16)
         | (uint32_t(p[2]) << 8)  | uint32_t(p[3]);
}

bool readVlq(const uint8_t* data, size_t end, size_t& pos, uint32_t& outVal) noexcept {
    outVal = 0;
    for (int i = 0; i < 4; ++i) {
        if (pos >= end)
            return false;
        const uint8_t b = data[pos++];
        outVal = (outVal << 7) | uint32_t(b & 0x7Fu);
        if ((b & 0x80u) == 0)
            return true;
    }
    return false;
}

size_t channelDataBytes(uint8_t status) noexcept {
    const uint8_t hi = status & 0xF0u;
    if (hi == 0xC0u || hi == 0xD0u)
        return 1;
    if (hi >= 0x80u && hi <= 0xE0u)
        return 2;
    return 0;
}

void appendSyntheticFormatPacket(std::vector<uint8_t>& out, uint8_t fmt, size_t logicalByteCount) {
    out.push_back(0xF0);
    out.push_back(0x43);
    out.push_back(0x76);
    out.push_back(fmt);
    const size_t dataStart = out.size();
    for (size_t i = 0; i < logicalByteCount; ++i) {
        const uint8_t b = uint8_t((i * 13u + fmt) & 0xFFu);
        out.push_back((b >> 4) & 0x0Fu);
        out.push_back(b & 0x0Fu);
    }
    const uint8_t chk = computeChecksum(out.data() + dataStart, logicalByteCount * 2);
    out.push_back(chk);
    out.push_back(0xF7);
}

} // namespace

uint8_t computeChecksum(const uint8_t* data, size_t count) noexcept {
    if (!data)
        return 0;
    uint8_t sum = 0;
    for (size_t i = 0; i < count; ++i)
        sum = uint8_t((sum + data[i]) & 0x7Fu);
    return uint8_t((~sum + 1u) & 0x7Fu);
}

std::array<uint8_t, kVoiceSysexSize> encode72(const VoicePatch& patch) noexcept {
    std::array<uint8_t, kVoiceSysexSize> msg{};
    msg[0] = 0xF0;
    msg[1] = 0x43;
    msg[2] = 0x76;
    msg[3] = 0x00;

    for (size_t i = 0; i < 33; ++i) {
        const uint8_t b = patch.bytes[i];
        msg[4 + i * 2] = (b >> 4) & 0x0Fu;
        msg[5 + i * 2] = b & 0x0Fu;
    }

    msg[70] = computeChecksum(msg.data() + 4, 66);
    msg[71] = 0xF7;
    return msg;
}

bool decode72(const uint8_t* data, size_t len, VoicePatch& outPatch, bool acceptAnySlot) noexcept {
    if (!data || len != kVoiceSysexSize)
        return false;
    if (data[0] != 0xF0 || data[1] != 0x43 || data[2] != 0x76 || data[3] != 0x00 || data[71] != 0xF7)
        return false;

    for (size_t i = 4; i < 70; ++i) {
        if (data[i] > 0x0F)
            return false;
    }
    if (data[70] != computeChecksum(data + 4, 66))
        return false;

    for (size_t i = 0; i < 33; ++i) {
        outPatch.bytes[i] = uint8_t((data[4 + i * 2] << 4) | data[5 + i * 2]);
    }
    if (!acceptAnySlot && outPatch.bytes[0] > 4)
        return false;
    return true;
}

SysexParseResult parseRawSysexStream(const uint8_t* data, size_t len) {
    SysexParseResult out;
    if (!data || len < 7)
        return out;

    size_t i = 0;
    while (i < len) {
        if (data[i] != 0xF0) {
            ++i;
            continue;
        }
        size_t j = i + 1;
        while (j < len && data[j] != 0xF7 && (data[j] & 0x80u) == 0)
            ++j;
        if (j < len && data[j] == 0xF7) {
            classifyFrame(data + i, j - i + 1, out);
            i = j + 1;
            continue;
        }
        ++i;
    }
    return out;
}

bool isStandardMidiFile(const uint8_t* data, size_t len) noexcept {
    return data != nullptr && len >= 14
        && data[0] == 'M' && data[1] == 'T' && data[2] == 'h' && data[3] == 'd';
}

SysexParseResult parseStandardMidiFile(const uint8_t* data, size_t len) {
    SysexParseResult out;
    if (!isStandardMidiFile(data, len))
        return out;

    size_t pos = 0;
    std::vector<uint8_t> sysexAccum;

    while (pos + 8 <= len) {
        const uint32_t chunkLen = readBe32(data + pos + 4);
        const size_t bodyStart = pos + 8;
        const size_t bodyEnd = std::min(len, bodyStart + size_t(chunkLen));
        const bool isTrack = (data[pos] == 'M' && data[pos + 1] == 'T'
                              && data[pos + 2] == 'r' && data[pos + 3] == 'k');
        pos = bodyEnd;
        if (!isTrack)
            continue;

        size_t tp = bodyStart;
        uint8_t runningStatus = 0;
        sysexAccum.clear();

        while (tp < bodyEnd) {
            uint32_t delta = 0;
            if (!readVlq(data, bodyEnd, tp, delta))
                break;
            if (tp >= bodyEnd)
                break;

            uint8_t status = data[tp];
            if ((status & 0x80u) != 0) {
                ++tp;
                if (status < 0xF0)
                    runningStatus = status;
            }
            if ((status & 0x80u) == 0) {
                status = runningStatus;
            }

            if (status == 0xF0 || status == 0xF7) {
                uint32_t sxLen = 0;
                if (!readVlq(data, bodyEnd, tp, sxLen))
                    break;
                const size_t avail = std::min<size_t>(sxLen, bodyEnd - tp);
                if (status == 0xF0) {
                    sysexAccum.clear();
                    sysexAccum.push_back(0xF0);
                }
                sysexAccum.insert(sysexAccum.end(), data + tp, data + tp + avail);
                tp += avail;
                if (!sysexAccum.empty() && sysexAccum.back() == 0xF7) {
                    classifyFrame(sysexAccum.data(), sysexAccum.size(), out);
                    sysexAccum.clear();
                }
                continue;
            }
            if (status == 0xFF) {
                if (tp >= bodyEnd)
                    break;
                ++tp; // meta type
                uint32_t metaLen = 0;
                if (!readVlq(data, bodyEnd, tp, metaLen))
                    break;
                tp = std::min(bodyEnd, tp + size_t(metaLen));
                continue;
            }
            const size_t skip = channelDataBytes(status);
            if (skip == 0)
                break;
            tp = std::min(bodyEnd, tp + skip);
        }
    }
    return out;
}

std::vector<uint8_t> buildSyntheticBulkDump(const std::array<VoicePatch, 5>& banks) {
    // 5 x 72B (00H) + 1 x 10058B (01H) + 5 x 410B (02H) + 1 x 722B (03H) = 13,190 bytes.
    std::vector<uint8_t> out;
    out.reserve(13200);
    for (size_t i = 0; i < 5; ++i) {
        VoicePatch vp = banks[i];
        vp.setSlot(uint8_t(i));
        const auto pkt = encode72(vp);
        out.insert(out.end(), pkt.begin(), pkt.end());
    }
    appendSyntheticFormatPacket(out, 0x01, 5026); // 5026*2 + 6 = 10,058 B
    for (size_t i = 0; i < 5; ++i)
        appendSyntheticFormatPacket(out, 0x02, 202); // 202*2 + 6 = 410 B
    appendSyntheticFormatPacket(out, 0x03, 358); // 358*2 + 6 = 722 B
    return out;
}

} // namespace pss680::sysex
