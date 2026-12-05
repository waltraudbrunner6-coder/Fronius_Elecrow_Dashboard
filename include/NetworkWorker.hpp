#pragma once

#include "Measurements.hpp"
#include "PollSchedule.hpp"

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

struct NetworkEvent {
    Endpoint endpoint{Endpoint::None};   // None meldet den WLAN-Zustand.
    DataStatus status{DataStatus::Waiting};
    uint64_t atMs{};
    FlowData flow{};
    MeterData meter{};
};

bool startNetworkWorker(QueueHandle_t events, uint64_t simulationOffsetMs);
void requestNetworkRefresh();
const char* statusName(DataStatus status);
