#pragma once

#include "DashboardPage.hpp"
#include "DayEnergy.hpp"
#include "Measurements.hpp"
#include "TimeModel.hpp"

#include <Adafruit_GFX.h>

struct DashboardView {
    DayView today{};
    FlowData flow{};
    int64_t lastFlowUtcMs{};
    uint32_t networkRevision{};
    uint32_t fullRefreshRevision{};  // Persists across overwrites of the display queue.
    uint32_t fastRefreshRevision{};
    DataStatus wifi{DataStatus::Waiting};
    DataStatus api{DataStatus::Waiting};
    DataStatus smartMeter{DataStatus::Waiting};
    ClockStatus clock{ClockStatus::Waiting};
    Page page{Page::Live};
    int8_t gridDirection{};
    int8_t batteryDirection{};
    bool flowOld{};
    bool meterOld{};
    bool storageError{};
};

void renderDashboard(Adafruit_GFX& canvas, const DashboardView& view);
// Render the displayed page with changed tile values omitted. Leave the canvas alone if none changed.
bool renderWhiteTileFrame(Adafruit_GFX& canvas, const DashboardView& shown, const DashboardView& next);
