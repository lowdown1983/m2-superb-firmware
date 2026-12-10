# Validation test

24 pin-level coding questions, each answered SOLELY from the generated artifacts (`generated/json/` + `generated/rag-chunks.jsonl`).

## Q1 — PASS

**Q:** Which M2 Arduino pin powers the J1850/ISO9141 transceiver rails, and what polarity?

**A:** M2 Arduino pin 49 = PB5 = PS_J1850_9141; function: PS_J1850_9141 (ERX0, Periph A) — power switch for J1850/9141 +12V_SW/+5V_SW rails. HIGH = rails powered. [VERIFIED]

## Q2 — PASS

**Q:** What are the M2 Bee UART Arduino pins (RX/TX) and the baud rate?

**A:** RX = Arduino pin 0, TX = Arduino pin 1 (SAM3X UART0: PA9 (UTXD0) TX, PA8 (URXD0) RX; Arduino Serial), 115200 baud [VERIFIED]

## Q3 — PASS

**Q:** Can TC2 channel 7 do J1850 PWM RX and SWCAN SOF capture at the same time?

**A:** No — conflict C2 [HIGH]: TC2 channel 7 (TIOA7+TIOB7); claimants: J1850_PWM_RX (M2 Arduino pin 51, PC28); SWCAN SOF (M2 Arduino pin 68, PC29, MCP2515 CLKOUT/SOF) [VERIFIED]

## Q4 — PASS

**Q:** Which ESP32 GPIO drives the SuperB LED D1, and what polarity?

**A:** GPIO26 (module pin 11), active-high [VERIFIED]

## Q5 — PASS

**Q:** What is the correct J1850 initialization sequence on the M2?

**A:** 1. Set pin 50 (PB8, J1850_PWM_VPW) mode select: HIGH=PWM 41.6k / LOW=VPW 10.4k, before power. 2. Drive pin 49 (PB5, PS_J1850_9141) HIGH to power the J1850/9141 rails. 3. Use pin 51 (PC28) for PWM RX / pin 52 (PC26) for VPW RX; pin 53 (PC18) J1850+ TX, pin 54 (PC23, PWM_CH6) J1850- TX (PWM mode only). Invariants: INV-MODE50, INV-PWR49.

## Q6 — PASS

**Q:** What is the M2 EEPROM I2C address and its write-protect strapping?

**A:** Address 0x50 as-built; WP tied to DGND via R37 10K = writes enabled. Strapping: A0/A1/A2 pullups would give 0x57, but as-built 0R jumpers R18/R19/R21 win => 0x50. [VERIFIED]

## Q7 — PASS

**Q:** Which SPI0 signals appear on the Bee socket, and on which pins?

**A:** MOSI=pin 11 (SPI0 MOSI (via R40 0ohm)), MISO=pin 4 (SPI0 MISO (via R20 0ohm)), CLK=pin 18 (SPI0 CLK (via R16 0ohm)), nCS0=pin 17 (SPI0 nCS0)

## Q8 — PASS

**Q:** Are the M2 LEDs active-high or active-low, and how is the RGB LED wired?

**A:** All active-LOW (drive the GPIO LOW to light). DS7 RGB is common-anode: pin 2 = +3.3V; cathodes via 1.00K (G=pin 3/R45, B=pin 4/R46, R=pin 1/R47). [VERIFIED]

## Q9 — PASS

**Q:** What polarity on M2 pin 48 controls the +5V buck, and what happens if the pin is left undriven?

**A:** Pin 48 LOW = buck DISABLE (+5V OFF); HIGH = enable. Undriven = buck ON: R6/R8 divider holds TPS54328 EN ~2.97V (> VENH 1.6V). [VERIFIED]

## Q10 — PASS

**Q:** Which MODE0/MODE1 combination puts the TH8056 in sleep mode, and what does 'undriven' mean?

**A:** MODE0=L, MODE1=L = sleep. TH8056 MODE pins have weak internal pulldowns, so undriven pins default to sleep. [VERIFIED]

## Q11 — PASS

**Q:** How is the SuperB put into the ESP32 ROM serial download bootloader at reset?

**A:** Pull GPIO0 LOW at reset (e.g. via Bee pin 7); GPIO0 HIGH = normal SPI-flash boot. GPIO2 must be LOW/floating; GPIO12 must stay LOW (1.8V-flash brownout risk). [VERIFIED]

## Q12 — PASS

**Q:** Can SuperB firmware use ADC2 channels while WiFi is running?

**A:** No — conflict SC2 [HIGH]: the ADC2 module is shared with the WiFi radio; adc2_get_raw() may block until WiFi stops. Use ADC1 (GPIO32-39) instead. [VERIFIED]

## Q13 — PASS

**Q:** An ADC reading of 1098 on Arduino pin 93 corresponds to what +12Vio bus current (nominal)?

**A:** Pin 93 = PB17 (ADC10, 'I SENSE 12V'). 1098 x 0.911 mA/LSB = 1000.3 mA ≈ 1.00 A nominal (±4.8% worst-case tolerance → 0.95–1.05 A). [VERIFIED]

## Q14 — PASS

**Q:** What part is U9 on the M2 interface board (PCB-01016)?

**A:** U9 = TJA1051 — IC TXRX CAN HIGH SPEED 8HVSON (row 55, HVSON-8-1) [VERIFIED]

## Q15 — PASS

**Q:** On a stock-preloaded SuperB, which UART/GPIO pins accept AT commands, and can the M2 reach them via the Bee socket?

**A:** AT commands: UART1 @ 115200 baud, TX=GPIO17 / RX=GPIO16 (test points T8/T7). No — the Bee socket exposes only UART0 (GPIO1/3); AT is on UART1. [VERIFIED]

## Q16 — PASS

**Q:** Is the SuperB '< 5 uA sleep current' claim accurate as stated?

**A:** QUALIFIED: 5 uA is the chip-level HIBERNATION figure (RTC memory off); true deep sleep is 10 uA chip-level. No Espressif module-level number exists. [VERIFIED]

## Q17 — PASS

**Q:** Does Arduino init() drive M2 pin 48 (PS_BUCK) LOW, shutting the +5V buck?

**A:** No — pin 48 stays a high-Z input after init (pull-up disabled); init()'s digitalWrite loop never configures outputs. The EN divider holds the buck ON; PS_BUCK acts only on explicit pinMode(48, OUTPUT). [VERIFIED]

## Q18 — PASS

**Q:** Is there a J1850 transceiver IC on the M2, and must firmware delay after enabling pin 49?

**A:** No transceiver IC — discrete LM317L/BSS138PW/LM393 circuit, no POR spec applies (~tens of us settling by analysis). No M2 firmware inserts a delay after PS_J1850_9141 HIGH. [VERIFIED]

## Q19 — PASS

**Q:** What happens if you call Can0.begin(500000) with Macchina's bundled due_can on the M2, and what is the safe form?

**A:** HAZARD: begin() drives the constructor's enable pin HIGH — Can0's is pin 50, Can1's is pin 48 (J1850_PWM_VPW and PS_BUCK on the M2, not transceiver enables). Safe form: Can0.begin(500000, 255) [VERIFIED: due_can quirk, due_can.cpp:254-256]

## Q20 — PASS

**Q:** What does M2RET command 0x08 (set single-wire mode) actually do?

**A:** Nothing — the handler is an empty if/else, a complete no-op apart from an EEPROM write. Do not rely on it to change SWCAN mode. [VERIFIED: M2RET API audit]

## Q21 — PASS

**Q:** Are the M2's 12VIO sink channels (pins 4-6) active-HIGH or active-LOW?

**A:** Active-LOW: pins 1-3 (SOURCE) ON=HIGH/OFF=LOW; pins 4-6 (SINK) ON=LOW/OFF=HIGH. Init parks SOURCE pins LOW and SINK pins HIGH (all OFF). [VERIFIED: M2_12VIO.cpp:721-723]

## Q22 — PASS

**Q:** Can two lin_stack instances communicate with each other (one write(), one read())?

**A:** No — write() emits checksum 255-sum but validateChecksum() expects 254-sum, so frames always fail the library's own validation; read() is additionally off by one and over-reads. [VERIFIED: lin_stack.cpp:73,289,178-179]

## Q23 — PASS

**Q:** What does due_wire's endTransmission() return on a successful I2C write?

**A:** The byte count sent — NOT 0. Standard Arduino Wire returns 0 on success, so ported code doing 'if (Wire.endTransmission() == 0) success' inverts the result. [VERIFIED: due_wire.cpp:191-213]

## Q24 — PASS

**Q:** Does onyx-superb require BLE pairing before a phone can write its config characteristics?

**A:** No — characteristics are PROPERTY_READ|WRITE(|NOTIFY) with no BLESecurity/bonding calls; anyone in range can write config keys (including RESET) and read the relay stream. [VERIFIED hazard: onyx-superb.ino]

**Overall: 24/24 PASS**

_Generated by scripts/build.py — do not hand-edit._
