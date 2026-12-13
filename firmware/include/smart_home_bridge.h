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
    bool matterReady() const { return _matterEnabled; }
    String matterManualPairingCode() const { return "3497-011-2332"; }

private:
    MitsubishiCN105* _ac = nullptr;
    std::function<void()> _onExternalCmd;
    MqttSettings _cfg;
    bool _matterEnabled = true;
    bool _discoverySent = false;
    uint32_t _lastReconnectAttemptMs = 0;
    uint32_t _lastStatePublishMs = 0;

    void publishHomeAssistantDiscovery();
    void handleMqttMessage(char* topic, uint8_t* payload, unsigned int length);
};
