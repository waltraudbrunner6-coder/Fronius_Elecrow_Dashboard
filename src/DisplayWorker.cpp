#include "DisplayWorker.hpp"

#include "ClockService.hpp"
#include "DashboardView.hpp"
#include "Log.hpp"
#include "Panel.hpp"

#include <esp_task_wdt.h>

#include <algorithm>
#include <cstring>

namespace {
constexpr uint32_t RetryMs = 10000;
constexpr uint32_t RefreshSpacingMs = 1500;
uint8_t previous[Panel::FrameBytes];

void runDisplay(void* argument) {
    ESP_ERROR_CHECK(esp_task_wdt_add(nullptr));
    auto queue = static_cast<QueueHandle_t>(argument);
    GFXcanvas1 canvas(Panel::Width, Panel::Height);
    canvas.setRotation(cfg::DisplayRotation);
    if (!canvas.getBuffer()) {
        logMessage("[EPD] Kein Bildspeicher\n");
        ESP.restart();
    }

    Panel panel;
    DashboardView view;
    bool available = false;
    bool initialized = false;
    bool shown = false;
    Page previousPage = Page::Live;
    uint64_t checkedAt = 0;
    uint64_t refreshedAt = 0;
    uint64_t lastFull = 0;
    uint64_t retryAt = 0;
    uint32_t checkedRevision = 0;
    uint32_t completedFullRefreshRevision = 0;
    uint32_t completedFastRefreshRevision = 0;

    for (;;) {
        esp_task_wdt_reset();
        if (xQueueReceive(queue, &view, pdMS_TO_TICKS(100)) == pdTRUE) available = true;
        const auto now = monotonicMs();
        if (!available || now < retryAt) continue;

        const bool pageChanged = shown && view.page != previousPage;
        const bool redrawPage = pageChanged || view.fastRefreshRevision != completedFastRefreshRevision;
        const bool forceFull = view.fullRefreshRevision != completedFullRefreshRevision ||
                               (shown && elapsedMs(now, lastFull) >= cfg::FullRefreshMs);
        const auto interval = cfg::PartialRefresh ? cfg::DisplayPollMs
                                                 : std::max(cfg::DisplayPollMs, cfg::FullOnlyMinMs);
        const auto sinceRefresh = elapsedMs(now, refreshedAt);
        const bool pageReady = redrawPage && sinceRefresh >= RefreshSpacingMs;
        const auto minDataSpacing = cfg::PartialRefresh ? RefreshSpacingMs : cfg::FullOnlyMinMs;
        const bool dataReady = view.networkRevision != checkedRevision && sinceRefresh >= minDataSpacing;
        if (shown && !forceFull) {
            if (redrawPage && !pageReady) continue;
            if (!pageReady && !dataReady && elapsedMs(now, checkedAt) < interval) continue;
        }

        checkedAt = now;
        checkedRevision = view.networkRevision;
        renderDashboard(canvas, view);
        const bool full = !shown || !cfg::PartialRefresh || forceFull || redrawPage;
        const bool fast = cfg::FastFullRefresh && shown && !forceFull && redrawPage;
        const auto mode = fast ? Panel::FullMode::Fast : Panel::FullMode::Regular;
        const auto* frame = canvas.getBuffer();
        if (shown && !forceFull && !redrawPage && memcmp(frame, previous, sizeof(previous)) == 0) continue;

        if (!initialized) initialized = panel.begin();
        if (!initialized || !(full ? panel.full(frame, mode) : panel.partial(frame, previous))) {
            logMessage("[EPD] BUSY-Timeout, erneute Initialisierung in %u ms\n", RetryMs);
            initialized = shown = false;
            retryAt = monotonicMs() + RetryMs;
            continue;
        }

        memcpy(previous, frame, sizeof(previous));
        shown = true;
        previousPage = view.page;
        refreshedAt = now;
        if (full) {
            if (!fast) lastFull = now;
            completedFullRefreshRevision = view.fullRefreshRevision;
            completedFastRefreshRevision = view.fastRefreshRevision;
        }
        const char* update = fast ? "Fast Full Refresh" : full ? "Vollrefresh" : "Teilrefresh";
        logMessage("[EPD] %s, %llu ms\n", update,
                   static_cast<unsigned long long>(monotonicMs() - now));
    }
}
}

bool startDisplayWorker(QueueHandle_t views) {
    return xTaskCreatePinnedToCore(runDisplay, "e-paper", 8192, views, 1, nullptr, 1) == pdPASS;
}
