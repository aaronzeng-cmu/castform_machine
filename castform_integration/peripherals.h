#pragma once

#include "config.h"

class ServoMotion {
public:
  bool begin();
  bool command(uint16_t pulse, bool gradual, uint32_t now);
  void update(uint32_t now);
  bool release();
  bool driving() const { return driving_; }
  bool ready() const { return ready_; }
  bool moving() const { return pulse_ != target_; }
  uint16_t pulse() const { return pulse_; }
  uint16_t target() const { return target_; }

private:
  bool writePulse(uint16_t pulse);
  bool driving_ = false;
  bool ready_ = false;
  uint16_t pulse_ = 0;
  uint16_t target_ = 0;
  uint32_t lastStep_ = 0;
};

enum class ButtonEvent { None, ShortPress, LongPress };

class Button {
public:
  bool begin(uint32_t now);
  ButtonEvent update(uint32_t now);

private:
  bool rawPressed_ = false;
  bool pressed_ = false;
  bool handled_ = false;
  uint32_t changedAt_ = 0;
  uint32_t pressedAt_ = 0;
};

bool beginOled();
void showOled(Form form, const char* mode, const char* detail, uint16_t target,
              const char* network, const char* address);
void beginLighting();
void showLighting(Form form);
