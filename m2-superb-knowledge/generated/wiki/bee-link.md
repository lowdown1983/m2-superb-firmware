# M2↔SuperB Bee link

Macchina's Bee socket pinout differs from the Digi XBee standard (e.g. pin 4 = SPI0 MISO instead of DIO12, pin 11 = SPI0 MOSI, pin 14 = XB_Vref). This is Macchina's own 'Bee' pinout — VERIFIED from rendered SCH-01005 sheet 6 + XBEE_PinNames.png photo. Do not assume standard XBee pin functions on the M2 socket. v1.1.0 corrected pins 7/8/9/11/13/14 (v1.0.0 text-extraction misread).

## UART

- Baud: **115200**
- M2 side: SAM3X UART0: PA9 (UTXD0) TX, PA8 (URXD0) RX; Arduino Serial (Arduino TX pin 1, RX pin 0)
- SuperB side: ESP32 UART0: GPIO1 (TXD0), GPIO3 (RXD0) (TX GPIO 1, RX GPIO 3)
- Crossover: M2 PA9 -> Bee pin 3 -> SuperB RXD0 (GPIO3); SuperB TXD0 (GPIO1) -> Bee pin 2 -> M2 PA8
- AT firmware note: DOC-AT default: UART0=download/log, UART1=AT commands (both 115200). Only UART0 reaches the Bee socket. Which UART Macchina's preloaded AT build listens on = UNVERIFIED.
- Evidence: S-WROOM:Table 3 (GPIO1/GPIO3 TXD0/RXD0) [VERIFIED]; S-SB-SCH:TXD/RXD nets -> XBee pins 2/3 [VERIFIED]; S-SCH-P:Sheet 6: XB_UART TX->PA9, XB_UART RX->PA8 [VERIFIED]; S-VARH:extern UARTClass Serial; // XBEE_RX, XBEE_TX [VERIFIED]; S-VARCPP:Arduino pins 0/1 -> PA8/PA9 [VERIFIED]; S-AT:UART0/UART1 both 115200; UART0=download/log, UART1=AT [VERIFIED]; S-SB-DOC:flashing/serial-monitor steps use 115200; preloaded AT code [VERIFIED] [VERIFIED]

## Socket mapping

| Bee pin | SuperB net | GPIO | M2 net | M2 pin | Signal | Status | Evidence |
|---|---|---|---|---|---|---|---|
| 1 | +3.3V | — | +3.3V | — | Power into SuperB from M2 | VERIFIED | S-SB-SCH:JM1/JM2 pin 1 -> FB1 [VERIFIED]; S-SCH-P:J4/J5 pin 1 = +3.3V [VERIFIED] |
| 2 | TXD | 1 | XB_UART RX | 0 | SuperB TX -> M2 RX (PA8 = URXD0) | VERIFIED | S-SB-SCH:TXD net -> XBee pin 2 [VERIFIED]; S-SCH-P:XB_UART RX -> PA8 [VERIFIED]; S-VARCPP:Arduino pin 0 -> PA8 [VERIFIED] |
| 3 | RXD | 3 | XB_UART TX | 1 | M2 TX -> SuperB RX (PA9 = UTXD0); crossover VERIFIED | VERIFIED | S-SB-SCH:RXD net -> XBee pin 3 [VERIFIED]; S-SCH-P:XB_UART TX -> PA9 [VERIFIED]; S-VARCPP:Arduino pin 1 -> PA9 [VERIFIED] |
| 4 | IO19 | 19 | SPI0 MISO (via R20 0ohm) | — | M2 also offers SPI0 MISO here (non-standard Bee pinout) (ESP32 GPIO19 = U0CTS on SuperB side.) | VERIFIED | S-SB-SCH:IO19 -> XBee pin 4 [VERIFIED]; S-SCH-P:pin 4 = SPI0 MISO via R20 0ohm [VERIFIED] |
| 5 | EN | — | XB_nRST | 4 | M2 reset control of ESP32 (active-high module EN; pull low to reset) | VERIFIED | S-SB-SCH:EN -> XBee pin 5; R2 pullup [VERIFIED]; S-SCH-P:XB_nRST -> pin 5 [VERIFIED]; S-VARH:XBEE_RST (PC11), Arduino pin 4 [VERIFIED] |
| 6 | IO21 | 21 | XB_RSSI_PWM | 7 | RSSI PWM output from M2 (M2 SAM3X PB3 (XBEE_PWM); Arduino pin number not stated in raw extraction. M2 Arduino pin resolved from variant.h XBEE_* defines.) | VERIFIED | S-SB-SCH:IO21 -> XBee pin 6 [VERIFIED]; S-SCH-P:XB_RSSI_PWM -> pin 6 [VERIFIED]; S-VARH:XBEE_PWM (PB3) [VERIFIED]; S-VARH:variant.h:218-229 (#define XBEE_* Arduino pin numbers) [VERIFIED] |
| 7 | IO0 | 0 | XB_MULT4 | 11 | M2 XB_MULT4 (PD6) -> SuperB IO0 (boot strapping). DOC-SB Button2 procedure drives this LOW for ESP32 download boot — schematic-consistent (v1.1.0 rendered SCH-01005 sheet 6 + photo confirm XB_MULT4 on pin 7; v1.0.0 misread this pin as NC). | VERIFIED | S-SB-SCH:IO0 -> XBee pin 7; R3 pullup [VERIFIED]; S-SCH-P:Sheet 6 (rendered): J4 pin 7 = XB_MULT4 [VERIFIED]; S-PNG-XBEE:photo right column, 4th from top = XB_MULT4 [VERIFIED]; S-VARH:XBEE_MULT4 (PD6), Arduino pin 11 [VERIFIED] |
| 8 | MTCK | 13 | XB_MULT5 | 12 | M2 XB_MULT5 (PD9) -> SuperB MTCK/GPIO13 (JTAG). v1.1.0 correction — v1.0.0 had XB_MULT4 here (misread). | VERIFIED | S-SB-SCH:MTCK -> XBee pin 8 [VERIFIED]; S-SCH-P:Sheet 6 (rendered): J4 pin 8 = XB_MULT5 [VERIFIED]; S-PNG-XBEE:photo right column, 3rd from top = XB_MULT5 [VERIFIED]; S-VARH:XBEE_MULT5 (PD9), Arduino pin 12 [VERIFIED] |
| 9 | MTDO | 15 | XB_MULT1 | 8 | M2 XB_MULT1 (PC12) -> SuperB MTDO/GPIO15 (JTAG). v1.1.0 correction — v1.0.0 had XB_MULT5 here (misread); XB_MULT1 was missing from the Bee map entirely. | VERIFIED | S-SB-SCH:MTDO -> XBee pin 9 [VERIFIED]; S-SCH-P:Sheet 6 (rendered): J4 pin 9 = XB_MULT1 [VERIFIED]; S-PNG-XBEE:photo right column, 2nd from top = XB_MULT1 [VERIFIED]; S-VARH:XBEE_MULT1 (PC12), Arduino pin 8 [VERIFIED] |
| 10 | GND | — | DGND | — | Ground | VERIFIED | S-SB-SCH:pin 10 -> GND [VERIFIED]; S-SCH-P:pin 10 = DGND [VERIFIED] |
| 11 | IO23 | 23 | SPI0 MOSI (via R40 0ohm) | — | M2 SPI0 MOSI -> SuperB IO23. v1.1.0: rendered SCH-01005 sheet 6 shows J5 pin 11 = SPI0 MOSI via R40 0R; photo confirms SPI0_MOSI on the socket (left column, top). Resolves G-SB-01. (SPI0 MOSI is a bus net (no single Arduino pin number); SAM3X SPI0 MOSI = PA26 (Arduino pin 75) per variant.) | VERIFIED | S-SB-SCH:IO23 -> XBee pin 11 [VERIFIED]; S-SCH-P:Sheet 6 (rendered): J5 pin 11 = SPI0 MOSI via R40 0R [VERIFIED]; S-PNG-XBEE:photo left column, top = SPI0_MOSI [VERIFIED] |
| 12 | IO22 | 22 | XB_nCTS | 3 | M2 XB_nCTS (PB26, M2 output) -> SuperB IO22. v1.1.0 CONFIRMED (was UNVERIFIED): rendered SCH-01005 sheet 6 shows J5 pin 12 = XB_nCTS; photo corroborates. | VERIFIED | S-SB-SCH:IO22 -> XBee pin 12 [VERIFIED]; S-SCH-P:Sheet 6 (rendered): J5 pin 12 = XB_nCTS [VERIFIED]; S-PNG-XBEE:photo left column, 2nd from top = XB_nCTS [VERIFIED]; S-VARH:XBEE_CTS (PB26), Arduino pin 3 [VERIFIED] |
| 13 | MTMS | 14 | XB_STAT | 5 | M2 XB_STAT (PC13) -> SuperB MTMS/GPIO14 (JTAG). v1.1.0 correction — v1.0.0 had XB_Vref here (misread). | VERIFIED | S-SB-SCH:MTMS -> XBee pin 13 [VERIFIED]; S-SCH-P:Sheet 6 (rendered): J5 pin 13 = XB_STAT [VERIFIED]; S-PNG-XBEE:photo left column, 3rd from top = XB_STAT [VERIFIED]; S-VARH:XBEE_STAT (PC13), Arduino pin 5 [VERIFIED] |
| 14 | IO27 | 27 | XB_Vref | 6 | M2 XB_Vref (PC14, M2 output) -> SuperB IO27. v1.1.0 correction — v1.0.0 had NC here (misread). | VERIFIED | S-SB-SCH:IO27 -> XBee pin 14 [VERIFIED]; S-SCH-P:Sheet 6 (rendered): J5 pin 14 = XB_Vref [VERIFIED]; S-PNG-XBEE:photo left column, 4th from top = XB_Vref [VERIFIED]; S-VARH:XBEE_VREF (PC14, M2 output), Arduino pin 6 [VERIFIED] |
| 15 | IO26 | 26 | XB_MULT2 | 9 | M2 multipurpose net; D1 LED also on IO26 (SuperB side) (M2 SAM3X PC15 (XBEE_MULT2); Arduino pin number not stated in raw extraction. M2 Arduino pin resolved from variant.h XBEE_* defines.) | VERIFIED | S-SB-SCH:IO26 -> XBee pin 15; R1/D1 [VERIFIED]; S-SCH-P:XB_MULT2 -> pin 15 [VERIFIED]; S-VARH:XBEE_MULT2 (PC15) [VERIFIED]; S-VARH:variant.h:218-229 (#define XBEE_* Arduino pin numbers) [VERIFIED] |
| 16 | IO25 | 25 | XB_nRTS | 2 | M2 RTS output (M2 SAM3X PB25 (XBEE_RTS); Arduino pin number not stated in raw extraction. M2 Arduino pin resolved from variant.h XBEE_* defines.) | VERIFIED | S-SB-SCH:IO25 -> XBee pin 16 [VERIFIED]; S-SCH-P:XB_nRTS -> pin 16 [VERIFIED]; S-VARH:XBEE_RTS (PB25) [VERIFIED]; S-VARH:variant.h:218-229 (#define XBEE_* Arduino pin numbers) [VERIFIED] |
| 17 | IO2 | 2 | SPI0 nCS0 | — | M2 SPI0 chip-select vs SuperB GPIO2 boot-strapping conflict note (GPIO2 is a boot strapping pin — strapping vs CS0 conflict.) | VERIFIED | S-SB-SCH:IO2 -> XBee pin 17 [VERIFIED]; S-SCH-P:pin 17 = SPI0 nCS0 [VERIFIED] |
| 18 | IO18 | 18 | SPI0 CLK (via R16 0ohm) | — | M2 SPI0 clock | VERIFIED | S-SB-SCH:IO18 -> XBee pin 18 [VERIFIED]; S-SCH-P:pin 18 = SPI0 CLK via R16 0ohm [VERIFIED] |
| 19 | IO33 | 33 | XB_MULT3 | 10 | M2 multipurpose net (M2 SAM3X PC17 (XBEE_MULT3); Arduino pin number not stated in raw extraction. M2 Arduino pin resolved from variant.h XBEE_* defines.) | VERIFIED | S-SB-SCH:IO33 -> XBee pin 19 [VERIFIED]; S-SCH-P:XB_MULT3 -> pin 19 [VERIFIED]; S-VARH:XBEE_MULT3 (PC17) [VERIFIED]; S-VARH:variant.h:218-229 (#define XBEE_* Arduino pin numbers) [VERIFIED] |
| 20 | IO32 | 32 | XB_MULT6 | 13 | M2 multipurpose net (M2 SAM3X PA7 (XBEE_MULT6); Arduino pin number not stated in raw extraction. M2 Arduino pin resolved from variant.h XBEE_* defines.) | VERIFIED | S-SB-SCH:IO32 -> XBee pin 20 [VERIFIED]; S-SCH-P:XB_MULT6 -> pin 20 [VERIFIED]; S-VARH:XBEE_MULT6 (PA7) [VERIFIED]; S-VARH:variant.h:218-229 (#define XBEE_* Arduino pin numbers) [VERIFIED] |

## Flashing

- USB adapter: XBee USB adapter with VREF+DIO11 bridged; RESET->EN (XBee pin 5), BOOT->IO0 (XBee pin 7); hold BOOT, press/release RESET, release BOOT. Schematic-consistent.
- M2 passthrough: DOC-SB: passthrough sketch on M2 (SerialUSB<->Serial bridge); Button1 press -> XBEE_RST LOW (Bee pin 5 -> SuperB EN, resets SuperB); Button2 press -> XBEE_MULT4 LOW (Bee pin 7 -> SuperB IO0). Hold Button2, tap Button1, release Button2 => SuperB enters download boot. Schematic-consistent (v1.1.0).
- **Discrepancy:** None
- Evidence: S-SB-DOC:XBee USB adapter procedure (VREF+DIO11 bridged; RESET->EN, BOOT->IO0) [VERIFIED]; S-SB-DOC:M2 passthrough sketch (Button1->XBEE_RST, Button2->XBEE_MULT4; SerialUSB<->Serial bridge) [VERIFIED]; S-SB-SCH:EN->pin 5, IO0->pin 7 [VERIFIED]; S-SCH-P:Sheet 6 (rendered): J4 pin 5 = XB_nRST, J4 pin 7 = XB_MULT4 [VERIFIED]; S-VARH:XBEE_RST = Arduino pin 4 (PC11); XBEE_MULT4 = Arduino pin 11 (PD6) [VERIFIED] [VERIFIED]

_Generated by scripts/build.py — do not hand-edit._
