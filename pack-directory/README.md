# Pack Directory — Searchable Index & Agent Search Scripts

This folder ships inside the firmware pack so any agent (or human) handed
the pack can find files by name, content, symbol, tag, area, or extension
instead of guessing paths.

## What's here

| File | What it is |
|---|---|
| `DIRECTORY.md` | Human-readable catalog, grouped by area, one line per file with size, line count, and a purpose line |
| `index.json` | Machine-readable index — the file `search.py` reads. Per file: path, area, kind, ext, bytes, lines, sha256, purpose, symbols defined, `#include`/imports, tags |
| `index.csv` | Same index as a flat table (spreadsheet / `grep` / `awk` friendly) |
| `search.py` | The search tool (Python 3, stdlib only, no network) |
| `search.sh` | Same tool as `./search.sh …` — identical arguments |
| `build_index.py` | Regenerates `DIRECTORY.md` / `index.json` / `index.csv` |

**Purpose lines are extracted, not written.** Each one is the file's own
first heading or first comment line, so quoting it is quoting the source,
not a summary. Files with no comment to extract (JSON, `.properties`,
data files) have a blank purpose rather than an invented one.
Symbols are regex-extracted (definitions *and* header declarations, max
250 per file) — good enough to find *where* something lives; it is not a
compiler AST, so verify the hit in the file before citing it.

**What the index covers:** every file in the pack *except* the three
generated files in this folder (`index.json`, `index.csv`, `DIRECTORY.md`)
— a generated index cannot list its own hash, because writing it changes
it. The tool scripts and this README *are* indexed: they are stable pack
content. In `--git` mode, untracked working-tree files (logs, caches) are
never indexed; in walk mode only known cache dirs are skipped — an
unpacked zip contains neither kind of stray file.

## Searching — what each command does and why

Run from this folder (or anywhere, with `--index` / `--root` as needed).
Exit code is the pass/fail signal: **0 = at least one match, 1 = no
match, 2 = setup error**.

```sh
./search.sh name mode_elm
```
Finds files by path/name, when you know (part of) a filename.
→ `src/m2/mode_elm.cpp`, `src/m2/mode_elm.h`

```sh
./search.sh symbol requestMode
```
Finds which files **define or declare** a function/class — instead of
grepping and wading through every call site.
→ `src/m2/mode_manager.cpp` (definition) + `src/m2/mode_manager.h` (declaration)

```sh
./search.sh content "quiesces the buses"
```
Full-text search inside the files, up to 3 matching lines with line
numbers per file. This one reads the pack itself: run it from inside the
pack (root or this folder both work), or pass
`--root /path/to/m2-superb-firmware`, or set `FIRMWARE_PACK_ROOT`.
All other commands need only `index.json`.

```sh
./search.sh tag isotp                 # by topic tag (elm, uds, can, sdlog, sim, …)
./search.sh area src/m2               # everything in one area
./search.sh ext .cpp                  # by extension
./search.sh describe src/m2/isotp.h   # full record for one file (sha256, symbols, includes)
./search.sh list tags                 # every tag/area/ext you can search by, with counts
./search.sh stats                     # pack identity and totals from the index
./search.sh --json name mode_stn      # JSON output, for programmatic use
./search.sh -r name "test_.*isotp"    # regex instead of substring
```
Matching is case-insensitive substring unless `-r` is given.

## Regenerating the index

After any repo change that adds/removes/changes files, regenerate before
committing (one index per version, like the version bump itself).
`git add` any brand-new files *first*: `--git` reads the git index, so an
unstaged new file would be left out of the directory, and a tracked file
deleted without staging is skipped with a warning instead of indexed.

From the **repo root of a git working tree** — `--git` indexes tracked
files only, so untracked logs/caches in a working tree stay out:

```sh
python3 pack-directory/build_index.py --root . --out pack-directory \
    --pack-version <vAX.Y> --pack-sha <short-sha> --git
```

From an **unpacked pack zip** (no `.git`; the tree is already exactly the
pack, so plain walking is correct there):

```sh
python3 pack-directory/build_index.py --root . --out pack-directory \
    --pack-version <vAX.Y> --pack-sha <short-sha>
```

Pass = the printed file count and byte total match the pack being
indexed. Fail = counts differ → wrong root, or a dirty working tree
indexed without `--git`.

Note on `pack_sha`: the in-repo index deliberately leaves it **blank**.
A commit cannot name its own SHA — the commit does not exist until the
index is committed, and its hash depends on the index's contents. The
per-file sha256 values are exact; the pack-level identity is the version
above plus the shipping commit, which the zip filename and `git log`
carry. (The standalone directory built outside the repo *after* a commit
can and does name that commit.)
