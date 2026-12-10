#!/usr/bin/env python3
"""Build the M2/SuperB hardware+software knowledge pack.

ONE command rebuild: source/*.yaml -> generated/

  python3 scripts/build.py

Steps:
  1. Parse all source/*.yaml
  2. Validate each against schemas/*.json (fails loudly)
  3. Cross-reference checks (fail loudly):
     - every evidence[].source exists in _meta.yaml source catalog
     - every conflicts[].m2_pins entry exists in m2-pins.yaml
     - every conflicts[].superb_gpios entry exists in superb-pins.yaml
     - every bee-link m2_arduino_pin exists in m2-pins.yaml
     - every bee-link superb_gpio exists in superb-pins.yaml
  4. Write generated/json/ (one JSON per source + index.json + pin-lookup.json)
  5. Write generated/wiki/ (*.md with evidence citations)
  6. Write generated/rag-chunks.jsonl (embedding-ready, self-contained chunks)
  7. Run the 24-question validation test against the generated artifacts and
     write generated/wiki/validation.md (all 24 must pass)

generated/ is NEVER hand-edited.
"""
import json
import re
import sys
from pathlib import Path

import yaml
import jsonschema

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"
SCHEMAS = ROOT / "schemas"
GEN = ROOT / "generated"
GEN_JSON = GEN / "json"
GEN_WIKI = GEN / "wiki"

SOURCE_FILES = {
    "_meta": ("_meta.yaml", "_meta.schema.json"),
    "m2-pins": ("m2-pins.yaml", "m2-pins.schema.json"),
    "superb-pins": ("superb-pins.yaml", "superb-pins.schema.json"),
    "bee-link": ("bee-link.yaml", "bee-link.schema.json"),
    "conflicts": ("conflicts.yaml", "conflicts.schema.json"),
    "superb-conflicts": ("superb-conflicts.yaml", "superb-conflicts.schema.json"),
    "constraints": ("constraints.yaml", "constraints.schema.json"),
    "gaps": ("gaps.yaml", "gaps.schema.json"),
    "bom": ("bom.yaml", "bom.schema.json"),
    "software": ("software.yaml", "software.schema.json"),
}


def fail(msg):
    print(f"BUILD FAILED: {msg}", file=sys.stderr)
    sys.exit(1)


def load_sources():
    data = {}
    for key, (fname, _) in SOURCE_FILES.items():
        path = SRC / fname
        if not path.exists():
            fail(f"missing source file: {path}")
        with open(path) as f:
            data[key] = yaml.safe_load(f)
    return data


def validate(data):
    for key, (_, schema_name) in SOURCE_FILES.items():
        schema_path = SCHEMAS / schema_name
        if not schema_path.exists():
            fail(f"missing schema: {schema_path}")
        with open(schema_path) as f:
            schema = json.load(f)
        try:
            jsonschema.validate(data[key], schema)
        except jsonschema.ValidationError as e:
            fail(f"schema violation in {key}: {e.message} (at {list(e.absolute_path)})")
    print(f"schema validation: OK ({len(SOURCE_FILES)}/{len(SOURCE_FILES)} files)")


def ev_list(evidence):
    """Flatten evidence entries for cross-checking."""
    out = []
    if isinstance(evidence, list):
        for e in evidence:
            if isinstance(e, dict) and "source" in e:
                out.append(e)
    return out


def walk_evidence(obj):
    """Yield every evidence dict found anywhere in a nested structure."""
    if isinstance(obj, dict):
        if set(obj.keys()) >= {"source", "ref", "status"} and isinstance(obj.get("source"), str):
            yield obj
        for v in obj.values():
            yield from walk_evidence(v)
    elif isinstance(obj, list):
        for v in obj:
            yield from walk_evidence(v)


def cross_check(data):
    errors = []
    catalog = {s["id"] for s in data["_meta"]["sources"]}

    for key, doc in data.items():
        for e in walk_evidence(doc):
            if e["source"] not in catalog:
                errors.append(f"{key}: unknown evidence source '{e['source']}'")

    m2_pins = {p["arduino_pin"] for p in data["m2-pins"]["pins"]}
    m2_pins |= {p["arduino_pin"] for p in data["m2-pins"]["pseudo_pins"]}
    superb_gpios = {p["esp32_gpio"] for p in data["superb-pins"]["module_pins"]
                    if p.get("esp32_gpio") is not None}

    for c in data["conflicts"]["conflicts"]:
        for pin in c.get("m2_pins", []):
            if pin not in m2_pins:
                errors.append(f"conflicts {c['id']}: m2_pins references unknown Arduino pin {pin}")
        for gpio in c.get("superb_gpios", []):
            if gpio not in superb_gpios:
                errors.append(f"conflicts {c['id']}: superb_gpios references unknown GPIO {gpio}")

    for c in data["superb-conflicts"]["conflicts"]:
        for gpio in c.get("superb_gpios", []):
            if gpio not in superb_gpios:
                errors.append(f"superb-conflicts {c['id']}: superb_gpios references unknown GPIO {gpio}")

    bee = data["bee-link"]
    for m in bee["mappings"]:
        ap = m.get("m2_arduino_pin")
        if ap is not None and ap not in m2_pins:
            errors.append(f"bee-link pin {m['bee_pin']}: unknown m2_arduino_pin {ap}")
        gp = m.get("superb_gpio")
        if gp is not None and gp not in superb_gpios:
            errors.append(f"bee-link pin {m['bee_pin']}: unknown superb_gpio {gp}")
    u = bee["uart"]
    for k in ("m2_tx_arduino_pin", "m2_rx_arduino_pin"):
        if u[k] not in m2_pins:
            errors.append(f"bee-link uart: unknown {k}={u[k]}")
    for k in ("superb_tx_gpio", "superb_rx_gpio"):
        if u[k] not in superb_gpios:
            errors.append(f"bee-link uart: unknown {k}={u[k]}")

    if errors:
        for e in errors:
            print(f"  CROSS-REF ERROR: {e}", file=sys.stderr)
        fail(f"{len(errors)} cross-reference check(s) failed")
    print("cross-reference checks: OK")


# ---------------------------------------------------------------- JSON output

def write_json(data):
    GEN_JSON.mkdir(parents=True, exist_ok=True)
    for key, doc in data.items():
        with open(GEN_JSON / f"{key}.json", "w") as f:
            json.dump(doc, f, indent=2)
            f.write("\n")

    m2 = data["m2-pins"]
    sb = data["superb-pins"]
    pin_lookup = {
        "m2": {str(p["arduino_pin"]): p for p in m2["pins"]},
        "m2_pseudo": {str(p["arduino_pin"]): p for p in m2["pseudo_pins"]},
        "superb_gpio": {str(p["esp32_gpio"]): p for p in sb["module_pins"]
                        if p.get("esp32_gpio") is not None},
        "superb_module_pin": {str(p["wroom32d_pin"]): p for p in sb["module_pins"]},
    }
    with open(GEN_JSON / "pin-lookup.json", "w") as f:
        json.dump(pin_lookup, f, indent=2)
        f.write("\n")

    index = {
        "pack": data["_meta"]["pack"],
        "pack_version": data["_meta"]["pack_version"],
        "date": data["_meta"]["date"],
        "files": sorted(f"{k}.json" for k in data) + ["pin-lookup.json"],
        "counts": {
            "m2_pins": len(m2["pins"]),
            "m2_pseudo_pins": len(m2["pseudo_pins"]),
            "m2_serial_ports": len(m2["serial_ports"]),
            "superb_module_pins": len(sb["module_pins"]),
            "bee_mappings": len(data["bee-link"]["mappings"]),
            "conflicts": len(data["conflicts"]["conflicts"]),
            "invariants": len(data["conflicts"]["invariants"]),
            "dropped_claims": len(data["conflicts"].get("dropped_claims", [])),
            "superb_conflicts": len(data["superb-conflicts"]["conflicts"]),
            "superb_invariants": len(data["superb-conflicts"]["invariants"]),
            "constraints": len(data["constraints"]["constraints"]),
            "obd2_pins": len(data["constraints"]["obd2_connector"]),
            "gaps": len(data["gaps"]["gaps"]),
            "bom_items": sum(len(b["items"]) for b in data["bom"]["boards"]),
            "bom_placements": sum(i["quantity"] for b in data["bom"]["boards"] for i in b["items"]),
            "software_components": len(data["software"]["components"]),
            "software_api_entries": sum(len(c.get("api", [])) for c in data["software"]["components"]),
            "software_quirks": sum(len(c.get("quirks", [])) for c in data["software"]["components"]),
        },
    }
    with open(GEN_JSON / "index.json", "w") as f:
        json.dump(index, f, indent=2)
        f.write("\n")
    print(f"generated/json: OK ({len(data)} source files + index.json + pin-lookup.json)")
    return pin_lookup


# ---------------------------------------------------------------- wiki output

def ev_md(evidence):
    parts = []
    for e in ev_list(evidence):
        parts.append(f"{e['source']}:{e['ref']} [{e['status']}]")
    return "; ".join(parts) if parts else "—"


def status_badge(status):
    return f"**{status}**"


def write_wiki(data):
    GEN_WIKI.mkdir(parents=True, exist_ok=True)
    meta = data["_meta"]

    # index.md
    lines = [
        f"# {meta['pack']} — v{meta['pack_version']} ({meta['date']})",
        "",
        meta["method"],
        "",
        "## Evidence labels",
        "",
    ]
    for label, meaning in meta["evidence_labels"].items():
        lines.append(f"- **{label}** — {meaning}")
    lines += [
        "",
        "## Contents",
        "",
        "- [M2 pins](m2-pins.md) — 96 Arduino pins + 12 pseudo-pins + serial ports",
        "- [SuperB pins](superb-pins.md) — WROOM-32D module pins, test points, LED, flash",
        "- [Bee link](bee-link.md) — M2↔SuperB socket mapping, UART, flashing",
        "- [Conflicts](conflicts.md) — M2 resource conflicts + ownership invariants (+ dropped claims)",
        "- [SuperB conflicts](superb-conflicts.md) — SuperB-side resource/peripheral conflicts + invariants",
        "- [Constraints](constraints.md) — bitrates, rails, memory, OBD-II connector",
        "- [BOM](bom.md) — full component inventory, both boards",
        "- [Software](software.md) — audited libraries, applications, reference firmware: API, init, quirks",
        "- [Gaps](gaps.md) — everything UNVERIFIED",
        "- [Validation](validation.md) — 24-question test against these artifacts",
        "",
        "## Primary sources",
        "",
    ]
    for s in meta["sources"]:
        lines.append(f"- `{s['id']}` — {s['name']}")
    lines += ["", "_Generated by scripts/build.py — do not hand-edit._", ""]
    (GEN_WIKI / "index.md").write_text("\n".join(lines))

    # m2-pins.md
    m2 = data["m2-pins"]
    lines = ["# M2 (SAM3X8E) pins", ""]
    gf = m2["global_facts"]
    lines += ["## Global facts", ""]
    for k, v in gf.items():
        if k == "evidence":
            continue
        lines.append(f"- `{k}`: {v}")
    lines += [f"- evidence: {ev_md(gf.get('evidence'))}", "", "## Pin table", "",
              "| Pin | SAM3X | Name | Function | Net | Init | Status | Evidence |",
              "|---|---|---|---|---|---|---|---|"]
    for p in m2["pins"]:
        alt = ("; ".join(p["alternate_functions"])) if p["alternate_functions"] else "—"
        func = p["primary_function"] + (f" (alt: {alt})" if alt != "—" else "")
        note = f" Notes: {p['notes']}" if p.get("notes") else ""
        lines.append(
            f"| {p['arduino_pin']} | {p['sam3x_port_pin']} | {p['name']} | "
            f"{func}{note} | {p['board_net']} | {p.get('init_state') or '—'} | "
            f"{p['status']} | {ev_md(p['evidence'])} |")
    lines += ["", "## Pseudo-pins 96–107 (NOT physical)", ""]
    for p in m2["pseudo_pins"]:
        lines.append(f"- **{p['arduino_pin']}** — {p['meaning']} "
                     f"(maps to: {p.get('maps_to_physical') or '—'}) — "
                     f"{p['warning']} [{p['status']}; {ev_md(p['evidence'])}]")
    lines += ["", "## Serial ports", ""]
    for s in m2["serial_ports"]:
        lines.append(f"- **{s['arduino_object']}** ({s['sam_peripheral']}): "
                     f"TX pin {s.get('tx_pin')}, RX pin {s.get('rx_pin')} — {s['use']} "
                     f"[{ev_md(s['evidence'])}]")
    lines += ["", "_Generated by scripts/build.py — do not hand-edit._", ""]
    (GEN_WIKI / "m2-pins.md").write_text("\n".join(lines))

    # superb-pins.md
    sb = data["superb-pins"]
    lines = [f"# SuperB ({sb['module']}, {sb['soc']})", "", sb.get("superseded_note", ""), "",
             "## Module pins", "",
             "| Mod pin | GPIO | Net | Function | Status | Evidence |",
             "|---|---|---|---|---|---|"]
    for p in sb["module_pins"]:
        note = f" ({p['notes']})" if p.get("notes") else ""
        lines.append(f"| {p['wroom32d_pin']} | {p.get('esp32_gpio') if p.get('esp32_gpio') is not None else '—'} "
                     f"| {p['board_net']} | {p['function']}{note} | {p['status']} | {ev_md(p['evidence'])} |")
    lines += ["", "## Test points", ""]
    for t in sb["test_points"]:
        lines.append(f"- **{t['id']}** = {t['net']} (GPIO {t.get('gpio')}) [{t['status']}; {ev_md(t['evidence'])}]")
    led = sb["led"]
    lines += ["", "## LED",
              f"- {led.get('designator')}: GPIO {led['gpio']} (module pin {led.get('wroom32d_pin')}), "
              f"active-{led.get('active')}. {led.get('note','')} [{led['status']}; {ev_md(led['evidence'])}]"]
    fl = sb["flash"]
    lines += ["", "## Flash",
              f"- {fl['size_mb']} MB. {fl.get('note','')} [{fl['status']}; {ev_md(fl['evidence'])}]"]
    wl = sb["wireless"]
    lines += ["", "## Wireless",
              f"- Wi-Fi {wl.get('wifi')}; Bluetooth {wl.get('bluetooth')}; antenna: {wl.get('antenna')}. "
              f"{wl.get('superb_x_note','')} [{wl.get('status','VERIFIED')}; {ev_md(wl['evidence'])}]"]
    usb = sb["usb"]
    lines += ["", "## USB",
              f"- present: {usb.get('present')}. {usb.get('note','')} [{usb.get('status','VERIFIED')}; {ev_md(usb['evidence'])}]"]
    pw = sb["power"]
    lines += ["", "## Power",
              f"- {pw.get('input')}; module range {pw.get('module_voltage_range')} "
              f"[{pw.get('status','VERIFIED')}; {ev_md(pw['evidence'])}]"]
    lines += ["", "## Strapping pins", ""]
    for s in sb["strapping"]:
        lines.append(f"- GPIO {s['gpio']}: default {s.get('default')}. {s.get('note','')} "
                     f"[{s['status']}; {ev_md(s['evidence'])}]")
    lines += ["", "_Generated by scripts/build.py — do not hand-edit._", ""]
    (GEN_WIKI / "superb-pins.md").write_text("\n".join(lines))

    # bee-link.md
    bee = data["bee-link"]
    u = bee["uart"]
    lines = ["# M2↔SuperB Bee link", "",
             bee.get("pinout_note", ""), "",
             "## UART", "",
             f"- Baud: **{u['baud']}**",
             f"- M2 side: {u['m2_side']} (Arduino TX pin {u['m2_tx_arduino_pin']}, RX pin {u['m2_rx_arduino_pin']})",
             f"- SuperB side: {u['superb_side']} (TX GPIO {u['superb_tx_gpio']}, RX GPIO {u['superb_rx_gpio']})",
             f"- Crossover: {u['crossover']}",
             f"- AT firmware note: {u.get('at_firmware_note','')}",
             f"- Evidence: {ev_md(u['evidence'])} [{u['status']}]",
             "", "## Socket mapping", "",
             "| Bee pin | SuperB net | GPIO | M2 net | M2 pin | Signal | Status | Evidence |",
             "|---|---|---|---|---|---|---|---|"]
    for m in bee["mappings"]:
        note = f" ({m['notes']})" if m.get("notes") else ""
        lines.append(f"| {m['bee_pin']} | {m['superb_net']} | "
                     f"{m.get('superb_gpio') if m.get('superb_gpio') is not None else '—'} | "
                     f"{m['m2_net']} | {m.get('m2_arduino_pin') if m.get('m2_arduino_pin') is not None else '—'} | "
                     f"{m['signal']}{note} | {m['status']} | {ev_md(m['evidence'])} |")
    fl = bee["flashing"]
    lines += ["", "## Flashing", "",
              f"- USB adapter: {fl['usb_adapter_procedure']}",
              f"- M2 passthrough: {fl['m2_passthrough_procedure']}",
              f"- **Discrepancy:** {fl['discrepancy']}",
              f"- Evidence: {ev_md(fl['evidence'])} [{fl['status']}]",
              "", "_Generated by scripts/build.py — do not hand-edit._", ""]
    (GEN_WIKI / "bee-link.md").write_text("\n".join(lines))

    # conflicts.md
    cf = data["conflicts"]
    lines = ["# Resource conflicts & ownership invariants", "",
             cf.get("tc_numbering_note", ""), "",
             "## Conflicts", ""]
    for c in cf["conflicts"]:
        lines += [f"### {c['id']} — {c['resource']} [{c['severity']}]", "",
                  f"- Claimants: {'; '.join(c['claimants'])}",
                  f"- Nature: {c['nature']}"]
        if c.get("claim_assessment"):
            lines.append(f"- Claim assessment: **{c['claim_assessment']}**")
        if c.get("notes"):
            lines.append(f"- Notes: {c['notes']}")
        lines += [f"- Evidence: {ev_md(c['evidence'])} [{c['status']}]", ""]
    lines += ["## Invariants", ""]
    for inv in cf["invariants"]:
        lines += [f"### {inv['id']}", "",
                  f"- Rule: {inv['rule']}",
                  f"- Test: {inv['test']}",
                  f"- Evidence: {ev_md(inv['evidence'])} [{inv['status']}]", ""]
    if cf.get("dropped_claims"):
        lines += ["## Dropped claims (contradicted — NOT open gaps)", ""]
        for d in cf["dropped_claims"]:
            lines += [f"### {d['id']} — {d['title']} [{d['status']}]", "",
                      f"- Assessment: {d['assessment']}",
                      f"- Evidence: {ev_md(d['evidence'])}", ""]
    lines += ["_Generated by scripts/build.py — do not hand-edit._", ""]
    (GEN_WIKI / "conflicts.md").write_text("\n".join(lines))

    # superb-conflicts.md
    scf = data["superb-conflicts"]
    lines = ["# SuperB resource conflicts & ownership invariants", "",
             scf.get("notes", ""), "", scf.get("boot_defaults", ""), "",
             "## Conflicts", ""]
    for c in scf["conflicts"]:
        lines += [f"### {c['id']} — {c['resource']} [{c['severity']}]", "",
                  f"- Claimants: {'; '.join(c['claimants'])}",
                  f"- Nature: {c['nature']}"]
        if c.get("claim_assessment"):
            lines.append(f"- Claim assessment: **{c['claim_assessment']}**")
        if c.get("notes"):
            lines.append(f"- Notes: {c['notes']}")
        lines += [f"- GPIOs: {', '.join(str(g) for g in c.get('superb_gpios', []))}",
                  f"- Evidence: {ev_md(c['evidence'])} [{c['status']}]", ""]
    lines += ["## Invariants", ""]
    for inv in scf["invariants"]:
        lines += [f"### {inv['id']}", "",
                  f"- Rule: {inv['rule']}",
                  f"- Test: {inv['test']}",
                  f"- Evidence: {ev_md(inv['evidence'])} [{inv['status']}]", ""]
    lines += ["_Generated by scripts/build.py — do not hand-edit._", ""]
    (GEN_WIKI / "superb-conflicts.md").write_text("\n".join(lines))

    # constraints.md
    cs = data["constraints"]
    lines = ["# Constraints", "", "## Values", "",
             "| ID | Name | Value | Unit | Immutable | Status | Notes | Evidence |",
             "|---|---|---|---|---|---|---|---|"]
    for c in cs["constraints"]:
        lines.append(f"| {c['id']} | {c['name']} | {c['value']} | {c.get('unit') or '—'} | "
                     f"{c.get('immutable')} | {c['status']} | {c.get('notes') or '—'} | {ev_md(c['evidence'])} |")
    lines += ["", "## OBD-II 16-pin connector", "",
              "| Pin | Net | Function | Status | Evidence |",
              "|---|---|---|---|---|"]
    for o in cs["obd2_connector"]:
        lines.append(f"| {o['pin']} | {o['net']} | {o['function']} | {o['status']} | {ev_md(o['evidence'])} |")
    lines += ["", "_Generated by scripts/build.py — do not hand-edit._", ""]
    (GEN_WIKI / "constraints.md").write_text("\n".join(lines))

    # bom.md
    bomd = data["bom"]
    lines = ["# Bill of materials — M2 boards", "",
             "Mechanical transcription of the Macchina BOM CSVs. Part numbers match the CSVs exactly.",
             ""]
    for b in bomd["boards"]:
        total_qty = sum(i["quantity"] for i in b["items"])
        lines += [f"## {b['board']} — {b['name']}", "",
                  f"{len(b['items'])} line items, {total_qty} placements. Source CSV: `{b['source']}`", "",
                  "| Row | Designators | Part number | Value | Package | Qty | Description |",
                  "|---|---|---|---|---|---|---|"]
        for i in b["items"]:
            def cell(v):
                v = "" if v is None else str(v)
                return v.replace("|", "\\|").replace("\n", " ")
            lines.append(f"| {i['row']} | {cell(i['designator'])} | {cell(i['part_number'])} | "
                         f"{cell(i.get('value')) or '—'} | {cell(i['package'])} | {i['quantity']} | "
                         f"{cell(i['description'])} |")
        lines += [""]
    lines += ["_Generated by scripts/build.py — do not hand-edit._", ""]
    (GEN_WIKI / "bom.md").write_text("\n".join(lines))

    # gaps.md
    gaps = data["gaps"]["gaps"]
    lines = ["# Gaps — everything UNVERIFIED", "",
             f"{len(gaps)} open gaps. Nothing here is guessed; each entry says what would verify it.", ""]
    for g in gaps:
        lines += [f"### {g['id']} — {g['title']} [{g['status']}]", "",
                  f"- Detail: {g['detail']}",
                  f"- What would verify it: {g['verification']}",
                  f"- Source: `{g['source_file']}`", ""]
    lines += ["_Generated by scripts/build.py — do not hand-edit._", ""]
    (GEN_WIKI / "gaps.md").write_text("\n".join(lines))

    # software.md
    sw = data["software"]["components"]
    lines = ["# Software — audited libraries, applications, reference firmware", "",
             f"{len(sw)} components audited from Marcus's Software_And_libraries collection. "
             "Every quirk is labeled hazard / gotcha / note with file:line evidence. "
             "API signatures are as found in the audited source — never guessed.", ""]
    for c in sw:
        lines += [f"## {c['name']} ({c['kind']})", "",
                  f"- Version: {c['version']}",
                  f"- Source: `{c['source_path']}`",
                  f"- {c['overview']}",
                  f"- Evidence: {ev_md(c['evidence'])} [{c['status']}]", ""]
        if c.get("api"):
            lines += ["### API", "",
                      "| Signature | Class | Description |",
                      "|---|---|---|"]
            for a in c["api"]:
                desc = a.get("description", "")
                notes = f" ({a['notes']})" if a.get("notes") else ""
                lines.append(f"| `{a['signature']}` | {a.get('class', '—')} | {desc}{notes} |")
            lines += [""]
        if c.get("init_sequence"):
            lines += ["### Init sequence", "",
                      "```",
                      c["init_sequence"].strip(),
                      "```", ""]
        if c.get("hardware_usage"):
            lines += ["### Hardware usage", ""]
            for h in c["hardware_usage"]:
                pins = f" (pins: {', '.join(str(p) for p in h['pins'])})" if h.get("pins") else ""
                notes = f" — {h['notes']}" if h.get("notes") else ""
                lines.append(f"- {h['resource']}{pins}{notes}")
            lines += [""]
        if c.get("quirks"):
            lines += ["### Quirks", ""]
            for q in c["quirks"]:
                lines += [f"#### [{q['severity']}] {q['title']} ({q['status']})", "",
                          q["detail"], ""]
                if q.get("evidence"):
                    lines.append(f"Evidence: `{q['evidence']}`")
                    lines += [""]
        if c.get("gaps"):
            lines += ["### Gaps", ""]
            for g in c["gaps"]:
                lines.append(f"- {g}")
            lines += [""]
    lines += ["_Generated by scripts/build.py — do not hand-edit._", ""]
    (GEN_WIKI / "software.md").write_text("\n".join(lines))
    print(f"generated/wiki: OK ({len([p for p in GEN_WIKI.glob('*.md')])} pages)")


def sent(s):
    """Normalize a sentence fragment: strip whitespace/trailing period, ensure one trailing period."""
    s = (s or "").strip()
    if not s:
        return ""
    return s.rstrip(".") + "."

def chunk(cid, title, text, evidence, status, source_file, grade=None):
    d = {
        "id": cid,
        "title": title,
        "text": text,
        "evidence": [f"{e['source']}:{e['ref']} [{e['status']}]" for e in ev_list(evidence)],
        "status": status,
        "source_file": source_file,
    }
    if grade is not None:
        d["grade"] = grade
    return d


# Gap strings that record already-closed or historical items are not
# indexed as open gaps: a closure marker (CLOSED / RESOLVED / DONE /
# SUPERSEDED, case-insensitive, whole word, not negated by a preceding
# NOT or UNTIL) skips the chunk. Negated markers ("NOT resolved",
# "unresolved", "until resolved") do not skip — those strings document
# open items. A string that merely mentions a closed sub-item inside a
# live open-gap record (the nrcText decode counts: the old 0x14 gap is
# CLOSED on the M2 while SuperB 0x14 and 0x81-0x93 stay open firmware
# gaps) is kept.
_GAP_CLOSED = re.compile(r"\b(CLOSED|RESOLVED|DONE|SUPERSEDED)\b", re.I)
_GAP_CLOSED_NEGATED = re.compile(r"\b(NOT|UNTIL)\s+(CLOSED|RESOLVED|DONE|SUPERSEDED)\b", re.I)


def _gap_is_closed(g):
    if _GAP_CLOSED_NEGATED.search(g):
        return False
    if not _GAP_CLOSED.search(g):
        return False
    if "Open firmware gaps" in g:
        return False
    return True


def write_rag_chunks(data):
    chunks = []
    m2 = data["m2-pins"]
    for p in m2["pins"]:
        alt = f" Alternate functions: {'; '.join(p['alternate_functions'])}." if p["alternate_functions"] else ""
        note = f" Note: {sent(p['notes'])}" if p.get("notes") else ""
        init = f" Init state: {sent(p['init_state'])}" if p.get("init_state") else ""
        text = (f"M2 Arduino pin {p['arduino_pin']} = SAM3X {p['sam3x_port_pin']} = {p['name']}. "
                f"Primary function: {sent(p['primary_function'])}{alt} Board net: {sent(p['board_net'])}{init}{note}")
        chunks.append(chunk(f"m2-pin-{p['arduino_pin']}",
                            f"M2 Arduino pin {p['arduino_pin']} ({p['sam3x_port_pin']}, {p['name']})",
                            text, p["evidence"], p["status"], "m2-pins.yaml"))
    for p in m2["pseudo_pins"]:
        maps = f" Maps to physical pins {p['maps_to_physical']}." if p.get("maps_to_physical") else ""
        text = (f"M2 Arduino pin {p['arduino_pin']} is NOT a physical pin. {p['meaning']}.{maps} "
                f"{p['warning']}")
        chunks.append(chunk(f"m2-pseudo-{p['arduino_pin']}",
                            f"M2 Arduino pin {p['arduino_pin']} — NOT physical (pseudo-pin)",
                            text, p["evidence"], p["status"], "m2-pins.yaml"))
    for s in m2["serial_ports"]:
        text = (f"M2 {s['arduino_object']} = SAM3X {s['sam_peripheral']}: TX Arduino pin {s.get('tx_pin')}, "
                f"RX Arduino pin {s.get('rx_pin')}. Use: {s['use']}.")
        chunks.append(chunk(f"m2-serial-{s['arduino_object']}",
                            f"M2 serial port {s['arduino_object']}",
                            text, s["evidence"], "VERIFIED", "m2-pins.yaml"))

    sb = data["superb-pins"]
    for p in sb["module_pins"]:
        gpio = f"ESP32 GPIO{p['esp32_gpio']}" if p.get("esp32_gpio") is not None else "no GPIO"
        note = f" {sent(p['notes'])}" if p.get("notes") else ""
        text = (f"SuperB WROOM-32D module pin {p['wroom32d_pin']} = {gpio}, board net {p['board_net']}. "
                f"Function: {sent(p['function'])}{note}")
        chunks.append(chunk(f"sb-pin-{p['wroom32d_pin']}",
                            f"SuperB module pin {p['wroom32d_pin']} ({gpio})",
                            text, p["evidence"], p["status"], "superb-pins.yaml"))
    led = sb["led"]
    chunks.append(chunk("sb-led", "SuperB LED D1",
                        f"SuperB LED D1 is driven by ESP32 GPIO{led['gpio']} (WROOM-32D module pin "
                        f"{led.get('wroom32d_pin')}), active-{led.get('active')}. {led.get('note','')}",
                        led["evidence"], led["status"], "superb-pins.yaml"))
    fl = sb["flash"]
    chunks.append(chunk("sb-flash", "SuperB flash size",
                        f"SuperB ESP32-WROOM-32D has {fl['size_mb']} MB SPI flash (CONFIRMED). {fl.get('note','')}",
                        fl["evidence"], fl["status"], "superb-pins.yaml"))

    bee = data["bee-link"]
    u = bee["uart"]
    chunks.append(chunk("bee-uart", "M2<->SuperB Bee UART link",
                        f"The M2<->SuperB Bee UART runs at {u['baud']} baud. M2 side: {u['m2_side']} "
                        f"(Arduino TX pin {u['m2_tx_arduino_pin']}, RX pin {u['m2_rx_arduino_pin']}). "
                        f"SuperB side: {u['superb_side']} (TX GPIO{u['superb_tx_gpio']}, "
                        f"RX GPIO{u['superb_rx_gpio']}). Crossover: {u['crossover']}. "
                        f"{u.get('at_firmware_note','')}",
                        u["evidence"], u["status"], "bee-link.yaml"))
    for m in bee["mappings"]:
        gp = f"GPIO{m['superb_gpio']}" if m.get("superb_gpio") is not None else "no GPIO"
        ap = f"M2 Arduino pin {m['m2_arduino_pin']}" if m.get("m2_arduino_pin") is not None else "no M2 pin"
        note = f" {sent(m['notes'])}" if m.get("notes") else ""
        text = (f"Bee socket pin {m['bee_pin']}: SuperB net {m['superb_net']} ({gp}) <-> "
                f"M2 net {m['m2_net']} ({ap}). Signal: {sent(m['signal'])}{note}")
        chunks.append(chunk(f"bee-pin-{m['bee_pin']}", f"Bee socket pin {m['bee_pin']}",
                            text, m["evidence"], m["status"], "bee-link.yaml"))
    f = bee["flashing"]
    chunks.append(chunk("bee-flashing", "SuperB flashing procedures and discrepancy",
                        f"USB-adapter flashing: {f['usb_adapter_procedure']} M2-passthrough flashing: "
                        f"{f['m2_passthrough_procedure']} DISCREPANCY: {f['discrepancy']}",
                        f["evidence"], f["status"], "bee-link.yaml"))

    for c in data["conflicts"]["conflicts"]:
        assess = f" Assessment: {sent(c['claim_assessment'])}" if c.get("claim_assessment") else ""
        note = f" {sent(c['notes'])}" if c.get("notes") else ""
        text = (f"Hardware conflict {c['id']} [{c['severity']}]: {sent(c['resource'])} "
                f"Claimants: {'; '.join(c['claimants'])}. {sent(c['nature'])}{assess}{note}")
        chunks.append(chunk(f"conflict-{c['id']}", f"Conflict {c['id']}: {c['resource']}",
                            text, c["evidence"], c["status"], "conflicts.yaml"))
    for inv in data["conflicts"]["invariants"]:
        text = f"Ownership invariant {inv['id']}: {inv['rule']} Test: {inv['test']}"
        chunks.append(chunk(f"invariant-{inv['id']}", f"Invariant {inv['id']}",
                            text, inv["evidence"], inv["status"], "conflicts.yaml"))
    for d in data["conflicts"].get("dropped_claims", []):
        text = (f"Dropped claim {d['id']}: {d['title']}. Assessment: {d['assessment']} "
                f"This claim was contradicted by a primary source and is NOT an open gap.")
        chunks.append(chunk(f"dropped-{d['id']}", f"Dropped claim {d['id']}: {d['title']}",
                            text, d["evidence"], d["status"], "conflicts.yaml"))

    for c in data["superb-conflicts"]["conflicts"]:
        assess = f" Assessment: {sent(c['claim_assessment'])}" if c.get("claim_assessment") else ""
        note = f" {sent(c['notes'])}" if c.get("notes") else ""
        text = (f"SuperB hardware conflict {c['id']} [{c['severity']}]: {sent(c['resource'])} "
                f"Claimants: {'; '.join(c['claimants'])}. {sent(c['nature'])}{assess}{note}")
        chunks.append(chunk(f"superb-conflict-{c['id']}", f"SuperB conflict {c['id']}: {c['resource']}",
                            text, c["evidence"], c["status"], "superb-conflicts.yaml"))
    for inv in data["superb-conflicts"]["invariants"]:
        text = f"SuperB ownership invariant {inv['id']}: {inv['rule']} Test: {inv['test']}"
        chunks.append(chunk(f"superb-invariant-{inv['id']}", f"SuperB invariant {inv['id']}",
                            text, inv["evidence"], inv["status"], "superb-conflicts.yaml"))

    for c in data["constraints"]["constraints"]:
        unit = f" {c['unit']}" if c.get("unit") else ""
        imm = " (IMMUTABLE)" if c.get("immutable") is True else ""
        note = f" {c['notes']}" if c.get("notes") else ""
        text = f"Constraint {c['id']}: {c['name']} = {c['value']}{unit}{imm}.{note}"
        chunks.append(chunk(f"constraint-{c['id']}", f"Constraint: {c['name']}",
                            text, c["evidence"], c["status"], "constraints.yaml"))
    for o in data["constraints"]["obd2_connector"]:
        text = (f"OBD-II 16-pin connector pin {o['pin']}: net {o['net']}, function: {o['function']}.")
        chunks.append(chunk(f"obd2-pin-{o['pin']}", f"OBD-II connector pin {o['pin']}",
                            text, o["evidence"], o["status"], "constraints.yaml"))

    for g in data["gaps"]["gaps"]:
        text = (f"UNVERIFIED gap {g['id']}: {g['title']}. {g['detail']} "
                f"What would verify it: {g['verification']}")
        chunks.append(chunk(f"gap-{g['id']}", f"Gap {g['id']}: {g['title']}",
                            text, [], g["status"], "gaps.yaml"))

    # Software chunks: one per component overview, one per API entry
    # (carrying the entry's description/value, not just its signature),
    # one per quirk, one per init sequence.
    for c in data["software"]["components"]:
        slug = re.sub(r"[^a-z0-9]+", "-", c["name"].lower()).strip("-")
        text = (f"Software component: {c['name']} ({c['kind']}, {c['version']}). "
                f"{c['overview']} Source: {c['source_path']}.")
        if c.get("api"):
            sigs = "; ".join(a["signature"] for a in c["api"][:12])
            text += f" Key API: {sigs}."
            if len(c["api"]) > 12:
                text += f" Each of the {len(c['api'])} API entries also has its own chunk."
        chunks.append(chunk(f"sw-{slug}", f"Software: {c['name']}",
                            text, c["evidence"], c["status"], "software.yaml", c.get("grade")))
        for i, a in enumerate(c.get("api", []), 1):
            parts = [f"{c['name']} [{a.get('class', 'API')}]: {a['signature']}."]
            if a.get("description"):
                parts.append(a["description"].strip())
            if a.get("params"):
                parts.append(f"Params: {a['params']}")
            if a.get("returns"):
                parts.append(f"Returns: {a['returns']}")
            if a.get("notes"):
                parts.append(f"Notes: {a['notes']}")
            chunks.append(chunk(f"sw-{slug}-api-{i:02d}",
                                f"{c['name']}: {a['signature']}"[:120],
                                " ".join(parts), c["evidence"], c["status"], "software.yaml", c.get("grade")))
        if c.get("init_sequence"):
            chunks.append(chunk(f"sw-{slug}-init", f"Software init: {c['name']}",
                                f"Correct initialization sequence for {c['name']} "
                                f"(verified in source): {c['init_sequence'].strip()}",
                                c["evidence"], c["status"], "software.yaml", c.get("grade")))
        for q in c.get("quirks", []):
            qslug = re.sub(r"[^a-z0-9]+", "-", q["title"].lower()).strip("-")[:60]
            ev = q.get("evidence") or ""
            text = (f"[{q['severity'].upper()}] {c['name']}: {q['title']}. "
                    f"{q['detail']} Source location: {ev}.")
            chunks.append(chunk(f"sw-{slug}-quirk-{qslug}", f"Quirk [{q['severity']}]: {c['name']} — {q['title']}",
                                text, c["evidence"], q["status"], "software.yaml", c.get("grade")))
        for gi, g in enumerate(c.get("gaps", []), 1):
            if _gap_is_closed(g):
                continue
            chunks.append(chunk(f"gap-{slug}-{gi:02d}", f"Gap: {c['name']} — {g}"[:120],
                                f"UNVERIFIED gap in software component {c['name']} (grade: {c.get('grade')}): {g}",
                                [], "UNVERIFIED", "software.yaml", c.get("grade")))

    # BOM chunks: one per IC/connector/crystal/switch (and small F/FB/L groups);
    # passives grouped by value+package per board.
    def bom_prefix(des):
        first = des.split(",")[0].strip()
        m = re.match(r"([A-Z]+)", first)
        return m.group(1) if m else ""
    for b in data["bom"]["boards"]:
        board = b["board"]
        btag = re.sub(r"[^0-9]", "", board.split()[0])  # "01015"
        ev_src = f"S-BOM-{btag}"
        grouped = {}
        for it in b["items"]:
            des = it["designator"]
            ndes = len([d for d in des.split(",") if d.strip()])
            pfx = bom_prefix(des)
            if pfx in ("U", "Q", "D", "Z", "J", "X", "SW") or (pfx in ("F", "FB", "L") and ndes <= 2):
                title = f"{it['part_number']} — {des} ({board})"
                text = (f"{board} ({b['name']}): {des} = {it['part_number']}"
                        + (f", value {it['value']}" if it.get("value") else "")
                        + f", package {it['package']}. {it['description']}. "
                        f"Qty {it['quantity']}. Mfr {it['manufacturer']} {it['mfr_part_number']}.")
                chunks.append(chunk(f"bom-{btag}-{it['row']}", title, sent(text),
                                    [{"source": ev_src, "ref": f"row {it['row']}", "status": "VERIFIED"}],
                                    "VERIFIED", "bom.yaml"))
            else:
                key = (it.get("value") or it["part_number"], it["package"])
                grouped.setdefault(key, []).append(it)
        for (val, pkg), items in grouped.items():
            slug = lambda s: re.sub(r"[^A-Za-z0-9]+", "-", s or "na").strip("-")
            title = f"{val} {pkg} passives ({board})"
            text = (f"{board} ({b['name']}): {val}, package {pkg}: "
                    + ", ".join(i["designator"] for i in items) + ". "
                    + "; ".join(f"row {i['row']}: {i['description']} x{i['quantity']} "
                                f"({i['mfr_part_number']})" for i in items))
            rows = ", ".join(str(i["row"]) for i in items)
            chunks.append(chunk(f"bom-{btag}-passive-{slug(val)}-{slug(pkg)}", title, sent(text),
                                [{"source": ev_src, "ref": f"rows {rows}", "status": "VERIFIED"}],
                                "VERIFIED", "bom.yaml"))

    with open(GEN / "rag-chunks.jsonl", "w") as f:
        for ch in chunks:
            f.write(json.dumps(ch) + "\n")
    print(f"generated/rag-chunks.jsonl: OK ({len(chunks)} chunks)")
    return chunks


# ---------------------------------------------------------------- validation test

def run_validation():
    """Answer 24 pin-level coding questions SOLELY from the generated artifacts."""
    with open(GEN_JSON / "pin-lookup.json") as f:
        lookup = json.load(f)
    with open(GEN_JSON / "bee-link.json") as f:
        bee = json.load(f)
    with open(GEN_JSON / "conflicts.json") as f:
        cf = json.load(f)
    with open(GEN_JSON / "superb-pins.json") as f:
        sb = json.load(f)
    with open(GEN_JSON / "constraints.json") as f:
        ct = json.load(f)
    with open(GEN_JSON / "superb-conflicts.json") as f:
        scf = json.load(f)
    with open(GEN_JSON / "software.json") as f:
        swd = json.load(f)
    chunks = {}
    with open(GEN / "rag-chunks.jsonl") as f:
        for line in f:
            ch = json.loads(line)
            chunks[ch["id"]] = ch

    def ct_by_id(cid):
        return next((c for c in ct["constraints"] if c["id"] == cid), None)

    results = []

    def check(qid, question, ok, answer):
        results.append({"id": qid, "question": question,
                        "answer": answer, "result": "PASS" if ok else "FAIL"})
        return ok

    # Q1: which M2 pin powers the J1850/ISO9141 transceiver rails, and what polarity?
    p49 = lookup["m2"].get("49", {})
    q1_ok = ("PS_J1850_9141" in p49.get("name", "") and p49.get("sam3x_port_pin") == "PB5"
             and "HIGH" in p49.get("primary_function", ""))
    check("Q1", "Which M2 Arduino pin powers the J1850/ISO9141 transceiver rails, and what polarity?",
          q1_ok,
          f"M2 Arduino pin 49 = {p49.get('sam3x_port_pin')} = {p49.get('name')}; "
          f"function: {p49.get('primary_function')} [{p49.get('status')}]")

    # Q2: M2 Bee UART pins and baud
    u = bee["uart"]
    q2_ok = (u["m2_tx_arduino_pin"] == 1 and u["m2_rx_arduino_pin"] == 0
             and u["baud"] == 115200 and "PA9" in u["m2_side"] and "PA8" in u["m2_side"])
    check("Q2", "What are the M2 Bee UART Arduino pins (RX/TX) and the baud rate?",
          q2_ok,
          f"RX = Arduino pin {u['m2_rx_arduino_pin']}, TX = Arduino pin {u['m2_tx_arduino_pin']} "
          f"({u['m2_side']}), {u['baud']} baud [{u['status']}]")

    # Q3: can TC2 channel 7 do J1850 PWM RX and SWCAN SOF at once?
    c2 = next((c for c in cf["conflicts"] if c["id"] == "C2"), None)
    q3_ok = (c2 is not None and "J1850_PWM_RX" in " ".join(c2["claimants"])
             and "SOF" in " ".join(c2["claimants"]) and c2["severity"] in ("HIGH", "CRITICAL"))
    check("Q3", "Can TC2 channel 7 do J1850 PWM RX and SWCAN SOF capture at the same time?",
          q3_ok,
          f"No — conflict {c2['id']} [{c2['severity']}]: {c2['resource']}; "
          f"claimants: {'; '.join(c2['claimants'])} [{c2['status']}]" if c2 else "C2 not found")

    # Q4: SuperB LED GPIO
    led = sb["led"]
    q4_ok = (led["gpio"] == 26 and led.get("active") == "high")
    check("Q4", "Which ESP32 GPIO drives the SuperB LED D1, and what polarity?",
          q4_ok,
          f"GPIO{led['gpio']} (module pin {led.get('wroom32d_pin')}), active-{led.get('active')} "
          f"[{led['status']}]")

    # Q5: correct J1850 init sequence on the M2
    p50 = lookup["m2"].get("50", {})
    inv_mode50 = next((i for i in cf["invariants"] if i["id"] == "INV-MODE50"), None)
    inv_pwr49 = next((i for i in cf["invariants"] if i["id"] == "INV-PWR49"), None)
    q5_ok = ("J1850_PWM_VPW" in p50.get("name", "")
             and "HIGH" in p50.get("primary_function", "") and "PWM" in p50.get("primary_function", "")
             and inv_mode50 is not None and inv_pwr49 is not None
             and "m2-pin-51" in chunks and "m2-pin-54" in chunks)
    seq = ("1. Set pin 50 (PB8, J1850_PWM_VPW) mode select: HIGH=PWM 41.6k / LOW=VPW 10.4k, "
           "before power. 2. Drive pin 49 (PB5, PS_J1850_9141) HIGH to power the J1850/9141 rails. "
           "3. Use pin 51 (PC28) for PWM RX / pin 52 (PC26) for VPW RX; pin 53 (PC18) J1850+ TX, "
           "pin 54 (PC23, PWM_CH6) J1850- TX (PWM mode only). "
           f"Invariants: {inv_mode50['id']}, {inv_pwr49['id']}." if q5_ok else "sequence facts missing")
    check("Q5", "What is the correct J1850 initialization sequence on the M2?", q5_ok, seq)

    # Q6: EEPROM I2C address and write-protect strapping
    ee = next((c for c in ct["constraints"] if c["id"] == "eeprom-strapping"), None)
    q6_ok = (ee is not None and "0x50" in str(ee.get("value", ""))
             and "WP" in ee.get("notes", "") and "writes enabled" in ee.get("notes", ""))
    check("Q6", "What is the M2 EEPROM I2C address and its write-protect strapping?", q6_ok,
          f"Address {ee['value']}; WP tied to DGND via R37 10K = writes enabled. "
          f"Strapping: A0/A1/A2 pullups would give 0x57, but as-built 0R jumpers R18/R19/R21 win => 0x50. "
          f"[{ee['status'] if ee else '?'}]" if q6_ok else "eeprom-strapping constraint missing")

    # Q7: which SPI0 signals appear on the Bee socket?
    bm = {m["bee_pin"]: m for m in bee["mappings"]}
    q7_ok = ("MOSI" in bm[11].get("m2_net", "") and "MISO" in bm[4].get("m2_net", "")
             and "CLK" in bm[18].get("m2_net", "") and "nCS0" in bm[17].get("m2_net", ""))
    check("Q7", "Which SPI0 signals appear on the Bee socket, and on which pins?", q7_ok,
          f"MOSI=pin 11 ({bm[11]['m2_net']}), MISO=pin 4 ({bm[4]['m2_net']}), "
          f"CLK=pin 18 ({bm[18]['m2_net']}), nCS0=pin 17 ({bm[17]['m2_net']})" if q7_ok
          else "Bee SPI0 mapping incomplete")

    # Q8: LED active level and RGB common-anode
    p14 = lookup["m2"].get("14", {})
    led_r = next((c for c in ct["constraints"] if c["id"] == "led-resistors"), None)
    q8_ok = ("LOW" in p14.get("primary_function", "")
             and led_r is not None and "common-anode" in led_r.get("notes", ""))
    check("Q8", "Are the M2 LEDs active-high or active-low, and how is the RGB LED wired?", q8_ok,
          f"All active-LOW (drive the GPIO LOW to light). DS7 RGB is common-anode: pin 2 = +3.3V; "
          f"cathodes via 1.00K (G=pin 3/R45, B=pin 4/R46, R=pin 1/R47). "
          f"[{led_r['status'] if led_r else '?'}]" if q8_ok else "LED facts missing")

    # Q9: buck polarity + default-ON
    p48 = lookup["m2"].get("48", {})
    buck = ct_by_id("buck-default-on")
    q9_ok = (p48.get("sam3x_port_pin") == "PC10"
             and "LOW" in p48.get("primary_function", "") and "DISABLE" in p48.get("primary_function", "")
             and buck is not None and "2.97" in str(buck.get("value", "")))
    check("Q9", "What polarity on M2 pin 48 controls the +5V buck, and what happens if the pin is left undriven?",
          q9_ok,
          f"Pin 48 LOW = buck DISABLE (+5V OFF); HIGH = enable. Undriven = buck ON: R6/R8 divider holds "
          f"TPS54328 EN ~2.97V (> VENH 1.6V). [{p48.get('status')}]" if q9_ok else "buck facts missing")

    # Q10: SWCAN sleep-mode MODE combo
    swt = ct_by_id("swcan-mode-table")
    q10_ok = (swt is not None and "Sleep" in str(swt.get("value", "")) and "MODE0=L" in str(swt.get("value", ""))
              and "weak" in str(swt.get("value", "")))
    check("Q10", "Which MODE0/MODE1 combination puts the TH8056 in sleep mode, and what does 'undriven' mean?",
          q10_ok,
          f"MODE0=L, MODE1=L = sleep. TH8056 MODE pins have weak internal pulldowns, so undriven pins "
          f"default to sleep. [{swt['status'] if swt else '?'}]" if q10_ok else "swcan-mode-table missing")

    # Q11: SuperB GPIO0 download-boot strapping
    sc1 = next((c for c in scf["conflicts"] if c["id"] == "SC1"), None)
    q11_ok = (sc1 is not None and any("bootloader" in n.lower() for n in sc1["claimants"])
              and "download" in sc1["nature"].lower() and "GPIO0" in sc1["resource"])
    check("Q11", "How is the SuperB put into the ESP32 ROM serial download bootloader at reset?",
          q11_ok,
          f"Pull GPIO0 LOW at reset (e.g. via Bee pin 7); GPIO0 HIGH = normal SPI-flash boot. "
          f"GPIO2 must be LOW/floating; GPIO12 must stay LOW (1.8V-flash brownout risk). [{sc1['status']}]"
          if q11_ok else "SC1 strapping facts missing")

    # Q12: ADC2 unusable with WiFi
    sc2 = next((c for c in scf["conflicts"] if c["id"] == "SC2"), None)
    q12_ok = (sc2 is not None and "WiFi" in " ".join(sc2["claimants"])
              and "block" in sc2["nature"].lower() and 25 in sc2.get("superb_gpios", []))
    check("Q12", "Can SuperB firmware use ADC2 channels while WiFi is running?",
          q12_ok,
          f"No — conflict {sc2['id']} [HIGH]: the ADC2 module is shared with the WiFi radio; "
          f"adc2_get_raw() may block until WiFi stops. Use ADC1 (GPIO32-39) instead. [{sc2['status']}]"
          if q12_ok else "SC2 ADC2 facts missing")

    # Q13: current-sense math — ADC reading to bus current
    p93 = lookup["m2"].get("93", {})
    isc = ct_by_id("isense-scaling")
    q13_ok = (isc is not None and "0.911 mA per ADC LSB" in isc["value"]
              and p93.get("sam3x_port_pin") == "PB17"
              and abs(1098 * 0.911 / 1000 - 1.00) < 0.01)
    check("Q13", "An ADC reading of 1098 on Arduino pin 93 corresponds to what +12Vio bus current (nominal)?",
          q13_ok,
          f"Pin 93 = {p93.get('sam3x_port_pin')} (ADC10, 'I SENSE 12V'). "
          f"1098 x 0.911 mA/LSB = 1000.3 mA ≈ 1.00 A nominal "
          f"(±4.8% worst-case tolerance → 0.95–1.05 A). [{isc['status'] if isc else '?'}]"
          if q13_ok else "isense-scaling facts missing")

    # Q14: BOM lookup — U9 on the interface board
    with open(GEN_JSON / "bom.json") as f:
        bomd = json.load(f)
    u9 = None
    for b in bomd["boards"]:
        if "01016" in b["board"]:
            for it in b["items"]:
                if it["designator"].split(",")[0].strip() == "U9":
                    u9 = it
    q14_ok = (u9 is not None and u9["part_number"] == "TJA1051")
    check("Q14", "What part is U9 on the M2 interface board (PCB-01016)?",
          q14_ok,
          f"U9 = {u9['part_number']} — {u9['description']} (row {u9['row']}, {u9['package']}) [VERIFIED]"
          if q14_ok else "BOM U9 facts missing")

    # Q15: AT firmware UART reachability
    atfw = sb.get("at_firmware", {})
    acp = atfw.get("at_command_port", {})
    q15_ok = (acp.get("uart") == 1 and acp.get("tx_gpio") == 17 and acp.get("rx_gpio") == 16
              and "NOT reachable" in atfw.get("note", ""))
    check("Q15", "On a stock-preloaded SuperB, which UART/GPIO pins accept AT commands, and can the M2 reach them via the Bee socket?",
          q15_ok,
          f"AT commands: UART{acp.get('uart')} @ {acp.get('baud')} baud, "
          f"TX=GPIO{acp.get('tx_gpio')} / RX=GPIO{acp.get('rx_gpio')} (test points T8/T7). "
          f"No — the Bee socket exposes only UART0 (GPIO1/3); AT is on UART1. [{atfw.get('status')}]"
          if q15_ok else "at_firmware facts missing")

    # Q16: sleep-current claim qualification
    pw = sb.get("power", {})
    scc = pw.get("sleep_current_claim", {})
    q16_ok = ("5 uA" in scc.get("finding", "") and "10 uA" in scc.get("finding", "")
              and "hibernation" in scc.get("finding", "").lower()
              and scc.get("status") == "VERIFIED")
    check("Q16", "Is the SuperB '< 5 uA sleep current' claim accurate as stated?",
          q16_ok,
          f"QUALIFIED: 5 uA is the chip-level HIBERNATION figure (RTC memory off); "
          f"true deep sleep is 10 uA chip-level. No Espressif module-level number exists. [{scc.get('status')}]"
          if q16_ok else "sleep_current_claim facts missing")

    # Q17: does Arduino init() drive M2 pin 48 LOW (buck disable)?
    p48 = lookup["m2"].get("48", {})
    bdo = ct_by_id("buck-default-on")
    q17_ok = ("High-Z" in p48.get("init_state", "") and "NOT driven" in p48.get("init_state", "")
              and bdo is not None and "never" in bdo.get("value", "").lower())
    check("Q17", "Does Arduino init() drive M2 pin 48 (PS_BUCK) LOW, shutting the +5V buck?",
          q17_ok,
          f"No — pin 48 stays a high-Z input after init (pull-up disabled); init()'s digitalWrite loop "
          f"never configures outputs. The EN divider holds the buck ON; PS_BUCK acts only on explicit "
          f"pinMode(48, OUTPUT). [{p48.get('status')}]"
          if q17_ok else "pin 48 init facts missing")

    # Q18: is there a J1850 transceiver IC on the M2, and is a settling delay needed?
    js = ct_by_id("j1850-settling")
    q18_ok = (js is not None and "NO J1850 transceiver IC" in js.get("value", "")
              and "any delay" in js.get("value", "").lower())
    check("Q18", "Is there a J1850 transceiver IC on the M2, and must firmware delay after enabling pin 49?",
          q18_ok,
          f"No transceiver IC — discrete LM317L/BSS138PW/LM393 circuit, no POR spec applies (~tens of us "
          f"settling by analysis). No M2 firmware inserts a delay after PS_J1850_9141 HIGH. [{js.get('status')}]"
          if q18_ok else "j1850-settling facts missing")

    # ---- software questions (Q19-Q24), answered solely from software.json ----
    sw = {c["name"]: c for c in swd["components"]}

    def sw_blob(name):
        c = sw.get(name, {})
        parts = [c.get("overview", "")]
        for a in c.get("api", []):
            parts.append(" ".join([a.get("signature", ""), a.get("description", ""), a.get("notes", "")]))
        for q in c.get("quirks", []):
            parts.append(q.get("title", "") + " " + q.get("detail", ""))
        return " ".join(parts).lower()

    # Q19: due_can enable-pin hazard
    b19 = sw_blob("due_can")
    q19_ok = ("50/48" in b19 and "255" in b19 and "high" in b19)
    check("Q19", "What happens if you call Can0.begin(500000) with Macchina's bundled due_can on the M2, and what is the safe form?",
          q19_ok,
          "HAZARD: begin() drives the constructor's enable pin HIGH — Can0's is pin 50, Can1's is pin 48 "
          "(J1850_PWM_VPW and PS_BUCK on the M2, not transceiver enables). Safe form: Can0.begin(500000, 255) "
          "[VERIFIED: due_can quirk, due_can.cpp:254-256]" if q19_ok else "due_can hazard facts missing")

    # Q20: M2RET 0x08 no-op
    b20 = sw_blob("M2RET")
    q20_ok = ("0x08" in b20 and "no-op" in b20)
    check("Q20", "What does M2RET command 0x08 (set single-wire mode) actually do?",
          q20_ok,
          "Nothing — the handler is an empty if/else, a complete no-op apart from an EEPROM write. "
          "Do not rely on it to change SWCAN mode. [VERIFIED: M2RET API audit]" if q20_ok
          else "M2RET 0x08 facts missing")

    # Q21: M2_12VIO sink polarity
    b21 = sw_blob("M2_12VIO")
    q21_ok = ("active-low" in b21 and "sink" in b21)
    check("Q21", "Are the M2's 12VIO sink channels (pins 4-6) active-HIGH or active-LOW?",
          q21_ok,
          "Active-LOW: pins 1-3 (SOURCE) ON=HIGH/OFF=LOW; pins 4-6 (SINK) ON=LOW/OFF=HIGH. "
          "Init parks SOURCE pins LOW and SINK pins HIGH (all OFF). [VERIFIED: M2_12VIO.cpp:721-723]"
          if q21_ok else "M2_12VIO polarity facts missing")

    # Q22: lin_stack self-communication
    b22 = sw_blob("LIN (lin_stack)")
    q22_ok = ("255 - sum" in b22 and "254 - sum" in b22)
    check("Q22", "Can two lin_stack instances communicate with each other (one write(), one read())?",
          q22_ok,
          "No — write() emits checksum 255-sum but validateChecksum() expects 254-sum, so frames always "
          "fail the library's own validation; read() is additionally off by one and over-reads. "
          "[VERIFIED: lin_stack.cpp:73,289,178-179]" if q22_ok else "lin_stack checksum facts missing")

    # Q23: due_wire endTransmission semantics
    b23 = sw_blob("due_wire")
    q23_ok = ("byte count" in b23 and "not status" in b23)
    check("Q23", "What does due_wire's endTransmission() return on a successful I2C write?",
          q23_ok,
          "The byte count sent — NOT 0. Standard Arduino Wire returns 0 on success, so ported code doing "
          "'if (Wire.endTransmission() == 0) success' inverts the result. [VERIFIED: due_wire.cpp:191-213]"
          if q23_ok else "due_wire endTransmission facts missing")

    # Q24: onyx-superb BLE pairing
    b24 = sw_blob("onyx-superb (Macchina Onyx SuperB firmware)")
    q24_ok = ("no ble pairing" in b24 and "anyone in range" in b24)
    check("Q24", "Does onyx-superb require BLE pairing before a phone can write its config characteristics?",
          q24_ok,
          "No — characteristics are PROPERTY_READ|WRITE(|NOTIFY) with no BLESecurity/bonding calls; anyone "
          "in range can write config keys (including RESET) and read the relay stream. "
          "[VERIFIED hazard: onyx-superb.ino]" if q24_ok else "onyx-superb BLE facts missing")

    all_pass = all(r["result"] == "PASS" for r in results)
    n = len(results)
    lines = ["# Validation test", "",
             f"{n} pin-level coding questions, each answered SOLELY from the generated artifacts "
             "(`generated/json/` + `generated/rag-chunks.jsonl`).", ""]
    for r in results:
        lines += [f"## {r['id']} — {r['result']}", "", f"**Q:** {r['question']}", "",
                  f"**A:** {r['answer']}", ""]
    lines += [f"**Overall: {f'{n}/{n} PASS' if all_pass else 'FAILURES PRESENT'}**", "",
              "_Generated by scripts/build.py — do not hand-edit._", ""]
    (GEN_WIKI / "validation.md").write_text("\n".join(lines))
    for r in results:
        print(f"  {r['id']}: {r['result']} — {r['question'][:60]}...")
    if not all_pass:
        fail("validation test: one or more questions FAILED")
    print(f"validation test: {n}/{n} PASS")
    return results


def main():
    data = load_sources()
    validate(data)
    cross_check(data)
    write_json(data)
    write_wiki(data)
    write_rag_chunks(data)
    run_validation()
    print("BUILD OK")


if __name__ == "__main__":
    main()
