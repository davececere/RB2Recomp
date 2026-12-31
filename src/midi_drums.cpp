// Native Windows MIDI drums as an independent SDK drum-kit device (no virtual
// gamepad driver).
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

REXCVAR_DEFINE_BOOL(
    rb2_midi_enabled, false, "RB2",
    "Enable a native Windows MIDI drum input; connect the kit before Play");
REXCVAR_DEFINE_STRING(
    rb2_midi_device, "", "RB2",
    "Exact MIDI input device name; empty selects only when there is one input");
REXCVAR_DEFINE_INT32(rb2_midi_channel, 0, "RB2",
                     "MIDI channel: 0 accepts all, otherwise 1-16")
    .range(0, 16);
REXCVAR_DEFINE_INT32(rb2_midi_min_velocity, 1, "RB2",
                     "Ignore Note On below this velocity (1-127)")
    .range(1, 127);
REXCVAR_DEFINE_INT32(rb2_midi_hold_ms, 24, "RB2",
                     "Drum button pulse length in milliseconds")
    .range(10, 100);
REXCVAR_DEFINE_STRING(
    rb2_midi_notes, "", "RB2",
    "Optional complete MIDI map: "
    "kick=36;red=38;yellow=42,48;blue=45;green=43,49;start=60;back=61");

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <mmsystem.h>
#include <windows.h>

#include <atomic>

namespace rb2 {
using rex::X_RESULT;
using rex::X_STATUS;
namespace {
constexpr auto kDevice =
    static_cast<rex::input::DeviceId>(0x4d49444900000001ULL);
uint64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
std::string Utf8(const wchar_t* text) {
  int size =
      WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  if (size <= 1) return {};
  std::string out(size, '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
  out.pop_back();
  return out;
}
std::string ErrorText(MMRESULT result) {
  wchar_t text[MAXERRORLENGTH]{};
  return midiInGetErrorTextW(result, text, MAXERRORLENGTH) == MMSYSERR_NOERROR
             ? Utf8(text)
             : "unknown MIDI error";
}
class MidiDrums final : public rex::input::InputDriver {
 public:
  MidiDrums(rex::ui::Window* window, midi::Config config, std::string requested)
      : InputDriver(window, 0),
        state_(config),
        requested_(std::move(requested)) {}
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
  rex::X_STATUS Setup() override {
    std::vector<std::pair<UINT, std::string>> matches;
    for (UINT i = 0; i < midiInGetNumDevs(); ++i) {
      MIDIINCAPSW caps{};
      if (midiInGetDevCapsW(i, &caps, sizeof(caps)) != MMSYSERR_NOERROR)
        continue;
      auto name = Utf8(caps.szPname);
      REXLOG_INFO("[midi] Input {}: {}", i, name);
      if (requested_.empty() || name == requested_)
        matches.emplace_back(i, std::move(name));
    }
    if (matches.size() != 1) {
      REXLOG_WARN(
          "[midi] Expected one matching input, found {}. Set rb2_midi_device "
          "to an exact input name; connect before launch.",
          matches.size());
      return X_STATUS_UNSUCCESSFUL;
    }
    name_ = matches[0].second;
    auto result = midiInOpen(
        &handle_, matches[0].first, reinterpret_cast<DWORD_PTR>(&Callback),
        reinterpret_cast<DWORD_PTR>(this), CALLBACK_FUNCTION);
    if (result != MMSYSERR_NOERROR) {
      handle_ = nullptr;
      REXLOG_WARN(
          "[midi] Cannot open {} ({}): {}. Close other MIDI "
          "apps/testers before Play.",
          name_, result, ErrorText(result));
      return X_STATUS_UNSUCCESSFUL;
    }
    accepting_.store(true);
    result = midiInStart(handle_);
    if (result != MMSYSERR_NOERROR) {
      accepting_.store(false);
      REXLOG_WARN("[midi] Cannot start {} ({}): {}", name_, result,
                  ErrorText(result));
      return X_STATUS_UNSUCCESSFUL;
    }
    REXLOG_INFO("[midi] {} opened as a four-lane Rock Band drum kit", name_);
    return X_STATUS_SUCCESS;
  }
  void EnumerateDevices(std::vector<rex::input::DeviceInfo>& out) override {
    if (!accepting_.load()) return;
    rex::input::DeviceInfo info;
    info.id = kDevice;
    info.name = name_ + " (MIDI drums)";
    info.guid = "rb2-midi:" + name_;
    info.subtype =
        8;  // XINPUT_DEVSUBTYPE_DRUM_KIT; not a plain gamepad/guitar.
    out.push_back(std::move(info));
  }
  rex::X_RESULT GetDeviceState(rex::input::DeviceId id,
                               rex::input::X_INPUT_STATE* out) override {
    if (id != kDevice || !accepting_.load())
      return X_ERROR_DEVICE_NOT_CONNECTED;
    std::lock_guard lock(mutex_);
    bool focused = rex::cvar::Query<bool>("input_background") || !window() ||
                   window()->HasFocus();
    if (!focused || !was_focused_) state_.Reset();
    was_focused_ = focused;
    uint16_t buttons = focused ? state_.Read(NowMs()) : 0;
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
  rex::X_RESULT GetDeviceCapabilities(
      rex::input::DeviceId id, uint32_t,
      rex::input::X_INPUT_CAPABILITIES* out) override {
    if (id != kDevice || !accepting_.load())
      return X_ERROR_DEVICE_NOT_CONNECTED;
    if (out) {
      std::memset(out, 0, sizeof(*out));
      out->type = 1;
      out->sub_type = 8;
      for (auto b : midi::kButtons)
        out->gamepad.buttons = uint16_t(out->gamepad.buttons) | b;
    }
    return X_ERROR_SUCCESS;
  }
  rex::X_RESULT SetDeviceVibration(rex::input::DeviceId id,
                                   rex::input::X_INPUT_VIBRATION*) override {
    return id == kDevice ? X_ERROR_SUCCESS : X_ERROR_DEVICE_NOT_CONNECTED;
  }
  rex::X_RESULT GetDeviceKeystroke(rex::input::DeviceId, uint32_t,
                                   rex::input::X_INPUT_KEYSTROKE*) override {
    return X_ERROR_EMPTY;
  }

 private:
  static void CALLBACK Callback(HMIDIIN, UINT message, DWORD_PTR instance,
                                DWORD_PTR data, DWORD_PTR) {
    auto& self = *reinterpret_cast<MidiDrums*>(instance);
    if (message != MIM_DATA || !self.accepting_.load()) return;
    std::lock_guard lock(self.mutex_);
    self.state_.Message(static_cast<uint32_t>(data), NowMs());
  }
  HMIDIIN handle_ = nullptr;
  std::atomic<bool> accepting_{false};
  std::mutex mutex_;
  midi::State state_;
  std::string requested_, name_;
  uint16_t last_buttons_ = 0;
  uint32_t packet_ = 0;
  bool was_focused_ = true;
};
}  // namespace
void InitializeMidiDrums(rex::input::InputSystem* input) {
  if (!input || !REXCVAR_GET(rb2_midi_enabled)) return;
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
    return;
  }
  auto driver = std::make_unique<MidiDrums>(input->window(), config,
                                            REXCVAR_GET(rb2_midi_device));
  if (driver->Setup() == X_STATUS_SUCCESS) input->AddDriver(std::move(driver));
}
}  // namespace rb2
#else
namespace rb2 {
void InitializeMidiDrums(rex::input::InputSystem*) {
  if (REXCVAR_GET(rb2_midi_enabled))
    REXLOG_WARN("[midi] Native MIDI drums currently require Windows");
}
}  // namespace rb2
#endif
