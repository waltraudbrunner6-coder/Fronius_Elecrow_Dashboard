#pragma once

#include "TimeModel.hpp"

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

uint64_t monotonicMs();

class ClockService {
public:
    ClockService();
    void begin(int64_t lastSavedMs);
    void update(bool wifi, uint64_t nowMs);
    SampleTime timeAt(uint64_t nowMs) const;
    ClockStatus status(uint64_t nowMs) const;
    uint64_t simulationElapsed(uint64_t nowMs) const;

    static void setTimeZone();

private:
    ClockModel model_;
    int64_t simulatedStartMs_{};
    int64_t simulatedOffsetMs_{};
    uint64_t confirmAtMs_{};
    bool wifi_{};
};
