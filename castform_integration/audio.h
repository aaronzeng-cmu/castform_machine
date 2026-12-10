#pragma once

#include "config.h"

bool beginAudioBus();
bool audioBusReady();
bool beginVoice();
void playChime(Form form);
void setMotionMute(bool moving);
bool micMuted();
bool readMicBlock(int16_t* mono, size_t frames);
bool playBlessYou();
void setBlessVolume(uint8_t volume);
const char* blessClipSource();
bool speakerReady();
void pollSpeaker();
VoiceCommand takeVoiceCommand();
unsigned takeMicPeak();
