#include "DashboardView.hpp"

#include "Settings.hpp"

#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSansBold24pt7b.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace {
constexpr uint16_t Black = 0;
constexpr uint16_t White = 1;
constexpr int LandscapeMargin = 20;
constexpr int PortraitMargin = 16;

enum class Icon { Sun, House, Grid, Battery };

uint16_t textWidth(Adafruit_GFX& gfx, const char* text, const GFXfont* font) {
    gfx.setFont(font);
    int16_t x, y;
    uint16_t w, h;
    gfx.getTextBounds(text, 0, 0, &x, &y, &w, &h);
    return w;
}

void textAt(Adafruit_GFX& gfx, const char* text, int x, int baseline, const GFXfont* font,
            uint16_t color = Black) {
    gfx.setFont(font);
    gfx.setTextColor(color);
    gfx.setCursor(x, font ? baseline : baseline - 7);
    gfx.print(text);
}

void textRight(Adafruit_GFX& gfx, const char* text, int right, int baseline, const GFXfont* font) {
    textAt(gfx, text, right - textWidth(gfx, text, font), baseline, font);
}

void icon(Adafruit_GFX& gfx, Icon kind, int x, int y) {
    switch (kind) {
        case Icon::Sun:
            gfx.drawCircle(x + 9, y + 9, 4, Black);
            for (const int dx : {-1, 0, 1}) {
                for (const int dy : {-1, 0, 1}) {
                    if (dx || dy) gfx.drawLine(x + 9 + 6 * dx, y + 9 + 6 * dy,
                                               x + 9 + 8 * dx, y + 9 + 8 * dy, Black);
                }
            }
            break;
        case Icon::House:
            gfx.drawLine(x, y + 9, x + 9, y + 1, Black);
            gfx.drawLine(x + 9, y + 1, x + 18, y + 9, Black);
            gfx.drawRect(x + 3, y + 8, 13, 10, Black);
            gfx.fillRect(x + 8, y + 12, 4, 6, Black);
            break;
        case Icon::Grid:
            gfx.drawLine(x + 3, y + 18, x + 9, y, Black);
            gfx.drawLine(x + 15, y + 18, x + 9, y, Black);
            gfx.drawFastHLine(x + 3, y + 7, 13, Black);
            gfx.drawFastHLine(x + 1, y + 12, 17, Black);
            break;
        case Icon::Battery:
            gfx.drawRect(x, y + 4, 16, 11, Black);
            gfx.fillRect(x + 16, y + 7, 3, 5, Black);
            gfx.fillRect(x + 3, y + 7, 8, 5, Black);
            break;
    }
}

void arrow(Adafruit_GFX& gfx, int x, int y, bool toRight) {
    const int tail = toRight ? x : x + 17;
    const int head = toRight ? x + 17 : x;
    const int shoulder = head + (toRight ? -5 : 5);
    gfx.drawLine(tail, y, head, y, Black);
    gfx.drawLine(head, y, shoulder, y - 4, Black);
    gfx.drawLine(head, y, shoulder, y + 4, Black);
}

void decimalComma(char* string) {
    if (auto* dot = strchr(string, '.')) *dot = ',';
}

struct FormattedValue {
    char value[22]{};
    const char* unit{};
};

FormattedValue power(Reading power, bool signedValue = false) {
    FormattedValue result;
    if (!power.valid) {
        strcpy(result.value, "--");
        return result;
    }
    const auto magnitude = std::abs(power.value);
    const auto suffix = signedValue && std::lround(magnitude) != 0 ? (power.value > 0 ? "+" : "-") : "";
    if (std::lround(magnitude) < 1000) {
        snprintf(result.value, sizeof(result.value), "%s%ld", suffix, std::lround(magnitude));
        result.unit = "W";
    } else {
        snprintf(result.value, sizeof(result.value), "%s%.2f", suffix, magnitude / 1000);
        result.unit = "kW";
    }
    decimalComma(result.value);
    return result;
}

FormattedValue dailyValue(DayValue value, const char* unit) {
    FormattedValue result;
    if (!(value.quality & Known)) {
        strcpy(result.value, "--");
        return result;
    }
    if (strcmp(unit, "P") == 0) result = power(Reading::of(value.value));
    else {
        if (strcmp(unit, "%") == 0) snprintf(result.value, sizeof(result.value), "%.1f", value.value);
        else if (value.value > 0 && value.value < 5) strcpy(result.value, "<0,01");
        else snprintf(result.value, sizeof(result.value), "%.2f", value.value / 1000);
        result.unit = unit;
    }
    decimalComma(result.value);
    return result;
}

void valueAt(Adafruit_GFX& gfx, const FormattedValue& value, int x, int baseline, int width,
             const GFXfont* preferred, uint8_t quality = 0, bool inlineUnit = true) {
    const bool approx = quality & Estimated;
    const bool partial = quality & Partial;
    const char* mark = approx && partial ? "~*" : approx ? "~" : partial ? "*" : "";
    const auto extra = textWidth(gfx, mark, &FreeSans9pt7b) + (*mark ? 3 : 0);
    const auto unitWidth = inlineUnit && value.unit ? textWidth(gfx, value.unit, &FreeSans9pt7b) + 6 : 0;
    const GFXfont* font = preferred;
    if (textWidth(gfx, value.value, font) + unitWidth + extra > width) font = &FreeSansBold18pt7b;
    if (textWidth(gfx, value.value, font) + unitWidth + extra > width) font = &FreeSansBold12pt7b;
    if (textWidth(gfx, value.value, font) + unitWidth + extra > width) font = &FreeSans9pt7b;

    textAt(gfx, value.value, x, baseline, font);
    const int tail = x + textWidth(gfx, value.value, font);
    if (*mark) textAt(gfx, mark, tail + 3, baseline - 5, &FreeSans9pt7b);
    if (value.unit) {
        textAt(gfx, value.unit, inlineUnit ? tail + extra + 6 : x, inlineUnit ? baseline : baseline + 18,
               &FreeSans9pt7b);
    }
}

void dateOf(char* buffer, size_t size, int64_t timestamp) {
    if (!timestamp) {
        snprintf(buffer, size, "--.--.----");
        return;
    }
    const auto seconds = static_cast<time_t>(timestamp / 1000);
    tm date{};
    if (localtime_r(&seconds, &date)) strftime(buffer, size, "%d.%m.%Y", &date);
}

void timeOf(char* buffer, size_t size, int64_t timestamp) {
    snprintf(buffer, size, "--:--");
    if (!timestamp) return;
    const auto seconds = static_cast<time_t>(timestamp / 1000);
    tm date{};
    if (localtime_r(&seconds, &date)) strftime(buffer, size, "%H:%M", &date);
}

const char* shortStatus(DataStatus status, bool old) {
    switch (status) {
        case DataStatus::Ok: return old ? "alt" : "OK";
        case DataStatus::Incomplete: return old ? "alt" : "Teilwerte";
        case DataStatus::Offline: return "aus";
        case DataStatus::HttpError: return "Fehler/Timeout";
        case DataStatus::Invalid: return "JSON/API-Fehler";
        case DataStatus::MissingMeter: return "fehlt";
        case DataStatus::MeterLocation: return "Messpunkt?";
        case DataStatus::MeterStale: return "alt";
        case DataStatus::Config: return "Setup";
        case DataStatus::Waiting: return "wartet";
    }
    return "?";
}

void header(Adafruit_GFX& gfx, const DashboardView& view, bool portrait) {
    const int margin = portrait ? PortraitMargin : LandscapeMargin;
    const int right = gfx.width() - margin;
    const bool active = view.page == Page::Overview &&
                        view.flow.backup.valid && view.flow.backup.value > 0 && !view.flowOld;
    char date[16]{};
    dateOf(date, sizeof(date), view.clock == ClockStatus::Waiting ? 0 : view.today.day.startMs);
    textAt(gfx, "Energie", margin, portrait ? 38 : 32, &FreeSansBold18pt7b);
    textRight(gfx, date, right, portrait ? 61 : 30, &FreeSans9pt7b);
    if (cfg::Simulation) textAt(gfx, "SIM", margin + 145, portrait ? 35 : 28, &FreeSans9pt7b);

    if (active) {
        const int x = portrait ? margin : right - 244;
        const int y = portrait ? 46 : 13;
        gfx.fillRect(x, y, 105, 22, Black);
        textAt(gfx, "NOTSTROM", x + 5, y + 16, &FreeSans9pt7b, White);
    }
    gfx.drawFastHLine(margin, portrait ? 72 : 47, gfx.width() - 2 * margin, Black);
}

void footer(Adafruit_GFX& gfx, const DashboardView& view, bool portrait) {
    const int margin = portrait ? PortraitMargin : LandscapeMargin;
    const int right = gfx.width() - margin;
    const int baseline = gfx.height() - (portrait ? 78 : 11);
    gfx.drawFastHLine(margin, baseline - 21, right - margin, Black);

    char time[10];
    timeOf(time, sizeof(time), view.lastFlowUtcMs);
    char stand[36];
    snprintf(stand, sizeof(stand), "Stand %s%s", time, view.flowOld ? "  |  Daten alt" : "");
    const auto wifi = view.wifi == DataStatus::Offline ? "getrennt" : shortStatus(view.wifi, false);
    const auto api = shortStatus(view.wifi == DataStatus::Ok ? view.api : DataStatus::Offline, view.flowOld);
    const auto meter = shortStatus(view.wifi == DataStatus::Ok ? view.smartMeter : DataStatus::Offline, view.meterOld);
    const char* clock = view.clock == ClockStatus::Waiting ? "  Zeit fehlt"
                      : view.clock == ClockStatus::Holdover ? "  Zeit lokal" : "";

    char link[96];
    if (portrait) {
        textAt(gfx, stand, margin, baseline, &FreeSans9pt7b);
        snprintf(link, sizeof(link), "WLAN %s   API %s", wifi, api);
        textAt(gfx, link, margin, baseline + 22, &FreeSans9pt7b);
        snprintf(link, sizeof(link), "Meter %s%s", meter, clock);
        textAt(gfx, link, margin, baseline + 44, &FreeSans9pt7b);
        if (view.storageError) textAt(gfx, "NVS-Fehler", margin, baseline + 62, &FreeSans9pt7b);
    } else {
        textAt(gfx, stand, margin, baseline, &FreeSans9pt7b);
        snprintf(link, sizeof(link), "WLAN %s   API %s   Meter %s%s%s", wifi, api, meter,
                 clock, view.storageError ? "   NVS-Fehler" : "");
        textRight(gfx, link, right, baseline, &FreeSans9pt7b);
    }
}

void powerTile(Adafruit_GFX& gfx, int column, int x, int labelY, int valueY, int width,
               const DashboardView& view, bool portrait) {
    const Reading readings[] = {view.flow.pv, view.flow.house, view.flow.grid, view.flow.battery};
    const char* labels[] = {portrait ? "PV aktuell" : "PV-Produktion",
                            portrait ? "Verbrauch" : "Hausverbrauch", "Stromnetz", "Batterie"};
    const auto reading = readings[column];
    icon(gfx, static_cast<Icon>(column), x, labelY - 15);
    textAt(gfx, labels[column], x + 24, labelY, &FreeSans9pt7b);
    valueAt(gfx, power(reading), x, valueY, width, portrait ? &FreeSansBold18pt7b : &FreeSansBold24pt7b);
    if (column < 2) return;

    const bool grid = column == 2;
    const auto direction = grid ? view.gridDirection : view.batteryDirection;
    const int directionY = valueY + 22;
    if (!reading.valid) {
        if (!grid && !cfg::BatteryInstalled) textAt(gfx, "Kein Speicher", x, directionY, &FreeSans9pt7b);
        return;
    }
    if (!direction) {
        textAt(gfx, std::lround(std::abs(reading.value)) == 0 ? "Ruhe" : "Kleiner Fluss", x,
               directionY, &FreeSans9pt7b);
        return;
    }
    arrow(gfx, x, directionY - 5, direction < 0);
    const char* label = grid ? (direction > 0 ? "Bezug" : portrait ? "Einspeisen" : "Einspeisung")
                             : (direction > 0 ? "Entladung" : "Ladung");
    textAt(gfx, label, x + 24, directionY, &FreeSans9pt7b);
}

void overview(Adafruit_GFX& gfx, const DashboardView& view, bool portrait) {
    const int margin = portrait ? PortraitMargin : LandscapeMargin;
    const int width = gfx.width() - 2 * margin;
    const int columns = portrait ? 2 : 4;
    for (int tile = 0; tile < 4; ++tile) {
        const int x = margin + tile % columns * width / columns;
        const int row = tile / columns;
        const int labelY = portrait ? 110 + row * 104 : 73;
        const int valueY = portrait ? labelY + 37 : 111;
        powerTile(gfx, tile, x, labelY, valueY, width / columns - 5, view, portrait);
    }

    const int separator = portrait ? 315 : 142;
    gfx.drawFastHLine(margin, separator, width, Black);
    textAt(gfx, "Heute", margin, separator + 23, &FreeSansBold12pt7b);
    textRight(gfx, "~ ca.   * Teilwert", gfx.width() - margin, separator + 22, &FreeSans9pt7b);

    const auto& d = view.today.values;
    const DayValue values[] = {d[static_cast<size_t>(Daily::Pv)], d[static_cast<size_t>(Daily::Export)],
        d[static_cast<size_t>(Daily::Import)], d[static_cast<size_t>(Daily::House)],
        d[static_cast<size_t>(Daily::DirectPv)], view.today.autonomy, view.today.peak};
    const char* labels[] = {cfg::UseInverterTotalForPv ? "WR-Ertrag" : "PV-Ertrag",
                            "Einspeisung", "Netzbezug", "Verbrauch", "PV direkt", "Autarkie", "PV-Spitze"};
    const char* units[] = {"kWh", "kWh", "kWh", "kWh", "kWh", "%", "P"};
    const int dailyColumns = portrait ? 2 : 7;
    for (int i = 0; i < 7; ++i) {
        const int x = margin + (i % dailyColumns) * width / dailyColumns;
        const int y = portrait ? 373 + i / dailyColumns * 83 : 188;
        auto measured = values[i];
        if (view.clock == ClockStatus::Waiting) measured = {};
        textAt(gfx, labels[i], x, y, &FreeSans9pt7b);
        valueAt(gfx, dailyValue(measured, units[i]), x, y + (portrait ? 31 : 25), width / dailyColumns - 5,
                portrait ? &FreeSansBold18pt7b : &FreeSansBold12pt7b,
                measured.quality & Known ? measured.quality : 0, portrait);
    }
}

void pvChart(Adafruit_GFX& gfx, const DashboardView& view, int x, int y, int w, int h) {
    const int axisX = x + 31;
    const int bottom = y + h;
    const int right = x + w - 2;
    gfx.drawFastVLine(axisX, y, h, Black);
    gfx.drawFastHLine(axisX, bottom, right - axisX + 1, Black);
    textAt(gfx, "0", x + 12, bottom, &FreeSans9pt7b);

    if (view.clock == ClockStatus::Waiting || !view.today.day.key || !(view.today.peak.quality & Known)) {
        textAt(gfx, "Keine Messreihe", axisX + 16, y + h / 2, &FreeSans9pt7b);
        return;
    }
    const int topKw = std::max(1, static_cast<int>(std::ceil(view.today.peak.value / 1000)));
    char top[12];
    snprintf(top, sizeof(top), "%d", topKw);
    textAt(gfx, top, x + 6, y + 12, &FreeSans9pt7b);
    textAt(gfx, "kW", x + 2, y + 30, &FreeSans9pt7b);

    const auto count = static_cast<size_t>((view.today.day.endMs - view.today.day.startMs) / HistoryBinMs);
    int lastX = -1;
    int lastY = 0;
    for (size_t i = 0; i < std::min(count, view.today.history.size()); ++i) {
        const auto watts = view.today.history[i];
        if (watts == EmptyBin) {
            lastX = -1;
            continue;
        }
        const int plotX = axisX + 1 + (right - axisX - 1) * (2 * i + 1) / (2 * count);
        const int plotY = bottom - 2 - (h - 3) * watts / (1000 * topKw);
        if (lastX >= 0) gfx.drawLine(lastX, lastY, plotX, plotY, Black);
        else gfx.fillCircle(plotX, plotY, 1, Black);
        lastX = plotX;
        lastY = plotY;
    }
    const auto duration = view.today.day.endMs - view.today.day.startMs;
    for (int tick = 0; tick <= 4; ++tick) {
        const int tickX = axisX + (right - axisX) * tick / 4;
        gfx.drawFastVLine(tickX, bottom + 1, 4, Black);
        char time[10];
        if (tick == 4) strcpy(time, "24:00");
        else timeOf(time, sizeof(time), view.today.day.startMs + duration * tick / 4);
        const int textSize = textWidth(gfx, time, nullptr);
        textAt(gfx, time, std::clamp(tickX - textSize / 2, x, x + w - textSize), bottom + 15, nullptr);
    }
}

void phases(Adafruit_GFX& gfx, const DashboardView& view, int x, int y, int w, bool portrait) {
    textAt(gfx, "Netz je Phase", x, y, &FreeSansBold12pt7b);
    textAt(gfx, "+ Bezug / - Einspeisung", x, y + 21, &FreeSans9pt7b);
    const int line = portrait ? 44 : 28;
    for (int i = 0; i < 3; ++i) {
        const int baseline = y + 49 + i * line;
        const char* phase[] = {"L1", "L2", "L3"};
        textAt(gfx, phase[i], x, baseline, &FreeSans9pt7b);
        valueAt(gfx, power(view.meter.phase[i], true), x + 40, baseline, w - 40, &FreeSansBold12pt7b);
    }
    const char* backup = !view.flow.backup.valid ? "unbekannt" : view.flowOld ? "Daten alt"
                        : view.flow.backup.value > 0 ? "aktiv" : "aus";
    char text[32];
    snprintf(text, sizeof(text), "Notstrom %s", backup);
    textAt(gfx, text, x, y + 60 + line * 3, &FreeSans9pt7b);
}

void details(Adafruit_GFX& gfx, const DashboardView& view, bool portrait) {
    const int margin = portrait ? PortraitMargin : LandscapeMargin;
    if (portrait) {
        textAt(gfx, "PV-Verlauf heute", margin, 111, &FreeSansBold12pt7b);
        textAt(gfx, "5-Min.-Maxima", margin, 135, &FreeSans9pt7b);
        pvChart(gfx, view, margin, 158, 240, 160);
        gfx.drawFastHLine(margin, 354, 240, Black);
        phases(gfx, view, margin, 392, 240, true);
    } else {
        textAt(gfx, "PV-Verlauf heute", margin, 79, &FreeSansBold12pt7b);
        textRight(gfx, "5-Min.-Maxima", 508, 78, &FreeSans9pt7b);
        pvChart(gfx, view, margin, 103, 489, 111);
        gfx.drawFastVLine(531, 63, 168, Black);
        phases(gfx, view, 551, 79, 220, false);
    }
}
}

void renderDashboard(Adafruit_GFX& canvas, const DashboardView& view) {
    const bool portrait = canvas.height() > canvas.width();
    canvas.fillScreen(White);
    canvas.setTextWrap(false);
    canvas.setTextSize(1);
    header(canvas, view, portrait);
    if (view.page == Page::Overview) overview(canvas, view, portrait);
    else details(canvas, view, portrait);
    footer(canvas, view, portrait);
}
