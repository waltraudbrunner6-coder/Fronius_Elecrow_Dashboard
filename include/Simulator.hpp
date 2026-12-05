#pragma once

#include "PollSchedule.hpp"

#include <cstddef>
#include <cstdint>

bool simulatedWifi(uint64_t elapsedMs);
int simulateReply(Endpoint endpoint, uint64_t elapsedMs, char* json, size_t capacity);
