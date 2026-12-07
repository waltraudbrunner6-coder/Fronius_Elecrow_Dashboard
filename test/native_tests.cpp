#include "DashboardPage.hpp"
#include "DayEnergy.hpp"
#include "DialInput.hpp"
#include "Journal.hpp"
#include "PollSchedule.hpp"
#include "Settings.hpp"
#include "Simulator.hpp"
#include "SolarApi.hpp"
#include "TimeModel.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <string>

namespace {
int checks = 0;

void check(bool condition, const char* expression, int line) {
    ++checks;
    if (condition) return;
    std::cerr << "Zeile " << line << ": " << expression << '\n';
    std::exit(EXIT_FAILURE);
}
#define CHECK(expression) check((expression), #expression, __LINE__)

bool near(double actual, double expected) { return std::abs(actual - expected) < 0.0001; }

int64_t midnight(int year, int month, int day) {
    tm value{};
    value.tm_year = year - 1900;
    value.tm_mon = month - 1;
    value.tm_mday = day;
    value.tm_isdst = -1;
    return static_cast<int64_t>(mktime(&value)) * 1000;
}

const int64_t dayStart = [] {
    setenv("TZ", cfg::PosixTz, 1);
    tzset();
    return midnight(2026, 6, 1);
}();

SampleTime at(int64_t ms) { return {dayStart + ms, static_cast<uint64_t>(ms + 600000)}; }
DayValue daily(const DayView& data, Daily metric) { return data.values[static_cast<size_t>(metric)]; }

FlowData flow(double pv, double house, double grid, double battery) {
    return {Reading::of(pv), Reading::of(house), Reading::of(grid), Reading::of(battery), {}, {}, {}};
}

MeterData meter(double imported, double exported) {
    MeterData data{};
    data.importWh = Reading::of(imported);
    data.exportWh = Reading::of(exported);
    return data;
}

void parsing() {
    const std::string full = R"({"Head":{"Status":{"Code":0}},"Body":{"Data":{"Site":{"P_PV":5710.75,"P_Load":-2110.5,"P_Grid":-2500,"P_Akku":-1000,"E_Day":null,"E_Total":7945123.75,"Meter_Location":"grid","BackupMode":false},"Inverters":{"1":{"Battery_Mode":"normal","SOC":72.5}}}}})";
    FlowData values;
    CHECK(parseFlow(full.data(), full.size(), values) == DataStatus::Ok);
    CHECK(near(values.pv.value, 5710.75));
    CHECK(near(values.house.value, 2110.5));
    CHECK(values.grid.value < 0 && values.battery.value < 0);
    CHECK(values.inverterTotal.valid && near(values.inverterTotal.value, 7945123.75));
    CHECK(values.backup.valid && values.backup.value == 0);
    CHECK(values.batterySoc.valid && near(values.batterySoc.value, 72.5));

    const auto parseCharge = [&](const char* charge, const char* mode) {
        auto sample = full;
        sample.replace(sample.find("72.5"), 4, charge);
        sample.replace(sample.find("normal"), 6, mode);
        CHECK(parseFlow(sample.data(), sample.size(), values) == DataStatus::Ok);
        return values.batterySoc;
    };
    const auto emptyBattery = parseCharge("0", "normal");
    CHECK(emptyBattery.valid && emptyBattery.value == 0);
    CHECK(!parseCharge("0.0", "disabled").valid);
    CHECK(!parseCharge("null", "normal").valid);
    CHECK(!parseCharge("101", "normal").valid);
    CHECK(!parseCharge("\"72\"", "normal").valid);

    const std::string sparse = R"({"Head":{"Status":{"Code":0}},"Body":{"Data":{"Site":{"P_PV":0,"P_Load":null,"P_Grid":12,"P_Akku":"0","Meter_Location":"load","BackupMode":true}}}})";
    CHECK(parseFlow(sparse.data(), sparse.size(), values) == DataStatus::Incomplete);
    CHECK(values.pv.valid && values.pv.value == 0);
    CHECK(!values.house.valid && !values.grid.valid && !values.battery.valid);
    CHECK(values.backup.valid && values.backup.value != 0);
    CHECK(!values.batterySoc.valid);

    const std::string outside = R"({"Head":{"Status":{"Code":0}},"Body":{"Data":{"Site":{"P_PV":90000000,"P_Load":150,"P_Akku":false,"P_Grid":0,"Meter_Location":"grid"}}}})";
    CHECK(parseFlow(outside.data(), outside.size(), values) == DataStatus::Incomplete);
    CHECK(!values.pv.valid && !values.house.valid && !values.battery.valid && values.grid.valid);
    CHECK(parseFlow(full.data(), full.size() - 3, values) == DataStatus::Invalid);
    const auto badTail = full + "unexpected";
    CHECK(parseFlow(badTail.data(), badTail.size(), values) == DataStatus::Invalid);
    const auto whitespace = full + " \t\r\n";
    CHECK(parseFlow(whitespace.data(), whitespace.size(), values) == DataStatus::Ok);
    auto apiError = full;
    apiError[apiError.find("Code") + 6] = '7';
    CHECK(parseFlow(apiError.data(), apiError.size(), values) == DataStatus::Invalid);
    CHECK(parseFlow(full.data(), MaxResponseBytes + 1, values) == DataStatus::Invalid);

    const std::string systemMeters = std::string(R"({"Head":{"Status":{"Code":0}},"Body":{"Data":{
        "0":{"Details":{"Serial":"000000001"},"Meter_Location_Current":0,"EnergyReal_WAC_Plus_Absolute":13},
        "7":{"Details":{"Serial":)") + cfg::MeterSerial + R"(},"Meter_Location_Current":0.0,"Enable":1,"Visible":1.0,
        "TimeStamp":1748815020.0,"PowerReal_P_Phase_1":-420,"PowerReal_P_Phase_2":0,
        "PowerReal_P_Phase_3":null,"EnergyReal_WAC_Plus_Absolute":6254424.24,
        "EnergyReal_WAC_Sum_Produced":8419321.52}}}})";
    MeterData meters;
    CHECK(parseMeter(systemMeters.data(), systemMeters.size(), meters) == DataStatus::Ok);
    CHECK(near(meters.importWh.value, 6254424.24) && near(meters.exportWh.value, 8419321.52));
    CHECK(meters.phase[0].value == -420 && meters.phase[1].valid && !meters.phase[2].valid);
    CHECK(meters.timestamp == 1748815020);
    auto mismatch = systemMeters;
    mismatch.replace(mismatch.find(cfg::MeterSerial), strlen(cfg::MeterSerial), "999999999");
    CHECK(parseMeter(mismatch.data(), mismatch.size(), meters) == DataStatus::MissingMeter);
    auto wrongLocation = systemMeters;
    wrongLocation[wrongLocation.find("0.0,")] = '1';
    CHECK(parseMeter(wrongLocation.data(), wrongLocation.size(), meters) == DataStatus::MeterLocation);
    auto invisible = systemMeters;
    invisible[invisible.find("Visible") + 9] = '0';
    CHECK(parseMeter(invisible.data(), invisible.size(), meters) == DataStatus::MeterStale);
    auto wrongCounter = systemMeters;
    wrongCounter.replace(wrongCounter.find("6254424.24"), strlen("6254424.24"), "-6254424.24");
    CHECK(parseMeter(wrongCounter.data(), wrongCounter.size(), meters) == DataStatus::Incomplete);
    CHECK(!meters.importWh.valid && meters.exportWh.valid);

    MeterFreshness freshness;
    CHECK(freshness.observe(1000, 100));
    CHECK(!freshness.observe(1000, 100 + cfg::StaleMs + 1));
    CHECK(!freshness.observe(50, 100 + cfg::StaleMs + 2));
    CHECK(freshness.observe(51, 100 + cfg::StaleMs + 3));
}

void batteryAndZero() {
    DayEnergy energy;
    const auto use = flow(4000, 2400, -600, -1000);
    energy.flow(at(0), use);
    energy.flow(at(10000), use);
    auto view = energy.view(at(10000));
    CHECK(near(daily(view, Daily::Pv).value, 4000.0 / 360.0));
    CHECK(near(daily(view, Daily::DirectPv).value, 2400.0 / 360.0));
    CHECK(near(daily(view, Daily::House).value, 2400.0 / 360.0));
    CHECK(near(daily(view, Daily::Export).value, 600.0 / 360.0));
    CHECK((daily(view, Daily::Import).quality & (Known | Estimated)) == (Known | Estimated));
    CHECK(near(view.autonomy.value, 100));
    CHECK(view.peak.value == 4000 && view.history[0] == 4000);

    DayEnergy discharge;
    const auto night = flow(0, 1000, 250, 800);
    discharge.flow(at(0), night);
    discharge.flow(at(10000), night);
    view = discharge.view(at(10000));
    CHECK((daily(view, Daily::Pv).quality & Known) && daily(view, Daily::Pv).value == 0);
    CHECK(near(view.autonomy.value, 75.0));
    CHECK(daily(view, Daily::DirectPv).value == 0);
    CHECK(view.history[0] == 0 && view.history[1] == EmptyBin);

    DayEnergy stationary;
    stationary.flow(at(0), flow(0, 0, 0, 0));
    stationary.flow(at(5000), flow(0, 0, 0, 0));
    CHECK(stationary.view(at(5000)).autonomy.quality == 0);

    DayEnergy chargingFromGrid;
    chargingFromGrid.flow(at(0), flow(0, 500, 3000, -2300));
    chargingFromGrid.flow(at(10000), flow(0, 500, 3000, -2300));
    view = chargingFromGrid.view(at(10000));
    CHECK(near(daily(view, Daily::House).value, 500.0 / 360.0));
    CHECK(near(view.autonomy.value, 0.0));

    DayEnergy unknownStorage;
    auto partial = flow(1000, 700, 0, 0);
    partial.battery = {};
    unknownStorage.flow(at(0), partial);
    unknownStorage.flow(at(5000), partial);
    view = unknownStorage.view(at(5000));
    CHECK(!(daily(view, Daily::DirectPv).quality & Known));
    CHECK(near(view.autonomy.value, 100));

    DayEnergy knownNight;
    FlowData darkness;
    darkness.pv = Reading::of(0);
    knownNight.flow(at(0), darkness);
    knownNight.flow(at(5000), darkness);
    const auto directNight = daily(knownNight.view(at(5000)), Daily::DirectPv);
    CHECK((directNight.quality & Known) && directNight.value == 0);
}

void outageAndRestart() {
    DayEnergy energy;
    energy.meter(at(0), meter(10000, 20000));
    energy.flow(at(0), flow(8000, 2000, -4000, -1500));
    energy.flow(at(5000), flow(8000, 2000, -4000, -1500));
    CHECK(energy.meter(at(30000), meter(10010, 20020)));
    const auto initial = energy.view(at(30000));
    CHECK(daily(initial, Daily::Import).value == 10);
    CHECK(daily(initial, Daily::Export).value == 20);  // The meter covers the day from midnight.

    const auto saved = sealRecord(energy.record(), siteFingerprint(), UINT32_MAX);
    CHECK(validSlot(saved, siteFingerprint()));
    auto broken = saved;
    broken.record.values[0].value += 1;
    CHECK(!validSlot(broken, siteFingerprint()));
    CHECK(!validSlot(saved, siteFingerprint() + 1));
    CHECK(newerSequence(0, UINT32_MAX) && !newerSequence(UINT32_MAX, 0));
    CHECK(!newerSequence(0, 0));

    DayEnergy recovered;
    CHECK(recovered.restore(saved.record));
    CHECK(!recovered.tick({}));
    CHECK(recovered.record().day.key == 20260601);
    CHECK(recovered.meter(at(600000), meter(10151, 20470)));
    recovered.flow(at(600000), flow(600, 800, 200, 0));
    auto view = recovered.view(at(600000));
    CHECK(daily(view, Daily::Import).value == 151);
    CHECK(daily(view, Daily::Export).value == 470);
    CHECK(!(daily(view, Daily::Import).quality & Partial));
    CHECK(daily(view, Daily::Pv).quality & Partial);
    CHECK(daily(view, Daily::Pv).value == daily(initial, Daily::Pv).value);
    CHECK(view.peak.value == 8000);
    CHECK(view.history[0] == 8000 && view.history[1] == EmptyBin && view.history[2] == 600);
    CHECK(!recovered.tick(at(100)));
    CHECK(recovered.record().lastSampleMs == at(600000).utcMs);
}

void meterDiscontinuities() {
    DayEnergy energy;
    energy.meter(at(0), meter(50000, 70000));
    CHECK(energy.meter(at(30000), meter(50020, 70000)));
    CHECK(!energy.meter(at(60000), meter(9900000, 70010)));  // Isolated excessive jump.
    CHECK(energy.meter(at(90000), meter(50060, 70025)));
    auto data = energy.view(at(90000));
    CHECK(daily(data, Daily::Import).value == 60);
    CHECK(!(daily(data, Daily::Import).quality & Partial));
    CHECK(!energy.meter(at(120000), meter(20, 70030)));  // Counter reset.
    CHECK(energy.meter(at(150000), meter(40, 70040)));
    data = energy.view(at(150000));
    CHECK(daily(data, Daily::Import).value == 80);
    CHECK(daily(data, Daily::Import).quality & Partial);
    CHECK(daily(data, Daily::Export).value == 40);

    DayEnergy startup;
    startup.meter(at(3600000), meter(10000, 10000));
    CHECK(!(daily(startup.view(at(3600000)), Daily::Import).quality & Known));
    startup.meter(at(3630000), meter(10012, 10004));
    data = startup.view(at(3630000));
    CHECK(daily(data, Daily::Import).value == 12);
    CHECK(daily(data, Daily::Import).quality & Partial);
}

void gridEstimateTakeover() {
    constexpr int64_t FirstBaseline = 4 * 3600000;
    const auto sample = flow(0, 1000, 1000, 0);
    DayEnergy energy;
    for (int64_t elapsed = 0; elapsed <= FirstBaseline; elapsed += cfg::FlowPollMs) {
        energy.flow(at(elapsed), sample);
    }
    CHECK(near(daily(energy.view(at(FirstBaseline)), Daily::Import).value, 4000));
    CHECK(energy.meter(at(FirstBaseline), meter(504000, 70000)));
    const auto baseline = energy.record();
    CHECK(near(daily(energy.view(at(FirstBaseline)), Daily::Import).value, 4000));

    const auto second = at(FirstBaseline + 300000);
    energy.flow(second, sample);
    CHECK(energy.meter(second, meter(504083, 70000)));
    const auto mixed = daily(energy.view(second), Daily::Import);
    CHECK(near(mixed.value, 4083));
    CHECK(mixed.quality == (Known | Estimated | Partial));
    const auto slot = sealRecord(energy.record(), siteFingerprint(), 1);
    CHECK(validSlot(slot, siteFingerprint()));

    DayEnergy resumed;
    CHECK(resumed.restore(slot.record));
    CHECK(resumed.meter(at(FirstBaseline + 600000), meter(504160, 70000)));
    CHECK(near(daily(resumed.view(at(FirstBaseline + 600000)), Daily::Import).value, 4160));

    auto legacy = baseline;
    legacy.values[static_cast<size_t>(Daily::Import)] = {0, 0, Partial};
    CHECK(resumed.restore(legacy));
    CHECK(resumed.meter(second, meter(504083, 70000)));
    CHECK(near(daily(resumed.view(second), Daily::Import).value, 4083));

    auto& legacyEstimate = legacy.values[static_cast<size_t>(Daily::ImportEstimate)];
    legacy.lastSampleMs = legacyEstimate.updatedMs = second.utcMs;
    legacyEstimate.value += 83;
    CHECK(resumed.restore(legacy));
    CHECK(resumed.meter(second, meter(504083, 70000)));
    CHECK(near(daily(resumed.view(second), Daily::Import).value, 83));  // Only the nonoverlapping delta is usable.

    DayEnergy exportEstimate;
    const auto exportFlow = flow(2000, 200, -1800, 0);
    exportEstimate.flow(at(0), exportFlow);
    exportEstimate.flow(at(300000), exportFlow);
    CHECK(exportEstimate.meter(at(304000), meter(50000, 70000)));
    exportEstimate.flow(at(600000), exportFlow);
    CHECK(exportEstimate.meter(at(604000), meter(50000, 70150)));
    CHECK(near(daily(exportEstimate.view(at(604000)), Daily::Export).value, 302));

    DayEnergy midnightMeter;
    midnightMeter.meter(at(-150000), meter(504000, 70000));
    midnightMeter.flow(at(0), sample);
    midnightMeter.flow(at(120000), sample);
    CHECK(midnightMeter.meter(at(150000), meter(504100, 70000)));
    CHECK(near(daily(midnightMeter.view(at(150000)), Daily::Import).value, 50));
}

void powerAtRegularCadence() {
    DayEnergy energy;
    const auto sample = flow(1200, 600, 0, 0);
    energy.flow(at(0), sample);
    CHECK(energy.tick(at(cfg::FlowPollMs - 1)));
    energy.flow(at(cfg::FlowPollMs), sample);
    const auto value = daily(energy.view(at(cfg::FlowPollMs)), Daily::Pv);
    CHECK(near(value.value, 1200.0 * cfg::FlowPollMs / 3600000));
    CHECK(value.quality == (Known | Estimated));
    const auto afterGap = at(int64_t{cfg::FlowPollMs} + cfg::IntegrationGapMs + 1);
    CHECK(energy.tick(afterGap));
    CHECK(daily(energy.view(afterGap), Daily::Pv).quality & Partial);
}

void dayBoundaries() {
    DayEnergy nearBoundary;
    const auto halfMeterInterval = static_cast<int64_t>(cfg::MeterPollMs / 2);
    nearBoundary.meter(at(-halfMeterInterval), meter(40000, 60000));
    nearBoundary.flow(at(-5000), flow(720, 360, 0, 0));
    CHECK(nearBoundary.tick(at(0)));
    CHECK(nearBoundary.record().day.key == 20260601);
    CHECK(nearBoundary.meter(at(halfMeterInterval), meter(40020, 60000)));
    const auto afterGap = at(std::max<int64_t>(cfg::IntegrationGapMs, halfMeterInterval + 1));
    nearBoundary.flow(afterGap, flow(720, 360, 0, 0));
    auto data = nearBoundary.view(afterGap);
    CHECK(near(daily(data, Daily::Import).value, 10));
    CHECK(daily(data, Daily::Import).quality & Estimated);
    // The sample beyond the configured tolerance is not integrated.
    CHECK(!(daily(data, Daily::Pv).quality & Known));

    DayEnergy continuous;
    continuous.flow(at(-5000), flow(720, 360, 0, 0));
    continuous.flow(at(5000), flow(720, 360, 0, 0));
    data = continuous.view(at(5000));
    CHECK(near(daily(data, Daily::Pv).value, 1.0));
    CHECK(!(daily(data, Daily::Pv).quality & Partial));
    CHECK(data.history[0] == 720);

    DayEnergy gap;
    gap.meter(at(-160000), meter(40000, 60000));
    gap.meter(at(3600000), meter(41000, 60300));
    CHECK(!(daily(gap.view(at(3600000)), Daily::Import).quality & Known));
    gap.meter(at(3630000), meter(41010, 60300));
    data = gap.view(at(3630000));
    CHECK(daily(data, Daily::Import).value == 10);
    CHECK(daily(data, Daily::Import).quality & Partial);

    const auto spring = localDay(midnight(2026, 3, 29));
    const auto autumn = localDay(midnight(2026, 10, 25));
    CHECK(spring.endMs - spring.startMs == 23 * 3600000LL);
    CHECK(autumn.endMs - autumn.startMs == 25 * 3600000LL);
    CHECK(localDay(autumn.endMs - 1).key == 20261025);
    CHECK(localDay(autumn.endMs).key == 20261026);
}

void manualRefresh() {
    constexpr uint64_t Interval = 300000;
    constexpr uint64_t Spacing = 4000;
    constexpr uint64_t PressedAt = 60000;
    PollSchedule p(Interval, Interval, 10000, Spacing);
    p.started(Endpoint::Flow, 0);
    p.finished(Endpoint::Flow, true, 100);
    CHECK(p.next(Spacing) == Endpoint::Meter);
    p.started(Endpoint::Meter, Spacing);
    p.finished(Endpoint::Meter, true, Spacing + 100);
    CHECK(p.next(PressedAt) == Endpoint::None);
    CHECK(p.next(Interval - 1) == Endpoint::None);
    CHECK(p.next(Interval) == Endpoint::Flow);

    p.requestRefresh();
    CHECK(p.next(PressedAt) == Endpoint::Flow);
    p.started(Endpoint::Flow, PressedAt);
    p.finished(Endpoint::Flow, true, PressedAt + 100);
    p.requestRefresh();
    CHECK(p.next(PressedAt + Spacing - 1) == Endpoint::None);
    CHECK(p.next(PressedAt + Spacing) == Endpoint::Meter);
    p.started(Endpoint::Meter, PressedAt + Spacing);
    p.finished(Endpoint::Meter, true, PressedAt + Spacing + 100);
    const auto followUpFlow = PressedAt + 2 * Spacing;
    CHECK(p.next(followUpFlow - 1) == Endpoint::None);
    CHECK(p.next(followUpFlow) == Endpoint::Flow);
    p.started(Endpoint::Flow, followUpFlow);
    p.finished(Endpoint::Flow, true, followUpFlow + 100);
    CHECK(p.next(followUpFlow + Spacing) == Endpoint::Meter);
    p.started(Endpoint::Meter, followUpFlow + Spacing);
    p.finished(Endpoint::Meter, true, followUpFlow + Spacing + 100);
    CHECK(p.next(followUpFlow + Interval - 1) == Endpoint::None);
    CHECK(p.next(followUpFlow + Interval) == Endpoint::Flow);
}

void clocksAndControls() {
    ClockModel clock(5000, 3600000, cfg::NtpColdAdvanceMs);
    clock.setLowerBound(dayStart + 123000);
    CHECK(!clock.timeAt(1000).utcMs);
    clock.synchronize({dayStart, 2000});
    CHECK(clock.status(3000) == ClockStatus::Waiting);
    clock.synchronize({dayStart + 123000, 4000});
    CHECK(clock.timeAt(5000).utcMs == dayStart + 124000);
    clock.synchronize({dayStart + 86400000, 6000});
    CHECK(clock.status(7000) == ClockStatus::Holdover);
    CHECK(clock.timeAt(7000).utcMs == dayStart + 126000);
    clock.synchronize({dayStart + 86460000, 66000});
    CHECK(clock.timeAt(66000).utcMs == dayStart + 86460000);
    CHECK(clock.status(7300000) == ClockStatus::Holdover);

    ClockModel cold(5000, 3600000, cfg::NtpColdAdvanceMs);
    cold.setLowerBound(dayStart);
    const auto twoDaysLater = dayStart + 2 * 86400000LL;
    cold.synchronize({twoDaysLater, 5000});
    CHECK(cold.awaitingConfirmation());
    CHECK(!cold.timeAt(6000).utcMs);
    cold.synchronize({twoDaysLater + 60000, 65000});
    CHECK(!cold.awaitingConfirmation());
    CHECK(cold.timeAt(65000).utcMs == twoDaysLater + 60000);

    PollSchedule p(5000, 30000, 10000, 4000);
    CHECK(p.next(0) == Endpoint::Flow);
    p.started(Endpoint::Flow, 0);
    p.finished(Endpoint::Flow, true, 100);
    CHECK(p.next(3999) == Endpoint::None);
    CHECK(p.next(4000) == Endpoint::Meter);
    p.started(Endpoint::Meter, 4000);
    p.finished(Endpoint::Meter, true, 4200);
    CHECK(p.next(5000) == Endpoint::None);
    CHECK(p.next(8000) == Endpoint::Flow);
    p.started(Endpoint::Flow, 8000);
    p.finished(Endpoint::Flow, false, 11000);
    CHECK(p.next(20000) == Endpoint::None);
    CHECK(p.next(21000) == Endpoint::Flow);

    DebouncedContact dial;
    CHECK(stepPage(Page::Live, true) == Page::Daily);
    CHECK(stepPage(Page::Daily, true) == Page::History);
    CHECK(stepPage(Page::History, true) == Page::Live);
    CHECK(stepPage(Page::Live, false) == Page::History);
    CHECK(stepPage(Page::History, false) == Page::Daily);
    CHECK(stepPage(Page::Daily, false) == Page::Live);
    CHECK(!dial.update(true, UINT32_MAX - 5, 12));
    CHECK(!dial.update(false, UINT32_MAX - 4, 12));
    CHECK(!dial.update(true, UINT32_MAX - 3, 12));
    CHECK(dial.update(true, 12, 12));
    CHECK(!dial.update(true, 200, 12));
    CHECK(!dial.update(false, 201, 12));
    CHECK(!dial.update(false, 214, 12));
    CHECK(!dial.update(true, 215, 12));
    CHECK(dial.update(true, 227, 12));
}

void simulator() {
    char body[1500];
    FlowData f;
    MeterData m;
    for (unsigned stage = 0; stage < 10; ++stage) {
        const auto elapsed = stage * cfg::SimStageMs + 50;
        CHECK(simulatedWifi(elapsed) == (stage != 5));
        const int response = simulateReply(Endpoint::Flow, elapsed, body, sizeof(body));
        if (stage == 5) {
            CHECK(response < 0);
            continue;
        }
        CHECK(response == 200);
        const auto status = parseFlow(body, strlen(body), f);
        CHECK(status == (stage == 8 ? DataStatus::Invalid
                      : stage == 4 || stage == 7 ? DataStatus::Incomplete : DataStatus::Ok));
        if (stage == 0) {
            CHECK(f.pv.value > 8000 && f.grid.value < 0 && f.battery.value < 0);
            CHECK(f.batterySoc.valid && near(f.batterySoc.value, 72.5));
        }
        if (stage == 2) CHECK(f.pv.valid && f.pv.value == 0 && f.battery.value > 0);
        if (stage == 4) CHECK(!f.batterySoc.valid);
        if (stage == 7) CHECK(f.backup.value == 1 && !f.grid.valid);
        const int meterResult = simulateReply(Endpoint::Meter, elapsed, body, sizeof(body));
        if (stage == 8) {
            CHECK(meterResult == 503);
        } else {
            CHECK(meterResult == 200);
            CHECK(parseMeter(body, strlen(body), m) ==
                  (stage == 6 ? DataStatus::MissingMeter : DataStatus::Ok));
        }
    }
}

void simulatedDay() {
    DayEnergy energy;
    PollSchedule p(cfg::SimFlowPollMs, cfg::SimMeterPollMs, cfg::ApiRetryMs, cfg::SolarApiMinSpacingMs);
    char body[1500];
    bool wifi = false;
    int restores = 0;
    const int64_t untilMidnight = 180000;
    const uint64_t runMs = 10 * cfg::SimStageMs;
    for (uint64_t elapsed = 0; elapsed <= runMs; elapsed += 1000) {
        const auto instant = at(static_cast<int64_t>(elapsed) - untilMidnight);
        const bool available = simulatedWifi(elapsed);
        if (wifi && !available) energy.flow(instant, {});
        if (!wifi && available) p.reconnected();
        wifi = available;
        const auto endpoint = wifi ? p.next(elapsed) : Endpoint::None;

        if (endpoint != Endpoint::None) {
            p.started(endpoint, elapsed);
            const auto response = simulateReply(endpoint, elapsed, body, sizeof(body));
            DataStatus status = DataStatus::HttpError;
            if (endpoint == Endpoint::Flow) {
                FlowData sample;
                if (response == 200) status = parseFlow(body, strlen(body), sample);
                energy.flow(instant, sample);
            } else if (response == 200) {
                MeterData sample;
                status = parseMeter(body, strlen(body), sample);
                if (status == DataStatus::Ok || status == DataStatus::Incomplete) energy.meter(instant, sample);
            }
            p.finished(endpoint, status == DataStatus::Ok || status == DataStatus::Incomplete, elapsed);
        }
        energy.tick(instant);

        if (elapsed == 3 * cfg::SimStageMs) {
            const auto slot = sealRecord(energy.record(), siteFingerprint(), 1);
            CHECK(validSlot(slot, siteFingerprint()));
            energy = DayEnergy{};
            CHECK(energy.restore(slot.record));
            ++restores;
        }
    }
    const auto result = energy.view(at(runMs - untilMidnight));
    CHECK(restores == 1 && result.day.key == 20260601);
    CHECK(result.peak.value == 5200 && (result.peak.quality & Partial));
    CHECK((daily(result, Daily::Pv).quality & (Estimated | Partial)) == (Estimated | Partial));
    CHECK(daily(result, Daily::Export).value > 0);
}
}

int main() {
    parsing();
    batteryAndZero();
    outageAndRestart();
    meterDiscontinuities();
    gridEstimateTakeover();
    powerAtRegularCadence();
    dayBoundaries();
    clocksAndControls();
    manualRefresh();
    simulator();
    simulatedDay();
    std::cout << checks << " Prüfungen bestanden\n";
}
