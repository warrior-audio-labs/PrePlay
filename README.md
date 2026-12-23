# PrePlay

A synchronized 16-stem stereo loop player for VCV Rack 2, by Warrior Audio Labs, built for RackAccess.

## Description

This is PrePlay, a plugin module for VCV Rack. It is a module that plays up to sixteen WAV stems in complete sync, locked to the same tempo and loop length. I created this because the other samplers I created did not have this feature fully. The main module has a stereo output pair, with an expander adding up to thirty-two outputs, one stereo output for each of the stem slots. The slots have play, solo, mute, volume, pan and reverse. This module is one hundred% compatible with the RackAccess Accessibility Solution. And it should be one hundred% usable by those blind users using screen readers. It was vibe coded with AI, OpenCode specifically. I am not a software developer, and I do not claim to be one. If you are a user, feel free to enjoy this plugin and submit any bugs or errors you encounter. And if you are a developer and feel that you can make a meaningful contribution to this project, please feel free to submit your contributions for review.

## What it does

- 16 stereo WAV stem slots with one shared playback phase and one master loop length (the longest loaded stem), so stems cannot drift apart.
- 16 scenes storing each stem's Level, Mute, Solo and Pan, with smooth crossfades between scenes (Crossfade Time 0-10 s).
- Per-stem Play (live group selection), Level, Mute, Solo, Pan and Reverse in a focused editor.
- Run/Reset transport buttons and inputs; Scene knob plus Scene CV input.
- Master stereo output on the main module; an expander provides 16 stereo direct outputs.

## Design documents

- `docs/PrePlay_Design_Spec.md`
- `docs/PrePlay_Control_Spec.md`
- `docs/PrePlay_Implementation_Plan.md`
- `docs/PrePlay_Acceptance_Checklist.md`

## License

GPL-3.0-or-later (see LICENSE once added).
