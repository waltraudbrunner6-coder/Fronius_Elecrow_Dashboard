#pragma once

#include "Measurements.hpp"

#include <cstddef>

inline constexpr char FlowPath[] = "/solar_api/v1/GetPowerFlowRealtimeData.fcgi";
inline constexpr char MeterPath[] = "/solar_api/v1/GetMeterRealtimeData.cgi?Scope=System";
inline constexpr size_t MaxResponseBytes = 24576;

DataStatus parseFlow(const char* body, size_t length, FlowData& data);
DataStatus parseMeter(const char* body, size_t length, MeterData& data);

class MeterFreshness {
public:
    bool observe(int64_t timestamp, uint64_t nowMs);

private:
    int64_t timestamp_{};
    int64_t rollbackCandidate_{};
    uint64_t progressedAt_{};
};
