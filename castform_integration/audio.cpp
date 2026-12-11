#include "audio.h"

#include <ESP_I2S.h>
#include <atomic>
#include <cmath>

#if CF_WITH_SNEEZE
// Your own "Bless you!" from scripts/make_clip.py lives in the Git-ignored bless_you_clip_local.h, so
// a voice recording never enters the repository. Without it, the committed placeholder voice is used.
#if __has_include("bless_you_clip_local.h")
#include "bless_you_clip_local.h"
#else
#include "bless_you_clip.h"
#endif
#endif

#if CF_WITH_VOICE
#include <ESP_SR.h>
#include <esp_partition.h>
#endif

namespace {
constexpr uint32_t kSampleRate = 16000;
I2SClass audioBus;
bool busStarted = false;
enum class Sound : uint8_t { SunnyChime, RainyChime, BlessYou };
QueueHandle_t soundQueue = nullptr;
SemaphoreHandle_t speakerLock = nullptr;
std::atomic<bool> audioPlaying{false};
std::atomic<bool> speakerError{false};
std::atomic<uint32_t> tailUntil{0};
std::atomic<uint8_t> blessVolume{6};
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

bool writeSound(Sound sound) {
#if CF_WITH_SNEEZE
  if (sound == Sound::BlessYou) {
    const float gain = powf(10.f, (int(blessVolume.load())-6)*3.f/20.f);
    int32_t stereo[128];
    for (size_t first = 0; first < kBlessYouLength; first += 64) {
      const size_t frames = min(size_t(64), kBlessYouLength-first);
      for (size_t i = 0; i < frames; ++i) {
        const int32_t sample = constrain(lroundf(kBlessYouClip[first+i]*gain), -32768L, 32767L);
        stereo[2*i] = stereo[2*i+1] = sample*65536;
      }
      size_t written = 0;
      const size_t bytes = frames*2*sizeof(int32_t);
      if (i2s_channel_write(audioBus.txChan(), stereo, bytes, &written, 120) != ESP_OK ||
          written != bytes) return false;
    }
    return true;
  }
#endif
  const bool sunny = sound == Sound::SunnyChime;
  return writeTone(sunny ? 660 : 440, 170) && writeTone(0, 30) &&
         writeTone(sunny ? 880 : 330, 210) && writeTone(0, 100);
}

void speakerTask(void*) {
  Sound sound;
  while (xQueuePeek(soundQueue, &sound, portMAX_DELAY) == pdTRUE) {
    // Dequeue and mark playing together, so a manual play cannot slip between them.
    xSemaphoreTake(speakerLock, portMAX_DELAY);
    xQueueReceive(soundQueue, &sound, 0);
    audioPlaying.store(true);
    xSemaphoreGive(speakerLock);
    if (!writeSound(sound)) speakerError.store(true);
    const uint32_t end = millis()+300;
    tailUntil.store(end ? end : 1);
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
                   config::audio || config::sneeze ? config::audioOut : -1,
                   config::micInput ? config::audioIn : -1);
  if (!audioBus.begin(I2S_MODE_STD, kSampleRate, I2S_DATA_BIT_WIDTH_32BIT,
                      I2S_SLOT_MODE_STEREO)) {
    Serial.println("I2S initialization failed.");
    return false;
  }

  if (config::audio || config::sneeze) {
    soundQueue = xQueueCreate(1, sizeof(Sound));
    speakerLock = xSemaphoreCreateMutex();
    if (!soundQueue || !speakerLock ||
        xTaskCreate(speakerTask, "castform-speaker", 4096, nullptr, 3, nullptr) != pdPASS) {
      if (soundQueue) vQueueDelete(soundQueue);
      if (speakerLock) vSemaphoreDelete(speakerLock);
      soundQueue = nullptr;
      speakerLock = nullptr;
      Serial.println("Speaker task unavailable.");
    }
  }
  busStarted = true;
  return true;
}

bool audioBusReady() { return busStarted; }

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
  if (soundQueue && (form == Form::Sunny || form == Form::Rainy)) {
    const Sound sound = form == Form::Sunny ? Sound::SunnyChime : Sound::RainyChime;
    xSemaphoreTake(speakerLock, portMAX_DELAY);
    xQueueOverwrite(soundQueue, &sound);
    xSemaphoreGive(speakerLock);
  }
}

bool speakerReady() { return soundQueue != nullptr; }

void pollSpeaker() {
  if (speakerError.exchange(false)) Serial.println("I2S speaker write failed.");
}

#if CF_WITH_SNEEZE
bool playBlessYou() {
  if (!speakerReady()) return false;
  const Sound sound = Sound::BlessYou;
  xSemaphoreTake(speakerLock, portMAX_DELAY);
  const bool queued = !audioPlaying.load() && xQueueSend(soundQueue, &sound, 0) == pdTRUE;
  xSemaphoreGive(speakerLock);
  return queued;
}

void setBlessVolume(uint8_t volume) { blessVolume.store(volume); }
const char* blessClipSource() { return kBlessYouSource; }

bool micMuted() {
  if (audioPlaying.load() || motionMute.load()) return true;
  uint32_t until = tailUntil.load();
  if (!until) return false;
  if (int32_t(millis()-until) < 0) return true;
  tailUntil.compare_exchange_strong(until, 0);
  return false;
}

bool readMicBlock(int16_t* mono, size_t frames) {
  static int32_t stereo[320*2];  // Sole reader. Keep the raw slots off its 4 KB stack.
  if (frames != 320) return false;
  size_t received = 0;
  if (i2s_channel_read(audioBus.rxChan(), stereo, sizeof(stereo), &received, portMAX_DELAY) !=
      ESP_OK || received != sizeof(stereo)) return false;
  for (size_t i = 0; i < frames; ++i) mono[i] = int16_t(stereo[2*i] >> 16);
  return true;
}
#endif

void setMotionMute(bool moving) {
  motionMute.store(moving);
}

VoiceCommand takeVoiceCommand() {
  return voiceCommand.exchange(VoiceCommand::None);
}

unsigned takeMicPeak() {
  return micPeak.exchange(0);
}
