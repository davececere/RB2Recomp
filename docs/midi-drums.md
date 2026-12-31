# Native MIDI drums (Windows, experimental)

This opt-in input driver presents one Windows MIDI input as a separate four-lane Rock Band drum kit. Xbox guitars and the existing controller drivers are unchanged. It opens the MIDI port in the game only; a frontend must release any MIDI test/listen handle before starting the game.

## Enable

Connect the kit before Play, close MIDI monitors/DAWs that have it open, and add this to the development build's `rb2_options.toml` (or pass the same `--name=value` options):

```toml
[RB2]
rb2_midi_enabled = true
rb2_midi_device = "Alesis Nitro Max"
rb2_midi_channel = 10
rb2_midi_min_velocity = 1
rb2_midi_hold_ms = 24
rb2_midi_notes = "kick=36;red=38;yellow=42,44,46,48;blue=45,51;green=43,49;start=60;back=61"
```

The example note numbers must match the module's own MIDI assignments. It is not a preset for every Nitro kit. The device name must exactly match a name logged as `[midi] Input ...`. Empty device name is accepted only when Windows exposes exactly one MIDI input; duplicate names or multiple inputs require an unambiguous device setup. The default channel is 0 (all), not 10. The default mapping covers common GM drum/cymbal aliases; a nonempty `rb2_midi_notes` **replaces** that entire mapping. Supported roles: `red`, `yellow`, `blue`, `green`, `kick`, `start`, `back`, `up`, `down`, `left`, `right`. Multiple notes can feed one role; one note cannot feed several roles. An empty list disables a role. Invalid maps disable only MIDI input and log why.

Navigation notes are optional and have no defaults: assign a spare module control to a chosen MIDI note for Start/Back or use another controller for setup. Note 60 in the example is not a standard Nitro Start button. Player ordering uses the SDK's normal device assignment; the kit identifies itself as `MIDI drums`, subtype 8, so a real guitar remains a guitar. This initial implementation has no launcher MIDI editor.

## Keyboard menu assistance

For a single kit on player one, the SDK can merge keyboard menu controls into the same player:

```toml
[Input]
mnk_mode = true
gamepad_device_subtypes = "keyboard=8"
```

The keyboard subtype override matters: this game's default configuration otherwise reports the keyboard as a guitar when it is used. Keyboard assistance shares player one only. If a guitar occupies player one and the MIDI kit is player two, use the kit's mapped Start/navigation notes to join and navigate that player. The game's default keys include Enter for Start, D for select, F for back, and Up/Down for menu movement; existing customized key bindings still apply.

## Behavior and limits

- Positive-velocity Note On triggers a bounded pulse; immediate or missing Note Off cannot leave a pad held. Zero-velocity Note On is ignored. Channel/velocity filters apply before mapping.
- Simultaneous pads and kick are combined. Repeated hits queue with an explicit release between pulses; queue size is bounded and hits older than 250 ms expire after a stalled poll/pause.
- All Sound Off / All Notes Off clear the queued/active pulses. Input is cleared on focus loss (unless `input_background` is enabled).
- Standard four-lane drums only: velocity is a trigger threshold, not per-hit accent strength. Pro cymbal flags, hi-hat pedal state and a dedicated Overdrive pedal are not implemented.
- Connect before launch. If the device disappears, restart after reconnecting. No hot-plug/reconnection promise in this first version.
- Port-open errors include the Windows error text. They may mean another app owns the device even when the driver reports a generic allocation/memory error. MIDI failure must not prevent other controllers or the game from working.

## Tests

The host-state tests need no game data or SDK:

```text
cmake -S . -B out/midi-tests -DRB2_MIDI_TESTS_ONLY=ON
cmake --build out/midi-tests
ctest --test-dir out/midi-tests --output-on-failure
```

They cover simultaneous hits, missing/immediate Note Off, repeated hits/release edges, filtering, reset, malformed/ambiguous maps, bounded queues and stale-hit expiry. Full validation also requires a Windows build, actual Alesis pads/pedal, guitar+drums together, normal exit releasing the port, occupied-port failure, and a MIDI-disabled regression run. Do not treat passing host-state tests as gameplay acceptance.

## Local validation

Built and tested on Windows x64 with Clang 22.1.3 and an Alesis Nitro Max. Rock Band 2 recognized the device as a drum kit and unlocked Drum Trainer. Physical testing in Freestyle confirmed pads/cymbals, kick, rapid repeated snare hits, simultaneous snare+kick, and keyboard-assisted menu navigation. The host-state tests and full release build passed. MIDI-disabled startup and missing-device fallback also booted, and normal exit released the MIDI port for reopening.

This is four-lane Freestyle validation on one kit, not yet a long-song timing/score test or simultaneous two-player gameplay test. Other modules and note assignments still need testing.
