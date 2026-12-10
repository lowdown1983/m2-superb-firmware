# M2 (SAM3X8E) Pin Truth — RAW EXTRACTION (fresh from primary sources)

**Extraction date:** 2026-10-05
**Method:** Read directly from primary sources. NOT derived from any prior truth spec, YAML, or agent report.
**Evidence labels:** `VERIFIED` = confirmed in a primary source listed below. `UNVERIFIED` = could not be confirmed; NEVER guessed.

## Primary sources used
| ID | Source | Path |
|----|--------|------|
| S1 | variant.h (Macchina M2 Arduino variant, official) | `~/workspace/user/files/datasheets_j1850/Sources/arduino-boards-sam-master/sam/variants/m2/variant.h` |
| S2 | variant.cpp (Macchina M2 Arduino variant, official) | `~/workspace/user/files/datasheets_j1850/Sources/arduino-boards-sam-master/sam/variants/m2/variant.cpp` |
| S3 | Macchina Docs (M2 documentation export, ~2019-era GitBook) | `~/workspace/user/files/datasheets_j1850/Sources/Macchina Docs.md` |
| S4 | SCH-01005 R3 Processor Board Schematic (pdftotext extraction) | `~/workspace/user/files/datasheets_j1850/Sources/SCH-01005 R3 Processor Board Schematic.pdf` |
| S5 | SCH-01006 R3 Interface Board Schematic (pdftotext extraction) | `~/workspace/user/files/datasheets_j1850/Sources/SCH-01006 R3 Interface Board Schematic.pdf` |

**Citation format:** `S1:125` = variant.h line ~125; `S2:32-130` = variant.cpp comment-header pin table; `S2:169` = a g_APinDescription entry; `S3 §J1850` = Macchina Docs J1850 section/table; `S5:35` = schematic text line 35.
("Chip physical PIN" numbers below are the SAM3X8E package pin numbers as printed in S3's tables.)

## Global facts (VERIFIED)
- MCU: SAM3X8E, 12 MHz main osc, 84 MHz master clock (S1).
- `PINS_COUNT=96`, `NUM_DIGITAL_PINS=86`, `NUM_ANALOG_INPUTS=9`, `analogInputToDigitalPin(p) = p+86` for p<9 → A0..A8 = Arduino pins 86..94 (S1).
- ADC resolution 12-bit; `init()` in S2 disables pull-ups on all pins, then configures UART/USART0/USART1/USART3/USB/CAN0/CAN1 pin groups, enables ADC channels 12,11,0,2,1,7,3,10 (Analog1-6, V_SENSE, I_SENSE). Chip-temperature ADC is **disabled by default** (S2:495-505, commented out with note "Chip temperature ADC conflicts with SWCAN mode pin").
- Arduino pins **96–107 are NOT physical pins** — they are peripheral-mask combo entries used by `PIO_Configure()` for whole-peripheral setup (S2:371-406). See "Pseudo-pin" section.

## Main pin table

| Arduino_Pin | SAM3X_Port_Pin | Primary_Function | Alternate_Functions | Board_Net | Evidence_Source | Status |
|---|---|---|---|---|---|---|
| 0 | PA8 | XBEE_RX / Serial RX (UART URXD, Periph A) | — | XB_UART RX | S1 (XBEE_RX 0); S2:32-34; S2:169 (PA8A_URXD Periph A); S3 §XBEE (PA8, chip 27) | VERIFIED |
| 1 | PA9 | XBEE_TX / Serial TX (UART UTXD, Periph A) | — | XB_UART TX | S1 (XBEE_TX 1); S2:32-34; S3 §XBEE (PA9, chip 2) | VERIFIED |
| 2 | PB25 | XBEE_RTS | TC0_CHA0 (TIOA0, Periph B, timer-capable) | XB_nRTS | S2:32-34; S2 (~172, PB25B_TIOA0, PIN_ATTR_TIMER); S3 §XBEE (PB25, chip 144) | VERIFIED |
| 3 | PB26 | XBEE_CTS (GPIO out, init LOW) | — | XB_nCTS | S2:32-34; S3 §XBEE (PB26, chip 1) | VERIFIED |
| 4 | PC11 | XBEE_RST (GPIO out, init LOW) | — | XB_nRST | S2:32-34; S3 §XBEE (PC11, chip 93) | VERIFIED |
| 5 | PC13 | XBEE_STAT (GPIO out, init LOW) | — | XB_STAT | S2:32-34; S3 §XBEE (PC13, chip 95) | VERIFIED |
| 6 | PC14 | XBEE_VREF (GPIO out, init LOW) | — | XB_Vref | S2:32-34; S3 §XBEE (PC14, chip 96) | VERIFIED |
| 7 | PB3 | XBEE_PWM (ETX1, Periph A) | — | XB_RSSI_PWM | S2:32-34; S3 §XBEE (PB3, chip 118) | VERIFIED |
| 8 | PC12 | XBEE_MULT1 (GPIO out, init LOW) | — | XB_MULT1 | S2:32-34; S3 §XBEE (PC12, chip 94) | VERIFIED |
| 9 | PC15 | XBEE_MULT2 (GPIO out, init LOW) | — | XB_MULT2 | S2:32-34; S3 §XBEE (PC15, chip 97) | VERIFIED |
| 10 | PC17 | XBEE_MULT3 (GPIO out, init LOW) | — | XB_MULT3 | S2:32-34; S3 §XBEE (PC17, chip 99) | VERIFIED |
| 11 | PD6 | XBEE_MULT4 (GPIO out, init LOW) | — | XB_MULT4 | S2:32-34; S3 §XBEE (PD6, chip 19) | VERIFIED |
| 12 | PD9 | XBEE_MULT5 (GPIO out, init LOW) | — | XB_MULT5 | S2:32-34; S3 §XBEE (PD9, chip 22) | VERIFIED |
| 13 | PA7 | XBEE_MULT6 (GPIO out, init LOW) | — | XB_MULT6 | S2:32-34; S3 §XBEE (PA7, chip 26) | VERIFIED |
| 14 | PD10 | DS2 RED LED (GPIO out; LED ON = LOW) | — | DS2 | S1 (DS2 14); S2:44; S3 §LEDs (PD10, chip 32) | VERIFIED |
| 15 | PA5 | DS3 YELLOW LED (LED ON = LOW) | — | DS3 | S1 (DS3 15); S2:45; S3 §LEDs (PA5, chip 25) | VERIFIED |
| 16 | PD2 | DS4 YELLOW LED (LED ON = LOW) | — | DS4 | S1 (DS4 16); S2:46; S3 §LEDs (PD2, chip 15) | VERIFIED |
| 17 | PA15 | DS5 YELLOW LED (LED ON = LOW) | — | DS5 | S1 (DS5 17); S2:47; S3 §LEDs (PA15, chip 8) | VERIFIED |
| 18 | PA14 | DS6 GREEN LED (LED ON = LOW) | — | DS6 | S1 (DS6 18); S2:48; S3 §LEDs (PA14, chip 7) | VERIFIED |
| 19 | PC25 | DS7_BLUE / RGB_BLUE (TIOA6/TC2_CHA6, Periph B, timer-capable; LED ON = LOW) | = LED_BUILTIN | RGB BLUE | S1 (DS7_BLUE 19, LED_BUILTIN=RGB_BLUE); S2:50; S3 §LEDs (PC25, chip 136) | VERIFIED |
| 20 | PD7 | DS7_RED / RGB_RED (TIOA8/TC2_CHA8, Periph B, timer-capable; LED ON = LOW) | — | RGB RED | S1 (DS7_RED 20); S2:51; S3 §LEDs (PD7, chip 20) | VERIFIED |
| 21 | PD8 | DS7_GREEN / RGB_GREEN (TIOB8/TC2_CHB8, Periph B, timer-capable; LED ON = LOW) | — | RGB GREEN | S1 (DS7_GREEN 21); S2:52; S3 §LEDs (PD8, chip 21) | VERIFIED |
| 22 | PC27 | Button1 (Periph A, debounce enabled) | — | TACT SW1 (pressed = LOW) | S1 (Button1 22); S2:53; S2:196 (PIO_DEBOUNCE); S3 §Buttons (PC27, chip 138) | VERIFIED |
| 23 | PB6 | Button2 (ERX1, Periph A, debounce enabled) | — | TACT SW2 (pressed = LOW) | S1 (Button2 23); S2:54; S3 §Buttons (PB6, chip 121) | VERIFIED |
| 24 | PC3 | GPIO1 — 12V SOURCE driver (PWMH0/PWM_CH0, Periph B) | digital/PWM | GPIO1 A (J5) | S1 (GPIO1 24); S2:55; S3 §12-volt Outputs (PC3 PWMH0, chip 60, SOURCE) | VERIFIED |
| 25 | PC5 | GPIO2 — 12V SOURCE driver (PWMH1/PWM_CH1, Periph B) | digital/PWM | GPIO2 A (J5) | S1 (GPIO2 25); S2:56; S3 §12-volt Outputs (PC5 PWMH1, chip 63, SOURCE) | VERIFIED |
| 26 | PC7 | GPIO3 — 12V SOURCE driver (PWMH2/PWM_CH2, Periph B) | digital/PWM | GPIO3 A (J5) | S1 (GPIO3 26); S2:57; S3 §12-volt Outputs (PC7 PWMH2, chip 65, SOURCE) | VERIFIED |
| 27 | PC9 | GPIO4 — 12V SINK driver (PWMH3/PWM_CH3, Periph B) | digital/PWM | GPIO4 A (J5) | S1 (GPIO4 27); S2:58; S3 §12-volt Outputs (PC9 PWMH3, chip 67, SINK) | VERIFIED |
| 28 | PC20 | GPIO5 — 12V SINK driver (PWMH4/PWM_CH4, Periph B) | digital/PWM | GPIO5 A (J5) | S1 (GPIO5 28); S2:59; S3 §12-volt Outputs (PC20 PWMH4, chip 131, SINK) | VERIFIED |
| 29 | PC19 | GPIO6 — 12V SINK driver (PWMH5/PWM_CH5, Periph B) | digital/PWM | GPIO6 A (J5) | S1 (GPIO6 29); S2:60; S3 §12-volt Outputs (PC19 PWMH5, chip 101, SINK) | VERIFIED |
| 30 | PC2 | GPIO1_B (PWML0/PWM_CH0, Periph B) — M2 BETA legacy only (`MACCHINA_M2_BETA`) | digital/PWM | GPIO1 B | S1 (GPIO1_B 30, ifdef); S2:61-66; S3 §12-volt Outputs (PC2 PWML0, chip 59) | VERIFIED |
| 31 | PC4 | GPIO2_B (PWML1/PWM_CH1) — BETA legacy only | digital/PWM | GPIO2 B | S1 (GPIO2_B 31); S2:61-66; S3 (PC4 PWML1, chip 116) | VERIFIED |
| 32 | PC6 | GPIO3_B (PWML2/PWM_CH2) — BETA legacy only | digital/PWM | GPIO3 B | S1 (GPIO3_B 32); S2:61-66; S3 (PC6 PWML2, chip 64) | VERIFIED |
| 33 | PC8 | GPIO4_B (PWML3/PWM_CH3) — BETA legacy only | digital/PWM | GPIO4 B | S1 (GPIO4_B 33); S2:61-66; S3 (PC8 PWML3, chip 66) | VERIFIED |
| 34 | PC21 | GPIO5_B (PWML4/PWM_CH4) — BETA legacy only | digital/PWM | GPIO5 B | S1 (GPIO5_B 34); S2:61-66; S3 (PC21 PWML4, chip 132) | VERIFIED |
| 35 | PC22 | GPIO6_B (PWML5/PWM_CH5) — BETA legacy only | digital/PWM | GPIO6 B | S1 (GPIO6_B 35); S2:61-66; S3 (PC22 PWML5, chip 133) | VERIFIED |
| 36 | PC30 | SD_SW (GPIO out init LOW; card inserted = LOW) | — | SD_SW | S1 (SD_SW 36); S2:67; S3 §SD Card (PC30, chip 103) | VERIFIED |
| 37 | PA19 | MCCK (HSMCI clock, Periph A) | — | MCCK | S1 (MCCK 37); S2:68; S2:215 (PA19A_MCCK); S3 §SD Card (PA19, chip 71) | VERIFIED |
| 38 | PA20 | MCCDA (HSMCI cmd, Periph A) | — | MCCDA | S1 (MCCDA 38); S2:69; S3 §SD Card (PA20, chip 72) | VERIFIED |
| 39 | PA21 | MCDA0 (HSMCI data0, Periph A) | — | MCDA0 | S1 (MCDA0 39); S2:70; S3 §SD Card (PA21, chip 107) | VERIFIED |
| 40 | PA22 | MCDA1 (HSMCI data1, Periph A) | — | MCDA1 | S1 (MCDA1 40); S2:71; S3 §SD Card (PA22, chip 81) | VERIFIED |
| 41 | PA23 | MCDA2 (HSMCI data2, Periph A) | — | MCDA2 | S1 (MCDA2 41); S2:72; S3 §SD Card (PA23, chip 80) | VERIFIED |
| 42 | PA24 | MCDA3 (HSMCI data3, Periph A) | — | MCDA3 | S1 (MCDA3 42); S2:73; S3 §SD Card (PA24, chip 79) | VERIFIED |
| 43 | PA25 | SPI0_MISO (SPI0, Periph A) | — | SPI0 MISO (26-pin J5 pin 12; "optionally/not connected to SD by default") | S1 (SPI0_MISO 43); S2:74; S3 §SPI0 (PA25, chip 108) + §SD Card SPI ("Not connected by default") | VERIFIED |
| 44 | PA26 | SPI0_MOSI (SPI0, Periph A) | — | SPI0 MOSI (J5 pin 16; SD optional) | S1 (SPI0_MOSI 44); S2:75; S3 §SPI0 (PA26, chip 109) | VERIFIED |
| 45 | PA27 | SPI0_CLK (SPI0, Periph A) | — | SPI0 CLK (J5 pin 11; SD optional) | S1 (SPI0_CLK 45); S2:76; S3 §SPI0 (PA27, chip 110) | VERIFIED |
| 46 | PA29 | SPI0_CS1 / NPCS1 (SPI0, Periph A) | — | SPI0_nCS1 (SD optional) | S1 (SPI0_CS1 46); S2:77; S3 §SPI0 (PA29, chip 112) | VERIFIED |
| 47 | PA28 | SPI0_CS0 / NPCS0 (SPI0, Periph A) | — | SPI0_nCS0 | S1 (SPI0_CS0 47, PIN_SPI_SS0); S2:78; S3 §SPI0 (PA28, chip 111) | VERIFIED |
| 48 | PC10 | PS_BUCK / BUCK_DIS (GPIO out, init LOW) — buck-converter control | — | BUCK_nDIS (S4/S5 net name; active-low disable implied by net name) | S1 (PS_BUCK 48, BUCK_DIS alias); S2:79; S2:231; S3 §Power Supplies (PC10, chip 117); S5:18,257 (BUCK_nDIS net) | VERIFIED |
| 49 | PB5 | PS_J1850_9141 (ERX0, Periph A) — power switch for J1850/9141 +12V_SW/+5V_SW rails. **HIGH = rails powered** | — | J1850 9141 ON (S5 net); "J1850_9141_ON" | S1 (PS_J1850_9141 49); S2:80; S2:232 (PB5A_ERX0); S3 §Power Supplies (PB5, chip 120, "Bring LOW for LOW power") + §Low power options ("HIGH = power at +12V_SW/+5V_SW"); S5:26 ("J1850 9141 ON" net) | VERIFIED |
| 50 | PB8 | J1850_PWM_VPW (EMDC, Periph A) — J1850 mode select. **HIGH = PWM (41.6 kb/s Ford), LOW = VPW (10.4 kb/s GM)** | — | J1850_PWM_nVPW | S1 (J1850_PWM_VPW 50); S2:81; S3 §J1850 (PB8, chip 123) + §J1850 prose (HIGH=PWM, LOW=VPW); S5:35 (J1850_PWM_nVPW net) | VERIFIED |
| 51 | PC28 | J1850_PWM_RX (TIOA7/TC2_CHA7, Periph B, timer-capable) — INPUT from vehicle | — | J1850_PWM_RX | S1 (J1850_PWM_RX 51); S2:82 (PC28B_TIOA7, TC2_CHA7); S3 §J1850 (PC28, chip 139) + prose ("INPUT… TIOA7 on peripheral B"); S5:36 | VERIFIED |
| 52 | PC26 | J1850_VPW_RX (TIOB6/TC2_CHB6, Periph B, timer-capable) — INPUT from vehicle | — | J1850_VPW_RX | S1 (J1850_VPW_RX 52); S2:83 (PC26B_TIOB6, TC2_CHB6); S3 §J1850 (PC26, chip 137); S5:37 | VERIFIED |
| 53 | PC18 | J1850P_TX (GPIO out, init LOW) — OUTPUT to vehicle, used for BOTH PWM and VPW | (S3 prose claims PWMH6/Periph B — see CONFLICTS) | J1850+_TX → J1850+_BUS → OBD-II pin 2 | S1 (J1850P_TX 53); S2:84; S2:237 (PC18, PIO_OUTPUT_0); S3 §J1850 (PC18, chip 100) + prose (OUTPUT, OBD-II pin 2); S5:38 | VERIFIED |
| 54 | PC23 | J1850N_TX (PWML6/PWM_CH6, Periph B) — OUTPUT, PWM mode only | PWM-capable | J1850-_TX → J1850-_BUS → OBD-II pin 10 | S1 (J1850N_TX 54); S2:85; S2:238 (PC23B_PWML6, PWM_CH6); S3 §J1850 (PC23, chip 134) + prose (PWML6 peripheral B, OBD-II pin 10); S5:39 | VERIFIED |
| 55 | PA11 | LIN_KTX / 9141_KTX (TXD0/USART0, Periph A) — Serial1 TX | — | 9141 K TX (TJA1027 ch1) | S1 (LIN_KTX 55); S2:86; S3 §9141/LIN (PA11, chip 4, Serial1); S3 §LIN (2x TJA1027); S5:1062 (TJA1027) | VERIFIED |
| 56 | PA10 | LIN_KRX / 9141_KRX (RXD0/USART0, Periph A) — Serial1 RX | — | 9141 K RX (TJA1027 ch1) | S1 (LIN_KRX 56); S2:87; S3 §9141/LIN (PA10, chip 3) | VERIFIED |
| 57 | PB4 | LIN_KSLP / 9141_KSLP (ECRSDV, Periph A) — transceiver sleep control | — | 9141 K SLP | S1 (LIN_KSLP 57); S2:88; S3 §9141/LIN (PB4, chip 119) | VERIFIED |
| 58 | PA13 | LIN_LTX / 9141_LTX (TXD1/USART1, Periph A) — Serial2 TX | — | 9141 L TX (TJA1027 ch2) | S1 (LIN_LTX 58); S2:89; S3 §9141/LIN (PA13, chip 6, Serial2); S5:1097 (TJA1027) | VERIFIED |
| 59 | PA12 | LIN_LRX / 9141_LRX (RXD1/USART1, Periph A) — Serial2 RX | — | 9141 L RX (TJA1027 ch2) | S1 (LIN_LRX 59); S2:90; S3 §9141/LIN (PA12, chip 5) | VERIFIED |
| 60 | PB7 | LIN_LSLP / 9141_LSLP (ERXER, Periph A) — transceiver sleep control | — | 9141 L SLP | S1 (LIN_LSLP 60); S2:91; S3 §9141/LIN (PB7, chip 122) | VERIFIED |
| 61 | PB1 | SWC_RX0 (ETXEN, Periph A) — MCP2515 RX0 buffer-full (active-low input) | — | SWC nRX0BF | S1 (SWC_RX0 61); S2:92; S2:250 (PB1A_ETXEN); S3 §Single-wire CAN (PB1, chip 114); S3 §M2 Code libraries ("Single-Wire CAN (MCP2515)… external MCP2515 via SPI") | VERIFIED |
| 62 | PB2 | SWC_RX1 (ETX0, Periph A) — MCP2515 RX1 buffer-full (active-low input) | — | SWC nRX1BF | S1 (SWC_RX1 62); S2:93; S3 §Single-wire CAN (PB2, chip 115) | VERIFIED |
| 63 | PB23 | SPI0_CS3 / NPCS3 (SPI0, Periph B) — MCP2515 chip select | — | SPI0_nCS3 | S1 (SPI0_CS3 63, PIN_SPI_SS3); S2:94; S3 §Single-wire CAN (PB23, chip 142); S5:97,142 (SPI0_nCS3 net) | VERIFIED |
| 64 | PB27 | SWC_M0 (TIOB0/TC0_CHB0, Periph B, timer-capable) — SWCAN mode pin | — | SWC M0 | S1 (SWC_M0 64); S2:95; S2:254 (PB27B_TIOB0, TC0_CHB0); S3 §Single-wire CAN (PB27, chip 68) | VERIFIED |
| 65 | PB0 | SWC_M1 (ETXCK, Periph A) — SWCAN mode pin | — | SWC M1 | S1 (SWC_M1 65); S2:96 ("SCW_M1" sic); S3 §Single-wire CAN (PB0, chip 113) | VERIFIED |
| 66 | PB22 | SWC_CLK (GPIO out, init LOW) | — | SWC CLK | S1 (SWC_CLK 66); S2:97; S3 §Single-wire CAN (PB22, chip 141); S5:142 (SWC SOF/CLK area) | VERIFIED |
| 67 | PC16 | SWC_INT (GPIO out, init LOW) — MCP2515 interrupt (active-low) | — | SWC nINT | S1 (SWC_INT 67); S2:98; S3 §Single-wire CAN (PC16, chip 98) | VERIFIED |
| 68 | PC29 | SWC_SOF (TIOB7/TC2_CHB7, Periph B, timer-capable) — start-of-frame capture | — | SWC SOF | S1 (SWC_SOF 68); S2:102; S2:257 (PC29B_TIOB7, TC2_CHB7); S3 §Single-wire CAN (PC29, chip 102); S5:142 (SWC SOF net) | VERIFIED |
| 69 | PA1 | CANRX0 (CANRX0, Periph A) — high-speed CAN0 RX | — | CANRX0 → TJA1051 (HSC) | S1 (CANRX0 69, CANRX alias); S2:103; S2:259 (PA1A_CANRX0); S3 §CAN (PA1, chip 24); S5:1165 (TJA1051, HSC_S) | VERIFIED |
| 70 | PA0 | CANTX0 (CANTX0, Periph A) — high-speed CAN0 TX | — | CANTX0 → TJA1051 (HSC) | S1 (CANTX0 70, CANTX alias); S2:104; S3 §CAN (PA0, chip 23) | VERIFIED |
| 71 | PD3 | CAN0_CS / HS_CS (GPIO out, init LOW) — CAN0 transceiver standby control | — | HSC_S | S1 (CAN0_CS 71, HS_CS alias); S2:105; S3 §CAN (PD3, chip 16); S5:1165 (HSC_S net at TJA1051) | VERIFIED |
| 72 | PB15 | CANRX1 (configured as ANALOG INPUT, ADC12/DA0!) — medium-speed CAN1 RX | **DAC0 multiplexed on same physical pin** (see CONFLICTS) | CANRX1 | S1 (CANRX1 72); S2:106; S2:262 (PB15X1_DAC0, PIO_INPUT, PIN_ATTR_ANALOG, ADC12/DA0); S3 §CAN (PB15, chip 76) | VERIFIED |
| 73 | PB14 | CANTX1 (GPIO out, init LOW) — medium-speed CAN1 TX | — | CANTX1 | S1 (CANTX1 73); S2:107; S3 §CAN (PB14, chip 140) | VERIFIED |
| 74 | PD0 | CAN1_CS / MS_CS (GPIO out, init LOW) — CAN1 transceiver standby control | — | MSC_S | S1 (CAN1_CS 74, MS_CS alias); S2:108; S3 §CAN (PD0, chip 13 — but array no. misprinted, see CONFLICTS) | VERIFIED |
| 75 | PC24 | I_SENSE_EN (PWML7 configured Periph B, digital attr) — enables 12VIO current sensing | — | 12Vio_EN | S1 (I_SENSE_EN 75); S2:109; S2:266 (PC24B_PWML7); S3 §GPIO Power Supply Current Sense (PC24, chip 135, "GPIO Power Supply Enable"); S5:10,148 (12Vio_EN net) | VERIFIED |
| 76 | PD1 | I_SENSE_INT (GPIO out, init LOW) — over-current interrupt from PSU | — | OVER_CURRENT | S1 (I_SENSE_INT 76); S2:110; S3 §Current Sense (PD1, chip 14, "GPIO Power Supply Interrupt") | VERIFIED |
| 77 | PD4 | TXD3 / UART3 TX (TXD3/USART3, Periph B) — Serial3 TX, 26-pin J5 pin 7 | — | UART3 TX (J5-7, 3.3V) | S1 (TXD3 77); S2:111; S3 §26-Pin GPIO Connector (PD4, chip 17, J5 pin 7) | VERIFIED |
| 78 | PD5 | RXD3 / UART3 RX (RXD3/USART3, Periph B) — Serial3 RX, 26-pin J5 pin 8 | **SHARES physical PD5 with CPU_TEMP/94** (see CONFLICTS) | UART3 RX (J5-8, 3.3V) | S1 (RXD3 78); S2:112; S3 §26-Pin GPIO Connector (PD5, chip 18, J5 pin 8) | VERIFIED |
| 79 | PA17 | SDA0 (TWD0/TWI0, Periph A) — Wire (TWI0), 26-pin J5 pin 4 | — | SDA0 (J5-4) | S1 (PIN_WIRE1_SDA 79, SDA0); S2:113; S2:272 (PA17A_TWD0); S3 §26-Pin GPIO Connector (PA17, chip 9, J5 pin 4) | VERIFIED |
| 80 | PA18 | SCL0 (TWCK0/TWI0, Periph A) — Wire (TWI0), 26-pin J5 pin 3 | — | SCL0 (J5-3) | S1 (PIN_WIRE1_SCL 80, SCL0); S2:114; S3 §26-Pin GPIO Connector (PA18, chip 70, J5 pin 3) | VERIFIED |
| 81 | PB12 | SDA1 (TWD1/TWI1, Periph A) — Wire1 (TWI1), EEPROM bus | — | SDA1 (EEPROM, I2C addr 0x50) | S1 (PIN_WIRE_SDA 81, SDA1); S2:115; S3 §EEPROM Memory (PB12, chip 86, "Eeprom") + §EEPROM (32Kbit, I2C 0x50) | VERIFIED |
| 82 | PB13 | SCL1 (TWCK1/TWI1, Periph A) — Wire1 (TWI1), EEPROM bus | — | SCL1 (EEPROM, I2C addr 0x50) | S1 (PIN_WIRE_SCL 82, SCL1); S2:116; S3 §EEPROM Memory (PB13, chip 87, "Eeprom") | VERIFIED |
| 83 | PB21 | SPI_CS2 (GPIO out, init LOW); also USART2RX (Periph B, see pin 103) | dual-mapped | USART2RX / J5 pin 15 | S1 (PIN_SPI_SS2 103? no — 83 is SPI_CS2); S2:117 (PB21, "SS2 // USART2RX"); S3 §26-Pin GPIO Connector (PB21, chip 92, J5 pin 15, "SPI_CS2 / USART2RX") | VERIFIED |
| 84 | PB20 | USART2TX (analog INPUT attr, ADC11/ADC13) — test point | — | TP5 / U2TX | S2:118 (PB20X1_AD13, PIO_INPUT); S3 §CPU Test Point (PB20, chip 91, "TP5 U2TX") | VERIFIED |
| 85 | PC1 | unconnected! (GPIO out, init LOW) — no PCB connection | — | not connected | S2:119 ("unconnected!"); S3 §CPU Test Point (PC1, chip 55, "not connected") | VERIFIED |
| 86 | PB19 | ANALOG_1 / A0 (analog in, ADC ch 12 / AD12) — 0–12V analog input, 26-pin J5 pin 1 | — | ANA 1 (J5-1) | S1 (ANALOG_1 86, A0); S2:120; S3 §Analog Inputs (PB19, chip 90, J5 pin 1) | VERIFIED |
| 87 | PB18 | ANALOG_2 / A1 (analog in, ADC ch 11 / AD11) — 0–12V, J5 pin 5 | — | ANA 2 (J5-5) | S1 (ANALOG_2 87, A1); S2:121; S3 §Analog Inputs (PB18, chip 89, J5 pin 5) | VERIFIED |
| 88 | PA2 | ANALOG_3 / A2 (analog in, ADC ch 0 / AD0) — 0–12V, J5 pin 9 | — | ANA 3 (J5-9) | S1 (ANALOG_3 88, A2); S2:122; S3 §Analog Inputs (PA2, chip 85, J5 pin 9) | VERIFIED |
| 89 | PA4 | ANALOG_4 / A3 (analog in, ADC ch 2 / AD2) — 0–12V, J5 pin 13 | — | ANA 4 (J5-13) | S1 (ANALOG_4 89, A3); S2:123; S3 §Analog Inputs (PA4, chip 83, J5 pin 13) | VERIFIED |
| 90 | PA3 | ANALOG_5 / A4 (analog in, ADC ch 1 / AD1) — 0–12V, J5 pin 17 | — | ANA 5 (J5-17) | S1 (ANALOG_5 90, A4); S2:124; S3 §Analog Inputs (PA3, chip 84, J5 pin 17) | VERIFIED |
| 91 | PA16 | ANALOG_6 / A5 (analog in, ADC ch 7 / AD7) — 0–12V, J5 pin 21 | — | ANA 6 (J5-21) | S1 (ANALOG_6 91, A5); S2:125; S3 §Analog Inputs (PA16, chip 78, J5 pin 21) | VERIFIED |
| 92 | PA6 | V_SENSE / A6 (analog in, ADC ch 3 / AD3) — vehicle voltage sense | — | AD3 (vehicle volts) | S1 (V_SENSE 92, A6); S2:126; S2:496 (adc_enable_channel ADC_CHANNEL_3 // V_SENSE); S3 §Misc (PA6, chip 82, "Analogue input Vehicle Volts") | VERIFIED |
| 93 | PB17 | I_SENSE / A7 (analog in, ADC ch 10 / AD10) — 12VIO current sense | — | I SENSE 12V | S1 (I_SENSE 93, A7); S2:127; S2:502 (ADC_CHANNEL_10 // I_SENSE); S3 §Current Sense (PB17, chip 88, "GPIO Power Supply Analog Current Sense") | VERIFIED |
| 94 | PD5 | CPU_TEMP / A8 (analog in, ADC ch 15 / AD15) — on-chip temperature | **SHARES physical PD5 with RXD3/78**; temp ADC disabled by default in init() | Internal | S1 (CPU_TEMP 94); S2:128 (PD5A_A15); S2:505-507 (adc_enable_ts commented out, "conflicts with SWCAN mode pin"); S3 §Misc ("CPU_TEMP or A15", "Internal", PD5) | VERIFIED |
| 95 | PB16 | I_SENSE_DAC / DAC1 / A9 (analog, DA1) — DAC output to over-current comparator | — | DAC1 (comparator threshold) | S1 (I_SENSE_DAC 95, DAC1 95, A9 95); S2:129 (PB16X1_DAC1, DA1); S3 §Current Sense (PB16, chip 77, "GPIO Power Supply Analog Output to Comparator") | VERIFIED |

## Pseudo-pins 96–107 (NOT physical — peripheral combo masks for PIO_Configure)
| Arduino_Pin | Meaning | Evidence |
|---|---|---|
| 96 | TWI0 all-pins mask (PA17+PA18) | S2:371-372 |
| 97 | TWI1 all-pins mask (PB12+PB13) | S2:373-374 |
| 98 | UART all-pins mask (PA8+PA9) = `Serial` (XBee) | S1 (PINS_UART 98); S2:375-376 |
| 99 | USART0 all-pins mask (PA10+PA11) = `Serial1` (LIN_K) | S1 (PINS_USART0 99); S2:377-378 |
| 100 | USART1 all-pins mask (PA12+PA13) = `Serial2` (LIN_L) | S1 (PINS_USART1 100); S2:379-380 |
| 101 | USART3 all-pins mask (PD4+PD5) = `Serial3` (26-pin J5) | S1 (PINS_USART3 101); S2:381-382 |
| 102 | USB mask (PB11 UOTGID + PB10 UOTGVBOF) | S2:384; S3 §CPU Test Point (PB11 chip 129 UOTGID; PB10 chip 128 UOTGVBOF) |
| 103 | USART2RX (PB21, SPI0_NPCS2 Periph B) — same physical pin as 83 | S1 (PIN_SPI_SS2 103); S2:386 |
| 104 | CAN1RX (PB15, CANRX1 Periph A) — same physical pin as 72 | S1 (CAN1RX 104); S2:388 |
| 105 | CAN1TX (PB14, CANTX1 Periph A) — same physical pin as 73 | S1 (CAN1TX 105); S2:389 |
| 106 | CAN0 all-pins mask (PA1+PA0) | S1 (PINS_CAN0 106); S2:392 |
| 107 | CAN1 all-pins mask (PB15+PB14) | S1 (PINS_CAN1 107); S2:394 |

## Serial port mapping (VERIFIED)
| Arduino object | SAM peripheral | TX pin | RX pin | Use on M2 |
|---|---|---|---|---|
| Serial | UART | 1 (PA9) | 0 (PA8) | XBee socket |
| Serial1 | USART0 | 55 (PA11) | 56 (PA10) | LIN_K / 9141 K (TJA1027) |
| Serial2 | USART1 | 58 (PA13) | 59 (PA12) | LIN_L / 9141 L (TJA1027) |
| Serial3 | USART3 | 77 (PD4) | 78 (PD5) | 26-pin J5 (3.3V logic) |
| SerialUSB | USB OTG (PB11/PB10) | — | — | native USB |
(S1: "extern UARTClass Serial; // XBEE_RX, XBEE_TX" etc.; S2:410-450 handler definitions.)

## OBD-II 16-pin (under-the-dash) connector (VERIFIED, S3 §Installation)
| Pin | Schematic net | Function |
|---|---|---|
| 1 | SWC_BUS | Single Wire CAN |
| 2 | J1850+_BUS | J1850 + (PWM and VPW) |
| 3 | MSC_BUS+ | CAN1 HIGH |
| 4 | CHASSIS | chassis GND |
| 5 | DGND | digital GND |
| 6 | HSC_BUS+ | CAN0 HIGH |
| 7 | 9141_K_BUS | K-LINE / LIN ch1 |
| 8 | TP2_NET | test point |
| 9 | TP1_NET | test point |
| 10 | J1850-_BUS | J1850 − (PWM only) |
| 11 | MSC_BUS- | CAN1 LOW |
| 12 | TP3_NET | test point |
| 13 | TP4_NET | test point |
| 14 | HSC_BUS- | CAN0 LOW |
| 15 | 9141_L_BUS | L-LINE / LIN ch2 |
| 16 | VIN | +12V input |

## Schematic cross-checks (VERIFIED, S4/S5 pdftotext)
- `BUCK_nDIS` net present on both boards (S4:78,159; S5:18,257) — matches PS_BUCK/BUCK_DIS (pin 48, PC10).
- `J1850 9141 ON` net (S5:26) — matches PS_J1850_9141 (pin 49, PB5).
- J1850 nets `J1850_PWM_nVPW`, `J1850_PWM_RX`, `J1850_VPW_RX`, `J1850+_TX`, `J1850-_TX`, `J1850+_BUS`, `J1850-_BUS` (S5:35-39).
- `12Vio_EN` net (S5:10,148) — matches I_SENSE_EN (pin 75, PC24).
- `SPI0_nCS3` + `SWC SOF` nets in SWCAN section (S5:97,142-143).
- TH8056 present (S5:1283) — single-wire CAN transceiver.
- TJA1027 ×2 (S5:1062,1097) — LIN/K-line transceivers (matches S3 §LIN "2 external TJA1027").
- TJA1051 with `HSC_S` net (S5:1165) — high-speed CAN0 transceiver with standby pin.

## CONFLICTS_NOTED
1. **Docs.md §CAN vs variant.h on CAN1_CS array number.** S3 §CAN table lists `CAN1_CS or MS_CS | MSC_S | PD0 | chip 13 | array 25`. S1 defines `CAN1_CS 74` and S2's table order confirms Arduino pin 74 = PD0. Array number "25" in S3 is a documentation typo (25 = GPIO2). Trust S1/S2: **CAN1_CS = 74**.
2. **PD5 shared by RXD3 (78) and CPU_TEMP (94).** S2:112 maps pin 78 → `PIO_PD5B_RXD3`; S2:128 maps pin 94 → `PIO_PD5A_A15` (same physical PD5). S3 §Misc lists CPU_TEMP physical pin as "Internal". S2 `init()` leaves the temperature ADC disabled (comment: "Chip temperature ADC conflicts with SWCAN mode pin"). Using Serial3 RX and CPU_TEMP simultaneously is not possible without reconfiguration.
3. **J1850P_TX peripheral mode.** S3 §J1850 prose says J1850P_TX "corresponds to the PWMH6 on peripheral B"; S2:237 configures PC18 as `PIO_OUTPUT_0` (plain GPIO, no PWM). Firmware bit-bangs this pin; the PWMH6 claim in S3 describes a hardware capability, not the Arduino-variant configuration.
4. **SPI BOARD_* chip-select aliases look like Arduino Due leftovers.** S1 defines `BOARD_SPI_SS0 68`, `BOARD_SPI_SS1 52`, `BOARD_SPI_SS2 83` while the M2 `PIN_SPI_SS0/1/2/3` are 47/46/103/63. S1 itself carries a TODO: "Check all SPI Board to Pin assignments may need to fix this". Use `PIN_SPI_SS*`; treat `BOARD_SPI_SS*` as suspect.
5. **PB15 dual Arduino mapping.** Pin 72 (CANRX1) is configured as analog INPUT (ADC12, DAC0 mux) while pin 104 (CAN1RX) maps the same physical PB15 as `CANRX1` Periph A. Same silicon pin, two Arduino numbers with different configured modes — firmware must pick one mode (this is the known DAC0/CAN1-RX mux).
6. **Typo in S2 comment header:** pin 65 listed as `"SCW_M1"` (S2:96); S1 and S3 agree it is `SWC_M1`.

## GAPS (UNVERIFIED — not confirmed in the primary sources read)
- **BUCK_nDIS polarity behavior**: net name implies active-low disable; S3 only names the signal. Exact enable/disable polarity sequence UNVERIFIED.
- **I_SENSE_EN polarity**: S1 comment says "enable to allow the Current sensing"; whether active-HIGH is confirmed only by the net name `12Vio_EN`. UNVERIFIED.
- **SWC_M0/SWC_M1 functional semantics** (which MCP2515/TH8056 mode each selects): pin names verified, mode-table meaning UNVERIFIED (would need TH8056/MCP2515 datasheets, present in Sources/ but not read in this pass).
- **CAN1 (MSC) transceiver part number**: TJA1051 verified only for HSC (CAN0) via S5:1165. CAN1 transceiver identity UNVERIFIED.
- **12VIO driver details**: SOURCE (GPIO1-3) vs SINK (GPIO4-6) verified in S3; per-channel current limits, flyback protection, and high-side/low-side topology UNVERIFIED.
- **V_SENSE divider ratio** (vehicle volts → PA6 ADC): UNVERIFIED (not extracted from schematics).
- **SD-card SPI0 solder jumpers**: S3 says SPI0→SD signals "Not connected by default"; the physical jumper/strap implementation was not verified in schematic text.
- **26-pin J5 connector, pins 15–26 full mapping**: partially garbled in S3 export; SAM-side mappings verified (pins 43-47, 77-80, 83), but J5 pin numbers beyond pin 15 UNVERIFIED from these sources.
- **XBee socket mechanical pinout** (which socket pin = which signal): S3 has a pin-name image (`XBEE_PinNames.png` in Sources/) but it was not inspected in this pass. UNVERIFIED.
- **JTAG/erase/test-point nets**: ERASE_S (PC0), USART2CK (PB24), TP1-TP4 listed in S3 §CPU Test Point/JTAG but not cross-checked in schematics. UNVERIFIED.
- **CPU system power pins** (VDDCORE/VDDIO/GND package pins from S3 §CPU System Pins): transcribed from S3 only, not cross-checked. Treat as UNVERIFIED for layout purposes.
- **SWCAN bitrate/mode electrical behavior** (33.3k/83.3k arbitration): not covered by these sources. UNVERIFIED.
