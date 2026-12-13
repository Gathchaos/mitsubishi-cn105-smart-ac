#include "smart_home_bridge.h"
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include "board_pins.h"

static WiFiClient s_mqttWifiClient;
static PubSubClient s_mqtt(s_mqttWifiClient);

void SmartHomeBridge::begin(MitsubishiCN105* ac, std::function<void()> onExternalCommand) {
    _ac = ac;
    _onExternalCmd = onExternalCommand;

    Preferences prefs;
    prefs.begin("smarthome", true);
    _cfg.enabled  = prefs.getBool("mqtt_en", false);
    _cfg.host     = prefs.getString("mqtt_host", "");
    _cfg.port     = prefs.getUShort("mqtt_port", 1883);
    _cfg.user     = prefs.getString("mqtt_user", "");
    _cfg.password = prefs.getString("mqtt_pass", "");
    prefs.end();

    s_mqtt.setBufferSize(1024);
    s_mqtt.setCallback([this](char* topic, uint8_t* payload, unsigned int len) {
        this->handleMqttMessage(topic, payload, len);
    });
    if (_cfg.host.length() > 0) {
        s_mqtt.setServer(_cfg.host.c_str(), _cfg.port);
    }
}

void SmartHomeBridge::configureMqtt(const MqttSettings& cfg) {
    _cfg = cfg;
    Preferences prefs;
    prefs.begin("smarthome", false);
    prefs.putBool("mqtt_en", _cfg.enabled);
    prefs.putString("mqtt_host", _cfg.host);
    prefs.putUShort("mqtt_port", _cfg.port);
    prefs.putString("mqtt_user", _cfg.user);
    prefs.putString("mqtt_pass", _cfg.password);
    prefs.end();

    if (s_mqtt.connected()) {
        s_mqtt.disconnect();
    }
    _discoverySent = false;
    if (_cfg.enabled && _cfg.host.length() > 0) {
        s_mqtt.setServer(_cfg.host.c_str(), _cfg.port);
    }
}

bool SmartHomeBridge::mqttConnected() const {
    return s_mqtt.connected();
}

void SmartHomeBridge::loop() {
    if (!_cfg.enabled || _cfg.host.length() == 0 || WiFi.status() != WL_CONNECTED) {
        return;
    }

    uint32_t now = millis();
    if (!s_mqtt.connected()) {
        if (now - _lastReconnectAttemptMs >= 5000) {
            _lastReconnectAttemptMs = now;
            String clientId = "mitsubishi-cn105-" + String((uint32_t)ESP.getEfuseMac(), HEX);
            bool ok = (_cfg.user.length() > 0)
                          ? s_mqtt.connect(clientId.c_str(), _cfg.user.c_str(), _cfg.password.c_str(),
                                           "mitsubishi_ac/availability", 0, true, "offline")
                          : s_mqtt.connect(clientId.c_str(), "mitsubishi_ac/availability", 0, true, "offline");
            if (ok) {
                s_mqtt.publish("mitsubishi_ac/availability", "online", true);
                s_mqtt.subscribe("mitsubishi_ac/cmd/#");
                publishHomeAssistantDiscovery();
                publishStateNow();
            }
        }
        return;
    }

    s_mqtt.loop();
    if (now - _lastStatePublishMs >= 10000) {
        publishStateNow();
    }
}

void SmartHomeBridge::publishHomeAssistantDiscovery() {
    if (_discoverySent || !s_mqtt.connected()) return;

    JsonDocument doc;
    doc["name"] = "Mitsubishi Ducted AC";
    doc["unique_id"] = "mitsubishi_cn105_esp32s3";
    doc["avty_t"] = "mitsubishi_ac/availability";
    doc["mode_cmd_t"] = "mitsubishi_ac/cmd/mode";
    doc["mode_stat_t"] = "mitsubishi_ac/state/mode";
    doc["temp_cmd_t"] = "mitsubishi_ac/cmd/temp";
    doc["temp_stat_t"] = "mitsubishi_ac/state/target_temp";
    doc["curr_temp_t"] = "mitsubishi_ac/state/room_temp";
    doc["fan_mode_cmd_t"] = "mitsubishi_ac/cmd/fan";
    doc["fan_mode_stat_t"] = "mitsubishi_ac/state/fan";
    doc["swing_mode_cmd_t"] = "mitsubishi_ac/cmd/vane";
    doc["swing_mode_stat_t"] = "mitsubishi_ac/state/vane";
    doc["min_temp"] = 16;
    doc["max_temp"] = 31;
    doc["temp_step"] = 0.5;
    doc["temp_unit"] = "C";

    JsonArray modes = doc["modes"].to<JsonArray>();
    modes.add("off");
    modes.add("heat");
    modes.add("cool");
    modes.add("dry");
    modes.add("fan_only");
    modes.add("auto");

    JsonArray fans = doc["fan_modes"].to<JsonArray>();
    fans.add("auto");
    fans.add("quiet");
    fans.add("1");
    fans.add("2");
    fans.add("3");
    fans.add("4");

    JsonArray vanes = doc["swing_modes"].to<JsonArray>();
    vanes.add("auto");
    vanes.add("1");
    vanes.add("2");
    vanes.add("3");
    vanes.add("4");
    vanes.add("5");
    vanes.add("swing");

    JsonObject dev = doc["device"].to<JsonObject>();
    dev["identifiers"][0] = "mitsubishi_cn105_esp32s3";
    dev["name"] = "Mitsubishi CN105 Smart Controller";
    dev["manufacturer"] = "Custom ESP32-S3 Hardware";
    dev["model"] = "CN105-S3-PCB v1.0";
    dev["sw_version"] = FW_VERSION;

    String out;
    serializeJson(doc, out);
    s_mqtt.publish("homeassistant/climate/mitsubishi_cn105/config", out.c_str(), true);
    _discoverySent = true;
}

void SmartHomeBridge::publishStateNow() {
    if (!s_mqtt.connected() || !_ac) return;
    _lastStatePublishMs = millis();
    const AcState& st = _ac->state();
    const char* haMode = st.power ? MitsubishiCN105::modeToStr(st.mode) : "off";
    s_mqtt.publish("mitsubishi_ac/state/mode", haMode, true);
    s_mqtt.publish("mitsubishi_ac/state/target_temp", String(st.targetTempC, 1).c_str(), true);
    s_mqtt.publish("mitsubishi_ac/state/room_temp", String(st.roomTempC, 1).c_str(), true);
    s_mqtt.publish("mitsubishi_ac/state/fan", MitsubishiCN105::fanToStr(st.fan), true);
    s_mqtt.publish("mitsubishi_ac/state/vane", MitsubishiCN105::vaneToStr(st.vane), true);
}

void SmartHomeBridge::handleMqttMessage(char* topic, uint8_t* payload, unsigned int length) {
    if (!_ac) return;
    String t(topic);
    String msg;
    msg.reserve(length);
    for (unsigned int i = 0; i < length; ++i) {
        msg += static_cast<char>(payload[i]);
    }
    msg.trim();

    AcControlCommand cmd;
    if (t.endsWith("/mode")) {
        if (msg == "off") {
            cmd.hasPower = true;
            cmd.power = false;
        } else {
            cmd.hasPower = true;
            cmd.power = true;
            cmd.hasMode = true;
            cmd.mode = MitsubishiCN105::strToMode(msg);
        }
    } else if (t.endsWith("/temp")) {
        cmd.hasTargetTemp = true;
        cmd.targetTempC = msg.toFloat();
    } else if (t.endsWith("/fan")) {
        cmd.hasFan = true;
        cmd.fan = MitsubishiCN105::strToFan(msg);
    } else if (t.endsWith("/vane")) {
        cmd.hasVane = true;
        cmd.vane = MitsubishiCN105::strToVane(msg);
    }
    _ac->applyCommand(cmd);
    publishStateNow();
    if (_onExternalCmd) _onExternalCmd();
}
