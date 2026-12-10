# M2/SuperB Knowledge Pack — Canonical YAML Format (the contract)

`source/*.yaml` is the single source of truth. Everything under `generated/` is
rebuilt from it by `scripts/build.py` and must never be hand-edited.
`schemas/*.json` are JSON Schema files that `build.py` validates every source
file against; the build fails loudly on any violation.

## Evidence

Every fact carries evidence. An evidence entry is:

```yaml
evidence:
  - source: S-VARCPP        # MUST exist in source/_meta.yaml sources[]
    ref: "variant.cpp:192"  # location inside the source
    status: VERIFIED        # VERIFIED | UNVERIFIED | INFERRED
```

- **VERIFIED** — confirmed in a primary source; source and location cited.
- **UNVERIFIED** — could not be confirmed in any primary source; never guessed.
- **INFERRED** — reasoned from verified nets/signal names; not probed on hardware.

Every record also has a top-level `status` with the same three values (the
overall confidence of that record).

### `grade` (software components only, v1.5.53)

The coarse `status` field cannot express *how* a fact was verified, and all
61 software components carry `status: VERIFIED` even where the prose grade is
weaker (e.g. the WD-1994 KWP2000 physical-layer component, the
SECONDARY-VENDOR DoIP ComParams component). Each software component therefore
also carries a structured `grade` field (`schemas/software.schema.json`,
optional, type string) holding the overview grade verbatim where stated,
otherwise first-grade-token majority (see the assignment rule below). `scripts/build.py` copies the component grade onto
every RAG chunk generated from that component (overview, API, init, quirk,
and component-gap chunks), alongside the unchanged `status` field — so a chunk
reads `status: VERIFIED` plus e.g. `grade: WD-1994`. Non-software chunks
carry no `grade` key.

Component-level grade values in use (v1.5.62): `VERIFIED`,
`VERIFIED-against-ISO-11898-1:2024`, `VERIFIED-against-ISO-11898-3:2006`,
`VERIFIED-against-ISO-11898-4:2004`, `VERIFIED-against-ISO-13400-2:2019`,
`VERIFIED-against-ISO-14229-3:2022`, `VERIFIED-against-ISO-14229-5:2022`,
`VERIFIED-against-ISO-14229-6:2013`, `VERIFIED-against-ISO-14229-7:2022`,
`VERIFIED-against-ISO-14230-2:2016 (doc88 preview)`,
`VERIFIED-against-ISO-14230-4:2000`, `VERIFIED-against-SAE-J1939-03-2021`,
`VERIFIED-against-ISO-15031-5:2006`,
`VERIFIED-via-OBDb`, `WD-1994`,
`SECONDARY-VENDOR`, and six split grades naming both halves:
`SECONDARY-TUTORIAL / INFERRED`, `VERIFIED / INFERRED`,
`VERIFIED-via-GM-DOC / INFERRED`, `VERIFIED-against-ISO-15031-5:2006
($00–$0A) / SECONDARY (post-2006 parts)`,
`VERIFIED-against-ISO-15031-5:2006 (Modes 03/07) / SECONDARY (Mode 0A)`,
`VERIFIED-against-ISO-13400-1:2011 / VERIFIED-against-ISO-13400-3:2016 /
VERIFIED-against-ISO-13400-4:2016`.
Entry-level prose carries a wider grade vocabulary (e.g. `DIRECT-2016`,
`PREVIEW-2021`, `IMPL-CORROBORATED`, `VERIFIED-via-S-ELM327-DS`,
`VERIFIED-against-ISO-14229-1:2013`, `VERIFIED-against-ISO-14229-1:2020`,
`VERIFIED-against-ISO-14229-2:2021`, `VERIFIED-against-ISO-15031-6`,
`VERIFIED-against-J1979`, `SECONDARY`, `SECONDARY-TUTORIAL`,
`DRAFT-INFERRED`); see README.md Evidence for the full list.

Assignment rule (plumbing only — no re-grading): (A) the overview states one
grade for the component → that grade verbatim; (B) the overview's grade
sentence is explicitly split between two grades (by entry range, mode, or
part) → a compound naming both halves; (C) otherwise the first-grade-token
majority across the component's API entries (`VERIFIED` for library/datasheet
audits whose entries carry no grade token). Note on (B): a compound half may
also be sourced from API-entry grade tokens when the overview states only one
half — e.g. the J1962 DLC manufacturer pinout variants component, where
INFERRED is explicit in the overview and SECONDARY-TUTORIAL comes from the
component's API-entry grade tokens.

## Files

### `source/_meta.yaml`
Pack version, date, method, the evidence-label definitions, and the
primary-source catalog. Every `evidence[].source` used anywhere MUST have an
entry here.

### `source/m2-pins.yaml`
- `global_facts`: MCU, clocks, pin counts, ADC defaults, each with evidence.
- `pins[]`: one entry per Arduino pin 0–95, in order: `arduino_pin`,
  `sam3x_port_pin` (e.g. `PA8`), `name`, `primary_function`,
  `alternate_functions[]`, `board_net`, `init_state` (or null), `evidence[]`,
  `status`, `notes` (or null).
- `pseudo_pins[]`: Arduino pins 96–107. These are **NOT physical pins** —
  peripheral-mask combos for `PIO_Configure()`. Every entry carries a `warning`
  telling code generators never to emit them as pin numbers.
- `serial_ports[]`: `arduino_object`, `sam_peripheral`, `tx_pin`, `rx_pin`,
  `use`, `evidence[]`.

### `source/superb-pins.yaml`
- `module` / `soc`: `ESP32-WROOM-32D` / `ESP32-D0WD`.
- `module_pins[]`: 39 entries, `wroom32d_pin` 1–39: `esp32_gpio` (or null),
  `board_net`, `function`, `evidence[]`, `status`, `notes`.
- `test_points[]`, `led` (GPIO26, active-high), `flash` (`size_mb: 4`,
  confirmed), `wireless`, `usb` (`present: false`), `power`, `strapping[]`.

### `source/bee-link.yaml`
- `uart`: the M2↔SuperB link — baud (115200), both endpoints, the crossover
  description, and the AT-firmware UART note.
- `mappings[]`: 20 entries, `bee_pin` 1–20: both sides' nets, `superb_gpio`,
  `m2_arduino_pin`, `signal`, `evidence[]`, `status`, `notes`.
- `flashing`: the USB-adapter procedure, the M2-passthrough procedure, and the
  recorded **discrepancy** (M2 XBee pin 7 = NC, so the documented M2 button
  sequence cannot assert IO0-low-at-reset).
- `pinout_note`: Macchina's Bee pinout intentionally differs from the Digi
  XBee standard.

### `source/conflicts.yaml`
- `tc_numbering_note`: SAM3X TC2 channels 6/7/8 = Arduino-style TC6/TC7/TC8.
- `conflicts[]`: `id` (C1…), `resource`, `claimants[]`, `nature`, `severity`
  (CRITICAL/HIGH/MEDIUM/LOW), `m2_pins[]` / `superb_gpios[]` (for
  cross-reference checks), `evidence[]`, `status`, `notes`, `claim_assessment`
  (used for C10's non-conflict clarification and C12's CONTRADICTED claim).
- `invariants[]`: `id` (INV-…), `rule` (testable assertion), `test` (how to
  check it), `evidence[]`, `status`. Includes INV-DUECAN-EN: always pass 255
  for the due_can enable pin (library defaults 50/48 stomp J1850_PWM_VPW and
  the +5V buck enable).

### `source/constraints.yaml`
- `constraints[]`: `id` (slug), `name`, `value`, `unit` (or null),
  `immutable` (true/false/null), `evidence[]`, `status`, `notes`.
  Covers: Bee UART 115200 (immutable — project contract), CAN/SWCAN/J1850/LIN
  bitrates, voltage rails + regulators, flash/RAM sizes.
- `obd2_connector[]`: the 16-pin under-dash connector, `pin` 1–16, `net`,
  `function`, `evidence[]`, `status`.

### `source/gaps.yaml`
Everything UNVERIFIED, one entry per gap: `id` (G-M2-…, G-SB-…, G-C-…),
`title`, `detail`, `status`, `verification` (what would verify it),
`source_file`. Gaps are never dropped or silently resolved.

## What `scripts/build.py` does

1. Parses all `source/*.yaml`.
2. Validates each against `schemas/*.json` (fails loudly on violation).
3. Cross-reference checks (fail loudly):
   - every `evidence[].source` exists in `_meta.yaml`'s source catalog;
   - every `conflicts[].m2_pins` entry exists in `m2-pins.yaml`;
   - every `conflicts[].superb_gpios` entry exists in `superb-pins.yaml`;
   - every `bee-link` `m2_arduino_pin` exists in `m2-pins.yaml`;
   - every `bee-link` `superb_gpio` exists in `superb-pins.yaml`.
4. Writes `generated/json/`: one JSON per source file, plus `index.json`
   (pack manifest) and `pin-lookup.json` (keyed by M2 arduino_pin, SuperB
   gpio, and WROOM module pin).
5. Writes `generated/wiki/`: human-readable Markdown with evidence citations
   (`index.md`, `m2-pins.md`, `superb-pins.md`, `bee-link.md`, `conflicts.md`,
   `constraints.md`, `gaps.md`).
6. Writes `generated/rag-chunks.jsonl`: one self-contained chunk per
   pin/conflict/constraint/invariant/gap —
   `{"id","title","text","evidence","status","source_file"}` (software chunks
   additionally carry `"grade"`, the component's structured evidence grade;
   see Evidence above) — where `text`
   stands alone (includes the full pin identity, e.g. "M2 Arduino pin 49 =
   SAM3X PB5 = PS_J1850_9141…").
7. Runs the 24-question validation test against the generated artifacts and
   writes `generated/wiki/validation.md` with pass/fail per question.
