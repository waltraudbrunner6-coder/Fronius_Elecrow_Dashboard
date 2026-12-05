#pragma once

#include "Settings.hpp"

#include <Arduino.h>

template <class... Args>
void logMessage(const char* format, Args... args) {
    if constexpr (cfg::Debug) Serial.printf(format, args...);
}
