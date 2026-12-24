#include "emu/Pss680Board.h"
#include "emu/Pss680Names.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace pss680;

namespace {

int gFailures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::printf("  [FAIL] %s\n", msg);
        ++gFailures;
    } else {
        std::printf("  [PASS] %s\n", msg);
    }
}

void pumpMs(Pss680Board& b, int ms, float* outPeakL = nullptr, float* outPeakR = nullptr,
            std::vector<float>* captureMono = nullptr) {
    constexpr int kBlock = 512;
    int total = int(48000.0 * double(ms) / 1000.0);
    std::vector<float> l(kBlock), r(kBlock);
    float pL = 0.0f, pR = 0.0f;
    while (total > 0) {
        int n = std::min(kBlock, total);
        b.renderAudio(l.data(), r.data(), n);
        for (int i = 0; i < n; ++i) {
            if (!std::isfinite(l[i]) || !std::isfinite(r[i])) {
                std::printf("  [FAIL] Non-finite audio sample detected!\n");
                ++gFailures;
                return;
            }
            pL = std::max(pL, std::abs(l[i]));
            pR = std::max(pR, std::abs(r[i]));
            if (captureMono) captureMono->push_back(0.5f * (l[i] + r[i]));
        }
        total -= n;
    }
    if (outPeakL) *outPeakL = pL;
    if (outPeakR) *outPeakR = pR;
}

double measureFreqHz(const std::vector<float>& buf, double sr) {
    size_t start = buf.size() / 4;
    size_t firstCross = 0, lastCross = 0;
    int crossings = 0;
    for (size_t i = start + 1; i < buf.size(); ++i) {
        if (buf[i - 1] <= 0.0f && buf[i] > 0.0f) {
            if (crossings == 0) firstCross = i;
            lastCross = i;
            ++crossings;
        }
    }
    if (crossings < 6 || lastCross <= firstCross) return 0.0;
    return double(crossings - 1) * sr / double(lastCross - firstCross);
}

} // namespace

int main() {
    std::printf("=== OpenAM-PSS680: Full Hardware & Real Firmware Verification ===\n");

    Pss680Board board;
    if (!board.loadRomsFromDir("roms")) {
        std::printf("  [FAIL] Could not load ROMs from roms/\n");
        return 1;
    }
    board.prepare(48000.0);

    // 1. Cold boot real XE416D00 65C02 firmware
    float bootPeakL = 0, bootPeakR = 0;
    pumpMs(board, 350, &bootPeakL, &bootPeakR);
    auto st = board.getPanelState();
    std::printf("  Boot state: left='%s' right='%s' voice=%u style=%u tempo=%u voiceLed=%d styleLed=%d cpuCycles=%llu\n",
                st.leftDisplay.c_str(), st.rightDisplay.c_str(),
                st.currentVoice, st.currentStyle, st.currentTempo,
                st.voiceModeLed, st.styleModeLed,
                static_cast<unsigned long long>(board.cpu().totalCycles));
    check(st.leftDisplay == "00", "Cold boot displays '00' on left 2-digit 7-seg LED");
    check(st.currentTempo >= 40 && st.currentTempo <= 240, "Cold boot initializes valid tempo");
    check(bootPeakL < 0.005f && bootPeakR < 0.005f, "Cold boot is dead silent before notes");

    // 2. Play MIDI A4 (69) on Voice 99 (Sine Wave) -> verify exact 440.0 Hz tuning through real firmware!
    board.selectVoiceNumber(99);
    pumpMs(board, 80);
    st = board.getPanelState();
    std::printf("  After PC 99: left='%s' currentVoice=%u (%s)\n",
                st.leftDisplay.c_str(), st.currentVoice, voiceName(st.currentVoice));
    check(st.currentVoice == 99 && st.leftDisplay == "99", "MIDI Program Change 99 selects Voice 99 (Sine Wave)");

    uint8_t noteOnA4[3]  = { 0x90, 69, 100 };
    uint8_t noteOffA4[3] = { 0x80, 69, 0 };
    board.sendMidiMessage(noteOnA4, 3);
    std::vector<float> a4Cap;
    float a4PeakL = 0, a4PeakR = 0;
    pumpMs(board, 250, &a4PeakL, &a4PeakR, &a4Cap);
    double hzA4 = measureFreqHz(a4Cap, 48000.0);
    double centsA4 = (hzA4 > 10.0) ? 1200.0 * std::log2(hzA4 / 440.0) : 9999.0;
    std::printf("  Firmware Sine Wave A4: peak=%.4f freq=%.2f Hz (%.2f cents) activeVoices=0x%03X\n",
                a4PeakL, hzA4, centsA4, board.opu().activeVoiceMask());
    check(a4PeakL > 0.05f, "Firmware MIDI Note On produces strong YM3420 FM audio");
    check(std::abs(centsA4) < 2.0, "Full firmware -> YM3420 A4 tuning within +/-2 cents of 440 Hz");

    // 3. Hardware Pitch Bend ADC ($1810) bends live A4 pitch upward!
    board.setPitchBendNormalized(+1.0f);
    std::vector<float> pbCap;
    pumpMs(board, 200, nullptr, nullptr, &pbCap);
    double hzBent = measureFreqHz(pbCap, 48000.0);
    std::printf("  Pitch Bend +1.0 ($1810=%u): freq=%.2f Hz (ratio=%.4f)\n",
                board.getPanelState().pitchBendAdc, hzBent, hzBent / hzA4);
    check(hzBent > hzA4 * 1.05, "Hardware Pitch Bend ADC ($1810) bends live FM voice pitch");
    board.setPitchBendNormalized(0.0f);
    board.sendMidiMessage(noteOffA4, 3);
    pumpMs(board, 400);

    // 4. Test ALL 6 Effect buttons (especially Stereo Chorus toggling hardware $031B bit 0!)
    board.selectVoiceNumber(0);
    pumpMs(board, 60);
    for (int eff = 0; eff < 6; ++eff) {
        uint8_t before = board.getPanelState().effectLeds;
        board.pressEffectButton(eff);
        pumpMs(board, 120);
        uint8_t after = board.getPanelState().effectLeds;
        std::printf("  Effect %d (%-13s): LEDs 0x%02X -> 0x%02X chorusHw=%d\n",
                    eff, effectName(eff), before, after, board.getPanelState().stereoChorusHw);
        check((after & (1u << eff)) != (before & (1u << eff)), "Effect button toggles its hardware LED");
    }
    check(board.getPanelState().stereoChorusHw, "Stereo Chorus button physically asserts OPU Port D bit 0 ($031B)");
    // Toggle effects back off cleanly
    for (int eff = 0; eff < 6; ++eff) {
        board.pressEffectButton(eff);
        pumpMs(board, 90);
    }

    // 5. Physical 61-key keyboard matrix plays notes directly through 65C02 scanner!
    board.setKeyboardKey(24, true); // C4 on physical key matrix
    float keyPeak = 0;
    pumpMs(board, 180, &keyPeak);
    std::printf("  Physical key[24] peak=%.4f activeFm=0x%03X\n", keyPeak, board.opu().activeVoiceMask());
    check(keyPeak > 0.05f, "Physical 61-key matrix triggers FM note through 65C02 scanner");
    board.setKeyboardKey(24, false);
    pumpMs(board, 350);

    // 6. All 8 Hand Percussion Drum Pads across Sets A..D trigger real YM3419 PCM audio!
    uint64_t drumBefore = board.ryp7().triggerCount();
    float padMaxPeak = 0.0f;
    for (int setIdx = 0; setIdx < 4; ++setIdx) {
        board.selectDrumSet(setIdx);
        pumpMs(board, 80);
        for (int pad = 0; pad < 8; ++pad) {
            board.pressDrumPad(pad);
            float pL = 0, pR = 0;
            pumpMs(board, 90, &pL, &pR);
            padMaxPeak = std::max(padMaxPeak, std::max(pL, pR));
        }
    }
    uint64_t drumTriggers = board.ryp7().triggerCount() - drumBefore;
    std::printf("  Drum Pads (4 sets x 8 pads): %llu YM3419 triggers, maxPeak=%.4f\n",
                static_cast<unsigned long long>(drumTriggers), padMaxPeak);
    check(drumTriggers >= 24 && padMaxPeak > 0.1f, "Physical Drum Pads (Sets A-D) trigger YM3419 PCM drums");

    // 7. Rhythm Auto-Accompaniment START/STOP (65C02 Timer 0 -> YM3419 drums + YM3420 accompaniment!)
    uint64_t rhyBefore = board.ryp7().triggerCount();
    board.pressStartStop();
    float rhyPeakL = 0, rhyPeakR = 0;
    pumpMs(board, 900, &rhyPeakL, &rhyPeakR);
    uint64_t rhyTriggers = board.ryp7().triggerCount() - rhyBefore;
    st = board.getPanelState();
    std::printf("  Rhythm START: playing=%d drumTriggers=%llu peakL=%.4f peakR=%.4f\n",
                st.rhythmPlaying, static_cast<unsigned long long>(rhyTriggers), rhyPeakL, rhyPeakR);
    check(st.rhythmPlaying && rhyTriggers >= 4 && rhyPeakL > 0.1f, "Rhythm engine plays live YM3419 drums via Timer 0");
    board.pressStartStop();
    pumpMs(board, 300);

    // 8. Built-in DEMO song!
    uint64_t demoBefore = board.ryp7().triggerCount();
    board.pressDemoButton();
    float demoPeakL = 0, demoPeakR = 0;
    pumpMs(board, 800, &demoPeakL, &demoPeakR);
    st = board.getPanelState();
    std::printf("  DEMO song: demoPlaying=%d fmActive=0x%03X drumTriggers=%llu peak=(%.4f,%.4f)\n",
                st.demoPlaying, st.activeFmVoices,
                static_cast<unsigned long long>(board.ryp7().triggerCount() - demoBefore),
                demoPeakL, demoPeakR);
    check(st.demoPlaying && demoPeakL > 0.1f, "Built-in DEMO song executes real ROM sequence with FM + PCM");
    board.pressDemoButton(); // stop demo
    pumpMs(board, 300);

    // 9. Sweep ALL 100 factory FM voices (00..99): zero silent, zero clipping, zero NaN!
    int silentCount = 0;
    float globalMaxPeak = 0.0f;
    for (int v = 0; v < 100; ++v) {
        board.selectVoiceNumber(v);
        pumpMs(board, 25);
        uint8_t on[3]  = { 0x90, 60, 110 };
        uint8_t off[3] = { 0x80, 60, 0 };
        board.sendMidiMessage(on, 3);
        float pL = 0, pR = 0;
        pumpMs(board, 110, &pL, &pR);
        board.sendMidiMessage(off, 3);
        pumpMs(board, 25);
        float pk = std::max(pL, pR);
        globalMaxPeak = std::max(globalMaxPeak, pk);
        if (pk < 0.01f) {
            std::printf("    WARNING: Voice %02d (%s) nearly silent (peak=%.5f)\n", v, voiceName(v), pk);
            ++silentCount;
        }
    }
    std::printf("  All 100 factory voices sweep: %d/100 audible, globalMaxPeak=%.4f\n",
                100 - silentCount, globalMaxPeak);
    check(silentCount == 0 && globalMaxPeak > 0.1f && globalMaxPeak <= 1.0f,
          "All 100/100 factory FM voices produce clean audio with zero clipping");

    // 10. Verify bootUntilReady(), Drum Sets A..D, Style selection via keypad, Value +/-, SysEx Format 00, Synth Edit + Store + NVRAM!
    {
        Pss680Board b2;
        b2.loadRomsFromDir("roms");
        b2.prepare(48000.0);
        b2.bootUntilReady();
        auto bSt = b2.getPanelState();
        std::printf("  bootUntilReady(): L='%s' R='%s' v=%u st=%u tmp=%u syn=%u dSet=%u\n",
                    bSt.leftDisplay.c_str(), bSt.rightDisplay.c_str(),
                    bSt.currentVoice, bSt.currentStyle, bSt.currentTempo, bSt.currentSynthParam, bSt.drumPadSet);
        check(bSt.leftDisplay == "00" && bSt.rightDisplay == "120", "bootUntilReady() lands cleanly on '00' / '120'");

        // Verify Drum Sets A..D actually switch $3F7F = 0..3
        bool allSetsOk = true;
        for (int s = 0; s < 4; ++s) {
            b2.selectDrumSet(s);
            pumpMs(b2, 120);
            if (b2.getPanelState().drumPadSet != uint8_t(s)) allSetsOk = false;
        }
        check(allSetsOk, "Drum Sets A, B, C, D switch hardware $3F7F = 0..3");

        // Verify Value +/- changes Tempo from 120 -> 121 -> 120
        b2.pressValueStep(+1);
        pumpMs(b2, 120);
        uint8_t tmpUp = b2.getPanelState().currentTempo;
        b2.pressValueStep(-1);
        pumpMs(b2, 120);
        uint8_t tmpBack = b2.getPanelState().currentTempo;
        std::printf("  Value +/- tempo: 120 -> %u -> %u\n", tmpUp, tmpBack);
        check(tmpUp == 121 && tmpBack == 120, "Physical Value + / - (Key R10 B6/B7) adjusts Tempo 120 -> 121 -> 120");

        // Verify Synchro Start (Key R6 B7) toggles synchro LED
        bool sync0 = b2.getPanelState().synchroLed;
        b2.pressSynchroStart();
        pumpMs(b2, 120);
        bool sync1 = b2.getPanelState().synchroLed;
        b2.pressSynchroStart();
        pumpMs(b2, 120);
        bool sync2 = b2.getPanelState().synchroLed;
        std::printf("  Synchro Start LED: init=%d -> press1=%d -> press2=%d (disp11=0x%02X)\n",
                    sync0, sync1, sync2, b2.getPanelState().dispRegs[11]);
        check(sync1 != sync0 && sync2 == sync0, "Physical Synchro Start (Key R6 B7) toggles hardware Synchro LED");

        // Verify selectStyleNumber(42) through real front-panel STYLE + '4' + '2' sequence!
        b2.selectStyleNumber(42);
        pumpMs(b2, 350);
        auto stStyle = b2.getPanelState();
        std::printf("  selectStyleNumber(42): L='%s' style=%u (%s) styleLed=%d\n",
                    stStyle.leftDisplay.c_str(), stStyle.currentStyle, styleName(stStyle.currentStyle), stStyle.styleModeLed);
        check(stStyle.currentStyle == 42 && stStyle.leftDisplay == "42" && stStyle.styleModeLed,
              "Real front-panel STYLE + keypad selects Style 42 (Shuffle)");
        b2.pressVoiceMode();
        pumpMs(b2, 100);

        // Verify MIDI SysEx Format 00 (72-byte F0 43 76 00 ... F7) into Custom Bank 1 ('b1')!
        auto sineVoice = b2.readFactoryVoice(99); // Sine Wave
        // Modify Carrier MUL (byte 1 bits 0..3) from 1 -> 2 (octave up!) and Carrier SIN_TBL (byte 11 bits 0..1) = 1
        sineVoice[1] = uint8_t((sineVoice[1] & 0xF0u) | 0x02u);
        auto syx = Pss680Board::buildVoiceSysEx(0, sineVoice);
        int parsedBank = -1;
        std::array<uint8_t, 32> parsedVoice{};
        bool parseOk = Pss680Board::parseVoiceSysEx(syx.data(), syx.size(), parsedBank, parsedVoice);
        check(parseOk && parsedBank == 0 && parsedVoice == sineVoice, "SysEx Format 00 builder/parser round-trip exact");

        b2.sendMidiMessage(syx.data(), syx.size());
        pumpMs(b2, 180); // 72 bytes @ 31.25 kbps = ~23 ms + firmware apply!
        auto readBack = b2.readCustomVoice(0);
        check(readBack == sineVoice, "Real 65C02 firmware receives 72-byte SysEx Format 00 into Custom Bank 1 SRAM");

        // Select Custom Bank 1 ('b1') and verify A4 now plays ~880 Hz (octave up from MUL=2)!
        b2.selectCustomVoiceBank(1);
        pumpMs(b2, 120);
        auto stBank1 = b2.getPanelState();
        uint8_t onA4[3]  = { 0x90, 69, 100 };
        uint8_t offA4[3] = { 0x80, 69, 0 };
        b2.sendMidiMessage(onA4, 3);
        std::vector<float> b1Cap;
        pumpMs(b2, 220, nullptr, nullptr, &b1Cap);
        b2.sendMidiMessage(offA4, 3);
        double hzB1 = measureFreqHz(b1Cap, 48000.0);
        std::printf("  Custom Bank 1 ('%s', v=%u) SysEx MUL=2 A4 freq=%.2f Hz\n",
                    stBank1.leftDisplay.c_str(), stBank1.currentVoice, hzB1);
        check(stBank1.leftDisplay == "b1" && std::abs(hzB1 - 880.0) < 5.0,
              "Custom Bank 1 ('b1') plays SysEx-uploaded patch at exact 880 Hz!");

        // Verify Digital Synthesizer front-panel editing + STORE to Bank 2 ('b2')!
        b2.pressSynthButton(4); // Feedback -> syn=6 ('60x')
        pumpMs(b2, 120);
        auto stSyn0 = b2.getPanelState();
        b2.pressValueStep(+1);
        pumpMs(b2, 120);
        auto stSyn1 = b2.getPanelState();
        b2.pressStoreToBank(2);
        pumpMs(b2, 220);
        b2.selectCustomVoiceBank(2);
        pumpMs(b2, 120);
        auto stBank2 = b2.getPanelState();
        std::printf("  Synth edit Feedback: '%s' -> '%s', stored to '%s' (v=%u)\n",
                    stSyn0.rightDisplay.c_str(), stSyn1.rightDisplay.c_str(),
                    stBank2.leftDisplay.c_str(), stBank2.currentVoice);
        check(stSyn0.currentSynthParam == 6 && stSyn1.rightDisplay != stSyn0.rightDisplay && stBank2.leftDisplay == "b2",
              "Digital Synth button + Value '+' edits live parameter and STORE saves to Bank 2 ('b2')");

        // Verify 8 KB NVRAM persistence across cold reboot!
        auto savedSram = b2.sram();
        Pss680Board b3;
        b3.loadRomsFromDir("roms");
        b3.prepare(48000.0);
        b3.loadSram(savedSram.data(), savedSram.size());
        b3.reset(false); // warm reset preserving battery-backed TC5565 SRAM!
        b3.bootUntilReady();
        check(b3.readCustomVoice(0) == sineVoice, "8 KB battery-backed TC5565 NVRAM preserves Custom Bank 1 across reboot");
    }

    // 11. FM Synth Level and PCM Drum Level scale the firmware output
    {
        Pss680Board b4;
        b4.loadRomsFromDir("roms");
        b4.prepare(48000.0);
        b4.bootUntilReady();
        b4.selectVoiceNumber(99);
        pumpMs(b4, 80);
        uint8_t sineOn[3] = { 0x90, 69, 100 };
        b4.sendMidiMessage(sineOn, 3);
        pumpMs(b4, 150);
        auto peakAt = [&b4](float fm, float drum, bool hitPad) {
            b4.setMixLevels(fm, drum);
            pumpMs(b4, 20);
            if (hitPad)
                b4.pressDrumPad(0);
            float pL = 0, pR = 0;
            pumpMs(b4, 90, &pL, &pR);
            return std::max(pL, pR);
        };
        const float fmFull = peakAt(1.0f, 1.0f, false);
        const float fmOff = peakAt(0.0f, 1.0f, false);
        const float fmHigh = peakAt(1.5f, 1.0f, false);
        const float drumFull = peakAt(0.0f, 1.0f, true);
        const float drumOff = peakAt(0.0f, 0.0f, true);
        std::printf("  Level peaks: FM 100%%=%.4f 0%%=%.6f 150%%=%.4f, drums 100%%=%.4f 0%%=%.6f\n",
                    fmFull, fmOff, fmHigh, drumFull, drumOff);
        check(fmFull > 0.05f && fmOff < 1e-4f && std::abs(fmHigh / fmFull - 1.5f) < 0.1f,
              "FM Synth Level scales the firmware FM output (0% silent, 150% x1.5)");
        check(drumFull > 0.05f && drumOff < 1e-4f, "PCM Drum Level 0% silences the firmware drum pads");
    }

    std::printf("=== PSS-680 Hardware Test Result: %s (%d failures) ===\n",
                gFailures == 0 ? "PASS" : "FAIL", gFailures);
    return gFailures == 0 ? 0 : 1;
}
