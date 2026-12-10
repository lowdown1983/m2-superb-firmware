#!/usr/bin/env python3
"""Search the M2/SuperB firmware pack using the directory index.

An agent (or human) uses this instead of guessing paths. Every command
prints one line per match:  path  --  purpose line. Add --json for
machine-readable output.

Commands:
    name     PATTERN            files whose path contains PATTERN (or -r regex)
    content  PATTERN            files whose *contents* contain PATTERN (needs the pack)
    symbol   NAME               files that define a function/class named NAME
    tag      TAG                files carrying TAG (see: list tags)
    area     AREA               files under an area, e.g.  area src/m2
    ext      EXT                files with an extension, e.g.  ext .cpp
    describe PATH               full index record for one file
    list     [tags|areas|exts]  the values you can search by
    stats                       pack totals from the index

Options:
    --index PATH   index.json to use (default: index.json beside this script)
    --root  PATH   pack root for `content` (default: $FIRMWARE_PACK_ROOT,
                   else the current directory / this script's folder if either
                   looks like the pack root, i.e. contains src/m2 and VERSION)
    --json         emit JSON instead of lines

Exit codes: 0 = at least one match, 1 = no match, 2 = usage/setup error.
Pattern matching is case-insensitive substring unless -r/--regex is given.
Stdlib only. No network.
"""
import argparse
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def load_index(path):
    if not os.path.isfile(path):
        # Exit 2 (setup error) per the documented contract -- sys.exit(msg)
        # would exit 1, which means "no match" (review F2).
        print(f"index not found: {path} (run build_index.py first)",
              file=sys.stderr)
        sys.exit(2)
    with open(path, encoding="utf-8") as fh:
        return json.load(fh)


def looks_like_root(p):
    return p and os.path.isfile(os.path.join(p, "VERSION")) and \
        os.path.isdir(os.path.join(p, "src", "m2"))


def resolve_root(cli_root, index):
    # HERE is normally the pack-directory/ folder inside the pack, so the
    # pack root is its parent; HERE itself covers the tools-at-root layout.
    for cand in (cli_root, os.environ.get("FIRMWARE_PACK_ROOT"),
                 os.getcwd(), os.path.dirname(HERE), HERE,
                 os.path.join(HERE, "m2-superb-firmware")):
        if looks_like_root(cand):
            return os.path.abspath(cand)
    return None


def compile_rx(pattern):
    try:
        return re.compile(pattern, re.IGNORECASE)
    except re.error as exc:
        # A bad pattern is a setup error (exit 2), never "no match" (F2).
        print(f"bad regex {pattern!r}: {exc}", file=sys.stderr)
        sys.exit(2)


def matcher(pattern, regex):
    if regex:
        rx = compile_rx(pattern)
        return lambda s: bool(rx.search(s or ""))
    p = pattern.lower()
    return lambda s: p in (s or "").lower()


def emit(rows, as_json, fmt):
    if as_json:
        print(json.dumps(rows, indent=1))
    else:
        for r in rows:
            print(fmt(r))
    return 0 if rows else 1


def main():
    ap = argparse.ArgumentParser(description="Search the firmware pack index.")
    ap.add_argument("--index", default=os.path.join(HERE, "index.json"))
    ap.add_argument("--root", default=None)
    ap.add_argument("--json", action="store_true")
    ap.add_argument("-r", "--regex", action="store_true")
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("name", "content", "symbol", "tag", "area", "ext", "describe"):
        p = sub.add_parser(name)
        p.add_argument("pattern")
    lp = sub.add_parser("list")
    lp.add_argument("what", nargs="?", default="areas",
                    choices=["tags", "areas", "exts"])
    sub.add_parser("stats")
    args = ap.parse_args()

    index = load_index(args.index)
    files = index["files"]
    line = lambda e: f"{e['path']}  --  {e['purpose']}" if e["purpose"] else e["path"]

    if args.cmd == "stats":
        rows = {k: index[k] for k in ("pack", "pack_version", "pack_sha",
                                       "file_count", "total_bytes", "generated_at")}
        print(json.dumps(rows, indent=1) if args.json else
              "\n".join(f"{k}: {v}" for k, v in rows.items()))
        return 0

    if args.cmd == "list":
        counts = {}
        key = {"tags": "tags", "areas": "area", "exts": "ext"}[args.what]
        for e in files:
            vals = e[key] if key == "tags" else [e[key]]
            for v in vals:
                if v:
                    counts[v] = counts.get(v, 0) + 1
        rows = [{"value": k, "files": counts[k]}
                for k in sorted(counts, key=lambda k: -counts[k])]
        return emit(rows, args.json, lambda r: f"{r['value']}  ({r['files']} files)")

    if args.cmd == "describe":
        rows = [e for e in files if e["path"] == args.pattern]
        if not rows:
            m = matcher(args.pattern, False)
            rows = [e for e in files if m(e["path"])]
        if args.json or rows:
            print(json.dumps(rows, indent=1))
            return 0 if rows else 1
        return 1

    m = matcher(args.pattern, args.regex)

    if args.cmd == "name":
        rows = [e for e in files if m(e["path"])]
    elif args.cmd == "symbol":
        rows = [e for e in files if any(m(s) for s in e["symbols"])]
    elif args.cmd == "tag":
        rows = [e for e in files if any(m(t) for t in e["tags"])]
    elif args.cmd == "area":
        rows = [e for e in files if m(e["area"]) or e["path"].startswith(args.pattern)]
    elif args.cmd == "ext":
        want = args.pattern.lower()
        if not want.startswith("."):
            want = "." + want
        rows = [e for e in files if e["ext"] == want]
    elif args.cmd == "content":
        root = resolve_root(args.root, index)
        if not root:
            print("content search needs the pack itself: pass --root "
                  "/path/to/m2-superb-firmware or set FIRMWARE_PACK_ROOT",
                  file=sys.stderr)
            return 2
        rx = compile_rx(args.pattern) if args.regex else None
        needle = args.pattern.lower()
        rows = []
        missing = 0
        for e in files:
            if e["binary"]:
                continue
            fp = os.path.join(root, e["path"])
            if not os.path.isfile(fp):
                missing += 1  # counted, warned below -- never silent (F6)
                continue
            try:
                hits = []
                with open(fp, encoding="utf-8", errors="replace") as fh:
                    for i, ln in enumerate(fh, 1):
                        if (rx.search(ln) if rx else needle in ln.lower()):
                            hits.append({"line": i, "text": ln.strip()[:160]})
                            if len(hits) >= 3:
                                break
                if hits:
                    r = dict(e)
                    r["hits"] = hits
                    rows.append(r)
            except OSError:
                continue
        if missing:
            print(f"warning: {missing} indexed file(s) not found under "
                  f"{root} -- results may be incomplete", file=sys.stderr)
        if args.json:
            return emit(rows, True, line)
        for r in rows:
            print(line(r))
            for h in r["hits"]:
                print(f"    L{h['line']}: {h['text']}")
        return 0 if rows else 1
    else:
        ap.print_help()
        return 2
    return emit(rows, args.json, line)


if __name__ == "__main__":
    sys.exit(main())
