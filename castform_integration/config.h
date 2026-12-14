#pragma once

#include <Arduino.h>

// Numeric profiles are kept in sync with scripts/castform.py.
#define CF_SERVO 1
#define CF_BUTTON 2
#define CF_OLED 3
#define CF_WEATHER 4
#define CF_AUDIO 5
#define CF_LIGHTING 6
#define CF_VOICE 7
#define CF_FULL 8
#define CF_SNEEZE 9

#ifndef CASTFORM_PROFILE
#define CASTFORM_PROFILE CF_FULL
#endif

#if CASTFORM_PROFILE < CF_SERVO || CASTFORM_PROFILE > CF_SNEEZE
#error "Select a supported Castform test profile."
#endif

#define CF_WITH_VOICE (CASTFORM_PROFILE == CF_VOICE)
#define CF_WITH_SNEEZE (CASTFORM_PROFILE == CF_SNEEZE || CASTFORM_PROFILE == CF_FULL)

#if __has_include("local_config.h")
#include "local_config.h"
#endif

#ifndef CF_WIFI_SSID
#define CF_WIFI_SSID ""
#endif
#ifndef CF_WIFI_PASSWORD
#define CF_WIFI_PASSWORD ""
#endif
#ifndef CF_WIFI_SSID_2
#define CF_WIFI_SSID_2 ""
#endif
#ifndef CF_WIFI_PASSWORD_2
#define CF_WIFI_PASSWORD_2 ""
#endif
#ifndef CF_WIFI_SSID_3
#define CF_WIFI_SSID_3 ""
#endif
#ifndef CF_WIFI_PASSWORD_3
#define CF_WIFI_PASSWORD_3 ""
#endif
#ifndef CF_AP_PASSWORD
#define CF_AP_PASSWORD "castform-test"
#endif
#ifndef CF_AP_CHANNEL
#define CF_AP_CHANNEL 6
#endif
#ifndef CF_LATITUDE
#define CF_LATITUDE 42.36
#endif
#ifndef CF_LONGITUDE
#define CF_LONGITUDE -71.09
#endif
#ifndef CF_PIXEL_COUNT
#define CF_PIXEL_COUNT 1
#endif

namespace config {
constexpr bool full = CASTFORM_PROFILE == CF_FULL;
constexpr bool servo = full || CASTFORM_PROFILE == CF_SERVO;
constexpr bool button = full || CASTFORM_PROFILE == CF_BUTTON;
constexpr bool oled = full || CASTFORM_PROFILE == CF_OLED;
constexpr bool weather = full || CASTFORM_PROFILE == CF_WEATHER;
constexpr bool audio = full || CASTFORM_PROFILE == CF_AUDIO;
constexpr bool lighting = full || CASTFORM_PROFILE == CF_LIGHTING;
constexpr bool voice = CF_WITH_VOICE;
constexpr bool sneeze = CF_WITH_SNEEZE;
constexpr bool micInput = voice || sneeze;
constexpr bool web = servo || weather;
constexpr const char* profiles[] = {
    "", "servo", "button", "oled", "weather", "audio", "lighting", "voice", "full", "sneeze"};
constexpr const char* profile = profiles[CASTFORM_PROFILE];

constexpr uint8_t servoPin = D0;       // J2.3, GPIO1
constexpr uint8_t pixelPin = D1;       // J4.3, GPIO2
constexpr uint8_t audioBclk = D2;     // J5.3 and J9.3, GPIO3
constexpr uint8_t audioLrclk = D3;    // J5.4 and J9.5, GPIO4
constexpr uint8_t oledSda = D4;       // J3.3, GPIO5
constexpr uint8_t oledScl = D5;       // J3.4, GPIO6
constexpr uint8_t audioOut = D6;     // J5.5, GPIO43
constexpr uint8_t buttonPin = D7;    // J6.1, GPIO44
constexpr uint8_t audioIn = D8;      // J9.4, GPIO7

constexpr uint16_t pulseMin = 500;
constexpr uint16_t pulseCenter = 1500;
constexpr uint16_t pulseMax = 2500;
constexpr uint16_t pulseStep = 10;
constexpr uint16_t defaultSunny = 1100;
constexpr uint16_t defaultRainy = 1900;
constexpr uint16_t loadTransitions = 12;
constexpr uint32_t loadIntervalMs = 3000;
}  // namespace config

enum class Form : uint8_t { Idle, Sunny, Rainy, Snow, Manual };
enum class VoiceCommand : uint8_t { None, Sunny, Rainy, Toggle };

inline const char* formName(Form form) {
  switch (form) {
    case Form::Sunny: return "Sunny";
    case Form::Rainy: return "Rainy";
    case Form::Snow: return "Snow";
    case Form::Manual: return "Manual";
    default: return "Idle";
  }
}

inline bool validPulse(uint16_t pulse) {
  return pulse >= config::pulseMin && pulse <= config::pulseMax &&
         pulse % config::pulseStep == 0;
}
