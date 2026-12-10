# Resource conflicts & ownership invariants

SAM3X TC blocks: TC0 = channels 0-2, TC1 = channels 3-5, TC2 = channels 6-8. Arduino-style TC6/TC7/TC8 = TC2 channels 6/7/8.

## Conflicts

### C1 — TC2 channel 6 (TIOA6+TIOB6) [HIGH]

- Claimants: J1850_VPW_RX (M2 Arduino pin 52, PC26); RGB_BLUE LED (M2 Arduino pin 19, PC25)
- Nature: Both TIO lines of the SAME TC channel are routed to different functions. Channel mode (capture vs waveform) is per-channel, so TC2_CH6 cannot simultaneously do VPW-RX edge capture and RGB-blue timer/PWM drive.
- Evidence: S-VARCPP:variant.cpp:192 (PIO_PC25B_TIOA6, TC2_CHA6, DS7_BLUE) [VERIFIED]; S-VARCPP:variant.cpp:236 (PIO_PC26B_TIOB6, TC2_CHB6, J1850_VPW_RX) [VERIFIED] [VERIFIED]

### C2 — TC2 channel 7 (TIOA7+TIOB7) [HIGH]

- Claimants: J1850_PWM_RX (M2 Arduino pin 51, PC28); SWCAN SOF (M2 Arduino pin 68, PC29, MCP2515 CLKOUT/SOF)
- Nature: One TC channel, two claimants on A/B lines. SOF is the MCP2515 start-of-frame timing output; J1850_PWM_RX needs edge capture. Mutually exclusive channel configuration.
- Evidence: S-VARCPP:variant.cpp:235 (TC2_CHA7, J1850_PWM_RX) [VERIFIED]; S-VARCPP:variant.cpp:257 (TC2_CHB7, SWC_SOF) [VERIFIED]; S-SCH-I:sheet 16: MCP2515 U12 pin 3 CLKOUT/SOF, net SWC SOF [VERIFIED] [VERIFIED]

### C3 — PB15 pin function [HIGH]

- Claimants: DACC channel 0 analog output (DA0, Arduino pin 72); CAN1RX peripheral A (Arduino pin 104, CAN1 mode)
- Nature: Hard silicon pin-mux conflict: PB15 is EITHER the DAC0 output OR CAN1 RX. Enabling the CAN1 peripheral on PB15 precludes DAC0 output on the pin and vice versa.
- Evidence: S-VARCPP:variant.cpp pin-72 entry (PIO_PB15X1_DAC0, ADC12, DA0) [VERIFIED]; S-VARCPP:variant.cpp pin-104 entry (PIO_PB15A_CANRX1) [VERIFIED] [VERIFIED]

### C4 — due_can default enable pins [CRITICAL]

- Claimants: Can0/Can1 init()/enable()/disable() defaults (due_can 2.1.6); M2 pin 50 = J1850_PWM_VPW; M2 pin 48 = PS_BUCK/BUCK_DIS
- Nature: due_can.h defines CAN0_EN=50 and CAN1_EN=48. init() does pinMode(enablePin, OUTPUT) + digitalWrite(HIGH); disable() drives LOW unless overridden with 255. On the M2, pin 50 is the J1850 PWM/VPW mode select and pin 48 is the buck-regulator enable (BUCK_nDIS -> TPS54328 EN). Can0.begin() with defaults stomps the J1850 mode pin; Can1.disable() with defaults drives pin 48 LOW -> buck disable -> +5V rail collapse.
- Evidence: S-DUECAN:due_can.h (CAN0_EN 50, CAN1_EN 48) [VERIFIED]; S-DUECAN:due_can.cpp:267-269 (init pinMode+digitalWrite HIGH), :451 (enable -> HIGH), :462 (disable -> LOW) [VERIFIED]; S-VARH:variant.h (PS_BUCK 48, J1850_PWM_VPW 50) [VERIFIED]; S-SCH-I:sheet P6: net BUCK_nDIS -> TPS54328 EN [VERIFIED]; S-PSU:TPS54328 datasheet: EN is active-high [VERIFIED] [VERIFIED]

### C5 — PWM channel 6 [MEDIUM]

- Claimants: J1850N_TX (M2 Arduino pin 54, PC23, PWML6)
- Nature: Single-owner resource: J1850N_TX is the ONLY M2 pin mapped to PWM_CH6. Configuring PWM channel 6 for anything else while J1850 is active corrupts the J1850- transmit waveform; channel enable/duty registers are per-channel, not per-pin.
- Evidence: S-VARCPP:variant.cpp:238 (PIO_PC23B_PWML6, PWM_CH6, J1850N_TX); full-variant grep shows no other PWM_CH6 mapping [VERIFIED] [VERIFIED]

### C6 — TC2 channel 8 (TIOA8+TIOB8) [MEDIUM]

- Claimants: RGB_RED (M2 Arduino pin 20, PD7); RGB_GREEN (M2 Arduino pin 21, PD8)
- Nature: Same-channel A/B sharing inside the RGB LED: independent timer/PWM fading of red and green requires sharing TC2_CH8's single mode/period configuration.
- Evidence: S-VARCPP:variant.cpp:193 (TC2_CHA8, DS7_RED) [VERIFIED]; S-VARCPP:variant.cpp:194 (TC2_CHB8, DS7_GREEN) [VERIFIED] [VERIFIED]

### C7 — J1850/9141 power domain [MEDIUM]

- Claimants: J1850 interface circuit (+12V_SW, +5V_SW); ISO9141/K-line interface circuits (K + L)
- Nature: Shared power enable: pin 49 PS_J1850_9141 (PB5) drives the single net 'J1850 9141 ON'. The two subsystems cannot be powered or low-powered independently — pulling pin 49 LOW ('LOW power') kills both.
- Evidence: S-SCH-I:sheet P16 (J1850 Interface Circuit, net 'J1850 9141 ON', rails +12V_SW/+5V_SW) [VERIFIED]; S-DOCS:Macchina Docs pin table: PS_J1850_9141 | J1850 9141 ON | Bring LOW for LOW power | PB5 | 49 [VERIFIED] [VERIFIED]

### C8 — J1850 mode-select sequencing [MEDIUM]

- Claimants: Pin 50 J1850_PWM_VPW (PB8): HIGH = PWM 41.6 kbps (Ford), LOW = VPW 10.4 kbps (GM); Pin 49 PS_J1850_9141 power enable
- Nature: Ordering dependency: the mode pin must be settled BEFORE the interface is powered, and must not change while traffic is active. Cross-conflict with C4 (due_can default CAN0_EN=50 stomps this pin).
- Evidence: S-DOCS:Macchina Docs J1850 section: 'Make this pin HIGH for PWM and LOW for VPW... connected to physical pin 123 (PB8)' [VERIFIED]; S-DUECAN:due_can.h (CAN0_EN 50) [VERIFIED] [VERIFIED]

### C9 — SPI0 bus [MEDIUM]

- Claimants: SWCAN MCP2515 (hardware NPCS3 = pin 63, PB23; 16 MHz crystal); Expansion-connector SPI devices (26-pin header: MISO 43 / MOSI 44 / CLK 45; CS0=47, CS1=46, CS2=83)
- Nature: Single on-board SPI0 claimant (SWCAN MCP2515). The bus is shared with the expansion header: concurrent use requires chip-select arbitration (never assert two NPCS at once) and per-transaction SPI mode/clock reconfiguration (MCP2515 = mode 0,0). Note: CAN0_CS (71) / CAN1_CS (74) are NOT SPI chip selects — see C10.
- Evidence: S-VARH:variant.h (SPI0_MISO 43, SPI0_MOSI 44, SPI0_CLK 45, SPI0_CS3 63 = PB23B_SPI0_NPCS3) [VERIFIED]; S-SCH-I:sheet 16: MCP2515 U12 CS <- net SPI0_nCS3, SO/SI/SCK <- SPI0 MISO/MOSI/CLK, crystal X1 16 MHz [VERIFIED] [VERIFIED]

### C10 — TJA1051 silent-mode pins (clarified non-conflict) [LOW]

- Claimants: HSC_S -> pin 71 = PD3 (CAN0_CS/HS_CS); MSC_S -> pin 74 = PD0 (CAN1_CS/MS_CS)
- Nature: These are TJA1051 pin-8 S (silent-mode) controls, NOT SPI chip selects. HIGH on S = silent mode (transmitter disabled).
- Notes: Informational non-conflict recorded to prevent SPI-arbitration misreading of the _CS names.
- Evidence: S-SCH-P:sheet P10/P11 region: net HSC_S -> PD3, net MSC_S -> PD0 [VERIFIED]; S-SCH-I:HS/MS CAN sheets: U9/U10 = TJA1051, TXD <- CANTX0/1, RXD -> CANRX0/1 (SAM3X internal CAN controllers, no SPI CAN involved) [VERIFIED]; S-TJA1051:datasheet section 7.1.2: 'A HIGH level on pin S selects Silent mode. In Silent mode the transmitter is disabled' [VERIFIED] [VERIFIED]

### C11 — TC0 channel 0 (TIOA0+TIOB0) [LOW]

- Claimants: SWC_M0 (M2 Arduino pin 64, PB27, TC0_CHB0; TH8056 MODE0 select); XBEE_RTS (M2 Arduino pin 2, PB25, TC0_CHA0)
- Nature: Same-channel A/B sharing; only matters if firmware uses TC0_CH0 capture/waveform for either function (both are normally plain GPIO).
- Evidence: S-VARCPP:variant.cpp:173 (PIO_PB25B_TIOA0, TC0_CHA0, XBEE_RTS) [VERIFIED]; S-VARCPP:variant.cpp SWC_M0 entry (PIO_PB27B_TIOB0, TC0_CHB0) [VERIFIED] [VERIFIED]

### C12 — PIOC16 (SWC_INT, pin 67 = PC16) — 'single callback slot' claim [LOW]

- Claimants: MCP2515 INT output (net SWC nINT -> PC16)
- Nature: An alleged second PIOC interrupt user was claimed to create a 'single callback slot' limitation for PIOC16. No second claimant could be verified.
- Claim assessment: **CONTRADICTED by S-WINT WInterrupts.c (callbacksPioC[32]: one slot per PIOC pin)**
- Notes: Separately VERIFIED: variant.cpp:256 configures pin 67 as PIO_OUTPUT_0, but S-SCH-I sheet 16 shows it driven BY the MCP2515 INT output — firmware must reconfigure it as input + interrupt; the variant default is unsuitable.
- Evidence: S-WINT:WInterrupts.c:23-26,83-89,164 (callbacksPioC[32]: one slot per PIOC pin, dispatched by PIOC_Handler) [VERIFIED]; S-VARCPP:variant.cpp:256 (PIO_PC16, PIO_OUTPUT_0, SWC_INT) [VERIFIED]; S-SCH-I:sheet 16: U12 pin 13 INT -> net SWC nINT [VERIFIED] [UNVERIFIED]

## Invariants

### INV-TC7

- Rule: No two modes may hold TC2 channel 7 concurrently. A mode using J1850_PWM_RX (PC28/TIOA7) or SWCAN SOF capture (PC29/TIOB7) must acquire TC2_CH7 on entry and release it on exit.
- Test: After mode exit, TC2->TC_CHANNEL[1].TC_CMR (channel 7) equals its reset/neutral value and neither PC28 nor PC29 is muxed to peripheral B for TC.
- Evidence: S-VARCPP:variant.cpp:235,257 [VERIFIED]; S-SCH-I:sheet 16: SWC SOF net [VERIFIED] [VERIFIED]

### INV-TC6

- Rule: No two modes may hold TC2 channel 6 concurrently. J1850_VPW_RX (PC26/TIOB6) and RGB_BLUE (PC25/TIOA6) are mutually exclusive owners of TC2_CH6.
- Test: RGB fade routines must not touch TC2_CH6 config while a J1850 mode owns it, and vice versa.
- Evidence: S-VARCPP:variant.cpp:192,236 [VERIFIED] [VERIFIED]

### INV-TC8

- Rule: RGB_RED (PD7/TIOA8) and RGB_GREEN (PD8/TIOB8) share TC2_CH8; only one waveform/period configuration may be active.
- Test: Setting red fade parameters must not alter green's active capture/compare behavior.
- Evidence: S-VARCPP:variant.cpp:193,194 [VERIFIED] [VERIFIED]

### INV-PWM6

- Rule: Only the J1850 driver may enable/configure PWM channel 6. On J1850 mode exit, PWM channel 6 must be disabled (PWM_DIS) and PC23 returned to GPIO input.
- Test: After J1850 exit, PWM->PWM_DIS has bit 6 set and no other driver writes PWM_CMR6/PWM_CDTY6.
- Evidence: S-VARCPP:variant.cpp:238 [VERIFIED] [VERIFIED]

### INV-SPI0

- Rule: SPI0 has exactly one on-board claimant (SWCAN MCP2515 on NPCS3). Any expansion-header SPI use must: (a) use NPCS0/1/2 only, never NPCS3; (b) never assert two NPCS lines simultaneously; (c) save and restore SPI0->SPI_MR and SPI_CSR[3] around its transactions.
- Test: Logic-assert in the SPI helper that the NPCS3 bit is never in the asserted mask except inside the SWCAN driver.
- Evidence: S-VARH:variant.h (SPI0_CS3 63 = PB23B_SPI0_NPCS3) [VERIFIED]; S-SCH-I:sheet 16: MCP2515 U12 on SPI0_nCS3 [VERIFIED] [VERIFIED]

### INV-PB15

- Rule: PB15 is EXCLUSIVE: either CAN1RX (peripheral A, CAN1 mode) or DAC0 output — never both. A mode enabling CAN1 must assert that DACC channel 0 output is disabled, and a mode using DAC0 must assert CAN1 is not begun.
- Test: Can1.begin() requires (DACC->DACC_CHSR & DACC_CHSR_CH0) == 0; DAC0 enable requires CAN1 not begun.
- Evidence: S-VARCPP:variant.cpp pin-72 and pin-104 entries [VERIFIED] [VERIFIED]

### INV-DUECAN-EN

- Rule: On the M2, Can0/Can1 must ALWAYS be constructed or begun with the enable pin overridden to 255 (disabled). Can0.begin(baud, 255) / Can1.begin(baud, 255).
- Test: Static assert / code review gate — no call to Can0.begin/Can1.begin/enable()/disable() may use the library defaults 50/48.
- Evidence: S-DUECAN:due_can.h (CAN0_EN 50, CAN1_EN 48); due_can.cpp init/enable/disable behavior [VERIFIED]; S-VARH:variant.h (PS_BUCK 48, J1850_PWM_VPW 50) [VERIFIED]; S-SCH-I:sheet P6: BUCK_nDIS -> TPS54328 EN [VERIFIED] [VERIFIED]

### INV-PWR49

- Rule: Pin 49 (PS_J1850_9141) may be driven HIGH only after pin 50 (mode select) is settled, and may be driven LOW only when BOTH J1850 and ISO9141/K-line are quiesced (no traffic in flight).
- Test: Power-down path asserts j1850_active == false && iso9141_active == false before clearing pin 49.
- Evidence: S-DOCS:Macchina Docs J1850 section + pin table (PS_J1850_9141, bring LOW for LOW power) [VERIFIED]; S-SCH-I:sheet P16: net 'J1850 9141 ON' powers +12V_SW/+5V_SW [VERIFIED] [VERIFIED]

### INV-MODE50

- Rule: Pin 50 must not change while J1850 traffic is active, and must be set before pin 49 is driven HIGH.
- Test: Any write to pin 50 asserts j1850_active == false.
- Evidence: S-DOCS:Macchina Docs J1850 section (HIGH=PWM, LOW=VPW, physical pin 123 / PB8) [VERIFIED] [VERIFIED]

### INV-SILENT

- Rule: TJA1051 silent pins (pin 71 = HSC_S, pin 74 = MSC_S): HIGH = silent (transmitter disabled), LOW = normal. A mode entering listen-only must drive the relevant S pin HIGH on entry and restore its prior level on exit.
- Test: After MITM/listen-only exit, S-pin levels match pre-entry snapshot.
- Evidence: S-TJA1051:datasheet section 7.1.2: HIGH on pin S = Silent mode, transmitter disabled [VERIFIED]; S-SCH-P:sheet P10/P11: HSC_S -> PD3, MSC_S -> PD0 [VERIFIED] [VERIFIED]

### INV-SWC-INT

- Rule: Pin 67 (PC16, SWC_INT) must be configured as INPUT with PIO interrupt (not the variant default OUTPUT) before the SWCAN driver enables MCP2515 interrupts.
- Test: SWCAN init asserts PIOC->PIO_OSR bit 16 == 0 (input) and PIOC->PIO_IMR bit 16 == 1.
- Evidence: S-VARCPP:variant.cpp:256 (PIO_OUTPUT_0 default) [VERIFIED]; S-SCH-I:sheet 16: U12 pin 13 INT -> net SWC nINT [VERIFIED] [VERIFIED]

### INV-QUIESCE-ORDER

- Rule: On any mode exit that owned bus hardware: (1) stop generating traffic; (2) place CAN controllers in silent state (S pins HIGH) and SWCAN MCP2515 in sleep; (3) release TC/PWM/SPI claims; (4) only then touch pin 49 power.
- Test: Mode-exit routine is ordered and each step is idempotent.
- Evidence: S-VARCPP:variant.cpp (TC/PWM/SPI0 pin claims C1,C2,C5,C9) [VERIFIED]; S-TJA1051:datasheet section 7.1.2 (silent mode) [VERIFIED]; S-TH8056:datasheet sleep mode [VERIFIED]; S-DOCS:Macchina Docs pin table (PS_J1850_9141 LOW = LOW power) [VERIFIED] [VERIFIED]

### INV-SWC-MODE

- Rule: The SWCAN TH8056 mode pair (SWC_M0/pin 64 -> MODE0, SWC_M1/pin 65 -> MODE1) must be driven explicitly on SWCAN mode entry and restored to sleep (00) on exit. Only legal combos: 00 sleep, 10 high-speed (<=100 kbit/s), 01 high-voltage wake-up, 11 normal (33.333 kbit/s). Undriven pins default to sleep via TH8056 weak pulldowns — never assume floating pins are in any active mode.
- Test: SWCAN mode-entry routine sets pin 64/65 to the target combo before enabling the MCP2515; mode-exit returns both to LOW (sleep).
- Evidence: S-SCH-I:Single Wire CAN sheet (title block Sheet 16): pin 64 -> MODE0 (U11 pin 2), pin 65 -> MODE1 (U11 pin 3) [VERIFIED]; S-TH8056:§3.2 Figure 5 truth table (p.15): sleep 00 default via weak internal pull-downs [VERIFIED] [VERIFIED]

### INV-SWC-MODE-TIMING

- Rule: TH8056 mode transitions must respect datasheet settling times before traffic is assumed: Normal <-> High-speed/HVWU <= 30 ms; Normal -> Standby <= 500 us; Standby -> Sleep 100-500 ms; Sleep -> Normal <= 50 ms; wake-up filter tWUF 10-70 us; TxD dominant clamp 10-30 ms. SOF capture on SWC_SOF (pin 68) is only meaningful after the MCP2515 is configured with CANCTRL.CLKEN=1 and CNF3.SOF=1 (reset default is /8 clockout).
- Test: SWCAN driver inserts the datasheet delays after MODE changes and asserts the MCP2515 SOF configuration before reading pin 68.
- Evidence: S-TH8056:§2.5 AC table: mode-transition timings, tWUF, TxD dominant clamp, Tx/Rx delays [VERIFIED]; S-MCP2515:MCP2515.PDF DS21801D: pin 3 CLKOUT/SOF; CNF3 bit 7 SOF with CANCTRL.CLKEN=1; CLKEN=0 -> Hi-Z; after reset CLKOUT active at /8 (2 MHz from 16 MHz crystal) [VERIFIED] [VERIFIED]

## Dropped claims (contradicted — NOT open gaps)

### G-C-01 — PIOC16 'single callback slot' [VERIFIED]

- Assessment: CONTRADICTED. WInterrupts.c declares one independent callback slot per PIOC pin (callbacksPioC[32]); no primary source supports a single-slot limitation and no second claimant for PIOC16 was found. The claim is dropped — it is NOT an open gap and will not re-enter gaps.yaml without new primary-source evidence.
- Evidence: S-WINT:WInterrupts.c:25 'static interruptCB callbacksPioC[32];' [VERIFIED]; S-VARCPP:variant.cpp:256 (pin 67 = PC16, SWC_INT) [VERIFIED]

_Generated by scripts/build.py — do not hand-edit._
