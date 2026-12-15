# OpenAM-PSS680

Hardware-level emulator of the 1988 Yamaha PortaSound PSS-680 Music Station, packaged as a VST3, AU, LV2, and Standalone instrument. It executes the original 256 KB Yamaha `XE416D00` 65C02 firmware ROM and 256 KB `XE405B00` 12-bit/8-bit PCM drum wave ROM in cycle-locked real time across emulated YM3420BF ("OPU"), YM3419B ("RYP7"), and XE415A0 silicon.

Unofficial preservation project: not made, endorsed, or supported by Yamaha Corporation.

![OpenAM-PSS680 hardware panel running Voice 00 Synth Brass](docs/screenshots/preview.png)

[Install plugins with OpenVST Manager](https://github.com/alanmarcero/alan-m-OpenVSTManager-releases/releases/latest) | [All plugins at alanmarcero.com/plugins](https://alanmarcero.com/plugins)

## Bring your own ROM

No proprietary Yamaha ROM binaries are included in this repository. Supply your own legally dumped PSS-680 Program and Wave ROMs (or a `.zip` archive containing both):

| File | Description | Size |
|---|---|---|
| `yamaha_pss680_XE416D00_prog.bin` (also accepts `XE416D00_prog.bin` or `pss680_prog.bin`) | 65C02 Program, Voice, and Style ROM (`XE416D00`) | 262,144 bytes (256 KB) |
| `yamaha_pss680_XE405B00_wave.bin` (also accepts `XE405B00_wave.bin` or `pss680_wave.bin`) | YM3419B PCM Drum Wave ROM (`XE405B00`) | 262,144 bytes (256 KB) |
| `yamaha_pss680.zip` (alternative) | ZIP archive containing both binaries above | Both ROMs |

On startup, OpenAM-PSS680 automatically searches:

1. `<cwd>/roms/` and `<cwd>/`
2. `<plugin_or_executable>/roms/` (and up to 4 parent directories' `roms/` folders)
3. `<Documents>/OpenAM-PSS680/roms/`
4. `<Downloads>/yamaha_pss680.zip`

You can also click **LOAD ROMS** inside the plugin and select a folder, a `.bin`/`.rom` file inside your ROM folder, or `yamaha_pss680.zip`.

## Emulated hardware architecture

| Subsystem | Original silicon | Emulation details |
|---|---|---|
| Main CPU | Yamaha YM3420BF ("OPU") embedded 65C02 (`emu/Cpu65c02.h/.cpp`) | WDC/Rockwell 65C02 core (all CMOS opcodes, `RMB`/`SMB`/`BBR`/`BBS`, accurate BCD, 65C02 `D`-clear on IRQ/NMI/BRK) running at ~1.833 MHz (`5.5 MHz / 3`). |
| FM sound engine | YM3420BF 12-voice 2-op FM (`emu/Ym3420Opu.h/.cpp`) | 6 groups x 2 sub-voices at `57,291.67 Hz` (`5.5 MHz / 96`), all 4 hidden `SIN_TBL` waveforms (`Sine`, `Sin^2`, `Half-Sine`, `Half-Sine^2`), 6-bit EG rates, hardware EG pseudo-reverb (`$60/$68` bit 7), global LFO, and 18.5 kHz DAC reconstruction LPF. |
| Hardware timers | 4x 12-bit YM3420 timers (`28,645.83 Hz`) | Clocked at `5.5 MHz / 192`; drives firmware Rhythm tempo (40-240 BPM, exact 120.00 BPM), Demo Song, Auto-Accompaniment, Vibrato ramp, and Portamento glide. |
| PCM drum engine | Yamaha YM3419B ("RYP7") (`emu/Ym3419Ryp7.h/.cpp`) | 8-channel, 32-wave 12-bit and 8-bit PCM drum engine at `23,800 Hz` with 3-bit equal-power stereo panning and 5-bit logarithmic attenuation. |
| Gate array and I/O | Yamaha XE415A0 (`$1800-$1811`, `emu/Pss680Board.h/.cpp`) | 16 x 16 KB ROM bank switching (`$1800`), 10x8 front-panel switch matrix (`$1801-$1802`), 12-register 7-segment and LED latches (`$1803-$180E`), and 7-bit Pitch Bend ADC (`$1810`). |
| Memory and NVRAM | 256 KB ROM + 8 KB TC5565 SRAM | Full banked program/voice/style ROM plus 8 KB battery-backed SRAM persisted in DAW plugin state (Custom Voice Banks 1-5, Song Memory, and Custom Drummer). |
| MIDI UART and SysEx | 31,250 bps OPU UART (`$0320-$0328`) | Bidirectional MIDI In/Out with Yamaha PSS-680 SysEx Format 00 (`F0 43 76 00 ... F7`, 72 bytes) receive and 13,161-byte full Bulk Dump transmit. |
| Stereo chorus | Analog BBD stereo chorus (`dsp/StereoChorus.h/.cpp`) | Toggled in real time by OPU Port D bit 0 (`$031B & 0x01`) whenever the firmware enables or disables Stereo Chorus. |

## Front panel and DAW integration

- 100 factory FM voices (`00 Synth Brass` through `99 Sine Wave`) and 100 accompaniment styles (`00 Rhythm & Blues 1` through `99 Fanfare`) read straight from Yamaha ROM tables, with clickable pop-up browsers and direct 0-9 keypad entry.
- Six front-panel Digital Synthesizer controls (`Spectrum`, `Decay`, `Frequency`, `Total Level`, `Feedback`, `Mod Level`) with Custom Voice Banks `B1-B5` + `STORE`, plus the Deep FM SysEx Matrix view exposing hidden YM3420 parameters (`SIN_TBL` 0-3, `DT1`, `D1R`, `D2R`, `RR`, `FB`, `PMS`) transmitted via native 72-byte Yamaha Format 00 SysEx messages.
- Eight hand percussion drum pads across 4 sets (A-D) covering all 32 ROM PCM drum waves, plus Rhythm Auto-Accompaniment (`Normal`, `Single Finger`, `Fingered`, `Intro/Ending`, `Fill-In 1-3`, `Synchro Start`, orchestration mutes, and the built-in Demo Song).
- All 6 hardware effects: `Vibrato`, `Sustain`, `Reverb` (YM3420 EG pseudo-reverb), `Portamento`, `Stereo Chorus` (`$031B` Port D switch), and `Duet` (auto-harmony).
- Playable 61-key C2-C7 keybed (mouse glissando, DAW MIDI, QWERTY `Z-M` / `Q-P`, `[` / `]` octave shift), spring-return Pitch Bend wheel (`$1810` ADC), `.syx` import/export, Bulk Dump, and full 8 KB NVRAM DAW state persistence.

## Screenshots

Deep FM SysEx Matrix unlocking hidden YM3420 operator parameters (`SIN_TBL`, `DT1`, `D1R`, `D2R`, `RR`, `FB`, `PMS`):

![OpenAM-PSS680 Deep FM SysEx editor](docs/screenshots/deep_fm_editor.png)

Rhythm auto-accompaniment, Single Finger Auto-Bass-Chord, and Hand Percussion Pads (Set B Rock/Electronic):

![OpenAM-PSS680 rhythm and hand percussion pads](docs/screenshots/rhythm_drums.png)

## Hardware verification

Verified by four automated headless test suites (`test_65c02`, `test_chips`, `test_pss680_hw`, `test_deep_verify`):

| Verification check | Measured result |
|---|---|
| 65C02 CPU opcode and BCD suite (`test_65c02`) | All CMOS + Rockwell bit ops, BCD, IRQ/NMI/BRK pass |
| YM3419B 32-wave PCM decoding (`XE405B00`) | 32/32 waves bit-exact against reference dumps (`w00=1311`, `w01=3599`, `w05=22047`) |
| Multi-sample-rate tuning (44.1 / 48 / 88.2 / 96 kHz) | A4 = `440.04 - 440.06 Hz` (+0.16c to +0.22c) across all 4 rates |
| All 100 factory FM voices (`00-99`) | 100/100 audible, peak `0.3018`, 0 silent, 0 clipping, 0 NaN |
| All 6 hardware effects | Vibrato (`0.19 -> 1.73 Hz`), Sustain (`9x` tail), Reverb (YM3420 EG tail), Portamento (`298 -> 415 -> 523 Hz`), Stereo Chorus (`$031B` L-R diff), Duet (`5 -> 6` voices) |
| Hidden `SIN_TBL` waveforms via SysEx Format 00 | Harmonic ratios: Sine `0.005`, Sin^2 `0.205`, Half `0.425`, Half^2 `0.784` |
| Hardware MIDI SysEx Bulk Dump (UART TX) | 13,161 bytes / 12 valid Yamaha SysEx frames (5/5 Format-00 banks + songs) |
| 8 KB TC5565 NVRAM persistence | Custom Voice Banks preserved across cold/warm reboot |
| Real-time CPU load (8-note chord + Rhythm + Chorus + Reverb) | 2.29% of 1 CPU core @ 48 kHz (~44x realtime) |

## Building from source

Requires CMake 3.22+ and a C11/C++17 compiler. Formats default to VST3 and Standalone, plus AU on macOS and LV2 on Linux (override via `-DPSS680_FORMATS=...`). JUCE 8.0.9 is fetched from GitHub unless `-DPSS680_JUCE_DIR=/path/to/JUCE` is set.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

On Windows with LLVM `clang-cl`, Ninja, and `xwin`:

```powershell
.\build.ps1
```

Outputs are written under `build/OpenAMPSS680_artefacts/Release/` (`VST3/OpenAM-PSS680.vst3`, `AU/OpenAM-PSS680.component` on macOS, `LV2/OpenAM-PSS680.lv2` on Linux, and `Standalone/OpenAM-PSS680`).

### Running tests

```bash
./build/test_65c02
./build/test_chips
./build/test_pss680_hw
./build/test_deep_verify
```

## License

Licensed under the [MIT License](LICENSE). Yamaha and PortaSound are trademarks of Yamaha Corporation and are used solely for factual reference.
