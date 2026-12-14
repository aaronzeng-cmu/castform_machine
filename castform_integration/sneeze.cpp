#include "sneeze.h"
#if CF_WITH_SNEEZE
#include "audio.h"
#include "sneeze_dsp.h"
#include <Preferences.h>
#include <atomic>
#include <cmath>
#include <esp_heap_caps.h>
#include <esp_timer.h>

namespace {
bool validThreshold(float value) { return value >= 0.30f && value <= 0.99f; }

constexpr size_t hop = 320;
struct Block { int16_t samples[hop]; uint32_t sequence; bool muted; };
enum class Event { Watch, Reply, Busy, SelfTestPass, SelfTestFail };
struct Message {
  Event kind;
  float energy, sneeze, cough, speech, threshold;
  float featureError, probabilityError;
};
struct Stats {
  uint32_t replies = 0;
  int64_t lastReplyUs = 0, totalUs = 0, maxUs = 0;
  uint32_t runs = 0;
  float score = 0;
};

QueueHandle_t blocks, messages;
portMUX_TYPE paramsLock = portMUX_INITIALIZER_UNLOCKED;
portMUX_TYPE statsLock = portMUX_INITIALIZER_UNLOCKED;
Stats stats;
Preferences prefs;
bool storeReady;
sneeze::Detector detector;
sneeze::Params params = sneeze::defaultParams();  // loop task owns settings
std::atomic<bool> enabled{true}, watching{false}, micFailed{false};
std::atomic<bool> selfTestRequested{false};
std::atomic<uint32_t> dropped{0}, captureSamples{0};
float* arena;
const char* arenaKind = "internal";
const char* failure = "mic";
float featureError, probabilityError;
uint8_t volume = 6;
bool ready() { return !*failure && !micFailed.load(); }

const char* unavailable() {
  if (micFailed || !strcmp(failure, "mic"))
    return "Sneeze helper unavailable: the microphone did not start. Check the J9 microphone cable, then restart.";
  if (!strcmp(failure, "memory"))
    return "Sneeze helper unavailable: not enough memory. Report this; the rest of Castform still works.";
  return "Sneeze helper unavailable: self-test failed. Rebuild and upload the firmware.";
}

String listening() {
  return "Sneeze helper: listening (threshold " + String(params.threshold, 2) +
         ", volume " + String(volume) + ").";
}

void readerTask(void*) {
  Block block;
  uint32_t sequence = 0;
  for (;;) {
    const bool mutedAtStart = micMuted();
    if (!readMicBlock(block.samples, hop)) {
      micFailed.store(true);
      vTaskDelete(nullptr);
      return;
    }
    block.sequence = sequence++;
    block.muted = micMuted() || mutedAtStart;
    if (xQueueSend(blocks, &block, 0) != pdTRUE) dropped.fetch_add(hop);
  }
}

bool captureHostConnected() {
#if ARDUINO_USB_MODE
  return Serial.isConnected();
#else
  return true;
#endif
}

void streamCapture(uint32_t target) {
  const uint32_t before = dropped.load();
  uint32_t bytes = 0;
  Block block;
  xQueueReset(blocks);
  if (!captureHostConnected()) return;
  Serial.printf("CAPTURE-BEGIN rate=16000 bits=16 channels=1 samples=%lu\n", (unsigned long)target);
  while (bytes < target*2 && !micFailed) {
    if (!captureHostConnected()) return;
    if (Serial.available()) {
      while (Serial.available()) Serial.read();
      break;
    }
    if (xQueueReceive(blocks, &block, pdMS_TO_TICKS(25)) != pdTRUE) continue;
    const auto* raw = reinterpret_cast<const uint8_t*>(block.samples);
    size_t offset = 0;
    while (offset < sizeof(block.samples)) {
      if (!captureHostConnected()) return;
      const size_t count = Serial.write(raw+offset, sizeof(block.samples)-offset);
      if (!count) break;
      bytes += count;
      offset += count;
    }
    if (offset < sizeof(block.samples)) break;
  }
  if (!captureHostConnected()) return;
  Serial.printf("\nCAPTURE-END dropped=%lu sent=%lu\n", (unsigned long)(dropped.load()-before),
                (unsigned long)(bytes/2));
}

bool testModel(float& z, float& p) {
  return sneeze::selfTest(arena, sneeze::Detector::arenaFloatsNeeded(), &z, &p);
}

String selfTestFailure(float z, float p) {
  return "Self-test FAIL: feature error " + String(z, 6) + ", probability error " +
         String(p, 6) + ". Rebuild and upload the firmware.";
}

void detectorTask(void*) {
  uint32_t reportedDrops = 0, lastWarning = 0;
  sneeze::BlockSequence sequence;
  bool modelHealthy = true;
  for (;;) {
    const uint32_t target = captureSamples.load();
    if (target) {
      streamCapture(target);
      detector.reset();
      sequence.reset();
      captureSamples.store(0);
      continue;
    }
    // Only this task posts messages. Secure room for the result before consuming the request.
    if (selfTestRequested && uxQueueSpacesAvailable(messages)) {
      selfTestRequested.store(false);
      Message result{};
      const bool ok = testModel(result.featureError, result.probabilityError);
      if (!ok) modelHealthy = false;  // Stop inference even before loop() receives the failure.
      result.kind = ok ? Event::SelfTestPass : Event::SelfTestFail;
      detector.reset();
      sequence.reset();
      xQueueSend(messages, &result, 0);
      continue;
    }
    Block block;
    if (xQueueReceive(blocks, &block, pdMS_TO_TICKS(50)) != pdTRUE) continue;
    sneeze::Evaluation eval{};
    const bool gap = sequence.gapBefore(block.sequence);
    portENTER_CRITICAL(&paramsLock);
    auto settings = params;
    portEXIT_CRITICAL(&paramsLock);
    detector.setParams(settings);
    detector.pushBlock(block.samples, block.muted || gap, modelHealthy && enabled.load(), &eval);
    if (eval.evaluated) {
      Message msg{Event::Watch, detector.lastFrameEnergyDb(), eval.probs[0],
                  eval.probs[1], eval.probs[3], settings.threshold};
      const bool replied = eval.trigger && enabled && !sneeze::practiceModel() && playBlessYou();
      const int64_t elapsed = detector.lastNetworkUs();
      const int64_t now = esp_timer_get_time();
      portENTER_CRITICAL(&statsLock);
      stats.score = msg.sneeze;
      stats.totalUs += elapsed;
      ++stats.runs;
      if (elapsed > stats.maxUs) stats.maxUs = elapsed;
      if (replied) {
        ++stats.replies;
        stats.lastReplyUs = now;
      }
      portEXIT_CRITICAL(&statsLock);
      if (replied) {
        Message reply = msg;
        reply.kind = Event::Reply;
        xQueueSend(messages, &reply, 0);
      }
      if (watching) xQueueSend(messages, &msg, 0);
    }
    const uint32_t lost = dropped.load(), now = millis();
    if (lost != reportedDrops && (!reportedDrops || now-lastWarning >= 60000)) {
      Message busy{Event::Busy};
      if (xQueueSend(messages, &busy, 0) == pdTRUE) {
        reportedDrops = lost;
        lastWarning = now;
      }
    }
  }
}

Stats snapshot() {
  portENTER_CRITICAL(&statsLock);
  Stats copy = stats;
  portEXIT_CRITICAL(&statsLock);
  return copy;
}

int64_t replyAge(const Stats& s) {
  return s.replies ? (esp_timer_get_time()-s.lastReplyUs)/1000000 : -1;
}

void loadSettings() {
  storeReady = prefs.begin("cf-sneeze", false);
  if (storeReady) {
    float t = prefs.getFloat("thr", params.threshold);
    if (validThreshold(t)) params.threshold = t;
    float gate = prefs.getFloat("gate", params.gateDb);
    if (std::isfinite(gate) && gate >= 0) params.gateDb = gate;
    float minimum = prefs.getFloat("absmin", params.absMinDb);
    if (std::isfinite(minimum) && minimum <= 0) params.absMinDb = minimum;
    uint8_t v = prefs.getUChar("vol", volume);
    if (v >= 1 && v <= 10) volume = v;
  }
  setBlessVolume(volume);
}

void allocateArena() {
  constexpr auto caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  const size_t bytes = sneeze::Detector::arenaFloatsNeeded()*sizeof(float);
  if (heap_caps_get_free_size(caps) >= bytes + 100*1024) {
    arena = static_cast<float*>(heap_caps_malloc(bytes, caps));
    if (arena && heap_caps_get_free_size(caps) < 100*1024) {
      heap_caps_free(arena);
      arena = nullptr;
    }
  }
  if (!arena) {
    arenaKind = "psram";
    arena = static_cast<float*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
}

bool startTasks() {
  blocks = xQueueCreate(16, sizeof(Block));
  messages = xQueueCreate(12, sizeof(Message));
  allocateArena();
  if (!arena || !blocks || !messages) return false;
  if (!testModel(featureError, probabilityError)) {
    failure = "selftest";
    return false;
  }
  if (!detector.begin(arena, sneeze::Detector::arenaFloatsNeeded())) return false;
  detector.setClock(esp_timer_get_time);
  TaskHandle_t worker = nullptr;
  if (xTaskCreatePinnedToCore(detectorTask, "sneeze-detect", 8192, nullptr, 2, &worker, 0) != pdPASS)
    return false;
  if (xTaskCreatePinnedToCore(readerTask, "sneeze-mic", 4096, nullptr, 4, nullptr, 0) != pdPASS) {
    vTaskDelete(worker);
    return false;
  }
  return true;
}

bool wholeNumber(const String& text, int limit, int& number) {
  number = 0;
  for (size_t i = 0; i < text.length(); ++i) {
    if (text[i] < '0' || text[i] > '9') return false;
    number = number*10 + text[i]-'0';
    if (number > limit) return false;
  }
  return number > 0;
}
}  // namespace

void beginSneeze() {
  loadSettings();
  if (audioBusReady()) {
    failure = "memory";
    if (startTasks()) {
      failure = "";
    } else {
      if (blocks) vQueueDelete(blocks);
      if (messages) vQueueDelete(messages);
      heap_caps_free(arena);
      blocks = messages = nullptr;
      arena = nullptr;
    }
  }
  if (!ready()) {
    Serial.println(unavailable());
    return;
  }
  Serial.println(listening());
  if (sneeze::practiceModel())
    Serial.println("Sneeze helper: practice model installed, so it will not reply on its own. Microphone and speaker tests work. Install a trained model to start replying.");
}

bool sneezeCapturing() { return captureSamples.load() != 0; }

void pollSneeze(uint32_t /*now*/) {
  if (sneezeCapturing()) return;
  static bool reportedMic = false;
  if (micFailed && !reportedMic) {
    reportedMic = true;
    Serial.println(unavailable());
  }
  Message msg;
  while (messages && xQueueReceive(messages, &msg, 0) == pdTRUE) {
    if (msg.kind == Event::SelfTestFail) {
      enabled.store(false);
      failure = "selftest";
      Serial.println(selfTestFailure(msg.featureError, msg.probabilityError));
    } else if (msg.kind == Event::SelfTestPass) {
      Serial.println(String("Self-test PASS (model ") + sneeze::modelId() + ").");
    } else if (msg.kind == Event::Busy) {
      Serial.println("Sneeze helper skipped a moment of sound because the board was busy. One now and then is harmless; if it repeats every minute, report it.");
    } else if (msg.kind == Event::Reply) {
      Serial.printf("Bless you! (sneeze score %.2f)\n", msg.sneeze);
    } else if (watching) {
      if (sneeze::practiceModel())
        Serial.printf("Heard (%.0f dBFS) — practice model, scores not meaningful\n", msg.energy);
      else
        Serial.printf("Heard (%.0f dBFS): sneeze %.2f · cough %.2f · speech %.2f — %s\n",
                      msg.energy, msg.sneeze, msg.cough, msg.speech,
                      msg.sneeze >= msg.threshold ? "sneeze!" : "not a sneeze");
    }
  }
}

void addSneezeStatus(JsonObject status) {
  const auto s = snapshot();
  status["enabled"] = enabled.load();
  status["ready"] = ready();
  status["reason"] = micFailed ? "mic" : failure;
  status["practiceModel"] = sneeze::practiceModel();
  status["threshold"] = params.threshold;
  status["defaultThreshold"] = sneeze::defaultParams().threshold;
  status["gateDb"] = params.gateDb;
  status["absMinDb"] = params.absMinDb;
  status["volume"] = volume;
  status["replies"] = s.replies;
  status["lastScore"] = s.score;
  status["lastReplySecondsAgo"] = replyAge(s);
  status["inferMsAvg"] = s.runs ? s.totalUs/(1000.0*s.runs) : 0;
  status["inferMsMax"] = s.maxUs/1000.0;
  status["droppedSamples"] = dropped.load();
  status["arena"] = arenaKind;
  status["internalHeapFree"] = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  status["modelId"] = sneeze::modelId();
  status["clipSource"] = blessClipSource();
}

const char* sneezeCommand(const String& verb, const String& first, const String& second,
                          String& reply) {
  constexpr const char* bad = "Command unavailable in this profile.";
  constexpr const char* saveError = "Could not save the sneeze settings.";
  if (verb == "capture" || verb == "capture-stream") {
    if (config::full) return bad;
    if (verb == "capture") {
      reply = "To record sound, close Serial Monitor and run: python3 scripts/capture_audio.py <port>";
    } else {
      int seconds;
      if (!wholeNumber(first, 1200, seconds) || !second.isEmpty()) return "Use 1 to 1200 seconds.";
      if (!ready()) return unavailable();
      captureSamples.store(seconds*16000);
    }
    return nullptr;
  }
  if (verb == "bless") {
    if (!first.isEmpty() || !second.isEmpty()) return bad;
    if (!playBlessYou()) return "Speaker busy, try again in a moment.";
    reply = "Playing \"Bless you!\" (volume " + String(volume) + ").";
    return nullptr;
  }
  if (verb != "sneeze" && (!first.isEmpty() || !second.isEmpty())) return bad;
  const String action = verb == "sneeze-on" ? "on" : verb == "sneeze-off" ? "off" : first;
  if (action.isEmpty()) {
    if (!ready()) return unavailable();
    auto s = snapshot();
    const char* state = !enabled ? "paused until restart" :
                        sneeze::practiceModel() ? "practice model, replies off" : "listening";
    reply = String("Sneeze helper: ") + state + " · threshold " + String(params.threshold, 2) +
            " · volume " + String(volume) + " · " + String(s.replies) +
            (s.replies == 1 ? " reply" : " replies") + " since start";
    if (s.replies) {
      auto age = replyAge(s);
      reply += " · last " + String(long(age < 60 ? age : age/60)) + (age < 60 ? " sec ago" : " min ago");
    }
  } else if ((action == "on" || action == "off") && second.isEmpty()) {
    if (!ready()) return unavailable();
    enabled.store(action == "on");
    reply = enabled ? listening() : String("Sneeze helper paused until the next restart. Send \"sneeze on\" to resume.");
  } else if (action == "watch" && (second == "on" || second == "off")) {
    if (!ready()) return unavailable();
    watching.store(second == "on");
    reply = watching ? "Watching loud sounds (threshold " + String(params.threshold, 2) +
                       "). Send \"sneeze watch off\" to stop." : String("Stopped watching.");
  } else if (action == "threshold") {
    if (second.isEmpty()) {
      reply = "Threshold " + String(params.threshold, 2) + " (default " +
              String(sneeze::defaultParams().threshold, 2) + ").";
    } else {
      char* end;
      float t = strtof(second.c_str(), &end);
      if (*end || !validThreshold(t))
        return "Use a number from 0.30 to 0.99, for example: sneeze threshold 0.85";
      if (!storeReady || prefs.putFloat("thr", t) != sizeof(t)) return saveError;
      portENTER_CRITICAL(&paramsLock);
      params.threshold = t;
      portEXIT_CRITICAL(&paramsLock);
      reply = "Threshold " + String(t, 2) + " saved. Higher means pickier, lower means more eager.";
    }
  } else if (action == "volume") {
    int v;
    if (!wholeNumber(second, 10, v))
      return "Use a whole number from 1 to 10, for example: sneeze volume 6";
    if (!storeReady || prefs.putUChar("vol", v) != 1) return saveError;
    setBlessVolume(volume = v);
    reply = "Volume " + String(volume) + " saved.";
  } else if (action == "defaults" && second.isEmpty()) {
    auto d = sneeze::defaultParams();
    if (!storeReady || prefs.putFloat("thr", d.threshold) != sizeof(float) ||
        prefs.putFloat("gate", d.gateDb) != sizeof(float) ||
        prefs.putFloat("absmin", d.absMinDb) != sizeof(float) || prefs.putUChar("vol", 6) != 1)
      return saveError;
    portENTER_CRITICAL(&paramsLock);
    params = d;
    portEXIT_CRITICAL(&paramsLock);
    setBlessVolume(volume = 6);
    reply = "Sneeze threshold reset to " + String(d.threshold, 2) +
            " and volume to 6. Servo and weather settings are unchanged.";
  } else if (action == "selftest" && second.isEmpty()) {
    if (arena) {
      selfTestRequested.store(true);
      reply = "Running self-test...";
    } else if (strcmp(failure, "selftest")) {
      return unavailable();
    } else {
      reply = selfTestFailure(featureError, probabilityError);
    }
  } else return bad;
  return nullptr;
}
#endif
