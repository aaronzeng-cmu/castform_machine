#pragma once

#include "config.h"

#if CASTFORM_PROFILE == CF_WEATHER
void printWifiDiagnostics();
#endif
void beginNetworking(bool forceAp);
void updateNetworking(uint32_t now);
const char* networkName();
unsigned wifiSlot();
String networkAddress();

const char* weatherSource();
Form weatherForm();
int weatherCode();
uint32_t weatherTime();
void forceWeatherOffline(bool offline);
void requestWeatherRefresh();
