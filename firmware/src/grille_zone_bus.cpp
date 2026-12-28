#include "grille_zone_bus.h"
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
        "Room 1 (Right Trunk)", "Living Room (Right End)",
        "Room 4 (Left Trunk)",  "Kitchen (Left Trunk)",
        "Room 3 (Left Trunk)",  "Room 2 (Left End)"
    };
    for (size_t i = 0; i < kZoneCount; ++i) {
        _zones[i].id = static_cast<uint8_t>(i + 1);
        _zones[i].code = kCodes[i];
        _zones[i].name = kNames[i];
        _zones[i].requestedPct = 100;
        _zones[i].effectivePct = 100;
        _zones[i].actualPct = 100;
    }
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
    // Snap to 5% increments to avoid pointless servo micro-hunting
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
    while (_serial->available() > 0) _serial->read();  // Flush stale echo/noise before TX
    _rxLen = 0;

    uint8_t frame[8] = {kSync0, kSync1, nodeId, cmd, argPct, 0x00, 0x00, 0x00};
    frame[7] = crc8(frame, 7);

    if (_dirPin >= 0) digitalWrite(_dirPin, HIGH);
    delayMicroseconds(60);
    _serial->write(frame, sizeof(frame));
    _serial->flush();  // Wait until hardware UART shift register finishes stop bit!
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
        // A zone just jammed partially closed: immediately compensate relief airflow elsewhere!
        recomputeAirflowSafety();
    }
}

void GrilleZoneBus::loop(bool acCompressorOrFanActive, bool simulationMode) {
    (void)acCompressorOrFanActive;
    uint32_t now = millis();
    drainRx();

    // Simulation bench mode when no physical RS-485 nodes are wired yet
    if (simulationMode) {
        for (auto& z : _zones) {
            if (!z.online) {
                z.actualPct = z.effectivePct;
                z.moving = false;
            }
        }
    }

    // Mark nodes offline if silent > 15s
    for (auto& z : _zones) {
        if (z.online && (now - z.lastSeenMs > 15000)) {
            z.online = false;
            z.moving = false;
        }
    }

    // Wait up to 45 ms for node reply, and enforce >= 120 ms bus cycle
    if (_pendingReplyNode != 0 && (now - _lastBusTxMs < 45)) return;
    _pendingReplyNode = 0;
    if (now - _lastBusTxMs < 120) return;

    // Priority 1: explicit jam-clear commands
    for (size_t i = 0; i < kZoneCount; ++i) {
        if (_clearJamMask & (1U << i)) {
            _clearJamMask &= static_cast<uint8_t>(~(1U << i));
            sendFrame(static_cast<uint8_t>(i + 1), CMD_CLEAR_JAM, _zones[i].effectivePct);
            _moveLockUntilMs = now + 1500;
            return;
        }
    }

    // Priority 2: Sequential 1-servo-at-a-time movement (OPENING moves ALWAYS execute before CLOSING!)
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
            _moveLockUntilMs = now + 1550;  // 1.35s servo travel + 200ms margin before next room moves
            return;
        }
    }

    // Priority 3: Round-robin status poll across nodes 1..6
    uint8_t id = static_cast<uint8_t>((_pollIdx % kZoneCount) + 1);
    _pollIdx++;
    sendFrame(id, CMD_STATUS, _zones[id - 1].effectivePct);
}
