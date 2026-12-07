#include "DashboardView.hpp"

#include "DisplayFonts.hpp"
#include "Settings.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace {
constexpr uint16_t Black = 0;
constexpr uint16_t White = 1;
constexpr size_t AutonomyTile = 6;
using HiddenTiles = std::bitset<AutonomyTile + 1>;

struct Layout {
    int margin;
    int titleBaseline;
    int headerRule;
};

constexpr Layout Landscape{24, 37, 51};
constexpr Layout Portrait{16, 40, 81};

struct Area {
    int x;
    int y;
    int w;
    int h;

    int right() const { return x + w; }
    int bottom() const { return y + h; }
};

using Font = const GFXfont*;

constexpr Font Heading = &DisplayTitle;
constexpr Font Body = &DisplayBody;
constexpr Font Small = &DisplayLabel;
constexpr Font SmallBold = &DisplayLabelBold;
constexpr Font LiveNumber = &DisplayDigits70;
constexpr Font CompactNumber = &DisplayDigits58;
constexpr Font DailyNumber = &DisplayDigits47;
constexpr Font QualityMark = &DisplayTitle;

struct TextBounds {
    int x;
    int width;
};

TextBounds textBounds(Adafruit_GFX& gfx, const char* text, Font font) {
    gfx.setFont(font);
    int16_t x, y;
    uint16_t w, h;
    gfx.getTextBounds(text, 0, 0, &x, &y, &w, &h);
    return {x, w};
}

int textAt(Adafruit_GFX& gfx, const char* text, int x, int baseline, Font font, uint16_t color = Black) {
    const auto bounds = textBounds(gfx, text, font);
    gfx.setCursor(x - bounds.x, baseline);
    gfx.setTextColor(color);
    gfx.print(text);
    return bounds.width;
}

void textRight(Adafruit_GFX& gfx, const char* text, int right, int baseline, Font font) {
    textAt(gfx, text, right - textBounds(gfx, text, font).width, baseline, font);
}

void textCenter(Adafruit_GFX& gfx, const char* text, int center, int baseline, Font font) {
    textAt(gfx, text, center - textBounds(gfx, text, font).width / 2, baseline, font);
}

void heading(Adafruit_GFX& gfx, const Layout& layout, const char* title) {
    const auto width = gfx.width() - 2 * layout.margin;
    const auto font = textBounds(gfx, title, Heading).width <= width ? Heading : Body;
    textAt(gfx, title, layout.margin, layout.titleBaseline, font);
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

bool sameValue(const Value& before, const Value& after) {
    const bool sameUnit = before.unit == after.unit ||
                          (before.unit && after.unit && strcmp(before.unit, after.unit) == 0);
    return sameUnit && strcmp(before.digits, after.digits) == 0;
}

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

void valueAt(Adafruit_GFX& gfx, const Value& value, int x, int baseline, int width, Font preferred,
             UnitPosition unitPosition, Font unitFont) {
    constexpr int UnitGap = 9;
    const bool inlineUnit = value.unit && unitPosition == UnitPosition::Inline;
    const int reserved = inlineUnit ? textBounds(gfx, value.unit, unitFont).width + UnitGap : 0;
    const auto fits = [&](Font font) { return textBounds(gfx, value.digits, font).width + reserved <= width; };
    auto font = preferred;
    if (font == LiveNumber && !fits(font)) font = CompactNumber;
    if (font == CompactNumber && !fits(font)) font = DailyNumber;
    if (!fits(font)) font = Heading;
    if (!fits(font)) font = Body;
    const int digitsWidth = textAt(gfx, value.digits, x, baseline, font);
    if (value.unit) {
        textAt(gfx, value.unit, inlineUnit ? x + digitsWidth + UnitGap : x,
               inlineUnit ? baseline : baseline + UnitLineOffset, unitFont);
    }
}

enum class Icon { Sun, House, Grid, Battery };

void symbolStroke(Adafruit_GFX& gfx, int x1, int y1, int x2, int y2) {
    gfx.drawLine(x1, y1, x2, y2, Black);
    const bool mostlyHorizontal = std::abs(x2 - x1) >= std::abs(y2 - y1);
    const int offsetX = mostlyHorizontal ? 0 : 1;
    const int offsetY = mostlyHorizontal ? 1 : 0;
    gfx.drawLine(x1 + offsetX, y1 + offsetY, x2 + offsetX, y2 + offsetY, Black);
}

void icon(Adafruit_GFX& gfx, Icon kind, int x, int y) {
    switch (kind) {
        case Icon::Sun:
            gfx.fillCircle(x + 11, y + 11, 6, Black);
            gfx.fillCircle(x + 11, y + 11, 4, White);
            for (const int dx : {-1, 0, 1}) {
                for (const int dy : {-1, 0, 1}) {
                    if (dx || dy) symbolStroke(gfx, x + 11 + 8 * dx, y + 11 + 8 * dy,
                                               x + 11 + 10 * dx, y + 11 + 10 * dy);
                }
            }
            break;
        case Icon::House:
            symbolStroke(gfx, x + 1, y + 10, x + 11, y + 1);
            symbolStroke(gfx, x + 11, y + 1, x + 21, y + 10);
            gfx.fillRoundRect(x + 4, y + 9, 15, 13, 3, Black);
            gfx.fillRoundRect(x + 6, y + 11, 11, 9, 1, White);
            gfx.fillRoundRect(x + 9, y + 15, 5, 7, 1, Black);
            break;
        case Icon::Grid:
            symbolStroke(gfx, x + 3, y + 21, x + 11, y + 1);
            symbolStroke(gfx, x + 19, y + 21, x + 11, y + 1);
            gfx.fillRoundRect(x + 4, y + 7, 15, 2, 1, Black);
            gfx.fillRoundRect(x + 1, y + 13, 21, 2, 1, Black);
            gfx.fillRoundRect(x + 6, y + 18, 11, 2, 1, Black);
            break;
        case Icon::Battery:
            gfx.fillRoundRect(x, y + 4, 20, 15, 3, Black);
            gfx.fillRoundRect(x + 2, y + 6, 16, 11, 1, White);
            gfx.fillRoundRect(x + 19, y + 8, 4, 7, 1, Black);
            gfx.fillRoundRect(x + 4, y + 8, 5, 7, 1, Black);
            gfx.fillRoundRect(x + 11, y + 8, 5, 7, 1, Black);
            break;
    }
}

void flowArrow(Adafruit_GFX& gfx, int x, int centerY, bool right) {
    const int tip = x + (right ? 21 : 1);
    const int arm = x + (right ? 15 : 7);
    symbolStroke(gfx, x + (right ? 1 : 21), centerY, tip, centerY);
    symbolStroke(gfx, arm, centerY - 6, tip, centerY);
    symbolStroke(gfx, arm, centerY + 6, tip, centerY);
}

struct LiveTile {
    Icon symbol;
    const char* label;
    Reading reading;
    int8_t direction{};
    Reading charge{};
};

std::array<LiveTile, 4> liveTiles(const DashboardView& view) {
    return {{{Icon::Sun, "PV-Produktion", view.flow.pv},
             {Icon::House, "Hausverbrauch", view.flow.house},
             {Icon::Grid, "Stromnetz", view.flow.grid, view.gridDirection},
             {Icon::Battery, "Batterie", view.flow.battery, view.batteryDirection, view.flow.batterySoc}}};
}

int chargePercent(Reading charge) {
    return charge.valid ? static_cast<int>(std::lround(charge.value)) : -1;
}

void batteryValues(Adafruit_GFX& gfx, const LiveTile& tile, Area area, int baseline) {
    const int percent = chargePercent(tile.charge);
    Value charge{"--", "%"};
    if (percent >= 0) snprintf(charge.digits, sizeof(charge.digits), "%d", percent);
    valueAt(gfx, charge, area.x, baseline, area.w, LiveNumber, UnitPosition::Inline, Heading);

    if (percent >= 0) {
        const int barY = baseline + 11;
        gfx.drawRoundRect(area.x, barY, area.w, 12, 4, Black);
        const int filled = std::lround((area.w - 6) * percent / 100.0);
        gfx.fillRect(area.x + 3, barY + 3, filled, 6, Black);
    }

    const int flowY = baseline + 46;
    const auto watts = power(tile.reading);
    char amount[32];
    if (watts.unit) snprintf(amount, sizeof(amount), "%s %s", watts.digits, watts.unit);
    else snprintf(amount, sizeof(amount), "%s", watts.digits);
    int amountY = flowY;
    if (tile.reading.valid && tile.direction) {
        constexpr int ArrowSpace = 27;
        const char* label = tile.direction < 0 ? "Laden" : "Entladen";
        if (ArrowSpace + textBounds(gfx, label, SmallBold).width + textBounds(gfx, amount, SmallBold).width + 6 > area.w) {
            amountY += 19;
        }
        flowArrow(gfx, area.x, flowY - 5, tile.direction < 0);
        textAt(gfx, label, area.x + ArrowSpace, flowY, SmallBold);
    } else if (tile.reading.valid) {
        textAt(gfx, std::lround(std::abs(tile.reading.value)) == 0 ? "Ruhe" : "Kleiner Fluss",
               area.x, flowY, Small);
    }
    textRight(gfx, amount, area.right(), amountY, SmallBold);
}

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
    gfx.drawRoundRect(x, baseline - 17, width, 25, 7, Black);
    flowArrow(gfx, x + 8, baseline - 5, tile.direction < 0);
    textAt(gfx, label, x + 38, baseline, SmallBold);
}

void liveTile(Adafruit_GFX& gfx, const LiveTile& tile, Area area, bool portrait, bool hideValue) {
    const int labelY = area.y + 29;
    const int valueY = area.y + (portrait ? 88 : 99);
    icon(gfx, tile.symbol, area.x, labelY - 20);
    const int labelX = area.x + 33;
    textAt(gfx, tile.label, labelX, labelY, portrait ? Body : SmallBold);
    if (hideValue) return;
    if (tile.symbol == Icon::Battery && cfg::BatteryInstalled) {
        batteryValues(gfx, tile, area, valueY);
        return;
    }
    valueAt(gfx, power(tile.reading), area.x, valueY, area.w, LiveNumber,
            portrait ? UnitPosition::Inline : UnitPosition::Below, portrait ? Body : Small);
    if (tile.symbol == Icon::Grid || tile.symbol == Icon::Battery) {
        flowLabel(gfx, tile, area.x, valueY + (portrait ? 32 : 46));
    }
}

const char* issueText(DataStatus status) {
    switch (status) {
        case DataStatus::Ok: return "";
        case DataStatus::Incomplete: return "Teilwerte";
        case DataStatus::Offline: return "getrennt";
        case DataStatus::HttpError: return "HTTP-Fehler";
        case DataStatus::Invalid: return "JSON-Fehler";
        case DataStatus::MissingMeter: return "fehlt";
        case DataStatus::MeterLocation: return "Messpunkt?";
        case DataStatus::MeterStale: return "alt";
        case DataStatus::Config: return "Setup";
        case DataStatus::Waiting: return "wartet";
    }
    return "?";
}

int liveHeader(Adafruit_GFX& gfx, const DashboardView& view, Layout layout, bool portrait) {
    char wifi[24]{}, api[24]{}, meter[24]{};
    if (view.wifi != DataStatus::Ok) {
        snprintf(wifi, sizeof(wifi), "WLAN %s", issueText(view.wifi));
    } else {
        if (view.api != DataStatus::Ok) snprintf(api, sizeof(api), "API %s", issueText(view.api));
        if (view.smartMeter != DataStatus::Ok || view.meterOld) {
            const auto* issue = view.smartMeter == DataStatus::Ok ? "alt" : issueText(view.smartMeter);
            snprintf(meter, sizeof(meter), "Meter %s", issue);
        }
    }
    const bool backup = view.flow.backup.valid && view.flow.backup.value > 0 && !view.flowOld;
    const char* clock = view.clock == ClockStatus::Waiting ? "Zeit fehlt"
                        : view.clock == ClockStatus::Holdover ? "Zeit lokal" : "";
    const char* notices[] = {backup ? "Notstrom aktiv" : "", wifi, api, meter, view.flowOld ? "Daten alt" : "",
                             view.storageError ? "NVS-Fehler" : "", clock, cfg::Simulation ? "SIM" : ""};
    const int left = portrait ? layout.margin : gfx.width() / 2 - 63;
    const int right = gfx.width() - layout.margin;

    char time[8], stamp[16];
    formatTime(time, view.lastFlowUtcMs);
    snprintf(stamp, sizeof(stamp), "Stand %s", time);
    const auto stampType = view.flowOld ? SmallBold : Small;
    const int stampX = right - textBounds(gfx, stamp, stampType).width;
    const int stampBaseline = portrait ? layout.headerRule - 16 : layout.titleBaseline;
    textAt(gfx, stamp, stampX, stampBaseline, stampType);

    int x = left;
    int baseline = stampBaseline;
    for (const auto* notice : notices) {
        if (!*notice) continue;
        const auto width = textBounds(gfx, notice, SmallBold).width;
        const int rowRight = baseline == stampBaseline ? stampX - 15 : right;
        if (x + width > rowRight) {
            x = layout.margin;
            baseline += 20;
        }
        x += textAt(gfx, notice, x, baseline, SmallBold) + 15;
        layout.headerRule = std::max(layout.headerRule, baseline + 12);
    }
    heading(gfx, layout, "Aktuelle Daten");
    return layout.headerRule;
}

void livePage(Adafruit_GFX& gfx, const DashboardView& view, const Layout& layout, bool portrait, HiddenTiles hidden) {
    const int headerBottom = liveHeader(gfx, view, layout, portrait);
    const int bodyY = headerBottom + (portrait ? 13 : 25);
    const Area body{layout.margin, bodyY, gfx.width() - 2 * layout.margin, gfx.height() - bodyY - 20};
    const auto tiles = liveTiles(view);
    for (int i = 0; i < 4; ++i) {
        if (portrait) {
            const int rowHeight = body.h / 4;
            const int y = body.y + i * rowHeight;
            if (i) gfx.drawFastHLine(body.x, y - 2, body.w, Black);
            liveTile(gfx, tiles[i], {body.x, y, body.w, rowHeight}, true, hidden[i]);
        } else {
            const int columnWidth = body.w / 4;
            const int x = body.x + i * columnWidth;
            if (i) gfx.drawFastVLine(x, body.y + 10, body.h - 10, Black);
            constexpr int Inset = 10;
            liveTile(gfx, tiles[i], {x + (i ? Inset : 0), body.y, columnWidth - 2 * Inset, body.h}, false, hidden[i]);
        }
    }
}

struct DayMetric {
    const char* label;
    DayValue reading;
    Unit unit{Unit::Energy};
};

std::array<DayMetric, AutonomyTile + 1> dailyTiles(const DashboardView& view) {
    const bool timeKnown = view.clock != ClockStatus::Waiting;
    const auto reading = [&](Daily metric) {
        return timeKnown ? view.today.values[static_cast<size_t>(metric)] : DayValue{};
    };
    return {{{cfg::UseInverterTotalForPv ? "WR-Ertrag" : "PV-Ertrag", reading(Daily::Pv)},
             {"Verbrauch", reading(Daily::House)},
             {"Einspeisung", reading(Daily::Export)},
             {"PV-Spitze", timeKnown ? view.today.peak : DayValue{}, Unit::Power},
             {"PV direkt", reading(Daily::DirectPv)},
             {"Netzbezug", reading(Daily::Import)},
             {"Autarkie", timeKnown ? view.today.autonomy : DayValue{}, Unit::Percent}}};
}

void metricHeading(Adafruit_GFX& gfx, const DayMetric& metric, Area area, int baseline, Font font) {
    const auto* mark = qualityMark(metric.reading);
    if (*mark && textBounds(gfx, metric.label, font).width + textBounds(gfx, mark, QualityMark).width + 6 > area.w) {
        font = SmallBold;
    }
    textAt(gfx, metric.label, area.x, baseline, font);
    textRight(gfx, mark, area.right(), baseline + 4, QualityMark);
}

void dailyTile(Adafruit_GFX& gfx, const DayMetric& metric, Area area, bool portrait, bool hideValue) {
    const int valueY = area.y + (portrait ? 40 : 64);
    const int valueX = portrait ? area.x + area.w / 2 : area.x;
    if (portrait) {
        textAt(gfx, metric.label, area.x, area.y + 32, SmallBold);
        textRight(gfx, qualityMark(metric.reading), area.right(), valueY + UnitLineOffset + 4, QualityMark);
    } else {
        metricHeading(gfx, metric, area, area.y + 21, Body);
    }
    if (!hideValue) {
        valueAt(gfx, dayValue(metric.reading, metric.unit), valueX, valueY, area.right() - valueX,
                DailyNumber, portrait ? UnitPosition::Below : UnitPosition::Inline, Small);
    }
}

void autonomyTile(Adafruit_GFX& gfx, const DayMetric& metric, Area area, bool hideValue) {
    gfx.drawRoundRect(area.x, area.y, area.w, area.h, 4, Black);
    constexpr int Inset = 15;
    const Area inner{area.x + Inset, area.y + Inset, area.w - 2 * Inset, area.h - 2 * Inset};
    metricHeading(gfx, metric, inner, inner.y + 12, Body);
    if (hideValue) return;
    const auto& reading = metric.reading;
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

void dailyPage(Adafruit_GFX& gfx, const DashboardView& view, const Layout& layout, bool portrait, HiddenTiles hidden) {
    heading(gfx, layout, "Tagesdaten");
    dateInHeader(gfx, view, layout, portrait);
    const auto metrics = dailyTiles(view);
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
            const auto tile = Order[i];
            dailyTile(gfx, metrics[tile], {body.x, y + 4, body.w, rowHeight}, true, hidden[tile]);
        }
        autonomy = {body.x, body.bottom() - FeatureHeight, body.w, FeatureHeight};
    } else {
        const int columnWidth = body.w / 4;
        const int rowHeight = body.h / 2;
        for (int column = 0; column < 3; ++column) {
            const int x = body.x + column * columnWidth;
            if (column) gfx.drawFastVLine(x - 9, body.y + 5, body.h - 6, Black);
            const Area top{x, body.y, columnWidth - 20, rowHeight};
            const Area bottom{x, body.y + rowHeight + 4, columnWidth - 20, rowHeight};
            dailyTile(gfx, metrics[column], top, false, hidden[column]);
            dailyTile(gfx, metrics[column + 3], bottom, false, hidden[column + 3]);
        }
        gfx.drawFastHLine(body.x, body.y + rowHeight - 2, 3 * columnWidth - 16, Black);
        autonomy = {body.x + 3 * columnWidth, body.y + 4, columnWidth, body.h - 4};
    }
    autonomyTile(gfx, metrics[AutonomyTile], autonomy, hidden[AutonomyTile]);

    gfx.drawFastHLine(body.x, footerY, body.w, Black);
    int x = body.x + textAt(gfx, "~", body.x, footerY + 29, QualityMark) + 7;
    x += textAt(gfx, "ca.", x, footerY + 23, Small) + 20;
    x += textAt(gfx, "*", x, footerY + 29, QualityMark) + 7;
    textAt(gfx, "Teilwert", x, footerY + 23, Small);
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
        const auto font = textBounds(gfx, message, Body).width <= chart.w ? Body : Small;
        textCenter(gfx, message, gfx.width() / 2, chart.y + chart.h / 2, font);
        return;
    }

    const int captionY = layout.headerRule + 29;
    textAt(gfx, "5-Minuten-Maxima in kW", chart.x, captionY, Small);
    const auto peak = power(Reading::of(view.today.peak.value));
    char summary[56];
    const auto partial = view.today.peak.quality & Partial;
    snprintf(summary, sizeof(summary), "Spitze %s %s%s", peak.digits, peak.unit, partial ? " (Teilwert)" : "");
    if (portrait) textAt(gfx, summary, chart.x, captionY + 28, SmallBold);
    else textRight(gfx, summary, chart.right(), captionY, SmallBold);
    pvChart(gfx, view.today, chart, portrait);
}

void drawDashboard(Adafruit_GFX& canvas, const DashboardView& view, HiddenTiles hidden) {
    const bool portrait = canvas.height() > canvas.width();
    const auto& layout = portrait ? Portrait : Landscape;
    canvas.fillScreen(White);
    canvas.setTextWrap(false);
    canvas.setTextSize(1);
    switch (view.page) {
        case Page::Live: livePage(canvas, view, layout, portrait, hidden); break;
        case Page::Daily: dailyPage(canvas, view, layout, portrait, hidden); break;
        case Page::History: historyPage(canvas, view, layout, portrait); break;
    }
}
}

void renderDashboard(Adafruit_GFX& canvas, const DashboardView& view) {
    drawDashboard(canvas, view, {});
}

bool renderWhiteTileFrame(Adafruit_GFX& canvas, const DashboardView& shown, const DashboardView& next) {
    if (shown.page != next.page) return false;

    HiddenTiles hidden;
    if (shown.page == Page::Live) {
        const auto before = liveTiles(shown);
        const auto after = liveTiles(next);
        for (size_t i = 0; i < before.size(); ++i) {
            hidden[i] = !sameValue(power(before[i].reading), power(after[i].reading)) ||
                        before[i].direction != after[i].direction ||
                        chargePercent(before[i].charge) != chargePercent(after[i].charge);
        }
    } else if (shown.page == Page::Daily) {
        const auto before = dailyTiles(shown);
        const auto after = dailyTiles(next);
        for (size_t i = 0; i < before.size(); ++i) {
            hidden[i] = !sameValue(dayValue(before[i].reading, before[i].unit), dayValue(after[i].reading, after[i].unit));
        }
    }
    if (hidden.none()) return false;

    drawDashboard(canvas, shown, hidden);
    return true;
}
