#pragma once

#include "config.h"

bool beginAudioBus();
bool beginVoice();
void playChime(Form form);
void setVoiceMotionMute(bool moving);
VoiceCommand takeVoiceCommand();
unsigned takeMicPeak();
