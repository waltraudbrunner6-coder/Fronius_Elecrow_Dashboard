#pragma once

#include "DayEnergy.hpp"
#include "Measurements.hpp"
#include "TimeModel.hpp"

#include <Adafruit_GFX.h>

enum class Page : uint8_t { Overview, Details };

struct DashboardView {
    DayView today{};
    FlowData flow{};
    MeterData meter{};
    int64_t lastFlowUtcMs{};
    DataStatus wifi{DataStatus::Waiting};
    DataStatus api{DataStatus::Waiting};
    DataStatus smartMeter{DataStatus::Waiting};
    ClockStatus clock{ClockStatus::Waiting};
    Page page{Page::Overview};
    int8_t gridDirection{};
    int8_t batteryDirection{};
    bool flowOld{};
    bool meterOld{};
    bool storageError{};
};

void renderDashboard(Adafruit_GFX& canvas, const DashboardView& view);
