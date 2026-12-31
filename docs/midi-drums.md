# Native MIDI drums (Windows, experimental)

This opt-in input driver presents one Windows MIDI input as a separate four-lane Rock Band drum kit. Xbox guitars and the existing controller drivers are unchanged. It opens the MIDI port in the game only; a frontend must release any MIDI test/listen handle before starting the game.

## Enable

Connect the kit before Play, close MIDI monitors/DAWs that have it open, and add this to the game's `rb2.toml` (or pass the same `--name=value` options):

```toml
rb2_midi_enabled = true
rb2_midi_device = "Alesis Nitro Max"
rb2_midi_channel = 10
rb2_midi_min_velocity = 1
rb2_midi_hold_ms = 24
rb2_midi_notes = "kick=36;red=38;yellow=46,48;blue=45,49;green=43,51"
```

Use flat keys exactly as shown, without a `[RB2]` or `[Input]` heading. The SDK prefixes keys inside TOML tables, so such headings would change these CVar names. Keep custom MIDI settings in `rb2.toml`: the launcher rewrites `rb2_options.toml` with only the settings it knows whenever it saves. If `rb2.toml` does not exist yet, launch the game once and close it first.

The example note numbers must match the module's own MIDI assignments. It is not a preset for every Nitro kit. The device name must exactly match a name logged as `[midi] Input ...`. Empty device name is accepted only when Windows exposes exactly one MIDI input; duplicate names or multiple inputs require an unambiguous device setup. The default channel is 0 (all), not 10. The default mapping covers common GM drum/cymbal aliases; a nonempty `rb2_midi_notes` **replaces** that entire mapping. Supported roles: `red`, `yellow`, `blue`, `green`, `kick`, `start`, `back`, `up`, `down`, `left`, `right`. Multiple notes can feed one role; one note cannot feed several roles. An empty list disables a role. Invalid maps disable only MIDI input and log why.

Navigation notes are optional and have no defaults: assign a spare module control to a chosen MIDI note for Start/Back or use another controller for setup. For example, append `;start=60;back=61` only if spare module controls actually send those notes; 60/61 are not standard Nitro Start/Back buttons. Player ordering uses the SDK's normal device assignment; the kit identifies itself as `MIDI drums`, subtype 8, so a real guitar remains a guitar. This initial implementation has no launcher MIDI editor.

## Keyboard menu assistance

For a single kit on player one, the SDK can merge keyboard menu controls into the same player:

```toml
mnk_mode = true
gamepad_device_subtypes = "keyboard=8"
```

The keyboard subtype override matters: this game's default configuration otherwise reports the keyboard as a guitar when it is used. Keyboard assistance shares player one only. If a guitar occupies player one and the MIDI kit is player two, use the kit's mapped Start/navigation notes to join and navigate that player. The game's default keys include Enter for Start, D for select, F for back, and Up/Down for menu movement; existing customized key bindings still apply.

## Behavior and limits

- Positive-velocity Note On triggers a bounded pulse; immediate or missing Note Off cannot leave a pad held. Zero-velocity Note On is ignored. Channel/velocity filters apply before mapping.
- Simultaneous pads and kick are combined. Repeated hits queue with an explicit release between pulses; queue size is bounded and hits older than 250 ms expire after a stalled poll/pause.
- All Sound Off / All Notes Off clear the queued/active pulses. Input follows the SDK's focus and overlay gate, clears when blocked or re-enabled, and discards hits received while blocked. `input_background` retains the SDK's normal focus behavior.
- Standard four-lane drums only: velocity is a trigger threshold, not per-hit accent strength. Pro cymbal flags, hi-hat pedal state and a dedicated Overdrive pedal are not implemented.
- Connect before launch. If the device disappears, restart after reconnecting. No hot-plug/reconnection promise in this first version.
- Port-open errors include the Windows error text. They may mean another app owns the device even when the driver reports a generic allocation/memory error. MIDI failure must not prevent other controllers or the game from working.

## Implementation

The game installs `rb2::CreateInputSystem` through `RuntimeConfig::input_factory`. It first creates the SDK's normal drivers, then adds the optional MIDI driver before the SDK attaches its window and input-active callback. Tool modes do not open MIDI ports. No SDK/submodule changes are required.

The driver and WinMM handle stay private to `midi_drums.cpp`. The input system owns the driver. The callback only decodes short messages into bounded state under a mutex; it does not allocate, log or call WinMM. Stop/reset/close run without that mutex so callbacks can finish. Device capabilities advertise only mapped controls, and unsupported device IDs return the SDK's normal disconnected result.

`midi_drums_state.h/.cpp` contain platform-independent configuration parsing and pulse state. Mapping indices, queue management, and timing constants are implementation details. Parsing is transactional: a bad replacement cannot partially overwrite the current mapping. The caller supplies a monotonic timestamp and serializes state access.

## Tests

The host-state tests need no game data or SDK:

```text
cmake -S . -B out/midi-tests -DRB2_MIDI_TESTS_ONLY=ON
cmake --build out/midi-tests
ctest --test-dir out/midi-tests --output-on-failure
```

Six focused cases cover independent Xbox button expectations, simultaneous hits, missing/immediate Note Off, repeated-hit release edges, channel/velocity filtering, controller-reset messages, transactional mapping errors, bounded/stale queues (including fresh input arriving at a full expired queue), and blocked-input transitions. Full validation also requires a Windows build, actual Alesis pads/pedal, guitar+drums together, normal exit releasing the port, occupied-port failure, and a MIDI-disabled regression run. Do not treat passing host-state tests as gameplay acceptance.

## Local validation

Built and tested on Windows x64 with Clang 22.1.3 and an Alesis Nitro Max. Rock Band 2 recognized the device as a drum kit and unlocked Drum Trainer. Physical testing in Freestyle confirmed pads/cymbals, kick, rapid repeated snare hits, simultaneous snare+kick, and keyboard-assisted menu navigation. The host-state tests and full release build passed. MIDI-disabled startup and missing-device fallback also booted, and normal exit released the MIDI port for reopening.

That physical test preceded the review refactor of input registration/state encapsulation. The reviewed build needs a brief physical smoke test again. This is four-lane Freestyle validation on one kit, not yet a long-song timing/score test or simultaneous two-player gameplay test. Other modules and note assignments still need testing.
