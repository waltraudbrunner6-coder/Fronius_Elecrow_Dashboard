#pragma once

#include "DayEnergy.hpp"

#include <cstdint>

struct JournalSlot {
    uint32_t version{};
    uint32_t fingerprint{};
    uint32_t sequence{};
    uint32_t checksum{};
    DayRecord record{};
};

JournalSlot sealRecord(const DayRecord& record, uint32_t fingerprint, uint32_t sequence);
bool validSlot(const JournalSlot& slot, uint32_t fingerprint);
bool newerSequence(uint32_t candidate, uint32_t old);
uint32_t siteFingerprint();
