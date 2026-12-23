# PrePlay - Acceptance Checklist

Check every item before marking the build complete. Record pass/fail and notes.

## Build
- [ ] `make` builds clean.
- [ ] `make dist` produces a plain-named `.vcvplugin` (no build number).
- [ ] `plugin.json` version MAJOR is 2.

## Controls and accessibility
- [ ] Run and Reset spoken.
- [ ] Scene spoken `Scene N`, 1-16.
- [ ] Scene CV input spoken.
- [ ] Crossfade Time spoken in seconds.
- [ ] Select Stem spoken `Stem N`, 1-16.
- [ ] Status display read-only and spoken.
- [ ] Stem Play, Stem Level, Stem Mute, Stem Solo, Stem Pan, Stem Reverse spoken with locked names and positions.
- [ ] Master Level spoken in dB with `-inf` at minimum.
- [ ] Master Left and Master Right spoken.
- [ ] All 32 expander direct outputs spoken `Stem N Direct Left/Right`.
- [ ] Tab order matches the Control Spec.
- [ ] Every control reachable by keyboard only.
- [ ] No visual-only information.

## Outputs
- [ ] Master Left alone outputs the mono sum; Master Right alone outputs the mono sum; both together are stereo.

## Sync and playback
- [ ] Load 16 equal-length stems: they stay locked for at least 10 minutes (no drift).
- [ ] Master loop length equals the longest loaded stem.
- [ ] Loading a longer stem extends the master loop; clearing it shortens it back.
- [ ] A short stem plays to its end, stays silent, and restarts with the master wrap.
- [ ] Run button toggles; Run input gate overrides while high.
- [ ] Reset button and Reset input edge set phase to 0.
- [ ] Reverse per stem plays backwards and stays in sync.
- [ ] Stem Play toggles groups: Off is silent but stays in sync; re-enabling re-enters in time.
- [ ] Stem Play changes are click-free.
- [ ] Empty module: no output, no crash, phase 0.

## Scenes and crossfade
- [ ] 16 scenes store Level/Mute/Solo/Pan per stem.
- [ ] Scene knob selects scenes 1-16.
- [ ] Scene CV selects the same range with the locked formula.
- [ ] Crossfade never boosts stems that are unchanged between scenes (linear gain fade).
- [ ] Scene change does not restart playback.
- [ ] Scene change mid-fade starts from the current gains (no jump).
- [ ] Crossfade Time 0 is instant; 10 s is smooth.
- [ ] Solo in a scene mutes non-soloed stems for that scene; crossfade interpolates correctly.

## Expander
- [ ] Expander placed to the right of PrePlay produces the 16 stereo direct outs.
- [ ] Direct outs match the stems' contributions to the master (after effective gain and pan).
- [ ] Each direct pair outputs the mono sum on either side when only one side is connected.
- [ ] Removing the expander changes nothing on the main module.
- [ ] Expander to the left of PrePlay or without PrePlay does nothing and does not crash.

## Stability and reliability
- [ ] No NaN/Inf on any output in any control combination.
- [ ] Outputs clamped to +/-10 V.
- [ ] No allocations in `process()`.
- [ ] Denormal guard present.
- [ ] Malformed/old JSON loads without a crash and restores defaults.
- [ ] Reset restores locked defaults.
- [ ] Portable sample copy/relative load works and never deletes files.
- [ ] Sample-rate change (44.1 / 48 / 96 kHz) behaves correctly.

## Packaging
- [ ] Clean-installed to the Rack2 plugin folder (hash verified).
- [ ] Plain-named test package copied to the test-builds folder.
- [ ] Live-machine copy only if requested.
- [ ] GitHub publish only with explicit owner go-ahead.
