# OpenAM-PSS680 Screenshots

All screenshots are rendered deterministically offline via the headless `OpenAmPss680Shot` tool built alongside the plugin.

| Screenshot | Resolution | Command | Description |
|---|---|---|---|
| [preview.png](screenshots/preview.png) | `1440 x 740` | `OpenAmPss680Shot --demo --out docs/screenshots/preview.png` | Collapsed 1988 PSS-680 hardware faceplate hero (`00 Synth Brass`, `120 BPM`, Set B Hand Percussion pads, 3-tier red optical bloom, Pitch/Mod wheels, unified top utility bar, bottom version footer). |
| [editor_expanded.png](screenshots/editor_expanded.png) | `1440 x 1240` | `OpenAmPss680Shot --demo --expanded --out docs/screenshots/editor_expanded.png` | Expanded view with the collapsible Full FM Parameter Editor Deck showing Operator 1, Operator 2, ADSDR envelopes, FM Global & LFO, Hardware Effects & Mixer, and Live Silicon Telemetry. |
| [synth_edit.png](screenshots/synth_edit.png) | `1440 x 1240` | `OpenAmPss680Shot --demo --synth-edit --out docs/screenshots/synth_edit.png` | Digital Synthesizer Bank 1 Edit state (`b1` / `607` on the recessed dual 7-segment display) with Full FM Parameter Editor Deck open. |

Additional CLI flags supported by `OpenAmPss680Shot`:

- `--norom`: Render live cold-boot Standalone YM3420BF FM state without demo overrides.
- `--scale <0.5..2.0>`: Render scaled previews (e.g., `--scale 0.75` for compact readability checks, `--scale 2.0` for Retina close-up inspection).
- `--demo --norom --test-ui`: Execute the full automated headless UI, geometry, `GlyphArrangement` text-fit, 1:1 `GestureRecorder`, wheel/keybed/pad/QWERTY, audio, and host-invariant verification suite.
