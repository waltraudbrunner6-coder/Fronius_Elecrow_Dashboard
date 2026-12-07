#include "DayEnergy.hpp"

#include "Settings.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {
constexpr size_t index(Daily value) { return static_cast<size_t>(value); }
constexpr size_t index(Counter value) { return static_cast<size_t>(value); }
constexpr Daily gridEstimate(Counter source) {
    return source == Counter::Import ? Daily::ImportEstimate : Daily::ExportEstimate;
}
constexpr Daily rateMetrics[] = {Daily::Pv, Daily::House, Daily::DirectPv,
                                 Daily::MatchedHouse, Daily::LocalSupply,
                                 Daily::ImportEstimate, Daily::ExportEstimate};
constexpr double MsPerHour = 3600000.0;
constexpr double MaxLifetimeWh = 1e12;
constexpr double MaxDailyWh = 2e6;

bool continuous(SampleTime from, SampleTime to) {
    if (!from.utcMs || to.utcMs <= from.utcMs || to.monotonicMs <= from.monotonicMs) return false;
    const auto monotonic = static_cast<int64_t>(to.monotonicMs - from.monotonicMs);
    const auto wall = to.utcMs - from.utcMs;
    return monotonic <= cfg::IntegrationGapMs && std::llabs(wall - monotonic) <= 2000;
}

void add(DayValue& value, double wh, int64_t at, uint8_t flags = 0) {
    value.value += wh;
    value.updatedMs = at;
    value.quality |= Known | flags;
}

bool plausibleDelta(CounterPoint from, CounterPoint to, double maxW, uint32_t reportLagMs) {
    if (to.utcMs <= from.utcMs || to.wh < from.wh) return false;
    const auto duration = std::max<int64_t>(to.utcMs - from.utcMs, reportLagMs);
    return to.wh - from.wh <= 5.0 + maxW * duration / MsPerHour;
}

bool validDayValue(const DayValue& value, const DayRecord& record, double maxValue) {
    if (value.quality & ~(Known | Estimated | Partial)) return false;
    if (!std::isfinite(value.value) || value.value < 0 || value.value > maxValue) return false;
    if (!(value.quality & Known)) return value.value == 0 && value.updatedMs == 0;
    return value.updatedMs >= record.day.startMs &&
           value.updatedMs < record.day.endMs && value.updatedMs <= record.lastSampleMs;
}
}

bool validDayRecord(const DayRecord& record) {
    const auto day = localDay(record.day.startMs);
    if (!day.key || day.key != record.day.key || day.startMs != record.day.startMs ||
        day.endMs != record.day.endMs || record.lastSampleMs < day.startMs ||
        record.lastSampleMs >= day.endMs) return false;

    for (const auto& value : record.values) {
        if (!validDayValue(value, record, MaxDailyWh)) return false;
    }
    const auto& matched = record.values[index(Daily::MatchedHouse)];
    const auto& local = record.values[index(Daily::LocalSupply)];
    if (matched.updatedMs != local.updatedMs || local.value > matched.value + 0.001) return false;
    for (const auto& point : record.counters) {
        if (!std::isfinite(point.wh) || point.wh < 0 || point.wh > MaxLifetimeWh) return false;
        if (point.utcMs) {
            if (!plausibleUtc(point.utcMs) || point.utcMs > record.lastSampleMs) return false;
        } else if (point.wh) {
            return false;
        }
    }
    if (!validDayValue(record.peak, record, cfg::MaxPvW)) return false;
    for (const auto watts : record.history) {
        if (watts != EmptyBin && watts > std::lround(cfg::MaxPvW)) return false;
    }
    return true;
}

bool DayEnergy::restore(const DayRecord& saved) {
    if (!validDayRecord(saved)) return false;
    record_ = saved;
    previousRates_ = {};
    pendingCounters_ = {};
    previousPeak_ = {};
    dirty_ = false;
    // The restart interrupts sampled series. Cumulative meters can still close the gap.
    for (const auto metric : rateMetrics) {
        if (metric == Daily::Pv && cfg::UseInverterTotalForPv) continue;
        if (record_.values[index(metric)].quality & Known) markPartial(record_.values[index(metric)]);
    }
    if (record_.peak.quality & Known) markPartial(record_.peak);
    if constexpr (cfg::GridPowerFallback) {
        // Older firmware may have saved a baseline and an estimate before the first counter delta.
        for (const auto source : {Counter::Import, Counter::Export}) {
            const auto metric = source == Counter::Import ? Daily::Import : Daily::Export;
            const auto baseline = record_.counters[index(source)].utcMs;
            if (!(record_.values[index(metric)].quality & Known) && baseline > record_.day.startMs) {
                keepGridEstimate(source, metric, baseline);
            }
        }
    }
    return true;
}

bool DayEnergy::advance(SampleTime now) {
    if (!now.utcMs || now.utcMs < record_.lastSampleMs) return false;
    if (now.utcMs >= record_.day.startMs && now.utcMs < record_.day.endMs) return true;
    const auto day = localDay(now.utcMs);
    if (!day.key || day.key <= record_.day.key) return false;

    const auto counters = record_.counters;
    record_ = {};
    record_.day = day;
    record_.lastSampleMs = day.startMs;
    record_.counters = counters;
    record_.history.fill(EmptyBin);
    dirty_ = true;
    return true;
}

void DayEnergy::markPartial(DayValue& value) {
    if (!(value.quality & Partial)) {
        value.quality |= Partial;
        dirty_ = true;
    }
}

bool DayEnergy::tick(SampleTime now) {
    if (!advance(now)) return false;
    for (const auto metric : rateMetrics) {
        if (metric == Daily::Pv && cfg::UseInverterTotalForPv) continue;
        auto& previous = previousRates_[index(metric)];
        if (previous.watts.valid &&
            elapsedMs(now.monotonicMs, previous.time.monotonicMs) > cfg::IntegrationGapMs) {
            previous = {};
            markPartial(record_.values[index(metric)]);
        }
    }
    if (previousPeak_.utcMs &&
        elapsedMs(now.monotonicMs, previousPeak_.monotonicMs) > cfg::IntegrationGapMs) {
        previousPeak_ = {};
        markPartial(record_.peak);
    }
    return true;
}

void DayEnergy::integrate(Daily metric, Reading watts, SampleTime at) {
    auto& previous = previousRates_[index(metric)];
    auto& value = record_.values[index(metric)];
    if (!watts.valid) {
        previous = {};
        if (at.utcMs > record_.day.startMs) markPartial(value);
        return;
    }
    if (previous.watts.valid && continuous(previous.time, at)) {
        const auto start = std::max(previous.time.utcMs, record_.day.startMs);
        const auto fullDuration = at.utcMs - previous.time.utcMs;
        const double fraction = static_cast<double>(start - previous.time.utcMs) / fullDuration;
        const double startW = previous.watts.value + (watts.value - previous.watts.value) * fraction;
        const double duration = (at.monotonicMs - previous.time.monotonicMs) * (1.0 - fraction);
        add(value, (startW + watts.value) * 0.5 * duration / MsPerHour, at.utcMs, Estimated);
        dirty_ = true;
    } else if (at.utcMs > record_.day.startMs) {
        markPartial(value);
    }
    previous = {watts, at};
}

void DayEnergy::integrateGrid(Counter source, Reading watts, SampleTime at) {
    const auto estimate = gridEstimate(source);
    if (record_.counters[index(source)].utcMs < record_.day.startMs) {
        integrate(estimate, watts, at);
    } else {
        // Keep the latest rate so an outage spanning midnight can start a new estimate.
        previousRates_[index(estimate)] = {watts, at};
    }
}

void DayEnergy::keepGridEstimate(Counter source, Daily metric, int64_t baselineMs) {
    const auto& estimate = record_.values[index(gridEstimate(source))];
    // A legacy estimate or one accumulated while verifying a reset may already cover the first delta.
    if ((estimate.quality & Known) && estimate.updatedMs <= baselineMs) {
        add(record_.values[index(metric)], estimate.value, baselineMs, Estimated | Partial);
        dirty_ = true;
    }
}

bool DayEnergy::counter(Counter source, Daily metric, Reading wh, SampleTime at,
                        double maxW, uint32_t boundaryMs, uint32_t reportLagMs) {
    if (!wh.valid) return false;
    auto& value = record_.values[index(metric)];
    auto& previous = record_.counters[index(source)];
    auto& pending = pendingCounters_[index(source)];
    const CounterPoint current{wh.value, at.utcMs};
    if (at.utcMs <= previous.utcMs) return false;
    auto baseline = previous;
    if (previous.utcMs && !plausibleDelta(previous, current, maxW, reportLagMs)) {
        if (!pending.utcMs || !plausibleDelta(pending, current, maxW, reportLagMs)) {
            pending = current;
            return false;
        }
        // Two matching readings on the new scale. Resume without the discontinuity.
        markPartial(value);
        baseline = pending;
    }

    const auto start = record_.day.startMs;
    const auto duration = current.utcMs - baseline.utcMs;
    const bool crossesMidnight = baseline.utcMs && baseline.utcMs < start && duration <= boundaryMs;
    if (previous.utcMs < start && at.utcMs > start && !crossesMidnight) {
        markPartial(value);
        if (cfg::GridPowerFallback && source != Counter::Pv && baseline.utcMs != start) {
            // Count the power estimate only up to the point from which the meter delta starts.
            const auto takeover = baseline.utcMs >= start ? baseline.utcMs : at.utcMs;
            if (takeover == at.utcMs) {
                const auto estimate = gridEstimate(source);
                const auto last = previousRates_[index(estimate)];
                if (last.watts.valid && continuous(last.time, at)) integrate(estimate, last.watts, at);
            }
            keepGridEstimate(source, metric, takeover);
        }
    }
    const double delta = current.wh - baseline.wh;
    if (baseline.utcMs >= start) {
        add(value, delta, at.utcMs, reportLagMs ? Estimated : 0);
    } else if (crossesMidnight && at.utcMs > start) {
        const double fraction = static_cast<double>(current.utcMs - start) / duration;
        add(value, delta * fraction, at.utcMs, Estimated);
    }
    previous = current;
    pending = {};
    dirty_ = true;
    return true;
}

void DayEnergy::trackPv(Reading watts, SampleTime at) {
    auto& peak = record_.peak;
    if (!watts.valid) {
        previousPeak_ = {};
        if (at.utcMs > record_.day.startMs) markPartial(peak);
        return;
    }
    if (!continuous(previousPeak_, at) && at.utcMs > record_.day.startMs) markPartial(peak);
    previousPeak_ = at;
    peak.value = std::max(peak.value, watts.value);
    peak.updatedMs = at.utcMs;
    peak.quality |= Known;

    const size_t bin = (at.utcMs - record_.day.startMs) / HistoryBinMs;
    if (bin < record_.history.size()) {
        auto& stored = record_.history[bin];
        const auto measured = static_cast<uint16_t>(std::lround(watts.value));
        stored = stored == EmptyBin ? measured : std::max(stored, measured);
    }
    dirty_ = true;
}

void DayEnergy::flow(SampleTime at, const FlowData& data) {
    if (!advance(at)) return;
    if (data.pv.valid || data.house.valid || (cfg::GridPowerFallback && data.grid.valid) ||
        (cfg::UseInverterTotalForPv && data.inverterTotal.valid)) {
        record_.lastSampleMs = at.utcMs;
    }
    if (cfg::UseInverterTotalForPv) {
        counter(Counter::Pv, Daily::Pv, data.inverterTotal, at, cfg::MaxPvW,
                cfg::PvCounterBoundaryMs, cfg::PvCounterReportLagMs);
    } else {
        integrate(Daily::Pv, data.pv, at);
    }
    integrate(Daily::House, data.house, at);
    trackPv(data.pv, at);
    if constexpr (cfg::GridPowerFallback) {
        const auto import = data.grid.valid ? Reading::of(std::max(0.0, data.grid.value)) : Reading{};
        const auto exportPower = data.grid.valid ? Reading::of(std::max(0.0, -data.grid.value)) : Reading{};
        integrateGrid(Counter::Import, import, at);
        integrateGrid(Counter::Export, exportPower, at);
    }

    Reading matchedHouse;
    Reading localSupply;
    Reading directPv;
    if (data.house.valid && data.house.value == 0) {
        matchedHouse = localSupply = Reading::of(0);
    } else if (data.house.valid && data.grid.valid) {
        matchedHouse = data.house;
        const double import = std::max(0.0, data.grid.value);
        localSupply = Reading::of(std::max(0.0, data.house.value - import));
    }

    if ((data.pv.valid && data.pv.value == 0) || (localSupply.valid && localSupply.value == 0)) {
        directPv = Reading::of(0);
    } else if (data.pv.valid && localSupply.valid && (data.battery.valid || !cfg::BatteryInstalled)) {
        const double discharge = data.battery.valid ? std::max(0.0, data.battery.value) : 0.0;
        directPv = Reading::of(std::clamp(localSupply.value - discharge, 0.0, data.pv.value));
    }
    integrate(Daily::DirectPv, directPv, at);
    integrate(Daily::MatchedHouse, matchedHouse, at);
    integrate(Daily::LocalSupply, localSupply, at);
}

bool DayEnergy::meter(SampleTime at, const MeterData& data) {
    if (!advance(at)) return true;
    if (data.importWh.valid || data.exportWh.valid) record_.lastSampleMs = at.utcMs;
    const bool imported = counter(Counter::Import, Daily::Import, data.importWh, at, cfg::MaxGridW,
                                  cfg::MeterBoundaryMs, 0);
    const bool exported = counter(Counter::Export, Daily::Export, data.exportWh, at, cfg::MaxGridW,
                                  cfg::MeterBoundaryMs, 0);
    return imported && exported;
}

DayView DayEnergy::view(SampleTime now) const {
    DayView result{record_.day, record_.values, record_.peak, {}, record_.history};
    const auto& house = record_.values[index(Daily::MatchedHouse)];
    const auto& supply = record_.values[index(Daily::LocalSupply)];
    if ((house.quality & Known) && (supply.quality & Known) && house.value > 0.01) {
        result.autonomy = {100.0 * std::clamp(supply.value / house.value, 0.0, 1.0), house.updatedMs,
                           static_cast<uint8_t>(house.quality | supply.quality)};
    }

    // Loss of the meter is visible in the dashboard. Temporarily mark
    // old counter values as partial, without losing coverage if the counters return.
    for (const auto metric : {Daily::Import, Daily::Export, Daily::Pv}) {
        if (metric == Daily::Pv && !cfg::UseInverterTotalForPv) continue;
        auto& value = result.values[index(metric)];
        const int64_t limit = metric == Daily::Pv ? cfg::FlowMaxAgeMs : cfg::MeterMaxAgeMs;
        if ((value.quality & Known) && now.utcMs - value.updatedMs > limit) value.quality |= Partial;
    }
    if constexpr (cfg::GridPowerFallback) {
        auto& imported = result.values[index(Daily::Import)];
        auto& exported = result.values[index(Daily::Export)];
        if (!(imported.quality & Known) && record_.counters[index(Counter::Import)].utcMs < record_.day.startMs) {
            imported = result.values[index(Daily::ImportEstimate)];
        }
        if (!(exported.quality & Known) && record_.counters[index(Counter::Export)].utcMs < record_.day.startMs) {
            exported = result.values[index(Daily::ExportEstimate)];
        }
    }
    return result;
}
