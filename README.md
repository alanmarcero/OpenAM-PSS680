# OpenAM-PSS680

Cross-platform hardware-level emulator of the **1988 Yamaha PortaSound PSS-680 "Music Station"** 2-operator FM + 32-wave PCM percussion + Stereo Chorus synthesizer, packaged as **VST3, AU, LV2, CLAP, and Standalone** plugins for Windows, macOS (Universal `arm64` + `x86_64`), and Linux.

Unofficial preservation project: not made, endorsed, or supported by Yamaha Corporation.

![OpenAM-PSS680 1988 hardware faceplate](docs/screenshots/preview.png)

[Install plugins with OpenVST Manager](https://github.com/alanmarcero/alan-m-OpenVSTManager-releases/releases/latest) | [All plugins at alanmarcero.com/plugins](https://alanmarcero.com/plugins)

## Two Operating Modes: Cold-Boot Standalone FM or BYOR Hardware ROM

OpenAM-PSS680 plays immediately on cold boot with **zero proprietary ROMs required**, powered by **359 pre-bundled Yamaha PSS-680 / PSS-x80 72-byte Format `00H` FM presets** (led on startup by **`Alan M Bank A`**) driving the real 12-voice `YM3420BF` ("OPU") silicon model and Stereo Chorus. Whenever you supply your own legally dumped `XE416D00` + `XE405B00` ROMs, the plugin seamlessly switches to full cycle-locked 65C02 firmware + `YM3419B` 32-wave PCM drum emulation while continuing to load any bundled or imported Format `00H` preset into TC5565 SRAM / User Banks `1-5`.

### Pre-Bundled Presets (359 Verified Voices, Zero ROMs)

All 359 voices are strictly validated 72-byte Yamaha Format `00H` (`F0 43 76 00 ... F7`) SysEx packets with exact two's-complement checksums and zero duplicates (see [presets/README.md](presets/README.md) and [docs/SYSEX.md](docs/SYSEX.md) for sources, SHA-256 hashes, and upstream attributions):

| Bank | Voices | Source & Notes |
|---|---|---|
| `Alan M Bank A` | 100 | Default startup bank — 100 2-operator FM voices translated by Alan Marcero from his SH-01A, Slim Phatty, Prophet '08, NL2X, and JP-08 banks. |
| `PSS-680 Factory 00-99` | 100 | Yamaha 1988 factory SysEx voice dumps re-indexed into authentic 1988 PSS-680 `00..99` order (`00 Synth Brass` through `99 Sine Wave`). |
| `Keri Ferenc 100` | 100 | Keri Ferenc original PSS-x80 custom voices (`100/100` valid). |
| `Alfonse Music 34` | 34 | Alfonse Music custom PSS-x80 voices (7 Ctrlr nibble-corrupted `.syx` files excluded). |
| `Gouldin84 25` | 25 | Gouldin84 PortaSound Studio MIT original voices cleanly encoded to Format `00H`. |
| `User Banks 1-5` | 5 | Seeded on cold boot with curated presets; persisted via TC5565 SRAM / DAW state. |

### Bring Your Own ROM (Optional Full 65C02 Firmware Mode)

No proprietary Yamaha ROM binaries are included in this repository. To run the original 1988 firmware Auto Accompaniment, Demo Song, and 32-wave `YM3419B` ROM drums, supply your own legally dumped binaries (or a `.zip` containing both):

| File | Description | Size |
|---|---|---|
| `yamaha_pss680_XE416D00_prog.bin` (also `XE416D00_prog.bin` / `pss680_prog.bin`) | 65C02 Program, Voice, and Style ROM (`XE416D00`) | 262,144 bytes (256 KB) |
| `yamaha_pss680_XE405B00_wave.bin` (also `XE405B00_wave.bin` / `pss680_wave.bin`) | YM3419B PCM Drum Wave ROM (`XE405B00`) | 262,144 bytes (256 KB) |
| `yamaha_pss680.zip` (alternative) | ZIP archive containing both binaries above | Both ROMs |

Click **LOAD ROM** in the top bar or drop your ROM folder, `.bin`/`.rom`, or `.zip` directly onto the window. Startup also searches `<cwd>/roms/`, `<plugin>/roms/`, `<Documents>/OpenAM-PSS680/roms/`, and `<Downloads>/yamaha_pss680.zip`.

## Emulated Hardware Architecture

| Subsystem | Original Silicon | Emulation Details |
|---|---|---|
| Main CPU | Yamaha YM3420BF ("OPU") embedded 65C02 (`emu/Cpu65c02.{h,cpp}`) | WDC/Rockwell 65C02 core (all CMOS opcodes, `RMB`/`SMB`/`BBR`/`BBS`, accurate BCD, `D`-clear on IRQ/NMI/BRK) at ~1.833 MHz (`5.5 MHz / 3`). |
| FM Sound Engine | YM3420BF 12-voice 2-op FM (`emu/Ym3420Opu.{h,cpp}`) | 6 groups x 2 sub-voices at `57,291.67 Hz` (`5.5 MHz / 96`), all 4 `SIN_TBL` waveforms (`Sine`, `Sin^2`, `Half-Sine`, `Half-Sine^2`), signed `DT1` (`-7..+7`), `DT2` (`+600c` on `$A0/$A8 b6`), 6-bit EG rates, EG pseudo-reverb, precomputed LFO phase increment, and 18.5 kHz DAC LPF. |
| Standalone FM Engine | Direct silicon driver (`emu/Pss680StandaloneFm.{h,cpp}`) | Drives `Ym3420Opu` + `StereoChorus` directly from 33-byte Format `00H` patches with zero ROMs (`LKS HI/LO`, `DT2`, `VDT`, `SRR`, Portamento, Duet, Pitch Bend `1-12 ST`, `CC 1` Mod Wheel, `CC 64/65/121`, synthesized fallback percussion). |
| PCM Drum Engine | Yamaha YM3419B ("RYP7") (`emu/Ym3419Ryp7.{h,cpp}`) | 8-channel, 32-wave 12-bit/8-bit PCM drum engine at `23,800 Hz`, `$1002 b6` half-speed support, 3-bit equal-power stereo panning, and 5-bit logarithmic attenuation. |
| Gate Array & I/O | Yamaha XE415A0 (`$1800-$1811`, `emu/Pss680Board.{h,cpp}`) | 16 x 16 KB ROM bank switching (`$1800`), 10x8 front-panel switch matrix (`$1801-$1802`), 12-register 7-segment and LED latches (`$1803-$180E`), and 7-bit Pitch Bend ADC (`$1810`). |
| MIDI UART & SysEx | 31,250 bps OPU UART (`$0320-$0328`) | 32 KB TX/RX SysEx buffers supporting 72-byte Format `00H` voices, `.mid` SysEx extraction, `.zip` patch packs, and full 12-frame `~13,161-13,190 B` Bulk Dumps (`00H`/`01H`/`02H`/`03H`). |
| Stereo Chorus | Analog stereo chorus (`dsp/StereoChorus.{h,cpp}`) | **Estimated:** BBD/analog stereo chorus stage modeled from hardware listening and `$031B` Port D bit 0 switching (exact component-level chorus IC schematic awaits PSS-680 Service Manual confirmation). |

## Hardware Faceplate & Collapsible Full FM Editor

- **1988 Yamaha PortaSound PSS-680 Faceplate (`1440 x 720`):** Matte-charcoal polystyrene chassis with twin 8-slat stepped speakers, complete top printed 100-Voice (`00 Synth Brass` - `99 Sine Wave`) and 100-Style (`00 Rhythm & Blues 1` - `99 Barbershop Quartet`) tables, 2-Op FM flowchart, `MIDI OUT CHANNEL` chart, vertical `POWER`/`VOLUME` sliders, `AUTO ACCOMPANIMENT`, `SONG MEMORY`, `EFFECT` (`Vibrato`, `Sustain`, `Reverb`, `Portamento`, `Stereo Chorus`, `Duet`), recessed dual GaAsP red 7-segment display (`00` + `120`) with 3-tier optical bloom, `VOICE/STYLE SELECT`, `DIGITAL SYNTHESIZER` (`B1-B5`, `STORE`, `[0][1]..[8]`), `PARAMETER CHANGE` (`TEMPO`, `[9]`, `[a]`, `[b]`), `MIDI` (`[c]`, `[d]`, `[E]`), golden `DEMO`, 61 mid-size mini-keys (`C1-C6`, 19-key `C1-F#2` Auto Accompaniment split), and the iconic lower-front apron with 13 uniformly powder-blue square rubber pads (`5 RHYTHM CONTROL` + `8 HAND PERCUSSION` across Sets `A-D`).
- **PortaSound Pitch Bend & Companion Modulation Wheels:** Left-cheek finely serrated spring-return `PITCH BEND` wheel paired beside a matching latching `MODULATION` (`CC 1`) wheel with bidirectional host sync and `CC 121` reset.
- **Collapsible Full FM Parameter Editor Deck (`EDITOR` pill, `1440 x 1220`):** Exposes every 33-byte `YM3420BF` parameter across Operator 1 (Modulator), Operator 2 (Carrier), FM Global & LFO, Hardware Effects & Mixer, interactive ADSDR envelope graphs, live stereo oscilloscope, 12-voice FM meter, 8-channel PCM monitor, and WAV/MIDI drag exporters.
- **Unified Right-Click / Alt-Click Parameter Menu:** Right-click or Alt-click any parameter control for `"Lock Param"`, `"CC Assignment"`, and `"Value"` (plus DAW-friendly 1:1 automation gestures, A/B compare, Undo/Redo, and 3-stereo multi-out buses).

## Screenshots

Collapsible Full FM Parameter Editor Deck (`EDITOR` expanded):

![OpenAM-PSS680 expanded Full FM Parameter Editor](docs/screenshots/editor_expanded.png)

Digital Synthesizer Bank Edit mode (`b1` / `607`) with live 3-tier red optical bloom and full 33-byte FM access:

![OpenAM-PSS680 Digital Synthesizer Edit mode](docs/screenshots/synth_edit.png)

See [docs/SCREENSHOTS.md](docs/SCREENSHOTS.md) for headless render options.

## Building from Source

Requires CMake 3.22+ and a C11/C++17 compiler. Formats default to VST3, CLAP, and Standalone, plus AU on macOS (`arm64;x86_64` Universal) and LV2 on Linux. JUCE 8.0.9 is fetched from GitHub unless `-DPSS680_JUCE_DIR=/path/to/JUCE` is set.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

On Windows with LLVM `clang-cl`, Ninja, and `xwin`:

```powershell
.\build.ps1 -RunTests
```

### Pure C++17 Automated Test Suites

```bash
./build/test_65c02         # 65C02 CMOS + Rockwell opcodes, BCD, IRQ/NMI/BRK
./build/test_chips         # YM3420BF OPU + YM3419B RYP7 silicon unit tests
./build/test_pss680_sysex  # 259-voice Format 00H round-trip, 13,190 B Bulk Dump, .mid/.zip
./build/test_pss680_params # Verbatim 100 Voices/Styles/32 Drums, signed DT1, button map
./build/test_pss680_fm     # 259-voice audio sweep @ 44.1/48/96 kHz, DT2, RYP7 half-speed, state safety
```

## License & Attribution

- Core emulation and UI source code: [MIT License](LICENSE).
- Shared commercial suite headers (`cmake/OpenAMSuite.cmake`, `src/suite/*.h`): Mozilla Public License 2.0 (`MPL-2.0`).
- Embedded UI fonts (`fonts/OFL-*.txt`): SIL Open Font License 1.1 (`Archivo`, `JetBrains Mono`, `Michroma`).
- Pre-bundled community and historical `.syx` banks (`presets/`): excluded from the MIT/MPL code grants; see [presets/README.md](presets/README.md) for full upstream attribution.
- Yamaha and PortaSound are trademarks of Yamaha Corporation and are used solely for factual historical reference (build with `-DPSS680_TRADEMARK_FREE=ON` to swap silkscreen marks to `OpenAM`).
