#include "TimeModel.hpp"

#include <cstdlib>
#include <ctime>

bool plausibleUtc(int64_t utcMs) {
    return utcMs >= 1704067200000LL && utcMs < 4102444800000LL;  // 2024–2099
}

CivilDay localDay(int64_t utcMs) {
    if (!plausibleUtc(utcMs)) return {};
    const auto seconds = static_cast<time_t>(utcMs / 1000);
    if (static_cast<int64_t>(seconds) != utcMs / 1000) return {};
    tm local{};
    if (!localtime_r(&seconds, &local)) return {};
    const int32_t key = (local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday;
    local.tm_hour = local.tm_min = local.tm_sec = 0;
    local.tm_isdst = -1;
    const time_t start = mktime(&local);
    local.tm_mday += 1;
    local.tm_isdst = -1;
    const time_t end = mktime(&local);
    if (start == -1 || end == -1 || end <= start) return {};
    return {key, static_cast<int64_t>(start) * 1000, static_cast<int64_t>(end) * 1000};
}

namespace {
int64_t projectedUtc(SampleTime anchor, uint64_t now) {
    if (!anchor.utcMs || now < anchor.monotonicMs) return 0;
    return anchor.utcMs + static_cast<int64_t>(now - anchor.monotonicMs);
}
}

void ClockModel::synchronize(SampleTime observation) {
    if (!localDay(observation.utcMs).key) return;
    if (observation.utcMs + jumpToleranceMs_ < lowerBoundMs_) return;
    if (anchor_.utcMs && observation.monotonicMs <= anchor_.monotonicMs) return;

    const auto expected = projectedUtc(anchor_, observation.monotonicMs);
    const bool jump = expected && std::llabs(observation.utcMs - expected) > jumpToleranceMs_;
    const bool farFromSaved = !expected && lowerBoundMs_ &&
        observation.utcMs - lowerBoundMs_ > static_cast<int64_t>(coldAdvanceMs_);
    if (jump || farFromSaved) {
        const auto candidateExpected = projectedUtc(candidate_, observation.monotonicMs);
        if (!candidateExpected || candidate_.monotonicMs >= observation.monotonicMs ||
            std::llabs(observation.utcMs - candidateExpected) > jumpToleranceMs_) {
            candidate_ = observation;
            return;
        }
    }

    anchor_ = observation;
    candidate_ = {};
}

SampleTime ClockModel::timeAt(uint64_t monotonicMs) const {
    const auto utcMs = projectedUtc(anchor_, monotonicMs);
    return {utcMs >= lowerBoundMs_ ? utcMs : 0, monotonicMs};
}

ClockStatus ClockModel::status(uint64_t monotonicMs) const {
    if (!timeAt(monotonicMs).utcMs) return ClockStatus::Waiting;
    if (candidate_.utcMs || monotonicMs - anchor_.monotonicMs > 2ULL * resyncMs_) {
        return ClockStatus::Holdover;
    }
    return ClockStatus::Synced;
}
