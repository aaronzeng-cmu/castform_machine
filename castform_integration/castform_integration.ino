#include <ArduinoJson.h>
#include <Preferences.h>
#include <WebServer.h>
#include <esp_system.h>

#include "audio.h"
#include "sneeze.h"
#include "control_page.h"
#include "castform_network.h"
#include "peripherals.h"

ServoMotion servo;
Button button;
WebServer server(80);
Preferences calibrationStore;
bool calibrationReady = false;
bool oledReady = false;
bool voiceReady = false;
bool automatic = false;
Form activeForm = Form::Idle;
Form lastPreset = Form::Rainy;
uint16_t sunnyPulse = config::defaultSunny;
uint16_t rainyPulse = config::defaultRainy;
uint32_t muteUntil = 0;
uint32_t loopGapMaxMs = 0;
String commandReply;
bool loadRunning = false;
uint16_t transitionsLeft = 0;
uint32_t nextTransition = 0;

bool reached(uint32_t now, uint32_t time) {
  return static_cast<int32_t>(now - time) >= 0;
}

void readCalibration() {
  calibrationReady = calibrationStore.begin("cf-servo");
  const uint32_t packed = calibrationReady ? calibrationStore.getUInt("ends", 0) : 0;
  const uint16_t sunny = packed >> 16;
  const uint16_t rainy = packed & 0xFFFF;
  if (validPulse(sunny) && validPulse(rainy) && sunny != rainy) {
    sunnyPulse = sunny;
    rainyPulse = rainy;
  }
}

bool saveCalibration(uint16_t sunny, uint16_t rainy) {
  const uint32_t packed = (static_cast<uint32_t>(sunny) << 16) | rainy;
  if (!calibrationReady || calibrationStore.putUInt("ends", packed) != sizeof(packed)) {
    return false;
  }
  sunnyPulse = sunny;
  rainyPulse = rainy;
  return true;
}

bool parsePulse(const String& text, uint16_t& pulse) {
  if (text.length() < 3 || text.length() > 4) {
    return false;
  }
  uint16_t value = 0;
  for (size_t index = 0; index < text.length(); ++index) {
    const char digit = text[index];
    if (digit < '0' || digit > '9') {
      return false;
    }
    value = value * 10 + (digit - '0');
  }
  if (!validPulse(value)) {
    return false;
  }
  pulse = value;
  return true;
}

Form oppositePreset() {
  return lastPreset == Form::Sunny ? Form::Rainy : Form::Sunny;
}

bool setForm(Form form, bool gradual, uint32_t now) {
  if (config::servo) {
    const uint16_t pulse = form == Form::Sunny ? sunnyPulse : rainyPulse;
    if (!servo.command(pulse, gradual, now)) {
      return false;
    }
    muteUntil = now + 350;
    setMotionMute(true);
  }

  const bool changed = activeForm != form;
  activeForm = lastPreset = form;
  if (config::lighting) {
    showLighting(form);
  }
  if (config::audio && (changed || !config::full)) {
    playChime(form);
  }
  Serial.printf("Form: %s\n", formName(form));
  return true;
}

void clearLoad() {
  loadRunning = false;
  transitionsLeft = 0;
}

const char* currentMode() {
  if (loadRunning) {
    return "Load test";
  }
  if (automatic) {
    return "Auto weather";
  }
  return activeForm == Form::Idle ? "Ready" : "Manual";
}

const char* dispatch(const String& command, const String& first, const String& second,
                     bool gradual) {
  const uint32_t now = millis();
  commandReply = "";
#if CF_WITH_SNEEZE
  if (command == "sneeze" || command == "sneeze-on" || command == "sneeze-off" ||
      command == "bless" || command == "capture" || command == "capture-stream") {
    return sneezeCommand(command, first, second, commandReply);
  }
#endif
  if (command == "sunny" || command == "rainy" || command == "snow" || command == "toggle") {
    if (!config::servo && !config::oled && !config::audio && !config::lighting) {
      return "Form commands are available in servo, OLED, audio, lighting, and full.";
    }
    Form next = oppositePreset();
    if (command == "sunny") {
      next = Form::Sunny;
    } else if (command == "rainy") {
      next = Form::Rainy;
    } else if (command == "snow") {
      next = Form::Snow;
    }

    if (!setForm(next, gradual, now)) {
      return "Servo PWM unavailable. Check Serial Monitor.";
    }
    automatic = false;
    clearLoad();
    return nullptr;
  }

  if (config::servo && (command == "center" || command == "pulse")) {
    uint16_t pulse = config::pulseCenter;
    if (command == "pulse" && !parsePulse(first, pulse)) {
      return "Use a pulse from 500 to 2500 us in 10 us steps.";
    }
    if (!servo.command(pulse, gradual, now)) {
      return "Servo PWM unavailable. Check Serial Monitor.";
    }
    activeForm = Form::Manual;
    automatic = false;
    clearLoad();
    muteUntil = now + 350;
    setMotionMute(true);
    return nullptr;
  }

  if (config::servo && command == "save") {
    uint16_t sunny;
    uint16_t rainy;
    if (!parsePulse(first, sunny) || !parsePulse(second, rainy) || sunny == rainy) {
      return "Enter two distinct pulses from 500 to 2500 us in 10 us steps.";
    }
    if (!saveCalibration(sunny, rainy)) {
      return "Could not save the calibration.";
    }
    // A saved endpoint takes effect on the next form command.
    automatic = false;
    clearLoad();
    if (servo.moving()) activeForm = Form::Manual;
    if (!servo.release()) return "Servo PWM release failed.";
    return nullptr;
  }

  if (config::weather) {
    if (command == "refresh") {
      requestWeatherRefresh();
      return nullptr;
    }
    if (command == "offline" || command == "online") {
      forceWeatherOffline(command == "offline");
      return nullptr;
    }
  }

  if (config::full && command == "auto") {
    if (!setForm(weatherForm(), true, now)) {
      return "Servo PWM unavailable. Check Serial Monitor.";
    }
    clearLoad();
    automatic = true;
    return nullptr;
  }
  if (config::full && command == "load") {
    if (!servo.ready()) {
      return "Servo PWM unavailable. Check Serial Monitor.";
    }
    automatic = false;
    loadRunning = true;
    transitionsLeft = config::loadTransitions;
    nextTransition = now;
    requestWeatherRefresh();
    return nullptr;
  }
  if (config::servo && command == "stop") {
    automatic = false;
    clearLoad();
    if (servo.moving()) activeForm = Form::Manual;
    if (!servo.release()) return "Servo PWM release failed.";
    return nullptr;
  }
  if (config::lighting && !config::full && command == "off") {
    showLighting(Form::Idle);
    activeForm = Form::Idle;
    return nullptr;
  }

  return "Command unavailable in this profile.";
}

// The SDK retains the cause of this boot. Reading it needs no flash writes.
const char* resetLabel(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON: return "POWERON";
    case ESP_RST_EXT: return "EXT";
    case ESP_RST_SW: return "SW";
    case ESP_RST_PANIC: return "PANIC";
    case ESP_RST_INT_WDT: return "INT_WDT";
    case ESP_RST_TASK_WDT: return "TASK_WDT";
    case ESP_RST_WDT: return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    case ESP_RST_SDIO: return "SDIO";
    case ESP_RST_USB: return "USB";
    case ESP_RST_JTAG: return "JTAG";
    case ESP_RST_EFUSE: return "EFUSE";
    case ESP_RST_PWR_GLITCH: return "PWR_GLITCH";
    case ESP_RST_CPU_LOCKUP: return "CPU_LOCKUP";
    default: return "UNKNOWN";
  }
}

void makeStatus(JsonDocument& status) {
  const auto reason = esp_reset_reason();
  status["resetReason"] = resetLabel(reason);
  status["resetCode"] = static_cast<int>(reason);
  status["profile"] = config::profile;
  status["form"] = formName(activeForm);
  status["mode"] = currentMode();
  status["network"] = networkName();
  status["wifiSlot"] = wifiSlot();
  status["address"] = networkAddress();
  status["pulse"] = servo.pulse();
  status["target"] = servo.target();
  status["sunnyPulse"] = sunnyPulse;
  status["rainyPulse"] = rainyPulse;
  status["servo"] = servo.ready();
  status["servoDriving"] = servo.driving();
  status["oled"] = oledReady;
  status["i2s"] = audioBusReady();
  if (!config::full) status["voice"] = voiceReady;
  status["loopGapMaxMs"] = loopGapMaxMs;
#if CF_WITH_SNEEZE
  status["speakerReady"] = speakerReady();
  addSneezeStatus(status["sneeze"].to<JsonObject>());
#endif
  status["weatherSource"] = weatherSource();
  status["weatherCode"] = weatherCode();
  status["weatherTime"] = weatherTime();
  status["weatherForm"] = formName(weatherForm());
  status["transitionsLeft"] = transitionsLeft;
  status["loadRunning"] = loadRunning;
  status["uptime"] = millis() / 1000;
}

void sendStatus() {
  JsonDocument status;
  makeStatus(status);
  String body;
  serializeJson(status, body);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", body);
}

void startWeb() {
  server.on("/", HTTP_GET, [] {
    server.send_P(200, "text/html; charset=utf-8", kControlPage);
  });
  server.on("/api/status", HTTP_GET, sendStatus);
  const char* headers[] = {"X-Castform"};
  server.collectHeaders(headers, 1);
  server.on("/api/command", HTTP_POST, [] {
    if (server.header("X-Castform") != "control") {
      server.send(400, "text/plain", "Open the Castform control page to send a command.");
      return;
    }
    const char* error = dispatch(server.arg("cmd"), server.arg("first"), server.arg("second"),
                                 server.arg("gradual") != "0");
    if (error != nullptr) {
      server.send(400, "text/plain", error);
      return;
    }
    sendStatus();
  });
  server.begin();
}

void printStatus() {
  JsonDocument status;
  makeStatus(status);
  serializeJson(status, Serial);
  Serial.println();
}

void printHelp() {
  Serial.printf("Castform profile: %s\n", config::profile);
  Serial.println("Serial commands: help, status");
#if CASTFORM_PROFILE == CF_WEATHER
  Serial.println("Wi-Fi diagnostics: wifi");
#endif
  if (config::sneeze) {
    Serial.println("Sneeze helper: sneeze, sneeze on, sneeze off, bless, sneeze selftest");
    Serial.println("Watch: sneeze watch on, sneeze watch off");
    Serial.println("Settings: sneeze threshold, sneeze threshold 0.85, sneeze volume 6, sneeze defaults");
    if (!config::full) Serial.println("Microphone recording: capture");
  }
  if (config::servo) {
    Serial.println("Servo: sunny, rainy, snow, center, pulse 1500, save 1100 1900, stop");
  } else if (config::oled || config::audio || config::lighting) {
    Serial.println("Bench actions: sunny, rainy, snow");
  }
  if (config::lighting && !config::full) {
    Serial.println("Lighting: off");
  }
  if (config::weather) {
    Serial.println("Weather: refresh, offline, online");
  }
  if (config::full) {
    Serial.println("Full system: auto, toggle, load, stop");
  }
  if (config::button) {
    Serial.println("J6: tap for toggle, hold for auto, hold at boot for AP.");
  }
}

void handleSerialLine(String line) {
  line.trim();
  if (line.isEmpty()) {
    return;
  }
#if CASTFORM_PROFILE == CF_WEATHER
  if (line == "wifi") {
    printWifiDiagnostics();
    return;
  }
#endif
  if (line == "status") {
    printStatus();
    return;
  }
  if (line == "help") {
    printHelp();
    return;
  }

  const int space = line.indexOf(' ');
  String verb = space < 0 ? line : line.substring(0, space);
  String first = space < 0 ? "" : line.substring(space + 1);
  String second;
  first.trim();
  const int separator = first.indexOf(' ');
  if (separator >= 0) {
    second = first.substring(separator + 1);
    second.trim();
    first = first.substring(0, separator);
  }
  const char* error = dispatch(verb, first, second, true);
  if (error != nullptr) {
    Serial.println(error);
  } else if (!commandReply.isEmpty()) {
    Serial.println(commandReply);
  } else if (verb != "capture-stream") {
    printStatus();
  }
}

void checkSerial() {
  static String line;
  static bool overflow = false;
  for (int count = 0; count < 64 && Serial.available(); ++count) {
    const char key = Serial.read();
    if (key == '\r' || key == '\n') {
      if (!overflow) {
        handleSerialLine(line);
      }
      line = "";
      overflow = false;
#if CF_WITH_SNEEZE
      if (sneezeCapturing()) return;
#endif
    } else if (line.length() < 64) {
      line += key;
    } else {
      overflow = true;
    }
  }
}

void checkButton(uint32_t now) {
  const ButtonEvent event = button.update(now);
  if (event == ButtonEvent::None) {
    return;
  }
  const bool held = event == ButtonEvent::LongPress;
  Serial.println(held ? "J6 long press: auto." : "J6 short press: toggle.");
  if (config::full) {
    const char* error = dispatch(held ? "auto" : "toggle", "", "", true);
    if (error != nullptr) {
      Serial.println(error);
    }
  }
}

void checkVoice(uint32_t now) {
  if (!voiceReady) {
    return;
  }
  if (!config::full) {
    static uint32_t lastReport = 0;
    if (now - lastReport >= 2000) {
      lastReport = now;
      Serial.printf("Mic peak: %u\n", takeMicPeak());
    }
  }

  const VoiceCommand command = takeVoiceCommand();
  if (command == VoiceCommand::None) {
    return;
  }
  const char* action = "toggle";
  if (command == VoiceCommand::Sunny) {
    action = "sunny";
  } else if (command == VoiceCommand::Rainy) {
    action = "rainy";
  }
  Serial.printf("Voice command: %s\n", action);
  if (config::full) {
    const char* error = dispatch(action, "", "", true);
    if (error != nullptr) {
      Serial.println(error);
    }
  }
}

void updateFullTest(uint32_t now) {
  if (loadRunning && !servo.driving() && !servo.moving() && reached(now, nextTransition)) {
    if (transitionsLeft == 0) {
      Serial.println("Full-load test complete.");
      clearLoad();
    } else if (setForm(oppositePreset(), true, now)) {
      Serial.printf("Load transition %u/%u\n", config::loadTransitions - transitionsLeft + 1,
                    config::loadTransitions);
      --transitionsLeft;
      nextTransition = now + config::loadIntervalMs;
    } else {
      Serial.println("Full-load test stopped because servo PWM failed.");
      clearLoad();
    }
  }
  if (automatic && activeForm != weatherForm() && !setForm(weatherForm(), true, now)) {
    automatic = false;
    Serial.println("Auto weather stopped because servo PWM failed.");
  }
}

void setup() {
  Serial.begin(115200);
  Serial.printf("Castform boot. Reset reason %d.\n", static_cast<int>(esp_reset_reason()));
  const bool forceAp = config::button && button.begin(millis());
  if (forceAp) {
    Serial.println("J6 held at boot.");
  }
  if (config::servo) {
    readCalibration();
    if (!servo.begin()) {
      Serial.println("Servo PWM initialization failed.");
    }
  }
  if (config::oled) {
    oledReady = beginOled();
    if (!oledReady) {
      Serial.println("SSD1306 did not initialize at 0x3C.");
    }
  }
  if (config::lighting) {
    beginLighting();
  }
  if (config::audio || config::micInput) {
    beginAudioBus();
  }
#if CF_WITH_SNEEZE
  beginSneeze();
#endif
  if (config::voice && audioBusReady()) {
    voiceReady = beginVoice();
  }
  if (config::web) {
    beginNetworking(forceAp);
    startWeb();
  }
#if CASTFORM_PROFILE == CF_AUDIO
  // Test the externally powered amplifier without a USB serial connection.
  if (speakerReady()) {
    delay(1000);
    playChime(Form::Sunny);
    delay(1500);
    playChime(Form::Rainy);
  }
#endif
  printHelp();
}

void loop() {
  const uint32_t now = millis();
  static uint32_t previous = 0;
  static bool firstPass = true;
  if (!firstPass) loopGapMaxMs = max(loopGapMaxMs, now-previous);
  firstPass = false;
  previous = now;
#if CF_WITH_SNEEZE
  if (sneezeCapturing()) {
    delay(2);
    return;
  }
  pollSneeze(now);
#endif
  pollSpeaker();
  if (config::servo) {
    if (servo.moving()) muteUntil = now + 350;
    servo.update(now);
    // Clear an expired deadline: the signed comparison in reached() would otherwise wrap and mute
    // the microphone again after about 24.9 days without motion.
    if (muteUntil != 0 && reached(now, muteUntil)) muteUntil = 0;
    setMotionMute(servo.moving() || muteUntil != 0);
  }
  if (config::button) {
    checkButton(now);
  }
  if (config::voice) {
    checkVoice(now);
  }
  checkSerial();
  if (config::web) {
    updateNetworking(now);
    server.handleClient();
  }
  if (config::full) {
    updateFullTest(now);
  }
  if (oledReady) {
    // Refresh DHCP information periodically without querying the stack on every loop.
    static String address;
    static uint32_t lastAddressCheck = 0;
    static const char* previousNetwork = nullptr;
    const char* label = config::web ? displayNetworkName() : "";
    if (config::web && (label != previousNetwork || now - lastAddressCheck >= 1000)) {
      previousNetwork = label;
      lastAddressCheck = now;
      address = networkAddress();
    }
    showOled(activeForm, currentMode(), config::weather ? weatherSource() : "",
             servo.target(), label, address.c_str());
  }
  delay(2);
}
