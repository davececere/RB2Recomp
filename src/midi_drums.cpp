// rb2 - native Windows MIDI drums (docs/midi-drums.md).
// The SDK owns the driver; MIDI parsing/pulse state is independent of WinMM.

#include "midi_drums.h"

#include <rex/cvar.h>
#include <rex/input/input_driver.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>

#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "midi_drums_state.h"

REXCVAR_DEFINE_BOOL(rb2_midi_enabled, false, "RB2",
                    "Enable a native Windows MIDI drum input; connect the kit before Play");
REXCVAR_DEFINE_STRING(rb2_midi_device, "", "RB2",
                      "Exact MIDI input device name; empty selects only when there is one input");
REXCVAR_DEFINE_INT32(rb2_midi_channel, 0, "RB2", "MIDI channel: 0 accepts all, otherwise 1-16").range(0, 16);
REXCVAR_DEFINE_INT32(rb2_midi_min_velocity, 1, "RB2", "Ignore Note On below this velocity (1-127)").range(1, 127);
REXCVAR_DEFINE_INT32(rb2_midi_hold_ms, 24, "RB2", "Drum button pulse length in milliseconds").range(10, 100);
REXCVAR_DEFINE_STRING(rb2_midi_notes, "", "RB2",
                      "Optional complete MIDI map: "
                      "kick=36;red=38;yellow=42,48;blue=45;green=43,49;start=60;back=61");

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>

#include <atomic>

namespace rb2 {

using rex::X_RESULT;
using rex::X_STATUS;

namespace {

// Driver-local opaque ID: ASCII "MIDI" plus kit 1, separate from SDL/XInput IDs.
constexpr auto kMidiDrumDeviceId = static_cast<rex::input::DeviceId>(0x4d49444900000001ULL);

uint64_t MonotonicMilliseconds() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

std::string WideToUtf8(const wchar_t* text) {
  int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  if (size <= 1) return {};
  std::string out(size, '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
  out.pop_back();
  return out;
}

std::string MidiErrorText(MMRESULT result) {
  wchar_t text[MAXERRORLENGTH]{};
  if (midiInGetErrorTextW(result, text, MAXERRORLENGTH) != MMSYSERR_NOERROR) return "unknown MIDI error";
  return WideToUtf8(text);
}

class MidiDrums final : public rex::input::InputDriver {
 public:
  MidiDrums(midi::Config config, std::string requested)
      : InputDriver(nullptr, 0), state_(config), requested_(std::move(requested)) {}

  ~MidiDrums() override {
    accepting_.store(false);
    if (handle_) {
      // WinMM calls callbacks during reset/close. Never hold mutex_ across
      // these calls.
      midiInStop(handle_);
      midiInReset(handle_);
      midiInClose(handle_);
    }
  }

  X_STATUS Setup() override {
    std::vector<std::pair<UINT, std::string>> matches;
    for (UINT i = 0; i < midiInGetNumDevs(); ++i) {
      MIDIINCAPSW caps{};
      if (midiInGetDevCapsW(i, &caps, sizeof(caps)) != MMSYSERR_NOERROR) continue;
      auto name = WideToUtf8(caps.szPname);
      REXLOG_INFO("[midi] Input {}: {}", i, name);
      if (requested_.empty() || name == requested_) matches.emplace_back(i, std::move(name));
    }
    if (matches.size() != 1) {
      REXLOG_WARN(
          "[midi] Expected one matching input, found {}. Set rb2_midi_device "
          "to an exact input name; connect before launch.",
          matches.size());
      return X_STATUS_UNSUCCESSFUL;
    }
    name_ = matches[0].second;
    auto result = midiInOpen(&handle_, matches[0].first, reinterpret_cast<DWORD_PTR>(&Callback),
                             reinterpret_cast<DWORD_PTR>(this), CALLBACK_FUNCTION);
    if (result != MMSYSERR_NOERROR) {
      handle_ = nullptr;
      REXLOG_WARN(
          "[midi] Cannot open {} ({}): {}. Close other MIDI "
          "apps/testers before Play.",
          name_, result, MidiErrorText(result));
      return X_STATUS_UNSUCCESSFUL;
    }
    accepting_.store(true);
    result = midiInStart(handle_);
    if (result != MMSYSERR_NOERROR) {
      accepting_.store(false);
      REXLOG_WARN("[midi] Cannot start {} ({}): {}", name_, result, MidiErrorText(result));
      return X_STATUS_UNSUCCESSFUL;
    }
    REXLOG_INFO("[midi] {} opened as a four-lane Rock Band drum kit", name_);
    return X_STATUS_SUCCESS;
  }

  void EnumerateDevices(std::vector<rex::input::DeviceInfo>& out) override {
    if (!accepting_.load()) return;
    rex::input::DeviceInfo info;
    info.id = kMidiDrumDeviceId;
    info.name = name_ + " (MIDI drums)";
    info.guid = "rb2-midi:" + name_;
    info.subtype = rex::input::XINPUT_DEVSUBTYPE_DRUM_KIT;
    out.push_back(std::move(info));
  }

  X_RESULT GetDeviceState(rex::input::DeviceId id, rex::input::X_INPUT_STATE* out) override {
    if (!IsConnected(id)) return X_ERROR_DEVICE_NOT_CONNECTED;
    std::lock_guard lock(mutex_);
    state_.SetInputActive(is_active());
    const uint16_t buttons = state_.ReadButtons(MonotonicMilliseconds());
    if (buttons != last_buttons_) {
      last_buttons_ = buttons;
      ++packet_;
    }
    if (out) {
      std::memset(out, 0, sizeof(*out));
      out->packet_number = packet_;
      out->gamepad.buttons = buttons;
    }
    return X_ERROR_SUCCESS;
  }

  X_RESULT GetDeviceCapabilities(rex::input::DeviceId id, uint32_t, rex::input::X_INPUT_CAPABILITIES* out) override {
    if (!IsConnected(id)) return X_ERROR_DEVICE_NOT_CONNECTED;
    if (out) {
      std::memset(out, 0, sizeof(*out));
      out->type = rex::input::XINPUT_DEVTYPE_GAMEPAD;
      out->sub_type = rex::input::XINPUT_DEVSUBTYPE_DRUM_KIT;
      out->gamepad.buttons = state_.SupportedButtons();
    }
    return X_ERROR_SUCCESS;
  }

  X_RESULT SetDeviceVibration(rex::input::DeviceId id, rex::input::X_INPUT_VIBRATION*) override {
    return IsConnected(id) ? X_ERROR_SUCCESS : X_ERROR_DEVICE_NOT_CONNECTED;
  }

  X_RESULT GetDeviceKeystroke(rex::input::DeviceId id, uint32_t, rex::input::X_INPUT_KEYSTROKE*) override {
    return IsConnected(id) ? X_ERROR_EMPTY : X_ERROR_DEVICE_NOT_CONNECTED;
  }

 private:
  bool IsConnected(rex::input::DeviceId id) const { return id == kMidiDrumDeviceId && accepting_.load(); }

  static void CALLBACK Callback(HMIDIIN, UINT message, DWORD_PTR instance, DWORD_PTR data, DWORD_PTR) {
    auto& self = *reinterpret_cast<MidiDrums*>(instance);
    if (message != MIM_DATA || !self.accepting_.load()) return;
    std::lock_guard lock(self.mutex_);
    self.state_.HandleMessage(static_cast<uint32_t>(data), MonotonicMilliseconds());
  }

  HMIDIIN handle_ = nullptr;
  std::atomic<bool> accepting_{false};
  // Protects state_ and its packet bookkeeping; the callback does not allocate,
  // log or call WinMM while holding it. Teardown never holds this lock.
  std::mutex mutex_;
  midi::State state_;
  std::string requested_;
  std::string name_;
  uint16_t last_buttons_ = 0;
  uint32_t packet_ = 0;
};
}  // namespace

std::unique_ptr<rex::system::IInputSystem> CreateInputSystem(bool tool_mode) {
  auto input = rex::input::CreateDefaultInputSystem(tool_mode);
  if (tool_mode || !REXCVAR_GET(rb2_midi_enabled)) return input;

  auto config = midi::DefaultConfig();
  config.channel = REXCVAR_GET(rb2_midi_channel);
  config.minimum_velocity = REXCVAR_GET(rb2_midi_min_velocity);
  config.hold_ms = REXCVAR_GET(rb2_midi_hold_ms);
  const auto& notes = REXCVAR_GET(rb2_midi_notes);
  std::string error;
  if (!notes.empty() && !midi::ParseNotes(notes, config, error)) {
    REXLOG_WARN(
        "[midi] Invalid rb2_midi_notes: {}. MIDI input disabled; other "
        "controllers unchanged.",
        error);
    return input;
  }
  auto driver = std::make_unique<MidiDrums>(config, REXCVAR_GET(rb2_midi_device));
  if (driver->Setup() == X_STATUS_SUCCESS) input->AddDriver(std::move(driver));
  return input;
}
}  // namespace rb2
#else
namespace rb2 {
std::unique_ptr<rex::system::IInputSystem> CreateInputSystem(bool tool_mode) {
  if (!tool_mode && REXCVAR_GET(rb2_midi_enabled)) REXLOG_WARN("[midi] Native MIDI drums currently require Windows");
  return rex::input::CreateDefaultInputSystem(tool_mode);
}
}  // namespace rb2
#endif
