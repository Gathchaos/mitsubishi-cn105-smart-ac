#include "ble_room_sensors.h"
#include <Preferences.h>
#include <math.h>

#ifdef ARDUINO_ARCH_ESP32
#include <NimBLEDevice.h>

// Runs in the NimBLE host task: decode only, then hand the reading to loop() through a queue.
class RoomAdvCallbacks : public NimBLEScanCallbacks {
public:
    explicit RoomAdvCallbacks(BleRoomSensorManager* mgr) : _mgr(mgr) {}

    void onResult(const NimBLEAdvertisedDevice* dev) override {
        if (!dev || !_mgr) return;
        int svcCount = dev->getServiceDataCount();
        if (svcCount <= 0) return;

        char mac[18];
        strncpy(mac, dev->getAddress().toString().c_str(), sizeof(mac));
        mac[sizeof(mac) - 1] = '\0';
        for (char* p = mac; *p; ++p) *p = toupper(*p);
        std::string advName = dev->haveName() ? dev->getName() : std::string();
        int rssi = dev->getRSSI();

        for (int i = 0; i < svcCount; ++i) {
            NimBLEUUID uuid = dev->getServiceDataUUID(i);
            std::string raw = dev->getServiceData(i);
            const uint8_t* buf = reinterpret_cast<const uint8_t*>(raw.data());
            size_t len = raw.size();

            // 1. ATC1441 / pvvx custom Xiaomi LYWSD03MMC format (Service UUID 0x181A)
            if (uuid.equals(NimBLEUUID((uint16_t)0x181A))) {
                if (len == 15) {
                    // pvvx: int16 LE temp (0.01 C) [6..7], uint16 LE hum (0.01 %) [8..9], bat% [12]
                    int16_t tRaw = static_cast<int16_t>(buf[6] | (buf[7] << 8));
                    uint16_t hRaw = static_cast<uint16_t>(buf[8] | (buf[9] << 8));
                    _mgr->queueReading(mac, advName.c_str(), tRaw * 0.01f, hRaw * 0.01f, buf[12], rssi);
                } else if (len == 13) {
                    // ATC1441: int16 BE temp (0.1 C) [6..7], hum% [8], bat% [9]
                    int16_t tRaw = static_cast<int16_t>((buf[6] << 8) | buf[7]);
                    _mgr->queueReading(mac, advName.c_str(), tRaw * 0.1f, static_cast<float>(buf[8]), buf[9], rssi);
                }
            }
            // 2. BTHome v2 unencrypted format (Service UUID 0xFCD2)
            else if (uuid.equals(NimBLEUUID((uint16_t)0xFCD2)) && len >= 4) {
                uint8_t info = buf[0];
                if ((info & 0x01) != 0) continue;  // Encrypted BTHome not supported (yet)
                float tempC = NAN, humPct = 0.0f;
                uint8_t bat = 100;
                size_t idx = 1;
                while (idx < len) {
                    uint8_t objId = buf[idx++];
                    if (objId == 0x00 && idx < len) {            // packet id (uint8)
                        idx += 1;
                    } else if (objId == 0x01 && idx < len) {     // battery % (uint8)
                        bat = buf[idx++];
                    } else if (objId == 0x02 && idx + 1 < len) { // temperature (sint16, 0.01 C)
                        tempC = static_cast<int16_t>(buf[idx] | (buf[idx + 1] << 8)) * 0.01f;
                        idx += 2;
                    } else if (objId == 0x03 && idx + 1 < len) { // humidity (uint16, 0.01 %)
                        humPct = static_cast<uint16_t>(buf[idx] | (buf[idx + 1] << 8)) * 0.01f;
                        idx += 2;
                    } else if (objId == 0x0C && idx + 1 < len) { // voltage (uint16, mV) - skip
                        idx += 2;
                    } else if (objId == 0x2E && idx < len) {     // humidity (uint8, 1 %)
                        humPct = static_cast<float>(buf[idx++]);
                    } else if (objId == 0x45 && idx + 1 < len) { // temperature (sint16, 0.1 C)
                        tempC = static_cast<int16_t>(buf[idx] | (buf[idx + 1] << 8)) * 0.1f;
                        idx += 2;
                    } else {
                        break;  // Unknown object size: stop parsing safely
                    }
                }
                if (!isnan(tempC)) {
                    _mgr->queueReading(mac, advName.c_str(), tempC, humPct, bat, rssi);
                }
            }
        }
    }

private:
    BleRoomSensorManager* _mgr;
};
#endif

void BleRoomSensorManager::begin() {
    Preferences prefs;
    prefs.begin("ble_rooms", true);
    _activeMac = prefs.getString("active_mac", "wall_panel");
    prefs.end();

    _queue = xQueueCreate(16, sizeof(QueuedReading));

#ifdef ARDUINO_ARCH_ESP32
    NimBLEDevice::init("");
    NimBLEScan* scan = NimBLEDevice::getScan();
    scan->setScanCallbacks(new RoomAdvCallbacks(this), true);
    scan->setActiveScan(false);  // Passive scan saves radio airtime for Wi-Fi
    scan->setInterval(100);      // 100 ms interval
    scan->setWindow(30);         // 30 ms window (30% BLE duty cycle, leaves 70% for Wi-Fi)
    scan->setMaxResults(0);      // Stream directly to callback without hoarding RAM
    scan->start(0, false, true); // 0 = continuous scan
    _bleInitialized = true;
#endif
}

void BleRoomSensorManager::queueReading(const char* mac, const char* advName, float tempC,
                                        float humPct, uint8_t batPct, int rssi) {
    if (!_queue || isnan(tempC) || tempC < -30.0f || tempC > 70.0f) return;
    QueuedReading r{};
    strncpy(r.mac, mac, sizeof(r.mac) - 1);
    strncpy(r.name, advName ? advName : "", sizeof(r.name) - 1);
    r.tempC = tempC;
    r.humPct = humPct;
    r.batPct = batPct;
    r.rssi = static_cast<int16_t>(rssi);
    xQueueSend(_queue, &r, 0);  // Never block the BLE host task; drop if full
}

void BleRoomSensorManager::loop() {
    if (_queue) {
        QueuedReading r;
        while (xQueueReceive(_queue, &r, 0) == pdTRUE) {
            ingestReading(String(r.mac), String(r.name), r.tempC, r.humPct, r.batPct, r.rssi, false);
        }
    }
#ifdef ARDUINO_ARCH_ESP32
    uint32_t now = millis();
    if (_bleInitialized && (now - _lastScanTriggerMs > 15000)) {
        _lastScanTriggerMs = now;
        NimBLEScan* scan = NimBLEDevice::getScan();
        if (!scan->isScanning()) {
            scan->start(0, false, true);
        }
    }
#endif
}

void BleRoomSensorManager::seedDemoSensors() {
    ingestReading("A4:C1:38:4F:12:01", "Living Room", 21.4f, 46.0f, 94, -58, true);
    ingestReading("A4:C1:38:8B:77:02", "Kids Bedroom", 20.6f, 51.0f, 89, -67, true);
    ingestReading("A4:C1:38:91:C3:03", "Master Bedroom", 21.1f, 48.0f, 97, -64, true);
}

void BleRoomSensorManager::removeDemoSensors() {
    for (int i = static_cast<int>(_sensors.size()) - 1; i >= 0; --i) {
        if (_sensors[i].simulated) {
            _sensors.erase(_sensors.begin() + i);
        }
    }
}

void BleRoomSensorManager::ingestReading(const String& mac, const String& advName,
                                         float tempC, float humPct, uint8_t batPct,
                                         int rssi, bool isSim) {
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
    if (_sensors.size() >= 24) return;  // Ignore the neighbours' sensors once the list is full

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

bool BleRoomSensorManager::getActiveTemperature(float& outTempC, String& outLabel, bool allowSimulated) const {
    if (_activeMac == "wall_panel" || _activeMac.length() == 0) {
        return false;
    }
    const BleRoomSensor* s = findByMac(_activeMac);
    if (!s) return false;
    if (s->simulated && !allowSimulated) return false;
    // Stale sensor (> 5 minutes silent, e.g. dead battery): fall back to the AC's own thermistor
    if (!s->simulated && (millis() - s->lastSeenMs > 300000UL)) {
        return false;
    }
    outTempC = s->temperatureC;
    outLabel = s->alias;
    return true;
}
