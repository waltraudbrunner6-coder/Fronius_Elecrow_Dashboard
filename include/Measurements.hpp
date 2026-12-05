#pragma once

#include <cmath>
#include <cstdint>

struct Reading {
    double value{};
    bool valid{};

    static Reading of(double number) { return {number, true}; }
};

struct FlowData {
    Reading pv;
    Reading house;
    Reading grid;         // + Bezug, - Einspeisung
    Reading battery;      // + Entladung, - Ladung
    Reading inverterTotal;
    Reading backup;
    Reading batterySoc;   // Ladezustand in Prozent
};

struct MeterData {
    Reading importWh;
    Reading exportWh;
    Reading phase[3];
    int64_t timestamp{};  // Fronius TimeStamp (Unix-Sekunden), optional.
};

enum class DataStatus : uint8_t {
    Waiting, Ok, Incomplete, Offline, HttpError, Invalid, MissingMeter, MeterLocation, MeterStale, Config
};

inline uint64_t elapsedMs(uint64_t now, uint64_t before) {
    return now >= before ? now - before : 0;
}
