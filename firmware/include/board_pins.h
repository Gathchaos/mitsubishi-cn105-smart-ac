#pragma once
#include <Arduino.h>

// =============================================================================
// Exact Pinout Matching hardware/mitsubishi-cn105/mitsubishi-cn105.kicad_sch
// MCU: U1 = ESP32-S3-WROOM-1-N8R2
// =============================================================================

// UART1 -> Q1/Q2 BSS138 5V <-> 3.3V Level Shifter -> J2 (Mitsubishi CN105)
static constexpr int PIN_CN105_TX   = 17;  // U1 Pin 10 (IO17) -> Q2 -> J2 Pin 5 (AC RX)
static constexpr int PIN_CN105_RX   = 18;  // U1 Pin 11 (IO18) <- Q1 <- J2 Pin 4 (AC TX)
static constexpr uint32_t CN105_BAUD = 2400;

// Native USB-C (J1 + U3 USBLC6-2SC6) is wired directly to IO19 (D-) and IO20 (D+)

// Status LEDs (Active HIGH via 2.2k current-limiting resistors R11, R12)
static constexpr int PIN_LED_WIFI   = 4;   // U1 Pin 4 (IO4) -> R11 -> D5 (Blue)
static constexpr int PIN_LED_CN105  = 5;   // U1 Pin 5 (IO5) -> R12 -> D6 (Amber)

// User / Boot Button (Active LOW with 10k pull-up R9 -> SW2)
static constexpr int PIN_BTN_BOOT   = 0;   // U1 Pin 27 (IO0)

// V2 Room-Damper / Zoning Expansion Header (J3: +3V3, GND, IO21, IO47, IO48)
// Supports RS-485 (TX/RX/DIR), I2C (SDA/SCL + INT), or UART2 daughterboards
static constexpr int PIN_EXP_SDA_TX = 21;  // U1 Pin 23 (IO21) -> J3 Pin 3
static constexpr int PIN_EXP_SCL_RX = 47;  // U1 Pin 24 (IO47) -> J3 Pin 4
static constexpr int PIN_EXP_DIR    = 48;  // U1 Pin 25 (IO48) -> J3 Pin 5

// Firmware metadata
static constexpr const char* FW_VERSION = "1.1.0";
static constexpr const char* MDNS_HOSTNAME = "mitsubishi-ac";
