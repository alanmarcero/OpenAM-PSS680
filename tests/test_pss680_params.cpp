#include "emu/Pss680Names.h"
#include "emu/Pss680Sysex.h"
#include "src/Pss680Params.h"
#include <cstdio>
#include <cstring>

using namespace pss680;

namespace {

int gFails = 0;

void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok)
        ++gFails;
}

} // namespace

int main() {
    std::printf("=== OpenAM-PSS680: Catalog, Parameter & Switch Mapping Verification ===\n");

    // 1. Verbatim 1988 PSS-680 Voices, Styles & 32 Drum Pads
    check(std::strcmp(voiceName(0), "Synth Brass") == 0, "Voice 00 = Synth Brass");
    check(std::strcmp(voiceName(10), "Violin 1") == 0, "Voice 10 = Violin 1");
    check(std::strcmp(voiceName(30), "Funky Clavi") == 0, "Voice 30 = Funky Clavi");
    check(std::strcmp(voiceName(53), "Harpsichord 2") == 0, "Voice 53 = Harpsichord 2");
    check(std::strcmp(voiceName(87), "Bassoon") == 0, "Voice 87 = Bassoon");
    check(std::strcmp(voiceName(99), "Sine Wave") == 0, "Voice 99 = Sine Wave");

    check(std::strcmp(styleName(0), "Rhythm & Blues 1") == 0, "Style 00 = Rhythm & Blues 1");
    check(std::strcmp(styleName(42), "Shuffle") == 0, "Style 42 = Shuffle (fixed from Jazz Rock)");
    check(std::strcmp(styleName(99), "Barbershop Quartet") == 0, "Style 99 = Barbershop Quartet");

    check(std::strcmp(drumPadName(0, 0), "Rim shot") == 0, "Set A Pad 1 = Rim shot");
    check(std::strcmp(drumPadName(1, 0), "Bass drum") == 0, "Set B Pad 1 = Bass drum");
    check(std::strcmp(drumPadName(1, 7), "Crash cymbal") == 0, "Set B Pad 8 = Crash cymbal");
    check(std::strcmp(drumPadName(2, 0), "Bongo low") == 0, "Set C Pad 1 = Bongo low");
    check(std::strcmp(drumPadName(3, 7), "Whistle") == 0, "Set D Pad 8 = Whistle");

    // 2. Hardware Digital Synth visual->R5 mapping (6->4, 7->5, 8->3) and [d] func button
    check(visualSynthButtonToHardwareIdx(0) == 0 && visualSynthButtonToHardwareIdx(1) == 1
          && visualSynthButtonToHardwareIdx(2) == 2,
          "Synth visual buttons 0..2 map to R5 B0..2 (AR, DR, FREQ)");
    check(visualSynthButtonToHardwareIdx(3) == 4 && visualSynthButtonToHardwareIdx(4) == 5
          && visualSynthButtonToHardwareIdx(5) == 3,
          "Synth visual [6] FB->4, [7] MOD->5, [8] TOTAL->3");
    check(std::strstr(funcParamName(5), "RECEIVE") != nullptr,
          "Func button 5 maps to [d] RECEIVE CH. FILTER");
    check(std::strstr(funcParamName(1), "TRANSPOSE") != nullptr && std::strstr(funcParamName(3), "MELODY VOL") != nullptr,
          "Func buttons 1 and 3 map to [9] TRANSPOSE and [b] MELODY VOL., as the firmware shows");

    // 3. Signed DT1 (-7..+7) round-trip + undocumented hardware bit preservation
    {
        VoicePatch vp = VoicePatch::makeDefault(2);
        vp.bytes[20] = 0xA5; // upper nibble 0xA preserved when editing SRR
        vp.bytes[21] = 0xC6;
        vp.bytes[23] = 0x5A; // reserved byte preserved
        vp.bytes[29] = 0x33;

        bool dt1Ok = true;
        for (int d = -7; d <= 7; ++d) {
            writePatchParam(vp, ParamId::Op1Mul, 5);
            writePatchParam(vp, ParamId::Op1Dt1, d);
            writePatchParam(vp, ParamId::Op2Mul, 3);
            writePatchParam(vp, ParamId::Op2Dt1, -d);
            if (readPatchParam(vp, ParamId::Op1Dt1) != d || readPatchParam(vp, ParamId::Op1Mul) != 5
                || readPatchParam(vp, ParamId::Op2Dt1) != -d || readPatchParam(vp, ParamId::Op2Mul) != 3) {
                dt1Ok = false;
            }
        }
        check(dt1Ok, "Signed DT1 (-7..+7) round-trips accurately on OP1 and OP2 without corrupting MUL");

        writePatchParam(vp, ParamId::Feedback, 5);
        writePatchParam(vp, ParamId::Pms, 4);
        writePatchParam(vp, ParamId::Ams, 2);
        writePatchParam(vp, ParamId::Op1Srr, 9);
        writePatchParam(vp, ParamId::Op2Srr, 12);
        check((vp.bytes[15] & 0x40u) == 0x40u, "B[15] hardware outEnable bit 0x40 preserved");
        check((vp.bytes[16] & 0x08u) == 0x08u, "B[16] hardware flag bit 0x08 preserved");
        check((vp.bytes[20] & 0xF0u) == 0xA0u && (vp.bytes[21] & 0xF0u) == 0xC0u,
              "B[20..21] upper nibbles preserved on SRR edit");
        check(vp.bytes[23] == 0x5A && vp.bytes[29] == 0x33, "Reserved hardware bytes B[23] and B[29] preserved");

        // Verify pitch_bend is NOT in APVTS param catalog
        bool hasPitchBendParam = false;
        for (const auto& sp : kParamSpecs) {
            if (std::strcmp(sp.apvtsId, "pitch_bend") == 0)
                hasPitchBendParam = true;
        }
        check(!hasPitchBendParam, "pitch_bend is excluded from APVTS parameter catalog");
    }

    // 4. File extension classifier
    check(classifyFileExtension(".syx") == DroppedFileKind::Sysex, "Classifies .syx as Sysex");
    check(classifyFileExtension(".mid") == DroppedFileKind::Midi, "Classifies .mid as Midi");
    check(classifyFileExtension(".zip") == DroppedFileKind::ArchiveZip, "Classifies .zip as ArchiveZip");
    check(classifyFileExtension(".bin") == DroppedFileKind::RomBinary, "Classifies .bin as RomBinary");
    check(classifyFileExtension(".txt") == DroppedFileKind::Unsupported, "Rejects .txt as Unsupported");

    std::printf("=== Param Verification Result: %s (%d failures) ===\n",
                gFails == 0 ? "PASS" : "FAIL", gFails);
    return gFails == 0 ? 0 : 1;
}
