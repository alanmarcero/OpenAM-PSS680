# OpenAM-PSS680 Bundled Open-Web Presets (Zero ROMs)

This directory contains **359 strictly valid 72-byte PSS-x80 Format `00H` (`F0 43 76 00 ... F7`) MIDI SysEx voice presets** (the 100-voice Alan M Bank A plus 259 open-web voices) embedded via JUCE `BinaryData` (`Pss680PresetData`).

**Zero proprietary firmware or wave ROM binaries (`XE416D00`, `XE405B00`) are included.** All files here are pure 72-byte MIDI SysEx voice messages validated for exact header, nibble bounds (`0x00..0x0F`), and two's-complement 7-bit checksum, with zero cross-bank duplicates.

## Licensing Notice

Third-party historical and community `.syx` voice banks in this directory are **excluded from the root MIT and MPL-2.0 source-code license grants** and remain the work of their respective authors:

| Bundled Bank File | Voices | Bundled SHA-256 | Upstream Author & Attribution | Upstream Source & SHA-256 |
|---|---:|---|---|---|
| `Alan_M_PSS680_Bank_A.syx` | 100 | `730d1903bcceb30870bfc4b6a2ba78408068df9b108ffc6968d2ffd68be63165` | Alan Marcero; the default startup bank (`Alan M Bank A`) | Authored for this plugin; no upstream file |
| `pss680_factory_100.syx` | 100 | `1f04e4ce449c0ff5e20f8ed67f4516a0c767a2a028ca2b7313ea09cf566cb847` | 1988 100 Factory Voice SysEx Dumps, collected by BobanSpasic ([PSS-Revive](https://github.com/BobanSpasic/PSS-Revive)), re-indexed into authentic 1988 PSS-680 `00-99` order | `PSS-780 ROM voices.zip` (`fb190176c25e17bca99ac6e4a3eeefa1131276344740a73a8e34f9660c2abede`) |
| `keri_ferenc_100.syx` | 100 | `1c9aa9fc0f157995cbc4bdd82faec4afc92568fe41cbcd2e38c126dfbec21524` | Kéri Ferenc ([Hangtár: PSS Editor](http://www.keriferenc.hu/?Hangt%C3%A1r:PSS_Editor)) | `click.php?id=27` (`c94a2af4ce4c52eeaeb7aac64359f2829603da8f4a90e14d8ead190b9fb49463`) |
| `alfonse_music_34.syx` | 34 | `b39d4a6688ba716638954a3796e0401d0492c9a65b4a4c4ea5b89c34dbf93360` | Alfonse Music ([Synth Patches](https://www.alfonsemusic.com/synth-patches/)) — strictly filtered to 34 valid files (7 Ctrlr nibble-overflow files excluded) | Google Drive archive (`54e738acda7bb5b8613a64763e364160f984559dac25a0eb3c9b13341a216356`) |
| `gouldin84_25.syx` | 25 | `aded4c67b316bee26b13b859a97a7e356f5cfef1000d09f75d15a95aa8e1c8ce` | Gouldin84 (MIT License) — cleanly encoded from `SoundDesignSeeder.cs` using verified Format `00H` framing | `SoundDesignSeeder.cs` (`aaa0a5070f7b17bad17c9e9b5e2e9551961f1d5cc4ef332ec761f568e644167b`) |

See [`docs/SYSEX.md`](../docs/SYSEX.md) for the complete Format `00H` byte specification, validation rules, and excluded file log.
