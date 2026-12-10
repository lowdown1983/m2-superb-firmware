# SuperB (ESP32-WROOM-32D, ESP32-D0WD)

SCH-01002 discrete-ESP32 prototype (12/15/16) superseded by SCH-01012 R0; do not cite.

## Module pins

| Mod pin | GPIO | Net | Function | Status | Evidence |
|---|---|---|---|---|---|
| 1 | — | GND | Ground (GND1) | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:M1-1 -> GND [VERIFIED] |
| 2 | — | 3V3 | Power in, via FB1 (50R ferrite) + C2 10uF / C3 0.1uF from XBee pin 1 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:FB1/C2/C3 from XBee pin 1 [VERIFIED] |
| 3 | — | EN | Module enable, active high; R2 10K pullup to 3.3V, C1/C4 0.1uF on SuperB; -> XBee pin 5 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:EN net, R2 pullup, XBee pin 5 [VERIFIED] |
| 4 | 36 | SENSOR_VP (SVP) | ADC1_CH0, RTC_GPIO0. Test point T1 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:T1 [VERIFIED] |
| 5 | 39 | SENSOR_VN (SVN) | ADC1_CH3, RTC_GPIO3. Test point T2 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:T2 [VERIFIED] |
| 6 | 34 | IO34 (I34) | Input-only. ADC1_CH6. Test point T3 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:T3 [VERIFIED] |
| 7 | 35 | IO35 (I35) | Input-only. ADC1_CH7. Test point T4 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:T4 [VERIFIED] |
| 8 | 32 | IO32 | -> XBee pin 20 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 20 [VERIFIED] |
| 9 | 33 | IO33 | -> XBee pin 19 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 19 [VERIFIED] |
| 10 | 25 | IO25 | DAC_1. -> XBee pin 16 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 16 [VERIFIED] |
| 11 | 26 | IO26 | DAC_2. -> XBee pin 15. ALSO drives D1 LED via R1 68ohm to GND (active-high) | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 15; R1/D1 LED branch [VERIFIED]; S-SB-DOC:blink example uses pin 26 [VERIFIED] |
| 12 | 27 | IO27 | -> XBee pin 14 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 14 [VERIFIED] |
| 13 | 14 | IO14 / MTMS | JTAG MTMS. -> XBee pin 13 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 13 [VERIFIED] |
| 14 | 12 | IO12 / MTDI | JTAG MTDI. Strapping (VDD_SDIO select). Test point T5 ONLY — not on XBee socket | VERIFIED | S-WROOM:Table 3 + 3.2 [VERIFIED]; S-SB-SCH:T5 only [VERIFIED] |
| 15 | — | GND | Ground (GND2) | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:M1-15 -> GND [VERIFIED] |
| 16 | 13 | IO13 / MTCK | JTAG MTCK. -> XBee pin 8 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 8 [VERIFIED] |
| 17 | 9 | SHD/SD2 | SPI flash HOLD — internal to module, NOT for other uses (internal to module, NOT for other uses) | VERIFIED | S-WROOM:Table 3 note 2 [VERIFIED] |
| 18 | 10 | SWP/SD3 | SPI flash WP — internal to module, NOT for other uses (internal to module, NOT for other uses) | VERIFIED | S-WROOM:Table 3 note 2 [VERIFIED] |
| 19 | 11 | SCS/CMD | SPI flash CS — internal to module, NOT for other uses (internal to module, NOT for other uses) | VERIFIED | S-WROOM:Table 3 note 2 [VERIFIED] |
| 20 | 6 | SCK/CLK | SPI flash CLK — internal to module, NOT for other uses (internal to module, NOT for other uses) | VERIFIED | S-WROOM:Table 3 note 2 [VERIFIED] |
| 21 | 7 | SDO/SD0 | SPI flash data — internal to module, NOT for other uses (internal to module, NOT for other uses) | VERIFIED | S-WROOM:Table 3 note 2 [VERIFIED] |
| 22 | 8 | SDI/SD1 | SPI flash data — internal to module, NOT for other uses (internal to module, NOT for other uses) | VERIFIED | S-WROOM:Table 3 note 2 [VERIFIED] |
| 23 | 15 | IO15 / MTDO | JTAG MTDO. Strapping (U0TXD printing). -> XBee pin 9 | VERIFIED | S-WROOM:Table 3 + Table 4 [VERIFIED]; S-SB-SCH:XBee pin 9 [VERIFIED] |
| 24 | 2 | IO2 | Strapping (boot mode). -> XBee pin 17 | VERIFIED | S-WROOM:Table 3 + Table 4 [VERIFIED]; S-SB-SCH:XBee pin 17 [VERIFIED] |
| 25 | 0 | IO0 | Boot-mode strapping. R3 10K pullup to 3.3V on SuperB. -> XBee pin 7 | VERIFIED | S-WROOM:Table 3 + Table 4 [VERIFIED]; S-SB-SCH:XBee pin 7; R3 pullup [VERIFIED] |
| 26 | 4 | IO4 | Test point T6 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:T6 [VERIFIED] |
| 27 | 16 | IO16 | U2RXD. Test point T7 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:T7 [VERIFIED] |
| 28 | 17 | IO17 | U2TXD. Test point T8 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:T8 [VERIFIED] |
| 29 | 5 | IO5 | Strapping (SDIO timing). Test point T9 | VERIFIED | S-WROOM:Table 3 + Table 4 [VERIFIED]; S-SB-SCH:T9 [VERIFIED] |
| 30 | 18 | IO18 | -> XBee pin 18 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 18 [VERIFIED] |
| 31 | 19 | IO19 | U0CTS. -> XBee pin 4 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 4 [VERIFIED] |
| 32 | — | NC | No connect | VERIFIED | S-WROOM:Table 3 [VERIFIED] |
| 33 | 21 | IO21 | -> XBee pin 6 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 6 [VERIFIED] |
| 34 | 3 | RXD0 | UART0 RX. -> XBee pin 3 (net RXD) | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 3 [VERIFIED] |
| 35 | 1 | TXD0 | UART0 TX. -> XBee pin 2 (net TXD) | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 2 [VERIFIED] |
| 36 | 22 | IO22 | U0RTS. -> XBee pin 12 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 12 [VERIFIED] |
| 37 | 23 | IO23 | -> XBee pin 11 | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:XBee pin 11 [VERIFIED] |
| 38 | — | GND | Ground (GND3) | VERIFIED | S-WROOM:Table 3 [VERIFIED]; S-SB-SCH:M1-38 -> GND [VERIFIED] |
| 39 | — | P_GND | Ground pad on SCH-SB module symbol — NOT in DS-WROOM Table 3 (38-pin module) (Present on schematic symbol only; physical meaning (thermal pad?) UNVERIFIED — DS-WROOM Table 3 defines only 38 pins.) | VERIFIED | S-SB-SCH:module symbol pin 39 [VERIFIED] |

## Test points

- **T1** = SENSOR_VP (GPIO 36) [VERIFIED; S-SB-SCH:TP T1 [VERIFIED]; S-WROOM:Table 3 (GPIO36) [VERIFIED]]
- **T2** = SENSOR_VN (GPIO 39) [VERIFIED; S-SB-SCH:TP T2 [VERIFIED]; S-WROOM:Table 3 (GPIO39) [VERIFIED]]
- **T3** = IO34 (GPIO 34) [VERIFIED; S-SB-SCH:TP T3 [VERIFIED]; S-WROOM:Table 3 (GPIO34) [VERIFIED]]
- **T4** = IO35 (GPIO 35) [VERIFIED; S-SB-SCH:TP T4 [VERIFIED]; S-WROOM:Table 3 (GPIO35) [VERIFIED]]
- **T5** = MTDI (GPIO 12) [VERIFIED; S-SB-SCH:TP T5 (JTAG MTDI only — not on XBee socket) [VERIFIED]; S-WROOM:Table 3 (GPIO12) [VERIFIED]]
- **T6** = IO4 (GPIO 4) [VERIFIED; S-SB-SCH:TP T6 [VERIFIED]; S-WROOM:Table 3 (GPIO4) [VERIFIED]]
- **T7** = IO16 (GPIO 16) [VERIFIED; S-SB-SCH:TP T7 [VERIFIED]; S-WROOM:Table 3 (GPIO16, U2RXD) [VERIFIED]]
- **T8** = IO17 (GPIO 17) [VERIFIED; S-SB-SCH:TP T8 [VERIFIED]; S-WROOM:Table 3 (GPIO17, U2TXD) [VERIFIED]]
- **T9** = IO5 (GPIO 5) [VERIFIED; S-SB-SCH:TP T9 [VERIFIED]; S-WROOM:Table 3 (GPIO5) [VERIFIED]]

## LED
- D1: GPIO 26 (module pin 11), active-high. R1 68ohm to GND; DOC-SB blink example uses pinMode(26, OUTPUT) [VERIFIED; S-SB-SCH:R1/D1 branch off IO26 [VERIFIED]; S-SB-DOC:blink example, pin 26 [VERIFIED]]

## Flash
- 4 MB. 16 MB is a hypothetical future option in DOC-SB, not a shipped configuration. Former open gap G-SB-08 ('We may upgrade this to 16 MB') was demoted to a historical note in pack v1.5.27 (Marcus decision 2026-10-26): designer intent only, no 16 MB SuperB product ever found, current hardware filed as 4 MB. This demotion does NOT close the physical flash-ID read of Marcus's board (topology-audit F6), which is still open. [VERIFIED; S-WROOM:Table 1; '4 MB external SPI flash' [VERIFIED]; S-SB-DOC:'Integrated 4 MB flash' [VERIFIED]]

## Wireless
- Wi-Fi 802.11 b/g/n; Bluetooth Classic + BLE; antenna: PCB trace antenna integrated in WROOM-32D module. SuperBx variant uses WROOM-32U + U.FL external antenna (no schematic in source set) [VERIFIED; S-WROOM:'PCB antenna' (32D); ESP32-D0WD 802.11 b/g/n + BT Classic/BLE [VERIFIED]; S-SB-DOC:WROOM-32D antenna built in; SuperBx = WROOM-32U + U.FL [VERIFIED]]

## USB
- present: False. No USB connector and no on-board USB-serial; programming via XBee UART (TXD/RXD) plus EN/IO0. [VERIFIED; S-SB-SCH:single sheet shows no USB [VERIFIED]]

## Power
- +3.3V on XBee pin 1 -> FB1 ferrite (50R) -> module 3V3, C2 10uF + C3 0.1uF; module range 3.0-3.6V [VERIFIED; S-SB-SCH:XBee pin 1 -> FB1 -> module 3V3; C2/C3 [VERIFIED]; S-WROOM:Features, operating voltage 3.0-3.6V [VERIFIED]]

## Strapping pins

- GPIO 0: default pull-up (1). Boot-mode strapping; R3 10K pullup on SuperB; -> XBee pin 7 [VERIFIED; S-WROOM:Table 4 [VERIFIED]; S-SB-SCH:R3 pullup; XBee pin 7 [VERIFIED]]
- GPIO 2: default pull-down (0). Boot-mode strapping; -> XBee pin 17 (SPI0 nCS0 on M2 side — strapping vs CS0 conflict) [VERIFIED; S-WROOM:Table 4 [VERIFIED]; S-SB-SCH:XBee pin 17 [VERIFIED]]
- GPIO 12: default pull-down (0). VDD_SDIO select (JTAG MTDI); test point T5 ONLY — not on XBee socket [VERIFIED; S-WROOM:Table 4 [VERIFIED]; S-SB-SCH:T5 only [VERIFIED]]
- GPIO 15: default pull-up (1). U0TXD printing at reset (JTAG MTDO); -> XBee pin 9 [VERIFIED; S-WROOM:Table 4 [VERIFIED]; S-SB-SCH:XBee pin 9 [VERIFIED]]
- GPIO 5: default pull-up (1). SDIO timing; test point T9 [VERIFIED; S-WROOM:Table 4 [VERIFIED]; S-SB-SCH:T9 [VERIFIED]]

_Generated by scripts/build.py — do not hand-edit._
