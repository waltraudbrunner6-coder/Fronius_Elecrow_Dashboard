#include "NetworkWorker.hpp"

#include "ClockService.hpp"
#include "Log.hpp"
#include "Simulator.hpp"
#include "SolarApi.hpp"

#include <ArduinoOTA.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <esp_task_wdt.h>

#include <algorithm>
#include <cstring>

namespace {
char response[MaxResponseBytes + 1];

struct WorkerState {
    QueueHandle_t events{};
    uint64_t simulationOffsetMs{};
};

WorkerState worker;
TaskHandle_t networkTask;

bool usable(DataStatus status) {
    return status == DataStatus::Ok || status == DataStatus::Incomplete;
}

int get(IPAddress address, const char* path, uint64_t deadline, size_t& used) {
    WiFiClient connection;
    HTTPClient http;
    http.setConnectTimeout(cfg::ApiTimeoutMs);
    http.setTimeout(cfg::ApiTimeoutMs);
    // HTTP/1.0 requests an identity body and closure for unframed responses.
    http.useHTTP10(true);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    if (!http.begin(connection, address.toString(), cfg::ApiPort, path)) return -1;

    const char* headers[] = {"Transfer-Encoding", "Content-Encoding"};
    http.collectHeaders(headers, 2);
    const int code = http.GET();
    if (code != HTTP_CODE_OK) return code;
    const auto transfer = http.header(headers[0]);
    const auto encoding = http.header(headers[1]);
    if ((transfer.length() && !transfer.equalsIgnoreCase("identity")) ||
        (encoding.length() && !encoding.equalsIgnoreCase("identity"))) return -101;

    const int declared = http.getSize();
    if (!declared || declared > static_cast<int>(MaxResponseBytes)) return -102;
    auto* stream = http.getStreamPtr();
    if (!stream) return -103;

    while (monotonicMs() < deadline) {
        if (declared >= 0 && used == static_cast<size_t>(declared)) return 200;
        int available = stream->available();
        if (available < 0) return -103;
        if (!available) {
            if (!stream->connected()) return declared < 0 && used ? 200 : -103;
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        size_t space = MaxResponseBytes - used;
        if (declared >= 0) space = std::min(space, static_cast<size_t>(declared) - used);
        if (!space) return -102;
        const int received = stream->read(reinterpret_cast<uint8_t*>(response + used),
                                          std::min<size_t>(available, space));
        if (received <= 0) return -103;
        used += static_cast<size_t>(received);
    }
    return HTTPC_ERROR_READ_TIMEOUT;
}

void publish(const NetworkEvent& event) {
    if (xQueueSend(worker.events, &event, pdMS_TO_TICKS(50)) != pdTRUE) {
        logMessage("[Netz] Ereigniswarteschlange voll\n");
    }
}

void poll(Endpoint endpoint, IPAddress address, uint64_t started, MeterFreshness& freshness,
          NetworkEvent& event) {
    event.endpoint = endpoint;
    size_t size = 0;
    int code;
    if constexpr (cfg::Simulation) {
        code = simulateReply(endpoint, worker.simulationOffsetMs + started, response, sizeof(response));
        if (code == 200) size = strlen(response);
    } else {
        code = get(address, endpoint == Endpoint::Flow ? FlowPath : MeterPath,
                   started + cfg::ApiTimeoutMs, size);
    }
    event.atMs = monotonicMs();
    event.status = DataStatus::HttpError;
    if (code == 200) {
        if (endpoint == Endpoint::Flow) {
            event.status = parseFlow(response, size, event.flow);
        } else {
            event.status = parseMeter(response, size, event.meter);
            if (usable(event.status) && !freshness.observe(event.meter.timestamp, event.atMs)) {
                event.status = DataStatus::MeterStale;
            }
        }
    }
    logMessage("[Solar API] %s HTTP/Transport %d, %u B, %s\n",
               endpoint == Endpoint::Flow ? "PowerFlow" : "Smart Meter",
               code, static_cast<unsigned>(size), statusName(event.status));
    if (usable(event.status) && endpoint == Endpoint::Flow) {
        const auto report = [](const char* name, Reading value) {
            if (value.valid) logMessage("  %s %.2f W\n", name, value.value);
            else logMessage("  %s fehlt\n", name);
        };
        report("PV", event.flow.pv);
        report("Haus", event.flow.house);
        report("Netz (+Bezug)", event.flow.grid);
        report("Batterie (+Entladung)", event.flow.battery);
    } else if (usable(event.status)) {
        if (event.meter.importWh.valid) logMessage("  Bezug-Zähler %.2f Wh\n", event.meter.importWh.value);
        if (event.meter.exportWh.valid) logMessage("  Einspeise-Zähler %.2f Wh\n", event.meter.exportWh.value);
    }
}

void beginOta() {
    ArduinoOTA.setHostname(cfg::OtaHostname);
    ArduinoOTA.setPassword(cfg::OtaPassword);
    ArduinoOTA.setMdnsEnabled(false);
    ArduinoOTA.onStart([]() { logMessage("[OTA] Update gestartet\n"); });
    ArduinoOTA.onProgress([](unsigned, unsigned) { esp_task_wdt_reset(); });
    ArduinoOTA.onError([](ota_error_t error) { logMessage("[OTA] Fehler %u\n", static_cast<unsigned>(error)); });
    ArduinoOTA.begin();
    logMessage("[OTA] Bereit auf Port 3232\n");
}

void runNetwork(void*) {
    ESP_ERROR_CHECK(esp_task_wdt_add(nullptr));
    IPAddress address;
    const bool wifiConfigured = cfg::Simulation || cfg::WifiSsid[0];
    const bool apiConfigured = cfg::Simulation ||
        (address.fromString(cfg::FroniusIp) && address != IPAddress(0, 0, 0, 0));

    if (!cfg::Simulation && wifiConfigured) {
        WiFi.persistent(false);
        WiFi.setHostname(cfg::OtaHostname);
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(false);
        WiFi.setSleep(false);
    }

    PollSchedule schedule(cfg::FlowPollMs, cfg::MeterPollMs, cfg::ApiRetryMs, cfg::SolarApiMinSpacingMs);
    MeterFreshness freshness;
    DataStatus previous = DataStatus::Waiting;
    uint64_t retryAt = 0;
    bool startedWifi = false;
    bool otaStarted = false;
    bool manualRefreshPending = false;

    for (;;) {
        esp_task_wdt_reset();
        uint32_t requests{};
        if (xTaskNotifyWait(0, UINT32_MAX, &requests, 0) == pdTRUE) {
            schedule.requestRefresh();
            if (requests & static_cast<uint32_t>(RefreshReason::Manual)) {
                manualRefreshPending = true;
                logMessage("[Solar API] Manueller Abruf angefordert\n");
            }
            if (requests & static_cast<uint32_t>(RefreshReason::ClockReady)) {
                logMessage("[Solar API] Abruf nach erstem Zeitabgleich angefordert\n");
            }
        }
        const auto now = monotonicMs();
        const bool wifi = cfg::Simulation ? simulatedWifi(worker.simulationOffsetMs + now)
                                          : wifiConfigured && WiFi.status() == WL_CONNECTED;
        const auto wifiStatus = wifi ? DataStatus::Ok : wifiConfigured ? DataStatus::Offline : DataStatus::Config;
        if (wifiStatus != previous) {
            previous = wifiStatus;
            publish({Endpoint::None, wifiStatus, now});
            if (wifi) {
                schedule.reconnected();
                if constexpr (!cfg::Simulation) {
                    logMessage("[WLAN] Verbunden, IP %s\n", WiFi.localIP().toString().c_str());
                }
                if (!apiConfigured) publish({Endpoint::Flow, DataStatus::Config, now});
            } else {
                logMessage("[WLAN] %s\n", statusName(wifiStatus));
                if (otaStarted) {
                    ArduinoOTA.end();
                    otaStarted = false;
                }
            }
        }

        if (wifi) {
            if constexpr (cfg::OtaEnabled && !cfg::Simulation) {
                if (!otaStarted) {
                    beginOta();
                    otaStarted = true;
                }
                ArduinoOTA.handle();
            }
            if (apiConfigured) {
                const auto started = monotonicMs();
                const auto endpoint = schedule.next(started);
                if (endpoint != Endpoint::None) {
                    schedule.started(endpoint, started);
                    NetworkEvent event;
                    event.startedAtMs = started;
                    poll(endpoint, address, started, freshness, event);
                    if (endpoint == Endpoint::Flow && manualRefreshPending && usable(event.status)) {
                        event.manualRefresh = true;
                        manualRefreshPending = false;
                    }
                    schedule.finished(endpoint, usable(event.status), event.atMs);
                    publish(event);
                }
            }
        } else if (!cfg::Simulation && wifiConfigured && now >= retryAt) {
            if (startedWifi) WiFi.reconnect();
            else WiFi.begin(cfg::WifiSsid, cfg::WifiPassword);
            startedWifi = true;
            retryAt = now + cfg::WifiRetryMs;
            logMessage("[WLAN] Verbindungsversuch\n");
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}
}

bool startNetworkWorker(QueueHandle_t events, uint64_t offsetMs) {
    worker = {events, offsetMs};
    return xTaskCreatePinnedToCore(runNetwork, "solar-api", 11264, nullptr, 1, &networkTask, 0) == pdPASS;
}

void requestNetworkRefresh(RefreshReason reason) {
    if (networkTask) xTaskNotify(networkTask, static_cast<uint32_t>(reason), eSetBits);
}

const char* statusName(DataStatus status) {
    switch (status) {
        case DataStatus::Waiting: return "wartet";
        case DataStatus::Ok: return "OK";
        case DataStatus::Incomplete: return "lückenhaft";
        case DataStatus::Offline: return "getrennt";
        case DataStatus::HttpError: return "HTTP/Timeout";
        case DataStatus::Invalid: return "ungültig";
        case DataStatus::MissingMeter: return "fehlt";
        case DataStatus::MeterLocation: return "Messpunkt?";
        case DataStatus::MeterStale: return "veraltet";
        case DataStatus::Config: return "einrichten";
    }
    return "?";
}
