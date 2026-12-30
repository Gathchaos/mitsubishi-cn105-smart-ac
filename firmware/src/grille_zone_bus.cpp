#include "grille_zone_bus.h"
#include <Preferences.h>
#include <math.h>

static constexpr uint8_t kSync0 = 0xA5;
static constexpr uint8_t kSync1 = 0x5A;
static constexpr uint8_t CMD_STATUS    = 0x01;
static constexpr uint8_t CMD_MOVE      = 0x02;
static constexpr uint8_t CMD_CLEAR_JAM = 0x03;
static constexpr uint8_t RSP_STATUS    = 0x81;

uint8_t GrilleZoneBus::crc8(const uint8_t* data, size_t len) {
    uint8_t crc = 0x00;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8; ++b) {
            crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x07) : static_cast<uint8_t>(crc << 1);
        }
    }
    return crc;
}

void GrilleZoneBus::begin(HardwareSerial& serial, int rxPin, int txPin, int dirPin) {
    _serial = &serial;
    _dirPin = dirPin;
    if (_dirPin >= 0) {
        pinMode(_dirPin, OUTPUT);
        digitalWrite(_dirPin, LOW);  // Listen mode by default
    }
    _serial->begin(kRs485Baud, SERIAL_8N1, rxPin, txPin);

    static const char* kCodes[kZoneCount] = {"R1", "LR", "R4", "KT", "R3", "R2"};
    static const char* kNames[kZoneCount] = {
        "Habitación 1 (Ramal Dcho)",   "Salón · Alivio (Final Dcho)",
        "Habitación 4 (Lado Baño)",    "Cocina (Enfrente)",
        "Habitación 3 (Lado Baño)",    "Habitación 2 (Final Fondo)"
    };
    for (size_t i = 0; i < kZoneCount; ++i) {
        _zones[i].id = static_cast<uint8_t>(i + 1);
        _zones[i].code = kCodes[i];
        _zones[i].name = kNames[i];
        _zones[i].enabled = true;
        _zones[i].targetTempC = (i == 1) ? 22.0f : 21.0f;  // LR 22C, bedrooms 21C default
        _zones[i].requestedPct = 100;
        _zones[i].effectivePct = 100;
        _zones[i].actualPct = 100;
    }
    loadConfigFromNvs();
}

void GrilleZoneBus::loadConfigFromNvs() {
    Preferences prefs;
    if (!prefs.begin("zones_cfg", true)) return;
    _autoZoningEnabled = prefs.getBool("auto_en", false);
    _hysteresisC = constrain(prefs.getFloat("hyst_c", 0.4f), 0.2f, 1.5f);
    for (size_t i = 0; i < kZoneCount; ++i) {
        String pfx = "z" + String(i + 1) + "_";
        _zones[i].enabled = prefs.getBool((pfx + "en").c_str(), true);
        _zones[i].targetTempC = constrain(prefs.getFloat((pfx + "tgt").c_str(), _zones[i].targetTempC), 16.0f, 30.0f);
        _zones[i].sensorMac = prefs.getString((pfx + "mac").c_str(), "");
    }
    prefs.end();
}

void GrilleZoneBus::saveConfigToNvs() {
    Preferences prefs;
    if (!prefs.begin("zones_cfg", false)) return;
    prefs.putBool("auto_en", _autoZoningEnabled);
    prefs.putFloat("hyst_c", _hysteresisC);
    for (size_t i = 0; i < kZoneCount; ++i) {
        String pfx = "z" + String(i + 1) + "_";
        prefs.putBool((pfx + "en").c_str(), _zones[i].enabled);
        prefs.putFloat((pfx + "tgt").c_str(), _zones[i].targetTempC);
        prefs.putString((pfx + "mac").c_str(), _zones[i].sensorMac);
    }
    prefs.end();
}

void GrilleZoneBus::setAutoZoning(bool enabled, float hysteresisC) {
    _autoZoningEnabled = enabled;
    if (hysteresisC > 0.05f) {
        _hysteresisC = constrain(roundf(hysteresisC * 10.0f) * 0.1f, 0.2f, 1.5f);
    }
    saveConfigToNvs();
}

bool GrilleZoneBus::setZoneConfig(uint8_t zoneId, bool hasEnabled, bool enabled,
                                  bool hasTarget, float targetTempC,
                                  bool hasSensorMac, const String& sensorMac) {
    if (zoneId < 1 || zoneId > kZoneCount) return false;
    GrilleZoneState& z = _zones[zoneId - 1];
    if (hasEnabled) z.enabled = enabled;
    if (hasTarget) {
        float clamped = constrain(targetTempC, 16.0f, 30.0f);
        z.targetTempC = roundf(clamped * 2.0f) * 0.5f;
    }
    if (hasSensorMac) z.sensorMac = sensorMac;
    saveConfigToNvs();
    return true;
}

AutoZoneDemandSummary GrilleZoneBus::evaluateAutoZoning(
    bool acPower, bool isCooling,
    const std::function<bool(const String&, float&)>& sensorLookup) {
    AutoZoneDemandSummary sum;
    sum.active = _autoZoningEnabled;

    // Always refresh per-zone BLE readings so UI stays live even in Manual mode
    for (auto& z : _zones) {
        float t = NAN;
        if (z.sensorMac.length() > 0 && sensorLookup(z.sensorMac, t)) {
            z.roomTempC = t;
        } else {
            z.roomTempC = NAN;
        }
    }

    if (!_autoZoningEnabled) return sum;

    for (auto& z : _zones) {
        if (!z.enabled) {
            z.demanding = false;
            z.requestedPct = 0;
            continue;
        }
        if (isnan(z.roomTempC)) {
            // Sensor offline or not paired yet: keep room gently open (60%) as safe fallback
            z.demanding = acPower;
            z.requestedPct = 60;
            continue;
        }

        // Positive error = room needs conditioning (Heat: target - room, Cool: room - target)
        float err = isCooling ? (z.roomTempC - z.targetTempC) : (z.targetTempC - z.roomTempC);

        // Hysteresis latch prevents servo hunting around the setpoint!
        if (z.demanding) {
            if (err <= -_hysteresisC) z.demanding = false;
        } else {
            if (err >= _hysteresisC) z.demanding = true;
        }

        if (!z.demanding) {
            // Cracked-vent floor (20%) for PEAD-SM100JA 10 kW: avoids duct whistle & static spikes
            z.requestedPct = static_cast<uint8_t>(kMinSatisfiedFloorPct);
        } else {
            // Proportional damper opening so room glides gently into target without overshoot
            if (err >= 1.0f)      z.requestedPct = 100;
            else if (err >= 0.5f) z.requestedPct = 75;
            else if (err >= 0.0f) z.requestedPct = 50;
            else                  z.requestedPct = 30;  // Inside overshoot hysteresis coast band

            sum.anyDemand = true;
            sum.demandingZones++;
            if (err > sum.maxErrorC || isnan(sum.leadRoomTempC)) {
                sum.maxErrorC = err;
                sum.leadRoomTempC = z.roomTempC;
                sum.leadTargetTempC = z.targetTempC;
            }
        }
    }

    recomputeAirflowSafety();
    return sum;
}

int GrilleZoneBus::totalEffectiveOpenPct() const {
    int sum = 0;
    for (size_t i = 0; i < kZoneCount; ++i) {
        sum += _zones[i].jammed ? _zones[i].actualPct : _zones[i].effectivePct;
    }
    return sum;
}

void GrilleZoneBus::recomputeAirflowSafety() {
    int sum = 0;
    for (size_t i = 0; i < kZoneCount; ++i) {
        _zones[i].effectivePct = _zones[i].requestedPct;
        if (!_zones[i].jammed) {
            sum += _zones[i].effectivePct;
        } else {
            sum += _zones[i].actualPct;
        }
    }
    if (sum >= kMinSafeTotalOpenPct) {
        _airflowGuardActive = false;
        return;
    }

    // Hard aerodynamic bypass rule: boost Living Room (index 1, LR) first, then distribute
    // across non-jammed rooms so the Mitsubishi duct blower never dead-heads against closed vents.
    _airflowGuardActive = true;
    int deficit = kMinSafeTotalOpenPct - sum;
    static const size_t kReliefOrder[kZoneCount] = {1, 0, 2, 4, 5, 3};  // LR first, Kitchen last
    for (size_t idx : kReliefOrder) {
        if (deficit <= 0) break;
        if (_zones[idx].jammed) continue;
        int roomHeadroom = 100 - _zones[idx].effectivePct;
        int add = min(deficit, roomHeadroom);
        _zones[idx].effectivePct = static_cast<uint8_t>(_zones[idx].effectivePct + add);
        deficit -= add;
    }
}

bool GrilleZoneBus::setZoneRequestedPct(uint8_t zoneId, int pct) {
    if (zoneId < 1 || zoneId > kZoneCount) return false;
    // Manual slider move switches out of auto mode only if caller wants direct override
    int clamped = constrain(pct, 0, 100);
    uint8_t snapped = static_cast<uint8_t>(((clamped + 2) / 5) * 5);
    _zones[zoneId - 1].requestedPct = snapped;
    recomputeAirflowSafety();
    return true;
}

bool GrilleZoneBus::clearZoneJam(uint8_t zoneId) {
    if (zoneId < 1 || zoneId > kZoneCount) return false;
    _zones[zoneId - 1].jammed = false;
    _clearJamMask |= static_cast<uint8_t>(1U << (zoneId - 1));
    recomputeAirflowSafety();
    return true;
}

void GrilleZoneBus::sendFrame(uint8_t nodeId, uint8_t cmd, uint8_t argPct) {
    if (!_serial) return;
    while (_serial->available() > 0) _serial->read();
    _rxLen = 0;

    uint8_t frame[8] = {kSync0, kSync1, nodeId, cmd, argPct, 0x00, 0x00, 0x00};
    frame[7] = crc8(frame, 7);

    if (_dirPin >= 0) digitalWrite(_dirPin, HIGH);
    delayMicroseconds(60);
    _serial->write(frame, sizeof(frame));
    _serial->flush();
    delayMicroseconds(80);
    if (_dirPin >= 0) digitalWrite(_dirPin, LOW);

    _pendingReplyNode = nodeId;
    _lastBusTxMs = millis();
}

void GrilleZoneBus::drainRx() {
    if (!_serial) return;
    while (_serial->available() > 0) {
        uint8_t b = static_cast<uint8_t>(_serial->read());
        if (_rxLen == 0) {
            if (b == kSync0) _rxBuf[_rxLen++] = b;
        } else if (_rxLen == 1) {
            if (b == kSync1) _rxBuf[_rxLen++] = b;
            else _rxLen = (b == kSync0) ? 1 : 0;
        } else {
            _rxBuf[_rxLen++] = b;
            if (_rxLen == 10) {
                if (_rxBuf[9] == crc8(_rxBuf, 9)) {
                    parseReply(_rxBuf);
                }
                _rxLen = 0;
            }
        }
    }
}

void GrilleZoneBus::parseReply(const uint8_t* f) {
    uint8_t nodeId = f[2];
    if (f[3] != RSP_STATUS || nodeId < 1 || nodeId > kZoneCount) return;
    GrilleZoneState& z = _zones[nodeId - 1];
    bool wasJammed = z.jammed;
    z.online = true;
    z.actualPct = min<uint8_t>(100, f[4]);
    z.moving = (f[6] & 0x01) != 0;
    z.jammed = (f[6] & 0x02) != 0;
    z.peakCurrentMa = static_cast<uint16_t>(f[7]) * 20U;
    if (f[8] != 0xFF) {
        z.supplyAirTempC = static_cast<int8_t>(f[8]) * 0.5f;
    }
    z.lastSeenMs = millis();
    _pendingReplyNode = 0;
    if (z.jammed && !wasJammed) {
        recomputeAirflowSafety();
    }
}

void GrilleZoneBus::loop(bool acCompressorOrFanActive, bool simulationMode) {
    (void)acCompressorOrFanActive;
    uint32_t now = millis();
    drainRx();

    if (simulationMode) {
        for (auto& z : _zones) {
            if (!z.online) {
                z.actualPct = z.effectivePct;
                z.moving = false;
            }
        }
    }

    for (auto& z : _zones) {
        if (z.online && (now - z.lastSeenMs > 15000)) {
            z.online = false;
            z.moving = false;
        }
    }

    if (_pendingReplyNode != 0 && (now - _lastBusTxMs < 45)) return;
    _pendingReplyNode = 0;
    if (now - _lastBusTxMs < 120) return;

    for (size_t i = 0; i < kZoneCount; ++i) {
        if (_clearJamMask & (1U << i)) {
            _clearJamMask &= static_cast<uint8_t>(~(1U << i));
            sendFrame(static_cast<uint8_t>(i + 1), CMD_CLEAR_JAM, _zones[i].effectivePct);
            _moveLockUntilMs = now + 1500;
            return;
        }
    }

    // Sequential 1-servo-at-a-time movement (OPENING moves ALWAYS execute before CLOSING!)
    if (static_cast<int32_t>(now - _moveLockUntilMs) >= 0) {
        int bestOpeningIdx = -1;
        int bestClosingIdx = -1;
        for (size_t i = 0; i < kZoneCount; ++i) {
            const auto& z = _zones[i];
            if (!z.online || z.jammed || z.moving) continue;
            int diff = static_cast<int>(z.effectivePct) - static_cast<int>(z.actualPct);
            if (diff >= 5 && bestOpeningIdx < 0) bestOpeningIdx = static_cast<int>(i);
            else if (diff <= -5 && bestClosingIdx < 0) bestClosingIdx = static_cast<int>(i);
        }
        int pick = (bestOpeningIdx >= 0) ? bestOpeningIdx : bestClosingIdx;
        if (pick >= 0) {
            _zones[pick].moving = true;
            sendFrame(static_cast<uint8_t>(pick + 1), CMD_MOVE, _zones[pick].effectivePct);
            _moveLockUntilMs = now + 1550;
            return;
        }
    }

    uint8_t id = static_cast<uint8_t>((_pollIdx % kZoneCount) + 1);
    _pollIdx++;
    sendFrame(id, CMD_STATUS, _zones[id - 1].effectivePct);
}
