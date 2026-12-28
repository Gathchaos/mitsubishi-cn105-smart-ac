#pragma once
#include <Arduino.h>
#include "cn105_protocol.h"

struct MqttSettings {
    bool enabled = false;
    String host = "";
    uint16_t port = 1883;
    String user = "";
    String password = "";
};

class SmartHomeBridge {
public:
    void begin(MitsubishiCN105* ac, std::function<void()> onExternalCommand);
    void configureMqtt(const MqttSettings& cfg);
    const MqttSettings& mqttConfig() const { return _cfg; }

    void loop();
    void publishStateNow();

    bool mqttConnected() const;
    // Matter is NOT implemented yet (needs the Arduino-ESP32 3.x Matter library and a
    // per-device onboarding code). Report it honestly instead of showing a fake code.
    bool matterReady() const { return _matterEnabled; }
    String matterManualPairingCode() const { return ""; }

private:
    MitsubishiCN105* _ac = nullptr;
    std::function<void()> _onExternalCmd;
    MqttSettings _cfg;
    bool _matterEnabled = false;
    bool _discoverySent = false;
    uint32_t _lastReconnectAttemptMs = 0;
    uint32_t _lastStatePublishMs = 0;

    void publishHomeAssistantDiscovery();
    void handleMqttMessage(char* topic, uint8_t* payload, unsigned int length);
};
