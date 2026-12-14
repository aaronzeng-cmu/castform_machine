#include "peripherals.h"

#include <Adafruit_NeoPixel.h>
#include <Adafruit_SSD1306.h>
#include <Wire.h>

namespace {
constexpr uint8_t kServoBits = 14;
constexpr uint32_t kServoHz = 50;
constexpr uint32_t kServoPeriodUs = 1000000 / kServoHz;
constexpr uint32_t kServoStepMs = 20;
constexpr uint32_t kSettleMs = 500;
constexpr int kStepUs = 20;  // 530 to 2470 us in approximately 1.94 s.
constexpr uint32_t kDebounceMs = 30;
constexpr uint32_t kLongPressMs = 800;
constexpr uint8_t kOledAddress = 0x3C;
// I2C fast mode: a full 1 KB redraw takes about 25 ms instead of about 95 ms at 100 kHz, so a flip's
// screen update no longer holds up loop(). Rev B has 4.99 kOhm pull-ups (R1, R2). If the screen ever
// shows garbage or stays blank, go back to 100000.
constexpr uint32_t kOledHz = 400000;
constexpr int kPixelBrightness = 48;

Adafruit_SSD1306 oled(128, 64, &Wire, -1, kOledHz, kOledHz);
Adafruit_NeoPixel pixels(CF_PIXEL_COUNT, config::pixelPin, NEO_GRB + NEO_KHZ800);
}

bool ServoMotion::begin() {
  ready_ = ledcAttach(config::servoPin, kServoHz, kServoBits) &&
           ledcWrite(config::servoPin, 0);
  return ready_;
}

bool ServoMotion::writePulse(uint16_t pulse) {
  const uint32_t duty = static_cast<uint32_t>(pulse) * (1UL << kServoBits) / kServoPeriodUs;
  if (!ledcWrite(config::servoPin, duty)) {
    ready_ = false;
    target_ = pulse_;
    Serial.println("Servo PWM write failed.");
    return false;
  }
  driving_ = true;
  pulse_ = pulse;
  return true;
}

// Keep the last commanded position for the next ramp. There is no shaft feedback.
bool ServoMotion::release() {
  target_ = pulse_;
  if (!driving_) return ready_;
  if (!ledcWrite(config::servoPin, 0)) {
    ready_ = false;
    Serial.println("Servo PWM release failed.");
    return false;
  }
  driving_ = false;
  return ready_;
}

bool ServoMotion::command(uint16_t pulse, bool gradual, uint32_t now) {
  if (!ready_ || !validPulse(pulse)) {
    return false;
  }

  // Repeating an endpoint must not extend the settling time or restart PWM.
  if (pulse == target_ && (gradual || !moving())) return true;
  // A new boot has no current command. Start a ramp at the center pulse.
  if ((!gradual || pulse_ == 0) && !writePulse(gradual ? config::pulseCenter : pulse)) {
    return false;
  }
  target_ = pulse;
  lastStep_ = now;
  return true;
}

void ServoMotion::update(uint32_t now) {
  if (!moving()) {
    if (driving_ && now - lastStep_ >= kSettleMs) release();
    return;
  }
  if (!ready_ || now - lastStep_ < kServoStepMs) {
    return;
  }
  lastStep_ = now;
  const int delta = static_cast<int>(target_) - pulse_;
  writePulse(pulse_ + constrain(delta, -kStepUs, kStepUs));
}

bool Button::begin(uint32_t now) {
  pinMode(config::buttonPin, INPUT_PULLUP);
  rawPressed_ = pressed_ = digitalRead(config::buttonPin) == LOW;
  // The first held press selects the AP at boot and is consumed here.
  handled_ = pressed_;
  changedAt_ = pressedAt_ = now;
  return pressed_;
}

ButtonEvent Button::update(uint32_t now) {
  const bool down = digitalRead(config::buttonPin) == LOW;
  if (down != rawPressed_) {
    rawPressed_ = down;
    changedAt_ = now;
  }
  if (down != pressed_ && now - changedAt_ >= kDebounceMs) {
    pressed_ = down;
    if (pressed_) {
      pressedAt_ = now;
      handled_ = false;
    } else if (!handled_) {
      return ButtonEvent::ShortPress;
    }
  }
  if (down && pressed_ && !handled_ && now - pressedAt_ >= kLongPressMs) {
    handled_ = true;
    return ButtonEvent::LongPress;
  }
  return ButtonEvent::None;
}

bool beginOled() {
  if (!Wire.begin(config::oledSda, config::oledScl, kOledHz)) {
    return false;
  }
  Wire.beginTransmission(kOledAddress);
  if (Wire.endTransmission() != 0 ||
      !oled.begin(SSD1306_SWITCHCAPVCC, kOledAddress, false, false)) {
    return false;
  }
  oled.setRotation(2);  // The front-panel mount inverts the display.
  return true;
}

void showOled(Form form, const char* mode, const char* detail, uint16_t target,
              const char* network, const char* address) {
  // One 128-pixel row fits 21 six-pixel characters. Reserve the last three for
  // ellipsis and replace unsupported UTF-8 characters once per code point.
  char label[22] = {};
  size_t used = 0;
  for (const unsigned char* c = reinterpret_cast<const unsigned char*>(network); *c; ++c) {
    if ((*c & 0xc0) == 0x80) continue;
    if (used == 21) {
      strcpy(label + 18, "...");
      break;
    }
    label[used++] = *c >= 32 && *c <= 126 ? *c : '?';
  }

  static char lastFrame[96] = "";
  char frame[sizeof(lastFrame)];
  snprintf(frame, sizeof(frame), "%s/%s/%s/%u/%s/%s", formName(form), mode, detail,
           target, label, address);
  if (strcmp(frame, lastFrame) == 0) return;
  strcpy(lastFrame, frame);

  oled.clearDisplay();
  oled.setTextWrap(false);
  oled.setTextColor(SSD1306_WHITE);
  oled.setCursor(0, 3);
  oled.setTextSize(2);
  oled.print(formName(form));
  oled.setTextSize(1);
  oled.setCursor(0, 22);
  oled.print(mode);
  if (*detail) {
    oled.setCursor(128 - 6 * strlen(detail), 22);
    oled.print(detail);
  }
  if (*label) {
    oled.drawFastHLine(0, 34, 128, SSD1306_WHITE);
    oled.setCursor(0, 39);
    oled.print(label);
    oled.setCursor(0, 50);
    oled.print(address);
  }
  // Keep the commanded pulse visible during calibration only.
  if (target && (form == Form::Manual || !*label)) {
    oled.setCursor(86, 8);
    oled.printf("%u us", target);
  }
  oled.display();
}

void beginLighting() {
  pixels.begin();
  pixels.setBrightness(kPixelBrightness);
  showLighting(Form::Idle);
}

void showLighting(Form form) {
  uint32_t color = 0;
  if (form == Form::Sunny) {
    color = pixels.Color(255, 145, 20);
  } else if (form == Form::Rainy) {
    color = pixels.Color(20, 110, 255);
  } else if (form == Form::Snow) {
    color = pixels.Color(165, 225, 255);
  }
  pixels.fill(color);
  pixels.show();
}
