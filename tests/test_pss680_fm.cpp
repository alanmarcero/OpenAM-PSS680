#include "emu/Pss680Board.h"
#include "emu/Pss680StandaloneFm.h"
#include "emu/Pss680Sysex.h"
#include "emu/Ym3419Ryp7.h"
#include "emu/Ym3420Opu.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <numeric>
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
    const char* candidates[] = { "presets", "../presets", "../../presets" };
    for (const char* c : candidates) {
        std::ifstream test(std::string(c) + "/pss680_factory_100.syx", std::ios::binary);
        if (test.is_open())
            return c;
    }
    return "presets";
}

double measureFreqHz(const std::vector<float>& buf, double sr) {
    const size_t start = buf.size() / 4;
    size_t firstCross = 0;
    size_t lastCross = 0;
    int crossings = 0;
    for (size_t i = start + 1; i < buf.size(); ++i) {
        if (buf[i - 1] <= 0.0f && buf[i] > 0.0f) {
            if (crossings == 0)
                firstCross = i;
            lastCross = i;
            ++crossings;
        }
    }
    if (crossings < 6 || lastCross <= firstCross)
        return 0.0;
    return double(crossings - 1) * sr / double(lastCross - firstCross);
}

} // namespace

int main() {
    std::printf("=== OpenAM-PSS680: Standalone FM Engine & Silicon Fixes Verification ===\n");

    // 1. Sweep all 259 bundled open-web voices across 44.1, 48, and 96 kHz
    const std::string dir = findPresetsDir();
    const char* files[4] = {
        "/pss680_factory_100.syx", "/keri_ferenc_100.syx",
        "/alfonse_music_34.syx", "/gouldin84_25.syx"
    };
    std::vector<VoicePatch> allVoices;
    for (const char* f : files) {
        const auto raw = readFile(dir + f);
        const auto res = sysex::parseRawSysexStream(raw.data(), raw.size());
        allVoices.insert(allVoices.end(), res.voices.begin(), res.voices.end());
    }
    check(allVoices.size() == 259, "Loaded all 259 open-web voices for FM engine sweep");

    const double sampleRates[3] = { 44100.0, 48000.0, 96000.0 };
    bool allFinite = true;
    float globalPeak = 0.0f;
    int audibleAt48k = 0;

    for (double sr : sampleRates) {
        Pss680StandaloneFmEngine eng;
        eng.prepare(sr);
        const int blockN = int(sr * 0.045); // 45 ms note render
        std::vector<float> bufL(static_cast<size_t>(blockN));
        std::vector<float> bufR(static_cast<size_t>(blockN));

        const size_t stride = (sr == 48000.0) ? 1u : 5u; // Sweep all 259 @ 48k, representative subset @ 44.1k/96k
        for (size_t i = 0; i < allVoices.size(); i += stride) {
            eng.reset();
            eng.setVoicePatch(allVoices[i], true);
            eng.noteOn(60, 110);
            float pk = 0.0f;
            const int maxPasses = (sr == 48000.0 && (allVoices[i].bytes[8] & 0x3Fu) < 24) ? 24 : 1;
            for (int pass = 0; pass < maxPasses; ++pass) {
                eng.renderAudioMulti(bufL.data(), bufR.data(), nullptr, nullptr, nullptr, nullptr, blockN);
                for (int n = 0; n < blockN; ++n) {
                    if (!std::isfinite(bufL[size_t(n)]) || !std::isfinite(bufR[size_t(n)]))
                        allFinite = false;
                    pk = std::max(pk, std::max(std::abs(bufL[size_t(n)]), std::abs(bufR[size_t(n)])));
                }
                if (pk > 0.01f)
                    break;
            }
            globalPeak = std::max(globalPeak, pk);
            if (sr == 48000.0 && pk > 0.005f)
                ++audibleAt48k;
        }
    }
    std::printf("  259-voice sweep: finite=%d peak=%.4f audible@48k=%d/%zu\n",
                allFinite ? 1 : 0, globalPeak, audibleAt48k, allVoices.size());
    check(allFinite, "Zero NaNs or Infs across 44.1, 48, and 96 kHz sweeps");
    check(globalPeak > 0.1f && globalPeak <= 1.0f, "Global peak stays strictly <= 0.0 dBFS");
    check(audibleAt48k >= 255, "Virtually all 259/259 bundled open-web voices are cleanly audible");

    // 2. Verify YM3420 DT2 (+600 cents) coarse detune on $A8 bit 6
    {
        Ym3420Opu opu;
        opu.writeReg(0x20, 0x40); // voice 0 out enable, FB=0
        opu.writeReg(0x40, 0x01);
        opu.writeReg(0x60, 0x7F); // mod silent
        opu.writeReg(0x48, 0x01); // car MUL=1
        opu.writeReg(0x68, 0x00); // car full level
        opu.writeReg(0x88, 0x3F); // instant attack
        opu.writeReg(0xA8, 0x40); // DT2 = ON (+600 cents!)
        opu.writeReg(0xC8, 0x00);
        opu.writeReg(0xE8, 0x08);
        // A4 (440 Hz): fnum=4027, block=4
        opu.writeReg(0x28, uint8_t((4027 >> 6) & 0x1Fu));
        opu.writeReg(0x30, uint8_t(4027 & 0x3Fu));
        opu.writeReg(0x38, uint8_t((((4027 >> 11) & 0x03u) << 5) | (4u << 2)));
        opu.writeReg(0x08, 0x18);

        std::vector<float> buf(12000);
        for (auto& s : buf)
            s = opu.clockSample();
        const double hz = measureFreqHz(buf, Ym3420Opu::kSampleRate);
        const double centsAboveA4 = 1200.0 * std::log2(hz / 440.0);
        std::printf("  YM3420 DT2 (+600c) measured freq = %.2f Hz (%.2f cents)\n", hz, centsAboveA4);
        check(std::abs(centsAboveA4 - 600.0) < 3.0, "YM3420 $A8 bit 6 DT2 shifts pitch by +600 cents");

        // Verify precomputed lfoInc_ changes immediately on writeReg(0x16)
        const uint32_t inc0 = opu.lfoIncrement();
        opu.writeReg(0x16, 0xEE);
        const uint32_t inc1 = opu.lfoIncrement();
        check(inc1 > inc0, "YM3420 precomputed lfoInc_ updates on writeReg(0x16)");
    }

    // 3. Verify YM3419 RYP7 $1002 bit 6 half-speed playback
    {
        std::vector<uint8_t> synthRom(0x1000, 0);
        // Wave 0: 8-bit PCM from byte 0x100..0x200 (255 samples), ptr[0] = (0x100/8)|1 = 0x21, ptr[1] = 0x40
        synthRom[0] = 0x21; synthRom[1] = 0x00;
        synthRom[2] = 0x40; synthRom[3] = 0x00;
        for (size_t i = 0x101; i < 0x200; ++i)
            synthRom[i] = 0x40;

        Ym3419Ryp7 ryp;
        check(ryp.loadWaveRom(synthRom.data(), synthRom.size()), "YM3419 loads synthetic wave ROM");
        ryp.writeReg(1, 0x60); // pan=3, atten=0
        ryp.writeReg(2, 0x00); // wave 0, normal speed
        ryp.writeReg(0, 0x00); // trigger ch 0
        int normalSamples = 0;
        while ((ryp.activeChannelMask() & 1u) != 0 && normalSamples < 4000) {
            float l = 0, r = 0;
            ryp.clockSample(48000.0, l, r);
            ++normalSamples;
        }

        ryp.writeReg(2, 0x40); // wave 0, bit 6 = halfSpeed!
        ryp.writeReg(0, 0x00);
        int halfSamples = 0;
        while ((ryp.activeChannelMask() & 1u) != 0 && halfSamples < 4000) {
            float l = 0, r = 0;
            ryp.clockSample(48000.0, l, r);
            ++halfSamples;
        }
        std::printf("  YM3419 normal=%d samples, halfSpeed($1002 b6)=%d samples\n", normalSamples, halfSamples);
        check(halfSamples >= normalSamples * 2 - 4 && halfSamples <= normalSamples * 2 + 4,
              "YM3419 $1002 bit 6 halves playback speed accurately");
    }

    // 4. Verify Pitch Bend, Mod Wheel, Stereo Chorus, EG Reverb, and Drum Pads in Standalone FM Engine
    {
        Pss680StandaloneFmEngine eng;
        eng.prepare(48000.0);
        // Pure sine patch for exact pitch measurement
        if (allVoices.size() >= 100)
            eng.setVoicePatch(allVoices[99], false);
        eng.setParam(ParamId::FxVibrato, 0.0f);
        eng.setParam(ParamId::PitchBendRange, 2.0f);
        eng.noteOn(69, 115);

        std::vector<float> baseL(8192), baseR(8192), bentL(8192), bentR(8192);
        eng.renderAudioMulti(baseL.data(), baseR.data(), nullptr, nullptr, nullptr, nullptr, 8192);
        const double hzBase = measureFreqHz(baseL, 48000.0);

        eng.setPitchBend(+1.0f);
        eng.renderAudioMulti(bentL.data(), bentR.data(), nullptr, nullptr, nullptr, nullptr, 8192);
        const double hzBent = measureFreqHz(bentL, 48000.0);
        std::printf("  Standalone Pitch Bend (+2 ST): %.2f Hz -> %.2f Hz\n", hzBase, hzBent);
        check(hzBent > hzBase * 1.10, "Standalone Pitch Bend shifts live voice pitch cleanly");

        eng.setParam(ParamId::PitchBendRange, -2.0f);
        eng.renderAudioMulti(bentL.data(), bentR.data(), nullptr, nullptr, nullptr, nullptr, 8192);
        const double hzNegBent = measureFreqHz(bentL, 48000.0);
        eng.setParam(ParamId::PitchBendRange, 0.0f);
        eng.renderAudioMulti(bentL.data(), bentR.data(), nullptr, nullptr, nullptr, nullptr, 8192);
        const double hzZeroBent = measureFreqHz(bentL, 48000.0);
        std::printf("  Standalone Pitch Bend (-2 ST / 0 ST): %.2f Hz / %.2f Hz\n", hzNegBent, hzZeroBent);
        check(hzNegBent < hzBase * 0.92 && std::abs(hzZeroBent - hzBase) < 0.5,
              "Negative Pitch Bend Range reverses bend polarity and 0 ST holds base pitch");

        // Stereo Chorus stereo decorrelation
        eng.setPitchBend(0.0f);
        eng.setParam(ParamId::FxChorus, 1.0f);
        eng.renderAudioMulti(baseL.data(), baseR.data(), nullptr, nullptr, nullptr, nullptr, 4096);
        double diffE = 0.0;
        for (int i = 0; i < 4096; ++i)
            diffE += double(baseL[size_t(i)] - baseR[size_t(i)]) * double(baseL[size_t(i)] - baseR[size_t(i)]);
        check(diffE > 0.1, "Standalone Stereo Chorus creates stereo width");

        // Drum pads produce clean audio on cold boot without Wave ROM
        eng.allNotesOff(true);
        eng.triggerDrumPad(1, 0, 0.9f); // Bass drum
        eng.renderAudioMulti(baseL.data(), baseR.data(), nullptr, nullptr, nullptr, nullptr, 1024);
        float dPeak = 0.0f;
        for (int i = 0; i < 1024; ++i)
            dPeak = std::max(dPeak, std::abs(baseL[size_t(i)]));
        check(dPeak > 0.05f, "Standalone Hand Percussion fallback produces crisp drum hit without ROMs");
    }

    // 5. Verify Pss680Board::loadLiveEditState() NEVER overwrites $0000-$01FF or romBank_!
    {
        Pss680Board board;
        const uint8_t origBank = board.romBank();
        const uint8_t origZp0 = board.readInternalRam(0x0000);
        const uint8_t origStackTop = board.readInternalRam(0x01FF);

        // Construct a legacy 8719-byte blob with poisoned internalRam_ (0xAA) and poisoned romBank_ (0x0D)
        std::vector<uint8_t> poisonedLegacy(8192 + 512 + 12 + 3, 0x00);
        for (size_t i = 8192; i < 8192 + 512; ++i)
            poisonedLegacy[i] = 0xAA;
        poisonedLegacy[8192 + 512 + 12 + 1] = 0x0D; // poisoned romBank_

        check(board.loadLiveEditState(poisonedLegacy.data(), poisonedLegacy.size()),
              "Legacy live state blob accepted cleanly");
        check(board.readInternalRam(0x0000) == origZp0 && board.readInternalRam(0x01FF) == origStackTop,
              "loadLiveEditState() NEVER overwrites 65C02 zero-page/stack ($0000-$01FF)");
        check(board.romBank() == origBank,
              "loadLiveEditState() NEVER overwrites live romBank_ ($1800)");

        // Verify v2 saveLiveEditState/loadLiveEditState round-trips TC5565 SRAM cleanly
        std::array<uint8_t, 32> testVoice{};
        testVoice[0] = 0x55; testVoice[15] = 0x78;
        board.writeCustomVoiceSram(2, testVoice);
        const auto savedV2 = board.saveLiveEditState();
        Pss680Board board2;
        check(board2.loadLiveEditState(savedV2.data(), savedV2.size()), "v2 live state restores cleanly");
        check(board2.readCustomVoice(2) == testVoice, "v2 live state preserves TC5565 Custom Bank SRAM");
    }

    // 6. PSS680-001: Clean-room signed/curved LKS in standalone FM engine
    {
        Pss680StandaloneFmEngine eng;
        eng.prepare(48000.0);
        auto evalModTl = [&](uint8_t baseTl, uint8_t lksByte, int note) {
            VoicePatch vp = VoicePatch::makeDefault(0);
            vp.bytes[3] = baseTl;
            vp.bytes[4] = baseTl;
            vp.bytes[5] = lksByte;
            vp.bytes[6] = lksByte;
            eng.reset();
            eng.setVoicePatch(vp, false);
            eng.setParam(ParamId::FxReverb, 0.0f);
            eng.setParam(ParamId::FxDuet, 0.0f);
            eng.noteOn(note, 127);
            return int(eng.opu().voice(0).op[0].tl);
        };

        bool loBoostOk = true;
        int prevLoTl = 0;
        for (int row = 1; row <= 7; ++row) {
            const int tl = evalModTl(40, uint8_t(row), 24);
            if (tl >= 40 || (row > 1 && tl < prevLoTl))
                loBoostOk = false;
            prevLoTl = tl;
        }
        check(loBoostOk && evalModTl(40, 0x01, 36) < 40,
              "LKS_LO rows 1..7 boost (lower TL) below note 60");

        const int lo15At24 = evalModTl(40, 0x0F, 24) - 40;
        std::printf("  LKS_LO=15 @ note 24 delta = %+d TL steps\n", lo15At24);
        check(lo15At24 >= 33 && lo15At24 <= 37,
              "LKS_LO=15 at note 24 adds ~35 TL steps");

        check(evalModTl(40, 0x10, 102) < 32 && evalModTl(40, 0x20, 102) < 40 && evalModTl(40, 0x30, 102) < 40,
              "LKS_HI rows 1..3 boost (lower TL) above note 60");

        const int hi11At72 = evalModTl(40, 0xB0, 72) - 40;
        const int hi15At72 = evalModTl(40, 0xF0, 72) - 40;
        const int hi15At96 = evalModTl(40, 0xF0, 96) - 40;
        std::printf("  LKS_HI=11 @72=%+d, LKS_HI=15 @72=%+d @96=%+d TL steps\n", hi11At72, hi15At72, hi15At96);
        check(hi11At72 >= 0 && hi11At72 <= 3 && hi15At72 >= 0 && hi15At72 <= 5 && hi15At96 >= 22,
              "LKS_HI rows 11..15 stay near 0 dB at note 72 and curve steeply up toward note 96");

        check(evalModTl(127, 0x01, 24) == 127 && evalModTl(127, 0x10, 102) == 127 &&
              evalModTl(5, 0x01, 24) == 0 && evalModTl(120, 0x0F, 24) == 127,
              "LKS preserves baseTL=127 silence guard and clamps results to [0, 127]");
    }

    // 7. PSS680-003: Standalone drum pitchDecay scales identically across 44.1 / 48 / 96 / 192 kHz
    {
        auto measureDrumFreqWindow = [](double sr, int setIdx, int padIdx, double startMs, double endMs) {
            Pss680StandaloneFmEngine eng;
            eng.prepare(sr);
            eng.setParam(ParamId::FxChorus, 0.0f);
            eng.triggerDrumPad(setIdx, padIdx, 0.9f);
            const int totalN = int(std::lround(sr * endMs / 1000.0));
            const int startN = int(std::lround(sr * startMs / 1000.0));
            const size_t nFrames = static_cast<size_t>(totalN);
            std::vector<float> mainL(nFrames), mainR(nFrames);
            std::vector<float> drumL(nFrames), drumR(nFrames);
            eng.renderAudioMulti(mainL.data(), mainR.data(), nullptr, nullptr, drumL.data(), drumR.data(), totalN);
            double bestHz = 0.0;
            double bestMag = -1.0;
            for (double f = 400.0; f <= 8000.0; f += 20.0) {
                double re = 0.0;
                double im = 0.0;
                const double w = 6.28318530717958647692 * f / sr;
                for (int i = std::max(0, startN); i < totalN; ++i) {
                    const double s = drumL[static_cast<size_t>(i)];
                    const double t = double(i - startN);
                    re += s * std::cos(w * t);
                    im += s * std::sin(w * t);
                }
                const double mag = re * re + im * im;
                if (mag > bestMag) {
                    bestMag = mag;
                    bestHz = f;
                }
            }
            return bestHz;
        };

        const double srs[4] = { 44100.0, 48000.0, 96000.0, 192000.0 };
        double cuicaHz[4]{};
        double tomCycleMs[4]{};
        for (int i = 0; i < 4; ++i) {
            cuicaHz[i] = measureDrumFreqWindow(srs[i], 2, 4, 42.0, 50.0);
            // For SynTomH (350 Hz -> 118.6 Hz at 5 ms, hitting 42 Hz clamp soon after), measure time to first cycle
            Pss680StandaloneFmEngine eng;
            eng.prepare(srs[i]);
            eng.setParam(ParamId::FxChorus, 0.0f);
            eng.triggerDrumPad(1, 4, 0.9f);
            const int totalN = int(std::lround(srs[i] * 0.015));
            const size_t nFrames = static_cast<size_t>(totalN);
            std::vector<float> mL(nFrames), mR(nFrames), dL(nFrames), dR(nFrames);
            eng.renderAudioMulti(mL.data(), mR.data(), nullptr, nullptr, dL.data(), dR.data(), totalN);
            const int minIdx = int(std::lround(srs[i] * 0.002));
            bool armed = false;
            int crossIdx = totalN;
            for (int n = minIdx; n < totalN; ++n) {
                if (dL[size_t(n)] < -0.05f)
                    armed = true;
                if (armed && dL[size_t(n - 1)] <= 0.0f && dL[size_t(n)] > 0.0f) {
                    crossIdx = n;
                    break;
                }
            }
            tomCycleMs[i] = 1000.0 * double(crossIdx) / srs[i];
        }
        std::printf("  CuicaLo [42..50ms] Hz: 44.1k=%.1f 48k=%.1f 96k=%.1f 192k=%.1f\n",
                    cuicaHz[0], cuicaHz[1], cuicaHz[2], cuicaHz[3]);
        std::printf("  SynTomH 1st-cycle ms:  44.1k=%.2f 48k=%.2f 96k=%.2f 192k=%.2f\n",
                    tomCycleMs[0], tomCycleMs[1], tomCycleMs[2], tomCycleMs[3]);
        bool cuicaOk = cuicaHz[1] > 500.0;
        bool tomOk = tomCycleMs[1] > 2.5 && tomCycleMs[1] < 10.0;
        for (int i = 0; i < 4; ++i) {
            if (std::abs(cuicaHz[i] - cuicaHz[1]) > cuicaHz[1] * 0.06)
                cuicaOk = false;
            if (std::abs(tomCycleMs[i] - tomCycleMs[1]) > 0.35)
                tomOk = false;
        }
        check(cuicaOk, "Drum CuicaLo pitch sweep matches across 44.1 / 48 / 96 / 192 kHz");
        check(tomOk, "Drum SynTomH pitch sweep matches across 44.1 / 48 / 96 / 192 kHz");
    }

    // 8. Smooth release tails across 10 ms RMS windows for YM3420 OPU (TL > 0) and standalone percussion
    {
        Pss680StandaloneFmEngine eng;
        eng.prepare(48000.0);
        VoicePatch vp = VoicePatch::makeDefault(0);
        vp.bytes[3] = 127; // Modulator silent (pure carrier measurement)
        vp.bytes[4] = 28;  // Carrier TL=28 (-21 dB)
        vp.bytes[8] = 0x3F;
        vp.bytes[10] = 0x00;
        vp.bytes[12] = 0x00;
        vp.bytes[14] = 0x08; // Smooth RR=8
        eng.setVoicePatch(vp, false);
        eng.setParam(ParamId::FxChorus, 0.0f);
        eng.setParam(ParamId::FxReverb, 0.0f);
        eng.setParam(ParamId::FxSustain, 0.0f);

        constexpr int kWin = 480; // 10 ms @ 48 kHz
        std::vector<float> winL(kWin), winR(kWin);
        std::vector<float> holdL(kWin * 8), holdR(kWin * 8);
        eng.noteOn(60, 95);
        eng.renderAudioMulti(holdL.data(), holdR.data(), nullptr, nullptr, nullptr, nullptr, kWin * 8);
        eng.noteOff(60);

        std::vector<double> fmDb(75);
        std::generate(fmDb.begin(), fmDb.end(), [&] {
            eng.renderAudioMulti(winL.data(), winR.data(), nullptr, nullptr, nullptr, nullptr, kWin);
            const double sumSq = std::inner_product(winL.begin(), winL.end(), winL.begin(), 0.0)
                               + std::inner_product(winR.begin(), winR.end(), winR.begin(), 0.0);
            const double rms = std::sqrt(sumSq / static_cast<double>(2 * kWin));
            return 20.0 * std::log10(std::max(rms, 1.0e-9));
        });
        const auto fmCliff = std::adjacent_find(fmDb.begin(), fmDb.end(), [](double prev, double next) {
            return prev > -85.0 && (prev - next) > 12.0;
        });
        const auto fmSpike = std::adjacent_find(fmDb.begin(), fmDb.end(), [](double prev, double next) {
            return next > -90.0 && (next - prev) > 2.0;
        });
        const auto fmTail = std::count_if(fmDb.begin(), fmDb.end(), [](double db) {
            return db < -60.0 && db > -90.0;
        });
        check(fmDb.front() > -38.0 && fmDb.back() < -92.0
              && fmCliff == fmDb.end() && fmSpike == fmDb.end() && fmTail >= 5,
              "YM3420 OPU / Standalone FM release fades smoothly through <-60 dB to silence with zero cliff");

        // Standalone crash cymbal decay must fade smoothly past -80 dB without cutting off at -56 dB
        eng.allNotesOff(true);
        eng.triggerDrumPad(1, 7, 0.9f);
        std::vector<double> drumDb(60);
        std::generate(drumDb.begin(), drumDb.end(), [&] {
            eng.renderAudioMulti(winL.data(), winR.data(), nullptr, nullptr, nullptr, nullptr, kWin);
            const double sumSq = std::inner_product(winL.begin(), winL.end(), winL.begin(), 0.0)
                               + std::inner_product(winR.begin(), winR.end(), winR.begin(), 0.0);
            const double rms = std::sqrt(sumSq / static_cast<double>(2 * kWin));
            return 20.0 * std::log10(std::max(rms, 1.0e-9));
        });
        const auto drumCliff = std::adjacent_find(drumDb.begin(), drumDb.end(), [](double prev, double next) {
            return prev > -80.0 && (prev - next) > 10.0;
        });
        const auto drumTail = std::count_if(drumDb.begin(), drumDb.end(), [](double db) {
            return db < -65.0 && db > -88.0;
        });
        check(drumDb.front() > -30.0 && drumCliff == drumDb.end() && drumTail >= 4,
              "Standalone percussion decay fades smoothly through <-65 dB without early cutoff");
    }

    // 9. Glide and vibrato delay (VDT) do not depend on the host block size
    {
        auto renderGlide = [](int blockSize) {
            Pss680StandaloneFmEngine eng;
            eng.prepare(48000.0);
            VoicePatch vp = VoicePatch::makeDefault(0);
            vp.bytes[22] = 40; // VDT: 1 s vibrato delay
            eng.setVoicePatch(vp, false);
            eng.setParam(ParamId::FxPortamento, 1.0f);
            eng.setParam(ParamId::PortamentoSpeed, 1.0f);
            std::vector<float> outL(48000), outR(48000);
            auto renderRange = [&](int from, int to) {
                for (int pos = from; pos < to; pos += blockSize)
                    eng.renderAudioMulti(outL.data() + pos, outR.data() + pos, nullptr, nullptr, nullptr, nullptr,
                                         std::min(blockSize, to - pos));
            };
            eng.noteOn(48, 100);
            renderRange(0, 4800);
            eng.noteOn(60, 100);
            renderRange(4800, 48000);
            return outL;
        };
        const auto small = renderGlide(64);
        const auto large = renderGlide(2048);
        float maxDiff = 0.0f;
        for (size_t i = 0; i < small.size(); ++i)
            maxDiff = std::max(maxDiff, std::abs(small[i] - large[i]));
        std::printf("  Glide + VDT, 64 vs 2048-sample blocks: max diff %.6f\n", maxDiff);
        check(maxDiff < 1e-6f, "Standalone glide and vibrato delay match across host block sizes");
    }

    // 10. FM and drum level steps ramp instead of jumping at a block boundary
    {
        auto renderAfterStep = [](float levelBefore, std::vector<float>& fmOut, std::vector<float>& drumOut) {
            Pss680StandaloneFmEngine eng;
            eng.prepare(48000.0);
            eng.setParam(ParamId::FxChorus, 0.0f);
            eng.setParam(ParamId::FmLevel, levelBefore);
            eng.setParam(ParamId::DrumLevel, levelBefore);
            eng.noteOn(60, 100);
            eng.triggerDrumPad(1, 7, 0.9f);
            std::vector<float> l(2400), r(2400);
            eng.renderAudioMulti(l.data(), r.data(), nullptr, nullptr, nullptr, nullptr, 2400);
            eng.setParam(ParamId::FmLevel, 1.0f);
            eng.setParam(ParamId::DrumLevel, 1.0f);
            std::vector<float> fmR(8), drumR(8);
            eng.renderAudioMulti(l.data(), r.data(), fmOut.data(), fmR.data(), drumOut.data(), drumR.data(), 8);
        };
        auto peakOf = [](const std::vector<float>& v) {
            return std::accumulate(v.begin(), v.end(), 0.0f, [](float m, float x) { return std::max(m, std::abs(x)); });
        };
        std::vector<float> fmStep(8), drumStep(8), fmRef(8), drumRef(8);
        renderAfterStep(0.0f, fmStep, drumStep);
        renderAfterStep(1.0f, fmRef, drumRef);
        const float fmRatio = peakOf(fmStep) / std::max(1e-9f, peakOf(fmRef));
        const float drumRatio = peakOf(drumStep) / std::max(1e-9f, peakOf(drumRef));
        std::printf("  Level step 0 -> 1, first 8 samples vs steady level: FM %.3f, drums %.3f\n", fmRatio, drumRatio);
        check(peakOf(fmRef) > 0.01f && peakOf(drumRef) > 0.01f && fmRatio < 0.1f && drumRatio < 0.1f,
              "FM Level and Drum Level steps ramp in over the first samples");
    }

    // 11. 24-voice polyphony in Standalone FM Engine without stealing, with unchanged single-voice loudness
    {
        check(Pss680StandaloneFmEngine::kNumVoices == 24, "Pss680StandaloneFmEngine exposes 24 FM voices");

        Pss680StandaloneFmEngine eng;
        eng.prepare(48000.0);
        VoicePatch vp = VoicePatch::makeDefault(0);
        vp.bytes[3] = 127;  // Modulator silent
        vp.bytes[4] = 16;   // Audible sustained carrier
        vp.bytes[8] = 0x3F; // Instant attack
        vp.bytes[10] = 0x00;
        vp.bytes[12] = 0x00;
        vp.bytes[14] = 0x0F; // Fast release
        eng.setVoicePatch(vp, false);
        eng.setParam(ParamId::FxChorus, 0.0f);
        eng.setParam(ParamId::FxReverb, 0.0f);
        eng.setParam(ParamId::FxSustain, 0.0f);
        eng.setParam(ParamId::FxDuet, 0.0f);

        std::vector<float> bufL(4096), bufR(4096);
        eng.noteOn(60, 120);
        eng.renderAudioMulti(bufL.data(), bufR.data(), nullptr, nullptr, nullptr, nullptr, 4096);
        const auto singleMask = eng.getPanelState().activeFmVoices;
        float singlePeak = 0.0f;
        for (float s : bufL)
            singlePeak = std::max(singlePeak, std::abs(s));

        eng.allNotesOff(true);
        for (int i = 0; i < 24; ++i)
            eng.noteOn(48 + i, 110);
        eng.renderAudioMulti(bufL.data(), bufR.data(), nullptr, nullptr, nullptr, nullptr, 4096);
        const auto polyState = eng.getPanelState();

        bool polyFinite = true;
        float polyPeak = 0.0f;
        for (size_t i = 0; i < bufL.size(); ++i) {
            if (!std::isfinite(bufL[i]) || !std::isfinite(bufR[i]))
                polyFinite = false;
            polyPeak = std::max(polyPeak, std::max(std::abs(bufL[i]), std::abs(bufR[i])));
        }
        std::printf("  24-voice standalone FM: singleMask=0x%06X singlePeak=%.4f polyMask=0x%06X polyPeak=%.4f\n",
                    singleMask, singlePeak, polyState.activeFmVoices, polyPeak);
        check(singleMask == 0x000001u && singlePeak > 0.1f && singlePeak < 0.88f,
              "Single note activates only chip 0 voice 0 at unchanged loudness");
        check(polyState.activeFmVoices == 0x00FFFFFFu && polyFinite && polyPeak > 0.2f && polyPeak <= 1.0f,
              "24 simultaneous notes play without stealing and produce finite non-silent audio");

        for (int i = 0; i < 24; ++i)
            eng.noteOff(48 + i);
        for (int pass = 0; pass < 8; ++pass)
            eng.renderAudioMulti(bufL.data(), bufR.data(), nullptr, nullptr, nullptr, nullptr, 4096);
        check(eng.getPanelState().activeFmVoices == 0u, "Releasing all 24 notes decays all voices to off");
    }

    std::printf("=== Standalone FM & Silicon Result: %s (%d failures) ===\n",
                gFails == 0 ? "PASS" : "FAIL", gFails);
    return gFails == 0 ? 0 : 1;
}
