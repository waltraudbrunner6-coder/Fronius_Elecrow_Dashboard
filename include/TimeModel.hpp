#pragma once

#include <cstdint>

struct SampleTime {
    int64_t utcMs{};
    uint64_t monotonicMs{};
};

struct CivilDay {
    int32_t key{};
    int64_t startMs{};
    int64_t endMs{};
};

enum class ClockStatus : uint8_t { Waiting, Synced, Holdover };

CivilDay localDay(int64_t utcMs);
bool plausibleUtc(int64_t utcMs);

class ClockModel {
public:
    ClockModel(uint32_t jumpToleranceMs, uint32_t resyncMs, uint64_t coldAdvanceMs)
        : jumpToleranceMs_(jumpToleranceMs), resyncMs_(resyncMs), coldAdvanceMs_(coldAdvanceMs) {}

    void setLowerBound(int64_t utcMs) { lowerBoundMs_ = utcMs; }
    void synchronize(SampleTime observation);
    SampleTime timeAt(uint64_t monotonicMs) const;
    ClockStatus status(uint64_t monotonicMs) const;
    bool awaitingConfirmation() const { return candidate_.utcMs != 0; }

private:
    uint32_t jumpToleranceMs_;
    uint32_t resyncMs_;
    uint64_t coldAdvanceMs_;
    int64_t lowerBoundMs_{};
    SampleTime anchor_{};
    SampleTime candidate_{};
};
