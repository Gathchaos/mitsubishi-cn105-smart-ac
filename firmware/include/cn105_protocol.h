#pragma once
#include <Arduino.h>

enum class AcMode : uint8_t {
    HEAT = 0x01,
    DRY  = 0x02,
    COOL = 0x03,
    FAN  = 0x07,
    AUTO = 0x08
};

enum class AcFan : uint8_t {
    AUTO  = 0x00,
    QUIET = 0x01,
    LOW_1 = 0x02,
    MED_2 = 0x03,
    MED_3 = 0x05,
    HIGH_4 = 0x06
};

enum class AcVane : uint8_t {
    AUTO  = 0x00,
    POS_1 = 0x01,
    POS_2 = 0x02,
    POS_3 = 0x03,
    POS_4 = 0x04,
    POS_5 = 0x05,
    SWING = 0x07
};

struct AcState {
    bool power = false;
    AcMode mode = AcMode::HEAT;
    float targetTempC = 22.0f;
    float roomTempC = 21.5f;
    float acInternalTempC = 21.5f;
    AcFan fan = AcFan::AUTO;
    AcVane vane = AcVane::AUTO;
    bool operating = false;          // Compressor actively delivering load
    uint8_t compressorFreqHz = 0;
    bool cn105Connected = false;     // True when live physical AC responds
    bool simulationMode = false;     // Bench testing mode when unplugged from AC
    bool remoteTempActive = false;   // True when feeding BLE sensor temp to AC
    String remoteTempSource = "wall_panel";
    uint32_t rxPackets = 0;
    uint32_t txPackets = 0;
    uint32_t lastSyncMs = 0;
};

struct AcControlCommand {
    bool hasPower = false;
    bool power = false;
    bool hasMode = false;
    AcMode mode = AcMode::HEAT;
    bool hasTargetTemp = false;
    float targetTempC = 22.0f;
    bool hasFan = false;
    AcFan fan = AcFan::AUTO;
    bool hasVane = false;
    AcVane vane = AcVane::AUTO;
};

class MitsubishiCN105 {
public:
    void begin(HardwareSerial& serial, int rxPin, int txPin, int actLedPin);
    void loop();

    const AcState& state() const { return _state; }
    void applyCommand(const AcControlCommand& cmd);

    // Feed wireless BLE room temperature override (or clear back to wall panel PAC-YT52CRA)
    void setRemoteRoomTemperature(float tempC, const String& sourceName);
    void clearRemoteRoomTemperature();

    void setSimulationMode(bool enabled);

    static const char* modeToStr(AcMode m);
    static AcMode strToMode(const String& s);
    static const char* fanToStr(AcFan f);
    static AcFan strToFan(const String& s);
    static const char* vaneToStr(AcVane v);
    static AcVane strToVane(const String& s);

private:
    HardwareSerial* _serial = nullptr;
    int _actLedPin = -1;
    AcState _state;

    uint8_t _rxBuf[64];
    size_t _rxLen = 0;
    bool _inFrame = false;
    size_t _expectedLen = 0;

    uint32_t _lastConnectAttemptMs = 0;
    uint32_t _lastPollMs = 0;
    uint32_t _lastRemoteTempPushMs = 0;
    uint32_t _lastSimStepMs = 0;
    uint32_t _ledOffAtMs = 0;
    uint8_t _pollIndex = 0;

    // Outgoing frame queue: the indoor unit drops frames that arrive back-to-back,
    // so every frame is spaced by kTxSpacingMs and sent from loop().
    static constexpr size_t kTxQueueLen = 8;
    static constexpr size_t kMaxFrame = 22;   // 5 header + 16 payload + 1 checksum
    static constexpr uint32_t kTxSpacingMs = 300;
    struct TxFrame { uint8_t len; uint8_t bytes[kMaxFrame]; };
    TxFrame _txQueue[kTxQueueLen];
    size_t _txHead = 0;
    size_t _txCount = 0;
    uint32_t _lastTxMs = 0;
    // After a write, ignore settings polls for a moment so stale replies don't undo the UI
    uint32_t _ignoreSettingsUntilMs = 0;

    static uint8_t calcChecksum(const uint8_t* bytes, size_t len);
    void sendPacket(uint8_t msgType, const uint8_t* payload, size_t payloadLen);
    void flushTxQueue(uint32_t now);
    void sendConnectPacket();
    void sendInfoRequest(uint8_t infoCode);
    void sendRemoteTempPacket(bool active, float tempC);
    void processIncomingByte(uint8_t b);
    void parsePacket(const uint8_t* frame, size_t totalLen);
    void stepSimulator();
    void pulseLed();
};
