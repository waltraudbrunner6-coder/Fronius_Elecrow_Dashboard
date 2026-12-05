#include "SolarApi.hpp"

#include "Settings.hpp"

#include <ArduinoJson.h>
#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace {
constexpr double MaxCounterWh = 1e12;
constexpr double SmallNegativeNoiseW = 2.0;

Reading number(JsonVariantConst field, double min, double max) {
    if (!field.is<double>()) return {};
    const auto value = field.as<double>();
    return std::isfinite(value) && value >= min && value <= max ? Reading::of(value) : Reading{};
}

Reading nonnegative(JsonVariantConst field, double max, bool negativeSign = false) {
    auto reading = negativeSign ? number(field, -max, SmallNegativeNoiseW)
                                : number(field, -SmallNegativeNoiseW, max);
    if (reading.valid) reading.value = std::max(0.0, negativeSign ? -reading.value : reading.value);
    return reading;
}

bool textEquals(JsonVariantConst field, const char* expected) {
    const auto text = field.as<const char*>();
    return text && strcmp(text, expected) == 0;
}

bool matchesSerial(JsonVariantConst field) {
    if (field.is<const char*>()) return textEquals(field, cfg::MeterSerial);
    if (!field.is<uint64_t>()) return false;
    char serial[24];
    snprintf(serial, sizeof(serial), "%" PRIu64, field.as<uint64_t>());
    return strcmp(serial, cfg::MeterSerial) == 0;
}

bool enabled(JsonVariantConst value) {
    if (value.is<bool>()) return value.as<bool>();
    return value.is<double>() && value.as<double>() == 1;
}

struct JsonBody {
    const char* next;
    const char* end;

    int read() { return next == end ? -1 : static_cast<unsigned char>(*next++); }

    size_t readBytes(char* buffer, size_t count) {
        count = std::min(count, static_cast<size_t>(end - next));
        memcpy(buffer, next, count);
        next += count;
        return count;
    }

    bool ended() const {
        return std::all_of(next, end, [](char c) {
            return c == ' ' || c == '\t' || c == '\r' || c == '\n';
        });
    }
};

JsonObjectConst readEnvelope(const char* body, size_t length, JsonDocument& doc,
                             const JsonDocument& filter) {
    if (!length || length > MaxResponseBytes || !body) return {};
    JsonBody reader{body, body + length};
    if (deserializeJson(doc, reader, DeserializationOption::Filter(filter),
                        DeserializationOption::NestingLimit(12)) || !reader.ended()) return {};
    const auto status = doc["Head"]["Status"]["Code"].as<JsonVariantConst>();
    if (!status.is<int>() || status.as<int>() != 0) return {};
    return doc["Body"]["Data"].as<JsonObjectConst>();
}

Reading meterCounter(JsonObjectConst meter, const char* primary, const char* equivalent) {
    if (!meter[primary].isNull()) return number(meter[primary], 0, MaxCounterWh);
    return number(meter[equivalent], 0, MaxCounterWh);
}

constexpr const char* PhaseNames[] = {
    "PowerReal_P_Phase_1", "PowerReal_P_Phase_2", "PowerReal_P_Phase_3"
};
}

DataStatus parseFlow(const char* body, size_t length, FlowData& data) {
    data = {};
    JsonDocument filter;
    filter["Head"]["Status"]["Code"] = true;
    auto dataFilter = filter["Body"]["Data"].to<JsonObject>();
    auto siteFilter = dataFilter["Site"].to<JsonObject>();
    for (const auto* key : {"P_PV", "P_Load", "P_Grid", "P_Akku", "E_Total",
                             "BackupMode", "Meter_Location"}) {
        siteFilter[key] = true;
    }
    if constexpr (cfg::BatteryInstalled) {
        auto inverterFilter = dataFilter["Inverters"]["1"].to<JsonObject>();
        inverterFilter["SOC"] = true;
        inverterFilter["Battery_Mode"] = true;
    }
    JsonDocument doc;
    const auto measurements = readEnvelope(body, length, doc, filter);
    const auto site = measurements["Site"].as<JsonObjectConst>();
    if (site.isNull()) return DataStatus::Invalid;

    data.pv = nonnegative(site["P_PV"], cfg::MaxPvW);
    data.house = nonnegative(site["P_Load"], cfg::MaxHouseW, true);
    if (textEquals(site["Meter_Location"], "grid")) {
        data.grid = number(site["P_Grid"], -cfg::MaxGridW, cfg::MaxGridW);
    }
    data.battery = number(site["P_Akku"], -cfg::MaxBatteryW, cfg::MaxBatteryW);
    data.inverterTotal = number(site["E_Total"], 0, MaxCounterWh);
    if (site["BackupMode"].is<bool>()) data.backup = Reading::of(site["BackupMode"].as<bool>());
    if constexpr (cfg::BatteryInstalled) {
        // GEN24 uses device ID 1. Older firmware can report SOC 0 with no battery attached.
        const auto inverter = measurements["Inverters"]["1"].as<JsonObjectConst>();
        if (!textEquals(inverter["Battery_Mode"], "disabled")) {
            data.batterySoc = number(inverter["SOC"], 0, 100);
        }
    }

    const bool anyLive = data.pv.valid || data.house.valid || data.grid.valid ||
                         data.battery.valid || data.backup.valid || data.batterySoc.valid;
    if (!anyLive && !(cfg::UseInverterTotalForPv && data.inverterTotal.valid)) {
        return DataStatus::Invalid;
    }
    const bool complete = data.pv.valid && data.house.valid && data.grid.valid &&
                          (data.battery.valid || !cfg::BatteryInstalled) &&
                          (data.inverterTotal.valid || !cfg::UseInverterTotalForPv);
    return complete ? DataStatus::Ok : DataStatus::Incomplete;
}

DataStatus parseMeter(const char* body, size_t length, MeterData& data) {
    data = {};
    JsonDocument filter;
    filter["Head"]["Status"]["Code"] = true;
    auto meterFilter = filter["Body"]["Data"]["*"].to<JsonObject>();
    meterFilter["Details"]["Serial"] = true;
    for (const auto* key : {"Enable", "Visible", "Meter_Location_Current", "TimeStamp",
                             "EnergyReal_WAC_Plus_Absolute", "EnergyReal_WAC_Minus_Absolute",
                             "EnergyReal_WAC_Sum_Consumed", "EnergyReal_WAC_Sum_Produced"}) {
        meterFilter[key] = true;
    }
    for (const auto* key : PhaseNames) meterFilter[key] = true;

    JsonDocument doc;
    const auto meters = readEnvelope(body, length, doc, filter);
    if (meters.isNull()) return DataStatus::Invalid;

    JsonObjectConst selected;
    for (const auto entry : meters) {
        const auto candidate = entry.value().as<JsonObjectConst>();
        if (!matchesSerial(candidate["Details"]["Serial"])) continue;
        if (!selected.isNull()) return DataStatus::Invalid;
        selected = candidate;
    }
    if (selected.isNull()) return DataStatus::MissingMeter;

    if (!selected["Enable"].isNull() && !enabled(selected["Enable"])) return DataStatus::MissingMeter;
    if (!selected["Visible"].isNull() && !enabled(selected["Visible"])) return DataStatus::MeterStale;

    const auto location = selected["Meter_Location_Current"];
    if (location.isNull() ? !cfg::AllowMissingMeterLocation
                          : (!location.is<double>() || location.as<double>() != 0.0)) {
        return DataStatus::MeterLocation;
    }
    data.importWh = meterCounter(selected, "EnergyReal_WAC_Plus_Absolute", "EnergyReal_WAC_Sum_Consumed");
    data.exportWh = meterCounter(selected, "EnergyReal_WAC_Minus_Absolute", "EnergyReal_WAC_Sum_Produced");
    for (size_t phase = 0; phase < 3; ++phase) {
        data.phase[phase] = number(selected[PhaseNames[phase]], -cfg::MaxGridW / 2, cfg::MaxGridW / 2);
    }
    const auto timestamp = number(selected["TimeStamp"], 946684800, 4102444799.0);
    if (timestamp.valid && std::floor(timestamp.value) == timestamp.value) {
        data.timestamp = static_cast<int64_t>(timestamp.value);
    }
    return data.importWh.valid && data.exportWh.valid ? DataStatus::Ok : DataStatus::Incomplete;
}

bool MeterFreshness::observe(int64_t stamp, uint64_t nowMs) {
    if (!stamp) return true;
    if (stamp == timestamp_) return elapsedMs(nowMs, progressedAt_) <= cfg::StaleMs;
    if (stamp < timestamp_ && (!rollbackCandidate_ || stamp <= rollbackCandidate_)) {
        rollbackCandidate_ = stamp;
        return false;
    }
    timestamp_ = stamp;
    progressedAt_ = nowMs;
    rollbackCandidate_ = 0;
    return true;
}
