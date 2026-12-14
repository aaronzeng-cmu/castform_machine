#pragma once
#include <cmath>
#include <cstdint>

namespace weather_chime {
struct Note {
  int startMs, lengthMs;
  float hz, level;
};

// Grieg, Morning Mood. Transposed to C with a rising final answer.
constexpr Note sunny[] = {
    {0, 305, 784, .84f}, {175, 275, 659.26f, .74f}, {325, 255, 587.33f, .68f},
    {475, 315, 523.25f, .80f}, {650, 210, 587.33f, .56f},
    {735, 245, 659.26f, .68f}, {825, 475, 784, .72f},
    {825, 475, 523.25f, .25f}, {862, 438, 1046.5f, .23f},
};

// Chopin, Prelude Op. 28 No. 15. A soft repeated A-flat under the melody.
constexpr Note rainy[] = {
    {0, 475, 698.46f, .79f}, {315, 435, 554.37f, .76f},
    {600, 280, 415.30f, .66f}, {735, 255, 466.16f, .66f},
    {870, 250, 523.25f, .63f}, {1005, 475, 554.37f, .78f},
    {0, 315, 830.61f, .29f}, {240, 315, 830.61f, .25f},
    {480, 315, 830.61f, .24f}, {720, 315, 830.61f, .23f},
    {960, 315, 830.61f, .22f}, {1200, 280, 830.61f, .15f},
};

// Tchaikovsky, Dance of the Sugar Plum Fairy. Short celesta phrase in E minor.
constexpr Note snow[] = {
    {0, 355, 1567.98f, .79f}, {215, 250, 1318.51f, .67f},
    {320, 225, 1567.98f, .62f}, {425, 320, 1479.98f, .77f},
    {640, 230, 1244.51f, .63f}, {745, 230, 1318.51f, .67f},
    {850, 200, 1174.66f, .69f}, {1000, 190, 1174.66f, .61f},
    {1150, 205, 1174.66f, .64f}, {1360, 550, 987.77f, .78f},
    {0, 410, 329.63f, .31f}, {425, 390, 246.94f, .28f},
    {850, 435, 493.88f, .24f}, {1360, 540, 329.63f, .33f},
    {1380, 520, 659.26f, .22f},
};

template <unsigned N>
int16_t sample(const Note (&notes)[N], int frame, int rate) {
  float mix = 0;
  for (const auto& note : notes) {
    const int age = frame - note.startMs * rate / 1000;
    const int duration = note.lengthMs * rate / 1000;
    if (age < 0 || age >= duration) continue;
    const float t = float(age) / rate;
    const float attack = t < .005f ? t * 200.f : 1.f;
    const float decay = 1.f - float(age) / duration;
    const float phase = 6.2831853f * note.hz * t;
    // Let the upper partials fade early for a rounded bell attack.
    const float bell = .81f * sinf(phase) + decay *
        (.14f * sinf(2.f * phase) + .05f * sinf(3.01f * phase));
    mix += note.level * attack * decay * decay * bell;
  }
  return int16_t(3400.f * mix);
}

constexpr int snowMs = 1960;
constexpr int sunnyMs = 1350;
constexpr int rainyMs = 1530;
}  // namespace weather_chime
