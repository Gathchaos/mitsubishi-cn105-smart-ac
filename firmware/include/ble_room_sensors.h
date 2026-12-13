#pragma once
#include <Arduino.h>
#include <vector>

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
    void begin(bool seedDemoSensors = true);
    void loop();

    const std::vector<BleRoomSensor>& sensors() const { return _sensors; }
    const BleRoomSensor* findByMac(const String& mac) const;
    void setAlias(const String& mac, const String& alias);

    // Selected room sensor ("wall_panel" uses PAC-YT52CRA / AC internal thermistor)
    const String& activeSensorMac() const { return _activeMac; }
    void setActiveSensorMac(const String& mac);
    bool getActiveTemperature(float& outTempC, String& outLabel) const;

    // Called from BLE scan callback when a BTHome v2 or ATC/pvvx packet arrives
    void ingestReading(const String& mac, const String& advName, float tempC,
                       float humPct, uint8_t batPct, int rssi, bool isSim = false);

private:
    std::vector<BleRoomSensor> _sensors;
    String _activeMac = "wall_panel";
    uint32_t _lastScanTriggerMs = 0;
    bool _bleInitialized = false;
};
