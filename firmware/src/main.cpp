#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <Update.h>
#include <time.h>
#include <vector>
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "board_pins.h"
#include "cn105_protocol.h"
#include "ble_room_sensors.h"
#include "smart_home_bridge.h"
#include "grille_zone_bus.h"

// -----------------------------------------------------------------------------
// Threading model
//   * AsyncWebServer / WebSocket callbacks run in the async_tcp task.
//   * NimBLE callbacks run in the BLE host task (queued inside BleRoomSensorManager).
//   * EVERYTHING that touches the AC, sensors, schedules or Preferences runs in loop().
// Web handlers therefore only (a) enqueue requests and (b) read a cached JSON snapshot,
// both protected by g_lock. This avoids UART frame interleaving and String/vector races.
// -----------------------------------------------------------------------------

struct ScheduleRule {
    String id;
    String label;
    bool enabled = true;
    uint8_t hour = 7;
    uint8_t minute = 30;
    uint8_t daysMask = 0x7F;   // Bit 0=Mon .. Bit 6=Sun
    bool power = true;
    String mode = "heat";
    float targetTempC = 22.0f;
};

enum class ReqKind : uint8_t { Control, SensorAlias, Schedules, Config };
struct PendingRequest {
    ReqKind kind;
    String body;
};

static MitsubishiCN105 g_ac;
static BleRoomSensorManager g_bleRooms;
static SmartHomeBridge g_smartHome;
static GrilleZoneBus g_zoneBus;
static AsyncWebServer g_server(80);
static AsyncWebSocket g_ws("/ws");
static std::vector<ScheduleRule> g_schedules;

static SemaphoreHandle_t g_lock = nullptr;
static std::vector<PendingRequest> g_pending;   // guarded by g_lock
static String g_stateCache = "{}";              // guarded by g_lock
static volatile bool g_otaInProgress = false;
static bool g_otaBeginOk = false;

static uint32_t g_lastBroadcastMs = 0;
static int g_lastScheduleMinuteKey = -1;
static uint32_t g_btnPressStartMs = 0;
static bool g_btnWasPressed = false;

// Wi-Fi state
static String g_wifiSsid;
static String g_wifiPass;
static bool g_apMode = false;
static uint32_t g_lastWifiRetryMs = 0;
static uint32_t g_staConnectedSinceMs = 0;

// ----------------------------------------------------------------------------- helpers
static void setWifiLed(bool on) {
    if (PIN_LED_WIFI < 0) return;
    digitalWrite(PIN_LED_WIFI, (on != LED_WIFI_ACTIVE_LOW) ? HIGH : LOW);
}

static void enqueueRequest(ReqKind kind, const uint8_t* data, size_t len) {
    PendingRequest r{kind, String()};
    r.body.reserve(len + 1);
    for (size_t i = 0; i < len; ++i) r.body += static_cast<char>(data[i]);
    xSemaphoreTake(g_lock, portMAX_DELAY);
    if (g_pending.size() < 16) g_pending.push_back(std::move(r));
    xSemaphoreGive(g_lock);
}

static String getStateCache() {
    xSemaphoreTake(g_lock, portMAX_DELAY);
    String copy = g_stateCache;
    xSemaphoreGive(g_lock);
    return copy;
}

static String buildFullStateJson() {
    JsonDocument doc;
    const AcState& st = g_ac.state();

    doc["power"] = st.power;
    doc["mode"] = MitsubishiCN105::modeToStr(st.mode);
    doc["targetTempC"] = st.targetTempC;
    doc["roomTempC"] = st.roomTempC;
    doc["acInternalTempC"] = st.acInternalTempC;
    doc["fan"] = MitsubishiCN105::fanToStr(st.fan);
    doc["vane"] = MitsubishiCN105::vaneToStr(st.vane);
    doc["operating"] = st.operating;
    doc["compressorFreqHz"] = st.compressorFreqHz;
    doc["cn105Connected"] = st.cn105Connected;
    doc["simulationMode"] = st.simulationMode;
    doc["remoteTempActive"] = st.remoteTempActive;
    doc["remoteTempSource"] = st.remoteTempSource;
    doc["activeSensorMac"] = g_bleRooms.activeSensorMac();

    JsonObject diag = doc["diagnostics"].to<JsonObject>();
    diag["fwVersion"] = FW_VERSION;
    diag["uptimeSec"] = millis() / 1000;
    diag["rxPackets"] = st.rxPackets;
    diag["txPackets"] = st.txPackets;
    diag["wifiRssi"] = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : 0;
    diag["ip"] = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
    diag["apMode"] = g_apMode;
    diag["freeHeapKb"] = ESP.getFreeHeap() / 1024;
    diag["psramKb"] = ESP.getPsramSize() / 1024;
    diag["mqttConnected"] = g_smartHome.mqttConnected();
    diag["matterReady"] = g_smartHome.matterReady();
    diag["matterPairingCode"] = g_smartHome.matterManualPairingCode();

    JsonArray arr = doc["sensors"].to<JsonArray>();
    for (const auto& s : g_bleRooms.sensors()) {
        JsonObject o = arr.add<JsonObject>();
        o["mac"] = s.mac;
        o["alias"] = s.alias;
        o["temperatureC"] = s.temperatureC;
        o["humidityPct"] = s.humidityPct;
        o["batteryPct"] = s.batteryPct;
        o["rssi"] = s.rssi;
        o["ageSec"] = (millis() - s.lastSeenMs) / 1000;
        o["simulated"] = s.simulated;
    }

    JsonArray schArr = doc["schedules"].to<JsonArray>();
    for (const auto& r : g_schedules) {
        JsonObject o = schArr.add<JsonObject>();
        o["id"] = r.id;
        o["label"] = r.label;
        o["enabled"] = r.enabled;
        o["hour"] = r.hour;
        o["minute"] = r.minute;
        o["daysMask"] = r.daysMask;
        o["power"] = r.power;
        o["mode"] = r.mode;
        o["targetTempC"] = r.targetTempC;
    }

    doc["airflowGuardActive"] = g_zoneBus.airflowGuardActive();
    doc["autoZoningEnabled"] = g_zoneBus.autoZoningEnabled();
    doc["hysteresisC"] = g_zoneBus.hysteresisC();
    JsonArray zArr = doc["zones"].to<JsonArray>();
    for (const auto& z : g_zoneBus.zones()) {
        JsonObject o = zArr.add<JsonObject>();
        o["id"] = z.id;
        o["code"] = z.code;
        o["name"] = z.name;
        o["enabled"] = z.enabled;
        o["targetTempC"] = z.targetTempC;
        o["sensorMac"] = z.sensorMac;
        if (!isnan(z.roomTempC)) o["roomTempC"] = z.roomTempC;
        o["demanding"] = z.demanding;
        o["requestedPct"] = z.requestedPct;
        o["effectivePct"] = z.effectivePct;
        o["actualPct"] = z.actualPct;
        o["online"] = z.online;
        o["moving"] = z.moving;
        o["jammed"] = z.jammed;
        o["peakCurrentMa"] = z.peakCurrentMa;
    }

    String out;
    serializeJson(doc, out);
    return out;
}

// Must only be called from loop()
static void broadcastState() {
    g_lastBroadcastMs = millis();
    String json = buildFullStateJson();
    xSemaphoreTake(g_lock, portMAX_DELAY);
    g_stateCache = json;
    xSemaphoreGive(g_lock);
    if (g_ws.count() > 0) {
        g_ws.textAll(json);
    }
}

// ----------------------------------------------------------------------------- schedules
static void saveSchedules() {
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    for (const auto& r : g_schedules) {
        JsonObject o = arr.add<JsonObject>();
        o["id"] = r.id;
        o["label"] = r.label;
        o["enabled"] = r.enabled;
        o["hour"] = r.hour;
        o["minute"] = r.minute;
        o["daysMask"] = r.daysMask;
        o["power"] = r.power;
        o["mode"] = r.mode;
        o["targetTempC"] = r.targetTempC;
    }
    String out;
    serializeJson(doc, out);
    Preferences prefs;
    prefs.begin("schedules", false);
    prefs.putString("json", out);
    prefs.end();
}

static void loadSchedulesFromArray(JsonArrayConst arr) {
    g_schedules.clear();
    for (JsonObjectConst o : arr) {
        if (g_schedules.size() >= 16) break;
        ScheduleRule r;
        r.id = o["id"] | String(millis());
        r.label = o["label"] | "Schedule";
        r.enabled = o["enabled"] | true;
        r.hour = constrain(o["hour"] | 7, 0, 23);
        r.minute = constrain(o["minute"] | 0, 0, 59);
        r.daysMask = (o["daysMask"] | 0x7F) & 0x7F;
        r.power = o["power"] | true;
        r.mode = o["mode"] | "heat";
        r.targetTempC = o["targetTempC"] | 22.0f;
        g_schedules.push_back(r);
    }
}

static void loadSchedules() {
    Preferences prefs;
    prefs.begin("schedules", true);
    String json = prefs.getString("json", "");
    prefs.end();

    JsonDocument doc;
    if (json.length() > 0 && !deserializeJson(doc, json) && doc.is<JsonArray>()) {
        loadSchedulesFromArray(doc.as<JsonArrayConst>());
        return;
    }
    // First boot: example rules are DISABLED so the AC never switches itself on unexpectedly
    g_schedules.push_back({"morning_warm", "Morning Warm-Up", false, 7, 15, 0x1F, true, "heat", 22.0f});
    g_schedules.push_back({"kids_bath", "Kids Evening Bath Pre-Warm", false, 19, 30, 0x7F, true, "heat", 23.0f});
    g_schedules.push_back({"night_off", "Night Sleep Eco Off", false, 23, 0, 0x7F, false, "heat", 21.0f});
}

static void checkSchedules() {
    struct tm tmNow;
    if (!getLocalTime(&tmNow, 0)) return;   // Not synced with NTP yet
    if (tmNow.tm_year < (2024 - 1900)) return;

    int minuteKey = tmNow.tm_yday * 1440 + tmNow.tm_hour * 60 + tmNow.tm_min;
    if (minuteKey == g_lastScheduleMinuteKey) return;
    g_lastScheduleMinuteKey = minuteKey;

    // Convert tm_wday (0=Sun..6=Sat) to bit 0=Mon..6=Sun
    int dayBit = (tmNow.tm_wday == 0) ? 6 : (tmNow.tm_wday - 1);
    for (const auto& r : g_schedules) {
        if (!r.enabled) continue;
        if (((r.daysMask >> dayBit) & 0x01) == 0) continue;
        if (r.hour == tmNow.tm_hour && r.minute == tmNow.tm_min) {
            AcControlCommand cmd;
            cmd.hasPower = true;
            cmd.power = r.power;
            if (r.power) {
                cmd.hasMode = true;
                cmd.mode = MitsubishiCN105::strToMode(r.mode);
                cmd.hasTargetTemp = true;
                cmd.targetTempC = r.targetTempC;
            }
            g_ac.applyCommand(cmd);
            g_smartHome.publishStateNow();
            broadcastState();
        }
    }
}

// ----------------------------------------------------------------------------- commands
static void syncRemoteTemperature() {
    float t = 0.0f;
    String label;
    if (g_bleRooms.getActiveTemperature(t, label, g_ac.state().simulationMode)) {
        g_ac.setRemoteRoomTemperature(t, label);
    } else {
        // Wall panel selected, sensor unknown, or sensor silent > 5 min (dead battery):
        // hand regulation back to the indoor unit instead of freezing on an old value.
        g_ac.clearRemoteRoomTemperature();
    }
}

static void setSimulation(bool enabled) {
    g_ac.setSimulationMode(enabled);
    if (enabled) {
        g_bleRooms.seedDemoSensors();
    } else {
        g_bleRooms.removeDemoSensors();
    }
}

static void applyControlJson(JsonVariantConst root) {
    AcControlCommand cmd;
    bool hasAcCmd = false;

    if (!root["power"].isNull()) {
        cmd.hasPower = true;
        cmd.power = root["power"].as<bool>();
        hasAcCmd = true;
    }
    if (!root["mode"].isNull()) {
        cmd.hasMode = true;
        cmd.mode = MitsubishiCN105::strToMode(root["mode"].as<String>());
        hasAcCmd = true;
    }
    if (!root["targetTempC"].isNull()) {
        cmd.hasTargetTemp = true;
        cmd.targetTempC = root["targetTempC"].as<float>();
        hasAcCmd = true;
    }
    if (!root["fan"].isNull()) {
        cmd.hasFan = true;
        cmd.fan = MitsubishiCN105::strToFan(root["fan"].as<String>());
        hasAcCmd = true;
    }
    if (!root["vane"].isNull()) {
        cmd.hasVane = true;
        cmd.vane = MitsubishiCN105::strToVane(root["vane"].as<String>());
        hasAcCmd = true;
    }
    if (hasAcCmd) {
        g_ac.applyCommand(cmd);
        g_smartHome.publishStateNow();
    }

    if (!root["simulationMode"].isNull()) {
        setSimulation(root["simulationMode"].as<bool>());
    }

    if (!root["activeSensorMac"].isNull()) {
        g_bleRooms.setActiveSensorMac(root["activeSensorMac"].as<String>());
        syncRemoteTemperature();
    }

    if (!root["autoZoningEnabled"].isNull() || !root["hysteresisC"].isNull()) {
        bool en = root["autoZoningEnabled"].isNull() ? g_zoneBus.autoZoningEnabled()
                                                     : root["autoZoningEnabled"].as<bool>();
        float hyst = root["hysteresisC"].isNull() ? -1.0f : root["hysteresisC"].as<float>();
        g_zoneBus.setAutoZoning(en, hyst);
    }
    if (root["zoneConfig"].is<JsonObjectConst>()) {
        JsonObjectConst zc = root["zoneConfig"];
        if (!zc["id"].isNull()) {
            g_zoneBus.setZoneConfig(
                zc["id"].as<uint8_t>(),
                !zc["enabled"].isNull(), zc["enabled"] | true,
                !zc["targetTempC"].isNull(), zc["targetTempC"] | 21.5f,
                !zc["sensorMac"].isNull(), zc["sensorMac"] | String("")
            );
        }
    }
    if (!root["zoneId"].isNull() && !root["openPct"].isNull()) {
        g_zoneBus.setZoneRequestedPct(root["zoneId"].as<uint8_t>(), root["openPct"].as<int>());
    }
    if (root["zones"].is<JsonArrayConst>()) {
        for (JsonObjectConst zo : root["zones"].as<JsonArrayConst>()) {
            if (!zo["id"].isNull() && !zo["openPct"].isNull()) {
                g_zoneBus.setZoneRequestedPct(zo["id"].as<uint8_t>(), zo["openPct"].as<int>());
            }
        }
    }
    if (!root["clearJamZoneId"].isNull()) {
        g_zoneBus.clearZoneJam(root["clearJamZoneId"].as<uint8_t>());
    }
}

static void processPendingRequests() {
    std::vector<PendingRequest> batch;
    xSemaphoreTake(g_lock, portMAX_DELAY);
    batch.swap(g_pending);
    xSemaphoreGive(g_lock);
    if (batch.empty()) return;

    for (const auto& req : batch) {
        JsonDocument doc;
        if (deserializeJson(doc, req.body)) continue;
        switch (req.kind) {
            case ReqKind::Control:
                applyControlJson(doc.as<JsonVariantConst>());
                break;
            case ReqKind::SensorAlias:
                g_bleRooms.setAlias(doc["mac"].as<String>(), doc["alias"].as<String>());
                break;
            case ReqKind::Schedules:
                if (doc["schedules"].is<JsonArray>()) {
                    loadSchedulesFromArray(doc["schedules"].as<JsonArrayConst>());
                    saveSchedules();
                }
                break;
            case ReqKind::Config:
                if (!doc["wifiSsid"].isNull()) {
                    Preferences prefs;
                    prefs.begin("wifi_cfg", false);
                    prefs.putString("ssid", doc["wifiSsid"].as<String>());
                    prefs.putString("pass", doc["wifiPass"] | "");
                    prefs.end();
                    g_wifiSsid = doc["wifiSsid"].as<String>();
                    g_wifiPass = doc["wifiPass"] | "";
                    g_lastWifiRetryMs = 0;  // Try the new credentials right away
                }
                if (doc["mqtt"].is<JsonObject>()) {
                    JsonObjectConst m = doc["mqtt"];
                    MqttSettings cfg;
                    cfg.enabled = m["enabled"] | false;
                    cfg.host = m["host"] | "";
                    cfg.port = m["port"] | 1883;
                    cfg.user = m["user"] | "";
                    cfg.password = m["password"] | "";
                    g_smartHome.configureMqtt(cfg);
                }
                break;
        }
    }
    broadcastState();
}

// ----------------------------------------------------------------------------- Wi-Fi
static void startSetupAp() {
    if (g_apMode) return;
    g_apMode = true;
    WiFi.mode(g_wifiSsid.length() > 0 ? WIFI_AP_STA : WIFI_AP);
    WiFi.softAP(SETUP_AP_SSID, SETUP_AP_PASS);
}

static void stopSetupAp() {
    if (!g_apMode) return;
    g_apMode = false;
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
}

static void setupWifi() {
    if (PIN_LED_WIFI >= 0) pinMode(PIN_LED_WIFI, OUTPUT);
    setWifiLed(false);

    Preferences prefs;
    prefs.begin("wifi_cfg", true);
    g_wifiSsid = prefs.getString("ssid", "");
    g_wifiPass = prefs.getString("pass", "");
    prefs.end();

    WiFi.persistent(false);
    WiFi.setHostname(MDNS_HOSTNAME);
    if (g_wifiSsid.length() > 0) {
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(true);
        WiFi.begin(g_wifiSsid.c_str(), g_wifiPass.c_str());
        uint32_t t0 = millis();
        while (WiFi.status() != WL_CONNECTED && (millis() - t0 < 15000)) {
            setWifiLed(((millis() / 250) % 2) == 0);
            delay(50);
        }
    }

    if (WiFi.status() == WL_CONNECTED) {
        setWifiLed(true);
        g_staConnectedSinceMs = millis();
    } else {
        // Router still booting after a power cut, or no credentials yet: open the setup AP
        // but KEEP retrying the home network in the background (see wifiLoop()).
        startSetupAp();
    }

    MDNS.begin(MDNS_HOSTNAME);
    MDNS.addService("http", "tcp", 80);
    // Spain CET/CEST automatic DST timezone; SNTP syncs whenever the network comes up
    configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.google.com");
}

static void wifiLoop() {
    uint32_t now = millis();
    bool connected = (WiFi.status() == WL_CONNECTED);

    if (connected) {
        if (g_staConnectedSinceMs == 0) g_staConnectedSinceMs = now;
        setWifiLed(true);
        // Home network has been stable for 60 s: close the setup AP again
        if (g_apMode && WiFi.softAPgetStationNum() == 0 && now - g_staConnectedSinceMs > 60000) {
            stopSetupAp();
        }
        return;
    }

    g_staConnectedSinceMs = 0;
    setWifiLed(((now / 1000) % 2) == 0);  // Slow blink = no home Wi-Fi
    if (g_wifiSsid.length() == 0) return;

    // Lost the router for > 60 s: bring the setup AP back so the device stays reachable
    if (!g_apMode && g_lastWifiRetryMs != 0 && now - g_lastWifiRetryMs > 60000) {
        startSetupAp();
    }
    if (g_lastWifiRetryMs == 0 || now - g_lastWifiRetryMs >= 30000) {
        g_lastWifiRetryMs = now == 0 ? 1 : now;
        WiFi.disconnect(false);
        WiFi.begin(g_wifiSsid.c_str(), g_wifiPass.c_str());
    }
}

// ----------------------------------------------------------------------------- HTTP
static void handleJsonBody(AsyncWebServer& server, const char* uri, ReqKind kind) {
    server.on(uri, HTTP_POST, [](AsyncWebServerRequest* req) {}, nullptr,
              [kind](AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
                  if (index != 0 || len != total || total > 4096) {
                      if (index + len == total) req->send(413, "application/json", "{\"ok\":false}");
                      return;
                  }
                  enqueueRequest(kind, data, len);
                  req->send(202, "application/json", "{\"ok\":true,\"queued\":true}");
              });
}

static void setupHttpAndWebSocket() {
    DefaultHeaders::Instance().addHeader("Access-Control-Allow-Origin", "*");
    DefaultHeaders::Instance().addHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    DefaultHeaders::Instance().addHeader("Access-Control-Allow-Headers", "Content-Type");

    g_ws.onEvent([](AsyncWebSocket* server, AsyncWebSocketClient* client,
                    AwsEventType type, void* arg, uint8_t* data, size_t len) {
        if (type == WS_EVT_CONNECT) {
            client->text(getStateCache());
        } else if (type == WS_EVT_DATA) {
            AwsFrameInfo* info = static_cast<AwsFrameInfo*>(arg);
            if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT && len < 4096) {
                enqueueRequest(ReqKind::Control, data, len);
            }
        }
    });
    g_server.addHandler(&g_ws);

    g_server.on("/api/state", HTTP_GET, [](AsyncWebServerRequest* req) {
        req->send(200, "application/json", getStateCache());
    });

    handleJsonBody(g_server, "/api/control", ReqKind::Control);
    handleJsonBody(g_server, "/api/sensors/alias", ReqKind::SensorAlias);
    handleJsonBody(g_server, "/api/schedules", ReqKind::Schedules);
    handleJsonBody(g_server, "/api/config", ReqKind::Config);

    // Wireless browser OTA firmware upload (so the ceiling tile never needs lifting again)
    g_server.on("/api/ota", HTTP_POST,
                [](AsyncWebServerRequest* req) {
                    bool ok = g_otaBeginOk && !Update.hasError() && Update.isFinished();
                    AsyncWebServerResponse* resp = req->beginResponse(
                        ok ? 200 : 500, "application/json",
                        ok ? "{\"ok\":true,\"rebooting\":true}" : "{\"ok\":false,\"error\":\"ota_failed\"}");
                    resp->addHeader("Connection", "close");
                    req->send(resp);
                    // On success loop() sees Update.isFinished() and reboots after ~1 s
                    if (!ok) g_otaInProgress = false;
                },
                [](AsyncWebServerRequest* req, const String& filename, size_t index,
                   uint8_t* data, size_t len, bool final) {
                    if (index == 0) {
                        g_otaInProgress = true;
                        g_otaBeginOk = Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH);
                    }
                    if (g_otaBeginOk && len > 0 && Update.write(data, len) != len) {
                        Update.abort();
                        g_otaBeginOk = false;
                    }
                    if (final && g_otaBeginOk) {
                        if (!Update.end(true)) g_otaBeginOk = false;
                    }
                });

    if (LittleFS.begin(true)) {
        g_server.serveStatic("/", LittleFS, "/").setDefaultFile("index.html");
    }

    g_server.begin();
}

// ----------------------------------------------------------------------------- main
void setup() {
    Serial.begin(115200);   // USB-CDC on the XIAO (CN105 uses Serial1 on D6/D7)
    pinMode(PIN_BTN_BOOT, INPUT_PULLUP);
    g_lock = xSemaphoreCreateMutex();

    loadSchedules();
    g_ac.begin(Serial1, PIN_CN105_RX, PIN_CN105_TX, PIN_LED_CN105);
    g_zoneBus.begin(Serial2, PIN_EXP_SCL_RX, PIN_EXP_SDA_TX, PIN_EXP_DIR);
    g_bleRooms.begin();
    setupWifi();
    g_smartHome.begin(&g_ac, []() { broadcastState(); });
    broadcastState();   // Prime the JSON cache before the web server starts
    setupHttpAndWebSocket();
}

void loop() {
    // Successful OTA: give the HTTP response a moment to flush, then reboot
    static uint32_t s_otaDoneMs = 0;
    if (g_otaInProgress && g_otaBeginOk && Update.isFinished()) {
        if (s_otaDoneMs == 0) s_otaDoneMs = millis();
        if (millis() - s_otaDoneMs > 1000) ESP.restart();
    }

    g_ac.loop();
    g_zoneBus.loop(g_ac.state().power, g_ac.state().simulationMode);
    g_bleRooms.loop();
    wifiLoop();
    g_smartHome.loop();
    processPendingRequests();
    g_ws.cleanupClients();
    checkSchedules();

    // Keep BLE room temperatures synced & run Multi-Zone Auto Thermostat every 5 seconds
    static uint32_t s_lastBleTempSyncMs = 0;
    if (millis() - s_lastBleTempSyncMs >= 5000) {
        s_lastBleTempSyncMs = millis();
        const AcState& st = g_ac.state();
        bool isCool = (st.mode == AcMode::COOL || st.mode == AcMode::DRY);
        AutoZoneDemandSummary demand = g_zoneBus.evaluateAutoZoning(
            st.power, isCool,
            [&](const String& mac, float& outT) -> bool {
                const BleRoomSensor* s = g_bleRooms.findByMac(mac);
                if (!s) return false;
                if (s->simulated && !st.simulationMode) return false;
                if (!s->simulated && (millis() - s->lastSeenMs > 300000UL)) return false;
                outT = s->temperatureC;
                return true;
            });

        // Pure Virtual Temperature Injection (CN105 0x07 RAM-only) + Slew-Rate Limiter:
        // Never overwrites the living-room wall panel's target setpoint (avoids EEPROM wear
        // and display jumping), and ramps virtual temp at max 0.5 C / 25 s so the Mitsubishi
        // Inverter's native PI compressor loop modulates smoothly without overshoot.
        static bool     s_virtualInit       = false;
        static float    s_virtualTempC      = 21.0f;
        static uint32_t s_lastVirtualStepMs = 0;
        static constexpr uint32_t kVirtualSlewIntervalMs = 25000UL;
        static constexpr float    kVirtualMaxStepC       = 0.5f;

        if (demand.active) {
            float desiredVirtualC;
            if (demand.anyDemand && !isnan(demand.leadRoomTempC)) {
                float clampedErr = constrain(demand.maxErrorC, 0.0f, 6.0f);
                desiredVirtualC = isCool ? (st.targetTempC + clampedErr) : (st.targetTempC - clampedErr);
            } else {
                // All active rooms satisfied (+ hysteresis): glide smoothly into inverter idle band
                desiredVirtualC = isCool ? (st.targetTempC - 1.5f) : (st.targetTempC + 1.5f);
            }
            desiredVirtualC = roundf(constrain(desiredVirtualC, 10.0f, 38.0f) * 2.0f) * 0.5f;

            uint32_t nowMs = millis();
            if (!s_virtualInit) {
                s_virtualTempC = desiredVirtualC;
                s_virtualInit = true;
                s_lastVirtualStepMs = nowMs;
            } else if (fabsf(desiredVirtualC - s_virtualTempC) >= 0.49f &&
                       (nowMs - s_lastVirtualStepMs) >= kVirtualSlewIntervalMs) {
                s_virtualTempC += (desiredVirtualC > s_virtualTempC) ? kVirtualMaxStepC : -kVirtualMaxStepC;
                s_virtualTempC = roundf(s_virtualTempC * 2.0f) * 0.5f;
                s_lastVirtualStepMs = nowMs;
            }

            if (st.power || demand.anyDemand) {
                g_ac.setRemoteRoomTemperature(
                    s_virtualTempC,
                    demand.anyDemand ? "Auto Multi-Zona (0x07)" : "Todas en Consigna (0x07)");
            }
            // PEAD-SM100JA (10 kW) airflow protection without barometric bypass:
            // Whenever grilles are throttled (< 450% of 600%), keep blower at LOW (1440 m3/h).
            if (st.power && g_zoneBus.totalEffectiveOpenPct() < 450 &&
                st.fan != AcFan::LOW_1 && st.fan != AcFan::QUIET) {
                AcControlCommand fanCmd;
                fanCmd.hasFan = true;
                fanCmd.fan = AcFan::LOW_1;
                g_ac.applyCommand(fanCmd);
            }
        } else {
            s_virtualInit = false;
            syncRemoteTemperature();
        }
    }

    // Periodic WebSocket telemetry push every 2s (also refreshes the /api/state cache)
    if (millis() - g_lastBroadcastMs >= 2000) {
        broadcastState();
    }

    // BOOT button: short press toggles Simulated AC bench mode; 5s hold clears Wi-Fi credentials
    bool pressed = (digitalRead(PIN_BTN_BOOT) == LOW);
    if (pressed && !g_btnWasPressed) {
        g_btnPressStartMs = millis();
        g_btnWasPressed = true;
    } else if (!pressed && g_btnWasPressed) {
        uint32_t heldMs = millis() - g_btnPressStartMs;
        g_btnWasPressed = false;
        if (heldMs >= 5000) {
            Preferences prefs;
            prefs.begin("wifi_cfg", false);
            prefs.clear();
            prefs.end();
            ESP.restart();
        } else if (heldMs >= 60) {
            setSimulation(!g_ac.state().simulationMode);
            broadcastState();
        }
    }
    delay(2);  // Yield to the idle task / Wi-Fi stack
}
