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
    bool manualRefresh{};  // First usable PowerFlow reply to a pending manual request.
    uint64_t startedAtMs{};
};

enum class RefreshReason : uint32_t { Manual = 1, ClockReady = 2 };

bool startNetworkWorker(QueueHandle_t events, uint64_t simulationOffsetMs);
void requestNetworkRefresh(RefreshReason reason);
const char* statusName(DataStatus status);
