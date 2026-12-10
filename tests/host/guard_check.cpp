// A detector that never received an arena must refuse work instead of crashing.
#include <cstdio>

#include "sneeze_dsp.h"

int main() {
  sneeze::Detector detector;
  sneeze::Evaluation eval{};
  int16_t block[320]{};
  for (int i = 0; i < 100; ++i) {
    if (detector.pushBlock(block, false, true, &eval) || eval.evaluated || eval.trigger) {
      std::puts("FAIL: detector ran without an arena");
      return 1;
    }
  }
  float arena[8];
  if (detector.begin(arena, 8) || detector.pushBlock(block, false, true, &eval)) {
    std::puts("FAIL: detector accepted an undersized arena");
    return 1;
  }
  std::puts("PASS");
  return 0;
}
