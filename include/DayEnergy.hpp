#pragma once

#include "Measurements.hpp"
#include "TimeModel.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

inline constexpr int64_t HistoryBinMs = 5 * 60 * 1000;
inline constexpr size_t HistoryBins = 25 * 60 / 5;
inline constexpr uint16_t EmptyBin = UINT16_MAX;

enum class Daily : size_t {
    Pv, Import, Export, House, DirectPv, MatchedHouse, LocalSupply, ImportEstimate, ExportEstimate, Count
};
enum class Counter : size_t { Pv, Import, Export, Count };

enum Quality : uint8_t {
    Known = 1u << 0,
    Estimated = 1u << 1,
    Partial = 1u << 2,
};

struct DayValue {
    double value{};       // Wh, außer Tagesmaximum in W.
    int64_t updatedMs{};
    uint8_t quality{};
};

struct CounterPoint {
    double wh{};
    int64_t utcMs{};
};

struct DayRecord {
    CivilDay day{};
    int64_t lastSampleMs{};
    std::array<DayValue, static_cast<size_t>(Daily::Count)> values{};
    std::array<CounterPoint, static_cast<size_t>(Counter::Count)> counters{};
    DayValue peak{};
    std::array<uint16_t, HistoryBins> history{};
};

struct DayView {
    CivilDay day{};
    std::array<DayValue, static_cast<size_t>(Daily::Count)> values{};
    DayValue peak{};
    DayValue autonomy{};
    std::array<uint16_t, HistoryBins> history{};
};

class DayEnergy {
public:
    bool restore(const DayRecord& saved);
    bool tick(SampleTime now);
    void flow(SampleTime at, const FlowData& data);
    bool meter(SampleTime at, const MeterData& data);
    DayView view(SampleTime now) const;

    bool dirty() const { return dirty_; }
    void saved() { dirty_ = false; }
    const DayRecord& record() const { return record_; }

private:
    struct RatePoint {
        Reading watts{};
        SampleTime time{};
    };

    bool advance(SampleTime now);
    void integrate(Daily metric, Reading watts, SampleTime at);
    void integrateGrid(Counter source, Reading watts, SampleTime at);
    void keepGridEstimate(Counter source, Daily metric, int64_t baselineMs);
    bool counter(Counter source, Daily metric, Reading wh, SampleTime at,
                 double maxW, uint32_t boundaryMs, uint32_t reportLagMs);
    void trackPv(Reading watts, SampleTime at);
    void markPartial(DayValue& value);

    DayRecord record_{};
    std::array<RatePoint, static_cast<size_t>(Daily::Count)> previousRates_{};
    std::array<CounterPoint, static_cast<size_t>(Counter::Count)> pendingCounters_{};
    SampleTime previousPeak_{};
    bool dirty_{};
};

bool validDayRecord(const DayRecord& record);
