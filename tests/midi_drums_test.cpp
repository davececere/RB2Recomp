// Host-input regressions: no game files, WinMM device or SDK required.

#include <cstdlib>
#include <iostream>
#include <string_view>

#include "midi_drums_state.h"

namespace {

using rb2::midi::Config;
using rb2::midi::DefaultConfig;
using rb2::midi::ParseNotes;
using rb2::midi::State;

void Check(bool condition, const char* description) {
  if (!condition) {
    std::cerr << "FAIL: " << description << '\n';
    std::exit(EXIT_FAILURE);
  }
}

uint32_t NoteOn(unsigned note, unsigned velocity = 100, unsigned channel = 1) {
  return (0x90 | (channel - 1)) | (note << 8) | (velocity << 16);
}

void Buttons() {
  // Independent expected Xbox button values catch a swapped color in the
  // driver.
  struct Example {
    unsigned note;
    uint16_t button;
  };
  for (const auto& example :
       {Example{38, 0x2000}, Example{48, 0x8000}, Example{45, 0x4000}, Example{43, 0x1000}, Example{36, 0x0100}}) {
    State state(DefaultConfig());
    state.HandleMessage(NoteOn(example.note), 100);
    Check(state.ReadButtons(100) == example.button, "default note -> expected Xbox drum button");
  }
  State state(DefaultConfig());
  Check(state.SupportedButtons() == 0xf100, "default capabilities advertise the four pads and kick");
  state.HandleMessage(NoteOn(38), 100);
  state.HandleMessage(NoteOn(36), 100);
  Check(state.ReadButtons(100) == 0x2100, "simultaneous snare and kick");
}

void Pulses() {
  State state(DefaultConfig());
  state.HandleMessage(NoteOn(38), 0);
  Check(state.ReadButtons(0) == 0x2000, "Note On starts a pulse");
  state.HandleMessage(0x80 | (38 << 8), 1);
  Check(state.ReadButtons(10) == 0x2000, "immediate Note Off does not truncate a hit");
  Check(state.ReadButtons(24) == 0, "pulse releases without relying on Note Off");
  state.HandleMessage(NoteOn(38), 30);
  state.HandleMessage(NoteOn(38), 30);
  state.HandleMessage(NoteOn(38), 30);
  Check(state.ReadButtons(30) == 0x2000, "first queued hit");
  Check(state.ReadButtons(54) == 0, "release between repeated hits");
  Check(state.ReadButtons(54) == 0, "all pollers at the same time observe release");
  Check(state.ReadButtons(55) == 0x2000, "second queued hit");
  Check(state.ReadButtons(79) == 0, "second hit releases");
  Check(state.ReadButtons(80) == 0x2000, "third queued hit");
  state.Reset();
  Check(state.ReadButtons(81) == 0, "reset clears active and pending hits");
}

void Filtering() {
  auto config = DefaultConfig();
  config.channel = 10;
  config.minimum_velocity = 20;
  State state(config);
  state.HandleMessage(NoteOn(38, 100, 1), 0);
  state.HandleMessage(NoteOn(38, 19, 10), 0);
  state.HandleMessage(NoteOn(38, 0, 10), 0);
  state.HandleMessage(NoteOn(127, 100, 10), 0);
  state.HandleMessage(0xf8, 0);
  Check(state.ReadButtons(0) == 0, "wrong channel, quiet/zero velocity, unmapped notes and clock ignored");
  state.HandleMessage(NoteOn(38, 20, 10), 1);
  Check(state.ReadButtons(1) == 0x2000, "velocity threshold is inclusive on the chosen channel");
  state.HandleMessage(0xb0 | (123 << 8), 2);
  Check(state.ReadButtons(2) == 0x2000, "All Notes Off from another channel is ignored");
  state.HandleMessage(0xb9 | (123 << 8), 3);
  Check(state.ReadButtons(3) == 0, "All Notes Off clears input on the chosen channel");
  state.HandleMessage(NoteOn(38, 100, 10), 4);
  state.HandleMessage(0xb9 | (120 << 8), 4);
  Check(state.ReadButtons(4) == 0, "All Sound Off also clears pending hits");
}

void Mapping() {
  auto config = DefaultConfig();
  const auto before = config;
  std::string error;
  for (const auto bad : {"red=128", "red=-1", "red=38,", "red=38, ", "red=38x", "nope=1", "red=38;red=40",
                         "red=38;green=38", "red", "red=38,,40", ";red=38"}) {
    Check(!ParseNotes(bad, config, error), "malformed or ambiguous map rejected");
    Check(!error.empty(), "invalid map gives a useful diagnostic");
    Check(config == before, "failed parse is transactional");
  }
  Check(ParseNotes(" red = 38,40 ; yellow= ; "
                   "start=60;back=61;up=62;down=63;left=64;right=65",
                   config, error),
        "whitespace, aliases, disabled controls and navigation accepted");
  Check(error.empty(), "successful parse clears an old error");
  State state(config);
  state.HandleMessage(NoteOn(40), 0);
  state.HandleMessage(NoteOn(60), 0);
  Check(state.ReadButtons(0) == 0x2010, "custom alias and Start emit the expected buttons");
  state.Reset();
  state.HandleMessage(NoteOn(36), 1);
  Check(state.ReadButtons(1) == 0, "custom map replaces default assignments");
  Check(state.SupportedButtons() == 0x203f, "capabilities follow configured controls");
  struct Navigation { unsigned note; uint16_t button; };
  for (const auto& navigation : {Navigation{60, 0x0010}, Navigation{61, 0x0020}, Navigation{62, 0x0001},
                                Navigation{63, 0x0002}, Navigation{64, 0x0004}, Navigation{65, 0x0008}}) {
    state.Reset();
    state.HandleMessage(NoteOn(navigation.note), 10);
    Check(state.ReadButtons(10) == navigation.button, "navigation note emits its independent Xbox button");
  }
  Config boundaries;
  Check(ParseNotes("red=0;green=127", boundaries, error), "note endpoints are valid");
  State endpoints(boundaries);
  endpoints.HandleMessage(NoteOn(0), 0);
  endpoints.HandleMessage(NoteOn(127), 0);
  Check(endpoints.ReadButtons(0) == 0x3000, "endpoint notes emit the expected colors");
}

void Backlog() {
  auto config = DefaultConfig();
  config.hold_ms = 10;
  State state(config);
  for (int hit = 0; hit < 10000; ++hit) state.HandleMessage(NoteOn(38), 0);
  int rising_edges = 0;
  uint16_t previous = 0;
  for (uint64_t time = 0; time < 250; ++time) {
    const auto buttons = state.ReadButtons(time);
    if (buttons != 0 && previous == 0) ++rising_edges;
    previous = buttons;
  }
  Check(rising_edges == 16, "noisy input has a bounded backlog of distinct hit edges");
  State expired(DefaultConfig());
  for (int hit = 0; hit < 16; ++hit) expired.HandleMessage(NoteOn(38), 0);
  expired.HandleMessage(NoteOn(36), 251);
  Check(expired.ReadButtons(251) == 0x0100, "old backlog expires while another pad still works");
  State refreshed(DefaultConfig());
  for (int hit = 0; hit < 16; ++hit) refreshed.HandleMessage(NoteOn(38), 0);
  // This must be accepted before ReadButtons clears the old queue.
  refreshed.HandleMessage(NoteOn(38), 251);
  Check(refreshed.ReadButtons(251) == 0x2000, "expired full queue cannot drop a fresh hit");
}

void InputActive() {
  State state(DefaultConfig());
  state.HandleMessage(NoteOn(38), 0);
  Check(state.ReadButtons(0) == 0x2000, "active input starts a hit");
  state.HandleMessage(NoteOn(38), 1);
  state.SetInputActive(false);
  Check(state.ReadButtons(2) == 0, "blocking input clears active and pending hits");
  state.HandleMessage(NoteOn(38), 3);
  Check(state.ReadButtons(3) == 0, "blocked input is discarded");
  state.SetInputActive(true);
  Check(state.ReadButtons(4) == 0, "unblocking cannot replay old input");
  state.HandleMessage(NoteOn(36), 5);
  Check(state.ReadButtons(5) == 0x0100, "new hits work after unblocking");
}

}  // namespace

int main(int argc, char** argv) {
  const std::string_view name = argc == 2 ? argv[1] : "";
  if (name == "buttons")
    Buttons();
  else if (name == "pulses")
    Pulses();
  else if (name == "filtering")
    Filtering();
  else if (name == "mapping")
    Mapping();
  else if (name == "backlog")
    Backlog();
  else if (name == "input_active")
    InputActive();
  else {
    std::cerr << "Unknown test case: " << name << '\n';
    return EXIT_FAILURE;
  }
  std::cout << "Passed: " << name << '\n';
}
