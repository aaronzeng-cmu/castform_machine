#include "audio.h"

#include <ESP_I2S.h>
#include <atomic>
#include <cmath>

#if CF_WITH_VOICE
#include <ESP_SR.h>
#include <esp_partition.h>
#endif

namespace {
constexpr uint32_t kSampleRate = 16000;
I2SClass audioBus;
QueueHandle_t chimeQueue = nullptr;
std::atomic<bool> audioPlaying{false};
std::atomic<bool> motionMute{false};
std::atomic<VoiceCommand> voiceCommand{VoiceCommand::None};
std::atomic<unsigned> micPeak{0};

bool voiceMuted() {
  return audioPlaying.load() || motionMute.load();
}

bool writeTone(float frequency, unsigned durationMs) {
  constexpr size_t kFrames = 64;
  constexpr float kTwoPi = 6.2831853f;
  constexpr int kAttackFrames = 160;
  constexpr float kAmplitude = 2400.0f;
  const int total = durationMs * kSampleRate / 1000;
  const float phaseStep = kTwoPi * frequency / kSampleRate;
  int32_t samples[kFrames * 2];

  for (int first = 0; first < total; first += kFrames) {
    const int count = min(static_cast<int>(kFrames), total - first);
    for (int index = 0; index < count; ++index) {
      const int frame = first + index;
      const float gain = min(kAttackFrames, min(frame, total - frame)) /
                         static_cast<float>(kAttackFrames);
      const int32_t sample = static_cast<int32_t>(sinf(frame * phaseStep) * kAmplitude * gain);
      samples[index * 2] = samples[index * 2 + 1] = sample * 65536;
    }
    size_t written = 0;
    const size_t bytes = count * 2 * sizeof(samples[0]);
    if (i2s_channel_write(audioBus.txChan(), samples, bytes, &written, 120) != ESP_OK ||
        written != bytes) {
      return false;
    }
  }
  return true;
}

void chimeTask(void*) {
  Form form;
  while (xQueueReceive(chimeQueue, &form, portMAX_DELAY) == pdTRUE) {
    audioPlaying.store(true);
    const bool sunny = form == Form::Sunny;
    if (!writeTone(sunny ? 660 : 440, 170) || !writeTone(0, 30) ||
        !writeTone(sunny ? 880 : 330, 210) || !writeTone(0, 100)) {
      Serial.println("I2S speaker write failed.");
    }
    audioPlaying.store(false);
  }
}

#if CF_WITH_VOICE
constexpr int kSunnyId = 1;
constexpr int kRainyId = 2;
constexpr int kToggleId = 3;
// English phonemes use the Arduino ESP-SR generator's alphabet.
const sr_cmd_t kPhrases[] = {
    {kSunnyId, "sunny", "ScNm"},
    {kRainyId, "rainy", "RdNm"},
    {kToggleId, "change form", "pdNq FeRM"},
};

esp_err_t readMic(void*, void* output, size_t bytes, size_t* bytesRead, uint32_t) {
  int32_t frames[128];  // Standard I2S has 32-bit left and right slots.
  auto* mono = static_cast<int16_t*>(output);
  const size_t count = bytes / sizeof(mono[0]);
  unsigned peak = 0;
  const bool muted = voiceMuted();
  *bytesRead = 0;

  for (size_t first = 0; first < count; first += 64) {
    const size_t framesRequested = min(static_cast<size_t>(64), count - first);
    const size_t rawBytes = framesRequested * 2 * sizeof(frames[0]);
    size_t received = 0;
    const esp_err_t result = i2s_channel_read(audioBus.rxChan(), frames, rawBytes, &received, 100);
    if (result != ESP_OK || received != rawBytes) {
      return result == ESP_OK ? ESP_ERR_INVALID_SIZE : result;
    }
    for (size_t index = 0; index < framesRequested; ++index) {
      const auto sample = static_cast<int16_t>(frames[index * 2] >> 16);
      peak = max(peak, static_cast<unsigned>(abs(static_cast<int>(sample))));
      mono[first + index] = muted ? 0 : sample;
    }
  }

  unsigned previous = micPeak.load();
  while (previous < peak && !micPeak.compare_exchange_weak(previous, peak)) {
  }
  *bytesRead = bytes;
  return ESP_OK;
}

void onVoiceEvent(void*, sr_event_t event, int command, int) {
  if (event == SR_EVENT_WAKEWORD || event == SR_EVENT_WAKEWORD_CHANNEL) {
    if (voiceMuted()) {
      sr_set_mode(SR_MODE_WAKEWORD);
    } else {
      Serial.println("Voice: wake word heard.");
      sr_set_mode(SR_MODE_COMMAND);
    }
    return;
  }

  if (event == SR_EVENT_COMMAND && !voiceMuted()) {
    switch (command) {
      case kSunnyId: voiceCommand.store(VoiceCommand::Sunny); break;
      case kRainyId: voiceCommand.store(VoiceCommand::Rainy); break;
      case kToggleId: voiceCommand.store(VoiceCommand::Toggle); break;
      default: break;
    }
  }
  sr_set_mode(SR_MODE_WAKEWORD);
}
#endif
}  // namespace

bool beginAudioBus() {
  audioBus.setPins(config::audioBclk, config::audioLrclk,
                   config::audio ? config::audioOut : -1,
                   config::voice ? config::audioIn : -1);
  if (!audioBus.begin(I2S_MODE_STD, kSampleRate, I2S_DATA_BIT_WIDTH_32BIT,
                      I2S_SLOT_MODE_STEREO)) {
    Serial.println("I2S initialization failed.");
    return false;
  }

  if (config::audio) {
    chimeQueue = xQueueCreate(1, sizeof(Form));
    if (chimeQueue == nullptr || xTaskCreate(chimeTask, "castform-chime", 4096, nullptr, 2,
                                               nullptr) != pdPASS) {
      if (chimeQueue != nullptr) {
        vQueueDelete(chimeQueue);
        chimeQueue = nullptr;
      }
      Serial.println("Speaker task unavailable.");
    }
  }
  return true;
}

bool beginVoice() {
#if CF_WITH_VOICE
  const auto* model = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                ESP_PARTITION_SUBTYPE_ANY, "model");
  uint32_t modelCount = 0;
  if (!psramFound() || model == nullptr ||
      esp_partition_read(model, 0, &modelCount, sizeof(modelCount)) != ESP_OK ||
      modelCount == 0 || modelCount > 32) {
    Serial.println("Voice needs OPI PSRAM and the flashed srmodels.bin.");
    return false;
  }

  // The Arduino ESP-SR feed task expands mono to three slots. J9 uses the left slot.
  if (sr_start(readMic, nullptr, SR_CHANNELS_MONO, SR_MODE_WAKEWORD, "MNN",
               kPhrases, sizeof(kPhrases) / sizeof(kPhrases[0]), onVoiceEvent, nullptr) != ESP_OK) {
    Serial.println("ESP-SR initialization failed.");
    return false;
  }
  Serial.println("Voice ready. Say Hi ESP, then Sunny, Rainy, or Change form.");
  return true;
#else
  return false;
#endif
}

void playChime(Form form) {
  if (chimeQueue != nullptr && (form == Form::Sunny || form == Form::Rainy)) {
    xQueueOverwrite(chimeQueue, &form);
  }
}

void setVoiceMotionMute(bool moving) {
  motionMute.store(moving);
}

VoiceCommand takeVoiceCommand() {
  return voiceCommand.exchange(VoiceCommand::None);
}

unsigned takeMicPeak() {
  return micPeak.exchange(0);
}
