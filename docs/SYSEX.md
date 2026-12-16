# Yamaha PortaSound PSS-680 MIDI SysEx Specification & Preset Inventory

## 1. Format `00H` — 2-Operator FM Voice Data (`72 bytes`)

Verified directly from the 1988 Yamaha PortaSound PSS-680 Operating Manual (p. 41, *Exclusive Data Format*) and `XE416D00` ROM framing:

```text
Byte  0..3  : F0 43 76 00       (SysEx start, Yamaha ID 43H, PortaSound 76H, Format 00H)
Byte  4..69 : 66 data nibbles   (each strictly 0x00..0x0F, MSB-first pair per logical byte B[0..32])
Byte  70    : checksum          (((~sum(bytes[4..69])) + 1) & 0x7F)
Byte  71    : F7                (End of Exclusive)
```

### Logical Byte Map `B[0..32]` (`B[1..32]` = `voice32[0..31]`)

| Logical `B[i]` | `voice32[j]` | Bits `7..0` | Meaning |
|---:|---:|---|---|
| `B[0]` | *(slot)* | `7..0` | Bank slot `0..4` (`BANK 1..5`; values `> 4` map to `0` on hardware) |
| `B[1]` | `v[0]` | `s m m m u u u u` | Modulator `DT1` sign (`b7`), `DT1` mag `0..7` (`b6..4`), `MUL` `0..15` (`b3..0`, `0 = x0.5`) |
| `B[2]` | `v[1]` | `s m m m u u u u` | Carrier `DT1` sign (`b7`), `DT1` mag `0..7` (`b6..4`), `MUL` `0..15` (`b3..0`) |
| `B[3]` | `v[2]` | `x t t t t t t t` | Modulator `TL` (`0..99` raw attenuation; panel displays inverted `99 - raw`) |
| `B[4]` | `v[3]` | `x t t t t t t t` | Carrier `TL` (`0..99` raw attenuation; panel displays inverted `99 - raw`) |
| `B[5]` | `v[4]` | `h h h h l l l l` | Modulator `LKS(HI)` (`b7..4`), `LKS(LO)` (`b3..0`) around C3 |
| `B[6]` | `v[5]` | `h h h h l l l l` | Carrier `LKS(HI)` (`b7..4`), `LKS(LO)` (`b3..0`) around C3 |
| `B[7]` | `v[6]` | `k k a a a a a a` | Modulator `RKS` (`b7..6`, `0..3`), `AR` (`b5..0`, `0..63`) |
| `B[8]` | `v[7]` | `k k a a a a a a` | Carrier `RKS` (`b7..6`, `0..3`), `AR` (`b5..0`, `0..63`) |
| `B[9]` | `v[8]` | `a d r r r r r r` | Modulator `AM EN` (`b7`), `DT2 +600c` (`b6`), `D1R` (`b5..0`, `0..63`) |
| `B[10]` | `v[9]` | `a d r r r r r r` | Carrier `AM EN` (`b7`), `DT2 +600c` (`b6`), `D1R` (`b5..0`, `0..63`) |
| `B[11]` | `v[10]` | `w w r r r r r r` | Modulator `SIN TBL` (`b7..6`, `0..3`), `D2R` (`b5..0`, `0..63`) |
| `B[12]` | `v[11]` | `w w r r r r r r` | Carrier `SIN TBL` (`b7..6`, `0..3`), `D2R` (`b5..0`, `0..63`) |
| `B[13]` | `v[12]` | `l l l l r r r r` | Modulator `D1L` (`b7..4`, `0..15`), `RR` (`b3..0`, `0..15`) |
| `B[14]` | `v[13]` | `l l l l r r r r` | Carrier `D1L` (`b7..4`, `0..15`), `RR` (`b3..0`, `0..15`) |
| `B[15]` | `v[14]` | `x o f f f x x x` | Hardware `outEnable` (`b6 = 0x40`), Modulator `FB` (`b5..3`, `0..7`) |
| `B[16]` | `v[15]` | `x p p p h x a a` | `PMS` (`b6..4`, `0..7`), hardware flag (`b3 = 0x08`), `AMS` (`b1..0`, `0..3`) |
| `B[17]` | `v[16]` | `1 p p p p p p p` | Global LFO `PMD` register `$17` (`0x9F` / `0xAE` in factory voices) |
| `B[18]` | `v[17]` | `0 a a a a a a a` | Global LFO `AMD` register `$17` (`0x00` / `0x0B` / `0x17` in factory voices) |
| `B[19]` | `v[18]` | `f f f f f f f f` | Global LFO `Freq` register `$16` (`0x2D`, `0x2E`, `0x6D`, `0x6E`, `0xEE`, `0xEF`) |
| `B[20]` | `v[19]` | `x x x x s s s s` | Modulator `SRR` (`b3..0`, Sustain Release Rate `0..15`) |
| `B[21]` | `v[20]` | `x x x x s s s s` | Carrier `SRR` (`b3..0`, Sustain Release Rate `0..15`) |
| `B[22]` | `v[21]` | `x v v v v v v v` | `VDT` (Vibrato Delay Time `0..127`) |
| `B[23]` | `v[22]` | `x x x x x x x x` | Hardware reserved byte (preserved bit-for-bit on round-trip) |
| `B[24]` | `v[23]` | `V S x x x x x x` | Default `Vibrato` (`b7 = 0x80`), Default `Sustain` (`b6 = 0x40`) |
| `B[25..32]` | `v[24..31]` | `x x x x x x x x` | Hardware reserved/extension bytes (preserved bit-for-bit on round-trip) |

### Full Bulk Dump Framing (`~13,161 - 13,190 bytes`, 12 SysEx Frames)

A PSS-680 Memory Bulk Dump transmits 12 consecutive Yamaha `F0 43 76 <fmt> ... F7` frames:
- 5 x Format `00H` Digital Synthesizer Voice Banks (`5 x 72 B`)
- 1 x Format `01H` Song Memory Melody Bank (`~10,058 B`)
- 5 x Format `02H` Song Memory Chord Banks (`5 x 410 B`)
- 1 x Format `03H` Custom Drummer Pattern (`722 B`)

OpenAM-PSS680 sizes its UART RX/TX rings (`kMidiRingCap`), `sysexTxFifo_`, and `MidiOutFramer<32768>` to `32,768` bytes so complete Bulk Dumps never truncate.

## 2. Verified Open-Web Preset Sources (259 Unique Voices, Zero ROMs)

All 259 bundled voices pass strict Format `00H` validation (length `72`, header `F0 43 76 00`, every nibble `<= 0x0F`, exact two's-complement checksum, trailer `F7`), deduplication ignoring `B[0]`, and bit-exact decode/re-encode round-trip verification (`test_pss680_sysex`):

1. **PSS-680 Factory Voices (`00-99`, 100 voices):**
   - Source: `https://raw.githubusercontent.com/BobanSpasic/PSS-Revive/main/voices/PSS-780%20ROM%20voices.zip`
   - Upstream SHA-256: `fb190176c25e17bca99ac6e4a3eeefa1131276344740a73a8e34f9660c2abede`
   - Re-indexed from 1989 PSS-780 panel order (`00 Piano 1`) into authentic 1988 PSS-680 panel order (`00 Synth Brass`, `01 Jazz Organ`, `02 Pipe Organ 1`, `03 Piano 1`, ..., `87 Bassoon` [from `37 basson.syx`], ..., `99 Sine Wave`).
   - Bundled file: `presets/pss680_factory_100.syx` (`7,200 B`, SHA-256 `1f04e4ce449c0ff5e20f8ed67f4516a0c767a2a028ca2b7313ea09cf566cb847`).
2. **Kéri Ferenc Original Voices (100 voices):**
   - Source: `http://www.keriferenc.hu/ccount/click.php?id=27` (page: `http://www.keriferenc.hu/?Hangt%C3%A1r:PSS_Editor`)
   - Upstream SHA-256: `c94a2af4ce4c52eeaeb7aac64359f2829603da8f4a90e14d8ead190b9fb49463`
   - Bundled file: `presets/keri_ferenc_100.syx` (`7,200 B`, SHA-256 `1c9aa9fc0f157995cbc4bdd82faec4afc92568fe41cbcd2e38c126dfbec21524`).
3. **Alfonse Music Custom Voices (34 valid voices):**
   - Source: `https://drive.google.com/uc?export=download&id=1rPE4-ap7RqP8bn8HfoVdfhjL_J-neDna` (page: `https://www.alfonsemusic.com/synth-patches/`)
   - Upstream SHA-256: `54e738acda7bb5b8613a64763e364160f984559dac25a0eb3c9b13341a216356`
   - **Strict Exclusion Filter (7 corrupted Ctrlr files rejected for nibble bytes `> 0x0F`, never masked):**
     - `580380 Driven Lead.syx` (`byte[20] = 0x19`)
     - `Bright Lead.syx` (`byte[14] = 0x3E`)
     - `Chords Swell.syx` (`byte[16] = 0x47`)
     - `Fat Lead.syx` (`byte[20] = 0x19`)
     - `Slap.syx` (`byte[20] = 0x6F`)
     - `Square Bass.syx` (`byte[14] = 0x4F`)
     - `Ta Da Brass.syx` (`byte[14] = 0x4F`)
   - Bundled file: `presets/alfonse_music_34.syx` (`2,448 B`, SHA-256 `b39d4a6688ba716638954a3796e0401d0492c9a65b4a4c4ea5b89c34dbf93360`).
4. **Gouldin84 PortaSound Studio Voices (25 MIT patches):**
   - Source: `https://raw.githubusercontent.com/Gouldin84/Yamaha-PortaSound-Studio/main/src/PortaSoundStudio/Core/SoundDesignSeeder.cs`
   - Upstream SHA-256: `aaa0a5070f7b17bad17c9e9b5e2e9551961f1d5cc4ef332ec761f568e644167b`
   - Cleanly encoded via our verified Format `00H` encoder (`SIN_TBL << 6`, `DT1` sign `0x80`, `B[15] |= 0x40`, `B[16] |= 0x08`, `B[17..19] = 0x9F 0x0B 0x2E`), avoiding all 4 bugs in upstream `PSS680Voice.cs`.
   - Bundled file: `presets/gouldin84_25.syx` (`1,800 B`, SHA-256 `aded4c67b316bee26b13b859a97a7e356f5cfef1000d09f75d15a95aa8e1c8ce`).
