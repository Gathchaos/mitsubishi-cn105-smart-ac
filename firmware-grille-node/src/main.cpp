#include <Arduino.h>
#include <esp_task_wdt.h>

// =============================================================================
// Exact Pinout Matching hardware/mitsubishi-grille-node/mitsubishi-grille-node.kicad_sch
// MCU: Seeed Studio XIAO ESP32C3 (1 single binary for all 6 rooms via DIP switch SW1!)
// =============================================================================
static constexpr int PIN_VENT_1WIRE   = 2;   // XIAO D0 (GPIO2, 10k pull-up R14 -> HIGH at boot)
static constexpr int PIN_SERVO_ISENSE = 3;   // XIAO D1 (GPIO3 / ADC1_CH3 <- 0.10R 1W shunt R6)
static constexpr int PIN_SERVO_PWM    = 4;   // XIAO D2 (GPIO4 -> J5 Pin 1, 10k pull-down R5)
static constexpr int PIN_RS485_DIR    = 5;   // XIAO D3 (GPIO5 -> SP3485 DE/~RE, 10k pull-down R9)
static constexpr int PIN_DIP_ID0      = 6;   // XIAO D4 (GPIO6 <- SW1 Pos 1, 10k pull-up R10)
static constexpr int PIN_DIP_ID1      = 7;   // XIAO D5 (GPIO7 <- SW1 Pos 2, 10k pull-up R11)
static constexpr int PIN_DIP_ID2      = 8;   // XIAO D8 (GPIO8 <- SW1 Pos 3, 10k pull-up R12)
static constexpr int PIN_BTN_TEST     = 9;   // XIAO D9 (GPIO9 <- SW2 Ladder TEST button: 0->50->100%)
static constexpr int PIN_SERVO_PWR_EN = 10;  // XIAO D10 (GPIO10 -> Q1 2N7002 -> Q2 AO3401A high-side +5V)
static constexpr int PIN_RS485_RX     = 20;  // XIAO D7 (GPIO20 <- SP3485 RO, 10k pull-up R8)
static constexpr int PIN_RS485_TX     = 21;  // XIAO D6 (GPIO21 -> SP3485 DI)

// DS3218 20 kg-cm Servo Calibration & Jam Protection
static constexpr uint32_t kRs485Baud      = 38400;
static constexpr uint32_t kServoFreqHz    = 50;      // 20 ms period
static constexpr uint8_t  kServoResBits   = 14;      // 16384 ticks / 20000 us
static constexpr int      kServoMinUs     = 600;     // 0% Closed (tune after 3D bracket fit)
static constexpr int      kServoMaxUs     = 2400;    // 100% Open
static constexpr uint16_t kJamThresholdMa = 1650;    // 1.65 A across 0.10 ohm = 165 mV
static constexpr uint32_t kJamHoldMs      = 220;     // Must exceed threshold continuously for 220 ms
static constexpr uint32_t kSettleHoldMs   = 260;     // Hold final position 260 ms, then cut to 0 mA!

// RS-485 Frame Constants
static constexpr uint8_t kSync0        = 0xA5;
static constexpr uint8_t kSync1        = 0x5A;
static constexpr uint8_t CMD_STATUS    = 0x01;
static constexpr uint8_t CMD_MOVE      = 0x02;
static constexpr uint8_t CMD_CLEAR_JAM = 0x03;
static constexpr uint8_t RSP_STATUS    = 0x81;

static uint8_t  g_nodeId       = 1;
static float    g_currentPct   = 100.0f;
static uint8_t  g_targetPct    = 100;
static bool     g_servoPowered = false;
static bool     g_moving       = false;
static bool     g_jammed       = false;
static uint16_t g_peakMa       = 0;

static uint32_t g_lastStepMs   = 0;
static uint32_t g_reachedAtMs  = 0;
static uint32_t g_overCurrSinceMs = 0;
static bool     g_seenMasterBus   = false;
static uint32_t g_lastMasterRxMs  = 0;
static constexpr uint32_t kMasterFailSafeMs = 90000UL;  // Open to 100% if RS-485 master silent >90s

static uint8_t  g_rxBuf[16];
static size_t   g_rxLen = 0;

static uint8_t crc8(const uint8_t* data, size_t len) {
    uint8_t crc = 0x00;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8; ++b) {
            crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x07) : static_cast<uint8_t>(crc << 1);
        }
    }
    return crc;
}

static uint8_t readDipNodeId() {
    // Active-LOW DIP switches: ON = 1, OFF = 0 -> Room ID 1..6 (defaults to 1 if all OFF)
    uint8_t b0 = (digitalRead(PIN_DIP_ID0) == LOW) ? 1 : 0;
    uint8_t b1 = (digitalRead(PIN_DIP_ID1) == LOW) ? 1 : 0;
    uint8_t b2 = (digitalRead(PIN_DIP_ID2) == LOW) ? 1 : 0;
    uint8_t raw = static_cast<uint8_t>(b0 | (b1 << 1) | (b2 << 2));
    return (raw >= 1 && raw <= 6) ? raw : 1;
}

static void writeServoPct(float pct) {
    float clamped = constrain(pct, 0.0f, 100.0f);
    int pulseUs = static_cast<int>(lroundf(kServoMinUs + (kServoMaxUs - kServoMinUs) * (clamped / 100.0f)));
    uint32_t duty = static_cast<uint32_t>((pulseUs * ((1UL << kServoResBits) - 1UL)) / 20000UL);
    ledcWrite(PIN_SERVO_PWM, duty);
}

static void powerOnServo() {
    if (!g_servoPowered) {
        ledcAttach(PIN_SERVO_PWM, kServoFreqHz, kServoResBits);
        writeServoPct(g_currentPct);
        digitalWrite(PIN_SERVO_PWR_EN, HIGH);  // Turn ON AO3401A high-side +5V rail
        g_servoPowered = true;
    }
}

// Zero-power, zero-buzz night mode: disconnect BOTH +5V (AO3401A) and drive PWM LOW!
static void powerOffServo() {
    digitalWrite(PIN_SERVO_PWR_EN, LOW);
    if (g_servoPowered) {
        ledcDetach(PIN_SERVO_PWM);
    }
    pinMode(PIN_SERVO_PWM, OUTPUT);
    digitalWrite(PIN_SERVO_PWM, LOW);
    g_servoPowered = false;
    g_moving = false;
    g_overCurrSinceMs = 0;
}

static void commandMoveTo(uint8_t pct) {
    if (g_jammed) return;
    g_targetPct = constrain(pct, 0, 100);
    g_peakMa = 0;
    g_reachedAtMs = 0;
    g_overCurrSinceMs = 0;
    g_moving = true;
    g_lastStepMs = millis();
    powerOnServo();
}

static uint16_t readServoCurrentMa() {
    // 4x oversampled hardware-calibrated millivolt read across R6 = 0.10 ohm -> 1 mV = 10 mA
    uint32_t mvSum = 0;
    for (int i = 0; i < 4; ++i) {
        mvSum += analogReadMilliVolts(PIN_SERVO_ISENSE);
    }
    uint32_t mv = mvSum / 4;
    return static_cast<uint16_t>(min<uint32_t>(5000UL, mv * 10UL));
}

static void servoStepLoop() {
    if (!g_servoPowered) return;
    uint32_t now = millis();
    if (now - g_lastStepMs < 15) return;
    float dtSec = (now - g_lastStepMs) * 0.001f;
    g_lastStepMs = now;

    // 1. Live Jam Current Monitoring
    uint16_t ma = readServoCurrentMa();
    if (ma > g_peakMa) g_peakMa = ma;

    if (ma >= kJamThresholdMa) {
        if (g_overCurrSinceMs == 0) g_overCurrSinceMs = now;
        else if (now - g_overCurrSinceMs >= kJamHoldMs) {
            // Mechanical jam detected! Relieve gear tooth load by backing off 6% then cut power.
            float dir = (static_cast<float>(g_targetPct) >= g_currentPct) ? -1.0f : 1.0f;
            g_currentPct = constrain(g_currentPct + dir * 6.0f, 0.0f, 100.0f);
            writeServoPct(g_currentPct);
            delay(160);
            powerOffServo();
            g_jammed = true;
            return;
        }
    } else {
        g_overCurrSinceMs = 0;
    }

    // 2. Smooth Constant-Speed Ramp (~90% per second -> full stroke in ~1.1s without gear slam)
    float diff = static_cast<float>(g_targetPct) - g_currentPct;
    float maxStep = 90.0f * dtSec;
    if (fabsf(diff) <= maxStep) {
        g_currentPct = static_cast<float>(g_targetPct);
        writeServoPct(g_currentPct);
        if (g_reachedAtMs == 0) g_reachedAtMs = now;
        else if (now - g_reachedAtMs >= kSettleHoldMs) {
            powerOffServo();  // Reached target cleanly -> 0.0 mA standby!
        }
    } else {
        g_currentPct += (diff > 0.0f ? maxStep : -maxStep);
        writeServoPct(g_currentPct);
    }
}

static void sendStatusReply() {
    delayMicroseconds(1800);  // Wait ~1.8 ms so Master SP3485 cleanly switches to RX
    uint8_t flags = (g_moving ? 0x01 : 0x00) | (g_jammed ? 0x02 : 0x00);
    uint8_t frame[10] = {
        kSync0, kSync1, g_nodeId, RSP_STATUS,
        static_cast<uint8_t>(lroundf(g_currentPct)),
        g_targetPct, flags,
        static_cast<uint8_t>(min<uint16_t>(255, g_peakMa / 20)),
        0xFF,  // Optional DS18B20 supply-air temp (0xFF = not fitted)
        0x00
    };
    frame[9] = crc8(frame, 9);

    digitalWrite(PIN_RS485_DIR, HIGH);
    delayMicroseconds(60);
    Serial1.write(frame, sizeof(frame));
    Serial1.flush();
    delayMicroseconds(80);
    digitalWrite(PIN_RS485_DIR, LOW);
}

static void pollRs485Bus() {
    while (Serial1.available() > 0) {
        uint8_t b = static_cast<uint8_t>(Serial1.read());
        if (g_rxLen == 0) {
            if (b == kSync0) g_rxBuf[g_rxLen++] = b;
        } else if (g_rxLen == 1) {
            if (b == kSync1) g_rxBuf[g_rxLen++] = b;
            else g_rxLen = (b == kSync0) ? 1 : 0;
        } else {
            g_rxBuf[g_rxLen++] = b;
            if (g_rxLen == 8) {
                if (g_rxBuf[7] == crc8(g_rxBuf, 7)) {
                    g_seenMasterBus = true;
                    g_lastMasterRxMs = millis();
                    g_nodeId = readDipNodeId();
                    if (g_rxBuf[2] == g_nodeId) {
                        uint8_t cmd = g_rxBuf[3];
                        uint8_t arg = g_rxBuf[4];
                        if (cmd == CMD_CLEAR_JAM) {
                            g_jammed = false;
                            commandMoveTo(arg);
                        } else if (cmd == CMD_MOVE) {
                            commandMoveTo(arg);
                        }
                        sendStatusReply();
                    }
                }
                g_rxLen = 0;
            }
        }
    }
}

void setup() {
    Serial.begin(115200);

    pinMode(PIN_SERVO_PWR_EN, OUTPUT);
    digitalWrite(PIN_SERVO_PWR_EN, LOW);
    pinMode(PIN_SERVO_PWM, OUTPUT);
    digitalWrite(PIN_SERVO_PWM, LOW);

    pinMode(PIN_DIP_ID0, INPUT_PULLUP);
    pinMode(PIN_DIP_ID1, INPUT_PULLUP);
    pinMode(PIN_DIP_ID2, INPUT_PULLUP);
    pinMode(PIN_BTN_TEST, INPUT_PULLUP);
    analogSetPinAttenuation(PIN_SERVO_ISENSE, ADC_0db);  // High-precision 0..800 mV range

    pinMode(PIN_RS485_DIR, OUTPUT);
    digitalWrite(PIN_RS485_DIR, LOW);
    Serial1.begin(kRs485Baud, SERIAL_8N1, PIN_RS485_RX, PIN_RS485_TX);

    g_nodeId = readDipNodeId();

    // Hardware Task Watchdog (8s): if the ESP32-C3 itself ever hangs, silicon reboots it
    // cleanly back to default 100% open state.
    esp_task_wdt_config_t wdtCfg = {
        .timeout_ms = 8000,
        .idle_core_mask = 0,
        .trigger_panic = true,
    };
    esp_task_wdt_reconfigure(&wdtCfg);
    esp_task_wdt_add(nullptr);
}

void loop() {
    esp_task_wdt_reset();
    pollRs485Bus();
    servoStepLoop();

    // Loss-of-Master RS-485 Fail-Safe: if the ceiling master stops talking for > 90 s,
    // automatically drive the grille to 100% open so the 10 kW PEAD-SM100JA is never choked.
    if (g_seenMasterBus && !g_jammed && g_targetPct < 100 &&
        (millis() - g_lastMasterRxMs) > kMasterFailSafeMs) {
        commandMoveTo(100);
    }

    // Physical Ladder TEST Button (SW2): cycles 0% -> 50% -> 100% on site!
    static bool s_wasPressed = false;
    static uint32_t s_pressAt = 0;
    static uint8_t s_testStep = 0;
    bool pressed = (digitalRead(PIN_BTN_TEST) == LOW);
    if (pressed && !s_wasPressed) {
        s_wasPressed = true;
        s_pressAt = millis();
    } else if (!pressed && s_wasPressed) {
        s_wasPressed = false;
        if (millis() - s_pressAt >= 50) {
            g_jammed = false;
            static const uint8_t kCycle[3] = {0, 50, 100};
            commandMoveTo(kCycle[s_testStep % 3]);
            s_testStep++;
        }
    }
}
