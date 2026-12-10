#include "sneeze_dsp.h"
#include "sneeze_model_data.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(ARDUINO_ARCH_ESP32) && !defined(SNEEZE_PORTABLE_FFT) && !defined(SNEEZE_USE_ESP_DSP)
#define SNEEZE_USE_ESP_DSP
#endif
#ifdef SNEEZE_USE_ESP_DSP
#include "dsps_fft2r.h"
#endif

namespace sneeze {
using namespace sneeze_model;
namespace {
constexpr int kWindow = kFrames * kMels;
constexpr int kA = std::max({kC0*480, kC1*480, kC2*120, kC3*30});
constexpr int kB = std::max({kC0*480, kC1*120, kC2*30, kC3*30, 2*kC3});
constexpr double kTau = 6.2831853071795864769;

void portableFft(float* data, const float* twiddle) {
  for (int i = 1, j = 0; i < kFftSize; ++i) {
    int bit = kFftSize >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      std::swap(data[2*i], data[2*j]);
      std::swap(data[2*i+1], data[2*j+1]);
    }
  }
  for (int length = 2; length <= kFftSize; length *= 2) {
    for (int start = 0; start < kFftSize; start += length) {
      for (int j = 0; j < length/2; ++j) {
        const int t = 2*j*(kFftSize/length);
        float* left = data + 2*(start+j);
        float* right = left + length;
        const float re = right[0]*twiddle[t] - right[1]*twiddle[t+1];
        const float im = right[0]*twiddle[t+1] + right[1]*twiddle[t];
        right[0] = left[0]-re;
        right[1] = left[1]-im;
        left[0] += re;
        left[1] += im;
      }
    }
  }
}

// One 3x3 filter on one channel. Padding is implicit at the image edges.
void spatial(const float* in, int h, int w, int stride, const float* kernel,
             float bias, float* out) {
  for (int y = 0; y < h; y += stride) {
    for (int x = 0; x < w; x += stride) {
      float sum = bias;
      for (int dy = std::max(-1, -y); dy <= std::min(1, h-1-y); ++dy) {
        for (int dx = std::max(-1, -x); dx <= std::min(1, w-1-x); ++dx) {
          sum += in[(y+dy)*w+x+dx] * kernel[(dy+1)*3+dx+1];
        }
      }
      *out++ = std::max(0.f, sum);
    }
  }
}

void block(float* a, float* b, int h, int w, int stride, int cin, int cout,
           const float* dw, const float* db, const float* pw, const float* pb) {
  const int plane = ((h+stride-1)/stride)*((w+stride-1)/stride);
  for (int c = 0; c < cin; ++c) {
    spatial(a+c*h*w, h, w, stride, dw+c*9, db[c], b+c*plane);
  }
  for (int o = 0; o < cout; ++o) {
    float* out = a+o*plane;
    std::fill_n(out, plane, pb[o]);
    for (int c = 0; c < cin; ++c) {
      const float weight = pw[o*cin+c];
      const float* in = b+c*plane;
      for (int i = 0; i < plane; ++i) out[i] += weight*in[i];
    }
    for (int i = 0; i < plane; ++i) out[i] = std::max(0.f, out[i]);
  }
}
}  // namespace

Params defaultParams() { return {kDefaultThreshold, kDefaultGateDb, kDefaultAbsMinDb}; }
bool practiceModel() { return kPracticeModel; }
const char* modelId() { return kModelId; }

size_t Detector::arenaFloatsNeeded() {
  // The S3 FFT loads each real/imaginary pair together. A caller may hand
  // us a merely float-aligned arena, so reserve one float for 8-byte alignment.
  return 1 + 2*kHop + 4*kFftSize + 2*kWindow + kA + kB;
}

bool Detector::begin(float* arena, size_t count) {
  if (!arena || count < arenaFloatsNeeded()) return false;
  audio_ = arena;
  hann_ = audio_ + 2*kHop;
  fft_ = hann_ + kFftSize;
  if (reinterpret_cast<uintptr_t>(fft_) % 8 != 0) ++fft_;
  twiddle_ = fft_ + 2*kFftSize;
  logs_ = twiddle_ + kFftSize;
  features_ = logs_ + kWindow;
  a_ = features_ + kWindow;
  b_ = a_ + kA;
  for (int n = 0; n < kFftSize; ++n) {
    hann_[n] = 0.5 - 0.5*std::cos(kTau*n/kFftSize);
    if (n < kFftSize/2) {
      twiddle_[2*n] = std::cos(-kTau*n/kFftSize);
      twiddle_[2*n+1] = std::sin(-kTau*n/kFftSize);
    }
  }
  useDsp_ = false;
#ifdef SNEEZE_USE_ESP_DSP
  useDsp_ = dsps_fft2r_init_fc32(nullptr, kFftSize) == ESP_OK;
#endif
  reset();
  return true;
}

void Detector::reset() {
  primed_ = false;
  previousBlockMuted_ = false;
  previousX_ = previousY_ = energy_ = floor_ = 0;
  frame_ = -1;
  lastMuted_ = -kFrames;
  row_ = cooldown_ = streak_ = 0;
  std::fill_n(energies_, 30, 0.f);
}

void Detector::analyzeFrame() {
  float sum = 0;
  for (int n = 0; n < kFftSize; ++n) {
    const float y = audio_[n];
    sum += y*y;
    fft_[2*n] = y*hann_[n];
    fft_[2*n+1] = 0;
  }
  energy_ = 10.f*std::log10(sum/kFftSize + 1e-12f);
#ifdef SNEEZE_USE_ESP_DSP
  if (useDsp_) {
    dsps_fft2r_fc32(fft_, kFftSize);
    dsps_bit_rev_fc32(fft_, kFftSize);
  } else
#endif
  {
    portableFft(fft_, twiddle_);
  }
  for (int k = 0; k <= kFftSize/2; ++k) {
    fft_[k] = fft_[2*k]*fft_[2*k] + fft_[2*k+1]*fft_[2*k+1];
  }
  for (int m = 0; m < kMels; ++m) {
    float mel = 0;
    for (int k = 0; k < kMelCount[m]; ++k) {
      mel += kMelWeights[kMelOffset[m]+k]*fft_[kMelStart[m]+k];
    }
    logs_[row_*kMels+m] = std::log(mel + kLogEps);
  }
  row_ = (row_+1) % kFrames;
}

const float* Detector::normalizedWindow() {
  double sum = 0;
  for (int i = 0; i < kWindow; ++i) sum += logs_[i];
  const float mean = sum/kWindow;
  float variance = 0;
  for (int i = 0; i < kWindow; ++i) {
    const float centered = logs_[(row_*kMels+i) % kWindow] - mean;
    features_[i] = centered;
    variance += centered*centered;
  }
  const float scale = 1.f/std::max(kNormStdFloor, std::sqrt(variance/kWindow));
  for (int i = 0; i < kWindow; ++i) {
    features_[i] = std::clamp(features_[i]*scale, -kNormClamp, kNormClamp);
  }
  return features_;
}

void Detector::runNetwork(const float* features, float* probs) {
  for (int c = 0; c < kC0; ++c) {
    spatial(features, kFrames, kMels, 2, kConv0W+9*c, kConv0B[c], a_+480*c);
  }
  block(a_, b_, 24, 20, 1, kC0, kC1, kB1DwW, kB1DwB, kB1PwW, kB1PwB);
  block(a_, b_, 24, 20, 2, kC1, kC2, kB2DwW, kB2DwB, kB2PwW, kB2PwB);
  block(a_, b_, 12, 10, 2, kC2, kC3, kB3DwW, kB3DwB, kB3PwW, kB3PwB);
  block(a_, b_, 6, 5, 1, kC3, kC3, kB4DwW, kB4DwB, kB4PwW, kB4PwB);
  for (int c = 0; c < kC3; ++c) {
    float sum = 0;
    const float* plane = a_+30*c;
    for (int i = 0; i < 30; ++i) sum += plane[i];
    b_[c] = sum/30;
    b_[kC3+c] = *std::max_element(plane, plane+30);
  }
  for (int c = 0; c < kClasses; ++c) {
    float logit = kFcB[c];
    for (int i = 0; i < 2*kC3; ++i) logit += b_[i]*kFcW[c*2*kC3+i];
    probs[c] = logit;
  }
  const float largest = *std::max_element(probs, probs+kClasses);
  float sum = 0;
  for (int c = 0; c < kClasses; ++c) sum += (probs[c] = std::exp(probs[c]-largest));
  for (int c = 0; c < kClasses; ++c) probs[c] /= sum;
}

bool Detector::pushBlock(const int16_t* samples, bool muted, bool enabled, Evaluation* out) {
  *out = {};
  if (!audio_) return false;  // begin() has not succeeded
  const bool frameMuted = previousBlockMuted_ || muted;
  previousBlockMuted_ = muted;
  for (int i = 0; i < kHop; ++i) {
    const float x = samples[i]/32768.f;
    previousY_ = (x-previousX_) + kDcAlpha*previousY_;
    previousX_ = x;
    audio_[kHop+i] = previousY_;
  }
  if (primed_) analyzeFrame();
  std::memcpy(audio_, audio_+kHop, kHop*sizeof(float));
  if (!primed_) {
    primed_ = true;
    return false;
  }

  ++frame_;
  floor_ = frame_ == 0 || energy_ < floor_ ? energy_ : floor_+0.02f;
  energies_[frame_%30] = energy_;
  if (frameMuted) lastMuted_ = frame_;
  const bool cooling = cooldown_ > 0;
  if (cooling && !frameMuted) --cooldown_;
  if (frame_ < kFrames-1 || (frame_-kFrames+1)%10 != 0) return false;
  out->gateOpen = *std::max_element(energies_, energies_+30) >=
                  std::max(floor_+params_.gateDb, params_.absMinDb);
  if (enabled && frame_-lastMuted_ >= kFrames && !cooling && out->gateOpen) {
    const float* features = normalizedWindow();
    const int64_t start = clock_ ? clock_() : 0;
    runNetwork(features, out->probs);
    if (clock_) networkUs_ = clock_()-start;
    out->evaluated = true;
    streak_ = out->probs[kSneezeClass] >= params_.threshold ? streak_+1 : 0;
    if (streak_ == 2) {
      out->trigger = true;
      streak_ = 0;
      cooldown_ = 300;
    }
  } else {
    streak_ = 0;
  }
  return true;
}

bool selfTest(float* arena, size_t count, float* featureError, float* probError) {
  Detector test;
  *featureError = *probError = INFINITY;
  if (!test.begin(arena, count)) return false;
  test.setParams({0, -200, -200});
  Evaluation eval{};
  int16_t block320[kHop]{};
  for (int i = 0; i < kGoldenSamples; i += kHop) {
    const int count = std::min(kHop, kGoldenSamples-i);
    std::copy_n(kGoldenAudio+i, count, block320);
    // The final frame only uses the first 192 samples of its completing block.
    std::fill(block320+count, block320+kHop, 0);
    test.pushBlock(block320, false, true, &eval);
  }
  if (!eval.evaluated) return false;
  const float* z = test.normalizedWindow();
  *featureError = *probError = 0;
  for (int i = 0; i < kWindow; ++i) {
    const float delta = std::abs(z[i]-kGoldenFeatures[i]);
    if (!std::isfinite(delta)) return false;
    *featureError = std::max(*featureError, delta);
  }
  for (int i = 0; i < kClasses; ++i) {
    const float delta = std::abs(eval.probs[i]-kGoldenProbs[i]);
    if (!std::isfinite(delta)) return false;
    *probError = std::max(*probError, delta);
  }
  return *featureError <= 1e-3f && *probError <= 1e-3f;
}
}  // namespace sneeze
