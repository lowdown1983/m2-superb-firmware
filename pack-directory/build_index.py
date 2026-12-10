#!/usr/bin/env python3
"""Build a searchable directory (index) of the M2/SuperB firmware pack.

Usage (from the repo root, regenerating this folder's index in place):
    python3 pack-directory/build_index.py --root . --out pack-directory \
        --pack-version <vAX.Y> --pack-sha <short-sha> --git

What it does:
    Walks the pack root, and for every file records: relative path, area,
    kind, extension, size, line count, sha256, a purpose line extracted from
    the file itself (first Markdown heading or first comment line -- never
    guessed), the symbols it defines (functions/classes, regex-extracted),
    and its #include / import list.

    Writes three files into --out:
        index.json   machine-readable index (what search.py reads)
        index.csv    flat table, openable in any spreadsheet
        DIRECTORY.md human-readable catalog grouped by area

Stdlib only. No network. Safe to re-run: output is deterministic except
for the generated_at timestamp.
"""
import argparse
import csv
import hashlib
import json
import os
import re
import sys
from datetime import datetime, timezone

SKIP_DIRS = {".git", "__pycache__", ".pio", "node_modules", ".pytest_cache"}
# The directory tooling itself, when an agent drops it into the pack root:
# it is not part of the pack, so a rebuild must not index it.
SELF_NAMES = {"build_index.py", "search.py", "search.sh",
              "index.json", "index.csv", "DIRECTORY.md"}
# Files build_index.py generates into --out. A generated index cannot list
# its own hash (writing it changes it), so generated files under --out are
# always excluded from the index. The tool scripts and README that share
# the folder ARE indexed -- they are stable pack content an agent may
# legitimately search for.
GENERATED_NAMES = {"index.json", "index.csv", "DIRECTORY.md"}
BINARY_EXTS = {".a", ".o", ".bin", ".elf", ".zip", ".png", ".jpg", ".jpeg",
               ".gif", ".webp", ".ico", ".pdf"}
TEXT_HINT_EXTS = {".cpp", ".c", ".h", ".hpp", ".ino", ".py", ".md", ".txt",
                  ".sh", ".ini", ".json", ".yml", ".yaml", ".csv", ".ld",
                  ".icf", ".properties", ".gitignore", ""}

KEYWORD_TAGS = ["elm", "stn", "uds", "obd2", "mitm", "prog", "m2ret",
                "gateway", "slcan", "isotp", "j1850", "kline", "swcan",
                "can", "sdlog", "flash", "ota", "sim", "test", "dbc",
                "oem", "led", "bee", "wifi", "bluetooth"]

CPP_FUNC = re.compile(
    r"^[ \t]*[\w:<>,\*&\[\]][\w:<>,\*&\[\] \t]+?(?: |::|\*|&)"
    r"([A-Za-z_][A-Za-z0-9_]*)[ \t]*"
    r"\((?:[^;{}()]|\([^()]*\))*\)\s*(?:const\s*)?(?:noexcept\s*)?[{;]",
    re.MULTILINE)
# The prefix (return type) must START with a type character, not a space:
# otherwise backtracking lets indent spaces fake "type + separator" in
# front of a bare indented call like `    memcpy ((void *)&dst, ...);`.
# The return-type prefix above is confined to the signature's own line, so a
# match cannot start at a `default:` / statement line and harvest a call or
# control keyword from the next line. Captures that are themselves keywords
# are also rejected outright, and comments are stripped before extraction
# (review F1: `memcpy` call sites, `if` after `default:`, and a `while`
# inside a doc comment were all listed as "defined symbols").
CPP_KEYWORDS = {"return", "if", "for", "while", "switch", "case", "sizeof",
                "catch", "else", "do", "static_assert", "default", "goto",
                "delete", "new", "typedef", "and", "or", "not"}


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", " ", text)
CPP_TYPE = re.compile(r"^\s*(?:class|struct|enum(?:\s+class)?)\s+([A-Za-z_][A-Za-z0-9_]*)")
PY_DEF = re.compile(r"^\s*(?:def|class)\s+([A-Za-z_][A-Za-z0-9_]*)")
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')
IMPORT_RE = re.compile(r"^\s*(?:from\s+([\w\.]+)\s+import|import\s+([\w\.]+))")


def is_binary(path, ext):
    if ext in BINARY_EXTS:
        return True
    if ext in TEXT_HINT_EXTS:
        # Known text formats stay searchable even if a raw export embedded
        # NUL bytes (e.g. docs/bolt-ev/ecu-scan-*.txt from Car Scanner).
        return False
    try:
        with open(path, "rb") as fh:
            return b"\x00" in fh.read(8192)
    except OSError:
        return True


def extract_purpose(lines, ext):
    """First heading (Markdown) or first meaningful comment line. '' if none."""
    if ext == ".md":
        for ln in lines[:60]:
            s = ln.strip()
            if s.startswith("#"):
                return s.lstrip("#").strip()[:180]
        for ln in lines[:60]:
            if ln.strip():
                return ln.strip()[:180]
        return ""
    boiler = ("copyright", "this library is free software",
              "this program is free software", "author:", "license")
    for ln in lines[:60]:
        s = ln.strip()
        if s.startswith("#!"):
            continue
        txt = None
        if s.startswith("//"):
            txt = s[2:].strip()
        elif s.startswith("/*") or s.startswith("*"):
            txt = s.lstrip("/*").strip()
        elif s.startswith("/") and not s.startswith("/#"):
            txt = s.lstrip("/").strip()
        elif s.startswith("#") and ext in (".py", ".sh", ".ini", ".yml",
                                           ".yaml", ".txt", ""):
            txt = s.lstrip("#").strip()
        elif s.startswith(";") and ext == ".ini":
            txt = s.lstrip(";").strip()
        elif s.startswith('"""') or s.startswith("'''"):
            txt = s.strip('"').strip("'").strip()
        if txt is None:
            continue  # code line: keep scanning for a comment, up to line 60
        if not txt or not any(c.isalnum() for c in txt):
            continue  # banner rule lines like /-----/ or *****
        if txt.lower().startswith(boiler):
            continue  # license boilerplate is not a purpose
        return txt[:180]
    return ""


def extract_symbols(lines, ext):
    syms = []
    if ext == ".py":
        for ln in lines:
            m = PY_DEF.match(ln)
            if m and m.group(1) not in syms:
                syms.append(m.group(1))
            if len(syms) >= 250:
                break
        return syms
    if ext in (".cpp", ".c", ".h", ".hpp", ".ino"):
        text = strip_comments("\n".join(lines))
        for ln in text.splitlines():
            m = CPP_TYPE.match(ln)
            if m and m.group(1) not in syms:
                syms.append(m.group(1))
        for m in CPP_FUNC.finditer(text):
            name = m.group(1)
            if name in CPP_KEYWORDS:
                continue  # a keyword, not a defined symbol
            first = re.match(r"\s*(\w+)", m.group(0))
            if first and first.group(1) in CPP_KEYWORDS:
                continue  # a call/control statement, not a definition
            head = m.group(0)[:m.group(0).rfind(name)].rstrip()
            if head.endswith("::"):
                qual = head[:-2].strip()
                if not any(c in qual for c in " \t*&<"):
                    # Bare qualifier, no return type: `gateway::begin();`
                    # is a call site. A definition reads `void ns::f()`.
                    continue
            if len(name) == 1 and not m.group(0).rstrip().endswith("{"):
                continue  # `std::string l(line);` is a local, not a symbol
            if name not in syms:
                syms.append(name)
            if len(syms) >= 250:
                break
    return syms


def extract_includes(lines, ext):
    out = []
    for ln in lines[:200]:
        m = INCLUDE_RE.match(ln)
        if m:
            out.append(m.group(1))
        elif ext == ".py":
            m = IMPORT_RE.match(ln)
            if m:
                out.append(m.group(1) or m.group(2))
        if len(out) >= 25:
            break
    return out


def kind_of(rel, ext):
    parts = rel.split("/")
    if "tests" in parts or os.path.basename(rel).startswith("test_"):
        return "test"
    if ext == ".md":
        return "doc"
    if ext in (".py", ".sh") and parts[0] in ("scripts", "sim", "pack-directory"):
        return "script"
    if ext in (".ini", ".json", ".yml", ".yaml", ".csv", ".ld", ".icf",
               ".properties", ".gitignore"):
        return "config"
    if ext in BINARY_EXTS:
        return "binary"
    if ext in (".cpp", ".c", ".h", ".hpp", ".ino"):
        return "source"
    return "data"


def tags_of(rel):
    low = rel.lower()
    tags = set(low.split("/")[:-1])
    stem = os.path.splitext(os.path.basename(low))[0]
    tags.add(stem)
    for kw in KEYWORD_TAGS:
        if kw in low:
            tags.add(kw)
    if "/mode_" in low:
        tags.add("mode")
    return sorted(t for t in tags if t)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--root", required=True, help="firmware pack root directory")
    ap.add_argument("--out", required=True, help="output directory for the index")
    ap.add_argument("--pack-name", default="m2-superb-firmware")
    ap.add_argument("--pack-version", default="")
    ap.add_argument("--pack-sha", default="")
    ap.add_argument("--git", action="store_true",
                    help="index only git-tracked files (git ls-files) instead of "
                         "walking the disk -- use this when --root is a working "
                         "tree, so untracked files (logs, caches) stay out of "
                         "the pack directory. On an unpacked zip (no .git), "
                         "plain walking is already exact.")
    args = ap.parse_args()

    root = os.path.abspath(args.root)
    out = os.path.abspath(args.out)
    if not os.path.isdir(root):
        sys.exit(f"root not found: {root}")
    os.makedirs(out, exist_ok=True)

    rel_paths = []
    if args.git:
        import subprocess
        r = subprocess.run(["git", "-C", root, "ls-files"],
                           capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit(f"git ls-files failed in {root}: {r.stderr.strip()}")
        rel_paths = sorted(p for p in r.stdout.splitlines() if p)
    else:
        for dirpath, dirnames, filenames in os.walk(root):
            dirnames[:] = sorted(
                d for d in dirnames
                if d not in SKIP_DIRS and (not d.startswith(".") or d == ".github"))
            for fn in sorted(filenames):
                if os.path.abspath(dirpath) == root and fn in SELF_NAMES:
                    continue
                rel_paths.append(
                    os.path.relpath(os.path.join(dirpath, fn), root).replace(os.sep, "/"))
        rel_paths.sort()

    out_rel = os.path.relpath(out, root).replace(os.sep, "/")
    def is_generated(p):
        if os.path.basename(p) not in GENERATED_NAMES:
            return False
        p_dir = os.path.dirname(p)  # "" for files at the pack root
        if os.path.basename(p_dir) == "pack-directory":
            return True  # an existing pack-directory's outputs, any --out
        if out_rel.startswith(".."):
            return False  # --out is outside the pack; nothing else to exclude
        if out_rel == ".":
            return p_dir == ""  # generated files sit directly in --out
        return p_dir == out_rel or p_dir.startswith(out_rel + "/")
    rel_paths = [p for p in rel_paths if not is_generated(p)]

    entries = []
    missing = []
    for rel in rel_paths:
        if True:
            full = os.path.join(root, rel)
            if not os.path.isfile(full):
                # --git lists the git index, not the disk: a tracked file
                # deleted without staging the deletion must not crash the
                # build (review F4) -- skip it and warn.
                missing.append(rel)
                continue
            fn = os.path.basename(rel)
            ext = os.path.splitext(fn)[1].lower()
            if fn == ".gitignore":
                ext = ".gitignore"
            with open(full, "rb") as fh:
                data = fh.read()
            binary = is_binary(full, ext)
            lines, purpose, symbols, includes = [], "", [], []
            nlines = None
            if not binary:
                text = data.decode("utf-8", errors="replace")
                lines = text.splitlines()
                nlines = len(lines)
                purpose = extract_purpose(lines, ext)
                symbols = extract_symbols(lines, ext)
                includes = extract_includes(lines, ext)
            parts = rel.split("/")
            area = "/".join(parts[:2]) if len(parts) > 1 else "(root)"
            entries.append({
                "path": rel,
                "area": area,
                "kind": kind_of(rel, ext),
                "ext": ext,
                "bytes": len(data),
                "lines": nlines,
                "binary": binary,
                "sha256": hashlib.sha256(data).hexdigest(),
                "purpose": purpose,
                "symbols": symbols,
                "includes": includes,
                "tags": tags_of(rel),
            })

    if missing:
        print(f"warning: {len(missing)} indexed path(s) missing on disk, "
              f"skipped: {', '.join(missing)}", file=sys.stderr)
    entries.sort(key=lambda e: e["path"])
    index = {
        "pack": args.pack_name,
        "pack_version": args.pack_version,
        "pack_sha": args.pack_sha,
        "generated_at": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "file_count": len(entries),
        "total_bytes": sum(e["bytes"] for e in entries),
        "files": entries,
    }
    with open(os.path.join(out, "index.json"), "w", encoding="utf-8") as fh:
        json.dump(index, fh, indent=1)
    with open(os.path.join(out, "index.csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(["path", "area", "kind", "ext", "bytes", "lines",
                    "purpose", "symbols", "tags", "sha256"])
        for e in entries:
            w.writerow([e["path"], e["area"], e["kind"], e["ext"], e["bytes"],
                        "" if e["lines"] is None else e["lines"], e["purpose"],
                        ";".join(e["symbols"]), ";".join(e["tags"]), e["sha256"]])
    with open(os.path.join(out, "DIRECTORY.md"), "w", encoding="utf-8") as fh:
        fh.write(f"# {args.pack_name} — searchable directory\n\n")
        fh.write(f"Version: {args.pack_version} · Commit: {args.pack_sha} · "
                 f"Files: {len(entries)} · Total: {index['total_bytes']} bytes · "
                 f"Generated: {index['generated_at']}\n\n")
        fh.write("Purpose lines are extracted from each file itself "
                 "(first heading or first comment) — not summaries. "
                 "Search with `search.py` / `search.sh`; see README.md.\n")
        by_area = {}
        for e in entries:
            by_area.setdefault(e["area"], []).append(e)
        for area in sorted(by_area):
            fh.write(f"\n## {area} ({len(by_area[area])} files)\n\n")
            for e in by_area[area]:
                size = f"{e['bytes']} B"
                ln = f", {e['lines']} lines" if e["lines"] is not None else ", binary"
                fh.write(f"- `{e['path']}` ({size}{ln})")
                if e["purpose"]:
                    fh.write(f" — {e['purpose']}")
                fh.write("\n")
    print(f"indexed {len(entries)} files, {index['total_bytes']} bytes -> {out}")


if __name__ == "__main__":
    main()
