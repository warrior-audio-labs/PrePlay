# PrePlay - Control Spec

Locked control list for RackAccess. Names are spoken exactly as written.

## Main module tab order

1. **Run** - button
2. **Reset** - button
3. **Scene** - snapped knob, 1 to 16, default 1
4. **Scene CV** - input
5. **Crossfade Time** - knob, 0 to 10 s, default 1 s
6. **Status** - read-only display
7. **Select Stem** - snapped knob, 1 to 16, default 1
8. **Stem Play** - switch, Off / On, default On
9. **Stem Level** - knob, 0 to 100%, default 100%
10. **Stem Mute** - switch, Off / On
11. **Stem Solo** - switch, Off / On
12. **Stem Pan** - knob, -100% to 100%, default Center
13. **Stem Reverse** - switch, Off / On
14. **Master Level** - knob, -90 to +12 dB, default 0 dB
15. **Master Left** - output
16. **Master Right** - output

Run and Reset are momentary buttons; their inputs are:
- **Run** input: gate at or above 1 V overrides the Run button while high.
- **Reset** input: rising edge resets the phase to 0.

## Expander tab order

For each stem 1 to 16, in order: **Stem N Direct Left** output, then **Stem N Direct Right** output.

## Switch position names

- Stem Play: `Off`, `On`
- Stem Mute: `Off`, `On`
- Stem Solo: `Off`, `On`
- Stem Reverse: `Off`, `On`

## Quantity display rules

- Stem Level: integer percent with `%`.
- Stem Pan: `Center`, `<n>% left`, or `<n>% right` (the FD16 PanParamQuantity style).
- Crossfade Time: seconds with one decimal below 10 s, e.g. `1.0 s`.
- Master Level: one decimal dB with ` dB`; `-inf` at the minimum.
- Scene and Select Stem: `Scene N` and `Stem N`.
- Status: plain text, see the Design Spec formats.

## Naming rules

- No abbreviations in spoken names.
- The editor controls are named for the selected stem (`Stem Level`, not `Level 3`), because the stem is chosen by the Select Stem knob first.
- Direct outputs include the stem number in their spoken name.

## Accessibility notes

- The Status display is a read-only `ui::TextField` following the Map23 pattern.
- The stem editor group is contiguous in tab order so RackAccess focus can move into the section and read all its controls in order.
