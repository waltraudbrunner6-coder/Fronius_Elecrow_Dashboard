#include "ClockService.hpp"

#include "Log.hpp"

#include <esp_sntp.h>
#include <esp_timer.h>
#include <sys/time.h>
#include <ctime>

namespace {
QueueHandle_t sntpEvents;

void synchronized(timeval* wall) {
    const SampleTime observation{static_cast<int64_t>(wall->tv_sec) * 1000 + wall->tv_usec / 1000,
                                 monotonicMs()};
    if (sntpEvents) xQueueOverwrite(sntpEvents, &observation);
}

int64_t simulationStart() {
    tm date{};
    date.tm_year = 125;
    date.tm_mon = 5;
    date.tm_mday = 1;
    date.tm_hour = 23;
    date.tm_min = 57;
    date.tm_isdst = -1;
    return static_cast<int64_t>(mktime(&date)) * 1000;
}
}

uint64_t monotonicMs() {
    return static_cast<uint64_t>(esp_timer_get_time()) / 1000;
}

ClockService::ClockService()
    : model_(cfg::ClockJumpToleranceMs, cfg::NtpResyncMs, cfg::NtpColdAdvanceMs) {}

void ClockService::setTimeZone() {
    setenv("TZ", cfg::PosixTz, 1);
    tzset();
}

void ClockService::begin(int64_t lastSavedMs) {
    model_.setLowerBound(lastSavedMs);
    if constexpr (cfg::Simulation) {
        simulatedStartMs_ = simulationStart();
        simulatedOffsetMs_ = lastSavedMs >= simulatedStartMs_ ? lastSavedMs - simulatedStartMs_ + 30000 : 0;
        return;
    }
    sntpEvents = xQueueCreate(1, sizeof(SampleTime));
    sntp_set_time_sync_notification_cb(synchronized);
    sntp_set_sync_interval(cfg::NtpResyncMs);
}

void ClockService::update(bool wifi, uint64_t nowMs) {
    if constexpr (cfg::Simulation) return;
    if (wifi && !wifi_ && cfg::NtpPrimary[0]) {
        configTzTime(cfg::PosixTz, cfg::NtpPrimary, cfg::NtpFallback[0] ? cfg::NtpFallback : nullptr);
        logMessage("[Zeit] SNTP gestartet (%s)\n", cfg::TimeZoneName);
    }
    wifi_ = wifi;

    SampleTime received{};
    if (sntpEvents && xQueueReceive(sntpEvents, &received, 0) == pdTRUE) {
        model_.synchronize(received);
        confirmAtMs_ = model_.awaitingConfirmation() ? received.monotonicMs + cfg::NtpConfirmMs : 0;
        logMessage("[Zeit] SNTP %lld, Status %u\n", static_cast<long long>(received.utcMs / 1000),
                   static_cast<unsigned>(model_.status(nowMs)));
    }
    if (wifi && confirmAtMs_ && nowMs >= confirmAtMs_) {
        sntp_restart();
        confirmAtMs_ = nowMs + cfg::NtpConfirmMs;
    }
}

SampleTime ClockService::timeAt(uint64_t nowMs) const {
    if constexpr (cfg::Simulation) {
        return {simulatedStartMs_ + static_cast<int64_t>(simulationElapsed(nowMs)), nowMs};
    }
    return model_.timeAt(nowMs);
}

ClockStatus ClockService::status(uint64_t nowMs) const {
    if constexpr (cfg::Simulation) return ClockStatus::Synced;
    return model_.status(nowMs);
}

uint64_t ClockService::simulationElapsed(uint64_t nowMs) const {
    return static_cast<uint64_t>(simulatedOffsetMs_) + nowMs;
}
