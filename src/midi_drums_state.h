// Host-side MIDI percussion state. No WinMM or SDK dependency: also used by the
// tests.
#pragma once
#include <array>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>

namespace rb2::midi {
enum Pad {
  Red,
  Yellow,
  Blue,
  Green,
  Kick,
  Start,
  Back,
  Up,
  Down,
  Left,
  Right,
  Count
};
constexpr std::array<uint16_t, Count> kButtons = {
    0x2000, 0x8000, 0x4000, 0x1000, 0x0100, 0x0010,
    0x0020, 0x0001, 0x0002, 0x0004, 0x0008};
constexpr std::array<std::string_view, Count> kNames = {
    "red",  "yellow", "blue", "green", "kick", "start",
    "back", "up",     "down", "left",  "right"};
struct Config {
  std::array<int, 128> notes{};
  int channel = 0;  // 0 = all channels, otherwise 1..16.
  int minimum_velocity = 1;
  uint64_t hold_ms = 24;
  Config() { notes.fill(-1); }
};
inline std::string_view Trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
    s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
    s.remove_suffix(1);
  return s;
}
// A nonempty specification is a complete map, not an overlay. Empty lists
// disable a control.
inline bool ParseNotes(std::string_view text, Config& config,
                       std::string& error) {
  auto notes = config.notes;
  notes.fill(-1);
  std::array<bool, Count> seen{};
  while (!text.empty()) {
    auto end = text.find(';');
    auto entry = Trim(text.substr(0, end));
    text = end == text.npos ? std::string_view{} : text.substr(end + 1);
    auto equal = entry.find('=');
    if (equal == entry.npos) {
      error = "expected control=note,note entries separated by semicolons";
      return false;
    }
    auto name = Trim(entry.substr(0, equal));
    int pad = 0;
    while (pad < Count && kNames[pad] != name) ++pad;
    if (pad == Count || seen[pad]) {
      error = "unknown or repeated MIDI control: " + std::string(name);
      return false;
    }
    seen[pad] = true;
    auto list = Trim(entry.substr(equal + 1));
    while (!list.empty()) {
      auto comma = list.find(',');
      auto token = Trim(list.substr(0, comma));
      int note = -1;
      auto parsed =
          std::from_chars(token.data(), token.data() + token.size(), note);
      if (parsed.ec != std::errc{} ||
          parsed.ptr != token.data() + token.size() || note < 0 || note > 127) {
        error = "MIDI notes must be integers from 0 to 127";
        return false;
      }
      if (notes[note] != -1) {
        error = "a MIDI note is assigned more than once";
        return false;
      }
      notes[note] = pad;
      if (comma != list.npos && Trim(list.substr(comma + 1)).empty()) {
        error = "empty MIDI note after comma";
        return false;
      }
      list = comma == list.npos ? std::string_view{}
                                : Trim(list.substr(comma + 1));
    }
  }
  config.notes = notes;
  return true;
}
inline Config DefaultConfig() {
  Config c;
  std::string error;
  ParseNotes(
      "kick=35,36;red=38,40;yellow=42,44,46,48,50;blue=45,47,51,53,59;"
      "green=41,43,49,55,57",
      c, error);
  return c;
}
// Percussion devices may omit Note Off, or send it immediately. A bounded pulse
// therefore comes from positive-velocity Note On, not key-held state. Repeated
// hits get an observed release poll between them, even when several arrive
// before the game next asks for input.
class State {
 public:
  explicit State(Config config) : config_(config) {}
  void Reset() { pulses_ = {}; }
  void Message(uint32_t message, uint64_t now_ms = 0) {
    unsigned status = message & 0xff, note = (message >> 8) & 0xff,
             velocity = (message >> 16) & 0xff;
    if (config_.channel && (status & 15) + 1 != unsigned(config_.channel))
      return;
    if ((status & 0xf0) == 0xb0 && (note == 120 || note == 123)) {
      Reset();
      return;
    }
    if ((status & 0xf0) != 0x90 || note > 127 || velocity > 127 ||
        velocity == 0 || velocity < unsigned(config_.minimum_velocity))
      return;
    int pad = config_.notes[note];
    if (pad < 0) return;
    auto& p = pulses_[pad];
    if (p.pending < p.times.size()) {
      p.times[(p.head + p.pending) % p.times.size()] = now_ms;
      ++p.pending;
    }  // Bound backlog from a noisy device.
  }
  uint16_t Read(uint64_t now_ms) {
    uint16_t buttons = 0;
    for (int i = 0; i < Count; ++i) {
      auto& p = pulses_[i];
      // Do not play practice hits or a stale backlog after a pause / stalled
      // guest poll.
      while (p.pending && now_ms - p.times[p.head] > 250) {
        p.head = (p.head + 1) % p.times.size();
        --p.pending;
      }
      if (p.active && now_ms >= p.until) {
        p.active = false;
        p.ready_after =
            now_ms + 1;  // Every reader sees a release before the next pulse.
      } else if (!p.active && p.pending && now_ms >= p.ready_after) {
        p.head = (p.head + 1) % p.times.size();
        --p.pending;
        p.active = true;
        p.until = now_ms + config_.hold_ms;
      }
      if (p.active) buttons |= kButtons[i];
    }
    return buttons;
  }

 private:
  struct Pulse {
    uint64_t until = 0, ready_after = 0;
    std::array<uint64_t, 16> times{};
    unsigned head = 0, pending = 0;
    bool active = false;
  };
  Config config_;
  std::array<Pulse, Count> pulses_{};
};
}  // namespace rb2::midi
