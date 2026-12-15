# OpenAM-PSS680

**Hardware-level emulator of the 1988 Yamaha PortaSound PSS-680 Music Station** — running the genuine 256 KB Yamaha `XE416D00` 65C02 firmware ROM and 256 KB `XE405B00` 12-bit/8-bit PCM drum wave ROM in cycle-locked real time, packaged as both a **Standalone `.exe`** and **VST3** instrument plugin.

> **ROM Notice:** Copyrighted Yamaha ROM images are **not** included in this repository. Provide your own `yamaha_pss680_XE416D00_prog.bin` and `yamaha_pss680_XE405B00_wave.bin` (or `yamaha_pss680.zip`) in `roms/`, `~/Documents/OpenAM-PSS680/roms/`, or load them at runtime via the **LOAD ROMS** button.

![OpenAM-PSS680 Hardware Panel](docs/screenshots/preview.png)

---

## Screenshots

### Hardware Panel (Voice 00 Synth Brass + Stereo Chorus + Reverb + Live 2-Op FM Visualizer)
![OpenAM-PSS680 Hero](docs/screenshots/preview.png)

### Deep FM SysEx Matrix (Unlocking Hidden YM3420 Parameters: `SIN_TBL`, `DT1`, `D1R`, `D2R`, `RR`, `FB`, `PMS`)
![OpenAM-PSS680 Deep FM SysEx Editor](docs/screenshots/deep_fm_editor.png)

### Rhythm Engine, Single Finger Auto-Bass-Chord & Hand Percussion Pads (Set B Rock/Electronic)
![OpenAM-PSS680 Rhythm and Drum Pads](docs/screenshots/rhythm_drums.png)

---

## Emulated Hardware Architecture

OpenAM-PSS680 emulates the complete PSS-680 mainboard at the bus, register, and interrupt level:

| Subsystem | Original Silicon | Emulation Details |
| :--- | :--- | :--- |
| **Main CPU** | **Yamaha YM3420BF ("OPU")** embedded **65C02** | Full WDC/Rockwell 65C02 core (all CMOS instructions, `RMB`/`SMB`/`BBR`/`BBS`, accurate BCD + 65C02 `D`-clear on IRQ/NMI/BRK) running at ~1.833 MHz (`5.5 MHz / 3`) |
| **FM Sound Engine** | **YM3420BF** 12-voice 2-op FM (`57,291.67 Hz`) | 6 groups × 2 sub-voices (`Fs = 5.5 MHz / 96`), all 4 hidden `SIN_TBL` waveforms (`Sine`, `Sin²`, `Half-Sine`, `Half-Sine²`), 6-bit EG rates, hardware EG pseudo-reverb (`$60/$68` bit 7), global LFO, 18.5 kHz analog DAC reconstruction LPF |
| **Hardware Timers** | **4 × 12-bit YM3420 Timers** (`28,645.83 Hz`) | Clocked at `5.5 MHz / 192`; drives firmware Rhythm tempo (`40–240 BPM`, 120.00 BPM exact), Demo Song, Auto-Accompaniment, Vibrato ramp, and Portamento glide |
| **PCM Drum Engine** | **Yamaha YM3419B ("RYP7")** (`23,800 Hz`) | 8-channel, 32-wave bit-exact 12-bit & 8-bit PCM drum synthesizer with 3-bit equal-power stereo panning and 5-bit logarithmic attenuation |
| **Gate Array & I/O** | **Yamaha XE415A0** (`$1800–$1811`) | 16 × 16 KB ROM bank switching (`$1800`), 10×8 front panel switch matrix (`$1801–$1802`), 12-register 7-segment & LED latches (`$1803–$180E`), 7-bit Pitch Bend ADC (`$1810`) |
| **Memory & NVRAM** | **256 KB ROM + 8 KB TC5565 SRAM** | Full 256 KB banked program/voice/style ROM + 8 KB battery-backed SRAM persisted inside DAW plugin state (preserves Custom Voice Banks 1–5, Song Memory & Custom Drummer) |
| **MIDI UART & SysEx** | **31,250 bps OPU UART** (`$0320–$0328`) | Bidirectional MIDI In/Out including full **Yamaha PSS-680 SysEx Format 00** (`F0 43 76 00 ... F7`, 72 bytes) receive and **13,161-byte full Bulk Dump** transmit |
| **Stereo Chorus** | **Analog BBD Stereo Chorus** | Physically toggled in real time by **OPU Port D bit 0 (`$031B & 0x01`)** when the firmware switches Stereo Chorus on/off |

---

## Key Features

- **100 Authentic Factory FM Voices (`00 Synth Brass` – `99 Sine Wave`)** & **100 Accompaniment Styles (`00 Rhythm & Blues 1` – `99 Fanfare`)** executed straight from the real Yamaha ROM tables, with clickable categorized pop-up browsers and direct 0–9 front-panel keypad entry.
- **Digital Synthesizer + Deep FM SysEx Matrix**: Use the authentic 6 front-panel Digital Synth buttons (`Spectrum`, `Decay`, `Frequency`, `Total Level`, `Feedback`, `Mod Level`) with Custom Voice Banks `B1–B5` + `STORE`, OR open the **Deep FM SysEx Matrix** to edit all hidden YM3420 parameters (`SIN_TBL` 0–3, `DT1`, `D1R`, `D2R`, `RR`, `FB`, `PMS`) live via genuine 72-byte Yamaha Format 00 SysEx messages.
- **8 Tactile Hand Percussion Drum Pads × 4 Sets (A–D)** covering all 32 ROM PCM drum instruments, plus full **Rhythm Auto-Accompaniment** (`Normal`, `Single Finger`, `Fingered`, `Intro/Ending`, `Fill-In 1–3`, `Synchro Start`, `Orchestration Mutes`, and the built-in **Demo Song**).
- **All 6 Hardware Digital Effects**: `Vibrato`, `Sustain`, `Reverb` (YM3420 EG pseudo-reverb), `Portamento`, `Stereo Chorus` (hardware `$031B` Port D switch), and `Duet` (auto-harmony).
- **Playable 61-Key Sculpted Keybed (C2–C7)** with mouse glissando, QWERTY playback (`Z–M` / `Q–P`, `[` / `]` octave shift), spring-return Pitch Bend wheel (`$1810` ADC), MIDI `.syx` Import/Export, and full DAW state persistence.

---

## Hardware Verification Summary

Every subsystem is verified by four automated headless test suites (`test_65c02`, `test_chips`, `test_pss680_hw`, `test_deep_verify`):

| Verification Check | Measured Result | Status |
| :--- | :--- | :---: |
| 65C02 CPU Opcode & BCD Suite (`test_65c02`) | All CMOS + Rockwell bit ops, BCD, IRQ/NMI/BRK verified | **PASS** |
| YM3419B 32-Wave PCM Decoding (`XE405B00`) | 32/32 waves bit-exact against reference ROM dumps (`w00=1311`, `w01=3599`, `w05=22047`) | **PASS** |
| Multi-Sample-Rate Tuning (`44.1 / 48 / 88.2 / 96 kHz`) | `A4 = 440.04 – 440.06 Hz` (`+0.16c` to `+0.22c`) across all 4 rates | **PASS** |
| All 100 Factory FM Voices (`00–99`) | 100/100 audible, balanced peak `0.3018`, zero silent, zero clipping, zero NaN | **PASS** |
| All 6 Hardware Effects (Audio-Verified) | Vibrato (`0.19 -> 1.73 Hz`), Sustain (`9x` tail), Reverb (YM3420 EG tail), Portamento (`298 -> 415 -> 523 Hz`), Stereo Chorus (`$031B` L-R diff), Duet (`5 -> 6` voices) | **PASS** |
| Hidden `SIN_TBL` Waveforms via SysEx Format 00 | Harmonic ratios: Sine `0.005`, Sin² `0.205`, Half `0.425`, Half² `0.784` | **PASS** |
| Hardware MIDI SysEx Bulk Dump (UART TX) | `13,161 bytes` / `12` valid Yamaha SysEx frames (`5/5` Format-00 banks + songs) | **PASS** |
| 8 KB TC5565 NVRAM Persistence | Custom Voice Banks preserved across cold/warm reboot | **PASS** |
| Real-Time CPU Load (8-note chord + Rhythm + Chorus + Reverb) | **2.29% of 1 CPU core** @ 48 kHz (~44× faster than real time) | **PASS** |

---

## Building from Source

### Requirements
- CMake 3.22+, C++17 compiler (Clang-CL / MSVC on Windows, Clang on macOS, GCC/Clang on Linux), Ninja
- JUCE 8.0.9 (fetched automatically via CMake `FetchContent`, or point `-DPSS680_JUCE_DIR=/path/to/JUCE`)

### Windows (PowerShell)
```powershell
.\build.ps1
```
Outputs:
- **Standalone:** `build/OpenAMPSS680_artefacts/Release/Standalone/OpenAM-PSS680.exe`
- **VST3:** `build/OpenAMPSS680_artefacts/Release/VST3/OpenAM-PSS680.vst3`
- **Verification Tests:** `build/test_65c02.exe`, `build/test_chips.exe`, `build/test_pss680_hw.exe`, `build/test_deep_verify.exe`

### ROM Setup
Place the two PSS-680 ROM dumps into `roms/` (or `~/Documents/OpenAM-PSS680/roms/`), or click **LOAD ROMS** inside the plugin and select either a ROM `.bin` file or `yamaha_pss680.zip`:
- `yamaha_pss680_XE416D00_prog.bin` (256 KB 65C02 Program / Voice / Style ROM)
- `yamaha_pss680_XE405B00_wave.bin` (256 KB YM3419B PCM Drum Wave ROM)

---

## License

MIT License — see [LICENSE](LICENSE). All emulator, DSP, and UI code is original clean-room C++17 derived from direct hardware and firmware analysis. Yamaha and PortaSound are trademarks of Yamaha Corporation.
