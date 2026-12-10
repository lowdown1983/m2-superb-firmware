# Track 4 findings — G-SB-05: SuperB "sleep current < 5 µA" (DOC-SB claim)

Date of research: 2026-10-05. Only Espressif primary sources used; no old v2.6.x/v1.6.0/Pass-7 material consulted.

## Documents consulted (evidence IDs proposed below)

1. **ESP32-WROOM-32D & ESP32-WROOM-32U Datasheet, Version 2.8** (Espressif)
   - URL: https://www.espressif.com/sites/default/files/documentation/esp32-wroom-32d_esp32-wroom-32u_datasheet_en.pdf
   - Key finding: **v2.8 is still the latest revision Espressif serves** as of 2026-10-05 — there is no v3.x. The official file fetched from espressif.com today is stamped "Version 2.8" and the module is marked "Not Recommended For New Designs (NRND)". Proposed evidence ID: **S-WEB-15**.
2. **ESP32 Series Datasheet, Version 5.3** (Espressif) — the "ESP32 Series Datasheet" that DS-WROOM defers to
   - URL: https://www.espressif.com/sites/default/files/documentation/esp32_datasheet_en.pdf
   - Section: §4.3 "RTC and Low-Power Management", Table 4-2 "Power Consumption by Power Modes" (p. 30). Proposed evidence ID: **S-WEB-16**.

## Exact spec numbers

**DS-WROOM v2.8, §5.4 "Current Consumption Characteristics" — still contains NO numbers in the latest revision:**
"Owing to the use of advanced power-management technologies, the module can switch between different power modes. For details on different power modes, please refer to Section RTC and Low-Power Management in ESP32 Series Datasheet."
The local v2.8 copy was already the current revision; the "dead end" was the document, not its age.

**ESP32 Series Datasheet v5.3, Table 4-2 "Power Consumption by Power Modes" (CHIP-LEVEL, ESP32-D0WD):**
- Deep-sleep, ULP coprocessor powered up: 150 µA
- Deep-sleep, ULP sensor-monitored pattern: 100 µA @1% duty
- Deep-sleep, RTC timer + RTC memory: **10 µA**
- Hibernation, RTC timer only: **5 µA**
- Power off (CHIP_PU low): 1 µA
- Features bullet (p. 4): "Power consumption in Deep-sleep mode is 10 µA"
- Hibernation definition (§4.3): internal 8 MHz oscillator and ULP coprocessor disabled, RTC recovery memory powered down; only one RTC timer on the slow clock and some RTC GPIOs active.

**Module-level loads beyond the bare chip** (DS-WROOM v2.8 §7 module schematic): the WROOM-32D contains a 4 MB SPI flash (U3) on the module's 3V3 rail, a 40 MHz crystal, and ESD protection. No module-level sleep-current number is published by Espressif anywhere.

## VERDICT: RESOLVED — claim QUALIFIED (not confirmed, not flatly refuted)

1. The "< 5 µA"-class figure exists in Espressif's specs only as the **hibernation-mode, chip-level** number: **5 µA (RTC timer only, RTC recovery memory powered down)**. Hibernation is a distinct, weaker power mode than deep sleep.
2. In **actual deep sleep** (RTC timer + RTC memory, the mode that retains Wi-Fi/BT connection data in RTC memory): **10 µA chip-level — 2× the claim**. The DOC-SB claim as applied to "deep sleep" is REFUTED at chip level.
3. Strictly, "5 µA" is not "< 5 µA"; the claim is borderline even for hibernation.
4. **Chip vs module**: every Espressif number above is chip-level (ESP32-D0WD). The WROOM-32D module adds a 4 MB SPI flash and other loads on the 3V3 rail; Espressif publishes no module-level figure, so a **module/board-level "< 5 µA" cannot be confirmed from any Espressif document**. Reaching ~5 µA at the module would additionally require firmware to put the SPI flash into deep power-down (~1 µA class) — not a hardware-guaranteed figure.
5. Net: DOC-SB's "< 5 µA" most plausibly paraphrases Espressif's 5 µA hibernation figure, but as written it is only true in hibernation mode at the chip level, and is false for deep sleep. A hardware current measurement (G-SB-05's other verification path) remains the only way to establish the SuperB *board*-level number.

## Ready-to-paste YAML (recommended placement: `superb-pins.yaml` → `power:` section)

`superb-pins.yaml` is preferred over `constraints.yaml`: this is a qualified hardware power fact with per-claim evidence, not a cross-cutting design constraint. Append under the existing `power:` block (after the `module_voltage_range` entries, lines ~445–451):

```yaml
  sleep_current_claim:
    claim: "DOC-SB states SuperB sleep current < 5 uA"
    finding: "QUALIFIED, not verified: Espressif's 5 uA-class number is the chip-level HIBERNATION figure (RTC timer only, 5 uA, RTC memory powered down) — not deep sleep. True deep sleep (RTC timer + RTC memory) is 10 uA chip-level, 2x the claim. Espressif publishes no module-level number; the WROOM-32D adds a 4 MB SPI flash on the 3V3 rail, so a module/board-level < 5 uA cannot be confirmed from Espressif docs and would require flash deep power-down in firmware."
    numbers:
      deep_sleep_ulp_on: "150 uA"
      deep_sleep_ulp_sensor_monitored: "100 uA @1% duty"
      deep_sleep_rtc_timer_and_memory: "10 uA"
      hibernation_rtc_timer_only: "5 uA"
      power_off_chip_pu_low: "1 uA"
    module_datasheet: "DS-WROOM v2.8 is the latest Espressif revision as of 2026-10-05 (module NRND); §5.4 still has no numbers and defers to the chip datasheet"
    evidence:
      - {source: S-WEB-15, ref: "DS-WROOM v2.8 §5.4 'Current Consumption Characteristics' — no numbers, defers to ESP32 Series Datasheet; §7 module schematic shows 4 MB SPI flash (U3) on module 3V3 rail", status: VERIFIED}
      - {source: S-WEB-16, ref: "ESP32 Series Datasheet v5.3 §4.3 Table 4-2 'Power Consumption by Power Modes' p.30 — hibernation (RTC timer only) 5 uA; deep-sleep (RTC timer + RTC memory) 10 uA; power-off 1 uA; all chip-level (ESP32-D0WD)", status: VERIFIED}
    status: QUALIFIED
```

New `_meta.yaml` evidence entries to add (web evidence section, after S-WEB-14):

```yaml
  - id: S-WEB-15
    name: "Espressif ESP32-WROOM-32D & ESP32-WROOM-32U Datasheet v2.8 — latest revision served by Espressif as of 2026-10-05 (module NRND); §5.4 has no current numbers (retrieved 2026-10-05)"
    path: "https://www.espressif.com/sites/default/files/documentation/esp32-wroom-32d_esp32-wroom-32u_datasheet_en.pdf"
  - id: S-WEB-16
    name: "Espressif ESP32 Series Datasheet v5.3 — §4.3 Table 4-2 'Power Consumption by Power Modes' p.30: hibernation 5 uA, deep-sleep (RTC memory) 10 uA, power-off 1 uA, all chip-level (retrieved 2026-10-05)"
    path: "https://www.espressif.com/sites/default/files/documentation/esp32_datasheet_en.pdf"
```

`gaps.yaml` G-SB-05 update: change `status: UNVERIFIED` → `status: QUALIFIED` and append to `detail`: "Resolved by Track 4 web research 2026-10-05 (see working/track4-findings.md): the < 5 uA figure is the chip-level HIBERNATION number (5 uA), not deep sleep (10 uA); no module-level Espressif number exists. Only a hardware measurement can establish the SuperB board-level figure."

## Validation-question proposal (for the pack's validation set)

"Does the pack's sleep-current entry distinguish chip-level (ESP32-D0WD) from module-level (WROOM-32D, incl. 4 MB SPI flash) figures, and does it state that the 5 µA figure is hibernation mode (RTC memory powered down), NOT deep sleep (10 µA with RTC memory retained)?"

## Caveats

- The DOC-SB claim itself was not re-read in this track (taken from gaps.yaml/working notes as "Sleep current < 5 µA"); if DOC-SB explicitly says "deep sleep", the claim is refuted at chip level and the verdict should be worded accordingly.
- Numbers are Espressif "typical" spec values at 25 °C; real silicon and the SuperB board will differ. No newer module datasheet revision exists to change §5.4.
