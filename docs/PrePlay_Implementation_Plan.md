# PrePlay - Implementation Plan

This plan implements `docs/PrePlay_Design_Spec.md` and `docs/PrePlay_Control_Spec.md`.

## Phase 1: Scaffold

1. Create `PrePlay/` with `src/`, `res/`, `docs/`.
2. `src/plugin.hpp`, `src/plugin.cpp`, `src/PrePlay.cpp`, `src/PrePlayExpander.cpp`.
3. `Makefile` following the other Warrior Audio Labs plugins.
4. `plugin.json`: slug `PrePlay`, brand `Warrior Audio Labs`, two modules (`PrePlay`, `PrePlayExpander`), version `2.0.0` (MAJOR 2).
5. Verify `make -j4 RACK_DIR="$HOME/Rack-SDK"` compiles.

## Phase 2: Sample storage

1. Vendor dr_wav (same version and wrapper pattern as Sample Jockey, `SampleDecoder.hpp`).
2. `DecodedSample`-style stereo buffer: left/right float vectors, native sample rate, channels, path, name, loaded().
3. `loadStem(slot, path)` on the UI thread: decode, validate, swap under lock. Rejected loads leave the slot unchanged and set the status reason.
4. Clear Stem: unload the buffer and erase paths; never touch files.
5. Portable save/load: replicate the Sample Jockey `Samples/` copy + relative-path logic (byte-for-byte copy, hash-suffixed collision names, relative-first load with absolute fallback).

## Phase 3: Params, ports, quantities

1. `ParamId` per the Control Spec (Select Stem, Stem Play, Stem Level, Stem Mute, Stem Solo, Stem Pan, Stem Reverse, Scene, Crossfade Time, Run, Reset, Master Level, Status).
2. Inputs: Scene CV, Run, Reset. Outputs: Master Left, Master Right.
3. Expander: 32 direct outputs.
4. Custom quantities: Pan (FD16 style), Master Level (GainDb style), Status (read-only display text), Scene/Select Stem (`Scene N` / `Stem N`).
5. Register every control with the locked names and ranges.

## Phase 4: Playback engine

1. Master loop length = max stem duration; recompute on load/clear/replace.
2. Shared phase in seconds; advance by `args.sampleTime` when running; wrap at master length.
3. Per stem position = phase x nativeRate, clamped to the stem's frame count (silent after the end).
4. Reverse reads backwards from the end.
5. Run/Reset: button toggle, Run input gate override, edge-triggered Reset input.
6. Cubic interpolation (same Catmull-Rom accessors as the other samplers) for any rate mismatch.
7. Stereo/mono handling; outputs sanitized.

## Phase 5: Scenes and crossfade

1. 16 scenes x 16 stems of {level, mute, solo, pan}.
2. Effective gain per scene: play x level x pan gains x mute x solo rule. Play changes are smoothed at 10 ms; a Play-off stem keeps advancing in sync.
3. Scene selection: knob 1-16 plus Scene CV (`clamp(round((knob-1) + CV/10 x 15), 0, 15)`).
4. Equal-power crossfade per stem over Crossfade Time; new scene mid-fade starts from current gains; 0 s is instant.
5. All gain computation per sample is allocation-free; smoothing prevents clicks.

## Phase 6: Expander link

1. Message struct with magic, version, valid flag, 32 floats.
2. PrePlay allocates producer/consumer messages in its constructor, frees in its destructor, writes to `rightExpander.producerMessage` and requests a flip.
3. Expander allocates its own messages, checks `leftExpander.module` and the model before reading, and sets outputs.
4. No expander present: no behaviour change.

## Phase 7: Widget and panel

1. Main panel: 16 HP target; transport, scene group, stem editor with status display, master group, outputs.
2. Expander panel: 32 jacks in a labelled grid within the spacing rules.
3. SVG coordinates match code positions; plain text high-contrast labels matching the spoken names.
4. Four corner screws.

## Phase 8: JSON and reset

1. `dataToJson`: stem paths, relative paths, play flags, reverse flags, scenes, selected stem and scene.
2. `dataFromJson`: clamp and validate; missing fields default; never crash.
3. `onReset()`: locked defaults.

## Phase 9: Sweeps

- Full bug, accessibility, stability, reliability sweep; refinement pass; behaviour-preserving cleanup; clean rebuild after cleanup.

## Phase 10: Packaging and install

1. Manifest MAJOR 2 check; `make dist` (plain filename, no build numbers).
2. Clean-install to `~/Library/Application Support/Rack2/plugins-mac-arm64/PrePlay/`.
3. Copy the plain test package to `/Users/studiomac/Desktop/test builds/mac/vcv rack plugins/PrePlay/`.
4. Copy to the live-machine location only on explicit owner request.
5. Publish to GitHub only on explicit owner go-ahead.

## Phase 11: Acceptance

Run `docs/PrePlay_Acceptance_Checklist.md`.
