# Track 1 findings — G-C-06: I_SENSE absolute current scaling

Date: 2026-10-05
Worker: Track 1 (subagent)
Status verdict: **RESOLVED** (theoretical scaling derived from primary sources; see
caveats §6 — per-unit tolerance stack ±4.8% worst-case / ±2.5% RSS, plus a
sub-1A linearity caveat. Empirical per-unit calibration, as M2_12VIO does, is
still the recommended way to absorb unit-to-unit spread.)

## 1. Datasheet retrieved

- Canonical product page: https://www.Diodes.com/part/view/ZXCT1109?BackID=9949
  (Diodes Incorporated — "ZXCT1109: Low Power High-Side Current Monitor")
- Document actually read: **DS35033 Rev. 3 - 2, July 2011**,
  "ZXCT1107/1109/1110 — LOW POWER HIGH-SIDE CURRENT MONITORS" (16 pp),
  via https://uploadcdn.oneyac.com/attachments/files/brand_pdf/diodesincorporated/5D/27/ZXCT1107_10.pdf
- Cross-check: ZXCT1107Q / ZXCT1109Q / ZXCT1110Q datasheet (March 2014) electrical
  characteristics, which tabulates the transconductance explicitly for the 1109Q
  family.
- Retrieval date: 2026-10-05. Evidence ID: **S-WEB-ZXCT1109**.

## 2. ZXCT1109 transfer characteristic (quoted)

DS35033 Rev. 3-2, **p.3 "Electrical Characteristics
(TA = 25°C, VS+ = 20V, VSENSE = 100mV, RGAIN = 0 unless otherwise stated)"**,
section "ZXCT1107, ZXCT1109":

- I_OUT (output current) at V_SENSE = 100 mV: **min 394 / typ 408 / max 422 µA**
- I_OUT at V_SENSE = 200 mV: typ 810 µA (min 787 / max 832)
- I_OUT at V_SENSE = 500 mV: typ 2.015 mA (min 1.965 / max 2.064)
- I_OUT-TC (output current temperature coefficient): 370 ppm/°C, full range

DS35033 Rev. 3-2, **p.4** (same silicon family table), and the March 2014
ZXCT1107Q/1109Q/1110Q datasheet "Electrical Characteristics":

- **G_T transconductance**, V_SENSE = 10 mV to 150 mV: **min 3.928 / typ 4 /
  max 4.072 mA/V** at +25°C (3.9 @ −40°C, 4.08 @ +125°C)
- G_E transconductance error: **±1.8%** at +25°C
- G_T-TC: 265 ppm/°C
- Note 8: **"For V_SENSE > 10 mV, the internal voltage-current converter is
  fully linear."**
- I_OO output offset current (Q datasheet): **0 ±4 µA** at V_SENSE = 10 mV

DS35033 Rev. 3-2, **p.2 "Recommended Operating Conditions"**:

- V_SENSE differential sense input range (V_S+ − V_S−): **0 to 0.5 V**
- ZXCT1107/9 output voltage range: **0 to V_S+ − 2.5 V**
  (Note 4: pin 1 (OUT) doubles as the substrate connection.)

Transfer law used: **I_OUT = G_T × V_SENSE**, G_T = 4 mA/V typ (±1.8%).

## 3. Circuit values (local sources — no guessing)

From the already-VERIFIED `isense-topology` constraint (S-SCH-I, interface-board
current-sense sheet) and BOM-PCB-01016 R1:

| Element | Value | Tolerance | Source |
|---|---|---|---|
| R18 (sense resistor) | 0.010 Ω, 0805 | ±1% | BOM-PCB-01016 R1 ("RES SMD 0.01 OHM 1% 1/4W 0805", Yageo PF0805FRM7W0R01L) |
| R25 (OUT → DGND) | 22.1 kΩ, 0402 | ±1% | BOM-PCB-01016 R1 ("RES SMD 22.1K OHM 1% 1/16W 0402") |
| R22 (series to ADC) | 10.0 kΩ, 0402 | ±1% | BOM-PCB-01016 R1 |
| D4 | 3.3 V zener clamp on ADC-side node | — | S-SCH-I |
| C20 | 22 pF differential filter | — | S-SCH-I |
| Comparator | U3A LM393, IN− = 'I Sense 12Va' (pre-R22 node), IN+ = DAC1 | — | S-SCH-I |
| ADC input | PB17 / ADC channel 10 (Arduino pin 93), 'I SENSE 12V' | — | pack (VERIFIED) |
| DAC threshold | DAC1 = PB16 (Arduino pin 95) | — | pack (VERIFIED) |

ADC reference verified from primary sources (S-SCH-P + S-SAM3X):

- SCH-01005 R3 **Sheet 3** (visual read of the PDF): **ADVREF (pin 75) = +3.3 V
  rail** via L3 30R ferrite bead with C6/C2 decoupling to DGND. (VDDANA pin 73
  is separately filtered via L1 30R + C1.)
- SAM3X datasheet Atmel-11057C §45.7: ADC conversion range is **0 V to ADVREF**;
  Table 45-38 "Analog Inputs": input leakage **I_lkg = ±0.5 µA max**, C_i = 8 pF;
  Table 45-37: max source impedance for 12-bit conversion = **135 kΩ**
  (@ fADC = 2 MHz) — the ~6.9 kΩ Thevenin source (22.1K‖10K) is far inside this,
  so the 10K series resistor causes **no sampling error**; its only DC effect
  is the leakage drop (≤ 0.5 µA × 10 kΩ = 5 mV worst-case, typically negligible).
- LD39200 datasheet (S-PSU family): output accuracy **±1% @ 25°C, ±2% full
  temperature range** — this is the absolute-accuracy floor of the ADC reference.
- SAM3X §45.9, Table 45-44 "Analog Outputs": DAC voltage range
  **V_OR = (1/6) × V_ADVREF to (5/6) × V_ADVREF** → **0.55 V to 2.75 V** with a
  3.3 V reference.

## 4. Step-by-step derivation (nominal, 25°C)

1. Sense voltage: **V_sense = I_bus × R18 = I × 0.010 Ω**
2. ZXCT1109: **I_OUT = G_T × V_sense = 0.004 A/V × V_sense**
3. 'I Sense 12Va' node: **V_node = I_OUT × R25 = I_OUT × 22 100 Ω**
4. Combined gain: 0.010 × 0.004 × 22 100 = **0.884 V/A**
   → 1.000 A of +12Vio bus current produces **0.884 V** at 'I Sense 12Va'.
5. ADC: 12-bit, 0–3.3 V → LSB = 3.3 / 4096 = **0.8057 mV**
6. **mA per ADC LSB = 0.8057 mV / 884 mV/A = 0.911 mA/LSB**
   (assumption: V_adc ≈ V_node; see §6 for the second-order terms)
7. Full-scale: 4095 × 0.911 mA = **3732 mA ≈ 3.73 A**
8. Clamp cross-check: 3.3 V / 0.884 V/A = **3.733 A** — the D4 3.3 V zener clamp
   and ADC full-scale coincide at ≈3.73 A. Above this the ADC reads a saturated
   4095; overload magnitude is not resolvable.
9. Sanity checks at full scale: V_sense = 37.3 mV — inside the 10–150 mV linear
   G_T band and the 0–500 mV operating range ✓. I_OUT = 149 µA ✓.
   V_OUT compliance: 3.3 V ≤ V_S+ − 2.5 V holds for any V_S+ ≥ 5.8 V (automotive
   9–16 V) ✓.

## 5. Comparator trip derivation

Trip occurs when V('I Sense 12Va') = V_DAC1 (same chain, pre-R22 node):

**I_trip (A) = V_DAC1 (V) / 0.884 = 1.131 × V_DAC1**

- DAC1 usable range 0.55–2.75 V → hardware trip window **0.62 A – 3.11 A**
  (0.55 × 1.131 = 0.622 A; 2.75 × 1.131 = 3.111 A).
- Trip setting resolution: one DAC LSB (0.806 mV) = **0.91 mA**.
- The comparator watches the pre-R22 node, so the trip current is independent
  of R22 and of ADC errors — it depends only on G_T, R18, R25, and the DAC
  output (which is itself referenced to ADVREF, so I_trip scales with the
  3.3 V rail).

## 6. Caveats and tolerance stack (do not overclaim)

- **Tolerance stack @ 25°C:** G_T ±1.8% + R18 ±1% + R25 ±1% + Vref ±1% =
  **±4.8% worst-case sum, ±2.5% RSS**. Temperature adds G_T drift
  (265–370 ppm/°C) and widens Vref to ±2%.
- **Sub-1 A linearity caveat:** G_T is specified linear for V_sense > 10 mV,
  i.e. above **≈1.0 A** bus current. Below that, the datasheet only guarantees
  the offset spec I_OO = ±4 µA → ±4 µA × 22.1 kΩ = ±88 mV ≈ **±100 mA
  equivalent offset uncertainty** at the node. Readings below ~1 A carry this
  extra offset term on top of the tolerance stack.
- **Second-order DC terms** (all small vs the stack): ADC input leakage through
  R22 (≤ ±5 mV worst-case, typically negligible); D4 zener sub-breakdown
  leakage at the ADC node; LM393 IN− input bias current through R25 (µA-scale
  × 22.1 kΩ = sub-mV to few-mV). The nominal derivation treats V_adc = V_node.
- The 3.3 V "reference" is the LD39200 power rail, not a precision reference;
  the ±1% rail tolerance is the dominant reference error. This is exactly why
  the M2_12VIO library calibrates empirically against a multimeter — that
  practice remains sound and recommended per unit.
- Headroom note for firmware: six 0.75 A 12VIO channels can theoretically draw
  4.5 A > 3.73 A full-scale, so a fully-loaded rail will saturate the ADC at
  4095. The comparator (unclamped node, trip ≤ 3.11 A) still functions as the
  over-current detector in that region.

**Verdict: G-C-06 is RESOLVED** for the theoretical scaling (volts-per-amp and
DAC-volts-to-trip-current are now derived from the ZXCT1109 datasheet plus
schematic/BOM values). What remains is bounded component tolerance and the
sub-1 A offset caveat — both stated above — not missing information.

## 7. Ready-to-paste YAML snippet for source/constraints.yaml

```yaml
  - id: "isense-scaling"
    name: "I_SENSE absolute current scaling (volts-per-amp)"
    value: "0.884 V/A nominal at 'I Sense 12Va' (typ, 25C) = I x 0.010R x 4mA/V x 22.1K; 0.911 mA per ADC LSB (12-bit, ADVREF=3.3V); full-scale 4095 = 3.73 A (coincides with D4 3.3V clamp); comparator trip I(A) = 1.131 x V_DAC1, hardware trip window 0.62-3.11 A (DAC1 range 0.55-2.75V)"
    unit: null
    immutable: false
    evidence:
      - {source: S-WEB-ZXCT1109, ref: "DS35033 Rev. 3-2 (Jul 2011) p.3: I_OUT 394/408/422 uA @ Vsense=100mV (ZXCT1107/1109); p.4: GT 3.928/4/4.072 mA/V @25C, Vsense 10-150mV, GE +/-1.8%; p.2: Vsense range 0-0.5V; ZXCT1107Q/1109Q/1110Q datasheet (Mar 2014): GT typ 4 mA/V for the 1109Q family; I_OO 0 +/-4 uA @ Vsense=10mV", status: VERIFIED}
      - {source: S-SCH-I, ref: "current-sense sheet values: R18 0.010R, R25 22.1K, R22 10.0K, D4 3.3V clamp, C20 22pF, LM393 IN- on 'I Sense 12Va' node", status: VERIFIED}
      - {source: S-SCH-P, ref: "SCH-01005 R3 Sheet 3: ADVREF (pin 75) = +3.3V rail via L3 30R ferrite + C6/C2 decoupling", status: VERIFIED}
      - {source: S-SAM3X, ref: "Atmel-11057C Table 45-38: ADC Ilkg +/-0.5uA max; Table 45-37: ZSOURCE 135k @2MHz 12-bit (10K series OK); Table 45-44: DAC VOR = 1/6..5/6 x VADVREF", status: VERIFIED}
    status: VERIFIED
    notes: "Resolves G-C-06 (theoretical scaling). Tolerance stack @25C: GT +/-1.8% + R18/R25 +/-1% (BOM-PCB-01016 R1) + Vref +/-1% (LD39200) = +/-4.8% worst-case, +/-2.5% RSS. Below ~1.0A bus (Vsense<10mV) the V-I converter is not guaranteed linear: add I_OO +/-4uA x 22.1K = +/-88mV (~+/-100mA) offset uncertainty. R22 10K causes no sampling error (source Z ~6.9K << 135K allowed); DC drop is ADC leakage only (+/-5mV max, typ negligible). D4 clamp and ADC full-scale coincide at ~3.73A: readings saturate at 4095 above that; overload magnitude not resolvable. Comparator sees the pre-R22 node, so trip math is independent of R22/ADC. Per-unit empirical calibration (as M2_12VIO does) still recommended to absorb unit spread."
```

Note for the coordinator: the task asked for two evidence entries
(S-WEB-ZXCT1109 + S-SCH-I); I added S-SCH-P and S-SAM3X entries because the
ADVREF=3.3V fact and the ADC/DAC characteristics are load-bearing parts of the
derivation — drop or keep them at merge time. S-WEB-ZXCT1109 is a new evidence
ID that will need registering in the pack's source-ID list.

## 8. Validation-question proposal

Q: "An ADC reading of 1098 on Arduino pin 93 (PB17/ADC10, 'I SENSE 12V')
corresponds to what +12Vio bus current, nominal?"

Expected answer (derivable from generated artifacts): 1098 × 0.911 mA/LSB =
1000.7 mA ≈ **1.00 A nominal** (±4.8% worst-case tolerance band → 0.95–1.05 A;
note the reading sits right at the ~1.0 A edge of the guaranteed-linear band,
so the sub-1 A offset caveat applies just below it).

(Bonus check the same artifacts answer: setting DAC1 to 1.50 V programs the
LM393 over-current trip at 1.50 × 1.131 = **1.70 A**.)
