// Read one "sequence muted enabled" row per received block of silence.
#include "sneeze_dsp.h"

#include <iostream>
#include <vector>

int main() {
  sneeze::Detector detector;
  std::vector<float> arena(detector.arenaFloatsNeeded());
  if (!detector.begin(arena.data(), arena.size())) return 1;
  detector.setParams({0, -200, -200});
  sneeze::BlockSequence sequence;
  int16_t silence[320]{};
  uint32_t number;
  bool muted, enabled;
  std::cout << std::boolalpha;
  while (std::cin >> number >> muted >> enabled) {
    const bool gap = sequence.gapBefore(number);
    sneeze::Evaluation eval{};
    const bool due = detector.pushBlock(silence, muted || gap, enabled, &eval);
    std::cout << "{\"due\":" << due << ",\"evaluated\":" << eval.evaluated
              << ",\"trigger\":" << eval.trigger
              << ",\"cooldown\":" << detector.cooldownFramesLeft() << "}\n";
  }
  return std::cin.eof() ? 0 : 1;
}
