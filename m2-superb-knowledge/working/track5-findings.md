# Track 5 — rendered-schematic visual re-verification (final audit)

Method: all three PDFs rendered with `pdftoppm -png -r 175` and inspected as images
(PIL zoom/crop where labels were small). No pdftotext trust for any verdict below.
Pack claims read from `source/bee-link.yaml`, `source/m2-pins.yaml`,
`source/constraints.yaml`, `source/_meta.yaml` at `~/workspace/m2-superb-knowledge/`.

Rendered pages: SCH-01005 (processor) = 6 pages, pages map 1:1 to title-block sheets.
SCH-01006 (interface) = 16 pages, 1:1 to sheets. SCH-01012 (SuperB) = 1 page.

## Verdicts

### 1. All 20 Bee socket pins — CONFIRMED (pixel-clear)
- SCH-01005 sheet 6, J4 (Bee 1–10): 1=+3.3V, 2=XB_UART RX (R50 10.0K pullup),
  3=XB_UART TX, 4=SPI10 MISO (R20 0.0), 5=XB_nRST, 6=XB_RSSI_PWM, 7=XB_MULT4,
  8=XB_MULT5, 9=XB_MULT1, 10=DGND.
- SCH-01005 sheet 6, J5 (Bee 11–20): 11=SPI10 MOSI (R40 0.0), 12=XB_nCTS,
  13=XB_STAT, 14=XB_Vref, 15=XB_MULT2, 16=XB_nRTS, 17=SPI10 nCS0,
  18=SPI10 CLK (R16 0.0), 19=XB_MULT3, 20=XB_MULT6.
- SCH-01012 sheet 1, JM1 (1–10): 1=+3.3V, 2=TXD, 3=RXD, 4=IO19, 5=EN, 6=IO21,
  7=IO0, 8=MTCK, 9=MTDO, 10=GND. JM2 (11–20): 11=IO23, 12=IO22, 13=MTMS,
  14=IO27, 15=IO26, 16=IO25, 17=IO2, 18=IO18, 19=IO33, 20=IO32.
- SuperB WROOM-32 module pin numbers in bee-link.yaml also verified against the
  M1 symbol: TXD0=35, RXD0=34, IO19=31, EN=3, IO21=33, IO0=25, MTCK=16,
  MTDO=23, IO23=37, IO22=36, MTMS=13, IO27=12, IO26=11, IO25=10, IO2=24,
  IO18=30, IO33=9, IO32=8 — all match.
- All 20 mappings incl. v1.1.0 corrections (7/8/9/11/13/14) match. Zero errors.

### 2. J1850 pins 49–54 nets — CONFIRMED (pixel-clear), citation note
- 49 PS_J1850_9141 → net "J1850 9141 ON" (SCH-01006 sheet 4, drives Q5 2N7002W
  gate; Q3/Q4 switch +12V_SW/+5V_SW).
- 50 J1850_PWM_VPW → net "J1850_PWM_nVPW" (sheet 13, via R108 470 to Q33 BSS138PW).
- 51 J1850_PWM_RX → net "J1850_PWM_RX" (sheet 13, from U6A LM393 output).
- 52 J1850_VPW_RX → net "J1850_VPW_RX" (sheet 13, from U6B LM393 output).
- 53 J1850P_TX → net "J1850+_TX" (sheet 13, via R115 10.0K to Q34 gate → J1850+).
- 54 J1850N_TX → net "J1850-_TX" (sheet 13, via R122 1.00K to Q35 gate → J1850-).
- F8/F9 = 36mA confirmed on sheet 13.
- Note: the pack's m2-pins evidence strings use internal "S5:NN" line citations;
  the nets themselves live on SCH-01006 sheets 13 (J1850 interface) and 4
  (J1850 9141 ON). Net names all correct — no functional error.

### 3. CAN0 HSC_S / CAN1 MSC_S → TJA1051 S pins — CONFIRMED (pixel-clear)
- SCH-01006 sheet 15: U9 = TJA1051 (CAN0); HSC_S → pin 8 (S). U10 = TJA1051
  (CAN1); MSC_S → pin 8 (S). Both transceivers confirmed TJA1051.

### 4. SWCAN SOF net — CONFIRMED (pixel-clear)
- SCH-01006 sheet 16: U12 MCP2515 pin 3 = CLKOUT/SOF → net "SWC SOF".
  (Routes to SAM3X via bridge J2 pin 25, seen on SCH-01005 sheet 2.)

### 5. BUCK_nDIS → R7 → TPS54328 EN — CONFIRMED (pixel-clear)
- SCH-01006 sheet 3: BUCK_nDIS net port → R7 0.0 → U1 TPS54328 EN (pin 1).
  Straight copper, NO inverter in the path. R6 27.0K (+12V → EN node),
  R8 8.87K (EN node → DGND) default-ON divider confirmed.

### 6. V_SENSE divider — CONFIRMED (pixel-clear)
- SCH-01005 sheet 3 ("Power Source V Monitor"): VIN → R34 10.0K → R48 2.20K →
  DGND; tap → AD10 → PA6; C47 0.1uF + D2 3.3V zener to DGND. Exact match.

### 7. 12VIO channels — CONFIRMED (pixel-clear on ch1/ch4; extraction on ch2/3/5/6)
- Ch1 (sheet 6, visual): Q8 IRLML5203 high-side source, F2 0.75A, R28 100K gate
  pullup, Q9 MMBT3904 drive (R29 470, R30 1.00K, R31 10.0K), R34 100K output
  pulldown.
- Ch4 (sheet 9, visual): Q22 IRLML0060 low-side sink, F5 0.75A, R67 100K idle
  pullup to +12Vio, R74 10.0K gate pullup, R76 100K gate pulldown, Q23 stage
  (R75 470, R77 1.00K, R73 100K).
- Ch2 (sheet 7) / Ch3 (sheet 8): IRLML5203, F3/F4 0.75A, high-side.
  Ch5 (sheet 10) / Ch6 (sheet 11): IRLML0060, F6/F7 0.75A, low-side.
- No flyback diodes on any channel (visually confirmed on ch1/ch4 sheets).

### 8. EEPROM strapping — CONFIRMED, with 2 refdes typos in pack strings
- SCH-01005 sheet 6, U2 24LC32A: A0/A1/A2 → +3.3V via R13/R14/R15 10.0K ✓;
  R18/R19/R21 0.0 → DGND (left ends visually confirmed on DGND) ✓;
  WP (pin 7) → DGND via **R27 10.0K** — pack says "R37" in two places (ERROR);
  decoupling cap **C22 0.1uF** — pack says "C52" in two places (ERROR).
- The 0x50 as-built conclusion stands (0R wins over 10K). Only the reference
  designators in the pack's evidence/notes strings are wrong.

### 9. LED nets — CONFIRMED (pixel-clear)
- SCH-01005 sheet 5: DS2 RED anode +3.3V → R35 374 → DS2K; DS3 YEL → R36 1.00K
  → DS3K; DS4 YEL → R37 1.00K → DS4K; DS5 YEL → R38 1.00K → DS5K;
  DS6 GRN → R44 470 → DS6K. DS7 RGB: pin 2 = common anode +3.3V; pin 3 → R45
  1.00K → RGB_G; pin 4 → R46 1.00K → RGB_B; pin 1 → R47 1.00K → RGB_R.
  All anodes to +3.3V; cathodes switched (active-LOW). Exact match.

### 10. TJA1051 / TJA102x pin numbers — TJA1051 CONFIRMED; TJA part-number ERROR
- TJA1051 (U9/U10, sheet 15): 1=TXD, 4=RXD, 8=S, 5=Vio (+3.3V, C33/C39 0.1uF),
  3=Vcc (+5V, C34/C35 / C40/C41), 7=CANH, 6=CANL, 2=GND, 9=DGND — exact match.
- TJA102x (U7, sheet 14, zoom-verified): symbol reads **"U7 TJA1027"** —
  the pack's `tja1021-kline` constraint names it **TJA1021 (ERROR)**.
  Pin positions as listed in the pack are correct: 1=RXD (9141 K RX),
  2=SLP_N (9141 K SLP), 4=TXD (9141 K TX), 6=LIN (9141_K_BUS + C28 220pF),
  7=Vbat (+12V + C27 0.1uF), 8=INH → TP7. Symbol labels pin 3 **NC**
  (pack claims WAKE_N function there; R124 is DNI to +12V, so unpopulated —
  nuance only). TJA1027 is pin-compatible with TJA1021, so no circuit
  conclusion changes; the name is wrong.
- Also wrong: `_meta.yaml:77` PNG source name "(TJA1021 U7)". (The `_meta.yaml:187`
  v1.1.0 changelog line mentioning `tja1021-kline` is a historical record —
  leave it.)

### 11. J5 26-pin connector — CONFIRMED (pixel-clear, all 26 pins)
- SCH-01006 sheet 5, J5 HDR26: 1=GPIO1 ANA, 2=GP1, 3=SCL0, 4=SDA0, 5=GPIO2 ANA,
  6=GP2, 7=UART3 TX, 8=UART3 RX, 9=GPIO3 ANA, 10=GP3, 11=SPI0 CLK, 12=SPI0 MISO,
  13=GPIO4 ANA, 14=GP4, 15=USART2RX, 16=SPI0 MOSI, 17=GPIO5 ANA, 18=GP5,
  19=+12Vio, 20=+5V, 21=GPIO6 ANA, 22=GP6, 23=+3.3V, 24=+12V, 25=DGND, 26=DGND.
- Matches the pack's J5 table (m2-pins.yaml:1174) exactly, pin for pin.

## Errors found (2 items, 6 string locations)

### ERROR A — TJA1021 vs TJA1027 (item 10)
Rendered evidence: SCH-01006 sheet 14, U7/U8 symbols read "TJA1027" (zoom-verified).
Old value: `TJA1021` / constraint id `tja1021-kline`.
New value: `TJA1027` / constraint id `tja1027-kline`.

Ready-to-paste fix for `source/constraints.yaml` (lines ~428-436):
```yaml
  - id: "tja1027-kline"
    name: "TJA1027 (U7) K-line transceiver pinout"
    value: "RXD=9141 K RX (pin 1), SLP_N=9141 K SLP (pin 2), NC/WAKE_N->+12V via R124 DNI (pin 3), TXD=9141 K TX (pin 4), LIN=9141_K_BUS (pin 6) + C28 220pF, Vbat=+12V (pin 7) + C27 0.1uF, INH->TP7 test point (pin 8)"
    unit: null
    immutable: null
    evidence:
      - {source: S-PNG-ISO9141, ref: "U7 TJA1027 (schematic symbol, zoom-verified — not TJA1021); all pin labels; R124 DNI to +12V; TP7 TP_SMT", status: VERIFIED}
    status: VERIFIED
    notes: "v1.2.1 correction: pack previously named TJA1021; SCH-01006 sheet 14 symbols read TJA1027 (U7/U8). TJA1027 is pin-compatible with TJA1021; no circuit conclusion changes."
```
And fix `source/_meta.yaml` line 77 PNG source name:
old: `name: "ISO9141_schematic.png — M2 ISO 9141 / LIN Interface (TJA1021 U7)"`
new: `name: "ISO9141_schematic.png — M2 ISO 9141 / LIN Interface (TJA1027 U7)"`
(Leave the v1.1.0 changelog line 187 as-is — historical record.)

### ERROR B — EEPROM WP resistor + decoupling cap refdes typos (item 8)
Rendered evidence: SCH-01005 sheet 6 (zoom-verified): WP (U2 pin 7) → DGND via
**R27 10.0K**; Vcc decoupling = **C22 0.1uF**.

Fix 1 — `source/constraints.yaml`, eeprom-strapping evidence:
old: `{source: S-PNG-EEPROM, ref: "U2 24LC32A; A0/A1/A2 -> +3.3V via R13/R14/R15 10.0K; R18/R19/R21 0R to DGND; WP->DGND via R37 10.0K", status: VERIFIED}`
new: `{source: S-PNG-EEPROM, ref: "U2 24LC32A; A0/A1/A2 -> +3.3V via R13/R14/R15 10.0K; R18/R19/R21 0R to DGND; WP->DGND via R27 10.0K", status: VERIFIED}`

Fix 2 — `source/constraints.yaml`, eeprom-strapping notes:
old: `notes: "Schematic pullups alone would give 0x57, but as-built R18/R19/R21 0R to DGND win (0R < 10K) => 0x50. Removing R18/R19/R21 would strap 0x57. WP tied low = writes enabled. C52 0.1uF decoupling."`
new: `notes: "Schematic pullups alone would give 0x57, but as-built R18/R19/R21 0R to DGND win (0R < 10K) => 0x50. Removing R18/R19/R21 would strap 0x57. WP tied low = writes enabled. C22 0.1uF decoupling."`

Fix 3 — `source/m2-pins.yaml` (SDA1/SCL1 entry notes, ~line 1147):
old: `WP->DGND via R37 10K (writes enabled)`
new: `WP->DGND via R27 10K (writes enabled)`

Fix 4 — `source/m2-pins.yaml` (SDA1/SCL1 entry evidence, ~line 1159):
old: `{source: S-PNG-EEPROM, ref: "U2 24LC32A; SCL pin 6 -> SCL1; C52 0.1uF decoupling", status: VERIFIED}`
new: `{source: S-PNG-EEPROM, ref: "U2 24LC32A; SCL pin 6 -> SCL1; C22 0.1uF decoupling", status: VERIFIED}`

## UNVERIFIABLE-VISUALLY
- R124 resistance value: the sheet prints "R124 / DNI" with no value next to it
  at 175 DPI. Refdes (R124), DNI status, and +12V connection are clear; the
  "10.0K" in the pack's evidence string could not be visually confirmed
  (check BOM for the value).
- TJA1027 pin 3: datasheet function is WAKE_N; Macchina's symbol labels it NC.
  With R124 DNI the pin is unconnected either way — no functional impact.

## Confidence notes
- Pixel-clear (no interpretation needed): items 1, 3, 4, 5, 6, 8, 9, 11;
  item 2 nets; item 7 channels 1 & 4; item 10 TJA1051 pins and U7/U8 part number.
- Required interpretation: item 7 channels 2/3/5/6 (same sheet template, read
  via text extraction: part numbers, fuse refdes, and 0.75A values); item 10
  pin-3 label (NC vs WAKE_N — resolved via DNI status).
- Be adversarial result: I found 2 real errors (TJA1021→TJA1027 naming in 2
  files; R37/C52→R27/C22 refdes typos in 2 files). Everything else verified
  exact, including all v1.1.0 Bee-pin corrections and the full J5 table.
