# SuperB Pin Truth — Raw Extraction

- **Date:** 2026-10-05
- **Method:** Fresh extraction from primary sources only. No prior truth specs, YAML files, or agent reports were consulted.
- **Board scope:** Production SuperB = SCH-01012 R0 / PCB-01012 R0 ("SuperB ESP32 Breakout", 12/27/17) with ESP-WROOM-32D module. SCH-01002 (discrete-ESP32 prototype, 12/15/16) is superseded; noted only where relevant.
- **Evidence labels:** `VERIFIED` = seen in a primary source cited in Evidence_Source. `UNVERIFIED` = not confirmed in any primary source — never guessed.

## Primary sources

| ID | Source | Location |
|----|--------|----------|
| DS-WROOM | Espressif ESP32-WROOM-32D & ESP32-WROOM-32U Datasheet v2.8 | `~/workspace/user/files/datasheets_j1850/Sources/esp32-wroom-32d_esp32-wroom-32u_datasheet_en.pdf` |
| SCH-SB | SuperB schematic SCH-01012 R0 (single sheet) | `~/workspace/user/files/Documentation_8_06ku/SuperB-Hardware/SCH-01012-R0-Schematic.pdf` |
| DOC-SB | Macchina SuperB product documentation (PDF export of docs.macchina.cc) | `~/workspace/user/files/Documentation_8_06ku/SuperB-Hardware/Super B.pdf` |
| SCH-M2P | M2 Processor Board schematic SCH-01005 R3, Sheet 6 (Bee socket, M2 side) | `~/workspace/user/files/datasheets_j1850/Sources/SCH-01005 R3 Processor Board Schematic.pdf` |
| VAR-M2 | Macchina arduino-boards-sam, M2 variant (variant.h / variant.cpp) | `~/workspace/user/files/datasheets_j1850/Sources/arduino-boards-sam-master/sam/variants/m2/` |
| DOC-AT | Espressif ESP32 AT Instruction Set / firmware doc | `~/workspace/user/files/datasheets_j1850/Sources/esp-at-en-latest-esp32.pdf` |

---

## 1. WROOM-32D module pin table

Module symbol on SCH-SB is drawn as "ESP-WROOM-32"; DOC-SB confirms the fitted module is ESP32-WROOM-32D. Pin names below are DS-WROOM Table 3, cross-checked against the SCH-SB module symbol (labels match 1:1).

| WROOM32D_Module_Pin | ESP32_GPIO | SuperB_Board_Net | Function | Evidence_Source |
|---|---|---|---|---|
| 1 | — | GND | Ground (GND1) | VERIFIED — DS-WROOM Table 3; SCH-SB M1-1 → GND |
| 2 | — | 3V3 | Power in, via FB1 (50R ferrite) + C2 10uF / C3 0.1uF from XBee pin 1 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 3 | — | EN | Module enable, active high. R2 10K pullup to 3.3V, C1/C4 0.1uF on SuperB. → XBee pin 5 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 4 | GPIO36 | SENSOR_VP (SVP) | ADC1_CH0, RTC_GPIO0. Test point T1 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 5 | GPIO39 | SENSOR_VN (SVN) | ADC1_CH3, RTC_GPIO3. Test point T2 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 6 | GPIO34 | IO34 (I34) | Input-only. ADC1_CH6. Test point T3 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 7 | GPIO35 | IO35 (I35) | Input-only. ADC1_CH7. Test point T4 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 8 | GPIO32 | IO32 | → XBee pin 20 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 9 | GPIO33 | IO33 | → XBee pin 19 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 10 | GPIO25 | IO25 | DAC_1. → XBee pin 16 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 11 | GPIO26 | IO26 | DAC_2. → XBee pin 15. ALSO drives D1 LED via R1 68Ω to GND (active-high) | VERIFIED — DS-WROOM Table 3; SCH-SB (R1/D1); DOC-SB blink example uses pin 26 |
| 12 | GPIO27 | IO27 | → XBee pin 14 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 13 | GPIO14 | IO14 / MTMS | JTAG MTMS. → XBee pin 13 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 14 | GPIO12 | IO12 / MTDI | JTAG MTDI. Strapping (VDD_SDIO select). Test point T5 ONLY — not on XBee socket | VERIFIED — DS-WROOM Table 3 + §3.2; SCH-SB |
| 15 | — | GND | Ground (GND2) | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 16 | GPIO13 | IO13 / MTCK | JTAG MTCK. → XBee pin 8 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 17 | GPIO9 | SHD/SD2 | SPI flash HOLD — internal to module, NOT for other uses | VERIFIED — DS-WROOM Table 3 note 2 |
| 18 | GPIO10 | SWP/SD3 | SPI flash WP — internal to module, NOT for other uses | VERIFIED — DS-WROOM Table 3 note 2 |
| 19 | GPIO11 | SCS/CMD | SPI flash CS — internal to module, NOT for other uses | VERIFIED — DS-WROOM Table 3 note 2 |
| 20 | GPIO6 | SCK/CLK | SPI flash CLK — internal to module, NOT for other uses | VERIFIED — DS-WROOM Table 3 note 2 |
| 21 | GPIO7 | SDO/SD0 | SPI flash data — internal to module, NOT for other uses | VERIFIED — DS-WROOM Table 3 note 2 |
| 22 | GPIO8 | SDI/SD1 | SPI flash data — internal to module, NOT for other uses | VERIFIED — DS-WROOM Table 3 note 2 |
| 23 | GPIO15 | IO15 / MTDO | JTAG MTDO. Strapping (U0TXD printing). → XBee pin 9 | VERIFIED — DS-WROOM Table 3 + Table 4; SCH-SB |
| 24 | GPIO2 | IO2 | Strapping (boot mode). → XBee pin 17 | VERIFIED — DS-WROOM Table 3 + Table 4; SCH-SB |
| 25 | GPIO0 | IO0 | Boot-mode strapping. R3 10K pullup to 3.3V on SuperB. → XBee pin 7 | VERIFIED — DS-WROOM Table 3 + Table 4; SCH-SB |
| 26 | GPIO4 | IO4 | Test point T6 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 27 | GPIO16 | IO16 | U2RXD. Test point T7 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 28 | GPIO17 | IO17 | U2TXD. Test point T8 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 29 | GPIO5 | IO5 | Strapping (SDIO timing). Test point T9 | VERIFIED — DS-WROOM Table 3 + Table 4; SCH-SB |
| 30 | GPIO18 | IO18 | → XBee pin 18 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 31 | GPIO19 | IO19 | U0CTS. → XBee pin 4 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 32 | — | NC | No connect | VERIFIED — DS-WROOM Table 3 |
| 33 | GPIO21 | IO21 | → XBee pin 6 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 34 | GPIO3 | RXD0 | UART0 RX. → XBee pin 3 (net RXD) | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 35 | GPIO1 | TXD0 | UART0 TX. → XBee pin 2 (net TXD) | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 36 | GPIO22 | IO22 | U0RTS. → XBee pin 12 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 37 | GPIO23 | IO23 | → XBee pin 11 | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 38 | — | GND | Ground (GND3) | VERIFIED — DS-WROOM Table 3; SCH-SB |
| 39 | — | P_GND | Ground pad on SCH-SB module symbol — NOT in DS-WROOM Table 3 (38-pin module) | VERIFIED (schematic symbol only) — SCH-SB |

---

## 2. Bee / XBee socket mapping (SuperB ↔ M2)

SuperB JM1/JM2 (SCH-SB, visually confirmed from rendered schematic) mated to M2 J4/J5 (SCH-M2P Sheet 6, visually confirmed from rendered schematic). M2 SAM3X pins from VAR-M2.

| XBee Pin | SuperB Net (SCH-SB) | ESP32 GPIO / Mod Pin | M2 Net (SCH-M2P) | M2 SAM3X (VAR-M2) | Notes |
|---|---|---|---|---|---|
| 1 | +3.3V | — (module 3V3 via FB1) | +3.3V | — | Power INTO SuperB from M2. VERIFIED — SCH-SB, SCH-M2P |
| 2 | TXD | GPIO1 / mod 35 (TXD0) | XB_UART RX | PA8 = URXD0 | SuperB TX → M2 RX. VERIFIED |
| 3 | RXD | GPIO3 / mod 34 (RXD0) | XB_UART TX | PA9 = UTXD0 | M2 TX → SuperB RX. Crossover VERIFIED |
| 4 | IO19 | GPIO19 / mod 31 | SPI0 MISO (via R20 0Ω) | — | M2 also offers SPI0 MISO here. VERIFIED |
| 5 | EN | mod 3 | XB_nRST | PC11 (Arduino pin 4, XBEE_RST) | M2 reset control of ESP32. VERIFIED |
| 6 | IO21 | GPIO21 / mod 33 | XB_RSSI_PWM | PB3 (XBEE_PWM) | VERIFIED |
| 7 | IO0 | GPIO0 / mod 25 | **NC (no connection)** | — | ⚠ DISCREPANCY — see GAPS §6. VERIFIED both sides |
| 8 | MTCK | GPIO13 / mod 16 | XB_MULT4 | PD6 (Arduino pin 11, XBEE_MULT4) | ⚠ DOC-SB Button2→XBEE_MULT4 lands on MTCK, NOT IO0. VERIFIED |
| 9 | MTDO | GPIO15 / mod 23 | XB_MULT5 | PD9 (XBEE_MULT5) | VERIFIED |
| 10 | GND | — | DGND | — | VERIFIED — SCH-SB, SCH-M2P |
| 11 | IO23 | GPIO23 / mod 37 | XB_STAT (+ SPI0 MOSI via R40 0Ω, shared) | PC13 (XBEE_STAT) | Sharing detail UNVERIFIED — render partially obscured; both nets present on pin 11/12 region |
| 12 | IO22 | GPIO22 / mod 36 | XB_nCTS | PB26 (XBEE_CTS, M2 output) | Pin order vs 11 UNVERIFIED — see GAPS |
| 13 | MTMS | GPIO14 / mod 13 | XB_Vref | PC14 (XBEE_VREF, M2 output) | ⚠ M2 VREF net shared with JTAG MTMS. VERIFIED |
| 14 | IO27 | GPIO27 / mod 12 | NC | — | VERIFIED — SCH-SB, SCH-M2P |
| 15 | IO26 | GPIO26 / mod 11 | XB_MULT2 | PC15 (XBEE_MULT2) | LED D1 also on IO26 (SuperB side). VERIFIED |
| 16 | IO25 | GPIO25 / mod 10 | XB_nRTS | PB25 (XBEE_RTS) | VERIFIED |
| 17 | IO2 | GPIO2 / mod 24 | SPI0 nCS0 | — | GPIO2 is a boot strapping pin — strapping vs CS0 conflict note. VERIFIED |
| 18 | IO18 | GPIO18 / mod 30 | SPI0 CLK (via R16 0Ω) | — | VERIFIED |
| 19 | IO33 | GPIO33 / mod 9 | XB_MULT3 | PC17 (XBEE_MULT3) | VERIFIED |
| 20 | IO32 | GPIO32 / mod 8 | XB_MULT6 | PA7 (XBEE_MULT6) | VERIFIED |

Note: the M2 Bee socket deviates from the standard XBee pinout (e.g. pin 4 = SPI0 MISO instead of DIO12, pin 7 = NC, pin 8 = XB_MULT4). This is Macchina's own "Bee" pinout — VERIFIED from SCH-M2P.

### UART link (115200 baud)

- **ESP32 side:** UART0. TXD0 = GPIO1 (module pin 35) → XBee pin 2; RXD0 = GPIO3 (module pin 34) → XBee pin 3. VERIFIED — DS-WROOM Table 3; SCH-SB.
- **M2 side:** SAM3X UART0. PA9 (UTXD0) → XB_UART TX → XBee pin 3; PA8 (URXD0) ← XB_UART RX ← XBee pin 2. M2 Arduino `Serial` = this UART (VAR-M2 variant.h: `extern UARTClass Serial; // XBEE_RX, XBEE_TX`; variant.cpp maps Arduino pins 0/1 to PA8/PA9). VERIFIED.
- **Crossover:** PA9 → Bee pin 3 → SuperB RXD0; SuperB TXD0 → Bee pin 2 → PA8. Straight-through at the socket, crossed between the two UARTs. VERIFIED.
- **Baud:** DOC-AT states ESP32 AT firmware uses 115200 baud on both UART0 and UART1 by default. DOC-SB flashing/serial-monitor steps use 115200. VERIFIED — DOC-AT (~line 893-894), DOC-SB.
- **AT firmware UART note:** DOC-AT default = UART0 for download/log, UART1 for AT commands. DOC-SB says SuperB ships "preloaded with AT Command code, allowing you to communicate with ESP32 over UART". Only UART0 is routed to the Bee socket. Which UART the preloaded Macchina AT build actually listens on for AT commands = UNVERIFIED (see GAPS).

---

## 3. USB, power, boot-strap pins, flashing

- **USB:** SuperB has NO USB connector and NO on-board USB-serial. UNVERIFIED would be claiming otherwise — the SCH-SB single sheet shows none. Programming is via the XBee UART (TXD/RXD) plus EN/IO0. VERIFIED — SCH-SB.
- **Power in:** +3.3V on XBee pin 1 → FB1 ferrite (50R) → module 3V3 (pin 2), with C2 10uF + C3 0.1uF. Module operating voltage 3.0–3.6V per DS-WROOM (§Features). VERIFIED.
- **EN (reset):** Module pin 3. R2 10K pullup to 3.3V + C1/C4 0.1uF on SuperB. Routed to XBee pin 5. Driven by M2 XB_nRST (PC11). Active high; pull low to reset. VERIFIED — SCH-SB, SCH-M2P, VAR-M2.
- **IO0 (boot):** Module pin 25. R3 10K pullup to 3.3V on SuperB. Routed to XBee pin 7. Boot-mode strapping pin (low at reset = download boot). VERIFIED — DS-WROOM Table 4; SCH-SB.
- **Other strapping defaults (DS-WROOM Table 4, internal weak pull resistors at reset):** GPIO0 pull-up (1), GPIO2 pull-down (0), MTDI/GPIO12 pull-down (0), MTDO/GPIO15 pull-up (1), GPIO5 pull-up (1). VERIFIED — DS-WROOM.
- **Flashing via USB adapter (DOC-SB procedure):** XBee USB adapter board with "VREF and DIO11 bridged on the rear" (XBee pin 14 = VREF, pin 7 = DIO11 = IO0 on SuperB); adapter RESET button → EN (XBee pin 5), BOOT button → IO0 (XBee pin 7). Standard ESP32 download sequence: hold BOOT, press/release RESET, release BOOT. VERIFIED as doc-stated procedure — DOC-SB.
- **Flashing via M2 (DOC-SB procedure):** Passthrough sketch on M2; Button1 → DS2 + XBEE_RST (→ XBee pin 5 → SuperB EN) LOW; Button2 → DS3 + XBEE_MULT4 (→ XBee pin 8 → SuperB **MTCK/GPIO13**, NOT IO0). ⚠ Per the schematics, the M2 cannot pull SuperB IO0 low through the Bee socket (M2 XBee pin 7 = NC). Whether M2-based flashing into download mode actually works = UNVERIFIED — flagged as a schematic-vs-doc discrepancy (see GAPS §6).
- **JTAG:** MTCK (GPIO13) → XBee pin 8; MTDO (GPIO15) → XBee pin 9; MTMS (GPIO14) → XBee pin 13; MTDI (GPIO12) → test point T5 ONLY (not on socket). So 3 of 4 JTAG signals reach the socket; TDI requires the TP. VERIFIED — SCH-SB.

---

## 4. WiFi / Bluetooth / antenna

- SoC: ESP32-D0WD, dual-core Xtensa LX6 up to 240 MHz. Wi-Fi 802.11 b/g/n + Bluetooth Classic and BLE. VERIFIED — DS-WROOM; DOC-SB ("Wi-Fi (802.11 b/g/n)", "Bluetooth (Classic and BLE)").
- **Antenna (SuperB / WROOM-32D):** PCB trace antenna integrated in the module. VERIFIED — DS-WROOM ("ESP32-WROOM-32D comes with a PCB antenna"); DOC-SB ("uses the ESP32-WROOM-32D module, and the antenna is built into the device").
- **SuperBx variant:** Uses ESP32-WROOM-32U + U.FL connector for external antenna (user supplies antenna). VERIFIED — DOC-SB. (No SuperBx schematic in the source set.)
- DOC-SB orientation note: plug SuperB into M2 with antenna trace/U.FL toward the USB port. VERIFIED — DOC-SB.

---

## 5. Programmable LED

- D1 (LED) with R1 68Ω to GND, driven by **IO26 = GPIO26** (module pin 11), active-high. VERIFIED — SCH-SB (R1/D1 branch off the IO26 wire, visually confirmed from rendered schematic).
- Cross-check: DOC-SB blink example instructs `pinMode(26, OUTPUT)` / `digitalWrite(26, ...)` as the LED pin. VERIFIED — DOC-SB. (Both sources agree on GPIO26.)

## Test points (SCH-SB, VERIFIED)

T1 = SENSOR_VP (GPIO36), T2 = SENSOR_VN (GPIO39), T3 = IO34, T4 = IO35, T5 = MTDI (GPIO12), T6 = IO4, T7 = IO16, T8 = IO17, T9 = IO5. All are red SMD test points per SCH-01002-era convention; on SCH-SB they are drawn as TP circles.

---

## 6. GAPS — UNVERIFIED, never guessed

1. **M2 Bee socket J5 pins 11/12 exact assignment.** XB_STAT, XB_nCTS, and SPI0 MOSI (via R40 0Ω) all land in the pin-11/12 region; the render was partially obscured at the junction. Which net is on 11 vs 12, and which pin R40 joins, is UNVERIFIED. (All other 18 socket pins visually confirmed.)
2. **Which UART the preloaded AT firmware listens on.** DOC-AT default: UART0 = download/log, UART1 = AT commands (both 115200). Only UART0 reaches the Bee socket. Whether Macchina's preloaded build remapped AT commands to UART0 is UNVERIFIED.
3. **M2-passthrough flashing efficacy.** DOC-SB describes flashing "through M2 ... through the Arduino IDE" using Button2 → XBEE_MULT4. Per SCH-SB + SCH-M2P, XBEE_MULT4 reaches SuperB MTCK (GPIO13), not IO0 (XBee pin 7 = NC on M2 side), so the documented button sequence cannot assert the IO0-low-at-reset condition for download boot. UNVERIFIED whether this procedure works on real hardware; the USB-adapter procedure (RESET→EN, BOOT→IO0) is the schematic-consistent path.
4. **Module pin 39 (P_GND).** Appears on the SCH-SB module symbol tied to GND; DS-WROOM Table 3 defines only 38 pins. Its physical meaning (thermal pad?) is UNVERIFIED.
5. **Sleep current < 5 µA** is DOC-SB's claim; module-level current specs were not extracted from DS-WROOM. Treat the 5 µA figure as doc-stated, not independently verified.
6. **SuperBx (WROOM-32U) board-level schematic** is not in the source set — only the module datasheet covers the -32U.
7. **SCH-01002 (discrete-ESP32 prototype, 12/15/16)** was not fully extracted; it is superseded by SCH-01012 R0. Spot-check showed the same UART mapping (U0TXD→pin 2, U0RXD→pin 3, CHIP_PU→pin 5, GPIO0→pin 7) but this is NOT fully verified — do not cite it.
8. **"We may upgrade this to 16 MB"** (DOC-SB) is a hypothetical future option, not a shipped configuration. No 16 MB variant is documented in the source set.

---

## 7. Flash memory — 4 MB CONFIRMED (not an assumption)

- DS-WROOM Table 1: ESP32-WROOM-32D flash = **4 MB**; body text: "The modules feature a 4 MB external SPI flash." VERIFIED.
- DOC-SB: "Integrated 4 MB flash - we may upgrade this to 16 MB". VERIFIED — the 4 MB figure is confirmed by two primary sources; 16 MB is explicitly a possible future upgrade, not current fact.

---

## 8. Schematic-vs-datasheet and schematic-vs-doc discrepancies flagged

1. **IO0 reachability (schematic vs doc):** DOC-SB's M2 flashing procedure implies Button2 (XBEE_MULT4) assists entering download mode; schematics show XBEE_MULT4 → XBee pin 8 → MTCK, while IO0 sits on XBee pin 7 (NC on M2). Flagged in GAPS §6.3.
2. **Module symbol pin 39 (P_GND):** present in SCH-SB, absent from DS-WROOM Table 3. Flagged in GAPS §6.4.
3. **M2 Bee socket vs XBee standard:** Macchina's Bee pinout intentionally differs from the Digi XBee standard (e.g. pin 4 = SPI0 MISO, pin 7 = NC, pin 8 = XB_MULT4). Not a conflict between sources — recorded so nobody assumes standard XBee pin functions on the M2 socket.
4. No schematic-vs-datasheet disagreements found on the WROOM-32D module pinout itself (names and numbers match 1:1).
