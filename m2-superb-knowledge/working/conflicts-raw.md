# M2 Resource Ownership & Peripheral Conflict Matrix — RAW (fresh derivation)

**Method:** Re-derived 2026-10-05 directly from primary sources. No Pass 7 files, no prior YAML, and no prior agent reports were consulted or trusted.
**Status labels:** VERIFIED = traced to a primary source below. UNVERIFIED = could not be confirmed from primary sources. INFERRED = reasoned from a verified net/signal name but not probed on hardware.

## Primary sources used
- S1: `~/workspace/user/files/datasheets_j1850/Sources/arduino-boards-sam-master/sam/variants/m2/variant.h` + `variant.cpp` (Macchina official M2 Arduino variant)
- S2: `~/workspace/user/files/datasheets_j1850/Sources/Atmel-11057-32-bit-Cortex-M3-Microcontroller-SAM3X-SAM3A_Datasheet.pdf`
- S3: `~/workspace/user/files/Documentation_8_06ku/M2-Hardware/Macchina Docs.md` (Macchina official docs export)
- S4: `~/workspace/user/files/datasheets_j1850/Sources/SCH-01005 R3 Processor Board Schematic.pdf` (sheets P1–P11)
- S5: `~/workspace/user/files/datasheets_j1850/Sources/SCH-01006 R3 Interface Board Schematic.pdf` (sheets P1–P20)
- S6: `~/workspace/user/files/datasheets_j1850/Sources/TH8056-Datasheet-Melexis.pdf` (SWCAN transceiver)
- S7: `~/workspace/user/files/datasheets_j1850/Sources/TJA1051.pdf` (HS/MS CAN transceiver)
- S8: `~/workspace/user/files/datasheets_j1850/Sources/ArduinoCore-sam-master/cores/arduino/WInterrupts.c` (PIO interrupt dispatch)
- S9: `~/workspace/m2-superb-firmware/.pio/libdeps/m2/due_can/src/due_can.h` + `due_can.cpp` (due_can 2.1.6, vendored)
- S10: `~/workspace/user/files/datasheets_j1850/Sources/tps54328.pdf` (TI, +5V buck), `DS_ld39200.pdf` (ST, +3.3V LDO)

> Note on TC numbering: SAM3X TC blocks are TC0 (channels 0–2), TC1 (channels 3–5), TC2 (channels 6–8).
> Arduino-style "TC6" = TC2 channel 6; "TC7" = TC2 channel 7; "TC8" = TC2 channel 8. Each channel has two
> signal lines, TIOA and TIOB, sharing one channel mode register.

---

## 1. Conflict table

| # | Resource | Claimant_A | Claimant_B | Nature_of_Conflict | Evidence_Source | Severity |
|---|----------|------------|------------|--------------------|-----------------|----------|
| C1 | TC2 channel 6 (TIOA6+TIOB6) | J1850_VPW_RX — pin 52 = PC26 = `TC2_CHB6` | RGB_BLUE LED — pin 19 = PC25 = `TC2_CHA6` | Both TIO lines of the SAME TC channel are routed to different functions. Channel mode (capture vs waveform) is per-channel, so TC2_CH6 cannot simultaneously do VPW-RX edge capture and RGB-blue timer/PWM drive. | VERIFIED — S1 variant.cpp:192 (`PIO_PC25B_TIOA6`, `TC2_CHA6`, DS7_BLUE) and :236 (`PIO_PC26B_TIOB6`, `TC2_CHB6`, J1850_VPW_RX) | HIGH |
| C2 | TC2 channel 7 (TIOA7+TIOB7) | J1850_PWM_RX — pin 51 = PC28 = `TC2_CHA7` | SWCAN SOF — pin 68 = PC29 = `TC2_CHB7`, driven by MCP2515 CLKOUT/SOF output | Same as C1: one TC channel, two claimants on A/B lines. SOF is the MCP2515 start-of-frame timing output; J1850_PWM_RX needs edge capture. Mutually exclusive channel configuration. | VERIFIED — S1 variant.cpp:235 (`TC2_CHA7`, J1850_PWM_RX) and :257 (`TC2_CHB7`, SWC_SOF); S5 sheet 16 (SCH-01006 R3 P16): MCP2515 U12 pin 3 `CLKOUT/SOF` net `SWC SOF` | HIGH |
| C3 | PB15 pin function | DACC channel 0 analog output (`DA0`) | CAN1RX — peripheral A (`PIO_PB15A_CANRX1`) | Hard silicon pin-mux conflict: PB15 is EITHER the DAC0 output OR CAN1 RX. Enabling the CAN1 peripheral on PB15 precludes DAC0 output on the pin and vice versa. | VERIFIED — S1 variant.cpp pin-72 entry: `{ PIOB, PIO_PB15X1_DAC0, … ADC12, DA0 … }, // CANRX1 // DAC0`; pin-104 entry: `{ PIOB, PIO_PB15A_CANRX1, … }, // CAN1RX` | HIGH |
| C4 | due_can default enable pins | `Can0`/`Can1` `init()`/`enable()`/`disable()` (due_can 2.1.6) | M2 pin 50 = J1850_PWM_VPW (PB8); M2 pin 48 = PS_BUCK/BUCK_DIS (PC10) | due_can.h defines `#define CAN0_EN 50` and `#define CAN1_EN 48` ("match most all recent EVTV boards"). `init()` does `pinMode(enablePin, OUTPUT); digitalWrite(enablePin, HIGH)` and `disable()` drives it LOW unless the pin is overridden with 255. On the M2, pin 50 is the J1850 PWM/VPW mode select and pin 48 is the buck-regulator enable (`BUCK_nDIS` → TPS54328 EN). `Can0.begin()` with defaults stomps the J1850 mode pin; `Can1.disable()` with defaults drives pin 48 LOW → buck disable → +5V rail collapse. | VERIFIED — S9 due_can.h (`CAN0_EN 50`, `CAN1_EN 48`); due_can.cpp:267–269 (`pinMode`+`digitalWrite HIGH` in `init`), :451 (`enable` → HIGH), :462 (`disable` → LOW); S1 variant.h (`PS_BUCK 48`, `J1850_PWM_VPW 50`); S5 sheet P6: net `BUCK_nDIS` → TPS54328 `EN`; S10 (TPS54328 EN is active-high) | CRITICAL |
| C5 | PWM channel 6 | J1850N_TX — pin 54 = PC23 = `PWML6` (`PWM_CH6`) | (no second on-board claimant) | Single-owner resource: J1850N_TX is the ONLY M2 pin mapped to `PWM_CH6`. Configuring PWM channel 6 for anything else while J1850 is active corrupts the J1850− transmit waveform; channel enable/duty registers are per-channel, not per-pin. | VERIFIED — S1 variant.cpp:238 (`PIO_PC23B_PWML6`, `PWM_CH6`, J1850N_TX); full-variant grep shows no other `PWM_CH6` mapping | MEDIUM |
| C6 | TC2 channel 8 (TIOA8+TIOB8) | RGB_RED — pin 20 = PD7 = `TC2_CHA8` | RGB_GREEN — pin 21 = PD8 = `TC2_CHB8` | Same-channel A/B sharing inside the RGB LED: independent timer/PWM fading of red and green requires sharing TC2_CH8's single mode/period configuration. | VERIFIED — S1 variant.cpp:193 (`TC2_CHA8`, DS7_RED) and :194 (`TC2_CHB8`, DS7_GREEN) | MEDIUM |
| C7 | J1850/9141 power domain | J1850 interface circuit (+12V_SW, +5V_SW) | ISO9141/K-line interface circuits (K + L) | Shared power enable: pin 49 `PS_J1850_9141` (PB5) drives the single net `J1850 9141 ON`. The two subsystems cannot be powered or low-powered independently — pulling pin 49 LOW ("LOW power") kills both. | VERIFIED — S5 sheet P16 (`J1850 Interface Circuit`, net `J1850 9141 ON`, rails `+12V_SW`/`+5V_SW`); S3 Macchina Docs pin table: `PS_J1850_9141 | J1850 9141 ON | Bring LOW for LOW power | PB5 | 49` | MEDIUM |
| C8 | J1850 mode-select sequencing | Pin 50 `J1850_PWM_VPW` (PB8): HIGH = PWM 41.6 kbps (Ford), LOW = VPW 10.4 kbps (GM) | Pin 49 `PS_J1850_9141` power enable | Ordering dependency: the mode pin must be settled BEFORE the interface is powered, and must not change while traffic is active. Cross-conflict with C4 (due_can default `CAN0_EN=50` stomps this pin). | VERIFIED — S3 Macchina Docs J1850 section: "Make this pin HIGH for PWM and LOW for VPW… connected to physical pin 123 (PB8)"; S9 due_can.h (`CAN0_EN 50`) | MEDIUM |
| C9 | SPI0 bus | SWCAN MCP2515 — hardware NPCS3 = pin 63 (PB23), 16 MHz crystal | Expansion-connector SPI devices (26-pin header: MISO 43 / MOSI 44 / CLK 45; CS0=47, CS1=46, CS2=83) | Single on-board SPI0 claimant (SWCAN MCP2515). The bus is shared with the expansion header: concurrent use requires chip-select arbitration (never assert two NPCS at once) and per-transaction SPI mode/clock reconfiguration (MCP2515 = mode 0,0). Note: `CAN0_CS` (71) / `CAN1_CS` (74) are NOT SPI chip selects — see C10. | VERIFIED — S1 variant.h (`SPI0_MISO 43`, `SPI0_MOSI 44`, `SPI0_CLK 45`, `SPI0_CS3 63` = `PB23B_SPI0_NPCS3`); S5 sheet 16: MCP2515 U12 `CS` ← net `SPI0_nCS3`, `SO/SI/SCK` ← `SPI0 MISO/MOSI/CLK`, crystal X1 16 MHz | MEDIUM |
| C10 | TJA1051 silent-mode pins (clarified non-conflict) | HSC_S → pin 71 = PD3 (`CAN0_CS`/`HS_CS`); MSC_S → pin 74 = PD0 (`CAN1_CS`/`MS_CS`) | — | These are TJA1051 pin-8 `S` (silent-mode) controls, NOT SPI chip selects. HIGH on S = silent mode (transmitter disabled). Recorded here to prevent the SPI-arbitration misreading of the `_CS` names. | VERIFIED — S4 sheet P10/P11 region: net `HSC_S` → `PD3`, net `MSC_S` → `PD0`; S5 HS/MS CAN sheets: U9/U10 = TJA1051, `TXD`←`CANTX0/1`, `RXD`→`CANRX0/1` (SAM3X internal CAN controllers, no SPI CAN involved); S7 TJA1051 datasheet §7.1.2: "A HIGH level on pin S selects Silent mode. In Silent mode the transmitter is disabled" | LOW (informational) |
| C11 | TC0 channel 0 (TIOA0+TIOB0) | SWC_M0 — pin 64 = PB27 = `TC0_CHB0` (TH8056 MODE0 select) | XBEE_RTS — pin 2 = PB25 = `TC0_CHA0` | Same-channel A/B sharing; only matters if firmware uses TC0_CH0 capture/waveform for either function (both are normally plain GPIO). | VERIFIED — S1 variant.cpp:173 (`PIO_PB25B_TIOA0`, `TC0_CHA0`, XBEE_RTS); SWC_M0 entry (`PIO_PB27B_TIOB0`, `TC0_CHB0`) | LOW |
| C12 | PIOC16 (`SWC_INT`, pin 67 = PC16) — "single callback slot" claim | MCP2515 INT output (net `SWC nINT` → PC16) | (alleged second PIOC interrupt user) | Could NOT verify any single-callback-slot limitation. ArduinoCore-sam `WInterrupts.c` provides `callbacksPioC[32]` — one independent callback slot PER PIN on PIOC, dispatched by `PIOC_Handler`. The limitation as stated is contradicted by the primary source. Separately: S1 configures pin 67 as `PIO_OUTPUT_0`, but S5 shows it driven BY the MCP2515 INT output — firmware must reconfigure it as input + interrupt; the variant default is unsuitable. | UNVERIFIED (single-slot claim) — contradicted by S8 WInterrupts.c:23–26,83–89,164. Config note VERIFIED — S1 variant.cpp:256 (`PIO_PC16`, `PIO_OUTPUT_0`, SWC_INT); S5 sheet 16: U12 pin 13 `INT` → net `SWC nINT` | LOW |

---

## 2. Ownership rules (testable invariants)

Each rule is stated so a test or assertion can check it. "Acquire" = configure the peripheral/pin for the mode's use; "release" = return it to a neutral state (peripheral clock off or pin to GPIO input, transceiver silent, power domain left as found).

- **INV-TC7:** No two modes may hold TC2 channel 7 concurrently. A mode using J1850_PWM_RX (PC28/TIOA7) or SWCAN SOF capture (PC29/TIOB7) must acquire TC2_CH7 on entry and release it on exit. *Test:* after mode exit, `TC2->TC_CHANNEL[1].TC_CMR` (channel 7) equals its reset/neutral value and neither PC28 nor PC29 is muxed to peripheral B for TC.
- **INV-TC6:** No two modes may hold TC2 channel 6 concurrently. J1850_VPW_RX (PC26/TIOB6) and RGB_BLUE (PC25/TIOA6) are mutually exclusive owners of TC2_CH6. *Test:* RGB fade routines must not touch TC2_CH6 config while a J1850 mode owns it, and vice versa.
- **INV-TC8:** RGB_RED (PD7/TIOA8) and RGB_GREEN (PD8/TIOB8) share TC2_CH8; only one waveform/period configuration may be active. *Test:* setting red fade parameters must not alter green's active capture/compare behavior.
- **INV-PWM6:** Only the J1850 driver may enable/configure PWM channel 6. On J1850 mode exit, PWM channel 6 must be disabled (`PWM_DIS`) and PC23 returned to GPIO input. *Test:* after J1850 exit, `PWM->PWM_DIS` has bit 6 set and no other driver writes `PWM_CMR6`/`PWM_CDTY6`.
- **INV-SPI0:** SPI0 has exactly one on-board claimant (SWCAN MCP2515 on NPCS3). Any expansion-header SPI use must: (a) use NPCS0/1/2 only, never NPCS3; (b) never assert two NPCS lines simultaneously; (c) save and restore `SPI0->SPI_MR` and `SPI_CSR[3]` around its transactions. *Test:* logic-assert in the SPI helper that the NPCS3 bit is never in the asserted mask except inside the SWCAN driver.
- **INV-PB15:** PB15 is EXCLUSIVE: either `CAN1RX` (peripheral A, CAN1 mode) or `DAC0` output — never both. A mode enabling CAN1 must assert that DACC channel 0 output is disabled, and a mode using DAC0 must assert CAN1 is not begun. *Test:* `Can1.begin()` requires `DACC->DACC_CHSR & DACC_CHSR_CH0` == 0; DAC0 enable requires CAN1 not begun.
- **INV-DUECAN-EN:** On the M2, `Can0`/`Can1` must ALWAYS be constructed or begun with the enable pin overridden to 255 (disabled). `Can0.begin(baud, 255)` / `Can1.begin(baud, 255)`. *Test:* static assert / code review gate — no call to `Can0.begin`/`Can1.begin`/`enable()`/`disable()` may use the library defaults 50/48. Rationale: C4 — defaults stomp J1850_PWM_VPW (pin 50) and PS_BUCK (pin 48); `Can1.disable()` with defaults would drive pin 48 LOW and switch off the +5V buck.
- **INV-PWR49:** Pin 49 (`PS_J1850_9141`) may be driven HIGH only after pin 50 (mode select) is settled, and may be driven LOW only when BOTH J1850 and ISO9141/K-line are quiesced (no traffic in flight). *Test:* power-down path asserts `j1850_active == false && iso9141_active == false` before clearing pin 49.
- **INV-MODE50:** Pin 50 must not change while J1850 traffic is active, and must be set before pin 49 is driven HIGH. *Test:* any write to pin 50 asserts `j1850_active == false`.
- **INV-SILENT:** TJA1051 silent pins (pin 71 = HSC_S, pin 74 = MSC_S): HIGH = silent (transmitter disabled), LOW = normal. A mode entering listen-only must drive the relevant S pin HIGH on entry and restore its prior level on exit. *Test:* after MITM/listen-only exit, S-pin levels match pre-entry snapshot.
- **INV-SWC-INT:** Pin 67 (PC16, `SWC_INT`) must be configured as INPUT with PIO interrupt (not the variant default OUTPUT) before the SWCAN driver enables MCP2515 interrupts. *Test:* SWCAN init asserts `PIOC->PIO_OSR` bit 16 == 0 (input) and `PIOC->PIO_IMR` bit 16 == 1.
- **INV-QUIESCE-ORDER:** On any mode exit that owned bus hardware: (1) stop generating traffic; (2) place CAN controllers in silent state (S pins HIGH) and SWCAN MCP2515 in sleep; (3) release TC/PWM/SPI claims; (4) only then touch pin 49 power. *Test:* mode-exit routine is ordered and each step is idempotent.

---

## 3. Constraints (each with evidence source or UNVERIFIED)

### 3.1 Serial / UART
| Constraint | Value | Evidence |
|---|---|---|
| Bee UART (`Serial` = PA8/PA9, XBee socket ↔ SuperB) | **115200 baud, immutable** | S3 Macchina Docs example sketches use `Serial.begin(115200)`; S1 variant.h (`XBEE_RX 0` = PA8 `URXD`, `XBEE_TX 1` = PA9 `UTXD`, `PINS_UART 98` = `PA8A_URXD\|PA9A_UTXD`). Immutability is a PROJECT design decision (M2↔SuperB link contract), not a silicon requirement — no hardware source mandates 115200. |
| USB CDC (`SerialUSB`) | 115200 in examples | S3 examples (`SerialUSB.begin(115200)`). Not immutable. |
| LIN1 (`Serial1` = PA11/PA10), LIN2 (`Serial2` = PA13/PA12), UART3 (`Serial3` = PD4/PD5) | Baud set by application | S1 variant.h (`PINS_USART0/1/3`). |

### 3.2 CAN
| Constraint | Value | Evidence |
|---|---|---|
| HS CAN (CAN0, SAM3X internal + TJA1051) max bitrate | 1 Mbit/s | VERIFIED — S2 (Atmel-11057) CAN section: "achieves a bitrate of 1 Mbit/sec", "Bit Rates up to 1Mbit/s". |
| MS CAN (CAN1, SAM3X internal + TJA1051) max bitrate | 1 Mbit/s | Same as above (identical controller). |
| Typical OBD2 vehicle bitrates | 500 kbps (HS), 250/500 kbps (MS) | UNVERIFIED per vehicle — vehicle-dependent; Macchina Docs examples reference `CAN0SPEED=500000`. |
| TJA1051 silent mode | S pin HIGH = silent (TX disabled) | VERIFIED — S7 §7.1.2. |
| SWCAN normal mode bitrate | 33.333 kbit/s | VERIFIED — S6 TH8056 datasheet: "The bit rate for normal communications is typically 33.33kbit/s". |
| SWCAN high-speed mode bitrate | 83.333 kbit/s | VERIFIED — S6: "for high-speed transmissions … a typical bit rate of 83.33kbit/s is recommended". |
| SWCAN transceiver modes (MODE0/MODE1 → SWC_M0 pin 64 / SWC_M1 pin 65) | Normal: MODE0=H, MODE1=H; High-speed: MODE0=H, MODE1=L; Wake-up: MODE0=L, MODE1=H | VERIFIED — S6 electrical table (IBATN/IBATH/IBATW rows with MODE0/MODE1 conditions). Sleep-mode pin combination: UNVERIFIED in extracted text. |
| SWCAN controller | MCP2515, 16 MHz crystal, SPI0 NPCS3 | VERIFIED — S5 sheet 16 (U12 = MCP2515, X1 16 MHz, `CS` ← `SPI0_nCS3`). |
| J1850 PWM bitrate | 41.6 kbps (Ford), bus active J1850+ HIGH→5V / J1850− LOW→0V | VERIFIED — S3 Macchina Docs J1850 section. |
| J1850 VPW bitrate | 10.4 kbps (GM), 0–7V signaling | VERIFIED — S3 Macchina Docs J1850 section. |
| LIN/K-line (TJA1027 ×2) max bitrate | — | UNVERIFIED (TJA1027 datasheet not text-extracted in this pass). |

### 3.3 Voltage rails & current budgets
| Constraint | Value | Evidence |
|---|---|---|
| VIN (vehicle +12V input) | Nominal 12V; buck input range 4.5–18V | VERIFIED — S5 (net `VIN`); S10 TPS54328: "4.5-V to 18-V Input". |
| +5V rail | TPS54328 synchronous buck, 3A max total | VERIFIED — S10: "3-A Synchronous Step-Down Converter"; S5 sheet P6 (`TPS54328`, `EN` ← `BUCK_nDIS`, output `+5V`). |
| +3.3V rail | LD39200 LDO, 2A max total (fed from +5V) | VERIFIED — S10 (`DS_ld39200.pdf`): "2 A high PSRR ultra low drop linear regulator"; S4 sheet P4 (`+3.3V LDO Regulator Circuit`). |
| +5V_SW / +12V_SW | Switched rails feeding J1850 interface (gated by `J1850 9141 ON`) | VERIFIED — S5 sheet P16. Current limits: UNVERIFIED. |
| +12Vio | GPIO driver rail | VERIFIED — S5 sheet P6/P8 (`+12Vio`, `12Vio_EN`). |
| 12VIO GPIO drivers (GPIO1–6) | Source/sink up to 1A @ 12V per channel, with overcurrent sensing (`I_SENSE`, `I_SENSE_DAC` = DAC1 on PB16) | VERIFIED — S3 Macchina Docs ("6 general purpose driver circuits, which can source and sink up to 1 amp of current at 12 volts"); S1 variant.h (`I_SENSE_EN 75`, `I_SENSE_INT 76`, `I_SENSE 93`, `I_SENSE_DAC 95` = PB16 `DAC1`). |
| TH8056 supply current (dominant) | Normal 35 mA max; high-speed 75 mA max; sleep 60 µA max | VERIFIED — S6 electrical table. |

### 3.4 Compute resources
| Constraint | Value | Evidence |
|---|---|---|
| SAM3X8E flash / SRAM | 512 KB flash, 96 KB SRAM (8E variant) | VERIFIED — S2 (Atmel-11057): "512 Kbytes of Flash and up to 100 Kbytes of SRAM". |
| TC channels | 9 total (TC0: 0–2, TC1: 3–5, TC2: 6–8); conflicts above consume TC2_CH6/CH7/CH8 | VERIFIED — S1 variant.cpp TC mappings; S2 peripheral map. |
| PWM channels | 8 (0–7); channel 6 owned by J1850N_TX, channel 7 routed to PC24 (`I_SENSE_EN`, pin 75 = `PWML7`) | VERIFIED — S1 variant.cpp:238 (PWM_CH6), pin-75 entry (`PIO_PC24B_PWML7`). |
| SPI0 chip selects | 4 (NPCS0–3); on-board only NPCS3 used (SWCAN) | VERIFIED — S1 variant.h (`PIN_SPI_SS0/1/2/3`); S5 sheet 16. |
| SD card | HSMCI peripheral (MCCK/MCCDA/MCDA0–3), NOT SPI — no SPI0 conflict | VERIFIED — S1 variant.cpp:215–220 (PA19–PA24 `MCCK/MCCDA/MCDAx`). |

---

## 4. GAPS (could not verify from primary sources in this pass)

1. **PIOC16 "single callback slot"** — no primary-source support; contradicted by S8 (`callbacksPioC[32]`). Treat the claim as dropped unless new evidence appears.
2. **TH8056 sleep-mode MODE0/MODE1 combination** — not present in extracted datasheet text.
3. **TJA1027 LIN transceiver max bitrate / timing** — datasheet not text-extracted in this pass.
4. **+5V_SW / +12V_SW current limits** — not found in extracted schematic text.
5. **V_SENSE divider ratio and ADC scaling** — not verified (needed for voltage attestation math).
6. **I_SENSE comparator threshold / DAC scaling** — not verified.
7. **SWCAN high-speed-mode entry/exit procedure timing** — not verified beyond MODE pin levels.
8. **Bee UART 115200 "immutability"** — project design decision; no hardware source mandates it. XBee modules themselves default to 9600 baud (UNVERIFIED from sources in this pass — noted for future check).
9. **Pin 48 LOW → buck shutdown causality** — net routing VERIFIED (`BUCK_nDIS` → TPS54328 `EN`); EN active-high polarity per S10 is standard TI behavior; actual rail collapse on hardware is INFERRED until probed. Do not test by driving pin 48 LOW on a live board without a controlled setup.
10. **due_can `ARDUINO152` PIO_Configure block** — ifdef'd out on M2 (variant defines `PINS_CAN0`); not a live conflict. Noted for completeness.
11. **SuperB (ESP32) side resource map** — out of scope for this file; separate derivation needed.
12. **Exact J1850 transceiver power-up settling time** after pin 49 HIGH — not specified in extracted sources; any delay constant used in firmware is INFERRED.
