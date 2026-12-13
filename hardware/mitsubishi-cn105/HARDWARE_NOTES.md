# Hardware Assembly, Cable & Bathroom Ceiling Installation Guide

## 1. Mitsubishi `CN105` Cable Wiring (`PAP-05V-S` ↔ PCB `J2`)

On the Mitsubishi indoor unit's main control PCB (inside the metal electrical cover on the side of the ducted unit), locate the 5-pin **`CN105`** connector (usually red or white `JST B05B-PASK` / `B5B-PA`, `2.00 mm` pitch).

| `CN105` Pin | Mitsubishi Signal | PCB `J2` Pin | Function on Our Custom PCB |
| :---: | :--- | :---: | :--- |
| **1** | `+12 V DC` | **1** | Powers `AP63203WU-7` 3.3 V buck (`F1` 500 mA PTC + `D3` TVS + `D1` Schottky) |
| **2** | `GND` | **2** | Common ground reference & solid top/bottom `GND` planes |
| **3** | `+5 V DC` | **3** | High-side logic reference (`< 1 mA`) for `10 kΩ` pull-ups `R3` & `R5` |
| **4** | `TX` (AC → MCU) | **4** | `Q1` (`BSS138`) 5 V → 3.3 V level shift into `ESP32-S3` `GPIO18` |
| **5** | `RX` (MCU → AC) | **5** | `Q2` (`BSS138`) 3.3 V → 5 V level shift from `ESP32-S3` `GPIO17` |

> **Important Cable Polarity Check:** Pre-made `JST-PA` (`PAP-05V-S`) to `JST-PH` (`PHR-5`) 5-pin 2.0 mm cables sometimes come wired `1-to-1` ("straight") or `1-to-5` ("mirrored"). Before plugging into the AC, hold both plugs side-by-side and confirm **Pin 1 (`12V`) on the `PAP-05V-S` end goes to Pin 1 (`12V` silkscreen mark) on `J2`**.

---

## 1B. V2 Room-Damper / Zoning Expansion Header (`J3`, 5-Pin JST-PH `2.00 mm`)

Reuses the exact same `B5B-PH-SM4-TB` (`C265085`) connector as `J2` ($0 extra JLCPCB feeder fee) so you can plug in a v2 motorized grille/damper driver daughterboard later without redesigning this PCB:

| `J3` Pin | Signal | ESP32-S3 GPIO | V2 Zoning / Sensor Uses |
| :---: | :--- | :---: | :--- |
| **1** | `+3.3 V` | — | Logic supply for RS-485 transceiver / I2C expander *(use separate 12 V supply for damper motors)* |
| **2** | `GND` | — | Common logic ground |
| **3** | `EXP_IO21` | `GPIO21` | I2C `SDA` / UART2 `TX` / RS-485 `DI` |
| **4** | `EXP_IO47` | `GPIO47` | I2C `SCL` / UART2 `RX` / RS-485 `RO` |
| **5** | `EXP_IO48` | `GPIO48` | RS-485 `DE/RE` direction / PWM / Interrupt |

---

## 2. Bathroom False-Ceiling Steam & Safety Checklist

1. **Flash on your desk first via USB-C (`J1`):**
   - Thanks to dual-Schottky power isolation (`D1` / `D2`), you can plug into your computer via USB-C safely with zero external power needed.
   - Verify the PWA dashboard and Wi-Fi connection before going near the ceiling.
2. **Apply Conformal Coating:**
   - Brush or spray **acrylic conformal coating** (e.g. Electrolube APL or MG Chemicals 419D) over both sides of the PCB, keeping **inside the USB-C port (`J1`), inside the `CN105` header (`J2`), and the tactical button plungers (`SW1`/`SW2`)** masked with a small piece of Kapton/painter's tape during spraying.
3. **Mount inside an IP65 Plastic Enclosure (`~70 × 50 × 27 mm`):**
   - Secure the PCB using the four `M2.5` corner mounting holes (`H1–H4`).
   - Pass the `CN105` cable through a rubber PG7 / M12 cable gland.
   - Leave the plastic IP65 box **outside** the AC's sheet-metal electrical cover (resting on top of the ducted unit or false-ceiling frame) so the sheet metal does not block Wi-Fi and BLE signals to the bedrooms.
4. **Breaker OFF Before Plugging Into `CN105`:**
   - Switch **OFF** the AC circuit breaker at your home electrical panel before plugging the `PAP-05V-S` connector into `CN105`. Live-plugging can blow the indoor unit's onboard picofuse.
   - Close the metal electrical cover, flip the AC breaker back **ON**, lift the bathroom ceiling tile back into place, and open `http://mitsubishi-ac.local`!
