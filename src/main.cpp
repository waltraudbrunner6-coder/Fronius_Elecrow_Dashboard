#include "ClockService.hpp"
#include "DashboardView.hpp"
#include "DayStore.hpp"
#include "DialInput.hpp"
#include "DisplayWorker.hpp"
#include "Log.hpp"
#include "NetworkWorker.hpp"

#include <esp_system.h>
#include <esp_task_wdt.h>

#include <array>
#include <cmath>

namespace {
ClockService dashboardClock;
DayEnergy energy;
DayStore store;
DashboardView view;
QueueHandle_t networkEvents;
QueueHandle_t displayViews;
uint64_t lastFlowAt{};
uint64_t lastMeterAt{};
uint64_t lastButtonAt{};
uint64_t nextSaveAt{};
uint64_t nextViewAt{};
int32_t activeDay{};
bool refreshFeedbackPending{};
uint64_t lastExitAt{};
bool clockRefreshRequested{};

struct Contact {
    int pin;
    DebouncedContact debounce{};
};

std::array<Contact, 5> contacts{{
    {cfg::pin::DialPrev}, {cfg::pin::DialNext}, {cfg::pin::DialConfirm},
    {cfg::pin::Menu}, {cfg::pin::Exit},
}};

bool readable(DataStatus status) {
    return status == DataStatus::Ok || status == DataStatus::Incomplete;
}

int8_t direction(Reading value, int8_t previous) {
    if (!value.valid) return 0;
    const auto signedDirection = value.value > 0 ? 1 : -1;
    const double threshold = previous == signedDirection ? 0.6 * cfg::DirectionDeadbandW
                                                         : cfg::DirectionDeadbandW;
    return std::abs(value.value) > threshold ? signedDirection : 0;
}

void processNetwork(const NetworkEvent& event) {
    const auto at = dashboardClock.timeAt(event.atMs);
    if (event.endpoint == Endpoint::None) {
        view.wifi = event.status;
        if (event.status == DataStatus::Ok) {
            view.api = view.smartMeter = DataStatus::Waiting;
        } else {
            energy.flow(at, {});
        }
    } else if (event.endpoint == Endpoint::Flow) {
        view.api = event.status;
        if (!readable(event.status)) {
            energy.flow(at, {});
            return;
        }
        view.flow = event.flow;
        view.gridDirection = direction(event.flow.grid, view.gridDirection);
        view.batteryDirection = direction(event.flow.battery, view.batteryDirection);
        lastFlowAt = event.atMs;
        view.lastFlowUtcMs = at.utcMs;
        energy.flow(at, event.flow);
    } else {
        view.smartMeter = event.status;
        if (!readable(event.status)) return;
        lastMeterAt = event.atMs;
        if (!energy.meter(at, event.meter)) {
            view.smartMeter = DataStatus::Incomplete;
            logMessage("[Tag] Ein Smart-Meter-Zähler fehlt oder wird geprüft\n");
        }
    }
}

bool readDial(uint64_t now) {
    const auto before = view.page;
    const auto refreshBefore = view.fullRefreshRevision;
    bool switched = false;
    for (auto& contact : contacts) {
        if (!contact.debounce.update(digitalRead(contact.pin) == LOW, static_cast<uint32_t>(now),
                                     cfg::DialDebounceMs)) continue;
        lastButtonAt = now;
        if (contact.pin == cfg::pin::Menu) {
            ++view.fullRefreshRevision;
        } else if (contact.pin == cfg::pin::Exit) {
            refreshFeedbackPending = before == Page::Live;
            lastExitAt = now;
            requestNetworkRefresh(RefreshReason::Manual);
            view.page = Page::Live;
            switched = true;
        } else if (!switched) {
            view.page = stepPage(view.page, contact.pin != cfg::pin::DialPrev);
            switched = true;
        }
    }
    if (cfg::AutoReturn && view.page != Page::Live && elapsedMs(now, lastButtonAt) >= cfg::AutoReturnMs) {
        view.page = Page::Live;
    }
    return view.page != before || view.fullRefreshRevision != refreshBefore;
}

void writeIfDue(SampleTime now, bool timeAvailable) {
    if (!timeAvailable) return;
    if (energy.record().day.key != activeDay) {
        if (activeDay) {
            logMessage("[Tag] Wechsel %ld -> %ld\n", static_cast<long>(activeDay),
                       static_cast<long>(energy.record().day.key));
            nextSaveAt = now.monotonicMs;
        }
        activeDay = energy.record().day.key;
    }
    if (!energy.dirty() || now.monotonicMs < nextSaveAt) return;
    nextSaveAt = now.monotonicMs + cfg::SaveIntervalMs;
    if (store.write(energy.record())) energy.saved();

    if constexpr (cfg::Debug) {
        const auto daily = energy.view(now);
        const char* names[] = {"PV", "Netzbezug", "Einspeisung", "Haus", "PV direkt"};
        for (size_t i = 0; i < std::size(names); ++i) {
            const auto v = daily.values[i];
            if (v.quality & Known) logMessage("[Tag] %s %.2f Wh, Status %u\n", names[i], v.value,
                                              static_cast<unsigned>(v.quality));
            else logMessage("[Tag] %s fehlt\n", names[i]);
        }
        if (daily.autonomy.quality & Known) logMessage("[Tag] Autarkie %.1f %%\n", daily.autonomy.value);
        if (daily.peak.quality & Known) logMessage("[Tag] PV-Spitze %.0f W\n", daily.peak.value);
    }
}

void publishView(uint64_t now, SampleTime at, bool timeAvailable) {
    view.clock = timeAvailable ? dashboardClock.status(now) : ClockStatus::Waiting;
    view.today = energy.view(at);
    view.storageError = store.error();
    view.flowOld = lastFlowAt && (view.wifi != DataStatus::Ok || !readable(view.api) ||
                                 elapsedMs(now, lastFlowAt) > cfg::FlowMaxAgeMs);
    view.meterOld = lastMeterAt && (view.wifi != DataStatus::Ok || !readable(view.smartMeter) ||
                                   elapsedMs(now, lastMeterAt) > cfg::MeterMaxAgeMs);
    xQueueOverwrite(displayViews, &view);
}
}

void setup() {
    if constexpr (cfg::Debug) {
        Serial.begin(115200);
        logMessage("\n[Start] Fronius-Dashboard, Resetgrund %d%s\n", static_cast<int>(esp_reset_reason()),
                   cfg::Simulation ? ", Simulation" : "");
    }
    ESP_ERROR_CHECK(esp_task_wdt_init(cfg::WatchdogSeconds, true));
    if (esp_task_wdt_status(nullptr) != ESP_OK) ESP_ERROR_CHECK(esp_task_wdt_add(nullptr));

    ClockService::setTimeZone();
    DayRecord saved{};
    if (store.load(saved)) energy.restore(saved);
    activeDay = energy.record().day.key;
    dashboardClock.begin(energy.record().lastSampleMs);

    for (auto& contact : contacts) pinMode(contact.pin, INPUT_PULLUP);
    networkEvents = xQueueCreate(8, sizeof(NetworkEvent));
    displayViews = xQueueCreate(1, sizeof(DashboardView));
    if (!networkEvents || !displayViews) ESP.restart();
    if (!startDisplayWorker(displayViews) ||
        !startNetworkWorker(networkEvents, dashboardClock.simulationElapsed(0))) ESP.restart();
    nextSaveAt = monotonicMs() + 15000;
}

void loop() {
    esp_task_wdt_reset();
    bool changed = readDial(monotonicMs());

    NetworkEvent event;
    while (xQueueReceive(networkEvents, &event, 0) == pdTRUE) {
        processNetwork(event);
        ++view.networkRevision;
        if (event.manualRefresh && event.startedAtMs >= lastExitAt) {
            if (refreshFeedbackPending && view.page == Page::Live) ++view.fastRefreshRevision;
            refreshFeedbackPending = false;
        }
        changed = true;
    }
    dashboardClock.update(view.wifi == DataStatus::Ok, monotonicMs());
    const auto now = monotonicMs();
    const auto at = dashboardClock.timeAt(now);
    const bool timeAvailable = energy.tick(at);
    if (!cfg::Simulation && timeAvailable && !clockRefreshRequested) {
        clockRefreshRequested = true;
        requestNetworkRefresh(RefreshReason::ClockReady);
    }
    if (changed || now >= nextViewAt) {
        publishView(now, at, timeAvailable);
        nextViewAt = now + 250;
    }
    writeIfDue(at, timeAvailable);
    delay(2);
}
