#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <Update.h>
#include <time.h>
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>

#include "board_pins.h"
#include "cn105_protocol.h"
#include "ble_room_sensors.h"
#include "smart_home_bridge.h"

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

static MitsubishiCN105 g_ac;
static BleRoomSensorManager g_bleRooms;
static SmartHomeBridge g_smartHome;
static AsyncWebServer g_server(80);
static AsyncWebSocket g_ws("/ws");
static std::vector<ScheduleRule> g_schedules;

static uint32_t g_lastBroadcastMs = 0;
static int g_lastScheduleMinuteKey = -1;
static uint32_t g_btnPressStartMs = 0;
static bool g_btnWasPressed = false;
static bool g_apMode = false;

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
    diag["wifiRssi"] = g_apMode ? 0 : WiFi.RSSI();
    diag["ip"] = g_apMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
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

    String out;
    serializeJson(doc, out);
    return out;
}

static void broadcastState() {
    g_lastBroadcastMs = millis();
    if (g_ws.count() > 0) {
        g_ws.textAll(buildFullStateJson());
    }
}

static void applyIncomingJsonCommand(const JsonVariantConst& root) {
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

    if (!root["activeSensorMac"].isNull()) {
        String mac = root["activeSensorMac"].as<String>();
        g_bleRooms.setActiveSensorMac(mac);
        float t = 0.0f;
        String label;
        if (g_bleRooms.getActiveTemperature(t, label)) {
            g_ac.setRemoteRoomTemperature(t, label);
        } else {
            g_ac.clearRemoteRoomTemperature();
        }
    }

    if (!root["simulationMode"].isNull()) {
        g_ac.setSimulationMode(root["simulationMode"].as<bool>());
    }

    broadcastState();
}

static void setupWifi() {
    pinMode(PIN_LED_WIFI, OUTPUT);
    digitalWrite(PIN_LED_WIFI, LOW);

    Preferences prefs;
    prefs.begin("wifi_cfg", true);
    String ssid = prefs.getString("ssid", "");
    String pass = prefs.getString("pass", "");
    prefs.end();

    if (ssid.length() > 0) {
        WiFi.mode(WIFI_STA);
        WiFi.setHostname(MDNS_HOSTNAME);
        WiFi.begin(ssid.c_str(), pass.c_str());
        uint32_t t0 = millis();
        while (WiFi.status() != WL_CONNECTED && (millis() - t0 < 12000)) {
            digitalWrite(PIN_LED_WIFI, !digitalRead(PIN_LED_WIFI));
            delay(250);
        }
    }

    if (WiFi.status() == WL_CONNECTED) {
        g_apMode = false;
        digitalWrite(PIN_LED_WIFI, HIGH);
        MDNS.begin(MDNS_HOSTNAME);
        MDNS.addService("http", "tcp", 80);
        // Spain CET/CEST automatic DST timezone
        configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.google.com");
    } else {
        g_apMode = true;
        WiFi.mode(WIFI_AP);
        WiFi.softAP("Mitsubishi-AC-Setup");
        MDNS.begin(MDNS_HOSTNAME);
    }
}

static void seedDefaultSchedules() {
    g_schedules.push_back({"morning_warm", "Morning Warm-Up", true, 7, 15, 0x1F, true, "heat", 22.0f});
    g_schedules.push_back({"kids_bath", "Kids Evening Bath Pre-Warm", true, 19, 30, 0x7F, true, "heat", 23.0f});
    g_schedules.push_back({"night_off", "Night Sleep Eco Off", true, 23, 0, 0x7F, false, "heat", 21.0f});
}

static void checkSchedules() {
    struct tm tmNow;
    if (!getLocalTime(&tmNow, 5)) return;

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

static void setupHttpAndWebSocket() {
    DefaultHeaders::Instance().addHeader("Access-Control-Allow-Origin", "*");
    DefaultHeaders::Instance().addHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    DefaultHeaders::Instance().addHeader("Access-Control-Allow-Headers", "Content-Type");

    g_ws.onEvent([](AsyncWebSocket* server, AsyncWebSocketClient* client,
                    AwsEventType type, void* arg, uint8_t* data, size_t len) {
        if (type == WS_EVT_CONNECT) {
            client->text(buildFullStateJson());
        } else if (type == WS_EVT_DATA) {
            AwsFrameInfo* info = static_cast<AwsFrameInfo*>(arg);
            if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT) {
                JsonDocument doc;
                if (!deserializeJson(doc, data, len)) {
                    applyIncomingJsonCommand(doc.as<JsonVariantConst>());
                }
            }
        }
    });
    g_server.addHandler(&g_ws);

    g_server.on("/api/state", HTTP_GET, [](AsyncWebServerRequest* req) {
        req->send(200, "application/json", buildFullStateJson());
    });

    g_server.on("/api/control", HTTP_POST, [](AsyncWebServerRequest* req) {}, nullptr,
                [](AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
                    if (index + len != total) return;
                    JsonDocument doc;
                    if (deserializeJson(doc, data, len)) {
                        req->send(400, "application/json", "{\"ok\":false,\"error\":\"invalid_json\"}");
                        return;
                    }
                    applyIncomingJsonCommand(doc.as<JsonVariantConst>());
                    req->send(200, "application/json", buildFullStateJson());
                });

    g_server.on("/api/sensors/alias", HTTP_POST, [](AsyncWebServerRequest* req) {}, nullptr,
                [](AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
                    if (index + len != total) return;
                    JsonDocument doc;
                    if (!deserializeJson(doc, data, len)) {
                        g_bleRooms.setAlias(doc["mac"].as<String>(), doc["alias"].as<String>());
                        broadcastState();
                    }
                    req->send(200, "application/json", buildFullStateJson());
                });

    g_server.on("/api/schedules", HTTP_POST, [](AsyncWebServerRequest* req) {}, nullptr,
                [](AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
                    if (index + len != total) return;
                    JsonDocument doc;
                    if (!deserializeJson(doc, data, len) && doc["schedules"].is<JsonArray>()) {
                        g_schedules.clear();
                        for (JsonObject o : doc["schedules"].as<JsonArray>()) {
                            ScheduleRule r;
                            r.id = o["id"] | String(millis());
                            r.label = o["label"] | "Schedule";
                            r.enabled = o["enabled"] | true;
                            r.hour = o["hour"] | 7;
                            r.minute = o["minute"] | 0;
                            r.daysMask = o["daysMask"] | 0x7F;
                            r.power = o["power"] | true;
                            r.mode = o["mode"] | "heat";
                            r.targetTempC = o["targetTempC"] | 22.0f;
                            g_schedules.push_back(r);
                        }
                        broadcastState();
                    }
                    req->send(200, "application/json", buildFullStateJson());
                });

    g_server.on("/api/config", HTTP_POST, [](AsyncWebServerRequest* req) {}, nullptr,
                [](AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
                    if (index + len != total) return;
                    JsonDocument doc;
                    if (!deserializeJson(doc, data, len)) {
                        if (!doc["wifiSsid"].isNull()) {
                            Preferences prefs;
                            prefs.begin("wifi_cfg", false);
                            prefs.putString("ssid", doc["wifiSsid"].as<String>());
                            prefs.putString("pass", doc["wifiPass"] | "");
                            prefs.end();
                        }
                        if (doc["mqtt"].is<JsonObject>()) {
                            JsonObject m = doc["mqtt"];
                            MqttSettings cfg;
                            cfg.enabled = m["enabled"] | false;
                            cfg.host = m["host"] | "";
                            cfg.port = m["port"] | 1883;
                            cfg.user = m["user"] | "";
                            cfg.password = m["password"] | "";
                            g_smartHome.configureMqtt(cfg);
                        }
                    }
                    req->send(200, "application/json", "{\"ok\":true}");
                });

    // Wireless Browser OTA Firmware Upload (so ceiling tile never needs lifting again!)
    g_server.on("/api/ota", HTTP_POST,
                [](AsyncWebServerRequest* req) {
                    bool ok = !Update.hasError();
                    AsyncWebServerResponse* resp = req->beginResponse(
                        ok ? 200 : 500, "application/json",
                        ok ? "{\"ok\":true,\"rebooting\":true}" : "{\"ok\":false,\"error\":\"ota_failed\"}");
                    resp->addHeader("Connection", "close");
                    req->send(resp);
                    if (ok) {
                        delay(600);
                        ESP.restart();
                    }
                },
                [](AsyncWebServerRequest* req, const String& filename, size_t index,
                   uint8_t* data, size_t len, bool final) {
                    if (index == 0) {
                        Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH);
                    }
                    if (len > 0) {
                        Update.write(data, len);
                    }
                    if (final) {
                        Update.end(true);
                    }
                });

    if (LittleFS.begin(true)) {
        g_server.serveStatic("/", LittleFS, "/").setDefaultFile("index.html");
    }

    g_server.begin();
}

void setup() {
    Serial.begin(115200);
    pinMode(PIN_BTN_BOOT, INPUT_PULLUP);

    seedDefaultSchedules();
    g_ac.begin(Serial1, PIN_CN105_RX, PIN_CN105_TX, PIN_LED_CN105);
    g_bleRooms.begin(true);
    setupWifi();
    g_smartHome.begin(&g_ac, []() { broadcastState(); });
    setupHttpAndWebSocket();
}

void loop() {
    g_ac.loop();
    g_bleRooms.loop();
    g_smartHome.loop();
    g_ws.cleanupClients();
    checkSchedules();

    // Keep BLE selected room temperature synced into CN105 every 5 seconds
    static uint32_t s_lastBleTempSyncMs = 0;
    if (millis() - s_lastBleTempSyncMs >= 5000) {
        s_lastBleTempSyncMs = millis();
        float t = 0.0f;
        String label;
        if (g_bleRooms.getActiveTemperature(t, label)) {
            g_ac.setRemoteRoomTemperature(t, label);
        }
    }

    // Periodic WebSocket telemetry push every 2s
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
            g_ac.setSimulationMode(!g_ac.state().simulationMode);
            broadcastState();
        }
    }
}
