#pragma once

#include <cstdint>

class DebouncedContact {
public:
    // The CrowPanel dial exposes two direction contacts, not an A/B encoder.
    // Accept the press once, then require a stable release before another step.
    bool update(bool pressed, uint32_t now, uint32_t settleMs) {
        if (pressed != raw_) {
            raw_ = pressed;
            changedAt_ = now;
        }
        if (pressed == stable_ || now - changedAt_ < settleMs) return false;
        stable_ = pressed;
        return stable_;
    }

private:
    uint32_t changedAt_{};
    bool raw_{};
    bool stable_{};
};
