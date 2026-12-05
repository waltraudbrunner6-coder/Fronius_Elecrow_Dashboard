#include "DashboardView.hpp"

#include "Settings.hpp"

#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include <Fonts/FreeSansBold9pt7b.h>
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

struct Layout {
    int margin;
    int titleBaseline;
    int headerRule;
    int liveFooterHeight;
};

constexpr Layout Landscape{24, 37, 51, 53};
constexpr Layout Portrait{16, 40, 81, 132};

struct Area {
    int x;
    int y;
    int w;
    int h;

    int right() const { return x + w; }
    int bottom() const { return y + h; }
};

struct Type {
    const GFXfont* font;
    uint8_t scale{1};
};

constexpr Type Heading{&FreeSansBold18pt7b};
constexpr Type Body{&FreeSans12pt7b};
constexpr Type Small{&FreeSans9pt7b};
constexpr Type SmallBold{&FreeSansBold9pt7b};
constexpr Type LiveNumber{&FreeSansBold18pt7b, 2};
constexpr Type DailyNumber{&FreeSansBold24pt7b};

struct TextBounds {
    int x;
    int width;
};

TextBounds textBounds(Adafruit_GFX& gfx, const char* text, Type type) {
    gfx.setFont(type.font);
    gfx.setTextSize(type.scale);
    int16_t x, y;
    uint16_t w, h;
    gfx.getTextBounds(text, 0, 0, &x, &y, &w, &h);
    return {x, w};
}

int textAt(Adafruit_GFX& gfx, const char* text, int x, int baseline, Type type, uint16_t color = Black) {
    const auto bounds = textBounds(gfx, text, type);
    gfx.setCursor(x - bounds.x, baseline);
    gfx.setTextColor(color);
    gfx.print(text);
    return bounds.width;
}

void textRight(Adafruit_GFX& gfx, const char* text, int right, int baseline, Type type) {
    textAt(gfx, text, right - textBounds(gfx, text, type).width, baseline, type);
}

void textCenter(Adafruit_GFX& gfx, const char* text, int center, int baseline, Type type) {
    textAt(gfx, text, center - textBounds(gfx, text, type).width / 2, baseline, type);
}

void heading(Adafruit_GFX& gfx, const Layout& layout, const char* title) {
    const auto width = gfx.width() - 2 * layout.margin;
    const auto type = textBounds(gfx, title, Heading).width <= width ? Heading : Type{&FreeSansBold12pt7b};
    textAt(gfx, title, layout.margin, layout.titleBaseline, type);
    gfx.drawFastHLine(layout.margin, layout.headerRule, width, Black);
}

void formatTime(char (&buffer)[8], int64_t utcMs) {
    strcpy(buffer, "--:--");
    if (!utcMs) return;
    const auto seconds = static_cast<time_t>(utcMs / 1000);
    tm date{};
    if (localtime_r(&seconds, &date)) strftime(buffer, sizeof(buffer), "%H:%M", &date);
}

void dateInHeader(Adafruit_GFX& gfx, const DashboardView& view, const Layout& layout, bool portrait) {
    char date[16] = "Zeit fehlt";
    if (view.clock != ClockStatus::Waiting && view.today.day.key) {
        const auto dayStart = static_cast<time_t>(view.today.day.startMs / 1000);
        tm local{};
        if (localtime_r(&dayStart, &local)) strftime(date, sizeof(date), "%d.%m.%Y", &local);
    }
    char label[22];
    snprintf(label, sizeof(label), "%s%s", cfg::Simulation ? "SIM  " : "", date);
    textRight(gfx, label, gfx.width() - layout.margin, portrait ? layout.headerRule - 16 : layout.titleBaseline, Small);
}

struct Value {
    char digits[22]{};
    const char* unit{};
};

void decimalComma(char* text) {
    if (auto* dot = strchr(text, '.')) *dot = ',';
}

Value power(Reading reading) {
    Value value;
    if (!reading.valid) {
        strcpy(value.digits, "--");
        return value;
    }
    const auto magnitude = std::abs(reading.value);
    const auto watts = std::lround(magnitude);
    if (watts < 1000) {
        snprintf(value.digits, sizeof(value.digits), "%ld", watts);
        value.unit = "W";
    } else {
        snprintf(value.digits, sizeof(value.digits), "%.2f", magnitude / 1000);
        value.unit = "kW";
    }
    decimalComma(value.digits);
    return value;
}

enum class Unit { Energy, Percent, Power };
enum class UnitPosition { Inline, Below };
constexpr int UnitLineOffset = 26;

Value dayValue(DayValue reading, Unit unit) {
    Value value;
    if (!(reading.quality & Known)) {
        strcpy(value.digits, "--");
        return value;
    }
    if (unit == Unit::Power) return power(Reading::of(reading.value));
    if (unit == Unit::Percent) {
        snprintf(value.digits, sizeof(value.digits), "%.1f", reading.value);
        value.unit = "%";
    } else {
        if (reading.value > 0 && reading.value < 5) strcpy(value.digits, "<0,01");
        else snprintf(value.digits, sizeof(value.digits), "%.2f", reading.value / 1000);
        value.unit = "kWh";
    }
    decimalComma(value.digits);
    return value;
}

const char* qualityMark(DayValue reading) {
    if (!(reading.quality & Known)) return "";
    const bool approx = reading.quality & Estimated;
    const bool partial = reading.quality & Partial;
    return approx ? (partial ? "~*" : "~") : (partial ? "*" : "");
}

void valueAt(Adafruit_GFX& gfx, const Value& value, int x, int baseline, int width, Type preferred,
             UnitPosition unitPosition, Type unitType) {
    constexpr int UnitGap = 9;
    const bool inlineUnit = value.unit && unitPosition == UnitPosition::Inline;
    const int reserved = inlineUnit ? textBounds(gfx, value.unit, unitType).width + UnitGap : 0;
    Type type = preferred;
    if (textBounds(gfx, value.digits, type).width + reserved > width) type = DailyNumber;
    if (textBounds(gfx, value.digits, type).width + reserved > width) type = Heading;
    if (textBounds(gfx, value.digits, type).width + reserved > width) type = Body;
    const int digitsWidth = textAt(gfx, value.digits, x, baseline, type);
    if (value.unit) {
        textAt(gfx, value.unit, inlineUnit ? x + digitsWidth + UnitGap : x,
               inlineUnit ? baseline : baseline + UnitLineOffset, unitType);
    }
}

enum class Icon { Sun, House, Grid, Battery };

void icon(Adafruit_GFX& gfx, Icon kind, int x, int y) {
    switch (kind) {
        case Icon::Sun:
            gfx.drawCircle(x + 11, y + 11, 5, Black);
            for (const int dx : {-1, 0, 1}) {
                for (const int dy : {-1, 0, 1}) {
                    if (dx || dy) gfx.drawLine(x + 11 + 8 * dx, y + 11 + 8 * dy,
                                               x + 11 + 11 * dx, y + 11 + 11 * dy, Black);
                }
            }
            break;
        case Icon::House:
            gfx.drawLine(x + 1, y + 10, x + 11, y + 1, Black);
            gfx.drawLine(x + 11, y + 1, x + 22, y + 10, Black);
            gfx.drawRect(x + 4, y + 9, 15, 13, Black);
            gfx.fillRect(x + 9, y + 15, 5, 7, Black);
            break;
        case Icon::Grid:
            gfx.drawLine(x + 3, y + 22, x + 11, y + 1, Black);
            gfx.drawLine(x + 19, y + 22, x + 11, y + 1, Black);
            gfx.drawFastHLine(x + 4, y + 8, 15, Black);
            gfx.drawFastHLine(x + 1, y + 14, 21, Black);
            gfx.drawFastHLine(x + 6, y + 18, 11, Black);
            break;
        case Icon::Battery:
            gfx.drawRoundRect(x, y + 4, 20, 15, 2, Black);
            gfx.fillRect(x + 20, y + 8, 3, 7, Black);
            gfx.fillRect(x + 4, y + 8, 5, 7, Black);
            gfx.fillRect(x + 11, y + 8, 5, 7, Black);
            break;
    }
}

void flowArrow(Adafruit_GFX& gfx, int x, int centerY, bool right) {
    const int tip = x + (right ? 22 : 0);
    const int neck = x + (right ? 14 : 8);
    gfx.fillTriangle(tip, centerY, neck, centerY - 5, neck, centerY + 5, Black);
    gfx.fillRect(right ? x : neck, centerY - 1, 15, 3, Black);
}

struct LiveTile {
    Icon symbol;
    const char* label;
    Reading reading;
    int8_t direction{};
};

void flowLabel(Adafruit_GFX& gfx, const LiveTile& tile, int x, int baseline) {
    const bool grid = tile.symbol == Icon::Grid;
    if (!tile.reading.valid) {
        if (!grid && !cfg::BatteryInstalled) textAt(gfx, "Kein Speicher", x, baseline, Small);
        return;
    }
    if (!tile.direction) {
        const bool still = std::lround(std::abs(tile.reading.value)) == 0;
        textAt(gfx, still ? "Ruhe" : "Kleiner Fluss", x, baseline, Small);
        return;
    }

    const char* label = grid ? (tile.direction > 0 ? "Netzbezug" : "Einspeisung")
                             : (tile.direction > 0 ? "Entladen" : "Laden");
    const int width = textBounds(gfx, label, SmallBold).width + 46;
    gfx.drawRoundRect(x, baseline - 17, width, 25, 4, Black);
    flowArrow(gfx, x + 8, baseline - 5, tile.direction < 0);
    textAt(gfx, label, x + 38, baseline, SmallBold);
}

void liveTile(Adafruit_GFX& gfx, const LiveTile& tile, Area area, bool portrait) {
    const int labelY = area.y + 29;
    const int valueY = area.y + (portrait ? 88 : 99);
    icon(gfx, tile.symbol, area.x, labelY - 20);
    textAt(gfx, tile.label, area.x + 33, labelY, portrait ? Body : SmallBold);
    valueAt(gfx, power(tile.reading), area.x, valueY, area.w, LiveNumber,
            portrait ? UnitPosition::Inline : UnitPosition::Below, portrait ? Body : Small);
    if (tile.symbol == Icon::Grid || tile.symbol == Icon::Battery) {
        flowLabel(gfx, tile, area.x, valueY + (portrait ? 32 : 46));
    }
}

const char* statusText(DataStatus status, bool old = false) {
    switch (status) {
        case DataStatus::Ok: return old ? "Alt" : "OK";
        case DataStatus::Incomplete: return old ? "Alt" : "Teilwerte";
        case DataStatus::Offline: return "Getrennt";
        case DataStatus::HttpError: return "HTTP-Fehler";
        case DataStatus::Invalid: return "JSON-Fehler";
        case DataStatus::MissingMeter: return "Fehlt";
        case DataStatus::MeterLocation: return "Messpunkt?";
        case DataStatus::MeterStale: return "Alt";
        case DataStatus::Config: return "Setup";
        case DataStatus::Waiting: return "Wartet";
    }
    return "?";
}

void liveHeader(Adafruit_GFX& gfx, const DashboardView& view, const Layout& layout, bool portrait) {
    heading(gfx, layout, "Aktuelle Daten");
    const int baseline = portrait ? layout.headerRule - 17 : layout.titleBaseline;
    const int right = gfx.width() - layout.margin;
    const int left = portrait ? layout.margin : gfx.width() / 2;
    if (cfg::Simulation) {
        textAt(gfx, "SIM", left, baseline, SmallBold);
    } else if (view.clock == ClockStatus::Waiting) {
        textAt(gfx, "Zeit fehlt", left, baseline, Small);
    } else if (view.clock == ClockStatus::Holdover) {
        textAt(gfx, "Zeit lokal", left, baseline, Small);
    }

    if (view.flow.backup.valid && view.flow.backup.value > 0 && !view.flowOld) {
        const char* label = "Notstrom aktiv";
        const int width = textBounds(gfx, label, SmallBold).width + 20;
        gfx.fillRoundRect(right - width, baseline - 17, width, 25, 4, Black);
        textAt(gfx, label, right - width + 10, baseline, SmallBold, White);
    }
}

void liveStatus(Adafruit_GFX& gfx, const DashboardView& view, Area area, bool portrait) {
    gfx.drawFastHLine(area.x, area.y, area.w, Black);
    char time[8];
    formatTime(time, view.lastFlowUtcMs);
    char stand[28];
    snprintf(stand, sizeof(stand), "%s%s", time, view.flowOld ? "  Daten alt" : "");

    const bool connected = view.wifi == DataStatus::Ok;
    const char* labels[] = {"Stand", "WLAN", "Solar API", "Smart Meter", "NVS"};
    const char* values[] = {stand, statusText(view.wifi),
                            statusText(connected ? view.api : DataStatus::Offline, view.flowOld),
                            statusText(connected ? view.smartMeter : DataStatus::Offline, view.meterOld),
                            view.storageError ? "Fehler" : "OK"};
    if (portrait) {
        textAt(gfx, labels[0], area.x, area.y + 21, Small);
        textRight(gfx, values[0], area.right(), area.y + 21, SmallBold);
        for (int i = 1; i < 5; ++i) {
            const int column = (i - 1) % 2;
            const int row = (i - 1) / 2;
            const int x = area.x + column * area.w / 2;
            const int y = area.y + 47 + row * 42;
            textAt(gfx, labels[i], x, y, Small);
            textAt(gfx, values[i], x, y + 18, SmallBold);
        }
    } else {
        constexpr int ColumnOffsets[] = {0, 25, 41, 63, 85};
        for (int i = 0; i < 5; ++i) {
            const int x = area.x + area.w * ColumnOffsets[i] / 100;
            textAt(gfx, labels[i], x, area.y + 20, Small);
            textAt(gfx, values[i], x, area.y + 40, SmallBold);
        }
    }
}

void livePage(Adafruit_GFX& gfx, const DashboardView& view, const Layout& layout, bool portrait) {
    liveHeader(gfx, view, layout, portrait);
    const int footerY = gfx.height() - layout.liveFooterHeight;
    const Area body{layout.margin, layout.headerRule + 10, gfx.width() - 2 * layout.margin,
                    footerY - layout.headerRule - 19};
    const LiveTile tiles[] = {{Icon::Sun, "PV-Produktion", view.flow.pv},
                              {Icon::House, "Hausverbrauch", view.flow.house},
                              {Icon::Grid, "Stromnetz", view.flow.grid, view.gridDirection},
                              {Icon::Battery, "Batterie", view.flow.battery, view.batteryDirection}};
    for (int i = 0; i < 4; ++i) {
        if (portrait) {
            const int rowHeight = body.h / 4;
            const int y = body.y + i * rowHeight;
            if (i) gfx.drawFastHLine(body.x, y - 2, body.w, Black);
            liveTile(gfx, tiles[i], {body.x, y, body.w, rowHeight}, true);
        } else {
            const int columnWidth = body.w / 4;
            const int x = body.x + i * columnWidth;
            if (i) gfx.drawFastVLine(x, body.y + 10, body.h - 10, Black);
            constexpr int Inset = 10;
            liveTile(gfx, tiles[i], {x + (i ? Inset : 0), body.y, columnWidth - 2 * Inset, body.h}, false);
        }
    }
    liveStatus(gfx, view, {body.x, footerY, body.w, layout.liveFooterHeight}, portrait);
}

struct DayMetric {
    const char* label;
    DayValue reading;
    Unit unit{Unit::Energy};
};

void metricHeading(Adafruit_GFX& gfx, const DayMetric& metric, Area area, int baseline, Type type) {
    textAt(gfx, metric.label, area.x, baseline, type);
    textRight(gfx, qualityMark(metric.reading), area.right(), baseline, SmallBold);
}

void dailyTile(Adafruit_GFX& gfx, const DayMetric& metric, Area area, bool portrait) {
    const int valueY = area.y + (portrait ? 40 : 64);
    const int valueX = portrait ? area.x + area.w / 2 : area.x;
    if (portrait) {
        textAt(gfx, metric.label, area.x, area.y + 32, SmallBold);
        textRight(gfx, qualityMark(metric.reading), area.right(), valueY + UnitLineOffset, SmallBold);
    } else {
        metricHeading(gfx, metric, area, area.y + 21, Body);
    }
    valueAt(gfx, dayValue(metric.reading, metric.unit), valueX, valueY, area.right() - valueX,
            DailyNumber, portrait ? UnitPosition::Below : UnitPosition::Inline, Small);
}

void autonomyTile(Adafruit_GFX& gfx, DayValue reading, Area area) {
    gfx.drawRoundRect(area.x, area.y, area.w, area.h, 4, Black);
    constexpr int Inset = 15;
    const Area inner{area.x + Inset, area.y + Inset, area.w - 2 * Inset, area.h - 2 * Inset};
    const DayMetric metric{"Autarkie", reading, Unit::Percent};
    metricHeading(gfx, metric, inner, inner.y + 12, Body);
    valueAt(gfx, dayValue(reading, metric.unit), inner.x, inner.y + inner.h / 2 + 19,
            inner.w, LiveNumber, UnitPosition::Inline, Small);

    if (reading.quality & Known) {
        constexpr int BarHeight = 8;
        const int barY = inner.bottom() - BarHeight;
        gfx.drawRect(inner.x, barY, inner.w, BarHeight, Black);
        const int filled = std::lround((inner.w - 4) * std::clamp(reading.value, 0.0, 100.0) / 100);
        gfx.fillRect(inner.x + 2, barY + 2, filled, BarHeight - 4, Black);
    }
}

void dailyPage(Adafruit_GFX& gfx, const DashboardView& view, const Layout& layout, bool portrait) {
    heading(gfx, layout, "Tagesdaten");
    dateInHeader(gfx, view, layout, portrait);
    const bool timeKnown = view.clock != ClockStatus::Waiting;
    const auto reading = [&](Daily metric) {
        return timeKnown ? view.today.values[static_cast<size_t>(metric)] : DayValue{};
    };
    const DayMetric metrics[] = {{cfg::UseInverterTotalForPv ? "WR-Ertrag" : "PV-Ertrag", reading(Daily::Pv)},
                                 {"Verbrauch", reading(Daily::House)},
                                 {"Einspeisung", reading(Daily::Export)},
                                 {"PV-Spitze", timeKnown ? view.today.peak : DayValue{}, Unit::Power},
                                 {"PV direkt", reading(Daily::DirectPv)},
                                 {"Netzbezug", reading(Daily::Import)}};
    const int footerY = gfx.height() - (portrait ? 42 : 34);
    const Area body{layout.margin, layout.headerRule + 10, gfx.width() - 2 * layout.margin,
                    footerY - layout.headerRule - 19};
    Area autonomy{};
    if (portrait) {
        constexpr int FeatureHeight = 147;
        const int rowHeight = (body.h - FeatureHeight - 12) / 6;
        constexpr int Order[] = {0, 3, 1, 4, 2, 5};
        for (int i = 0; i < 6; ++i) {
            const int y = body.y + i * rowHeight;
            if (i && i % 2 == 0) gfx.drawFastHLine(body.x, y - 3, body.w, Black);
            dailyTile(gfx, metrics[Order[i]], {body.x, y + 4, body.w, rowHeight}, true);
        }
        autonomy = {body.x, body.bottom() - FeatureHeight, body.w, FeatureHeight};
    } else {
        const int columnWidth = body.w / 4;
        const int rowHeight = body.h / 2;
        for (int column = 0; column < 3; ++column) {
            const int x = body.x + column * columnWidth;
            if (column) gfx.drawFastVLine(x - 9, body.y + 5, body.h - 6, Black);
            dailyTile(gfx, metrics[column], {x, body.y, columnWidth - 20, rowHeight}, false);
            dailyTile(gfx, metrics[column + 3], {x, body.y + rowHeight + 4, columnWidth - 20, rowHeight}, false);
        }
        gfx.drawFastHLine(body.x, body.y + rowHeight - 2, 3 * columnWidth - 16, Black);
        autonomy = {body.x + 3 * columnWidth, body.y + 4, columnWidth, body.h - 4};
    }
    autonomyTile(gfx, timeKnown ? view.today.autonomy : DayValue{}, autonomy);

    gfx.drawFastHLine(body.x, footerY, body.w, Black);
    textAt(gfx, "~ ca.    * Teilwert", body.x, footerY + 23, Small);
}

int64_t tickTime(const CivilDay& day, int hour) {
    if (hour == 24) return day.endMs;
    const auto start = static_cast<time_t>(day.startMs / 1000);
    tm local{};
    localtime_r(&start, &local);
    local.tm_hour = hour;
    local.tm_isdst = -1;
    return static_cast<int64_t>(mktime(&local)) * 1000;
}

void pvChart(Adafruit_GFX& gfx, const DayView& day, Area area, bool portrait) {
    const int axisX = area.x + 37;
    const int right = area.right() - 25;
    const int bottom = area.bottom();
    const int width = right - axisX;
    const int64_t duration = day.day.endMs - day.day.startMs;
    if (duration <= 0) return;

    const int topKw = 2 * std::max(1, static_cast<int>(std::ceil(day.peak.value / 2000)));
    for (int tick = 0; tick <= 2; ++tick) {
        const int y = bottom - tick * area.h / 2;
        char label[16];
        snprintf(label, sizeof(label), "%d", tick * topKw / 2);
        textRight(gfx, label, axisX - 10, y + 5, Small);
        if (!tick) continue;
        for (int x = axisX + 1; x < right; x += 8) {
            gfx.drawFastHLine(x, y, std::min(3, right - x), Black);
        }
    }
    gfx.drawFastVLine(axisX, area.y, area.h + 1, Black);
    gfx.drawFastHLine(axisX, bottom, width + 1, Black);

    const int interval = portrait ? 12 : 6;
    for (int hour = 0; hour <= 24; hour += interval) {
        const auto time = tickTime(day.day, hour);
        const int x = axisX + width * (time - day.day.startMs) / duration;
        gfx.drawFastVLine(x, bottom, 6, Black);
        char label[16];
        snprintf(label, sizeof(label), "%02d:00", hour);
        textCenter(gfx, label, x, bottom + 24, Small);
    }

    int previousX = -1;
    int previousY = 0;
    const size_t count = std::min<size_t>(duration / HistoryBinMs, day.history.size());
    for (size_t i = 0; i < count; ++i) {
        const auto watts = day.history[i];
        if (watts == EmptyBin) {
            previousX = -1;
            continue;
        }
        const int64_t binCenter = static_cast<int64_t>(i) * HistoryBinMs + HistoryBinMs / 2;
        const int x = axisX + 1 + (width - 1) * binCenter / duration;
        const int y = bottom - 2 - (area.h - 3) * watts / (1000 * topKw);
        if (previousX >= 0) {
            gfx.drawLine(previousX, previousY, x, y, Black);
            gfx.drawLine(previousX, previousY + 1, x, y + 1, Black);
        } else {
            gfx.fillCircle(x, y, 1, Black);
        }
        previousX = x;
        previousY = y;
    }
}

void historyPage(Adafruit_GFX& gfx, const DashboardView& view, const Layout& layout, bool portrait) {
    heading(gfx, layout, portrait ? "PV-Verlauf" : "PV-Verlauf heute");
    dateInHeader(gfx, view, layout, portrait);
    const int chartTop = layout.headerRule + (portrait ? 113 : 50);
    const Area chart{layout.margin, chartTop, gfx.width() - 2 * layout.margin,
                     gfx.height() - chartTop - (portrait ? 61 : 36)};
    const bool hasSeries = view.clock != ClockStatus::Waiting && view.today.day.key &&
                           (view.today.peak.quality & Known);
    if (!hasSeries) {
        const char* message = view.clock == ClockStatus::Waiting ? "Warte auf die Uhrzeit" : "Noch keine PV-Messwerte";
        textCenter(gfx, message, gfx.width() / 2, chart.y + chart.h / 2, Body);
        return;
    }

    const int captionY = layout.headerRule + 29;
    textAt(gfx, "5-Minuten-Maxima in kW", chart.x, captionY, Small);
    const auto peak = power(Reading::of(view.today.peak.value));
    char summary[56];
    const auto partial = view.today.peak.quality & Partial;
    snprintf(summary, sizeof(summary), "Spitze %s %s%s", peak.digits, peak.unit, partial ? "  (Teilwert)" : "");
    if (portrait) textAt(gfx, summary, chart.x, captionY + 28, SmallBold);
    else textRight(gfx, summary, chart.right(), captionY, SmallBold);
    pvChart(gfx, view.today, chart, portrait);
}
}

void renderDashboard(Adafruit_GFX& canvas, const DashboardView& view) {
    const bool portrait = canvas.height() > canvas.width();
    const auto& layout = portrait ? Portrait : Landscape;
    canvas.fillScreen(White);
    canvas.setTextWrap(false);
    switch (view.page) {
        case Page::Live: livePage(canvas, view, layout, portrait); break;
        case Page::Daily: dailyPage(canvas, view, layout, portrait); break;
        case Page::History: historyPage(canvas, view, layout, portrait); break;
    }
}
