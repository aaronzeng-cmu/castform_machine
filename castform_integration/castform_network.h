#pragma once

#include "config.h"

void beginNetworking(bool forceAp);
void updateNetworking(uint32_t now);
const char* networkName();
String networkAddress();

const char* weatherSource();
Form weatherForm();
int weatherCode();
uint32_t weatherTime();
void forceWeatherOffline(bool offline);
void requestWeatherRefresh();
