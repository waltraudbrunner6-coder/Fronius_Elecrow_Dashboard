#pragma once

#include "Journal.hpp"

#include <Preferences.h>

class DayStore {
public:
    bool load(DayRecord& day);
    bool write(const DayRecord& day);
    bool error() const { return error_; }

private:
    bool open();

    Preferences storage_;
    uint32_t fingerprint_{siteFingerprint()};
    uint32_t sequence_{};
    int current_{-1};
    bool opened_{};
    bool error_{};
};
