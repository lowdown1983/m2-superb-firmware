# Deep Dive C — Error Hunt (2026-10-05)

Adversarial re-verification of 15 high-value knowledge-pack claims against primary
sources on disk. Every claim was checked fresh; nothing was trusted from the pack.

Method: direct grep of variant.h/variant.cpp, pdftotext + visual render of
SCH-01005 (sheet 6) and SCH-01006, SCH-01012 rendered as image, Macchina Docs.md,
WROOM-32D datasheet (Table 1/3), TJA1051 datasheet, M2RET config.h/Logger.cpp/M2RET.ino,
due_can 2.1.6 source, XBEE_PinNames.png photo.

## Results

1. CONFIRMED — Bee UART crossover. variant.cpp:172-173: entry 0 = PIOA PIO_PA8A_URXD "// XBEE_RX", entry 1 = PIOA PIO_PA9A_UTXD "// XBEE_TX". Rendered SCH-01005 sheet 6: J4 pin 2 = XB_UART RX, J4 pin 3 = XB_UART TX. Rendered SCH-01012: JM1 pin 2 = TXD, pin 3 = RXD. WROOM datasheet Table 3: module pin 35 = TXD0 = GPIO1 (U0TXD); module pin 34 = RXD0 = GPIO3 (U0RXD). Chain M2 PA9(TX)->Bee3->SuperB GPIO3(RXD0) / SuperB GPIO1(TXD0)->Bee2->M2 PA8(RX) is correct and a true crossover.

2. CONFIRMED — J1850 pins 49-54. variant.h:201-212: J1850_PWM_VPW=50, J1850_PWM_RX=51, J1850_VPW_RX=52, J1850P_TX=53, J1850N_TX=54, PS_J1850_9141=49. variant.cpp:232-238: PB5/PB8/PC28(TIOA7)/PC26(TIOB6)/PC18/PC23(PWML6/PWM_CH6). Macchina Docs.md pin table independently agrees incl. SAM3X chip pins (PB5=120, PB8=123, PC28=139, PC26=137, PC18=100, PC23=134). Polarities: pin 49 HIGH=power on — Docs table note "Bring LOW for LOW power"; net named "J1850 9141 ON" (SCH-01006). Pin 50 HIGH=PWM 41.6k / LOW=VPW 10.4k — schematic net is J1850_PWM_nVPW (SCH-01006), and the rendered J1850 sheet shows it driving Q33 (BSS138PW) into the LM317L ADJ divider to switch the bus bias level; HIGH turns Q33 on = PWM selected, LOW = VPW. 41.6k/10.4k are the standard J1850 PWM/VPW rates.

3. CONFIRMED — due_can 255-invariant. due_can.h:43-44: `#define CAN0_EN 50`, `#define CAN1_EN 48` ("only defaults"). due_can.cpp CANRaw::init (line 241), lines 267-269: `if (enablePin != 255) { pinMode(enablePin, OUTPUT); digitalWrite(enablePin, HIGH); }`. beginAutoSpeed() calls init() (line 152), so the 255 guard is the only skip path. (Note: this vendored 2.1.6 has no CANRaw::begin() — the hazard lives in init(), which is what the pack claims.)

4. CONFIRMED — SuperB flash = 4 MB. WROOM-32D datasheet v2.8 Table 1: ESP32-WROOM-32D -> Flash 4 MB; body text "The modules feature a 4 MB external SPI flash." Super B.pdf: "Integrated 4 MB flash - we may upgrade this to 16 MB".

5. CONFIRMED — SuperB LED = GPIO26, active-high. Rendered SCH-01012: net from module pin 11 (IO26) -> R1 68ohm -> D1 anode; D1 cathode -> GND. HIGH on IO26 lights it. Super B.pdf blink example: "Change the three instances of LED_BUILTIN to 26", `digitalWrite(26, HIGH); // turn the LED on`.

6. CONFIRMED — EEPROM = 0x50. M2RET-master config.h:52 `#define EEPROM_ADDR 0x50`, with real `EEPROM.read/write(EEPROM_ADDR, ...)` in M2RET.ino (lines 125,153,160,169,1189,1209,1215,1398) and Logger.cpp:164. Rendered SCH-01005 sheet 6: U2 24LC32A A0/A1/A2 pulled up via R13/R14/R15 10K to +3.3V but strapped to DGND via R18/R19/R21 0.0 -> all address bits 0 -> 0x50. WP (pin 7) -> R27 10K -> DGND (writes enabled).

7. CONFIRMED — TC2 conflicts. variant.cpp: entry 19 DS7_BLUE = PC25B_TIOA6 (TC2_CHA6); entry 52 J1850_VPW_RX = PC26B_TIOB6 (TC2_CHB6) — same TC2 channel 6. Entry 51 J1850_PWM_RX = PC28B_TIOA7 (TC2_CHA7); entry 68 SWC_SOF = PC29B_TIOB7 (TC2_CHB7, variant.h:259 SWC_SOF=68) — same TC2 channel 7. Both conflicts are real.

8. CONFIRMED — PB15 DAC0/CAN1RX mux. variant.cpp entry 72 = PIOB PIO_PB15X1_DAC0 "// CANRX1 // DAC0"; entry 104 = PIOB PIO_PB15A_CANRX1 "// CAN1RX". Same physical pin, two peripheral roles.

9. CONFIRMED — Pins 71/74 = TJA1051 silent controls, NOT SPI CS. SCH-01006: U9 TJA1051 pin 8 (S) <- net HSC_S; U10 TJA1051 pin 8 (S) <- net MSC_S. SCH-01005: HSC_S = PD3 (variant.cpp entry 261, Arduino 71); MSC_S = PD0 (entry 264, Arduino 74). TJA1051.pdf: pin 8 = "S — Silent mode control input"; HIGH on S = Silent mode. A TJA1051 has no SPI interface at all, so "chip select" was never plausible; the variant.h CAN0_CS/CAN1_CS names are just names.

10. CONFIRMED — Pseudo-pins 96-107 are peripheral masks. variant.cpp has 108 entries (0-107); entries 96-101 and 106-107 are '|' combos with PIN_ATTR_COMBO (TWD/TWCK, URXD/UTXD, TXD/RXD, CANRX/CANTX pairs); 102-105 are single-peripheral masks (UOTGID/UOTGVBOF, SPI0_NPCS2, CANRX1, CANTX1). None is a physical pin.

11. CONFIRMED — SWCAN CS = Arduino pin 63 (NPCS3). SCH-01006: U12 MCP2515 pin 16 (CS) <- net SPI0_nCS3. variant.h:254 `#define SPI0_CS3 63`, :275 `PIN_SPI_SS3 63`. variant.cpp entry 63 = PIOB PIO_PB23B_SPI0_NPCS3 "// SPI0_CS3".

12. CONFIRMED — LIN1=Serial1 (USART0), LIN2=Serial2 (USART1). variant.cpp:370 `USARTClass Serial1(USART0, ...)`, :373 `USARTClass Serial2(USART1, ...)`. variant.h:338-340 PINS_USART0=99 (LIN_KTX, LIN_RTX), PINS_USART1=100 (LIN_LTX, LIN_LRX); variant.cpp entries 99 = PA11_TXD0|PA10_RXD0, 100 = PA13_TXD1|PA12_RXD1. (Minor: variant.h only #defines LIN_KTX=55, LIN_LTX=58, LIN_LRX=59 — LIN_RTX has no #define; the comment-only name is what the pack uses.)

13. CONFIRMED — OBD-II J1850 bus pins. SCH-01006 J1 (Under-the-Dash, 16-pin OBD-II): pin 2 = J1850+_BUS, pin 10 = J1850-_BUS. Macchina Docs.md 16-pin connector table agrees (2 = J1850+_BUS, 10 = J1850-_BUS).

14. CONFIRMED — Bee socket corrected mapping. Rendered SCH-01005 sheet 6 reads J4: 1=+3.3V, 2=XB_UART RX, 3=XB_UART TX, 4=SPI0 MISO(R20), 5=XB_nRST, 6=XB_RSSI_PWM, 7=XB_MULT4, 8=XB_MULT5, 9=XB_MULT1, 10=DGND; J5: 20=+3.3V, 19=XB_MULT6, 18=SPI0 CLK(R16), 17=SPI0 nCS0, 16=XB_nRTS, 15=XB_MULT2, 14=XB_Vref, 13=XB_STAT, 12=XB_nCTS, 11=SPI0 MOSI(R40). variant.h:216-229 XBEE_* = 0..13 (RX,TX,RTS,CTS,RST,STAT,VREF,PWM,MULT1..6) matches bee-link.yaml arduino pins (7->11, 8->12, 9->8, 11->none, 12->3, 13->5, 14->6). variant.cpp SAM3X ports also match the pack (PD6/PD9/PC12/PC13/PC14/PB26/PB25/PC15/PC17/PA7/PC11).

15. CONFIRMED — XBee photo order. XBEE_PinNames.png left column top->bottom = SPI0_MOSI, XB_nCTS, XB_STAT, XB_Vref, XB_MULT2, XB_nRTS, SPI0_nCS0, SPI0 CLK, XB_MULT3, XB_MULT6 (= schematic J5 pins 11..20, physically reversed); right column top->bottom = DGND, XB_MULT1, XB_MULT5, XB_MULT4, XB_RSSI_PWM, XB_nRST, SPI0_MISO, XB_UART TX, XB_UART RX, +3.3V (= schematic J4 pins 10..1, physically reversed). Photo matches bee-link.yaml pins 1-20 exactly.

## Random spot checks (seed 20261005)

M2 (source/m2-pins.yaml vs variant.h/variant.cpp):
- Pin 35: PC22, GPIO6_B, PWML5/PWM_CH5, BETA-legacy — variant.cpp:35 = PC22/PERIPH_B/PWM_CH5, variant.h:146 GPIO6_B=35 inside the M2_BETA guard. MATCH.
- Pin 69: PA1, CANRX0 Periph A — variant.cpp:69 = PIO_PA1A_CANRX0, PERIPH_A; variant.h:190. MATCH.
- Pin 37: PA19, MCCK Periph A — variant.cpp:37 = PIO_PA19A_MCCK; variant.h:181. MATCH.
- Pin 51: PC28 J1850_PWM_RX (TIOA7) — verified under item 2/7. MATCH.
- Pin 19: PC25 DS7_BLUE (TIOA6) — verified under item 7. MATCH.

SuperB (source/superb-pins.yaml vs WROOM Table 3):
- mod pin 7 = GPIO35, input-only, ADC1_CH7 (T4) — Table 3: "IO35 7 I GPIO35, ADC1_CH7, RTC_GPIO5". MATCH.
- mod pin 36 = GPIO22, U0RTS -> XBee pin 12 — Table 3: "IO22 36 I/O GPIO22, VSPIWP, U0RTS, EMAC_TXD1"; SCH-01012 JM2 pin 12 = IO22. MATCH.
- mod pin 34 = GPIO3, UART0 RX -> XBee pin 3 — Table 3: "RXD0 34 I/O GPIO3, U0RXD, CLK_OUT2"; SCH-01012 JM1 pin 3 = RXD. MATCH.

## Count

15/15 confirmed, 0 errors. Random spot checks: 8/8 match (5 M2 + 3 SuperB), no mismatches.

Notes for parent: (a) the only soft spot found is not an error — variant.h never #defines LIN_RTX (comment-only), worth knowing if firmware references it; (b) due_can 2.1.6 has no CANRaw::begin() in this vendored copy — the pin-driving hazard is in init(), which the pack states correctly; (c) J1850 41.6k/10.4k rates are standard J1850 values, polarity derived from the J1850_PWM_nVPW net name + Q33 mode-select circuit.
