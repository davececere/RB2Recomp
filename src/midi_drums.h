#pragma once
namespace rex::input {
class InputSystem;
}
namespace rb2 {
// Opt-in. Called after the input system is ready, before the guest runs. No
// launcher MIDI handle.
void InitializeMidiDrums(rex::input::InputSystem* input);
}  // namespace rb2
