#include "sneeze_dsp.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Bytes = std::vector<unsigned char>;
uint32_t little(const Bytes& bytes, size_t at, unsigned width) {
  uint32_t result = 0;
  for (unsigned i = 0; i < width; ++i) result |= uint32_t(bytes.at(at+i)) << (8*i);
  return result;
}

std::vector<int16_t> readWave(const char* path) {
  std::ifstream wav(path, std::ios::binary);
  Bytes bytes(std::istreambuf_iterator<char>(wav), {});
  auto tag = [&](size_t at, const char* name) {
    return bytes.size() >= at+4 && std::equal(name, name+4, bytes.begin()+at);
  };
  if (!tag(0, "RIFF") || !tag(8, "WAVE")) throw std::runtime_error("Expected a RIFF WAV.");
  bool formatOk = false;
  for (size_t p = 12; p+8 <= bytes.size();) {
    const size_t n = little(bytes, p+4, 4), data = p+8;
    if (n > bytes.size()-data) throw std::runtime_error("Truncated WAV chunk.");
    if (tag(p, "fmt ") && n >= 16) {
      formatOk = little(bytes,data,2)==1 && little(bytes,data+2,2)==1 &&
                 little(bytes,data+4,4)==16000 && little(bytes,data+14,2)==16;
    }
    if (tag(p, "data") && formatOk) {
      if (n%640) throw std::runtime_error("Expected whole 320-sample blocks.");
      std::vector<int16_t> samples(n/2);
      for (size_t i = 0; i < samples.size(); ++i) samples[i] = little(bytes,data+2*i,2);
      return samples;
    }
    p = data+n+(n%2);
  }
  throw std::runtime_error("Expected mono 16 kHz PCM16 WAV data.");
}

template<class T> void array(std::ostream& out, const T* data, size_t count) {
  out << '[';
  for (size_t i = 0; i < count; ++i) {
    if (i) out << ',';
    out << data[i];
  }
  out << ']';
}

int64_t micros() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
}  // namespace

int main(int argc, char** argv) try {
  if (argc != 2) throw std::runtime_error("Usage: sneeze_host WAV | --selftest");
  std::vector<float> arena(sneeze::Detector::arenaFloatsNeeded());
  std::cout << std::setprecision(9) << std::boolalpha;
  if (std::string(argv[1]) == "--selftest") {
    float z, p;
    bool ok = sneeze::selfTest(arena.data(), arena.size(), &z, &p);
    std::cout << "{\"pass\":" << ok << ",\"maxFeatureError\":" << z
              << ",\"maxProbError\":" << p << ",\"arenaFloats\":" << arena.size() << "}\n";
    return ok ? 0 : 1;
  }
  auto samples = readWave(argv[1]);
  sneeze::Detector detector;
  if (!detector.begin(arena.data(), arena.size())) throw std::runtime_error("Arena too small.");
  detector.setClock(micros);
  std::vector<float> energies;
  std::vector<int> triggers;
  int runs = 0;
  int64_t timeUs = 0;
  const auto name = std::filesystem::path(argv[1]).filename().string();
  std::cout << "{\"model_id\":" << std::quoted(sneeze::modelId())
            << ",\"threshold\":" << sneeze::defaultParams().threshold << ",\"clips\":[{\"file\":"
            << std::quoted(name) << ",\"evaluations\":[";
  bool first = true;
  for (size_t i = 0; i < samples.size(); i += 320) {
    sneeze::Evaluation event{};
    const bool due = detector.pushBlock(samples.data()+i, false, true, &event);
    if (i) energies.push_back(detector.lastFrameEnergyDb());
    if (!due) continue;
    const int frame = static_cast<int>(i/320)-1;
    if (event.trigger) triggers.push_back(frame);
    if (!first) std::cout << ',';
    first = false;
    std::cout << "{\"frame\":" << frame << ",\"gateOpen\":" << event.gateOpen
              << ",\"evaluated\":" << event.evaluated << ",\"z\":";
    array(std::cout, detector.normalizedWindow(), 48*40);
    std::cout << ",\"p\":";
    if (event.evaluated) {
      array(std::cout, event.probs, 6);
      ++runs;
      timeUs += detector.lastNetworkUs();
    } else std::cout << "null";
    std::cout << '}';
  }
  std::cout << "],\"E\":";
  array(std::cout, energies.data(), energies.size());
  std::cout << ",\"trigger_frames\":";
  array(std::cout, triggers.data(), triggers.size());
  std::cout << "}],\"networkRuns\":" << runs << ",\"networkUs\":" << timeUs << "}\n";
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
