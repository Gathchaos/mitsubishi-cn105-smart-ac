#pragma once
#include <Arduino.h>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

struct BleRoomSensor {
    String mac;
    String alias;          // e.g., "Living Room", "Kids Bedroom"
    float temperatureC = 0.0f;
    float humidityPct = 0.0f;
    uint8_t batteryPct = 100;
    int rssi = -60;
    uint32_t lastSeenMs = 0;
    bool simulated = false;
};

class BleRoomSensorManager {
public:
    void begin();
    void loop();

    // Bench demo sensors (only used while the AC simulator is active)
    void seedDemoSensors();
    void removeDemoSensors();

    const std::vector<BleRoomSensor>& sensors() const { return _sensors; }
    const BleRoomSensor* findByMac(const String& mac) const;
    void setAlias(const String& mac, const String& alias);

    // Selected room sensor ("wall_panel" uses PAC-YT52CRA / AC internal thermistor)
    const String& activeSensorMac() const { return _activeMac; }
    void setActiveSensorMac(const String& mac);
    // Returns false for the wall panel, unknown/stale (>5 min) sensors, and demo sensors
    // unless allowSimulated is true. Never feed invented temperatures to a real AC!
    bool getActiveTemperature(float& outTempC, String& outLabel, bool allowSimulated) const;

    // Thread-safe: called from the NimBLE host task. Readings are queued and applied in loop().
    void queueReading(const char* mac, const char* advName, float tempC, float humPct,
                      uint8_t batPct, int rssi);

private:
    struct QueuedReading {
        char mac[18];
        char name[24];
        float tempC;
        float humPct;
        uint8_t batPct;
        int16_t rssi;
    };
    void ingestReading(const String& mac, const String& advName, float tempC,
                       float humPct, uint8_t batPct, int rssi, bool isSim = false);

    std::vector<BleRoomSensor> _sensors;
    QueueHandle_t _queue = nullptr;
    String _activeMac = "wall_panel";
    uint32_t _lastScanTriggerMs = 0;
    bool _bleInitialized = false;
};
