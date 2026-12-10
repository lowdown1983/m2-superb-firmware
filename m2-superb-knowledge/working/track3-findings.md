# Track 3 findings — BOM component inventory (M2 Processor + Interface boards)

Status: drafts written, not yet merged. Coordinator merges into source/, schemas/, build.py, _meta.yaml.
Date: 2026-10-05. Standing rule honored: no v2.6.x specs, v1.6.0 YAML, audit reports, or Pass 7 files used.

## 1. Source files and board identity

Primary sources (these two CSVs were transcribed):
- `~/workspace/user/files/datasheets_j1850/Sources/BOM-PCB-01015 R1.csv` → **PCB-01015 R1 = M2 Processor board**
- `~/workspace/user/files/datasheets_j1850/Sources/BOM-PCB-01016 R1.csv` → **PCB-01016 R1 = M2 Interface board**

Board identity verification (from CSV contents + sibling files, not assumed from filenames alone):
- 01015 contains the ATSAM3X8EA MCU (U1), 12 MHz + 32.768 kHz crystals, 24LC32AT EEPROM,
  LD39200 3.3 V regulator, USB micro-AB connector, SD card socket, and the two 36-position
  board-to-board receptacles (J1/J2) — consistent with the Processor board.
- 01016 contains the OBD-II connector (J1), CAN transceivers TJA1051 ×2 (U9/U10),
  TH8056 single-wire CAN (U11), MCP2515 CAN controller (U12), TJA1027 LIN ×2 (U7/U8),
  TPS54328 buck (U1), varistors, PTC fuses, and the mating 36-position headers (J3/J4) —
  consistent with the Interface board.
- Sibling files in `~/workspace/user/files/Documentation_8_06ku/M2-Hardware/`
  (`M2_Processor.STEP`, `M2_Interface.STEP`, `SCH-01005 R3 Processor Board Schematic.pdf`,
  `SCH-01006 R3 Interface Board Schematic.pdf`) corroborate the 01015↔Processor /
  01016↔Interface pairing.

## 2. CSV header row and column mapping

Both CSVs share the identical header (11 columns; the 11th is an unnamed empty column):

```
#,Quantity,PartType,Designator,Description,Footprint,MANUFACTURER,MANUFACTURER #,DISTRIBUTOR,DISTRIBUTOR #,
```

Mapping into `working/bom.yaml` item fields (mechanical, verbatim — see §5 for the one derived field):

| bom.yaml field          | CSV column      | Treatment |
|-------------------------|-----------------|-----------|
| `row`                   | `#`             | integer, CSV line-item number |
| `designator`            | `Designator`    | verbatim |
| `part_number`           | `PartType`      | verbatim — the BOM's generic type label (silicon designation for ICs, e.g. `TJA1051`; value string for passives, e.g. `10uF`; type label for connectors/crystals/switches, e.g. `USB MICRO AB`) |
| `value`                 | `PartType`      | verbatim copy of `part_number` **only when the first designator token's alphabetic prefix is one of C, R, L, F, FB, X, V** (components whose PartType is a value); otherwise `null`. Mechanical prefix rule, documented here — e.g. X1 `16MHz` → value `16MHz`; Z1 `TPD4S012` (ESD IC) → null; D4 `3.3V` (zener) → null |
| `package`               | `Footprint`     | verbatim (footprint names like `0402_N2A-C`, `HVSON-8-1`) |
| `description`           | `Description`   | verbatim |
| `quantity`              | `Quantity`      | integer |
| `manufacturer`          | `MANUFACTURER`  | verbatim; empty → null |
| `mfr_part_number`       | `MANUFACTURER #`| verbatim (whitespace preserved — see 01016 row 63); empty → null |
| `distributor`           | `DISTRIBUTOR`   | verbatim; empty → null |
| `distributor_part_number`| `DISTRIBUTOR #`| verbatim (whitespace preserved); empty → null |

Board-level fields: `board` (e.g. `"PCB-01015 R1"`), `name` (verified per §1), `source`
(path of the CSV transcribed). Unnamed 11th CSV column is always empty and is dropped.

## 3. Row counts

| Board | CSV data rows (excl. header) | Line items transcribed | Trailing empty rows | Total placements (Σ quantity) |
|---|---|---|---|---|
| PCB-01015 R1 (Processor) | 38 | **36** (rows 1–36, contiguous) | 2 (CSV lines 38–39) | 124 |
| PCB-01016 R1 (Interface) | 103 | **64** (rows 1–64, contiguous) | 38 (CSV lines 66–103) | 222 |

Total: **100 line items** transcribed, every `#` value accounted for (1–36 and 1–64 contiguous).

## 4. Cross-check copy comparison

Second copies exist at:
- `~/workspace/user/files/Documentation_8_06ku/M2-Hardware/BOM-PCB-01015-R1.csv`
- `~/workspace/user/files/Documentation_8_06ku/M2-Hardware/BOM-PCB-01016 R1.csv`

`diff` of each pair: **byte-identical (exit 0), zero discrepancies.** Either copy is authoritative;
the transcription used the `datasheets_j1850/Sources/` copies.

## 5. Ambiguous / anomalous rows (transcribed as-is, flagged here)

1. **01015 row 35** — `1,SIP 10,"J4, J5",...` — Quantity=1 but two designators (J4, J5).
   Every other multi-designator row has quantity == designator count. Kept verbatim; the
   quantity/designator mismatch is in the source CSV itself.
2. **01015 row 33** — description parses as `RCPT, 2.0MM, 36P, VRT MT, 8 AU"` (trailing
   `"` character). The raw CSV field is `"RCPT, 2.0MM, 36P, VRT MT, 8 AU"""` — per CSV
   escaping rules the `""` yields a literal `"`. Transcribed as parsed; likely a stray
   quote in the source (intended `8 AU` = 8 microinch gold).
3. **01016 row 63** (`CONN HDR36`, `J3, J4`) — `MANUFACTURER #` is `3-5176264-2␣\n` and
   `DISTRIBUTOR #` is `3-5176264-2-ND␣\n` (trailing space + embedded newline inside the
   quoted CSV fields — the row spans two physical lines in the file). Preserved verbatim
   in `bom.yaml` (YAML double-quoted escapes). Downstream consumers should strip these.
4. **01016 final row** — `,STICKER,,,,,,,,,` (STICKER in the Quantity column, no `#` or
   designator). Not a placed component; treated as a BOM annotation and excluded from
   items. No other content in that row.
5. **Missing distributor info (transcribed as null, not an error):** 01015 rows 34 (SD
   socket, mfr 4UCON) and 35 (SIP 10, mfr WCON) have empty DISTRIBUTOR / DISTRIBUTOR #
   columns; 01016 row 62 (OBD2 connector) lists `Macchina` as both manufacturer and
   distributor with part `CCBDM205`.
6. **01016 row 35** — PTC fuses `F2..F7`: manufacturer and distributor are both `Ruilon`
   (distributor = manufacturer, distributor part = mfr part `SMD1206P075TF/16`). Verbatim.
7. Value-prefix rule edge cases worth knowing: V7 `TVS 22V` gets value `TVS 22V`
   (designator prefix V); D4 `3.3V` zener gets null (prefix D). Both follow the mechanical
   rule in §2 — no judgment applied.

## 6. Validation performed

- `python3 -c "import yaml; yaml.safe_load(...)"` — `bom.yaml` parses.
- `jsonschema.validate(bom.yaml, bom.schema.json)` — passes (draft 2020-12, style mirrors
  `schemas/constraints.schema.json`: `additionalProperties: false`, `title: "bom.yaml"`).
- Negative self-checks: rejected `quantity: 0` (minimum 1), rejected an extra property,
  rejected a missing required field.
- Spot-checks: row 33 description trailing quote, row 63 embedded newlines, U9/U10
  `TJA1051` → value null, X1 `16MHz` → value `16MHz`, Z1 `TPD4S012` → value null.

## 7. build.py integration plan (for the coordinator)

### New JSON output: `generated/json/bom.json`
- build.py loads `source/bom.yaml` (merged from this draft) and writes it through as
  `generated/json/bom.json`, same pass-through pattern as the other machine-JSON outputs
  (validated against `schemas/bom.schema.json` in the build's validation step, with
  results recorded in `generated/json/_meta.json` / `generated/wiki/validation.md` as
  the existing pipeline does).

### New wiki page: `generated/wiki/bom.md`
Suggested layout:
- Header: board name, revision, source CSV path, item count, total placements, link back
  to `generated/json/bom.json`.
- One section per board (`## PCB-01015 R1 — M2 Processor board`, `## PCB-01016 R1 — M2 Interface board`).
- Per-board Markdown table with columns: Row | Designators | Part number | Value | Package | Description | Qty | Manufacturer | Mfr part #.
- A short "Notable parts" list per board (MCU, transceivers, regulators, connectors,
  crystals) linking designators — keeps the page scannable while the table stays complete.
- A "Source anomalies" subsection carrying §5 items 1–4 so the wiki reader sees the
  quantity mismatch, stray quote, and embedded-newline artifacts.

### RAG chunking rule (append to the `write_rag_chunks` step; chunks land in `generated/rag-chunks.jsonl`)
- **One chunk per IC, connector, crystal, switch, and other single-designator-group active part**
  (designator prefixes U, Q, D, Z, J, X, SW, plus F/FB/L passives with ≤2 designators):
  chunk id `bom-<board>-<row>`, e.g. `bom-01016-55`; title `<part_number> — <designators> (<board>)`;
  body self-contained: board + revision, designators, part number, value, package,
  description, manufacturer + mfr part number.
- **Passives grouped by (value, package, board)**: one chunk per distinct
  value+package combination (e.g. all `0.1uF 0402` on the Interface board), listing every
  designator and row. Chunk id `bom-<board>-passive-<value>-<package>` (sanitized).
- Each chunk body starts with the board name/revision and the source CSV path so it is
  retrievable and citable standalone; no cross-chunk references.

### New evidence source IDs for `_meta.yaml` (coordinator to add)

```yaml
  - id: S-BOM-01015
    name: "BOM-PCB-01015 R1 — M2 Processor board bill of materials (CSV)"
    path: "~/workspace/user/files/datasheets_j1850/Sources/BOM-PCB-01015 R1.csv"
  - id: S-BOM-01016
    name: "BOM-PCB-01016 R1 — M2 Interface board bill of materials (CSV)"
    path: "~/workspace/user/files/datasheets_j1850/Sources/BOM-PCB-01016 R1.csv"
```

Byte-identical cross-check copies (for the source record, not separate IDs):
- `~/workspace/user/files/Documentation_8_06ku/M2-Hardware/BOM-PCB-01015-R1.csv`
- `~/workspace/user/files/Documentation_8_06ku/M2-Hardware/BOM-PCB-01016 R1.csv`

Note: `bom.yaml` is a pure transcription artifact, so its items carry no per-row
`evidence[]` blocks (there is nothing to grade — every value is verbatim from the CSV).
The board-level `source` field plus the two S-BOM-* IDs above are the evidence trail.
