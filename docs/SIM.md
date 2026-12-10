# SIM — host-native simulation harness

**Status: VERIFIED** — both sim envs compile from the unmodified firmwares and
all 5 smoke tests pass on Linux (2026-10-07).

## What this is

A way to prove the M2 and SuperB firmwares are alive and talking to each
other **without hardware**. Both firmwares compile **unmodified** against sim
shims and run as ordinary Linux programs on your workstation. The Bee UART
link between them is a byte pipe through a small Python broker.

```
                  ┌─────────────────────────────┐
                  │      sim/broker.py          │
                  │  127.0.0.1:14001 ←→ :14002 │
                  │  logs sim/traffic.log      │
                  └──────┬──────────────┬───────┘
                         │ Bee bytes    │ Bee bytes
            ┌────────────▼──┐      ┌────▼──────────────┐
            │ sim_m2        │      │ sim_superb        │
            │ (M2 firmware, │      │ (SuperB firmware, │
            │  unmodified)  │      │  unmodified)      │
            │               │      │                   │
            │ Serial →TCP   │      │ Serial →TCP       │
            │ SerialUSB     │      │ Web GUI → :18080  │
            │  → your       │      │ TCP:23  → :14023  │
            │  terminal     │      │ BT SPP  → :14024  │
            └───────────────┘      └───────────────────┘
```

## What it proves / does NOT prove

**Proves (Marcus's definition of done):**
1. The M2 firmware is present and running — banner + console answers.
2. The SuperB firmware is present and running — web GUI answers.
3. The two communicate over the Bee link — the SuperB's `m2_ok` flag is only
   set after decoding a **real** `F1 7E` `CMD_GET_STATUS` reply from the M2;
   mode switches via the web GUI drive the M2's real mode manager.

**Does NOT prove (stays INFERRED until hardware/vehicle):**
- CAN electrical behavior, bus timing, arbitration — the sim CAN buses are
  **loopbacks** (a sent frame is readable on the same controller), not a
  real two-node bus.
- J1850 PWM/VPW bit timing — the GPIO/interrupt stubs never fire.
- SWCAN transceiver behavior, WiFi/BT radios, NVS wear, 12V rail, timing of
  `millis()`-based state machines under load.
- Anything about a real vehicle. Vehicle-behavior simulation is deferred
  (see Roadmap below).

## Port map

| Port | What | Notes |
|---|---|---|
| 14001 | Broker side A — sim_m2 Bee `Serial` | override: `SIM_BEE_PORT` (M2) |
| 14002 | Broker side B — sim_superb Bee `Serial` | override: `SIM_BEE_PORT` (SuperB) |
| 14003 | Broker fault-control console | text commands: drop/corrupt/none |
| 18080 | SuperB web GUI | firmware's port 80 (80 needs root) |
| 14023 | SuperB TCP:23 bridge | firmware's port 23 (23 needs root) |
| 14024 | BT SPP shim | "BT SPP is TCP in sim" — connect any TCP client |

Baud rate is meaningless in sim (byte pipe); 115200 is documented, not enforced.

## CI gate

GitHub Actions (`.github/workflows/sim-ci.yml`) on every push/PR:

```bash
pio run -e sim_m2 -e sim_superb
python -m pytest sim/tests/ -v
```

Locally the same gate:

```bash
./sim/ci.sh
```

## Interactive console

```bash
cd ~/workspace/m2-superb-firmware
pio run -e sim_m2 -e sim_superb   # or: ./sim/run.sh does this for you
./sim/run.sh
```

`run.sh` builds both envs, starts the broker (log: `sim/traffic.log`), starts
the SuperB sim in the background, waits for all ports, then attaches the
**M2's SerialUSB console to your terminal**. Try:

```
help            # console commands
status          # Mode: m2ret, CAN begun, settings
mode list       # all seven modes
mode elm327     # switch mode (quiesce path runs, instant in sim)
```

Then open **http://127.0.0.1:18080** — the real SuperB web GUI. The status
page shows the M2's live mode/buses (fetched over the virtual Bee link).
Connect a TCP client to **127.0.0.1:14024** (the BT shim) and type `ATI`
after switching the M2 to ELM mode — you'll get `ELM327 v1.5` proxied back
through the SuperB.

Ctrl-C (or Ctrl-D on the console) stops everything.

## Automated smoke test

```bash
cd ~/workspace/m2-superb-firmware
pio run -e sim_m2 -e sim_superb
python3 -m pytest sim/tests/smoke.py -v
```

The test starts its own broker + sims (nothing else may hold the sim ports)
and proves, in order:

| Test | Claim proved |
|---|---|
| `test_a_m2_alive` | M2 boots (banner) and answers `status` → `m2ret` |
| `test_b_superb_alive` | `GET /api/status` → 200 JSON |
| `test_c_bee_link` | `m2_ok:true` — a real `F1 7E` round-trip over the Bee link |
| `test_d_mode_switch_roundtrip` | `POST /mode_set` switches the M2 to `elm327` and back |
| `test_e_bt_app_data_path` | `ATI` over the BT shim → M2 → `ELM327` proxied back |

Exit code is nonzero on any failure. Run it before every flash.

## Reading sim/traffic.log

Every Bee-link byte in both directions, timestamped:

```
2026-10-07T12:52:46.665 B->A 5 bytes: f1 7e 01 02 02 |.~...|
2026-10-07T12:52:46.665 A->B 20 bytes: f1 7e 10 82 00 ... |.~....|
```

`B->A` = SuperB→M2 (`f1 7e 01 02 02` = `CMD_GET_STATUS` request),
`A->B` = M2→SuperB (`82` = reply to command `0x02`). `|...|` is printable
ASCII (`.` = non-printable). This is the fastest way to debug the control
channel: you see exactly what the firmwares put on the wire.

## How it works (for developers)

- `src/sim_shim/` — `Arduino.h` (String, Print, HardwareSerial, GPIO stubs,
  millis/micros/delay, interrupts, EEPROM, map/min/max, ESP.restart),
  `due_can.h` (`CAN_FRAME`/`BytesUnion` copied **verbatim** from
  collin80/can_common so the layout matches; `CANRaw` = virtual loopback),
  `MCP2515_sw_can.h` (same SWcan API, loopback), `sim_main.cpp` (`main()`
  calling the real `setup()`/`loop()`), `sim_support.cpp` (socket/stdio
  transports). M2 pin-name constants (`J1850P_TX` etc.) are repeated
  verbatim from `variants/m2/variant.h` (values only; the variant isn't on
  the sim include path).
- `src/sim_shim_esp/` — `WiFi.h` (real TCP `WiFiServer`/`WiFiClient`; AP/STA
  are recorded no-ops), `WebServer.h` (real HTTP/1.1: chunked streaming
  responses, urlencoded args, multipart upload driving `HTTPUpload`),
  `BluetoothSerial.h` (TCP server standing in for SPP),
  `Preferences.h` (file-backed NVS in `sim/nvs/`).
- `platformio.ini` — `[env:sim_m2]` / `[env:sim_superb]` are **appended**;
  the `[env:m2]` / `[env:superb]` sections are untouched and their
  `build_src_filter` never matches `sim_shim*`.
- `sim/broker.py`, `sim/run.sh`, `sim/tests/smoke.py` — as described above.

**Additive-only rule:** nothing under `src/m2/`, `src/superb/`, `lib/`,
`boards/`, `variants/`, `docs/` (except this file) was modified.

## Verify on Bazzite

```bash
# one-time: PlatformIO + pytest (pick the route from SETUP.md you use)
pip install --user platformio pytest        # or: pipx install platformio

cd ~/workspace/m2-superb-firmware
pio run -e sim_m2 -e sim_superb             # native platform: gcc only, no toolchains
python3 -m pytest sim/tests/smoke.py -v    # expect 5 passed
./sim/run.sh                               # interactive session
```

Notes:
- The `native` platform needs only gcc/make — no ARM/ESP toolchains, no USB.
- If `pio` isn't on PATH in the Flatpak VS Code terminal, run from a host
  terminal or the distrobox described in SETUP.md §1.
- First build downloads the `native` platform (~tens of MB) — needs network.

## Scripted vehicle ECU (Step 2 — 2026-10-10)

`src/sim_shim/vehicle_ecu.*` answers OBD and UDS on CAN0/CAN1 via
`injectFrame()`:

**OBD Mode 01** (ELM path): PIDs 00/05/0B/0C/0D/0F/11/1C/2F — static
INFERRED values (RPM 3000, speed 80 km/h, …).

**UDS** (console `uds …` path):
- 0x10 DiagnosticSessionControl (01/02/03)
- 0x22 ReadDataByIdentifier (F186 session, F187/F188/F18A/F197 part no,
  F190 VIN multi-frame)
- 0x3E TesterPresent
- 0x19 ReadDTCInformation (02 → empty list)
- 0x27 SecurityAccess (seed stub / key reject)
- 0x31 RoutineControl RID F0 (test-only 0x78 knob — see below)
- other SIDs → NRC 0x11

**P1 test-only 0x78 emission knob** (`31 01 F0 <mode>`):

Used by `sim/tests/test_isotp_p1_78.py` to exercise the firmware’s
requestCorrectlyReceived_ResponsePending (NRC 0x78) hold-open / P2*
behaviour without a slow real ECU. Completely inert unless invoked;
any other 0x31 still returns NRC 0x11.

| mode | Behaviour |
|------|-----------|
| 0x01 | `7F 31 78` immediately, then `71 01 F0 01` after ~2000 ms |
| 0x02 | `7F 31 78`, second `7F 31 78` (~400 ms), then positive |
| 0x03 | `7F 31 78`, then final negative `7F 31 22` (~1500 ms) |
| 0x04 | `7F 31 78`, then silence |

Deferred frames are emitted via a non-blocking thread + the normal
`injectSf` path (real single frames, real RX path). Requires
`cap grant 2` (ALLOW_DIAGNOSTIC_WRITE) for the 0x31 request. Timing
is chosen with margin inside the default P2* window (5000 ms).

**P2-2 AE-aware responder:**

When a request arrives with a leading address-extension byte
(EXTENDED / MIXED_11 framing), the sim ECU parses the AE-shifted PCI
and echoes the same AE on every response frame (SF, FF, CF, FC).
Normal (non-AE) framing is unchanged and byte-identical. Configure the
firmware side with:

```
isotp set addrtype 3    # EXTENDED
isotp set addrext <hex> # AE byte the firmware will send and accept
```

Coverage: `sim/tests/test_isotp_ae.py` (round-trip with AE).

Note: AE is detected heuristically — data[0] is treated as AE only when
it is *not* a valid PCI type but data[1] is. So the AE byte must not
have high nibble <= 3 (e.g. 0xF1, 0xA5 work; 0x33 would be misread
as a PCI frame). The firmware side uses explicit `addrtype` config;
only the sim ECU sniffs.

Bus model: same-controller TX is not echoed to own RX (ISO-TP safe).
CAN0 and CAN1 are independent buses (no cross-bridge since 2026-10-12;
the bridge re-injected MITM forwards onto the peer controller). Peer
traffic for tests uses `can inject` or the scripted `vehicle_ecu`.

Tests:
```bash
pio run -e sim_m2 -e sim_superb
python3 -m pytest sim/tests/smoke.py \
  sim/tests/test_vehicle_elm.py sim/tests/test_vehicle_uds.py -v
```

**Fault injection** (`vehicle faultresp …` — one dialect):

Transfer-level (next multi-frame ECU response only, typically VIN
`22 F1 90`):

| mode | Behaviour |
|------|-----------|
| `off` | Clear every arm |
| `wrongsn` | FF, CF(SN=1), CF(SN=3) — skip SN 2 — then continue |
| `stall` | FF, then silence (ignore the tester's FC) |

Frame-level one-shots (next frame of that type; backing bytes intact):

| mode | Behaviour |
|------|-----------|
| `shortsf\|shortff\|shortcf\|shortfc <1..7>` | Declared-DLC override |
| `badfc <0..15>` | Flow Status override on the next FC we emit |
| `waitfc <0..3>` | Next request-side MF: emit N WAIT FCs then CTS (A2-2) |

Coverage: `sim/tests/test_isotp_p2_faults.py` (wrongsn / stall / shortcf 4
plus shortsf / shortff / shortfc / badfc / waitfc DLC-FS suite) and
`sim/tests/test_isotp_a2.py` (A2-2 WAIT → N_Bs restart). For `stall`,
tests shorten N_Cr via `isotp set ncr 400` and restore afterward.

**Hostile-traffic arm** (`vehicle gatejunk off|sf|ff` — vA17.0, one-shot):
the ECU precedes its next mode-01 response, inside the same receive
window, with broadcast-shaped traffic on non-response IDs — `sf`: one
forged Single Frame on `0x0C9` carrying `41 <pid> BE EF`; `ff`: six
First Frames (len 20) on six distinct IDs (more than the firmware's 4
reassembly slots). Exists because `requestMulti()` drains the bus
before transmitting, so `can inject` traffic can never land mid-window.
Coverage: `sim/tests/test_rx_id_gate.py`.

Bus model: same-controller TX is not echoed to own RX (ISO-TP safe).
CAN0 and CAN1 are independent buses (no cross-bridge since 2026-10-12;
the bridge re-injected MITM forwards onto the peer controller). Peer
traffic for tests uses `can inject` or the scripted `vehicle_ecu`.

Tests:
```bash
pio run -e sim_m2 -e sim_superb
python3 -m pytest sim/tests/smoke.py \
  sim/tests/test_vehicle_elm.py sim/tests/test_vehicle_uds.py -v
```

## Vehicle set / ramp (Option 1 — 2026-10-10)

Sim console (M2 SerialUSB) commands intercepted before firmware:

```
vehicle set  rpm|speed|coolant|throttle <value>
vehicle ramp rpm|speed|coolant|throttle <from> <to> <steps>
vehicle show
vehicle broadcast on|off|status|tick
```

Ramp advances one step each time that OBD PID is read. Encoding:
rpm×4, coolant+40, throttle%→0..255. `src/sim_shim` only.

## Multi-ECU + broadcasts (slice 1 — 2026-10-15)

Hardcoded second ECU and fire-and-forget background frames. No config file.

| ECU | phys 11 / 29 | resp 11 / 29 | Notes |
|-----|----------------|--------------|-------|
| 0 | 7E0 / 18DA10F1 | 7E8 / 18DAF110 | Default functional responder |
| 1 | 7E1 / 18DA11F1 | 7E9 / 18DAF111 | Physical only |

Functional `7DF` / `18DB33F1` → ECU0 only (multi-response parked).

**Broadcasts** (Can0 only, **default OFF**):

| ID | Role (INFERRED payload) |
|----|-------------------------|
| 0x0C9 | ign + RPM |
| 0x3E9 | speed |
| 0x1A1 | throttle |
| 0x1F5 | PRNDL |

Advanced only by `vehicle broadcast tick` (deterministic; not wall-clock).
Leaving broadcasts ON would break exact-count assertions in
`test_vehicle_mf.py` (BS=1 len==1, BS=2 len==2).

Tests: `sim/tests/test_vehicle_multi.py`.

## B1 — sim ECU gaps (2026-10-15)

**Request-side MF reassembly.** `onTx` accepts First Frames, answers with
Flow Control (BS=0, STmin=0), reassembles Consecutive Frames, and dispatches
the complete request to the UDS handler — so the sim ECU can receive
multi-frame UDS requests, not just send multi-frame responses. 32-bit FF
escape supported. One outstanding MF request per bus; a new FF/SF on a bus
aborts that bus's reception. No wall-clock receive timeout. RX buffer
256 B; an oversize FF gets FC Overflow (FS=2) and no dispatch.

**STmin pacing on TX.** CFs are now spaced by the FC's STmin (real sleep:
0x00–0x7F = ms, 0xF1–0xF9 = 100–900 µs, reserved → 0). This replaces the
earlier "STmin treated as 0" behavior.

**0x27 SecurityAccess.** Varying seed (deterministic LCG), key =
seed ^ 0xA5A5A5A5 — an arbitrary TEST-ONLY fixture formula, NOT an OEM
algorithm. Three bad keys → lockout (NRC 0x36) until a successful 0x10
session change resets it. Levels other than 1/2 → NRC 0x12.

**0x10.** The 0x50 response carries P2/P2* FIXTURE bytes (P2 = 50 ms at
1 ms units; P2* = 5000 ms at 10 ms units, raw 0x01F4) and resets
SecurityAccess state. The B1 fixture originally sent raw 0x1388 for P2*,
which decodes to 50 s — the B2 oracle cross-check caught it and the bytes
were corrected (see `docs/oracle-crosscheck.md`).

## B2 — oracle cross-checks (2026-10-15)

External oracle tools, nothing vendored into firmware:

- `sim/tests/test_oracle_udsoncan.py` — udsoncan + can-isotp (ISO-TP)
  encode/decode vs our fixed vectors; UDS codec checks. Skipped unless
  the packages are installed (`pip install udsoncan python-can
  can-isotp`; CI installs them).
- `sim/oracle/elm_diff.py` — differential ELM327 test: same fixed AT/OBD
  command set against our ELM mode and ELM327-emulator (TCP mode).
  Raw output: `sim/oracle/elm_diff_20261015.txt`.
- Findings note: `docs/oracle-crosscheck.md` (includes the isotp-c and
  iso14229 read-only cross-checks).

Tests: `sim/tests/test_vehicle_mf.py` (receive / escape / overflow /
wrong-SN / pacing), `sim/tests/test_vehicle_uds.py` (0x27 flow, 0x10 P2/P2*).

## Fault injection (Step 3 — 2026-10-10)

Broker control port `127.0.0.1:14003` (one line per command):

```
none
status
drop   A|B|both <0-100>
corrupt A|B|both <0-100>
dropn  A|B <n>
help
```

`drop both 100` makes SuperB report `m2_ok:false`; `none` recovers without
restarting the sims. Tests: `sim/tests/test_bee_fault.py`.

## OBD2 poller (sim)

`sim/tests/test_obd2_poller.py` drives console `mode obd2` + `obd2 start`
against `vehicle_ecu`. SuperB `/api/obd2` must show CSV lines
`ts,svc,pid,value` for 01,0C / 01,0D (and live rpm after `vehicle set`).

## MITM (sim)

`can inject <bus> <idHex> <dataHex>` (sim console) + `sim/tests/test_mitm.py`
exercise drop / log / default-pass rules. CAN0 and CAN1 are independent
(no cross-bridge), so MITM forwards never loop back onto the peer
controller; firmware `loopWinMs` remains as defense-in-depth.

## Roadmap (deferred)

- **Scripted vehicle depth:** more UDS services (0x14 clear DTC, 0x2E
  write), Mode 09 OBD multi-frame, periodic broadcast frames,
  python-driven scenario scripts.
- **Fault injection:** done (broker :14003); deeper protocol-level mutators optional.
- **J1850 timing sim:** virtual microsecond-accurate GPIO for the PWM/VPW
  driver (still INFERRED vs. silicon, but exercises the bit logic).
- **CI:** done — `.github/workflows/sim-ci.yml` + local `./sim/ci.sh`.
