# Fronius PV-Energie-Dashboard

Firmware für das monochrome Elecrow CrowPanel ESP32-S3 5.79″ und den Fronius Symo GEN24 10.0 mit Smart Meter TS 65A-3. Das Dashboard ruft alle Energiedaten per WLAN aus der lokalen Fronius Solar API ab. Aktuelle Leistung, Tagesbilanz und PV-Verlauf haben jeweils eine eigene Seite.

## Inbetriebnahme

1. Python 3, Git und PlatformIO Core installieren. Alternativ funktioniert die PlatformIO-Erweiterung für VS Code.

   ~~~sh
   python3 -m venv .venv
   source .venv/bin/activate
   python -m pip install platformio==6.1.19
   ~~~

2. Die lokale Konfiguration anlegen. SSID, WLAN-Passwort und die IPv4-Adresse des Wechselrichters eintragen. Das ESP32-S3-Modul benötigt ein 2,4-GHz-WLAN. Die Seriennummer ist auf **635831725** vorbelegt. Wenn die Anlage sicher keinen Batteriespeicher hat, kann `BatteryInstalled` auf `false` gesetzt werden.

   ~~~sh
   cp -n include/LocalSettings.example.hpp include/LocalSettings.hpp
   ~~~

   `include/LocalSettings.hpp` wird von Git ignoriert. Zugangsdaten gehören ausschließlich in diese Datei. Die daraus gebaute Firmware enthält die Zugangsdaten und ist für das eigene Gerät bestimmt.

3. Die Weboberfläche des GEN24 über dessen lokale IP öffnen. Mit einem berechtigten Konto unter **Kommunikation → Solar API** die Solar API aktivieren und speichern. Die Adresse des Wechselrichters möglichst im Router per DHCP reservieren. Wenn Display und Wechselrichter in unterschiedlichen VLANs liegen, muss der konfigurierte TCP-Port vom Display aus erreichbar sein. Eine Gastnetz-Isolation kann auch bei verbundenem WLAN den Zugriff verhindern.

   Beide lokalen URLs lassen sich vom Rechner im Heimnetz testen. Die Beispieladresse durch die tatsächliche DHCP-Adresse ersetzen.

   ~~~sh
   curl --fail --max-time 3 'http://192.168.1.100/solar_api/v1/GetPowerFlowRealtimeData.fcgi'
   # Vor der zweiten Abfrage mindestens 4 Sekunden warten.
   curl --fail --max-time 3 'http://192.168.1.100/solar_api/v1/GetMeterRealtimeData.cgi?Scope=System'
   ~~~

   Unter `Head.Status.Code` sollte `0` stehen. Im zweiten Ergebnis sollte der richtige Zähler unter `Body.Data` mit `Details.Serial` und `Meter_Location_Current: 0` zu finden sein. Der Wert `0` kennzeichnet die Einbauposition am Netzübergabepunkt. [Fronius Solar API V1, §2.6, §3, §4.8 und §4.11](https://github.com/michaelradhuber/Fronius_Solar_Display/blob/c21cea6d2e9eb7f25c6444dd53fecd17f6d0dcf3/docs/solar_api.pdf)

4. CrowPanel mit einem USB-C-Datenkabel verbinden, kompilieren und übertragen. Der CH340C ist als serieller Port sichtbar. Wenn mehrere Ports angeschlossen sind, `--upload-port` verwenden, etwa `/dev/ttyUSB0` unter Linux oder `COM5` unter Windows.

   ~~~sh
   pio device list
   pio run -e crowpanel
   pio run -e crowpanel -t upload
   pio device monitor -e crowpanel
   ~~~

   Falls der automatische Bootloader-Einstieg scheitert, **BOOT** gedrückt halten, **RESET** kurz drücken und **BOOT** wieder loslassen. Im Monitor ist die Baudrate `115200`.

## Hardware und Bibliotheken

| Bauteil | Ausführung |
|---|---|
| CrowPanel | Elecrow CrowPanel ESP32-S3 5.79″ V1.0, ESP32-S3-WROOM-1-N8R8, 8 MB Flash und 8 MB PSRAM |
| Anzeige | Monochrom, 792 × 272 sichtbar, 4-Draht-SPI, zwei kaskadierte SSD1683 |
| Programmierung | USB-C über CH340C und UART0 |
| PlatformIO | Core 6.1.19, `espressif32` 6.12.0, Arduino-ESP32 2.0.17 |
| Speicherlayout | `default_8MB.csv` mit zwei App-Slots und NVS. Das generische S3-Boardprofil verwendet hier den internen RAM. Die Firmware setzt keinen PSRAM voraus. |
| Bibliotheken | ArduinoJson 7.4.2, Adafruit GFX 1.12.1, Adafruit BusIO 1.17.1 als GFX-Abhängigkeit |
| Arduino/ESP-IDF | `WiFi`, `HTTPClient`, `SPI`, `Preferences`, `ArduinoOTA`, SNTP, FreeRTOS und Task-Watchdog aus dem Framework |

| Signal | GPIO | Verhalten |
|---|---:|---|
| SPI SCK / MOSI | 12 / 11 | Hardware-SPI, Modus 0, 4 MHz. Kein MISO. |
| EPD CS / D/C / RESET | 45 / 46 / 47 | CS und RESET aktiv Low |
| EPD BUSY | 48 | High während eines Refreshs |
| EPD Versorgung | 7 | High aktiviert das Panel |
| Regler zurück / vor / Druck | 6 / 4 / 5 | Jeweils eigener Kontakt, aktiv Low |
| Menü / Exit | 2 / 1 | Aktiv Low |

Belegung und 800 Controller-Spalten für 792 sichtbare Pixel stammen aus Elecrows Schaltplan, `5.79_key` und `5.79_partial_refresh`. Der modellspezifische Treiber in `src/Panel.cpp` adressiert beide SSD1683 separat und berücksichtigt das gemeinsame Byte an der Displaynaht. Er benutzt die im Controller hinterlegten Wellenformen. [Elecrow-Herstellerrepo mit Schaltplan und Beispielen](https://github.com/Elecrow-RD/CrowPanel-ESP32-5.79-E-paper-HMI-Display-with-272-792/tree/453aa9ec9ccb94bc0c91c81c68eaeef851317aee) · [Unabhängige Messungen an diesem Panel](https://github.com/tommyothen/esphome-crowpanel-epaper/blob/a924be0c7a26031ee600e452ee32549092df5d0f/docs/crowpanel-579.md)

## Bedienung

- **Aktuelle Daten** zeigen PV-Produktion, Hausverbrauch und Netzfluss mit großen Zahlen. In der Batteriekachel steht der Ladestand als großer Prozentwert mit Balken. Darunter stehen Flussrichtung und Lade- oder Entladeleistung. Rechts im Kopfbereich zeigt `Stand HH:MM` die lokale Uhrzeit des letzten verwertbaren PowerFlow-Abrufs. Vor der ersten bekannten Abrufzeit steht dort `Stand --:--`. Hinweise zu Verbindungsproblemen, alten Daten, Zeit, Speicher und aktivem Notstrom erscheinen neben oder unter der Überschrift.
- **Tagesdaten** gruppieren PV-Ertrag und PV-Spitze, Verbrauch und direkten PV-Eigenverbrauch sowie Einspeisung und Netzbezug. Die Autarkie steht in einem eigenen Feld mit Prozentwert und Balken.
- **PV-Verlauf** zeigt die 5-Minuten-Maxima von `P_PV` über den lokalen Kalendertag mit der beobachteten Spitze. Zeitfenster ohne Messpunkte bleiben als Lücken sichtbar.
- Regler **vor** oder **drücken** wechselt zur nächsten Ansicht. Regler **zurück** wechselt zur vorigen Ansicht. **Menü** führt einen regulären Vollrefresh der aktuellen Seite aus. **Exit** öffnet die Hauptseite und fragt beide Datenquellen vorzeitig ab. Ist die Hauptseite bereits geöffnet, werden geänderte Kachelwerte über einen weißen Zwischenschritt aktualisiert. Bei identischer Anzeige bestätigt ein schneller Vollrefresh den Abruf. Der Fronius-Mindestabstand gilt auch dabei. Nach 60 Sekunden ohne Eingabe kehrt die Anzeige standardmäßig zur Hauptseite zurück.
- Ab rund 1.000 W wechselt die Darstellung automatisch auf kW. `0 W` ist ein gültiger Messwert und `--` bedeutet fehlende Daten. In Netz- und Batteriefeldern erscheint die Richtung erst oberhalb der Toleranz. Eine bestehende Richtung endet bei 60 % der Schwelle oder beim Vorzeichenwechsel.
- `~` markiert angenäherte Tageswerte. `*` markiert Teilwerte aufgrund unvollständiger Abdeckung oder noch ausstehender Messungen. Bei Verbindungsverlust bleiben die letzten Werte mit dem Hinweis `Daten alt` und der Uhrzeit des letzten erfolgreichen PowerFlow-Abrufs sichtbar. Fehlende Messwerte werden mit `--` angezeigt. `Zeit lokal` bedeutet, dass die Uhr aus der letzten bestätigten Synchronisation weiterläuft.

## Datenquellen und Vorzeichen

Die Firmware fragt PowerFlow und den Smart Meter standardmäßig alle fünf Minuten über zwei lokale HTTP-GET-Endpunkte ab. Zwischen Aufrufen liegen mindestens vier Sekunden. **Exit** zieht den nächsten Abruf vor. Ein bereits anstehender Smart-Meter-Abruf kann zuerst abgeschlossen werden. Erst eine verwertbare PowerFlow-Antwort auf einen nach dem Tastendruck begonnenen Abruf bestätigt **Exit**. Bei einem Fehler wird der betreffende Endpunkt separat erneut versucht. Die Firmware prüft HTTP-Status, Antwortgröße, JSON, `Head.Status.Code`, Datentypen und Wertebereiche. [Fronius Solar API V1, §2.6, §4.8 und §4.11](https://github.com/michaelradhuber/Fronius_Solar_Display/blob/c21cea6d2e9eb7f25c6444dd53fecd17f6d0dcf3/docs/solar_api.pdf)

| Anzeige | Solar API V1 und Umrechnung |
|---|---|
| PV-Produktion | `GetPowerFlowRealtimeData.fcgi` → `Body.Data.Site.P_PV`. Beim GEN24 PV-Leistung auf der DC-Seite. |
| Hausverbrauch | `-Site.P_Load` für den Verbraucherbetrieb. Ein deutlich positives `P_Load` steht laut Fronius für eine Erzeugung im Lastzweig und eignet sich nicht als Hausverbrauch. |
| Netzbezug / Einspeisung | `Site.P_Grid` bei `Site.Meter_Location = "grid"`. Positiv ist Netzbezug, negativ Einspeisung. |
| Batterieladung / Entladung | `Site.P_Akku`. Negativ ist Laden, positiv Entladen. `null` ist unbekannt. Die Einstellung für eine sicher batterielose Anlage erlaubt bei der Tagesrechnung die Annahme eines dauerhaft inaktiven Speichers. |
| Batterieladestand | `Body.Data.Inverters.1.SOC` aus derselben PowerFlow-Antwort. Die Anzeige rundet auf ganze Prozent. Fehlende oder ungültige Werte und ein deaktivierter Speicher ergeben `-- %` bei konfiguriertem Speicher. |
| Notstrom | `Site.BackupMode`. Nur ein aktuelles, boolesches `true` zeigt den aktiven Notstrombetrieb. |
| Smart-Meter-Zähler | `GetMeterRealtimeData.cgi?Scope=System` → `Body.Data.<Id>`. Auswahl über `Details.Serial`, unabhängig von `<Id>`. `Enable = 0`, `Visible = 0` und ein stehen gebliebener `TimeStamp` werden berücksichtigt. |
| Netzenergie | `EnergyReal_WAC_Plus_Absolute` ist Bezug, `EnergyReal_WAC_Minus_Absolute` Einspeisung, jeweils in Wh. Nur am bestätigten Netzübergabepunkt sind `EnergyReal_WAC_Sum_Consumed` / `EnergyReal_WAC_Sum_Produced` gültige Ersatzfelder. |

Maßgeblich ist die Fronius-Originalspezifikation `42,0410,2012,EN 021-15052025` vom 15. Mai 2025, die über eine öffentlich gespiegelte Kopie geprüft wurde. Die JSON-Struktur wurde zusätzlich mit veröffentlichten GEN24-Antworten abgeglichen. Der Zugriff auf den Hersteller-Download war aus der Cloud gesperrt. [Fronius Solar API V1](https://github.com/michaelradhuber/Fronius_Solar_Display/blob/c21cea6d2e9eb7f25c6444dd53fecd17f6d0dcf3/docs/solar_api.pdf) · [GEN24- und TS-65A-3-Beispielantworten](https://github.com/farmio/fronius-solarapi/tree/de024eb0f12e8e2876a302fede98e068ad4fe239/tests/fixtures/gen24)

## Tagesbilanz und Speicherung

Gezählt wird vom Beginn des lokalen Wiener Kalendertags bis zur letzten gültigen Stichprobe. Die Firmware rechnet intern mit Wh und W. Auf dem Display stehen kWh, Prozent und Leistung in W oder kW. Ein Tageswechsel verwendet echte lokale Mitternacht, auch an Tagen mit 23 oder 25 Stunden.

| Tageswert | Berechnung |
|---|---|
| **PV-Ertrag** | Standardmäßig trapezförmige Integration von `Site.P_PV` auf der DC-Seite. Das erfasst auch PV-Energie, die in den Speicher fließt. `E_Day` und `E_Year` bleiben beim GEN24 laut Spezifikation leer. Das kumulative `Site.E_Total` erfasst AC-Energie und wird beim GEN24 seit Firmware 1.14 ca. alle fünf Minuten aktualisiert. Wer ausdrücklich diesen AC-Wert anzeigen möchte, aktiviert `UseInverterTotalForPv`. Die Anzeige heißt dann **WR-Ertrag**. |
| **Netzbezug / Einspeisung** | Differenzen der jeweiligen Smart-Meter-Zähler seit Tagesbeginn. Im selben Tag zählt der Zähler auch über WLAN-Ausfälle und Neustarts hinweg. Wird erstmals später am Tag ein Referenzstand verfügbar, bleibt die `P_Grid`-Schätzung bis zu diesem Stand erhalten. Ab dem Referenzstand zählen die Zählerdifferenzen. Gemischte Werte tragen `~*`. Wenn ein Zählerdelta den Tagesbeginn abdeckt, zählt dieses Delta für den abgedeckten Zeitraum. |
| **Verbrauch** | Integration der gemeldeten Hauslast `L = -P_Load`. Die Batterieladung wird dem Hausverbrauch nicht hinzuaddiert. |
| **PV direkt** | Geschätzter direkter PV-Eigenverbrauch im Haus. Je Stichprobe `clamp(L − max(P_Grid, 0) − max(P_Akku, 0), 0, P_PV)`. Netzbezug und volle gemeldete Batterieentladung werden zuerst der Last zugeordnet. Dadurch ist der Wert konservativ. Aus PV gespeicherte Energie taucht hier weder beim Laden noch bei späterer Entladung ein zweites Mal auf. |
| **Autarkie** | `100 × ∫max(L − max(P_Grid, 0), 0) / ∫L`, über dieselben Intervalle mit gültiger Last und Netzleistung. Enthält die örtliche Versorgung einschließlich Batterie, ohne Herkunftsnachweis für gespeicherte Energie. Bei gleichzeitiger Netzladung kann die Schätzung niedriger ausfallen. Bei fehlender belastbarer Last oder einem Nenner von null erscheint `--`. |
| **PV-Spitze** | Maximum der tatsächlich beobachteten `P_PV`-Stichproben des Tages. Kurze Spitzen zwischen Abfragen können fehlen. |

Am Tageswechsel werden bei zwei Zählerständen nahe Mitternacht nur die zeitanteiligen Differenzen dem neuen Tag zugerechnet und mit `~` gekennzeichnet. Bei einer größeren Lücke über die Tagesgrenze oder beim ersten Start mitten am Tag dient die erste gültige Messung als neuer Referenzstand. Danach ist nur der beobachtete Teil des Tages verfügbar. Ein einzelner unplausibler Sprung wird zunächst verworfen. Bestätigt ein Folgewert den Wechsel auf einen neuen Zählerstand, werden weitere Differenzen ab dort gezählt und der Tag bleibt als `*` gekennzeichnet.

Leistungen werden nur zwischen gültigen zeitnahen Stichproben integriert. Beim Fünf-Minuten-Takt beruhen diese Tageswerte und der PV-Verlauf auf entsprechend gröberen Stichproben. Bei einem Fehler oder einer größeren Lücke bleibt die Bilanz ein Teilwert. Der GEN24 stellt das dokumentierte lokale Archiv `GetArchiveData.cgi` nicht bereit. Smart-Meter-Zähler können fehlende Netzenergie innerhalb desselben Tages wiederherstellen. [Fronius Solar API V1, §4.1.5, §4.8.6, §4.11.5 und §5.1.1](https://github.com/michaelradhuber/Fronius_Solar_Display/blob/c21cea6d2e9eb7f25c6444dd53fecd17f6d0dcf3/docs/solar_api.pdf)

Der ESP32 sichert nur geänderte Datensätze, normalerweise alle fünf Minuten und zusätzlich beim Tageswechsel. Zwei wechselnde NVS-Datensätze mit Prüfsumme, Formatversion und fortlaufender Nummer ermöglichen die Wiederaufnahme nach einem unterbrochenen Schreibvorgang. Gesichert werden Referenzstände, Summen, Qualitätsmerkmale, Spitzenwert und Diagrammdaten. Bei einem Stromausfall können bis zum Speicherintervall an integrierten Werten und Kurvenpunkten verloren gehen. Echte Zählerdifferenzen seit dem letzten gültigen Speicherstand werden nachgeholt, sofern sie demselben Tag zugeordnet werden können.

## Uhrzeit, E-Paper und Dauerbetrieb

- Beim Kaltstart bleiben die Tageswerte bis zur ersten plausiblen SNTP-Zeit ausgesetzt. Sobald eine gültige Tageszeit vorliegt, zieht die Firmware einen PowerFlow- und Smart-Meter-Abruf vor. Die letzte gesicherte Messzeit setzt eine Untergrenze. Nach einer Synchronisation läuft die Dashboard-Uhr monoton weiter, auch wenn SNTP ausfällt. Ein größerer Zeitsprung sowie ein weiter Sprung vom gesicherten Stand beim Kaltstart müssen durch eine zweite konsistente Antwort bestätigt werden. Mit einem lokalen NTP-Server im LAN kann die Anlage nach einem Stromausfall auch ohne Internet den Tag korrekt bestimmen.
- E-Paper-Aktualisierung und Solar-API-Abfrage sind getrennt. Reguläre Messwertänderungen verwenden standardmäßig einen Teilrefresh, der nur geänderte Zeilenbänder überträgt. Die SSD1683-Wellenform wirkt technisch auf das ganze Panel. Seitenwechsel verwenden Elecrows Fast Full Refresh. Ein regulärer Vollrefresh erfolgt beim Start, per **Menü** und standardmäßig alle 30 Minuten. [Elecrow-Beispiel `5.79_Global_refresh`](https://github.com/Elecrow-RD/CrowPanel-ESP32-5.79-E-paper-HMI-Display-with-272-792/tree/453aa9ec9ccb94bc0c91c81c68eaeef851317aee/example/arduino/Examples/5.79_Global_refresh)
- Der ausgewogene Teilrefresh treibt umschaltende Pixel für je 25 Bilder in beide Richtungen. Er vertieft dabei erst die alte Farbe und stellt dann die neue dar. Gleichbleibende Pixel bekommen keinen Schwarz- oder Weißimpuls. Bei 50 Hz dauert die Wellenform rund eine Sekunde zuzüglich Übertragung und Controllerlaufzeit. [Messungen am CrowPanel 5,79″](https://github.com/tommyothen/esphome-crowpanel-epaper/blob/a924be0c7a26031ee600e452ee32549092df5d0f/docs/crowpanel-579.md) · [Lizenzhinweis](THIRD_PARTY_NOTICES.md)
- Auf **Aktuelle Daten** und **Tagesdaten** blendet ein weißer Zwischenrefresh geänderte Kachelwerte kurz aus. Ein zweiter Teilrefresh zeigt die neuen Werte an. Das betrifft auch Änderungen der angezeigten Flussrichtung oder des Batterieladestands. Die Auswahl richtet sich nach dem angezeigten Wert samt Einheit. Überschriften, Symbole und unveränderte Kacheln bleiben im Zwischenbild sichtbar.
- Elecrow nennt 0–50 °C als Betriebsbereich für das Panel. Die Lesbarkeit und das Ghosting sind am eigenen Panel zu prüfen, besonders am Rand des Temperaturbereichs. Bei deaktiviertem Teilrefresh liegt zwischen Vollupdates durch reine Datenänderungen ein Mindestabstand von 30 Sekunden.
- Bedienung, HTTP-Abfragen und Display laufen getrennt. Der Regler hat zeitbasierte Entprellung. Der ESP32 bleibt im Betrieb. Bei ausbleibendem BUSY-Signal wird der Panel-Treiber erneut initialisiert. Ein Task-Watchdog überwacht Hauptschleife, Netzwerktask und Displaytask.
- Nach einem Timeout beim Fast Full Refresh wechselt der Treiber vorübergehend auf reguläre Vollrefreshs. Standardmäßig probiert er den schnellen Modus nach zehn Minuten erneut anlässlich eines geeigneten Refreshs.

## Konfiguration

| Einstellung | Vorgabe und Wirkung |
|---|---|
| `DASH_WIFI_SSID`, `DASH_WIFI_PASSWORD` | Leere Platzhalter, in `LocalSettings.hpp` eintragen |
| `DASH_FRONIUS_IP`, `ApiPort` | `0.0.0.0` und Port `80` |
| `MeterSerial`, `AllowMissingMeterLocation` | `635831725` und `false`. Standortprüfung nur lockern, wenn der Zähler am Netzübergabepunkt installiert ist und das Feld in der Firmware fehlt. |
| `BatteryInstalled` | `true`. Für eine Anlage ohne Speicher ausdrücklich `false` setzen. |
| `UseInverterTotalForPv`, `GridPowerFallback` | `false` und `true`. AC-Tageszähler als alternative Anzeige und Integration von `P_Grid` bis zum ersten brauchbaren Referenzstand je Netzrichtung. |
| `MaxPvW`, `MaxHouseW`, `MaxGridW`, `MaxBatteryW` | 20.000 / 60.000 / 55.000 / 16.000 W als Plausibilitätsgrenzen, bei Bedarf an die Anlage anpassen |
| `DirectionDeadbandW` | 10 W, wirkt auf Richtungspfeile ohne die Energieintegration zu ändern |
| `DataRefreshMs`, `SolarApiMinSpacingMs` | 300.000 / 4.000 ms. Der erste Wert steuert im Normalbetrieb den automatischen Abruf von PowerFlow und Smart Meter. |
| `WifiRetryMs`, `ApiRetryMs`, `ApiTimeoutMs` | 10.000 / 10.000 / 3.000 ms für Wiederverbindung, API-Wiederholung und HTTP-Verbindungs- bzw. Lesegrenze |
| `StaleMs`, `FlowMaxAgeMs`, `MeterMaxAgeMs`, `IntegrationGapMs` | 20.000 ms Zuschlag auf das Abfrageintervall für Datenalter und Leistungsintegration. Im Normalbetrieb ergibt das standardmäßig 320.000 ms. |
| `MeterBoundaryMs`, `PvCounterBoundaryMs`, `PvCounterReportLagMs` | Standardmäßig 320.000 / 600.000 / 300.000 ms. Mitternachtsfenster für Zähler und erwartete Meldeverzögerung von `E_Total`. |
| `SaveIntervalMs` | 300.000 ms, frühester Speicherpunkt nach Start nach 15 s und zusätzlich beim Tageswechsel |
| `TimeZoneName`, `PosixTz` | `Europe/Vienna` und `CET-1CEST,M3.5.0/2,M10.5.0/3`. Die POSIX-Regel steuert die Berechnung. |
| `DASH_NTP_PRIMARY`, `DASH_NTP_FALLBACK` | `pool.ntp.org` und leer. Für LAN-Betrieb die Adresse des lokalen NTP-Servers als Primärserver eintragen. |
| `NtpResyncMs`, `NtpConfirmMs`, `NtpColdAdvanceMs`, `ClockJumpToleranceMs` | Stündliche Synchronisation. Bestätigungsabfrage nach 60 s bei einem größeren Sprung als 5 s oder nach mehr als 36 h Abstand zum gespeicherten Stand beim Kaltstart. |
| `DisplayRotation` | `2` für 180° gedrehtes Querformat. `0` ist die ursprüngliche Querformatausrichtung, `1` und `3` sind Hochformat. |
| `PartialRefresh`, `BalancedPartialRefresh` | Beide `true`. `BalancedPartialRefresh = false` verwendet für Teilrefreshs wieder die im SSD1683 hinterlegte Wellenform. |
| `WhiteTileRefresh` | `true`. Aktiviert den weißen Zwischenschritt für geänderte Kachelwerte bei Teilrefreshs. `false` schaltet den Zwischenschritt ab. |
| `FullRefreshMs`, `FastFullRefresh` | 1.800.000 ms und `true`. `FastFullRefresh = false` verwendet den regulären Vollrefresh für Seitenwechsel und für die Rückmeldung zu **Exit** ohne weißen Zwischenrefresh. Das ist bei Kälte eine Alternative. |
| `FastFullRetryMs` | 600.000 ms Sperrzeit für Fast Full Refresh nach einem Timeout in diesem Modus. |
| `DisplayPollMs`, `FullOnlyMinMs` | 5.000 ms für die Prüfung lokaler Anzeigeänderungen und 30.000 ms Mindestintervall für reine Datenaktualisierungen bei deaktiviertem Teilrefresh |
| `AutoReturn`, `AutoReturnMs`, `DialDebounceMs` | `true`, 60.000 ms und 12 ms |
| `Debug`, `WatchdogSeconds` | `true` bei 115200 Baud und 35 s Task-Watchdog |
| `DASHBOARD_SIMULATION`, `SimStageMs` | Aus im Ziel `crowpanel`, an im Ziel `simulation`. Ein Szenario dauert 30 s. |
| `SimFlowPollMs`, `SimMeterPollMs` | 5.000 / 30.000 ms für die schnelleren Simulationsszenarien |
| `DASH_OTA_ENABLED`, `DASH_OTA_PASSWORD`, `OtaHostname` | `0`, leer und `fronius-dashboard`. Beim Aktivieren ist ein eigenes Passwort mit mindestens 16 Zeichen Pflicht. |

Regelmäßig geänderte Werte und Grenzwerte stehen in [Settings.hpp](include/Settings.hpp). Persönliche Zugangsdaten und lokale Host-Adressen werden über [LocalSettings.example.hpp](include/LocalSettings.example.hpp) eingerichtet. Wenn IP, Port, Meter-Seriennummer, Zeitzone oder Bilanzmodus geändert werden, wird ein eigener Datensatz begonnen, damit Zählerstände verschiedener Konfigurationen nicht miteinander verrechnet werden.

Die Ränder und Kopfzeilenabstände stehen in `Landscape` und `Portrait`. Die großen Werte verwenden direkt in 70, 58 und 47 Pixeln gerasterte Ziffern. Für andere Schriftgrößen lassen sich `LiveNumber`, `CompactNumber` und `DailyNumber` anpassen. Die Zeilen- und Kachelabstände sind direkt in den jeweiligen Seitenfunktionen definiert. [DashboardView.cpp](src/DashboardView.cpp)

Die Ziffern liegen als monochrome GFX-Schrift in `src/DisplayDigits.hpp`. Zur Neugenerierung mit Pillow dient `python3 scripts/generate-display-digits.py Nunito.ttf > src/DisplayDigits.hpp`. Den verwendeten Quellfont und seine Lizenz finden sich in den [Lizenzhinweisen](THIRD_PARTY_NOTICES.md).

## Simulation und Debugging

~~~sh
pio run -e simulation
pio run -e simulation -t upload
pio device monitor -e simulation
./scripts/test-native.sh
~~~

Die Simulation benötigt weder WLAN noch Wechselrichter. Künstliche JSON-Antworten durchlaufen denselben Parser wie die echten Abfragen. Die Szenarien wechseln zwischen hoher und niedriger PV-Leistung, Ein- und Ausspeisung, Batterieladung und -entladung, Nacht, echten Nullen, fehlenden Feldern, WLAN-Ausfall, fehlendem Zähler, Notstrom, fehlerhaften Antworten und Wiederanlauf. Sie beginnt um 23:57 Uhr und erreicht nach rund drei Minuten Mitternacht. Der NVS-Bereich der Simulation ist getrennt. Bei einem Neustart nach einem gespeicherten Zustand läuft die simulierte Zeit mit einem kurzen Ausfall weiter.

Innerhalb eines Szenarios bleiben die Leistungswerte konstant. Ein Druck auf **Exit** ist im seriellen Monitor als `Manueller Abruf angefordert` sichtbar. Die folgenden Statuscodes zeigen das Ergebnis der Abfragen.

Der native Test benötigt einen C++17-Compiler und ArduinoJson. Er verwendet die bereits installierte Bibliothek oder lädt die gepinnte Version von GitHub. Geprüft werden JSON-Validierung, Vorzeichen, Energiebilanz, Netzladung, Zählerdelta und -reset, Datenlücken, Wiederherstellung, Datensatzprüfsumme, Sommer- und Winterzeit, SNTP-Zeitsprünge, Abfrageabstand und Reglerentprellung.

Mit `Debug = true` zeigt der serielle Monitor WLAN und lokale IP, HTTP-/Transportstatus, Leistungs- und Zählerwerte, Tageswerte mit Qualitätsstatus, Zeitabgleich, NVS-Schreibvorgänge und E-Paper-Refreshs. Passwörter werden nicht ausgegeben.

## OTA-Updates

OTA ist standardmäßig aus. Falls gewünscht, in `LocalSettings.hpp` `DASH_OTA_ENABLED` auf `1` setzen und ein separates zufälliges Passwort vergeben. Diese Version einmal per USB installieren. Danach im selben LAN mit der IP des **CrowPanels** aktualisieren.

~~~sh
pio run -e crowpanel
python3 scripts/upload-ota.py 192.168.1.110
~~~

Das Skript fragt das Passwort verdeckt ab und verwendet Arduino `espota.py` ohne Debug-Ausgabe. UDP-Port 3232 muss zum Panel erreichbar sein. Der Rechner muss die vom Panel aufgebaute TCP-Rückverbindung erlauben. ArduinoOTA bietet Passwortauthentifizierung, aber keine verschlüsselte Übertragung. OTA im vertrauenswürdigen LAN betreiben und den Port nicht ins Internet weiterleiten. USB bleibt für Wiederherstellung und Updates ohne WLAN verfügbar.

## Fehlerbehebung und Grenzen

| Anzeige oder Verhalten | Prüfung |
|---|---|
| `WLAN Setup` | `LocalSettings.hpp` anlegen und Firmware erneut bauen |
| `WLAN getrennt` | SSID, Passwort, 2,4 GHz und WLAN-Empfang prüfen |
| `API HTTP-Fehler` | Lokale IP, TCP-Port, VLAN/Gastnetz und aktivierte Solar API prüfen. HTTP 404 kann auf eine deaktivierte API hindeuten. |
| `Meter fehlt` / `Meter Messpunkt?` | Seriennummer, richtige Einbauposition, Verkabelung und GEN24-Smart-Meter-Konfiguration prüfen |
| `Meter alt` | Zählerkommunikation und `Visible`/`TimeStamp` in der Systemantwort prüfen |
| `Zeit fehlt` | NTP im LAN oder Internet prüfen. Bei einem LAN-Server muss UDP 123 erreichbar sein. |
| `NVS-Fehler` | Monitor auf die betroffene Operation prüfen. Ein Löschen des Flashs verwirft gespeicherte Tagesdaten. |
| Schatten oder Streifen | Ausrichtung, tatsächliche Displayrevision und Temperatur prüfen. Bei Ghosting Teilrefresh testweise abschalten oder den Vollrefresh häufiger ausführen. |
| Werte `--`, `~` oder `*` | Solar API und Speicherstatus prüfen. Fehlende Sensorwerte, ein später Start, eine größere Lücke oder ein Zählerreset können eine Teilbilanz ergeben. |

Firmware und Simulationsbuild lassen sich ohne Gerät kompilieren. Flashen, die echte GEN24-Antwort, Notstrom, WLAN-Reichweite, OTA-Übertragung und die optische Wirkung der Teilrefreshs sind auf der konkreten Anlage zu prüfen. Das verwendete Arduino-ESP32 2.0.17 nutzt im ESP32-S3-Toolchain-Build 32-Bit-`time_t`. Für Kalenderdaten ab Januar 2038 ist ein Framework-Update erforderlich.
