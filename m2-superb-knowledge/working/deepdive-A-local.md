# Deep-dive A — LOCAL-SOURCE MINING findings (2026-10-05)

Worker A. All findings from files already on disk under `~/workspace/user/files/`
only. No hardware, no web, no guessing. Every RESOLVED item cites file + page/line/net.

New source IDs the assembler should add to `source/_meta.yaml`
(canonical paths; all verified present on disk):
- `S-TJA1027` — TJA1027 datasheet (NXP, LIN transceiver), `~/workspace/user/files/datasheets_j1850/Sources/TJA1027.pdf`
- `S-MCP2515` — MCP2515 datasheet (Microchip DS21801D), `~/workspace/user/files/datasheets_j1850/Sources/MCP2515.PDF`
- `S-12VIO` — M2_12VIO Arduino library (Macchina Arduino_SAM_Boards), `~/workspace/user/files/Software_9_yvv8/Software/M2/Arduino_SAM_Boards/sam/libraries/M2_12VIO/src/M2_12VIO.{h,cpp}`
- `S-SCH-01002` — SCH-01002 R2 (discrete-ESP32 prototype), `~/workspace/user/files/Documentation_8_06ku/SuperB-Hardware/SCH-01002-B-Schematic.pdf`

Note on SCH-01006 sheet numbering: pdftotext footers lag the title blocks by one
page in places. Citations below use the **title-block** sheet titles/numbers
(PDF page N = sheet N of 16), which were visually verified against renders.

---

## G-M2-01 — BUCK_nDIS polarity — RESOLVED

**Fact:** Driving M2 pin 48 (PC10, `PS_BUCK`/`BUCK_DIS`) **LOW disables** the +5V
buck; HIGH (or undriven) enables it. The net name reads as active-low *buck-disable*.
There is **no inverter** — BUCK_nDIS drives the TPS54328 EN pin directly through
R7 (0 Ω).

Full circuit (S-SCH-I, "Interface Board – Power Supply, Protection Circuit",
title block Sheet 3 of 16, visually verified on render):
- `BUCK_nDIS` → R7 0.0 Ω → U1 (TPS54328) pin 1 (EN).
- Default-ON bias divider on the EN node: R6 27.0K from +12V, R8 8.87K to DGND.
  With +12V present and pin 48 undriven, EN ≈ 12 × 8.87/(27+8.87) ≈ **2.97 V**.
- EN is **active-high** (S-PSU): tps54328.pdf p.4 pin table line: "EN 1 1 I —
  Enable input control. Active high." Electrical specs: VENH = 1.6 V min,
  VENL = 0.45 V max (datasheet p.7 table, VENH/VENL rows).

Behavior: pin 48 LOW → EN ≈ 0 V (< 0.45 V) → buck OFF, +5V rail collapses.
Pin 48 HIGH (3.3 V) or floating → EN ≥ 2.97 V (> 1.6 V) → buck ON.
Sink current to hold OFF: ≈ 12 V / 27 K ≈ 0.44 mA — trivial for the SAM3X.

Evidence: S-SCH-I power-supply sheet (net routing, R6/R7/R8 values);
S-PSU `tps54328.pdf` ("Enable input control. Active high.", VENH/VENL).
Corroborates and sharpens the INFERRED G-C-09 (see below).

## G-C-09 — pin-48-LOW → buck-shutdown causality — strengthened (stays INFERRED)

Net routing + EN active-high polarity now VERIFIED (see G-M2-01). EN thresholds
for the record: VENH 1.6 V min, VENL 0.45 V max (S-PSU, tps54328.pdf p.7).
Actual rail collapse on hardware still INFERRED until probed — do not test by
driving pin 48 LOW on a live board without a controlled setup (unchanged warning).

## G-M2-02 — I_SENSE_EN polarity — RESOLVED

**Fact:** `12Vio_EN` (pin 75, PC24) is **active-HIGH**. HIGH energizes the +12Vio
rail; LOW (or reset default) leaves it off.

Circuit (S-SCH-I, "Interface Board – Low Power Control, Current Sense",
Sheet 4 of 16, visually verified): `12Vio_EN` → R23 1.00K → Q7 (MMBT3904) base
(R24 10.0K pulldown); Q7 collector → R21 1.00K → Q6 (IRFTS9342 P-FET) gate
(R19 100K gate pullup to VIN2, C21 0.1 µF gate cap = soft-start). 12Vio_EN HIGH
→ Q7 ON → Q6 gate LOW → Q6 ON → VIN2 → R18 (0.010 Ω) → +12Vio.

Independent corroboration (S-12VIO, M2_12VIO.cpp):
- line 353: `digitalWrite(IO_Enable, HIGH); // Turn the 12Vio_EN pin ON … (LOW = OFF HIGH = ON)`
- line 221: `digitalWrite(IO_Enable, LOW);  // … Turn the 12Vio_EN pin OFF Disablng all 12Vio output pins`
- line 377: same LOW=OFF/HIGH=ON comment.
`IO_Enable` is `#define`d to `I_SENSE_EN` (pin 75) in M2_12VIO.h line 211.

Negative checks: no use of pin 75 / I_SENSE_EN in M2RET-master (S-M2RET) or in
`~/workspace/m2-superb-firmware/` — polarity rests on schematic + library.

## G-M2-03 + G-M2-12 + G-C-02 + G-C-07 — SWCAN modes — RESOLVED (all four)

Wiring (S-SCH-I, "Interface Board – Single Wire CAN Interface", Sheet 16 of 16):
- Arduino pin 64 = `SWC_M0` → TH8056 (U11) MODE0 (pin 2)
- Arduino pin 65 = `SWC_M1` → TH8056 MODE1 (pin 3)
  (variant.h lines 255–256: `#define SWC_M0 64`, `#define SWC_M1 65`; note the
  pack's earlier draft had these swapped — 64=M0, 65=M1 is correct.)
- MCP2515 (U12): 16 MHz crystal X1 (C47/C48 9.0 pF); pin 3 CLKOUT/SOF → `SWC_SOF`
  (Arduino pin 68); SPI0 slave on SPI0_nCS3; INT → SWC nINT; RX0BF/RX1BF →
  SWC nRX0BF/nRX1BF.

TH8056 MODE0/MODE1 truth table (S-TH8056, `TH8056-Datasheet-Melexis.pdf` §3.2,
"Figure 5 – Truth Table", p.15):
- M0=L, M1=L → **Sleep mode** (this closes G-C-02)
- M0=H, M1=L → **High-speed** (up to 100 kbit/s; output waveshaping disabled;
  "only allowed with connected tool resistance in parallel to the network load")
- M0=L, M1=H → **High-voltage wake-up** (HVWU; selective-node wake)
- M0=H, M1=H → **Normal** (33.333 kbit/s, controlled waveshape)
- Weak internal pull-downs on MODE0/MODE1 → **undriven = sleep mode**.

Mode-transition timing (S-TH8056, §2.5 AC table):
- Normal → High-speed/HVWU: ≤ 30 ms; High-speed/HVWU → Normal: ≤ 30 ms
- Normal → Standby: ≤ 500 µs; Standby → Sleep: 100–500 ms; Sleep → Normal: ≤ 50 ms
- Wake-up filter tWUF: 10–70 µs; TxD dominant clamp timeout: 10–30 ms
- Tx delays: normal tTr 2–6.3 µs, tTf 1.8–10 µs; high-speed tTHSr 0.1–1.5 µs,
  tTHSf 0.04–3 µs; Rx delay 0.2–1 µs (this closes G-C-07)

MCP2515 CLKOUT/SOF (S-MCP2515, `MCP2515.PDF` DS21801D):
- Pin 3 = CLKOUT/SOF. CNF3 bit 7 (SOF): with CANCTRL.CLKEN=1, SOF=1 → SOF signal
  on pin 3; SOF=0 → clockout. CLKEN=0 → pin Hi-Z. Prescaler CLKPRE: FOSC/1/2/4/8.
  After reset CLKOUT is active at ÷8 (16 MHz / 8 = 2 MHz default).
- SOF = Start-of-Frame pulse at the beginning of each CAN message detected on
  RXCAN, glitch-filtered at the sample point (§4.3, Fig 4-1).
- CANCTRL REQOP<2:0>: 000 Normal, 001 Sleep, 010 Loopback, 011 Listen-only,
  100 Configuration (Register 10-1).

## G-M2-04 — CAN1 (MSC) transceiver part — RESOLVED

**Fact:** U10 = **TJA1051** — the CAN1/MSC transceiver is the same part as CAN0's
U9. (S-SCH-I, "Interface Board – CAN Interfaces", Sheet 15 of 16:
"MSC_S … U10 … TJA1051", identical application circuit to U9: split termination
2×60.4 Ω (R132/R133) + 4.7 nF (C42), SP1002-02 ESD (D12), CMC L3 DNI on the MSC
side, SB jumpers J8/J9.)

## G-M2-05 — 12VIO driver details — RESOLVED

(S-SCH-I, Sheets 6–11 of 16, "12V IO Channel N", visually verified for ch.1 and
ch.4; ch.2/3/5/6 follow the same pattern in the text extraction. S-DOCS §"12V IO".)

- **Channels 1–3 (GPIO1–3) = HIGH-side SOURCE, active-HIGH:**
  +12Vio → Q8/Q12/Q16 (IRLML5203 P-FET) → F2/F3/F4 (**0.75 A** fuse) → HSDn/GPn.
  Gate: R28 100K pullup to +12Vio (off default); Q9/Q13/Q17 (MMBT3904) pulls gate
  low via R29 470 when GPIO is HIGH. GPIO base drive R30 1.00K + R31 10.0K
  pulldown. Output pulldown R34 100K to DGND.
- **Channels 4–6 (GPIO4–6) = LOW-side SINK, active-LOW** (GPIO LOW = sinking ON):
  LSDn/GPn → F5/F6/F7 (**0.75 A** fuse) → Q22/Q26/Q30 (IRLML0060 N-FET) drain;
  source → DGND. Output idles at +12Vio via R67 100K weak pullup when off.
  Gate: R76 100K pulldown (off default); Q23/Q27/Q31 (MMBT3904) stage —
  GPIO HIGH → Q23 ON → gate LOW → FET OFF; GPIO LOW → Q23 OFF → gate pulled to
  +12Vio via R74 10.0K → FET ON. (R73 100K base pullup to +12Vio keeps the stage
  safely OFF-driving with the GPIO floating/at reset.)
- **No flyback diodes** on any of the six channels (verified on both renders).
- **Fuse note:** schematic fuses are 0.75 A (F2–F7); S-DOCS §12V IO says "around
  1 amp … before the protection fuses opens" — doc/schematic mismatch, record
  both; treat 0.75 A as the as-built value.
- Polarity corroborated by S-12VIO (M2_12VIO.cpp line 836: `digitalWrite(..., HIGH);
  // Turn the OUTPUT Pin ON Output pins 1-3`; line 838: `digitalWrite(..., LOW);
  // Turn the OUTPUT Pin ON Output pins 4-6`).

## G-M2-06 + G-C-05 — V_SENSE divider — RESOLVED

**Fact:** VIN → **R34 10.0K** → **R48 2.20K** → DGND; tap → PA6 (SAM pin 82, AD3,
Arduino pin 92 = `V_SENSE`). Protection: C47 0.1 µF to DGND + D2 3.3 V zener to
DGND. (S-SCH-I, SCH-01005 "Processor Board – Processor", Sheet 3 of 6, visually
verified on render — circuit titled "Power Source V Monitor".)

Ratio: 2.20 / (10.0 + 2.20) = **0.18033** (÷5.5455). VIN = Vadc × 5.5455.
At 12.0 V → 2.164 V; at 14.4 V → 2.597 V; 3.3 V full-scale ↔ **18.3 V** input.

Independent corroboration (S-12VIO, M2_12VIO.h):
- line 217: `#define Voltage_Sense V_SENSE // Analogue Input pin(92) ADC3 PA6X1_AD3
  read the Vehicles 12Volt supply across voltage divider resistor network R34/R48`
- line 204: `#define Max_Vehicle_Volts 16.63 // … for vehicle voltage 18.3V`
  (18.3 × 0.18033 = 3.30 V — exact match).

## G-C-06 — I_SENSE comparator / DAC scaling — PARTIALLY RESOLVED (topology yes, absolute scaling stays)

Full circuit extracted (S-SCH-I, Sheet 4 of 16, "Low Power Control, Current
Sense", visually verified):
- Sense element: **R18 0.010 Ω**, high-side in the VIN2 → +12Vio path (after the
  Q6 switch). TP9 test point on +12Vio.
- U2 **ZXCT1109** high-side current monitor: S+ (pin 2) = VIN2 side of R18,
  S− (pin 1) = +12Vio side; C20 22 pF differential filter across S+/S−.
  Current output (pin 3) → **R25 22.1K** to DGND = net "I Sense 12Va".
- Analog path: "I Sense 12Va" → **R22 10.0K** → net "I SENSE 12V" → SAM pin 93
  (PB17, ADC10, `I_SENSE`); **D4 3.3 V** zener clamp to DGND on the ADC pin.
- Comparator: U3A **LM393**, pin 8 = +3.3V (C22 0.1 µF), pin 4 = DGND;
  pin 2 (−) = "I Sense 12Va"; pin 3 (+) = **DAC1** (SAM pin 95, PB16,
  `I_SENSE_DAC` — the over-current threshold); pin 1 (open-collector) =
  **OVER_CURRENT** → board connector J1 pin 17 → SAM pin 76 (PD1, `I_SENSE_INT`).
- **No hardware pullup on OVER_CURRENT** (verified on render and in both
  schematic texts) — firmware must enable PD1's internal pullup or the interrupt
  line floats. U3B unused (pins 5=+3.3V, 6=DGND).
- **STAYS:** absolute current scaling (volts-per-amp / DAC-volts-per-amp-trip).
  The ZXCT1109 gain is not in any local source (its datasheet is absent) and the
  M2_12VIO library calibrates empirically against a multimeter rather than using
  a theoretical constant. Do not compute trip currents without the ZXCT1109
  datasheet or a hardware calibration.

## G-C-04 — +5V_SW / +12V_SW limits — RESOLVED

(S-SCH-I, Sheet 4 of 16, visually verified; S-VARH variant.h line 212.)
- Switches: Q3 (IRLML5203) sources **+12V_SW** from +12V; Q4 (IRLML5203) sources
  **+5V_SW** from +5V. Gates pulled to +3.3V via R15 100K (off default), driven
  low through R16 470 by Q5 (2N7002W, N-FET, S→DGND).
- Control: **J1850_9141_ON** (Arduino pin 49, PB5, `PS_J1850_9141`) **HIGH** →
  Q5 ON → gates low → both rails energized (R17 100K gate drive).
- **No per-rail current limit:** R13/R14 are **DNI** (not populated). Upstream
  protection only: F1 PTC **2.6 A hold / 5.2 A trip** on VIN (Sheet 3).
- Consumers (Sheet 13, J1850 PWM/VPW): +12V_SW feeds U5 LM317L (≈7.7 V bus
  supply, R104 240 / R106 866 / R109 374) and comparator pullups; +5V_SW feeds
  the RX threshold divider (R117 2.00K / R118 8.06K, C26 0.1 µF) and J1850−
  pullup (D9/R121). The J1850 bus lines themselves are fused **F8/F9 = 36 mA**.

## G-M2-08 — J5 26-pin connector, pins 15–26 — RESOLVED

(S-SCH-I, "Interface Board – 12V IO Circuit Driver Overview", Sheet 5 of 16,
J5 HDR26, visually verified on render. S-DOCS §"26-pin general purpose connector"
defers to the schematic — no pin table in the docs text.)

Full J5 (Hirose DF11-26DP-2DS(52) per S-DOCS; even pins left column, odd right):

| Pin | Net | Pin | Net |
|-----|-----|-----|-----|
| 1 | GPIO1 ANA (analog in ch1) | 2 | GP1 (12V SRC ch1) |
| 3 | SCL0 | 4 | SDA0 |
| 5 | GPIO2 ANA | 6 | GP2 (12V SRC ch2) |
| 7 | UART3 TX | 8 | UART3 RX |
| 9 | GPIO3 ANA | 10 | GP3 (12V SRC ch3) |
| 11 | SPI0 CLK | 12 | SPI0 MISO |
| 13 | GPIO4 ANA | 14 | GP4 (12V SINK ch4) |
| 15 | **USART2RX** (PB21/RXD2) | 16 | **SPI0 MOSI** |
| 17 | **GPIO5 ANA** | 18 | **GP5 (12V SINK ch5)** |
| 19 | **+12Vio** | 20 | **+5V** |
| 21 | **GPIO6 ANA** | 22 | **GP6 (12V SINK ch6)** |
| 23 | **+3.3V** | 24 | **+12V** |
| 25 | **DGND** | 26 | **DGND** |

Cross-checks: variant.cpp comment block — 43=SPI0_MISO, 45=SPI0_CLK, 77=TXD3,
78=RXD3, 79=SDA0, 80=SCL0 ("// 26 Pin Connector") — all consistent with the
table above. GPn = fused 12V driver outputs (see G-M2-05); GPIO n ANA = 12V
analog inputs.

## G-M2-10 — JTAG/erase/test-point nets — RESOLVED

- **TP1 → JTAG_TCK (PB28), TP2 → JTAG_TDI (PB29), TP3 → JTAG_TDO (PB30),
  TP4 → JTAG_TMS (PB31)** — confirmed on the SCH-01005 Sheet 3 CPU symbol
  (visual), in S-DOCS §JTAG table (pins 28–31), and in S-SAM3X Table 4-3
  (pins 28–31 = PB28–PB31).
- **ERASE_S → PC0/ERASE (SAM pin 130)** — the SAM3X ERASE function is
  multiplexed on PC0 (S-SAM3X §6.6 "ERASE Pin": active-high, internal
  pull-down, debounced by SCLK; "the startup level of this pin must be low to
  prevent unwanted erasing"; Table 4-3 pin 130 = PC0). Schematic:
  - Erase button SW4 (PTS810), sheet "Switches, LEDs", labeled **ACTIVE-HIGH**,
    with R9 100K / R8 10.0K → drives ERASE_S high.
  - ERASE_CMD (from interface board) → R54 10.0K → Q3 (MMBT3906W PNP) base
    (R51 10.0K pullup to +3.3V); Q3 emitter +3.3V, collector → ERASE_S.
    ERASE_CMD **LOW** → Q3 ON → ERASE_S HIGH → erase. Default (floating):
    Q3 OFF.
- **USART2CK (PB24)** — net present on the processor↔interface board connector
  in both schematics (S-SCH-P overview/SCH-01005; S-SCH-I sheet 1); S-SAM3X
  Table 4-3 pin 143 = PB24, §9.3 multiplexing table: USART2 SCK2 = PB24
  peripheral A. No destination on the interface board (dead-ends at the
  connector). Related: **USART2TX (PB20)** also dead-ends at the connector
  (only TP5 on the processor board); **USART2RX (PB21)** routes to J5 pin 15.
- Interface-board test points TP1_NET–TP4_NET (S-SCH-I sheet 1, on J1/J2 OBD2
  bus pins) are **different nets** from processor-board TP1–TP4 (JTAG).

## G-M2-11 — CPU system power pins — RESOLVED (with two doc discrepancies)

Cross-checked S-DOCS §"CPU System Pins" physical-pin column against S-SAM3X
Table 4-3 (144-lead LQFP SAM3X4/8E pinout). Result: **all physical pin numbers
match** except two doc-label errors:
- Pin 45: docs says SAM3X pin name "GNDUTMI" (board signal "VDDOUT") —
  **datasheet: VDDCORE**. Doc row is erroneous.
- Pin 124: docs says "VDDCORE5" — **datasheet: VDDCORE** (harmless typo).
- Full sets per datasheet: VDDCORE = {10, 45, 61, 104, 124};
  VDDIO = {11, 62, 105, 125}; GND = {12, 58, 106, 126}.
  All other doc rows verified: 11/62/105/125 VDDIO ✓, 12/58/106/126 GND ✓,
  33 GNDPLL ✓, 34 VDDPLL ✓, 35 XOUT ✓, 36 XIN ✓, 37 DHSDP ✓, 38 DHSDM ✓,
  39 VBUS ✓, 40 VBG ✓, 41 VDDUTMI ✓, 42 DFSDP ✓, 43 DFSDM ✓, 44 GNDUTMI ✓,
  46 JTAGSEL ✓, 47 NRSTB ✓, 48 XIN32 ✓, 49 XOUT32 ✓, 50 SHDN ✓, 51 TST ✓,
  52 VDDBU ✓, 53 FWUP ✓, 54 GNDBU ✓, 56 VDDOUT ✓, 57 VDDIN ✓, 69 NRST ✓,
  73 VDDANA ✓, 74 GNDANA ✓, 75 ADVREF ✓, 127 PB9 ✓.
  (Board ties VDDOUT (pin 56, internal regulator) to the VDDCORE pins —
  visible on SCH-01005 Sheet 3.)

## G-C-03 — TJA1027 LIN max bitrate / timing — RESOLVED

(S-TJA1027, `TJA1027.pdf`, NXP Rev. 3, 18 Dec 2018 — new source.)
- **Max baud rate: 20 kBd** (LIN 2.0/2.1/2.2, SAE J2602 compliant), p.1.
- Duty cycles (LIN timing, §11 Table 8 "Dynamic characteristics", p.13):
  δ1 ≥ 0.396 (tbit = 50 µs), δ2 ≤ 0.581, δ3 ≥ 0.417 (tbit = 96 µs), δ4 ≤ 0.590.
- Receiver propagation delay trx_pd ≤ **6 µs**; symmetry ±2 µs (CRXD=20 pF,
  RRXD=2.4 kΩ).
- LIN dominant wake-up time twake(dom)LIN: 30 / 80 / 150 µs (min/typ/max).
- Mode-change times: go-to-normal tgotonorm 2/6/10 µs; normal-mode init
  tinit(norm) 7–20 µs; go-to-sleep tgotosleep 2/6/10 µs.
- Operating: VBAT 5–18 V (12 V typ), Tvj −40…+150 °C.

## G-SB-04 — WROOM-32D pin 39 (P_GND) — RESOLVED

**Fact:** Pin 39 is the module's **thermal/ground pad** (large exposed pad under
the module), to be tied to GND. The module has **38 signal pins** only.
- S-WROOM §3: "The module has 38 pins. See pin definitions in Table 3 Pin
  Description."
- Physical pinout diagram: "39 GND" shown separately beneath the 38-pin row.
- §8 Peripheral Schematics reference design: pad labeled **P_GND** (Pad-GND),
  pin 39, tied to GND.
- §9 physical-dimensions drawing: "Via for thermal pad" marked under the module.
- Datasheet changelog v2.6 (2025-08-05): "Added a note about UART and pin 39 in
  Section 8: Peripheral Schematics".

## G-SB-05 — sleep current < 5 µA (DOC-SB claim) — STAYS

Tried: full-text search of DS-WROOM v2.8 (`esp32-wroom-32d_esp32-wroom-32u_datasheet_en.pdf`,
3171 extracted lines) for power-consumption/current/sleep tables. **§5.4
"Current Consumption Characteristics" contains no numbers at all** — it defers
entirely: "For details on different power modes, please refer to Section RTC
and Low-Power Management in ESP32 Series Datasheet." That document is **not in
the local source set**. The gap's suggested verification path ("extract module
current specs from DS-WROOM") is impossible from this file; the <5 µA claim can
be neither confirmed nor refuted locally. Stays UNVERIFIED — needs the ESP32
Series Datasheet or a hardware measurement.

## G-SB-07 — SCH-01002 full extraction — RESOLVED (extraction recorded; superseded status unchanged)

(S-SCH-01002, single-sheet schematic, "ESP32 XBEE SCHEMATIC", PCB-01002 R2,
dated 12/15/16. Full text + visual extraction.)

Bee-socket (XBee Connector, JM1/JM2 = CON10) mapping:
- Pin 1: +3.3V (D1 TVS 4.8V to GND) | Pin 2: **U0TXD** | Pin 3: **U0RXD** |
  Pin 4: NC | Pin 5: **CHIP_PU** (R2 10.0K pullup to VDD33) | Pin 6: NC |
  Pin 7: **GPIO0** (R1 10.0K pullup to VDD33) | Pin 8: NC | Pin 9: NC |
  Pin 10: GND | **Pins 11–20: NC** (unconnected on this prototype).
- UART mapping matches SCH-01012 (U0TXD→2, U0RXD→3, CHIP_PU→5, GPIO0→7) —
  the earlier spot-check is now fully verified.

Differences vs SCH-01012 (S-SB-SCH, per the pack's verified extraction):
1. 01002 = **discrete ESP32** (U1, 48-pin QFN) + external **FM25S32C** SPI flash
   (U2) + 40 MHz crystal (X1) + **FPIFA antenna** (ANT1) + RF receptacle (JA1);
   01012 = WROOM-32D module (integrated flash, PCB antenna).
2. Bee socket: 01002 wires only power/UART0/EN/GPIO0 (pins 1,2,3,5,7,10);
   01012 additionally routes module GPIOs to Bee pins 13–16/19/20
   (IO14→13, IO27→14, IO26→15, IO25→16, IO33→19, IO32→20 per pack).
3. 01002: GPIO0/CHIP_PU have 10K pullups, **no buttons**; power LED D2 (GRN)
   via R6 150. All ESP32 GPIOs also broken out to SMD test points
   (J2–J38; "All Red Dots are SMD Test Points").
4. 01002 SD interface: SD_DATA_0..3/SD_CLK/SD_CMD wired to test points
   (J22/J25/J16/J19/J10/J13) and the FM25S32C footprint — prototype-only.

## G-C-12 — J1850 power-up settling time — STAYS

Tried: full visual + text extraction of the J1850 sheet (S-SCH-I, "Interface
Board – J1850 PWM/VPW Interface", Sheet 13 of 16). The +12V_SW/+5V_SW switches
(Q3/Q4) have **no slew-rate control** (R13/R14 DNI); the only "timing" is the
LM317L's (U5) inherent startup into C24/C25 decoupling — no RC constant is
specified anywhere on the sheet. No settling-time spec exists in the local
sources. Stays UNVERIFIED/INFERRED — firmware delay constants remain judgment
calls, not derived values.

## G-C-10 — due_can ARDUINO152 block — VERIFIED (not a gap)

Confirmed by re-inspection: `due_can.cpp` lines 259–262, the `PIO_Configure`
block is inside `#ifdef ARDUINO152` … `#endif` and is compiled out on the M2
(the variant defines the CAN pins). Not a live conflict. Assembler: move out of
gaps.

## G-C-01 — PIOC16 "single callback slot" — CONTRADICTED (not a gap)

Confirmed by re-inspection: `WInterrupts.c` line 25 —
`static interruptCB callbacksPioC[32];` — one independent callback slot per
PIOC pin (32 slots). The claim is contradicted by S-WINT. Assembler: drop it.

---

## NEW facts discovered (not in the gap list)

1. **Buck default-ON bias:** R6 27K/R8 8.87K hold TPS54328 EN at ~2.97V from
   +12V — the +5V buck runs with no firmware involvement; pin 48 can only force
   it OFF (LOW). (S-SCH-I power-supply sheet)
2. **12VIO sink polarity:** channels 4–6 sink when the GPIO is driven **LOW**
   (active-low), channels 1–3 source when HIGH. Corroborated by M2_12VIO.cpp
   lines 836/838. Firmware driving a sink channel HIGH turns it OFF.
3. **OVER_CURRENT has no hardware pullup** — LM393 open-collector output goes
   straight to PD1; firmware must enable the SAM's internal pullup on pin 76
   or the interrupt line floats. (S-SCH-I sheet 4)
4. **S-DOCS §CPU System Pins errors:** pin 45 mislabeled "GNDUTMI" (datasheet:
   VDDCORE); pin 124 named "VDDCORE5" (typo for VDDCORE).
5. **S-DOCS §12V IO vs schematic:** docs claims "~1 amp" per channel; as-built
   fuses F2–F7 are **0.75 A**.
6. **J1850 bus protection:** F8/F9 = **36 mA** fuses on J1850+/J1850− bus lines;
   bus supply is LM317L-derived ≈7.7 V (R104 240 / R106 866 / R109 374).
   (S-SCH-I sheet 13)
7. **Two TP namespaces:** processor-board TP1–TP4 = JTAG; interface-board
   TP1_NET–TP4_NET = OBD2 bus-line test points (S-SCH-I sheet 1). Not the same nets.
8. **USART2TX (PB20) dead-ends** at the processor↔interface connector (TP5 only
   on processor board); only USART2RX (PB21) continues to J5 pin 15.
9. **Input protection chain** (S-SCH-I sheet 3, "Power Supply, Protection
   Circuit"): VIN → F1 PTC (2.6 A hold / 5.2 A trip) → D2 SMBJ14A (TVS) →
   FB1 60R ferrite → D1 B340LA (reverse) → Q1 IRFTS9342 + Q2 MMBT3906W /
   D3 MM3Z16V (16 V overvoltage cutoff) → +12V.
10. **TH8056 SOF conflict note for firmware:** the MCP2515 CLKOUT/SOF pin
    defaults to ÷8 clockout after reset — firmware must set CANCTRL.CLKEN=1 +
    CNF3.SOF=1 to get SOF pulses on SWC_SOF (pin 68). Relevant to the SWCAN
    SOF-capture design (TC7_B).

## Gaps remaining open after this pass

- G-C-06 (absolute I_SENSE/DAC current scaling — needs ZXCT1109 datasheet)
- G-C-12 (J1850 power-up settling — no source)
- G-SB-05 (sleep current — DS-WROOM has no current table)
- G-SB-02, G-SB-06, G-SB-08, G-C-08, G-C-11 (not in this worker's assignment)
- G-M2-01/G-C-09 hardware-probe half (INFERRED until probed)
