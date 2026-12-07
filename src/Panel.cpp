#include "Panel.hpp"

#include "ClockService.hpp"
#include "Settings.hpp"

#include <Arduino.h>
#include <SPI.h>
#include <array>
#include <cstring>

namespace {
constexpr int HalfBytes = 50;
constexpr int RightOffset = Panel::RowBytes - HalfBytes;
constexpr uint8_t LeftAddress = 0x80;
constexpr uint8_t CurrentRam = 0x24;
constexpr uint8_t PreviousRam = 0x26;
constexpr uint32_t WaveformLoadTimeoutMs = 1000;
constexpr uint32_t BusyTimeoutMs = 10000;
constexpr uint32_t SpiSpeed = 4000000;
constexpr size_t LutBytes = 227;

// Based on Tommy Othen's CrowPanel 5.79" measurements. See THIRD_PARTY_NOTICES.md.
// Each LUT is six 7-byte groups. Only its first group runs, with two equally long phases.
// Drive changing pixels towards their old colour first, then towards their new colour.
alignas(uint32_t) constexpr auto BalancedPartialLut = [] {
    constexpr size_t TableBytes = 42;
    constexpr uint8_t FramesPerPhase = 25;
    constexpr uint8_t Hold = 0x00;
    constexpr uint8_t DriveBlack = 0x40;
    constexpr uint8_t DriveWhite = 0x80;
    // VCOM, white to white, white to black, black to white, black to black.
    constexpr uint8_t phases[][2] = {{Hold, Hold}, {Hold, Hold}, {DriveWhite, DriveBlack},
                                    {DriveBlack, DriveWhite}, {Hold, Hold}};

    // Arduino-ESP32's SPI bulk write reads whole words. The pad byte is never sent.
    std::array<uint8_t, LutBytes + 1> lut{};
    for (size_t table = 0; table < std::size(phases); ++table) {
        const auto group = table * TableBytes;
        lut[group] = 1;      // Group repeat count.
        lut[group + 1] = phases[table][0] | FramesPerPhase;
        lut[group + 2] = phases[table][1] | FramesPerPhase;
        lut[group + 5] = 1;  // A/B repeat count.
        lut[group + 6] = 1;  // C/D repeat count, with both phases zero-length.
    }
    lut[224] = 0x02;  // 50 Hz.
    return lut;
}();

void busStart(bool data) {
    SPI.beginTransaction(SPISettings(SpiSpeed, MSBFIRST, SPI_MODE0));
    digitalWrite(cfg::pin::Dc, data ? HIGH : LOW);
    digitalWrite(cfg::pin::Cs, LOW);
}

void busEnd() {
    digitalWrite(cfg::pin::Cs, HIGH);
    SPI.endTransaction();
}

uint8_t lo(int value) { return static_cast<uint8_t>(value & 0xff); }
uint8_t hi(int value) { return static_cast<uint8_t>(value >> 8); }
}

bool Panel::idle(uint32_t timeoutMs) {
    const auto deadline = monotonicMs() + timeoutMs;
    while (digitalRead(cfg::pin::Busy) == HIGH) {
        if (monotonicMs() >= deadline) return false;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return true;
}

void Panel::send(uint8_t command, std::initializer_list<uint8_t> data) {
    busStart(false);
    SPI.transfer(command);
    busEnd();
    if (data.size()) {
        busStart(true);
        for (const auto byte : data) SPI.write(byte);
        busEnd();
    }
}

bool Panel::begin() {
    pinMode(cfg::pin::DisplayPower, OUTPUT);
    digitalWrite(cfg::pin::DisplayPower, HIGH);
    pinMode(cfg::pin::Cs, OUTPUT);
    pinMode(cfg::pin::Dc, OUTPUT);
    pinMode(cfg::pin::Reset, OUTPUT);
    pinMode(cfg::pin::Busy, INPUT);
    digitalWrite(cfg::pin::Cs, HIGH);
    SPI.begin(cfg::pin::Clock, -1, cfg::pin::Mosi, cfg::pin::Cs);
    digitalWrite(cfg::pin::Reset, LOW);
    delay(10);
    digitalWrite(cfg::pin::Reset, HIGH);
    delay(10);
    return idle(BusyTimeoutMs);
}

bool Panel::resetController() {
    send(0x12);  // SSD1683 software reset, preserves display RAM.
    delay(10);
    if (!idle(BusyTimeoutMs)) return false;
    send(0x18, {0x80});  // Internal temperature sensor.
    return true;
}

bool Panel::loadFastWaveform() {
    // Elecrow's 5.79_Global_refresh demo selects the fast OTP waveform via the temperature register.
    const auto load = [](uint8_t sequence) {
        send(0x22, {sequence});
        send(0x20);
        delay(10);  // These short LUT operations can finish before the display BUSY poll sees them.
        return idle(WaveformLoadTimeoutMs);
    };
    if (!load(0xb1)) return false;
    send(0x1a, {0x64, 0x00});
    return load(0x91);
}

void Panel::loadBalancedPartialWaveform() {
    send(0x32);
    busStart(true);
    SPI.writeBytes(BalancedPartialLut.data(), LutBytes);
    busEnd();
    send(0x3f, {0x22});  // Discharge the panel after the last phase.
    send(0x03, {0x17});  // Gate voltage.
    send(0x04, {0x41, 0xa8, 0x32});  // Source voltages, VSH1 = +15 V and VSL = -15 V.
    send(0x2c, {0x30});  // VCOM.
}

void Panel::writeRows(bool left, uint8_t command, Rows rows, const uint8_t* frame) {
    if (!rows.changed()) return;
    const uint8_t target = left ? LeftAddress : 0;
    const uint8_t firstX = left ? 0 : HalfBytes - 1;
    const uint8_t lastX = left ? HalfBytes - 1 : 0;
    const int lastY = rows.end - 1;
    send(0x11 | target, {static_cast<uint8_t>(left ? 0x03 : 0x02)});
    send(0x44 | target, {firstX, lastX});
    send(0x45 | target, {lo(rows.begin), hi(rows.begin), lo(lastY), hi(lastY)});
    send(0x4e | target, {firstX});
    send(0x4f | target, {lo(rows.begin), hi(rows.begin)});
    send(command | target);

    // Each SSD1683 exposes 396 columns of its 400. The seam byte (49) is
    // written to both chips: each chip uses the visible nibble on its side.
    constexpr int BatchRows = 8;
    alignas(uint32_t) std::array<uint8_t, BatchRows * HalfBytes> bytes{};
    const int offset = left ? 0 : RightOffset;
    busStart(true);
    int buffered = 0;
    for (int row = rows.begin; row < rows.end; ++row) {
        if (frame) memcpy(bytes.data() + buffered * HalfBytes, frame + row * RowBytes + offset, HalfBytes);
        if (++buffered == BatchRows || row + 1 == rows.end) {
            SPI.writeBytes(bytes.data(), buffered * HalfBytes);
            buffered = 0;
        }
    }
    busEnd();
}

bool Panel::activate(uint8_t sequence) {
    send(0x22, {sequence});
    send(0x20);
    const auto started = monotonicMs();
    while (digitalRead(cfg::pin::Busy) == LOW) {
        if (monotonicMs() - started >= 200) return false;
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return idle(BusyTimeoutMs);
}

bool Panel::full(const uint8_t* frame, FullMode mode) {
    if (!resetController()) return false;
    const bool fast = mode == FullMode::Fast;
    if (fast && !loadFastWaveform()) return false;

    constexpr Rows all{0, Height};
    for (const bool left : {true, false}) {
        writeRows(left, PreviousRam, all, nullptr);  // Zero red plane for the panel's OTP full waveform.
        writeRows(left, CurrentRam, all, frame);
    }
    if (fast) send(0x21, {0x40, 0x10});  // Bypass red as zero and cascade both controllers.
    send(0x3c, {static_cast<uint8_t>(fast ? 0x03 : 0x01)});
    if (!activate(fast ? 0xc7 : 0xf7)) return false;
    for (const bool left : {true, false}) {
        writeRows(left, PreviousRam, all, frame);
        writeRows(left, CurrentRam, all, frame);
    }
    return true;
}

Panel::Rows Panel::changedRows(bool left, const uint8_t* frame, const uint8_t* previous) {
    Rows result;
    const int offset = left ? 0 : RightOffset;
    for (int row = 0; row < Height; ++row) {
        const int base = row * RowBytes + offset;
        if (memcmp(frame + base, previous + base, HalfBytes) != 0) {
            if (!result.changed()) result.begin = row;
            result.end = row + 1;
        }
    }
    return result;
}

bool Panel::partial(const uint8_t* frame, const uint8_t* previous) {
    const auto left = changedRows(true, frame, previous);
    const auto right = changedRows(false, frame, previous);
    if (!left.changed() && !right.changed()) return true;

    writeRows(true, CurrentRam, left, frame);
    writeRows(false, CurrentRam, right, frame);
    send(0x3c, {0x80});
    send(0x21, {0x00, 0x10});  // Compare both RAM planes, cascade both controllers.
    if constexpr (cfg::BalancedPartialRefresh) loadBalancedPartialWaveform();
    const uint8_t sequence = cfg::BalancedPartialRefresh ? 0xcf : 0xff;  // Loaded LUT or controller OTP.
    if (!activate(sequence)) return false;

    // The waveform may switch the RAM banks. Seed both with the shown pixels.
    writeRows(true, PreviousRam, left, frame);
    writeRows(false, PreviousRam, right, frame);
    writeRows(true, CurrentRam, left, frame);
    writeRows(false, CurrentRam, right, frame);
    return true;
}
