# Changelog

## 2.0.4 - 2026-12-23

### Fixed
- Dismiss active `PopupMenu`s directly in `~OpenAmPss680Editor()` and wait past the macOS fade-out timer before asserting modal teardown in `pss680_ui_suite_checks`.

## 2.0.3 - 2026-12-23

### Fixed
- Allow headless UI teardown test enough dispatch time on macOS runners for `PopupMenu` modal dismissal before assertion.

## 2.0.2 - 2026-12-23

### Fixed & Changed
- Extended `YM3420` carrier precision to 21-bit and smoothed percussion release floor for fade-outs without abrupt cutoff.
- Removed manufacturer brand names from faceplate, presets, UI, and docs.

## 2.0.1 - 2026-12-22

### Fixed & Changed
- Added `Alan M Bank A` as the default startup bank; the factory and open-web banks stay selectable.
- Fixed `YM3420` EG increment rates, `RR=0` release, the `D1L=0` transition and the FM modulation shift, and moved to a 23-bit phase accumulator.
- Charged the 65C02 page-cross cycle on `ASL`/`LSR`/`ROL`/`ROR abs,X` and carried cycle overshoot across FM samples.
- Fixed the standalone LKS curve, the reverb tail at `RR=0` and drum pitch scaling across sample rates; added cubic Hermite resampling, a 4-pole reconstruction filter and a C1 soft-clip knee at +/-0.88.
- Ramped master gain over 5 ms and switched the Stereo Chorus to cubic Hermite delay interpolation.
- Released held notes when the host bypasses the plugin, kept MIDI from a block that misses the board lock, and stopped firmware MIDI echoes from retriggering routed notes.
- Persisted SysEx and deep-editor edits in the Custom Bank preset mirror, guarded the APVTS sync against a race, and fixed panel and editor control mappings.
- Fixed aux latency compensation and the Safety Limiter latency report in Zero Latency mode, and reset the MIDI out framer on processor reset.
- Added an app icon, fixed the Windows and GCC builds, and limited CI builds to `v*` tags.

## 2.0.0 - 2026-12-16

### Hardware Faceplate Redesign, Wheels, Bloom FX & Collapsible Full FM Editor
- Completely redesigned the UI into a museum-grade 1988 PSS-680 hardware faceplate (`1440 x 720` collapsed hero) featuring matte-charcoal polystyrene micro-grain under unified 11 o'clock studio lighting, twin 8-slat stepped speaker grilles, complete top printed 100-Voice (`00-99`) and 100-Style (`00-99`) tables, 2-Op FM flowchart, `MIDI OUT CHANNEL` table, vertical `POWER`/`VOLUME` sliders, recessed smoked-red dual 7-segment display (`00` + `120`) with 3-tier GaAsP red optical bloom, 61 mid-size mini-keys (`C1-C6`, 19-key `C1-F#2` Auto Accompaniment split), and the iconic lower-front apron with 13 uniformly powder-blue square rubber pads (`5 RHYTHM CONTROL` + `8 HAND PERCUSSION` with dynamic Set A-D pictograms).
- Added native left-cheek finely serrated spring-return `PITCH BEND` wheel paired alongside a matching 1988 PSS-680-styled latching `MODULATION` (`CC 1`) wheel with bidirectional host sync and `CC 121` reset.
- Replaced duplicate top/bottom chrome with one sleek `34 px` unified studio utility bar (Bank/Patch browser, `LOAD ROM`, `IMPORT`, `SAVE`, `DUMP`, `A/B`, Undo/Redo, `EDITOR` toggle, `SETTINGS`, `PANIC`, 12-segment stereo LED meter) and removed all forbidden padlock icons / `Lock Master` controls.
- Added the collapsible PSS-680-styled Full FM Parameter Editor Deck (`1440 x 1220` expanded) exposing all 33-byte `YM3420BF` operator, global, LFO, hardware effect, and mixer parameters alongside live ADSDR envelopes, stereo oscilloscope, 12-voice FM meter, 8-channel PCM monitor, and WAV/MIDI drag exporters.
- Embedded 5 SIL OFL typefaces (`ArchivoCondensed-Bold`, `ArchivoSemiCondensed-Bold`, `Archivo-BoldItalic`, `JetBrainsMono-Medium`, `Michroma-Regular`) via `Pss680FontData`.

### 259 Pre-Bundled Open-Web Presets & Standalone FM Engine
- Verified, SHA-256 checked, deduplicated, and pre-bundled 259 strictly valid 72-byte Format `00H` open-web FM presets via `Pss680PresetData` (100 re-indexed 1988 PSS-680 factory SysEx dumps, 100 Keri Ferenc voices, 34 clean Alfonse Music voices, 25 Gouldin84 MIT voices; zero proprietary ROM binaries).
- Added `Pss680StandaloneFmEngine` driving real 12-voice `Ym3420Opu` silicon + `StereoChorus` on cold boot with zero ROMs, with seamless handoff to full `Cpu65c02` + `Ym3419Ryp7` emulation when user ROMs (`XE416D00` + `XE405B00`) are loaded.
- Added pure C++17 Format `00H` SysEx codec (`emu/Pss680Sysex.{h,cpp}`) preserving all 33 logical bytes bit-for-bit, plus `.mid` SysEx extraction, 12-frame Bulk Dump framing, and 16 MB capped `.zip` patch pack import.

### Silicon, Concurrency, State & UI Bug Fixes
- Fixed critical live 65C02 stack/zero-page (`$0000-$01FF`) and ROM-bank corruption in `Pss680Board::loadLiveEditState()` and preserved Custom Banks `250-254` on DAW state restore.
- Fixed `Ym3420Opu` `$A0/$A8` bit 6 (`DT2` +600c) latching, precomputed `lfoInc_` on `writeReg(0x16)` (eliminating per-sample `std::pow`), and slow-attack `rate 1..3` EG progression.
- Fixed `Ym3419Ryp7` `$1002` bit 6 half-speed playback and replaced heap `std::vector activePulses_` in `Pss680Board` with a fixed-capacity array.
- Fixed out-of-order `DIGITAL SYNTHESIZER` button mapping (`[6] F.B. -> 4`, `[7] MOD -> 5`, `[8] TOT -> 3`), wired previously unreachable `[d] RECEIVE CHANNEL FILTER` (`pressFuncButton(5)`), and fixed signed `DT1` (`-7..+7`) parameter editing.
- Replaced all fabricated Voice, Style (`99 Barbershop Quartet`, `42 Shuffle`), and Drum Pad names in `emu/Pss680Names.cpp` with verbatim 1988 PSS-680 Owner's Manual names, and fixed Title-Case `stdCategory` Patch Browser filters.
- Bumped SysEx TX/RX buffers (`sysexTxFifo_`, `MidiOutFramer<32768>`, `kMidiRingCap`) to `32,768 B` for full 13,190 B Bulk Dumps.
- Fixed real-time audio safety: removed 5 Hz message-thread `boardMutex_` locking, cleared `midiMessages` on `try_to_lock` miss, made `activeEditBank_` atomic, implemented tracked explicit Note-Offs for Panic and Scale-Lock, defaulted DAW MIDI Clock OFF, removed `"pitch_bend"` from APVTS, and added strict unified 3-item Right/Alt parameter menus with 1:1 `beginChangeGesture`/`endChangeGesture` pairing.

### Build System, CI & Packaging
- Added `.github/workflows/build.yml` (Ubuntu tests, Windows VST3/CLAP/Standalone `.exe` + `pluginval`, macOS Universal `arm64;x86_64` VST3/AU/CLAP/Standalone + `auval` + `.pkg`, Linux VST3/LV2/CLAP/Standalone + `pluginval`) and `packaging/macos/build_pkg.sh`.
- Added `-fPIC` on `pss680_core`, `CMAKE_CONFIGURE_DEPENDS` on `VERSION`, and pure C++17 test suites `test_pss680_sysex`, `test_pss680_params`, and `test_pss680_fm`.

## 1.0.0

- Initial hardware-level PSS-680 emulator release (65C02 + YM3420BF + YM3419B + XE415A0).
