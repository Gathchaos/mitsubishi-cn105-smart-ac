#include "cn105_protocol.h"
#include <math.h>

// Mitsubishi CN105 Frame Constants (2400 baud, 8E1)
// Header: [0xFC, msgType, 0x01, 0x30, dataLen] + data[dataLen] + [checksum]
static constexpr uint8_t CN105_START_BYTE = 0xFC;
static constexpr uint8_t CN105_HDR_1      = 0x01;
static constexpr uint8_t CN105_HDR_2      = 0x30;

void MitsubishiCN105::begin(HardwareSerial& serial, int rxPin, int txPin, int actLedPin) {
    _serial = &serial;
    _actLedPin = actLedPin;
    if (_actLedPin >= 0) {
        pinMode(_actLedPin, OUTPUT);
        digitalWrite(_actLedPin, LOW);
    }
    _serial->begin(2400, SERIAL_8E1, rxPin, txPin);
    _lastConnectAttemptMs = millis();
    sendConnectPacket();
}

// Mitsubishi checksum: 0xFC minus the low byte of the sum of EVERY byte before the
// checksum, INCLUDING the 0xFC start byte. Reference connect frame:
// FC 5A 01 30 02 CA 01 -> A8  (same as SwiCago/HeatPump & echavet/MitsubishiCN105ESPHome)
uint8_t MitsubishiCN105::calcChecksum(const uint8_t* bytes, size_t len) {
    uint32_t sum = 0;
    for (size_t i = 0; i < len; ++i) {
        sum += bytes[i];
    }
    return static_cast<uint8_t>((0xFC - (sum & 0xFF)) & 0xFF);
}

void MitsubishiCN105::pulseLed() {
    if (_actLedPin >= 0) {
        digitalWrite(_actLedPin, HIGH);
        _ledOffAtMs = millis() + 35;
    }
}

void MitsubishiCN105::sendPacket(uint8_t msgType, const uint8_t* payload, size_t payloadLen) {
    if (!_serial || payloadLen > 16) return;
    if (_txCount >= kTxQueueLen) return;  // Queue full: drop (next poll/keepalive will retry)
    TxFrame& f = _txQueue[(_txHead + _txCount) % kTxQueueLen];
    f.bytes[0] = CN105_START_BYTE;
    f.bytes[1] = msgType;
    f.bytes[2] = CN105_HDR_1;
    f.bytes[3] = CN105_HDR_2;
    f.bytes[4] = static_cast<uint8_t>(payloadLen);
    memcpy(&f.bytes[5], payload, payloadLen);
    f.bytes[5 + payloadLen] = calcChecksum(f.bytes, 5 + payloadLen);
    f.len = static_cast<uint8_t>(6 + payloadLen);
    _txCount++;
    flushTxQueue(millis());
}

void MitsubishiCN105::flushTxQueue(uint32_t now) {
    if (_txCount == 0 || !_serial) return;
    if (_lastTxMs != 0 && (now - _lastTxMs) < kTxSpacingMs) return;
    const TxFrame& f = _txQueue[_txHead];
    _serial->write(f.bytes, f.len);
    _txHead = (_txHead + 1) % kTxQueueLen;
    _txCount--;
    _lastTxMs = now == 0 ? 1 : now;
    _state.txPackets++;
    pulseLed();
}

void MitsubishiCN105::sendConnectPacket() {
    const uint8_t connectPayload[2] = {0xCA, 0x01};
    sendPacket(0x5A, connectPayload, sizeof(connectPayload));
}

void MitsubishiCN105::sendInfoRequest(uint8_t infoCode) {
    uint8_t payload[16] = {0};
    payload[0] = infoCode;
    sendPacket(0x42, payload, sizeof(payload));
}

void MitsubishiCN105::applyCommand(const AcControlCommand& cmd) {
    // Update optimistic state immediately so UI feels <50ms responsive
    if (cmd.hasPower) _state.power = cmd.power;
    if (cmd.hasMode) _state.mode = cmd.mode;
    if (cmd.hasTargetTemp) {
        float clamped = constrain(cmd.targetTempC, 16.0f, 31.0f);
        _state.targetTempC = roundf(clamped * 2.0f) * 0.5f;
    }
    if (cmd.hasFan) _state.fan = cmd.fan;
    if (cmd.hasVane) _state.vane = cmd.vane;

    if (_state.simulationMode && !_state.cn105Connected) {
        _state.lastSyncMs = millis();
        return;
    }

    // Build genuine CN105 0x41 Set Settings frame (16-byte payload)
    uint8_t payload[16] = {0};
    payload[0] = 0x01;  // Settings write packet
    uint8_t mask = 0;
    if (cmd.hasPower) {
        mask |= 0x01;
        payload[3] = _state.power ? 0x01 : 0x00;
    }
    if (cmd.hasMode) {
        mask |= 0x02;
        payload[4] = static_cast<uint8_t>(_state.mode);
    }
    if (cmd.hasTargetTemp) {
        mask |= 0x04;
        // Legacy whole-degree register + modern 0.5C precision register (byte 14)
        int whole = constrain(static_cast<int>(roundf(_state.targetTempC)), 16, 31);
        payload[5] = static_cast<uint8_t>(31 - whole);
        uint8_t halfCode = static_cast<uint8_t>(roundf(_state.targetTempC * 2.0f));
        payload[14] = 0x80 | (halfCode & 0x7F);
    }
    if (cmd.hasFan) {
        mask |= 0x08;
        payload[6] = static_cast<uint8_t>(_state.fan);
    }
    if (cmd.hasVane) {
        mask |= 0x10;
        payload[7] = static_cast<uint8_t>(_state.vane);
    }
    payload[1] = mask;
    _ignoreSettingsUntilMs = millis() + 3000;
    sendPacket(0x41, payload, sizeof(payload));
}

void MitsubishiCN105::setRemoteRoomTemperature(float tempC, const String& sourceName) {
    float clamped = constrain(tempC, 10.0f, 38.0f);
    float rounded = roundf(clamped * 2.0f) * 0.5f;
    bool changed = !_state.remoteTempActive || fabsf(rounded - _state.roomTempC) > 0.01f;
    _state.remoteTempActive = true;
    _state.remoteTempSource = sourceName;
    _state.roomTempC = rounded;
    // Only talk to the unit when the value changes; loop() sends a keep-alive every 25 s
    if (_state.cn105Connected && changed) {
        sendRemoteTempPacket(true, _state.roomTempC);
        _lastRemoteTempPushMs = millis();
    }
}

void MitsubishiCN105::clearRemoteRoomTemperature() {
    if (!_state.remoteTempActive) return;
    _state.remoteTempActive = false;
    _state.remoteTempSource = "wall_panel";
    _state.roomTempC = _state.acInternalTempC;
    if (_state.cn105Connected) {
        sendRemoteTempPacket(false, 0.0f);
    }
}

void MitsubishiCN105::sendRemoteTempPacket(bool active, float tempC) {
    uint8_t payload[16] = {0};
    payload[0] = 0x07;  // Remote room temperature override packet
    if (active) {
        float t = roundf(constrain(tempC, 10.0f, 38.0f) * 2.0f) * 0.5f;
        payload[1] = 0x01;
        payload[2] = static_cast<uint8_t>(3 + static_cast<int>(lroundf((t - 10.0f) * 2.0f)));  // legacy encoding
        payload[3] = static_cast<uint8_t>(lroundf(t * 2.0f) + 128);                         // 0.5 C encoding
    } else {
        payload[1] = 0x00;  // Revert to the unit's own return-air thermistor / wall panel
        payload[3] = 0x80;  // Value the official MHK1/MHK2 thermostats send when disabling
    }
    sendPacket(0x41, payload, sizeof(payload));
}

void MitsubishiCN105::setSimulationMode(bool enabled) {
    _state.simulationMode = enabled;
    if (enabled) {
        _state.lastSyncMs = millis();
    }
}

void MitsubishiCN105::loop() {
    uint32_t now = millis();
    if (_actLedPin >= 0 && _ledOffAtMs != 0 && static_cast<int32_t>(now - _ledOffAtMs) >= 0) {
        digitalWrite(_actLedPin, LOW);
        _ledOffAtMs = 0;
    }

    while (_serial && _serial->available() > 0) {
        processIncomingByte(static_cast<uint8_t>(_serial->read()));
    }
    flushTxQueue(now);

    // NOTE: Simulation mode is NEVER enabled automatically. A real install must not show
    // invented temperatures if the CN105 cable is loose; use the BOOT button or the app.

    if (!_state.cn105Connected) {
        if (now - _lastConnectAttemptMs >= 5000) {
            _lastConnectAttemptMs = now;
            sendConnectPacket();
        }
    } else {
        // Poll settings (0x02), room temp (0x03), and operating status (0x06) every 1.5s
        if (_txCount == 0 && now - _lastPollMs >= 1500) {
            _lastPollMs = now;
            static const uint8_t kPolls[3] = {0x02, 0x03, 0x06};
            sendInfoRequest(kPolls[_pollIndex % 3]);
            _pollIndex++;
        }
        // Keep remote BLE temperature alive every 25s (Mitsubishi times out remote temp after ~60s)
        if (_state.remoteTempActive && (now - _lastRemoteTempPushMs >= 25000)) {
            _lastRemoteTempPushMs = now;
            sendRemoteTempPacket(true, _state.roomTempC);
        }
        // Detect physical disconnect if silent > 20s
        if (now - _state.lastSyncMs > 20000) {
            _state.cn105Connected = false;
        }
    }

    if (_state.simulationMode && !_state.cn105Connected) {
        if (now - _lastSimStepMs >= 1000) {
            _lastSimStepMs = now;
            stepSimulator();
        }
    }
}

void MitsubishiCN105::processIncomingByte(uint8_t b) {
    if (!_inFrame) {
        if (b == CN105_START_BYTE) {
            _inFrame = true;
            _rxBuf[0] = b;
            _rxLen = 1;
            _expectedLen = 0;
        }
        return;
    }

    if (_rxLen < sizeof(_rxBuf)) {
        _rxBuf[_rxLen++] = b;
    } else {
        _inFrame = false;
        _rxLen = 0;
        return;
    }

    if (_rxLen == 4 && (_rxBuf[2] != CN105_HDR_1 || _rxBuf[3] != CN105_HDR_2)) {
        _inFrame = false;
        _rxLen = 0;
        return;
    }

    if (_rxLen == 5) {
        if (_rxBuf[4] > 32) {
            _inFrame = false;
            _rxLen = 0;
            return;
        }
        _expectedLen = 6 + _rxBuf[4];
    }

    if (_expectedLen > 0 && _rxLen == _expectedLen) {
        _inFrame = false;
        uint8_t expectedCrc = calcChecksum(_rxBuf, _expectedLen - 1);  // includes 0xFC
        if (_rxBuf[_expectedLen - 1] == expectedCrc) {
            parsePacket(_rxBuf, _expectedLen);
        }
    }
}

void MitsubishiCN105::parsePacket(const uint8_t* frame, size_t totalLen) {
    if (totalLen < 6) return;
    uint8_t msgType = frame[1];
    uint8_t dataLen = frame[4];
    const uint8_t* data = &frame[5];

    _state.rxPackets++;
    _state.lastSyncMs = millis();
    pulseLed();

    // Connect ACK (0x7A) or Info Response (0x62)
    if (msgType == 0x7A) {
        bool wasConnected = _state.cn105Connected;
        _state.cn105Connected = true;
        _state.simulationMode = false;
        if (!wasConnected && _state.remoteTempActive) {
            sendRemoteTempPacket(true, _state.roomTempC);  // Re-apply BLE room temp after (re)connect
            _lastRemoteTempPushMs = millis();
        }
        return;
    }

    if (msgType == 0x62 && dataLen >= 10) {
        _state.cn105Connected = true;
        _state.simulationMode = false;
        uint8_t infoType = data[0];
        if (infoType == 0x02) {
            if (static_cast<int32_t>(millis() - _ignoreSettingsUntilMs) < 0) return;  // write in flight
            _state.power = (data[3] != 0x00);
            uint8_t mode = data[4];
            if (mode > 0x08) mode -= 0x08;  // Strip the i-See sensor flag some units set
            _state.mode = static_cast<AcMode>(mode);
            if (dataLen >= 12 && data[11] != 0x00) {
                _state.targetTempC = static_cast<float>(data[11] & 0x7F) * 0.5f;
            } else {
                _state.targetTempC = static_cast<float>(31 - data[5]);
            }
            _state.fan = static_cast<AcFan>(data[6]);
            _state.vane = static_cast<AcVane>(data[7]);
        } else if (infoType == 0x03) {
            float t = (dataLen >= 7 && data[6] != 0x00)
                          ? static_cast<float>(data[6] & 0x7F) * 0.5f
                          : static_cast<float>(data[3] + 10);
            _state.acInternalTempC = t;
            if (!_state.remoteTempActive) {
                _state.roomTempC = t;
            }
        } else if (infoType == 0x06) {
            _state.compressorFreqHz = data[3];
            _state.operating = (data[4] != 0x00);
        }
    }
}

void MitsubishiCN105::stepSimulator() {
    if (!_state.power) {
        _state.operating = false;
        _state.compressorFreqHz = 0;
        // Drift slowly toward 20.5C ambient
        if (!_state.remoteTempActive) {
            _state.roomTempC += (20.5f - _state.roomTempC) * 0.01f;
            _state.acInternalTempC = _state.roomTempC;
        }
        return;
    }

    float diff = _state.targetTempC - _state.roomTempC;
    if (_state.mode == AcMode::HEAT) {
        _state.operating = (diff > 0.15f);
        _state.compressorFreqHz = _state.operating ? static_cast<uint8_t>(constrain(28 + diff * 18.0f, 24.0f, 78.0f)) : 0;
        if (_state.operating && !_state.remoteTempActive) {
            _state.roomTempC += 0.04f;
        }
    } else if (_state.mode == AcMode::COOL || _state.mode == AcMode::DRY) {
        _state.operating = (diff < -0.15f);
        _state.compressorFreqHz = _state.operating ? static_cast<uint8_t>(constrain(28 + (-diff) * 18.0f, 24.0f, 78.0f)) : 0;
        if (_state.operating && !_state.remoteTempActive) {
            _state.roomTempC -= 0.04f;
        }
    } else if (_state.mode == AcMode::AUTO) {
        _state.operating = (fabsf(diff) > 0.25f);
        _state.compressorFreqHz = _state.operating ? 42 : 0;
        if (_state.operating && !_state.remoteTempActive) {
            _state.roomTempC += (diff > 0 ? 0.03f : -0.03f);
        }
    } else {
        _state.operating = false;
        _state.compressorFreqHz = 0;
    }
    _state.roomTempC = roundf(_state.roomTempC * 100.0f) * 0.01f;
    if (!_state.remoteTempActive) {
        _state.acInternalTempC = _state.roomTempC;
    }
}

const char* MitsubishiCN105::modeToStr(AcMode m) {
    switch (m) {
        case AcMode::HEAT: return "heat";
        case AcMode::DRY:  return "dry";
        case AcMode::COOL: return "cool";
        case AcMode::FAN:  return "fan_only";
        case AcMode::AUTO: return "auto";
        default:           return "heat";
    }
}

AcMode MitsubishiCN105::strToMode(const String& s) {
    String l = s;
    l.toLowerCase();
    if (l == "cool") return AcMode::COOL;
    if (l == "dry")  return AcMode::DRY;
    if (l == "fan" || l == "fan_only") return AcMode::FAN;
    if (l == "auto" || l == "heat_cool") return AcMode::AUTO;
    return AcMode::HEAT;
}

const char* MitsubishiCN105::fanToStr(AcFan f) {
    switch (f) {
        case AcFan::AUTO:   return "auto";
        case AcFan::QUIET:  return "quiet";
        case AcFan::LOW_1:  return "1";
        case AcFan::MED_2:  return "2";
        case AcFan::MED_3:  return "3";
        case AcFan::HIGH_4: return "4";
        default:            return "auto";
    }
}

AcFan MitsubishiCN105::strToFan(const String& s) {
    String l = s;
    l.toLowerCase();
    if (l == "quiet") return AcFan::QUIET;
    if (l == "1" || l == "low") return AcFan::LOW_1;
    if (l == "2" || l == "medium") return AcFan::MED_2;
    if (l == "3") return AcFan::MED_3;
    if (l == "4" || l == "high") return AcFan::HIGH_4;
    return AcFan::AUTO;
}

const char* MitsubishiCN105::vaneToStr(AcVane v) {
    switch (v) {
        case AcVane::AUTO:  return "auto";
        case AcVane::POS_1: return "1";
        case AcVane::POS_2: return "2";
        case AcVane::POS_3: return "3";
        case AcVane::POS_4: return "4";
        case AcVane::POS_5: return "5";
        case AcVane::SWING: return "swing";
        default:            return "auto";
    }
}

AcVane MitsubishiCN105::strToVane(const String& s) {
    String l = s;
    l.toLowerCase();
    if (l == "1") return AcVane::POS_1;
    if (l == "2") return AcVane::POS_2;
    if (l == "3") return AcVane::POS_3;
    if (l == "4") return AcVane::POS_4;
    if (l == "5") return AcVane::POS_5;
    if (l == "swing") return AcVane::SWING;
    return AcVane::AUTO;
}
