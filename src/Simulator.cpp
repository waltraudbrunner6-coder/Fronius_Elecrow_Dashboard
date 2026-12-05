#include "Simulator.hpp"

#include "Settings.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <ctime>

namespace {
enum class Situation { Normal, Missing, Offline, MeterMissing, Backup, BadResponse };

struct Stage {
    double pv;
    double house;
    double grid;
    double battery;
    double charge;
    Situation situation;
};

constexpr Stage stages[] = {
    {8200, 2200, -4500, -1200, 72.5, Situation::Normal},
    {230,   740,   520,     0, 84.0, Situation::Normal},
    {0,     670,    20,   750, 35.0, Situation::Normal},
    {0,       0,     0,     0,  0.0, Situation::Normal},
    {3800, 1040, -1700,  -950, 42.0, Situation::Missing},
    {130,  1520,  2440,  -920, 45.0, Situation::Offline},
    {5200, 1900, -2400,  -750, 52.0, Situation::MeterMissing},
    {620,  1190,     0,   690, 18.0, Situation::Backup},
    {420,  1320,   940,     0, 16.0, Situation::BadResponse},
    {3270,  840, -2130,  -210, 63.0, Situation::Normal},
};

constexpr uint64_t cycleMs = std::size(stages) * uint64_t{cfg::SimStageMs};

const Stage& stageAt(uint64_t elapsedMs) {
    return stages[elapsedMs % cycleMs / cfg::SimStageMs];
}

struct Totals {
    double pv{12000000};
    double imported{4000000};
    double exported{6000000};
};

Totals totalsAt(uint64_t elapsedMs) {
    Totals totals;
    const auto completeCycles = elapsedMs / cycleMs;
    auto remaining = elapsedMs % cycleMs;
    for (const auto& step : stages) {
        const auto part = std::min<uint64_t>(remaining, cfg::SimStageMs);
        const double hours = (completeCycles * cfg::SimStageMs + part) / 3600000.0;
        totals.pv += step.pv * hours;
        totals.imported += std::max(step.grid, 0.0) * hours;
        totals.exported += std::max(-step.grid, 0.0) * hours;
        remaining -= part;
    }
    return totals;
}
}

bool simulatedWifi(uint64_t elapsedMs) {
    return stageAt(elapsedMs).situation != Situation::Offline;
}

int simulateReply(Endpoint endpoint, uint64_t elapsedMs, char* json, size_t capacity) {
    const auto& stage = stageAt(elapsedMs);
    if (stage.situation == Situation::Offline) return -1;
    if (stage.situation == Situation::BadResponse) {
        if (endpoint == Endpoint::Meter) return 503;
        snprintf(json, capacity, "{\"Head\":");
        return 200;
    }

    const auto totals = totalsAt(elapsedMs);
    if (endpoint == Endpoint::Flow) {
        char pv[24] = "null";
        char grid[24] = "null";
        char battery[24] = "null";
        char charge[12] = "null";
        if (stage.situation != Situation::Missing) {
            snprintf(pv, sizeof(pv), "%.1f", stage.pv);
            snprintf(battery, sizeof(battery), "%.1f", stage.battery);
            snprintf(charge, sizeof(charge), "%.1f", stage.charge);
        }
        if (stage.situation != Situation::Backup) snprintf(grid, sizeof(grid), "%.1f", stage.grid);
        snprintf(json, capacity,
                 "{\"Head\":{\"Status\":{\"Code\":0}},\"Body\":{\"Data\":{\"Site\":{"
                 "\"P_PV\":%s,\"P_Load\":%.1f,\"P_Grid\":%s,\"P_Akku\":%s,"
                 "\"Meter_Location\":\"grid\",\"BackupMode\":%s,\"E_Day\":null,\"E_Total\":%.2f},"
                 "\"Inverters\":{\"1\":{\"Battery_Mode\":\"normal\",\"SOC\":%s}}}}}",
                 pv, -stage.house, grid, battery,
                 stage.situation == Situation::Backup ? "true" : "false", totals.pv, charge);
    } else {
        const char* serial = stage.situation == Situation::MeterMissing ? "000000000" : cfg::MeterSerial;
        snprintf(json, capacity,
                 "{\"Head\":{\"Status\":{\"Code\":0}},\"Body\":{\"Data\":{\"0\":{"
                 "\"Details\":{\"Serial\":\"%s\"},\"Enable\":1,\"Meter_Location_Current\":0,"
                 "\"TimeStamp\":%llu,\"EnergyReal_WAC_Plus_Absolute\":%.2f,"
                 "\"EnergyReal_WAC_Minus_Absolute\":%.2f,"
                 "\"PowerReal_P_Phase_1\":%.1f,\"PowerReal_P_Phase_2\":%.1f,\"PowerReal_P_Phase_3\":%.1f}}}}",
                 serial, static_cast<unsigned long long>(1748815020ULL + elapsedMs / 1000),
                 totals.imported, totals.exported, stage.grid * 0.4, stage.grid * 0.35, stage.grid * 0.25);
    }
    return 200;
}
