#pragma once
#include <Arduino.h>
#include <array>
#include <functional>

// 6 Motorized Room Grilles matching house duct topology:
//   Right trunk: AC -> [1: R1] -> [2: LR (120R END)]
//   Left trunk:  AC -> [3: R4] -> [4: KT] -> [5: R3] -> [6: R2 (120R END)]
static constexpr size_t kZoneCount = 6;
static constexpr uint32_t kRs485Baud = 38400;

// Sized for Mitsubishi MGPEZ-100VJA-C52 (PEAD-SM100JA 10 kW, 1440 m3/h LOW airflow,
// 4.0 kW min cooling / 2.8 kW min heating) WITHOUT a barometric bypass damper:
//   - Keep >= 300% total open (>= 50% of 6-grille capacity) at all times.
//   - Keep satisfied enabled rooms cracked at 20% instead of hard 0% to eliminate duct whistle.
static constexpr int kMinSafeTotalOpenPct  = 300;
static constexpr int kMinSatisfiedFloorPct = 20;

struct GrilleZoneState {
    uint8_t id = 1;               // DIP switch ID 1..6
    const char* code = "R1";      // Short duct code
    const char* name = "Room 1";

    // Auto Multi-Zone Thermostat settings (persisted in NVS)
    bool enabled = true;          // Room active in Auto Multi-Zone mode
    float targetTempC = 21.5f;    // Independent room setpoint (16.0..30.0 C)
    String sensorMac = "";        // Paired BLE thermometer MAC (empty = follow master/fallback)
    float roomTempC = NAN;        // Latest reading from paired BLE sensor
    bool demanding = false;       // Hysteresis latch state (true = calling for heat/cool)

    // Damper actuator state
    uint8_t requestedPct = 100;   // Desired opening before airflow guard (0..100%)
    uint8_t effectivePct = 100;   // After aerodynamic minimum-airflow guard (0..100%)
    uint8_t actualPct = 100;      // Reported back by the grille node (0..100%)
    bool online = false;          // True when RS-485 node answers polls
    bool moving = false;
    bool jammed = false;          // True if 0.10R shunt tripped over-current (>1.65A)
    uint16_t peakCurrentMa = 0;
    float supplyAirTempC = NAN;   // Optional DS18B20 vent temperature
    uint32_t lastSeenMs = 0;
};

struct AutoZoneDemandSummary {
    bool active = false;          // True when autoZoningEnabled && at least one zone has a sensor
    bool anyDemand = false;       // True when >= 1 enabled zone is calling for heat/cool
    uint8_t demandingZones = 0;
    float maxErrorC = 0.0f;       // Largest positive (target - room) in Heat or (room - target) in Cool
    float leadRoomTempC = NAN;    // Temperature of the hungriest room
    float leadTargetTempC = 22.0f;
};

class GrilleZoneBus {
public:
    void begin(HardwareSerial& serial, int rxPin, int txPin, int dirPin);
    void loop(bool acCompressorOrFanActive, bool simulationMode);

    const std::array<GrilleZoneState, kZoneCount>& zones() const { return _zones; }
    bool airflowGuardActive() const { return _airflowGuardActive; }
    int  totalEffectiveOpenPct() const;
    bool autoZoningEnabled() const { return _autoZoningEnabled; }
    float hysteresisC() const { return _hysteresisC; }

    void setAutoZoning(bool enabled, float hysteresisC = -1.0f);
    bool setZoneRequestedPct(uint8_t zoneId, int pct);
    bool setZoneConfig(uint8_t zoneId, bool hasEnabled, bool enabled,
                       bool hasTarget, float targetTempC,
                       bool hasSensorMac, const String& sensorMac);
    bool clearZoneJam(uint8_t zoneId);

    // Evaluates proportional + hysteresis opening for all 6 zones and returns master AC demand.
    // sensorLookup(mac, outTempC) returns true if a fresh (<5 min) BLE reading exists.
    AutoZoneDemandSummary evaluateAutoZoning(
        bool acPower, bool isCooling,
        const std::function<bool(const String&, float&)>& sensorLookup);

    static uint8_t crc8(const uint8_t* data, size_t len);

private:
    HardwareSerial* _serial = nullptr;
    int _dirPin = -1;
    std::array<GrilleZoneState, kZoneCount> _zones;
    bool _airflowGuardActive = false;
    bool _autoZoningEnabled = false;
    float _hysteresisC = 0.4f;

    // Sequential 1-at-a-time movement & polling state machine
    uint8_t _pollIdx = 0;
    uint8_t _pendingReplyNode = 0;
    uint32_t _lastBusTxMs = 0;
    uint32_t _moveLockUntilMs = 0;   // Keeps 12V PSU budget to 1 active servo at a time
    uint8_t _clearJamMask = 0;

    uint8_t _rxBuf[16];
    size_t _rxLen = 0;

    void loadConfigFromNvs();
    void saveConfigToNvs();
    void recomputeAirflowSafety();
    void sendFrame(uint8_t nodeId, uint8_t cmd, uint8_t argPct);
    void drainRx();
    void parseReply(const uint8_t* f);
};
