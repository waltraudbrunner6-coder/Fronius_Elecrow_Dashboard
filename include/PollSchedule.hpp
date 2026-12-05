#pragma once

#include <cstdint>

enum class Endpoint : uint8_t { None, Flow, Meter };

class PollSchedule {
public:
    PollSchedule(uint32_t flowMs, uint32_t meterMs, uint32_t retryMs, uint32_t spacingMs)
        : flowMs_(flowMs), meterMs_(meterMs), retryMs_(retryMs), spacingMs_(spacingMs) {}

    Endpoint next(uint64_t now) const {
        if (started_ && now < lastStart_ + spacingMs_) return Endpoint::None;
        if (firstFlow_) return Endpoint::Flow;
        if (now >= meterDue_) return Endpoint::Meter;
        return now >= flowDue_ ? Endpoint::Flow : Endpoint::None;
    }

    void started(Endpoint endpoint, uint64_t now) {
        started_ = true;
        lastStart_ = now;
        if (endpoint == Endpoint::Flow) firstFlow_ = false;
    }

    void finished(Endpoint endpoint, bool available, uint64_t now) {
        const uint64_t retryAt = available ? 0 : now + retryMs_;
        if (endpoint == Endpoint::Flow) {
            flowDue_ = available ? lastStart_ + flowMs_ : retryAt;
        } else {
            meterDue_ = available ? lastStart_ + meterMs_ : retryAt;
        }
    }

    void reconnected() {
        firstFlow_ = true;
        flowDue_ = meterDue_ = 0;
    }

private:
    uint32_t flowMs_;
    uint32_t meterMs_;
    uint32_t retryMs_;
    uint32_t spacingMs_;
    uint64_t lastStart_{};
    uint64_t flowDue_{};
    uint64_t meterDue_{};
    bool started_{};
    bool firstFlow_{true};
};
