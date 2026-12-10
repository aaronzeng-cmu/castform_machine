#pragma once
#include <stddef.h>
#include <stdint.h>
#include <optional>

namespace sneeze {
class BlockSequence {
 public:
  bool gapBefore(uint32_t sequence) {
    const bool gap = expected_ && sequence != *expected_;
    expected_ = sequence + 1u;
    return gap;
  }
  void reset() { expected_.reset(); }

 private:
  std::optional<uint32_t> expected_;
};

struct Params { float threshold, gateDb, absMinDb; };
Params defaultParams();
const char* modelId();
bool practiceModel();

struct Evaluation {
  bool evaluated, gateOpen;
  float probs[6];
  bool trigger;
};

class Detector {
 public:
  bool begin(float* arena, size_t arenaFloats);
  static size_t arenaFloatsNeeded();
  void reset();
  void setParams(const Params& params) { params_ = params; }
  bool pushBlock(const int16_t* block320, bool muted, bool enabled, Evaluation* out);
  float lastFrameEnergyDb() const { return energy_; }
  float noiseFloorDb() const { return floor_; }
  int cooldownFramesLeft() const { return cooldown_; }

  // Diagnostics use the same window and network as the device.
  const float* normalizedWindow();
  void setClock(int64_t (*microseconds)()) { clock_ = microseconds; }
  int64_t lastNetworkUs() const { return networkUs_; }

 private:
  void analyzeFrame();
  void runNetwork(const float* features, float* probs);
  Params params_ = defaultParams();
  // Null until begin() succeeds; pushBlock() refuses to run without an arena.
  float *audio_ = nullptr, *hann_ = nullptr, *fft_ = nullptr, *twiddle_ = nullptr, *logs_ = nullptr,
        *features_ = nullptr, *a_ = nullptr, *b_ = nullptr;
  float previousX_, previousY_, energy_, floor_, energies_[30];
  int64_t frame_, lastMuted_;
  int row_, cooldown_, streak_;
  bool primed_, previousBlockMuted_, useDsp_;
  int64_t (*clock_)() = nullptr;
  int64_t networkUs_ = 0;
};
bool selfTest(float* arena, size_t arenaFloats, float* maxFeatureError, float* maxProbError);
}  // namespace sneeze
