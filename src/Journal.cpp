#include "Journal.hpp"

#include "Settings.hpp"

#include <cstddef>

namespace {
constexpr uint32_t Version = 1;

uint32_t checksum(const JournalSlot& slot) {
    const auto* bytes = reinterpret_cast<const uint8_t*>(&slot);
    constexpr auto checksumOffset = offsetof(JournalSlot, checksum);
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < sizeof(slot); ++i) {
        if (i >= checksumOffset && i < checksumOffset + sizeof(slot.checksum)) continue;
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
        }
    }
    return ~crc;
}
}

JournalSlot sealRecord(const DayRecord& record, uint32_t fingerprint, uint32_t sequence) {
    JournalSlot slot{};
    slot.version = Version;
    slot.fingerprint = fingerprint;
    slot.sequence = sequence;
    slot.record = record;
    slot.checksum = checksum(slot);
    return slot;
}

bool validSlot(const JournalSlot& slot, uint32_t fingerprint) {
    return slot.version == Version && slot.fingerprint == fingerprint &&
           slot.checksum == checksum(slot) && validDayRecord(slot.record);
}

bool newerSequence(uint32_t candidate, uint32_t old) {
    const uint32_t difference = candidate - old;
    return difference && difference < 0x80000000u;
}

uint32_t siteFingerprint() {
    uint32_t hash = 2166136261u;
    for (const auto* setting : {cfg::FroniusIp, cfg::MeterSerial, cfg::PosixTz}) {
        for (; *setting; ++setting) hash = (hash ^ static_cast<uint8_t>(*setting)) * 16777619u;
        hash = hash * 16777619u;
    }
    for (const uint32_t number : {static_cast<uint32_t>(cfg::ApiPort),
                                  static_cast<uint32_t>(cfg::UseInverterTotalForPv),
                                  static_cast<uint32_t>(cfg::BatteryInstalled),
                                  static_cast<uint32_t>(cfg::Simulation),
                                  static_cast<uint32_t>(cfg::GridPowerFallback),
                                  static_cast<uint32_t>(cfg::AllowMissingMeterLocation)}) {
        hash = (hash ^ number) * 16777619u;
    }
    return hash;
}
