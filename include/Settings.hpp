#pragma once

#include <cstddef>
#include <cstdint>

#if __has_include("LocalSettings.hpp")
#include "LocalSettings.hpp"
#endif
#ifndef DASH_WIFI_SSID
#define DASH_WIFI_SSID ""
#endif
#ifndef DASH_WIFI_PASSWORD
#define DASH_WIFI_PASSWORD ""
#endif
#ifndef DASH_FRONIUS_IP
#define DASH_FRONIUS_IP "0.0.0.0"
#endif
#ifndef DASH_NTP_PRIMARY
#define DASH_NTP_PRIMARY "pool.ntp.org"
#endif
#ifndef DASH_NTP_FALLBACK
#define DASH_NTP_FALLBACK ""
#endif
#ifndef DASH_OTA_ENABLED
#define DASH_OTA_ENABLED 0
#endif
#ifndef DASH_OTA_PASSWORD
#define DASH_OTA_PASSWORD ""
#endif
#ifndef DASHBOARD_SIMULATION
#define DASHBOARD_SIMULATION 0
#endif

namespace cfg {
inline constexpr char WifiSsid[] = DASH_WIFI_SSID;
inline constexpr char WifiPassword[] = DASH_WIFI_PASSWORD;
inline constexpr char FroniusIp[] = DASH_FRONIUS_IP;
inline constexpr uint16_t ApiPort = 80;
inline constexpr char MeterSerial[] = "635831725";
inline constexpr bool AllowMissingMeterLocation = false;  // Nur bei bestätigtem Netzübergabezähler.
inline constexpr bool BatteryInstalled = true;           // false nur bei sicher batterieloser Anlage.

// Nur aktivieren, wenn die Bedeutung des E_Total auf der eigenen Anlage geprüft wurde.
// Standard: DC-PV-Erzeugung aus P_PV, einschließlich möglicher Batterieladung aus PV.
inline constexpr bool UseInverterTotalForPv = false;
inline constexpr bool GridPowerFallback = true;           // Schätzung bis zum ersten bestätigten Zählerdelta.
inline constexpr double MaxPvW = 20000;
inline constexpr double MaxHouseW = 60000;
inline constexpr double MaxGridW = 55000;
inline constexpr double MaxBatteryW = 16000;
inline constexpr double DirectionDeadbandW = 10;          // Nur für die Anzeige.

inline constexpr uint32_t DataRefreshMs = 5 * 60 * 1000;  // PowerFlow und Smart Meter im Normalbetrieb.
inline constexpr bool Simulation = DASHBOARD_SIMULATION != 0;
inline constexpr uint32_t SimFlowPollMs = 5000;
inline constexpr uint32_t SimMeterPollMs = 30000;
inline constexpr uint32_t FlowPollMs = Simulation ? SimFlowPollMs : DataRefreshMs;
inline constexpr uint32_t MeterPollMs = Simulation ? SimMeterPollMs : DataRefreshMs;
inline constexpr uint32_t SolarApiMinSpacingMs = 4000;   // Fronius Solar API V1, §2.6.
inline constexpr uint32_t WifiRetryMs = 10000;
inline constexpr uint32_t ApiRetryMs = 10000;
inline constexpr uint32_t ApiTimeoutMs = 3000;
inline constexpr uint32_t StaleMs = 20000;               // Toleranz zusätzlich zum regulären Abfragetakt.
inline constexpr uint32_t FlowMaxAgeMs = FlowPollMs + StaleMs;
inline constexpr uint32_t MeterMaxAgeMs = MeterPollMs + StaleMs;
inline constexpr uint32_t IntegrationGapMs = FlowMaxAgeMs;
inline constexpr uint32_t MeterBoundaryMs = MeterMaxAgeMs > 90000 ? MeterMaxAgeMs : 90000;
inline constexpr uint32_t PvCounterBoundaryMs = FlowMaxAgeMs > 600000 ? FlowMaxAgeMs : 600000;
inline constexpr uint32_t PvCounterReportLagMs = 300000;
inline constexpr uint32_t SaveIntervalMs = 300000;

inline constexpr char TimeZoneName[] = "Europe/Vienna";
inline constexpr char PosixTz[] = "CET-1CEST,M3.5.0/2,M10.5.0/3";
inline constexpr char NtpPrimary[] = DASH_NTP_PRIMARY;
inline constexpr char NtpFallback[] = DASH_NTP_FALLBACK;
inline constexpr uint32_t NtpResyncMs = 3600000;
inline constexpr uint32_t NtpConfirmMs = 60000;
inline constexpr uint64_t NtpColdAdvanceMs = 36ULL * 60 * 60 * 1000;
inline constexpr uint32_t ClockJumpToleranceMs = 5000;

inline constexpr uint8_t DisplayRotation = 2;            // 180° im Querformat. 1/3 hoch.
inline constexpr uint32_t DisplayPollMs = 5000;           // Prüfung lokaler Anzeigeänderungen.
inline constexpr uint32_t FullRefreshMs = 30 * 60 * 1000;
inline constexpr bool PartialRefresh = true;
inline constexpr bool BalancedPartialRefresh = true;    // false verwendet die integrierte SSD1683-Wellenform.
inline constexpr bool WhiteTileRefresh = true;          // Geänderte Kachelwerte vor dem Neuzeichnen weiß löschen.
inline constexpr bool FastFullRefresh = true;           // Seitenwechsel und Bestätigung von Exit. Bei Kälte ggf. ausschalten.
inline constexpr uint32_t FastFullRetryMs = 10 * 60 * 1000;  // Wartezeit bis zum nächsten Schnellrefresh nach einem Timeout.
inline constexpr uint32_t FullOnlyMinMs = 30000;         // Schont das Panel bei deaktiviertem Teilrefresh.
inline constexpr bool AutoReturn = true;
inline constexpr uint32_t AutoReturnMs = 60000;
inline constexpr uint32_t DialDebounceMs = 12;

inline constexpr bool Debug = true;
inline constexpr uint32_t SimStageMs = 30000;
inline constexpr bool OtaEnabled = DASH_OTA_ENABLED != 0;
inline constexpr char OtaHostname[] = "fronius-dashboard";
inline constexpr char OtaPassword[] = DASH_OTA_PASSWORD;
inline constexpr uint32_t WatchdogSeconds = 35;

// CrowPanel ESP32-S3 5.79" V1.0, siehe Elecrow-Schaltplan und Beispiele.
namespace pin {
inline constexpr int Clock = 12;
inline constexpr int Mosi = 11;
inline constexpr int Reset = 47;
inline constexpr int Dc = 46;
inline constexpr int Cs = 45;
inline constexpr int Busy = 48;
inline constexpr int DisplayPower = 7;
inline constexpr int DialPrev = 6;
inline constexpr int DialNext = 4;
inline constexpr int DialConfirm = 5;
inline constexpr int Menu = 2;
inline constexpr int Exit = 1;
}

static_assert(DisplayRotation < 4, "DisplayRotation must be 0..3");
static_assert(!OtaEnabled || sizeof(OtaPassword) >= 17, "OTA requires a separate password of at least 16 characters");
static_assert(DataRefreshMs >= SolarApiMinSpacingMs && SimFlowPollMs >= SolarApiMinSpacingMs &&
              SimMeterPollMs >= SolarApiMinSpacingMs && SolarApiMinSpacingMs >= 4000, "Fronius request pacing");
static_assert(ApiTimeoutMs > 0 && ApiTimeoutMs <= 10000, "HTTP timeout out of bounds");
static_assert(DisplayPollMs >= 1000 && FullRefreshMs >= DisplayPollMs, "Display intervals out of bounds");
static_assert(MaxPvW < 65535 && MaxPvW > 0, "PV range must fit the history bins");
static_assert(IntegrationGapMs >= FlowPollMs, "Integration gap shorter than normal polling");
static_assert(SaveIntervalMs >= 30000, "Use a flash-friendly save interval");
static_assert(NtpConfirmMs >= 15000 && NtpResyncMs >= NtpConfirmMs, "SNTP intervals out of bounds");
}
