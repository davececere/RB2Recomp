#include <cstdlib>
#include <iostream>

#include "midi_drums_state.h"
using namespace rb2::midi;
static void Check(bool ok, const char* what) {
  if (!ok) {
    std::cerr << "FAIL: " << what << '\n';
    std::exit(1);
  }
}
static uint32_t Note(int note, int velocity = 100, int channel = 0) {
  return (0x90 | channel) | (note << 8) | (velocity << 16);
}
int main() {
  auto config = DefaultConfig();
  State s(config);
  s.Message(Note(38));
  s.Message(Note(36));
  Check(s.Read(0) == (kButtons[Red] | kButtons[Kick]),
        "simultaneous snare and kick");
  s.Message(0x80 | (38 << 8));
  Check(s.Read(10) == (kButtons[Red] | kButtons[Kick]),
        "Note Off does not truncate percussion pulse");
  Check(s.Read(24) == 0, "notes release without Note Off");
  s.Message(Note(38, 0));
  s.Message(Note(127));
  s.Message(0xf8);
  Check(s.Read(25) == 0, "zero velocity, unknown note and MIDI clock ignored");
  s.Message(Note(38), 30);
  s.Message(Note(38), 30);
  s.Message(Note(38), 30);
  Check(s.Read(30) == kButtons[Red], "first queued hit");
  Check(s.Read(54) == 0, "release between rapid repeated hits");
  Check(s.Read(54) == 0, "multiple pollers must observe release");
  Check(s.Read(55) == kButtons[Red], "second queued hit");
  Check(s.Read(79) == 0 && s.Read(80) == kButtons[Red], "third hit retained");
  s.Message(0xb0 | (123 << 8));
  Check(s.Read(81) == 0, "All Notes Off clears active and queued hits");
  config.channel = 10;
  config.minimum_velocity = 20;
  State filtered(config);
  filtered.Message(Note(38, 100, 0));
  filtered.Message(Note(38, 19, 9));
  Check(filtered.Read(0) == 0, "channel and velocity filtering");
  filtered.Message(Note(38, 20, 9));
  Check(filtered.Read(1) == kButtons[Red],
        "threshold velocity accepted on channel 10");
  std::string error;
  auto before = config.notes;
  Check(!ParseNotes("red=38;green=38", config, error),
        "duplicate note rejected");
  Check(config.notes == before, "invalid map leaves current mapping intact");
  for (auto bad : {"red=128", "red=-1", "red=38,", "red=38, ", "red=38x",
                   "nope=1", "red=38;red=40", "red"})
    Check(!ParseNotes(bad, config, error), "malformed map rejected");
  Check(ParseNotes("red=38,40;yellow=;start=60;back=61", config, error),
        "custom aliases and navigation");
  State custom(config);
  custom.Message(Note(40, 100, 9));
  custom.Message(Note(60, 100, 9));
  Check(custom.Read(0) == (kButtons[Red] | kButtons[Start]),
        "custom map emits drum and Start");
  custom.Reset();
  Check(custom.Read(1) == 0, "reset flushes input");
  auto fast = DefaultConfig();
  fast.hold_ms = 10;
  State bounded(fast);
  for (int i = 0; i < 10000; ++i) bounded.Message(Note(38));
  int hits = 0;
  for (uint64_t time = 0; time < 250; time += 5)
    if (bounded.Read(time)) ++hits;
  Check(hits == 32, "noisy device cannot create unbounded queued input");
  State stale(DefaultConfig());
  stale.Message(Note(38), 0);
  Check(stale.Read(251) == 0,
        "old hits expire instead of playing after a pause");
  stale.Message(Note(38), 252);
  Check(stale.Read(252) == kButtons[Red], "new hits work after expiration");
  std::cout << "MIDI state tests passed\n";
}
