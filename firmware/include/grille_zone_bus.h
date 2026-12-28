#pragma once
#include <Arduino.h>
#include <array>

// 6 Motorized Room Grilles matching house duct topology:
//   Right trunk: AC -> [1: R1] -> [2: LR (120R END)]
//   Left trunk:  AC -> [3: R4] -> [4: KT] -> [5: R3] -> [6: R2 (120R END)]
static constexpr size_t kZoneCount = 6;
static constexpr uint32_t kRs485Baud = 38400;

// Minimum total open percentage across the 6 grilles (out of 600% max) enforced in
// firmware so the Mitsubishi ducted blower never suffers excessive static pressure.
static constexpr int kMinSafeTotalOpenPct = 200;

struct GrilleZoneState {
    uint8_t id = 1;               // DIP switch ID 1..6
    const char* code = "R1";      // Short duct code
    const char* name = "Room 1";
    uint8_t requestedPct = 100;   // What the user requested (0..100%)
    uint8_t effectivePct = 100;   // After aerodynamic minimum-airflow guard (0..100%)
    uint8_t actualPct = 100;      // Reported back by the grille node (0..100%)
    bool online = false;          // True when RS-485 node answers polls
    bool moving = false;
    bool jammed = false;          // True if 0.10R shunt tripped over-current (>1.65A)
    uint16_t peakCurrentMa = 0;
    float supplyAirTempC = NAN;   // Optional DS18B20 vent temperature
    uint32_t lastSeenMs = 0;
};

class GrilleZoneBus {
public:
    void begin(HardwareSerial& serial, int rxPin, int txPin, int dirPin);
    void loop(bool acCompressorOrFanActive, bool simulationMode);

    const std::array<GrilleZoneState, kZoneCount>& zones() const { return _zones; }
    bool airflowGuardActive() const { return _airflowGuardActive; }

    // Set requested opening (0..100%) for zone id 1..6; recalculates bypass guard immediately
    bool setZoneRequestedPct(uint8_t zoneId, int pct);
    bool clearZoneJam(uint8_t zoneId);

    static uint8_t crc8(const uint8_t* data, size_t len);

private:
    HardwareSerial* _serial = nullptr;
    int _dirPin = -1;
    std::array<GrilleZoneState, kZoneCount> _zones;
    bool _airflowGuardActive = false;

    // Sequential 1-at-a-time movement & polling state machine
    uint8_t _pollIdx = 0;
    uint8_t _pendingReplyNode = 0;
    uint32_t _lastBusTxMs = 0;
    uint32_t _moveLockUntilMs = 0;   // Keeps 12V PSU budget to 1 active servo at a time
    uint8_t _clearJamMask = 0;

    uint8_t _rxBuf[16];
    size_t _rxLen = 0;

    void recomputeAirflowSafety();
    void sendFrame(uint8_t nodeId, uint8_t cmd, uint8_t argPct);
    void drainRx();
    void parseReply(const uint8_t* f);
};
