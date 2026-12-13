#include "ble_room_sensors.h"
#include <Preferences.h>

#ifdef ARDUINO_ARCH_ESP32
#include <NimBLEDevice.h>

class RoomAdvCallbacks : public NimBLEAdvertisedDeviceCallbacks {
public:
    explicit RoomAdvCallbacks(BleRoomSensorManager* mgr) : _mgr(mgr) {}

    void onResult(NimBLEAdvertisedDevice* dev) override {
        if (!dev || !_mgr) return;
        int svcCount = dev->getServiceDataCount();
        if (svcCount <= 0) return;

        String mac = String(dev->getAddress().toString().c_str());
        mac.toUpperCase();
        String name = dev->haveName() ? String(dev->getName().c_str()) : "";
        int rssi = dev->getRSSI();

        for (int i = 0; i < svcCount; ++i) {
            NimBLEUUID uuid = dev->getServiceDataUUID(i);
            std::string raw = dev->getServiceData(i);
            const uint8_t* buf = reinterpret_cast<const uint8_t*>(raw.data());
            size_t len = raw.size();

            // 1. ATC1441 / pvvx custom Xiaomi LYWSD03MMC format (Service UUID 0x181A)
            if (uuid.equals(NimBLEUUID((uint16_t)0x181A))) {
                if (len == 15) {
                    // pvvx format: int16 LE temp (0.01 C) at [6..7], uint16 LE hum (0.01 %) at [8..9], bat% at [12]
                    int16_t tRaw = static_cast<int16_t>(buf[6] | (buf[7] << 8));
                    uint16_t hRaw = static_cast<uint16_t>(buf[8] | (buf[9] << 8));
                    uint8_t bat = buf[12];
                    _mgr->ingestReading(mac, name, tRaw * 0.01f, hRaw * 0.01f, bat, rssi);
                } else if (len == 13) {
                    // ATC1441 big-endian format: int16 BE temp (0.1 C) at [6..7], hum% at [8], bat% at [9]
                    int16_t tRaw = static_cast<int16_t>((buf[6] << 8) | buf[7]);
                    _mgr->ingestReading(mac, name, tRaw * 0.1f, static_cast<float>(buf[8]), buf[9], rssi);
                }
            }
            // 2. BTHome v2 unencrypted format (Service UUID 0xFCD2)
            else if (uuid.equals(NimBLEUUID((uint16_t)0xFCD2)) && len >= 4) {
                uint8_t info = buf[0];
                if ((info & 0x01) != 0) continue;  // Encrypted BTHome skipped unless key added
                float tempC = NAN, humPct = 0.0f;
                uint8_t bat = 100;
                size_t idx = 1;
                while (idx < len) {
                    uint8_t objId = buf[idx++];
                    if (objId == 0x00 && idx < len) {
                        idx += 1;  // packet id
                    } else if (objId == 0x01 && idx < len) {
                        bat = buf[idx++];
                    } else if (objId == 0x02 && idx + 1 < len) {
                        int16_t t = static_cast<int16_t>(buf[idx] | (buf[idx + 1] << 8));
                        tempC = t * 0.01f;
                        idx += 2;
                    } else if (objId == 0x03 && idx + 1 < len) {
                        uint16_t h = static_cast<uint16_t>(buf[idx] | (buf[idx + 1] << 8));
                        humPct = h * 0.01f;
                        idx += 2;
                    } else if (objId == 0x2E && idx < len) {
                        humPct = static_cast<float>(buf[idx++]);
                    } else {
                        break;
                    }
                }
                if (!isnan(tempC)) {
                    _mgr->ingestReading(mac, name, tempC, humPct, bat, rssi);
                }
            }
        }
    }

private:
    BleRoomSensorManager* _mgr;
};
#endif

void BleRoomSensorManager::begin(bool seedDemoSensors) {
    Preferences prefs;
    prefs.begin("ble_rooms", true);
    _activeMac = prefs.getString("active_mac", "wall_panel");
    prefs.end();

#ifdef ARDUINO_ARCH_ESP32
    NimBLEDevice::init("");
    NimBLEScan* scan = NimBLEDevice::getScan();
    scan->setAdvertisedDeviceCallbacks(new RoomAdvCallbacks(this), true);
    scan->setActiveScan(false);  // Passive scan saves radio airtime for Wi-Fi + Matter!
    scan->setInterval(160);
    scan->setWindow(48);
    scan->setMaxResults(0);      // Stream directly to callback without hoarding RAM
    scan->start(0, nullptr, false);
    _bleInitialized = true;
#endif

    if (seedDemoSensors) {
        ingestReading("A4:C1:38:4F:12:01", "Living Room", 21.4f, 46.0f, 94, -58, true);
        ingestReading("A4:C1:38:8B:77:02", "Kids Bedroom", 20.6f, 51.0f, 89, -67, true);
        ingestReading("A4:C1:38:91:C3:03", "Master Bedroom", 21.1f, 48.0f, 97, -64, true);
    }
}

void BleRoomSensorManager::loop() {
#ifdef ARDUINO_ARCH_ESP32
    uint32_t now = millis();
    if (_bleInitialized && (now - _lastScanTriggerMs > 15000)) {
        _lastScanTriggerMs = now;
        NimBLEScan* scan = NimBLEDevice::getScan();
        if (!scan->isScanning()) {
            scan->start(0, nullptr, false);
        }
    }
#endif
}

void BleRoomSensorManager::ingestReading(const String& mac, const String& advName,
                                         float tempC, float humPct, uint8_t batPct,
                                         int rssi, bool isSim) {
    // If real BLE sensors arrive, purge seeded demo placeholders automatically
    if (!isSim) {
        for (int i = static_cast<int>(_sensors.size()) - 1; i >= 0; --i) {
            if (_sensors[i].simulated) {
                _sensors.erase(_sensors.begin() + i);
            }
        }
    }

    for (auto& s : _sensors) {
        if (s.mac == mac) {
            s.temperatureC = tempC;
            s.humidityPct = humPct;
            s.batteryPct = batPct;
            s.rssi = rssi;
            s.lastSeenMs = millis();
            s.simulated = isSim;
            return;
        }
    }

    Preferences prefs;
    prefs.begin("ble_rooms", true);
    String savedAlias = prefs.getString(mac.substring(9).c_str(), "");
    prefs.end();

    BleRoomSensor ns;
    ns.mac = mac;
    ns.alias = savedAlias.length() > 0 ? savedAlias : (advName.length() > 0 ? advName : ("Room " + mac.substring(12)));
    ns.temperatureC = tempC;
    ns.humidityPct = humPct;
    ns.batteryPct = batPct;
    ns.rssi = rssi;
    ns.lastSeenMs = millis();
    ns.simulated = isSim;
    _sensors.push_back(ns);
}

const BleRoomSensor* BleRoomSensorManager::findByMac(const String& mac) const {
    for (const auto& s : _sensors) {
        if (s.mac.equalsIgnoreCase(mac)) return &s;
    }
    return nullptr;
}

void BleRoomSensorManager::setAlias(const String& mac, const String& alias) {
    for (auto& s : _sensors) {
        if (s.mac.equalsIgnoreCase(mac)) {
            s.alias = alias;
            Preferences prefs;
            prefs.begin("ble_rooms", false);
            prefs.putString(s.mac.substring(9).c_str(), alias);
            prefs.end();
            return;
        }
    }
}

void BleRoomSensorManager::setActiveSensorMac(const String& mac) {
    _activeMac = mac;
    Preferences prefs;
    prefs.begin("ble_rooms", false);
    prefs.putString("active_mac", _activeMac);
    prefs.end();
}

bool BleRoomSensorManager::getActiveTemperature(float& outTempC, String& outLabel) const {
    if (_activeMac == "wall_panel" || _activeMac.length() == 0) {
        return false;
    }
    const BleRoomSensor* s = findByMac(_activeMac);
    if (!s) return false;
    // Guard against stale BLE sensor (> 5 minutes silent, unless simulated)
    if (!s->simulated && (millis() - s->lastSeenMs > 300000UL)) {
        return false;
    }
    outTempC = s->temperatureC;
    outLabel = s->alias;
    return true;
}
