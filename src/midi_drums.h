// rb2 - native Windows MIDI drums (docs/midi-drums.md).

#pragma once

#include <memory>

namespace rex::system {
class IInputSystem;
}

namespace rb2 {

// RuntimeConfig::input_factory: preserve the SDK's standard drivers and add the
// opt-in MIDI kit before the SDK attaches the window and input-active callback.
// Tool modes never open a MIDI device. The input system owns the driver/port.
std::unique_ptr<rex::system::IInputSystem> CreateInputSystem(bool tool_mode);

}  // namespace rb2
