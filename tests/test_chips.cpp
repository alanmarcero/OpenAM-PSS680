#include "dsp/StereoChorus.h"
#include "emu/Ym3419Ryp7.h"
#include "emu/Ym3420Opu.h"
#include <cmath>
#include <cstdio>
#include <fstream>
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

double measureFreqHz(const std::vector<float>& buf, double sr) {
    // Count positive-going zero crossings in steady state (skip first 10%)
    size_t start = buf.size() / 10;
    size_t firstCross = 0, lastCross = 0;
    int crossings = 0;
    for (size_t i = start + 1; i < buf.size(); ++i) {
        if (buf[i - 1] <= 0.0f && buf[i] > 0.0f) {
            if (crossings == 0) firstCross = i;
            lastCross = i;
            ++crossings;
        }
    }
    if (crossings < 4 || lastCross <= firstCross) return 0.0;
    return double(crossings - 1) * sr / double(lastCross - firstCross);
}

void writeVoicePitch(Ym3420Opu& opu, int voice, uint16_t fnum, uint8_t block) {
    int g = voice >> 1;
    uint8_t sBit = (voice & 1) ? 0x80u : 0x00u;
    opu.writeReg(uint8_t(0x28 + g), uint8_t(sBit | ((fnum >> 6) & 0x1Fu)));
    opu.writeReg(uint8_t(0x30 + g), uint8_t(sBit | (fnum & 0x3Fu)));
    opu.writeReg(uint8_t(0x38 + g), uint8_t(sBit | (((fnum >> 11) & 0x03u) << 5) | ((block & 0x07u) << 2)));
}

void setupPureSineVoice(Ym3420Opu& opu, int voice, uint8_t sinTbl = 0, bool egReverb = false) {
    int g = voice >> 1;
    uint8_t sBit = (voice & 1) ? 0x80u : 0x00u;
    uint8_t opBase = uint8_t(((voice & 1) ? 0x10 : 0x00) + g);

    opu.writeReg(uint8_t(0x20 + g), uint8_t(sBit | 0x40u)); // out enable, FB=0
    opu.writeReg(uint8_t(0x18 + g), sBit);                  // PMS=0, AMS=0
    // Modulator silent (TL=127)
    opu.writeReg(uint8_t(0x40 + opBase), 0x01);
    opu.writeReg(uint8_t(0x60 + opBase), 0x7F);
    opu.writeReg(uint8_t(0x80 + opBase), 0x3F);
    opu.writeReg(uint8_t(0xA0 + opBase), 0x00);
    opu.writeReg(uint8_t(0xC0 + opBase), 0x00);
    opu.writeReg(uint8_t(0xE0 + opBase), 0x08);
    // Carrier full level (TL=0), instant attack, infinite sustain (D2R=0), RR=8
    opu.writeReg(uint8_t(0x48 + opBase), 0x01);
    opu.writeReg(uint8_t(0x68 + opBase), uint8_t(egReverb ? 0x80u : 0x00u));
    opu.writeReg(uint8_t(0x88 + opBase), 0x3F);
    opu.writeReg(uint8_t(0xA8 + opBase), 0x00);
    opu.writeReg(uint8_t(0xC8 + opBase), uint8_t((sinTbl & 3u) << 6));
    opu.writeReg(uint8_t(0xE8 + opBase), 0x08);
}

} // namespace

int main() {
    std::printf("=== OpenAM-PSS680: YM3420 OPU, YM3419 RYP7 & StereoChorus Verification ===\n");

    // 1. YM3420 exact pitch test using Yamaha's own $5D7B F-Numbers!
    {
        Ym3420Opu opu;
        setupPureSineVoice(opu, 0);
        writeVoicePitch(opu, 0, 4027, 4); // A4 from ROM $5D7B
        opu.writeReg(0x08, 0x18 | 0);     // Key-on voice 0 (group 0, sub-voice 0)

        std::vector<float> buf(12000);
        for (auto& s : buf) s = opu.clockSample();
        double hzA4 = measureFreqHz(buf, Ym3420Opu::kSampleRate);
        double centsA4 = 1200.0 * std::log2(hzA4 / 440.0);
        std::printf("  Measured A4 = %.3f Hz (%.2f cents)\n", hzA4, centsA4);
        check(std::abs(centsA4) < 1.0, "YM3420 A4 tuning within +/-1.0 cent of 440.0 Hz");

        // Test sub-voice 1 (odd voice index 1 on group 0) at C4 (fnum=2394, block=4)
        opu.reset();
        setupPureSineVoice(opu, 1);
        writeVoicePitch(opu, 1, 2394, 4); // C4
        opu.writeReg(0x08, 0x60 | 0);     // Key-on voice 1 (group 0, sub-voice 1)
        for (auto& s : buf) s = opu.clockSample();
        double hzC4 = measureFreqHz(buf, Ym3420Opu::kSampleRate);
        double centsC4 = 1200.0 * std::log2(hzC4 / 261.625565);
        std::printf("  Measured C4 (odd sub-voice 1) = %.3f Hz (%.2f cents)\n", hzC4, centsC4);
        check(std::abs(centsC4) < 1.0, "YM3420 odd sub-voice C4 tuning within +/-1.0 cent");
    }

    // 2. YM3420 all 12 voices independent & simultaneous + 4 SIN_TBL waveforms distinct
    {
        Ym3420Opu opu;
        double rms[4] = {};
        for (int w = 0; w < 4; ++w) {
            opu.reset();
            setupPureSineVoice(opu, 4, uint8_t(w));
            writeVoicePitch(opu, 4, 4027, 4);
            opu.writeReg(0x08, 0x18 | 2); // voice 4 = group 2, sub 0
            double acc = 0.0;
            for (int i = 0; i < 4096; ++i) {
                float s = opu.clockSample();
                acc += double(s) * double(s);
            }
            rms[w] = std::sqrt(acc / 4096.0);
        }
        std::printf("  SIN_TBL RMS: Sine=%.4f Sin^2=%.4f Half=%.4f Half^2=%.4f\n",
                    rms[0], rms[1], rms[2], rms[3]);
        check(rms[0] > rms[1] && rms[1] > 0.01 && rms[2] > rms[3] && rms[3] > 0.01,
              "YM3420 all 4 SIN_TBL waveforms distinct & active");

        // All 12 voices simultaneously
        opu.reset();
        for (int v = 0; v < 12; ++v) {
            setupPureSineVoice(opu, v);
            writeVoicePitch(opu, v, uint16_t(2400 + v * 150), 4);
        }
        for (int g = 0; g < 6; ++g) {
            opu.writeReg(0x08, uint8_t(0x78 | g)); // both sub-voices ON
        }
        for (int i = 0; i < 200; ++i) (void)opu.clockSample();
        check(opu.activeVoiceMask() == 0x0FFFu, "YM3420 all 12 voices active simultaneously");
    }

    // 3. YM3420 Hardware EG-Reverb tail ($68 bit 7)
    {
        Ym3420Opu opuNoRev, opuRev;
        setupPureSineVoice(opuNoRev, 0, 0, false);
        setupPureSineVoice(opuRev,   0, 0, true);
        writeVoicePitch(opuNoRev, 0, 4027, 4);
        writeVoicePitch(opuRev,   0, 4027, 4);
        opuNoRev.writeReg(0x08, 0x18);
        opuRev.writeReg(0x08, 0x18);
        for (int i = 0; i < 4000; ++i) { (void)opuNoRev.clockSample(); (void)opuRev.clockSample(); }
        // Key-off both
        opuNoRev.writeReg(0x08, 0x00);
        opuRev.writeReg(0x08, 0x00);
        // After 500 ms (~28645 samples), non-reverb RR=8 should be silent, EG-reverb should still ring!
        float peakNoRev = 0.0f, peakRev = 0.0f;
        for (int i = 0; i < 28645; ++i) { (void)opuNoRev.clockSample(); (void)opuRev.clockSample(); }
        for (int i = 0; i < 2000; ++i) {
            peakNoRev = std::max(peakNoRev, std::abs(opuNoRev.clockSample()));
            peakRev   = std::max(peakRev,   std::abs(opuRev.clockSample()));
        }
        std::printf("  After 500ms release: dryPeak=%.5f egReverbPeak=%.5f\n", peakNoRev, peakRev);
        check(peakNoRev < 0.002f && peakRev > 0.008f, "YM3420 hardware EG-Reverb ($68 bit 7) sustains tail");
    }

    // 4. YM3420 Hardware Timer 0 tempo accuracy (BPM 120 => reload 296 => 96 Hz => 48 Hz after /2)
    {
        Ym3420Opu opu;
        opu.writeReg(0x0A, 0x04); // Timer 0 hi=4
        opu.writeReg(0x0B, 0x28); // Timer 0 lo=40 => (4<<6)|40 = 296
        opu.writeReg(0x0C, 0x07); // Run + IRQ + Clear
        int overflows = 0;
        for (int i = 0; i < 57292; ++i) { // 1.000 second
            (void)opu.clockSample();
            if (opu.irqPending()) {
                ++overflows;
                opu.writeReg(0x0C, 0x07);
            }
        }
        double bpmMeasured = double(overflows) / 2.0 * 60.0 / 24.0;
        std::printf("  Timer 0 @ reload=296: %d IRQs/sec => %.2f BPM\n", overflows, bpmMeasured);
        check(std::abs(bpmMeasured - 120.0) < 0.5, "YM3420 Timer 0 accurate to 120.0 BPM");
    }

    // 5. YM3419 RYP7 wave ROM decode & stereo playback
    {
        std::ifstream f("roms/yamaha_pss680_XE405B00_wave.bin", std::ios::binary | std::ios::ate);
        if (f.is_open()) {
            size_t sz = size_t(f.tellg());
            std::vector<uint8_t> rom(sz);
            f.seekg(0);
            f.read(reinterpret_cast<char*>(rom.data()), std::streamsize(sz));
            Ym3419Ryp7 ryp;
            check(ryp.loadWaveRom(rom.data(), rom.size()), "YM3419 loads 256 KB XE405B00_wave.bin");
            check(ryp.wave(0).samples.size() == 1311 && !ryp.wave(0).is8Bit, "Wave 00 (12-bit Bass Drum) exact 1311 frames");
            check(ryp.wave(1).samples.size() == 3599 &&  ryp.wave(1).is8Bit, "Wave 01 (8-bit Snare) exact 3599 frames");
            check(ryp.wave(5).samples.size() == 22047 && !ryp.wave(5).is8Bit, "Wave 05 (12-bit Crash) exact 22047 frames");

            // Trigger wave 0 hard-left (pan=0, atten=0) and wave 1 hard-right (pan=7, atten=0)
            ryp.writeReg(1, (0 << 5) | 0);
            ryp.writeReg(2, 0);
            ryp.writeReg(0, 0);
            float pL = 0.0f, pR = 0.0f;
            for (int i = 0; i < 1000; ++i) {
                float l, r;
                ryp.clockSample(48000.0, l, r);
                pL = std::max(pL, std::abs(l));
                pR = std::max(pR, std::abs(r));
            }
            check(pL > 0.1f && pR < 0.001f, "YM3419 hard-left pan isolates L channel");
        } else {
            std::printf("  [SKIP] roms/yamaha_pss680_XE405B00_wave.bin not in cwd\n");
        }
    }

    // 6. StereoChorus unity bypass & stereo decorrelation
    {
        StereoChorus ch;
        ch.prepare(48000.0);
        ch.setEnabled(false);
        float l = 0, r = 0;
        ch.processSample(0.5f, l, r);
        check(std::abs(l - 0.5f) < 1e-5f && std::abs(r - 0.5f) < 1e-5f, "StereoChorus bypass exact unity");

        ch.setEnabled(true);
        double diffEnergy = 0.0, sumEnergy = 0.0;
        for (int i = 0; i < 4800; ++i) {
            float in = 0.4f * std::sin(2.0f * 3.14159265f * 440.0f * float(i) / 48000.0f);
            ch.processSample(in, l, r);
            diffEnergy += double(l - r) * double(l - r);
            sumEnergy  += double(l + r) * double(l + r);
        }
        check(diffEnergy > 1.0 && sumEnergy > 1.0, "StereoChorus produces genuine stereo width");
    }

    // 7. Regressions: 23-bit low-note phase resolution (no >>3 truncation) & AR=0 silence with KSR>0
    {
        Ym3420Opu a, b;
        setupPureSineVoice(a, 0); setupPureSineVoice(b, 0);
        writeVoicePitch(a, 0, 2000, 0);
        writeVoicePitch(b, 0, 2004, 0); // would have truncated identically under >>3 if mod 8 matched; verify exact 4/2000 ratio
        a.writeReg(0x08, 0x18); b.writeReg(0x08, 0x18);
        std::vector<float> ba(48000), bb(48000);
        for (int i = 0; i < 48000; ++i) { ba[i] = a.clockSample(); bb[i] = b.clockSample(); }
        double fa = measureFreqHz(ba, Ym3420Opu::kSampleRate);
        double fb = measureFreqHz(bb, Ym3420Opu::kSampleRate);
        check(fb > fa && std::abs(fb - fa * (2004.0 / 2000.0)) < 0.05,
              "YM3420 23-bit phase accumulator preserves low-note sub-LSB fnum steps");

        Ym3420Opu c;
        setupPureSineVoice(c, 0);
        c.writeReg(0x88, 0xC0); // KS=3, AR=0 -> must remain silent!
        writeVoicePitch(c, 0, 4027, 7);
        c.writeReg(0x08, 0x18);
        float pk = 0.0f;
        for (int i = 0; i < 4000; ++i) pk = std::max(pk, std::abs(c.clockSample()));
        check(pk < 1e-6f, "YM3420 AR=0 stays silent even with KS=3 at high block");

        // Regression: YM3420 max FM modulation index is 4*pi (not 8*pi).
        // With mod MUL=0 (0.5*fc), car MUL=1 (fc), TL=32 (-24 dB): beta = pi/4 (~0.7854),
        // so |J1(beta)/J0(beta)| ~= 0.426 (whereas an erroneous 8*pi index gives ~1.20).
        Ym3420Opu fm;
        setupPureSineVoice(fm, 0);
        fm.writeReg(0x40, 0x00); // mod MUL=0 (0.5x)
        fm.writeReg(0x60, 32);   // mod TL=32 (-24 dB)
        writeVoicePitch(fm, 0, 2394, 4);
        fm.writeReg(0x08, 0x18);
        constexpr int N = 32768;
        std::vector<double> x(N);
        for (int i = 0; i < 4096; ++i) (void)fm.clockSample();
        for (int i = 0; i < N; ++i) x[i] = fm.clockSample();
        const double fc = measureFreqHz(std::vector<float>(x.begin(), x.end()), Ym3420Opu::kSampleRate);
        auto dftMag = [&](double hz) {
            double re = 0.0, im = 0.0;
            const double w = 2.0 * 3.14159265358979323846 * hz / Ym3420Opu::kSampleRate;
            for (int i = 0; i < N; ++i) { re += x[i] * std::cos(w * i); im += x[i] * std::sin(w * i); }
            return std::hypot(re, im);
        };
        const double j0 = dftMag(fc);
        const double j1 = dftMag(1.5 * fc);
        const double ratio = j1 / std::max(1e-9, j0);
        std::printf("  YM3420 FM TL=32 Bessel |J1/J0| = %.4f (expected ~0.426)\n", ratio);
        check(ratio > 0.35 && ratio < 0.52, "YM3420 FM modulation index matches 4*pi (|J1/J0| ~= 0.426 at TL=32)");

        // Regressions: Yamaha OPM/OPN/OPU EG increment rates (1 frozen, 2=6, 3=8 @ 24576 ticks, 55=224 @ 64 ticks),
        // RR=0 decays (rate 2, not infinite), and AR=63 D1L=0 D1R=63 D2R=0 does not overshoot past 0.
        auto runDecay = [](uint8_t r, uint32_t egTicks) {
            Ym3420Opu u;
            u.writeReg(0x20, 0x40); u.writeReg(0x48, 0x01); u.writeReg(0x68, 0x00);
            u.writeReg(0x88, 0x3F); u.writeReg(0xA8, r); u.writeReg(0xC8, r); u.writeReg(0xE8, 0xF8);
            u.writeReg(0x08, 0x10);
            for (uint32_t i = 0; i < egTicks * 3; ++i) (void)u.clockSample();
            return u.voice(0).op[1].egAtt;
        };
        check(runDecay(1, 24576) == 0 && runDecay(2, 24576) == 6 && runDecay(3, 24576) == 8 && runDecay(55, 64) == 224,
              "YM3420 EG rates 1/2/3/55 match Yamaha OPM/OPN increment table");
        {
            Ym3420Opu u;
            setupPureSineVoice(u, 0);
            writeVoicePitch(u, 0, 0, 0);
            u.writeReg(0xE8, 0x00); // D1L=0, RR=0
            u.writeReg(0x08, 0x10);
            for (int i = 0; i < 30; ++i) (void)u.clockSample();
            u.writeReg(0x08, 0x00);
            for (int i = 0; i < 65536; ++i) (void)u.clockSample();
            check(u.voice(0).op[1].egAtt > 0, "YM3420 RR=0 decays slowly (rate 2) instead of holding forever");
        }
        {
            // PSS680-002: kReverbTail must not accelerate RR=0 from baseRate 2 to 20 once egAtt >= 0x0C0u.
            Ym3420Opu dry, rev;
            setupPureSineVoice(dry, 0, 0, false);
            setupPureSineVoice(rev, 0, 0, true);
            writeVoicePitch(dry, 0, 0x1800, 7);
            writeVoicePitch(rev, 0, 0x1800, 7);
            dry.writeReg(0x88, 0xFF); // RKS=3, AR=63 (fast reach past 0x0C0u while preserving baseRate=2)
            rev.writeReg(0x88, 0xFF);
            dry.writeReg(0xE8, 0x00); // D1L=0, RR=0
            rev.writeReg(0xE8, 0x00);
            dry.writeReg(0x08, 0x10);
            rev.writeReg(0x08, 0x10);
            for (int i = 0; i < 30; ++i) { (void)dry.clockSample(); (void)rev.clockSample(); }
            dry.writeReg(0x08, 0x00);
            rev.writeReg(0x08, 0x00);
            bool enteredTail = false;
            for (int i = 0; i < 20000 && !enteredTail; ++i) {
                (void)dry.clockSample();
                (void)rev.clockSample();
                enteredTail = (rev.voice(0).op[1].egState == Ym3420Opu::EgState::kReverbTail);
            }
            for (int i = 0; i < 400; ++i) { (void)dry.clockSample(); (void)rev.clockSample(); }
            check(enteredTail && rev.voice(0).op[1].egAtt == dry.voice(0).op[1].egAtt,
                  "YM3420 kReverbTail preserves RR=0 baseRate 2 (identical trajectory to non-reverb)");
        }
        {
            Ym3420Opu u;
            u.writeReg(0x20, 0x40); u.writeReg(0x48, 0x01); u.writeReg(0x68, 0x00);
            u.writeReg(0x88, 0x3F); u.writeReg(0xA8, 0x3F); u.writeReg(0xC8, 0x00); u.writeReg(0xE8, 0x08);
            u.writeReg(0x08, 0x10);
            for (int i = 0; i < 30; ++i) (void)u.clockSample();
            check(u.voice(0).op[1].egAtt == 0 && u.voice(0).op[1].egState == Ym3420Opu::EgState::kDecay2,
                  "YM3420 AR=63 D1L=0 D1R=63 D2R=0 holds 0 dB with zero overshoot");
        }
    }

    std::printf("=== Chip Verification Result: %s (%d failures) ===\n",
                gFailures == 0 ? "PASS" : "FAIL", gFailures);
    return gFailures == 0 ? 0 : 1;
}
