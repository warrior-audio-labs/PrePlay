# PrePlay - Design Spec

## Module identity

- **Plugin:** PrePlay
- **Brand:** Warrior Audio Labs
- **Module slug:** `PrePlay` (main), `PrePlayExpander` (direct outs)
- **Module names:** PrePlay, PrePlay Expander
- **Target:** VCV Rack 2.x, macOS arm64 (cross-platform source kept clean)
- **Version:** `2.0.0` (manifest MAJOR must match Rack ABI 2)
- **Type:** Synchronized 16-stem stereo loop player with scenes and equal-power crossfades

## Purpose

PrePlay plays a set of up to 16 stereo stem loops from one shared playback phase, so the stems can never drift apart. Sixteen scenes store per-stem mix states, and switching scenes crossfades the whole stem mix smoothly. It is RackAccess-first: standard widgets, clear spoken names, focused editor.

## Design principles

- One transport, one loop length, one phase: sync is structural, not best-effort.
- Scenes are mix states, not playback restarts: switching never interrupts playback.
- Effects are external (patch after the outputs); PrePlay does not process tone.
- Standard VCV widgets only; no hidden gestures; every action reachable by keyboard.

## Stems and playback

- **16 stereo stem slots.** Each slot holds one WAV sample.
- **Decoding:** vendored single-header dr_wav (same accepted formats as Sample Jockey): WAV container; PCM 16/24-bit or IEEE float 32/64-bit; any sample rate above 0; 1 or 2 channels; 1 to 2,000,000 frames. Mono files duplicate to stereo at decode time. Compressed, 8-bit, 32-bit-integer, more than 2 channels, zero frames, zero rate, and RF64/W64 files are rejected with a clear reason.
- **Master loop length:** the longest loaded stem's duration in seconds (`frames / nativeRate`). Recomputed whenever a stem loads, clears, or is replaced. If no stems are loaded, the master length is 0 and the phase stays at 0.
- **Shared phase:** one phase in seconds, 0 to master loop length, advanced once per sample when running. Every stem reads at `phase x nativeRate` frames; once the phase passes a stem's duration, that stem is silent until the phase wraps. Equal-length stems therefore stay exactly locked. If the master length changes while running, the phase wraps into the new length.
- **Loop:** when the phase reaches the master loop length it wraps to 0, restarting every stem together.
- **Play (per stem, toggle):** Off removes the stem from the active playback group (its output is silent) while the stem keeps advancing in sync, so it re-enters in time when toggled back On. Default On. Play changes are smoothed (10 ms) to avoid clicks. It is a live setting (saved in JSON), not part of a scene.
- **Reverse (per stem):** a reversed stem reads backwards from its end.
- **Transport:**
  - Run button toggles running. When the Run input is patched, its gate (at or above 1 V) overrides the button while high.
  - Reset button/input sets the phase to 0. The Reset input is edge-triggered (Schmitt).
- **Polyphony:** each stem is one stereo stream; no per-stem polyphonic voices.

## Scenes and crossfade

- **16 scenes.** Each scene stores, for each of the 16 stems: Level (0-100%), Mute (Off/On), Solo (Off/On), Pan (-100% left to +100% right).
- **Focused editor** edits the currently selected scene's values for the selected stem (Stem selector, Level, Mute, Solo, Pan, Reverse).
- **Reverse** is a per-stem playback setting, not part of a scene.
- **Scene selection:** Scene knob (1-16) plus Scene CV input. With CV patched: `scene = clamp(round((knob - 1) + (CV / 10) x 15), 0, 15)`; unpatched, the knob alone.
- **Effective stem gain in a scene** = Play x Level x Pan gains x (Mute ? 0 : 1) x (scene has any Solo ? (Solo ? 1 : 0) : 1).
- **Pan law:** constant power. `L = cos((pan + 1) x pi/4)`, `R = sin((pan + 1) x pi/4)`.
- **Crossfade:** when the effective scene changes, fade from the current per-stem gains to the new scene's gains over Crossfade Time (0-10 s, default 1 s) with a linear gain interpolation: `g(t) = A + (B - A) x t`. Linear is deliberate: the stems in both scenes are the same correlated audio, so an equal-power curve would boost any unchanged stem by up to +3 dB mid-fade. Linear keeps unchanged stems exactly constant. A scene change mid-fade starts a new fade from the current gains, so there is never a jump. Crossfade Time 0 switches instantly.
- Playback is never restarted by a scene change.

## Master output

- Master mix = sum over stems of (stem stereo x effective gain).
- Master Level knob: -90 to +12 dB, default 0 dB, -90 dB = silence (linear 0), following the GainDbParamQuantity convention used in the other Warrior Audio Labs modules.
- **Stereo pair mono rule:** for every stereo output pair (Master Left/Right and each expander direct pair), if only one side is connected, that side carries the mono sum `(L + R) x 0.5`. If both sides are connected, the pair is stereo as normal.
- Outputs sanitized (non-finite to 0) and clamped to +/-10 V.

## Expander (direct outputs)

- Separate module `PrePlay Expander`, linked to the **right** side of PrePlay (the SessionLights pattern).
- Provides 16 stereo direct outputs (32 jacks), labelled `Stem N Direct Left Output` / `Stem N Direct Right Output`.
- Direct out signal = that stem's stereo audio after its effective scene gain (including pan), i.e. exactly what the stem contributes to the master mix (before Master Level). The stereo pair mono rule applies to each direct pair too.
- Link message: custom struct with magic, version, valid flag, and 32 floats (16 stereo pairs) written by PrePlay to its right expander and read by the expander from its left expander. Messages are allocated by each module in its constructor and freed in its destructor.
- If no expander is present, PrePlay writes nothing and behaves identically.

## Sample loading

- Context menu per module: **Load Stem** submenu (Stem 1-16, each opens a WAV file dialog), **Clear Stem** submenu, and **Paste file path from clipboard** per stem.
- Labels follow the Sample Jockey pattern: `Stem NN: Load sample...`, `Stem NN: <name> (replace...)`, `Stem NN: <name> (missing...)`.
- A read-only status display shows the selected stem: `Stem NN: <name>, <duration> s, <mono|stereo>, <rate> kHz | Reverse <On|Off>`, or `Stem NN: No sample loaded`, or `Stem NN: Missing sample: <name>`.
- Missing files on patch load keep their stored path and load no buffer; only deliberate Clear and module Reset erase paths.

## Portable samples (cross-machine, same pattern as the other samplers)

- On patch save, when the patch has a saved path, loaded stems are copied byte-for-byte into `<patch folder>/Samples/` (created if needed; deterministic hash-suffixed name on basename collision) and a relative path is stored alongside the absolute fallback.
- On patch load, the relative path (resolved against the patch folder) is tried first, then the absolute path.
- No audio data is embedded in the patch JSON. Clear/Reset never delete files.

## Parameters

| Param ID | Type | Range | Default | Name |
|---|---|---|---|---|
| `STEM_SELECT_PARAM` | snap knob | 1-16 | 1 | Select Stem |
| `STEM_PLAY_PARAM` | switch | Off/On | On | Stem Play |
| `STEM_LEVEL_PARAM` | knob | 0-100% | 100% | Stem Level |
| `STEM_MUTE_PARAM` | switch | Off/On | Off | Stem Mute |
| `STEM_SOLO_PARAM` | switch | Off/On | Off | Stem Solo |
| `STEM_PAN_PARAM` | knob | -100% to 100% | Center | Stem Pan |
| `STEM_REVERSE_PARAM` | switch | Off/On | Off | Stem Reverse |
| `SCENE_PARAM` | snap knob | 1-16 | 1 | Scene |
| `XFADE_TIME_PARAM` | knob | 0-10 s | 1 s | Crossfade Time |
| `RUN_PARAM` | button | - | - | Run |
| `RESET_PARAM` | button | - | - | Reset |
| `MASTER_LEVEL_PARAM` | knob | -90 to +12 dB | 0 dB | Master Level |
| `STATUS_PARAM` | read-only display | - | - | Status |

## Ports

Inputs: `SCENE_CV_INPUT` (Scene CV), `RUN_INPUT` (Run), `RESET_INPUT` (Reset).
Outputs: `MASTER_LEFT_OUTPUT` (Master Left), `MASTER_RIGHT_OUTPUT` (Master Right).

Expander outputs: `STEM_N_DIRECT_LEFT_OUTPUT`, `STEM_N_DIRECT_RIGHT_OUTPUT` for N = 1-16.

## JSON

- `stemPaths`: 16 absolute path strings.
- `stemRelativePaths`: 16 relative path strings (empty when none).
- `stemPlay`: 16 integers (0/1).
- `stemReverse`: 16 integers (0/1).
- `scenes`: 16 scenes x 16 stems x {`level`, `mute`, `solo`, `pan`}.
- `selectedStem`, `selectedScene`: editor state.
- Rack saves the params (including Master Level) automatically.
- Load is defensive: clamp, ignore malformed fields, never crash; old patches without fields get defaults.

## Defaults

- All stems empty, Play On, Reverse Off, Level 100%, Mute Off, Solo Off, Pan Center.
- All 16 scenes: Level 100%, Mute Off, Solo Off, Pan Center.
- Scene 1 selected, Crossfade Time 1 s, Master Level 0 dB.
- Not running, phase 0.

## Panel

- Main module: 3U; target 16 HP. Standard controls only, at least 2 mm clear between footprints.
  - Transport group: Run, Reset.
  - Scene group: Scene, Scene CV input, Crossfade Time.
  - Stem editor group: Select Stem, status display, then Level, Mute, Solo, Pan, Reverse.
  - Master group: Master Level, Master Left/Right outputs.
- Expander: 3U; 32 jacks in a labelled grid (e.g., 4 columns x 8 rows or 8 columns x 4 rows); exact HP decided by the builder within the spacing rules.

## Accessibility (RackAccess)

- Standard Rack widgets only (`RoundBlackKnob`, `RoundBlackSnapKnob`, `CKSS`, `VCVButton`, `PJ301MPort`, read-only `ui::TextField` display).
- Tab order: Run, Reset, Scene, Scene CV, Crossfade Time, Status, Select Stem, Stem Play, Stem Level, Stem Mute, Stem Solo, Stem Pan, Stem Reverse, Master Level, Master Left, Master Right.
- Full spoken names, no abbreviations. All parameters MIDI-mappable and ConFlyp-compatible.
- No visual-only information: every state has a spoken readout or a named control.

## Out of scope (v1)

- Built-in effects.
- Tempo sync, time-stretch, or pitch-shift of stems.
- Per-stem polyphony.
- More than one expander.

## Acceptance summary

- Stems stay sample-locked for the whole session (no drift).
- Scene crossfades are smooth, never boost unchanged stems, and never restart playback.
- Expander direct outs match the stem contributions to the master.
- No allocations in `process()`; no NaN/Inf; old or malformed JSON never crashes.
- Every control spoken with its locked name.
