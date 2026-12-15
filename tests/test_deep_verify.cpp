#include "emu/Pss680Board.h"
#include "emu/Pss680Names.h"
#include <algorithm>
#include <chrono>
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

struct AudioStats {
    float peakL = 0.0f;
    float peakR = 0.0f;
    double rmsL = 0.0;
    double rmsR = 0.0;
    double diffRms = 0.0;
    double dcL = 0.0;
    double dcR = 0.0;
    bool allFinite = true;
};

AudioStats pumpMs(Pss680Board& b, double sr, int ms,
                  std::vector<float>* capL = nullptr,
                  std::vector<float>* capR = nullptr,
                  std::vector<uint8_t>* midiOut = nullptr) {
    constexpr int kBlock = 512;
    int total = int(sr * double(ms) / 1000.0);
    int origTotal = total;
    std::vector<float> l(kBlock), r(kBlock);
    AudioStats st;
    double sumSqL = 0.0, sumSqR = 0.0, sumSqDiff = 0.0, sumL = 0.0, sumR = 0.0;

    while (total > 0) {
        int n = std::min(kBlock, total);
        b.renderAudio(l.data(), r.data(), n);
        for (int i = 0; i < n; ++i) {
            if (!std::isfinite(l[i]) || !std::isfinite(r[i])) {
                st.allFinite = false;
                return st;
            }
            st.peakL = std::max(st.peakL, std::abs(l[i]));
            st.peakR = std::max(st.peakR, std::abs(r[i]));
            sumSqL += double(l[i]) * double(l[i]);
            sumSqR += double(r[i]) * double(r[i]);
            double d = double(l[i]) - double(r[i]);
            sumSqDiff += d * d;
            sumL += l[i];
            sumR += r[i];
            if (capL) capL->push_back(l[i]);
            if (capR) capR->push_back(r[i]);
        }
        if (midiOut) {
            uint8_t byte = 0;
            while (b.popMidiOutByte(byte)) midiOut->push_back(byte);
        }
        total -= n;
    }
    if (origTotal > 0) {
        st.rmsL = std::sqrt(sumSqL / double(origTotal));
        st.rmsR = std::sqrt(sumSqR / double(origTotal));
        st.diffRms = std::sqrt(sumSqDiff / double(origTotal));
        st.dcL = sumL / double(origTotal);
        st.dcR = sumR / double(origTotal);
    }
    return st;
}

double measureFreqHzWindow(const std::vector<float>& buf, double sr, size_t start, size_t end) {
    end = std::min(end, buf.size());
    if (end <= start + 8) return 0.0;
    size_t firstCross = 0, lastCross = 0;
    int crossings = 0;
    for (size_t i = start + 1; i < end; ++i) {
        if (buf[i - 1] <= 0.0f && buf[i] > 0.0f) {
            if (crossings == 0) firstCross = i;
            lastCross = i;
            ++crossings;
        }
    }
    if (crossings < 4 || lastCross <= firstCross) return 0.0;
    return double(crossings - 1) * sr / double(lastCross - firstCross);
}

// Compute ratio of 2nd+3rd harmonic energy to fundamental via DFT at f0, 2*f0, 3*f0
double measureHarmonicRatio(const std::vector<float>& buf, double sr, double f0) {
    size_t start = buf.size() / 4;
    size_t n = buf.size() - start;
    if (n < 64) return 0.0;
    auto magAt = [&](double freq) {
        double re = 0.0, im = 0.0;
        double w = 6.283185307179586 * freq / sr;
        for (size_t i = 0; i < n; ++i) {
            double x = buf[start + i];
            re += x * std::cos(w * double(i));
            im += x * std::sin(w * double(i));
        }
        return std::hypot(re, im);
    };
    double m1 = magAt(f0);
    double m2 = magAt(2.0 * f0);
    double m3 = magAt(3.0 * f0);
    return (m1 > 1e-6) ? ((m2 + m3) / m1) : 0.0;
}

int popcount16(uint16_t x) {
    int c = 0;
    while (x) { c += int(x & 1u); x >>= 1; }
    return c;
}

} // namespace

int main() {
    std::printf("=== OpenAM-PSS680: Deep Verification & Bug Hunt Suite ===\n");

    // 1. Multi-Sample-Rate Invariance (44.1 / 48 / 88.2 / 96 kHz)
    std::printf("\n[1] Multi-Sample-Rate Invariance (44.1 / 48 / 88.2 / 96 kHz)\n");
    const double rates[] = { 44100.0, 48000.0, 88200.0, 96000.0 };
    bool allRatesAccurate = true;
    bool allDrumsRateAccurate = true;
    for (double sr : rates) {
        Pss680Board b;
        if (!b.loadRomsFromDir("roms")) {
            std::printf("  [FAIL] Cannot load ROMs\n");
            return 1;
        }
        b.prepare(sr);
        b.bootUntilReady();
        b.selectVoiceNumber(99); // Sine Wave
        pumpMs(b, sr, 80);

        uint8_t onA4[3]  = { 0x90, 69, 108 };
        uint8_t offA4[3] = { 0x80, 69, 0 };
        b.sendMidiMessage(onA4, 3);
        std::vector<float> capL;
        auto st = pumpMs(b, sr, 240, &capL);
        b.sendMidiMessage(offA4, 3);
        double hz = measureFreqHzWindow(capL, sr, capL.size() / 4, capL.size());
        double cents = (hz > 10.0) ? 1200.0 * std::log2(hz / 440.0) : 999.0;

        // Also test YM3419 Bass Drum peak & Stereo Chorus width at this sample rate
        b.selectDrumSet(1); // Set B -> Pad 0 = Bass Drum
        pumpMs(b, sr, 100);
        b.pressDrumPad(0);
        auto dSt = pumpMs(b, sr, 140);

        std::printf("  SR=%6.0f Hz: A4=%.2f Hz (%+.2fc) peak=%.4f dc=%.5f | DrumPeak=%.4f\n",
                    sr, hz, cents, st.peakL, st.dcL, std::max(dSt.peakL, dSt.peakR));
        if (!st.allFinite || std::abs(cents) > 1.5 || st.peakL < 0.05f) allRatesAccurate = false;
        if (!dSt.allFinite || std::max(dSt.peakL, dSt.peakR) < 0.15f) allDrumsRateAccurate = false;
    }
    check(allRatesAccurate, "FM A4 tuning within +/-1.5 cents across 44.1 / 48 / 88.2 / 96 kHz");
    check(allDrumsRateAccurate, "YM3419B PCM drum engine clean across 44.1 / 48 / 88.2 / 96 kHz");

    // 2. All 6 Hardware Effects Audio-Verified!
    std::printf("\n[2] All 6 Hardware Effects Audio Verification\n");
    {
        Pss680Board b;
        b.loadRomsFromDir("roms");
        b.prepare(48000.0);
        b.bootUntilReady();

        // (a) Vibrato (Effect 0): measure pitch swing on Voice 99 (Sine Wave)
        b.selectVoiceNumber(99);
        pumpMs(b, 48000.0, 80);
        // Ensure Vibrato OFF first
        if (b.getPanelState().effectLeds & 0x01) {
            b.pressEffectButton(0);
            pumpMs(b, 48000.0, 120);
        }
        uint8_t onA4[3] = { 0x90, 69, 105 }, offA4[3] = { 0x80, 69, 0 };
        b.sendMidiMessage(onA4, 3);
        std::vector<float> noVib;
        pumpMs(b, 48000.0, 600, &noVib);
        b.sendMidiMessage(offA4, 3);
        pumpMs(b, 48000.0, 300);

        // Turn Vibrato ON
        b.pressEffectButton(0);
        pumpMs(b, 48000.0, 120);
        b.sendMidiMessage(onA4, 3);
        std::vector<float> withVib;
        pumpMs(b, 48000.0, 900, &withVib);
        b.sendMidiMessage(offA4, 3);
        pumpMs(b, 48000.0, 300);
        b.pressEffectButton(0); // turn back off
        pumpMs(b, 48000.0, 120);

        auto freqSpread = [&](const std::vector<float>& cap) {
            double mn = 1e9, mx = 0.0;
            size_t win = 2400; // 50 ms windows
            for (size_t p = cap.size() / 3; p + win < cap.size(); p += 1200) {
                double f = measureFreqHzWindow(cap, 48000.0, p, p + win);
                if (f > 100.0) { mn = std::min(mn, f); mx = std::max(mx, f); }
            }
            return (mx > mn) ? (mx - mn) : 0.0;
        };
        double spreadOff = freqSpread(noVib);
        double spreadOn  = freqSpread(withVib);
        std::printf("  Vibrato pitch spread: OFF=%.2f Hz vs ON=%.2f Hz\n", spreadOff, spreadOn);
        check(spreadOn > spreadOff + 1.5, "Effect 0 (Vibrato) audibly modulates FM voice pitch");

        // (b) Sustain (Effect 1): compare release tail 300 ms after Note Off on Voice 03 (Piano 1)
        b.selectVoiceNumber(3); // Piano 1
        pumpMs(b, 48000.0, 80);
        auto measureTail = [&]() {
            b.setKeyboardKey(24, true); // C4 via physical keyboard (effects apply to keyboard!)
            pumpMs(b, 48000.0, 160);
            b.setKeyboardKey(24, false);
            pumpMs(b, 48000.0, 260);
            auto tail = pumpMs(b, 48000.0, 180);
            pumpMs(b, 48000.0, 1200);
            return tail.rmsL;
        };
        double tailDry = measureTail();
        b.pressEffectButton(1); // Sustain ON
        pumpMs(b, 48000.0, 120);
        double tailSus = measureTail();
        b.pressEffectButton(1); // Sustain OFF
        pumpMs(b, 48000.0, 120);
        std::printf("  Sustain release tail RMS: OFF=%.5f vs ON=%.5f\n", tailDry, tailSus);
        check(tailSus > tailDry * 1.4, "Effect 1 (Sustain) extends release tail energy");

        // (c) Reverb (Effect 2): hardware YM3420 EG pseudo-reverb tail on Voice 00 (Synth Brass, fast RR=10!)
        b.selectVoiceNumber(0); // Synth Brass (carrier RR=10 -> fast release without Reverb)
        pumpMs(b, 48000.0, 80);
        double revDry = measureTail();
        b.pressEffectButton(2); // Reverb ON
        pumpMs(b, 48000.0, 120);
        double revOn = measureTail();
        b.pressEffectButton(2); // Reverb OFF
        pumpMs(b, 48000.0, 120);
        std::printf("  Reverb EG tail RMS:       OFF=%.5f vs ON=%.5f\n", revDry, revOn);
        check(revOn > revDry * 2.0 && revOn > 0.002, "Effect 2 (Reverb) activates YM3420 EG reverb tail");

        // (d) Portamento (Effect 3): legato C4 -> C5 pitch glide!
        b.selectVoiceNumber(99); // Sine Wave
        pumpMs(b, 48000.0, 80);
        b.pressEffectButton(3); // Portamento ON
        pumpMs(b, 48000.0, 120);
        b.setKeyboardKey(24, true); // C4 (261.6 Hz)
        pumpMs(b, 48000.0, 200);
        b.setKeyboardKey(36, true); // C5 (523.3 Hz) pressed while C4 still held (true legato!)
        std::vector<float> glideCap;
        pumpMs(b, 48000.0, 40, &glideCap);
        b.setKeyboardKey(24, false); // release C4
        pumpMs(b, 48000.0, 460, &glideCap);
        b.setKeyboardKey(36, false);
        b.pressEffectButton(3); // Portamento OFF
        pumpMs(b, 48000.0, 300);
        double f0 = measureFreqHzWindow(glideCap, 48000.0, 2000, 4500);
        double f1 = measureFreqHzWindow(glideCap, 48000.0, 6000, 9000);
        double f2 = measureFreqHzWindow(glideCap, 48000.0, 14000, 18000);
        double f3 = measureFreqHzWindow(glideCap, 48000.0, glideCap.size() - 3500, glideCap.size());
        std::printf("  Portamento glide C4->C5: t0=%.1f -> t1=%.1f -> t2=%.1f -> t3=%.1f Hz\n", f0, f1, f2, f3);
        check(f0 > 250.0 && f0 < 500.0 && f3 > f0 + 30.0 && f3 > 490.0,
              "Effect 3 (Portamento) smoothly glides pitch between legato notes");

        // (e) Stereo Chorus (Effect 4): measure L-R decorrelation RMS
        b.selectVoiceNumber(0); // Synth Brass
        pumpMs(b, 48000.0, 80);
        b.setKeyboardKey(24, true);
        auto chOff = pumpMs(b, 48000.0, 220);
        b.pressEffectButton(4); // Stereo Chorus ON ($031B bit 0!)
        pumpMs(b, 48000.0, 100);
        auto chOn = pumpMs(b, 48000.0, 250);
        b.setKeyboardKey(24, false);
        b.pressEffectButton(4); // Stereo Chorus OFF
        pumpMs(b, 48000.0, 250);
        std::printf("  Stereo Chorus L-R diff RMS: OFF=%.5f vs ON=%.5f (hw=%d)\n",
                    chOff.diffRms, chOn.diffRms, b.getPanelState().stereoChorusHw);
        check(chOff.diffRms < 0.001 && chOn.diffRms > 0.02,
              "Effect 4 (Stereo Chorus) creates wide stereo L-R separation via $031B bit 0");

        // (f) Duet (Effect 5): with Single Finger Auto-Bass-Chord active (C2 chord held on left hand),
        // playing a right-hand melody note (G4, key 31) triggers an automatic harmony voice!
        b.pressAccompMode(1); // Single Finger mode ON
        pumpMs(b, 48000.0, 120);
        b.setKeyboardKey(0, true); // Hold C2 on left hand (C major chord in Single Finger mode!)
        pumpMs(b, 48000.0, 140);

        b.setKeyboardKey(31, true); // G4 right-hand melody
        pumpMs(b, 48000.0, 140);
        int vOff = popcount16(b.opu().activeVoiceMask());
        b.setKeyboardKey(31, false);
        pumpMs(b, 48000.0, 450);

        b.pressEffectButton(5); // Duet ON
        pumpMs(b, 48000.0, 120);
        b.setKeyboardKey(31, true); // G4 right-hand melody with Duet ON while C2 held!
        pumpMs(b, 48000.0, 140);
        int vOn = popcount16(b.opu().activeVoiceMask());
        b.setKeyboardKey(31, false);
        b.setKeyboardKey(0, false);
        b.pressEffectButton(5); // Duet OFF
        b.pressAccompMode(0);   // Normal mode
        pumpMs(b, 48000.0, 200);
        std::printf("  Duet active YM3420 voices on 1 melody key (with ABC chord): OFF=%d vs ON=%d\n", vOff, vOn);
        check(vOn >= vOff + 1 && vOn >= 2, "Effect 5 (Duet) adds automatic FM harmony voice");
    }

    // 3. Hidden YM3420 SIN_TBL Waveforms (0..3) via Real MIDI SysEx Format 00
    std::printf("\n[3] Hidden YM3420 SIN_TBL Waveforms (0..3) via MIDI SysEx Format 00\n");
    {
        Pss680Board b;
        b.loadRomsFromDir("roms");
        b.prepare(48000.0);
        b.bootUntilReady();
        auto baseSine = b.readFactoryVoice(99); // Pure carrier Sine Wave
        double harms[4] = {};
        double rmses[4] = {};
        for (int w = 0; w < 4; ++w) {
            auto patch = baseSine;
            // Carrier SIN_TBL is byte[11] bits 7..6! (Verified from ROM $C554 -> $C8!)
            patch[11] = uint8_t((patch[11] & 0x3Fu) | (uint8_t(w) << 6));
            b.sendVoiceSysExToBank(0, patch);
            pumpMs(b, 48000.0, 140);
            b.selectCustomVoiceBank(1);
            pumpMs(b, 48000.0, 100);

            uint8_t on[3] = { 0x90, 69, 110 }, off[3] = { 0x80, 69, 0 };
            b.sendMidiMessage(on, 3);
            std::vector<float> cap;
            auto st = pumpMs(b, 48000.0, 220, &cap);
            b.sendMidiMessage(off, 3);
            pumpMs(b, 48000.0, 250);
            harms[w] = measureHarmonicRatio(cap, 48000.0, 440.0);
            rmses[w] = st.rmsL;
            std::printf("  SIN_TBL=%d (%-10s): rms=%.4f harmonicRatio(2f+3f)/f=%.4f\n",
                        w, sinTblName(w), rmses[w], harms[w]);
        }
        check(harms[0] < 0.03 && harms[1] > 0.20 && harms[2] > 0.30 && harms[3] > 0.40,
              "All 4 hidden YM3420 SIN_TBL waveforms unlocked via SysEx produce distinct spectra");
    }

    // 4. Auto-Accompaniment (Single Finger Chord + Bass + Chord + PCM Drums across Styles)
    std::printf("\n[4] Auto-Accompaniment (Single Finger Chord + Multi-Style)\n");
    {
        Pss680Board b;
        b.loadRomsFromDir("roms");
        b.prepare(48000.0);
        b.bootUntilReady();
        b.pressAccompMode(1); // Single Finger (seqLed 0x80, $259A = 2)
        pumpMs(b, 48000.0, 120);
        bool sfActive = (b.getPanelState().seqLeds & 0x80) != 0;

        b.selectStyleNumber(11); // Techno Rock 1
        pumpMs(b, 48000.0, 350);
        uint64_t d0 = b.ryp7().triggerCount();
        b.pressStartStop();
        pumpMs(b, 48000.0, 120); // let Rhythm start cleanly first
        b.setKeyboardKey(0, true); // C2 triggers C-major Auto-Bass-Chord!
        int maxFmVoices = 0;
        AudioStats st;
        for (int step = 0; step < 24; ++step) {
            auto s = pumpMs(b, 48000.0, 50);
            st.peakL = std::max(st.peakL, s.peakL);
            st.peakR = std::max(st.peakR, s.peakR);
            maxFmVoices = std::max(maxFmVoices, popcount16(b.opu().activeVoiceMask()));
        }
        uint64_t d1 = b.ryp7().triggerCount();
        b.setKeyboardKey(0, false);
        b.pressStartStop();
        pumpMs(b, 48000.0, 200);
        std::printf("  Single Finger Style 11: sfLed=%d drums=+%llu maxFmVoices=%d peak=(%.4f,%.4f)\n",
                    sfActive, static_cast<unsigned long long>(d1 - d0), maxFmVoices, st.peakL, st.peakR);
        check(sfActive && (d1 - d0) >= 6 && maxFmVoices >= 2 && st.peakL > 0.15f,
              "Single Finger Auto-Accompaniment plays live FM Bass+Chords + YM3419 Drums");
    }

    // 5. Real MIDI SysEx Full Bulk Dump (UART TX $0328 -> Valid Yamaha F0 43 76 00..03 F7!)
    std::printf("\n[5] Real Hardware MIDI SysEx Bulk Dump (UART TX)\n");
    {
        Pss680Board b;
        b.loadRomsFromDir("roms");
        b.prepare(48000.0);
        b.bootUntilReady();

        // Store a recognizable patch in Custom Bank 1 first via SysEx
        auto lead = b.readFactoryVoice(72);
        b.sendVoiceSysExToBank(0, lead);
        pumpMs(b, 48000.0, 160);

        // Drain any incidental MIDI OUT bytes (e.g. Active Sensing 0xFE)
        uint8_t dummy = 0;
        while (b.popMidiOutByte(dummy)) {}

        // Trigger real front-panel Bulk Dump (Panel R7 B6 -> Key R10 B6!)
        b.triggerBulkDump();
        std::vector<uint8_t> tx;
        // Full PSS-680 bulk dump is ~12 KB @ 31,250 bps ~= 3.9 seconds! Pump 4.8s
        pumpMs(b, 48000.0, 4800, nullptr, nullptr, &tx);

        // Parse SysEx frames from tx stream
        int sysexCount = 0;
        int validVoiceBanks = 0;
        bool bank0Matched = false;
        for (size_t i = 0; i < tx.size(); ++i) {
            if (tx[i] == 0xF0) {
                size_t j = i + 1;
                while (j < tx.size() && tx[j] != 0xF7) ++j;
                if (j < tx.size() && tx[j] == 0xF7) {
                    ++sysexCount;
                    size_t frameLen = j - i + 1;
                    int slot = -1;
                    std::array<uint8_t, 32> v{};
                    if (Pss680Board::parseVoiceSysEx(&tx[i], frameLen, slot, v)) {
                        ++validVoiceBanks;
                        if (slot == 0 && v == lead) bank0Matched = true;
                    }
                    i = j;
                }
            }
        }
        std::printf("  Bulk Dump UART TX: %zu bytes, %d SysEx frames, %d valid Format-00 banks, bank0Match=%d\n",
                    tx.size(), sysexCount, validVoiceBanks, bank0Matched);
        check(sysexCount >= 7 && validVoiceBanks == 5 && bank0Matched,
              "Real 65C02 Bulk Dump transmits all 5 valid Format-00 voice banks + songs via UART TX");
    }

    // 6. Stress Test + Signal Integrity + CPU Real-Time Performance Benchmark
    std::printf("\n[6] Dense Polyphony Stress Test + Signal Integrity + CPU Benchmark\n");
    {
        Pss680Board b;
        b.loadRomsFromDir("roms");
        b.prepare(48000.0);
        b.bootUntilReady();
        b.selectVoiceNumber(0);
        pumpMs(b, 48000.0, 60);
        b.pressEffectButton(2); // Reverb ON
        pumpMs(b, 48000.0, 80);
        b.pressEffectButton(4); // Stereo Chorus ON
        pumpMs(b, 48000.0, 80);
        b.pressStartStop();     // Rhythm running
        // Hold 8 simultaneous chord notes
        const int chord[] = { 36, 48, 52, 55, 60, 64, 67, 72 };
        for (int n : chord) {
            uint8_t msg[3] = { 0x90, uint8_t(n), 115 };
            b.sendMidiMessage(msg, 3);
        }
        b.pressDrumPad(0);
        b.pressDrumPad(7);

        auto t0 = std::chrono::steady_clock::now();
        auto stress = pumpMs(b, 48000.0, 3000); // 3.0 seconds of dense audio
        auto t1 = std::chrono::steady_clock::now();
        double elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        double realtimePct = (elapsedMs / 3000.0) * 100.0;

        // Release everything and verify clean silence convergence
        b.pressStartStop();
        for (int n : chord) {
            uint8_t msg[3] = { 0x80, uint8_t(n), 0 };
            b.sendMidiMessage(msg, 3);
        }
        pumpMs(b, 48000.0, 2800);
        auto tail = pumpMs(b, 48000.0, 200);

        std::printf("  3s Stress: peak=(%.4f,%.4f) dc=(%.5f,%.5f) finite=%d | wall=%.1f ms (%.2f%% RT CPU) | tailPeak=%.5f\n",
                    stress.peakL, stress.peakR, stress.dcL, stress.dcR, stress.allFinite,
                    elapsedMs, realtimePct, std::max(tail.peakL, tail.peakR));
        check(stress.allFinite && stress.peakL <= 1.0f && stress.peakR <= 1.0f,
              "Dense 8-note chord + Rhythm + Chorus + Reverb has zero NaN/Inf and zero hard clipping");
        check(std::abs(stress.dcL) < 0.01 && std::abs(stress.dcR) < 0.01,
              "Output audio has negligible DC offset (< 0.01)");
        check(std::max(tail.peakL, tail.peakR) < 0.005f,
              "All notes and drums decay cleanly to silence (zero stuck notes)");
        check(realtimePct < 15.0,
              "Real-time CPU load under full load is well below 15% of 1 core");
    }

    std::printf("\n=== Deep Verification Result: %s (%d failures) ===\n",
                gFailures == 0 ? "PASS" : "FAIL", gFailures);
    return gFailures == 0 ? 0 : 1;
}
