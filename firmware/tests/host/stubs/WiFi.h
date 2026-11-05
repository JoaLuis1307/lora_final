#pragma once
#include "Arduino.h"
constexpr int WIFI_OFF = 0;
struct TestWiFi { void mode(int) {} void disconnect(bool) {} };
inline TestWiFi WiFi;
