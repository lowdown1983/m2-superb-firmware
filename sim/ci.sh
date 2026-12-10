#!/usr/bin/env bash
# Local mirror of .github/workflows/sim-ci.yml — same gate, no cloud required.
# Usage (from project root):  ./sim/ci.sh
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

# ---- pin-255 gate (keep in sync with .github/workflows/sim-ci.yml) ----
# WHY: due_can's CANRaw constructors default the transceiver-enable pin to
# Arduino 50/48. On the M2 those pins are J1850_PWM_VPW (50) and the 5V
# buck-boost control (48): if begin() runs with the default, due_can init()
# drives them and corrupts J1850/power state. Passing 255 as the enable pin
# makes init() skip pin driving entirely (see mode_manager.cpp header;
# VERIFIED from due_can + variant sources). The invariant used to rest on
# convention alone — this gate enforces it.
# HOW: every begin() call in the due_can trees (src/m2, src/bringup) must
# either take the ", 255)" form (any receiver, incl. CANRaw*) or be a known
# non-CAN receiver (Serial/SPI/mode manager). Anything else FAILS CLOSED:
# a new call site gets a human review instead of a silent pass. Scope is
# m2+bringup only — the SuperB (ESP32) has no due_can. Full-line comments
# are excluded (they document the rule); call sites are single-line by
# codebase convention. Known lint limits: a begin() split across lines or
# inside a /* */ block would evade the grep — the fail-closed review of
# new begin() sites in diff review remains the backstop.
echo "==> pin-255 gate: due_can begin() must pass enable pin 255"
pin_violations="$(
  grep -rnE '[A-Za-z_][A-Za-z0-9_]*(->|\.)begin\(' src/m2 src/bringup \
      --include='*.cpp' --include='*.h' \
    | grep -vE '^[^:]+:[0-9]+:[[:space:]]*//' \
    | grep -vE '(->|\.)begin\([^)]*,[[:space:]]*255[[:space:]]*\)' \
    | grep -vE '\b(Serial|SerialUSB|Serial1|Serial2|SPI|modeManager)\.begin\(' \
    || true
)"
if [ -n "$pin_violations" ]; then
  echo "PIN-255 GATE FAILED — begin() without enable pin 255, or an unreviewed begin() receiver:" >&2
  echo "$pin_violations" >&2
  echo "Fix: pass 255 (Can0.begin(baud, 255)). If the receiver is NOT due_can, add it to the allow-list in sim/ci.sh AND .github/workflows/sim-ci.yml only after verifying it cannot drive pins 50/48." >&2
  exit 1
fi
echo "OK: all due_can begin() sites pass 255"

if ! command -v pio >/dev/null 2>&1; then
  echo "pio not on PATH — install PlatformIO (pip install platformio)" >&2
  exit 1
fi
if ! python3 -c "import pytest" 2>/dev/null; then
  echo "pytest missing — pip install pytest" >&2
  exit 1
fi

echo "==> pio run -e sim_m2 -e sim_superb"
pio run -e sim_m2 -e sim_superb

echo "==> pytest sim/tests/"
python3 -m pytest sim/tests/ -v --tb=short

echo "OK: sim CI gate passed"
