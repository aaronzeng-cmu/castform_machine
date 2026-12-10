#pragma once
#include "config.h"
#if CF_WITH_SNEEZE
#include <ArduinoJson.h>

void beginSneeze();
void pollSneeze(uint32_t now);
bool sneezeCapturing();
void addSneezeStatus(JsonObject status);
const char* sneezeCommand(const String& verb, const String& first, const String& second,
                          String& reply);
#endif
