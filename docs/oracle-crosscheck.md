# B2 oracle cross-checks (2026-10-15)

External oracle tools used to cross-check our sim's ISO-TP / UDS / ELM
formats. Nothing vendored into firmware. All oracle runs were read-only
against our code (no oracle code was copied in).

Tools (versions as run):
- udsoncan 1.26.1 + python-can 4.6.1 + can-isotp (provides `isotp` v2)
  — `sim/tests/test_oracle_udsoncan.py`
- ELM327-emulator, serignemor fork, installed from
  `github.com/serignemor/elm327-emulator` — `sim/oracle/elm_diff.py`,
  raw output `sim/oracle/elm_diff_20261015.txt`
- isotp-c, SimonCahill/isotp-c (cloned to /tmp, read-only)
- iso14229, driftregion/iso14229 (cloned to /tmp, read-only)

## 1. ISO-TP encode/decode vs can-isotp (oracle test, 7 tests, green)

- VIN response (`62 F1 90` + 17 ASCII) encodes to the exact FF/CF byte
  sequence our sim ECU emits. Feeding our sim's VIN frames into the
  oracle reassembles the same payload. **Our TX framing is byte-exact
  vs the reference stack.**
- BS=1: oracle receiver sends FC `30 01 00`, one CF per FC — same as
  our sim's BS=1 behavior.
- 32-bit FF escape: oracle emits `10 00` + 32-bit length for a
  > 4095-byte payload — same format our sim's RX escape path accepts.
- Wrong-SN CF: oracle surfaces `WrongSequenceNumberError`; our sim
  aborts silently. Both conform; the difference is error visibility,
  not behavior.
- FC policy difference (documented, not a failure): oracle default FC
  is BS=8 (`30 08 00`); our sim sends BS=0 (`30 00 00`). Both valid.

## 2. P2* scaling — real bug caught by the oracle, fixed in B2

Our B1 0x50 fixture sent P2* raw `0x1388`, documented as "5000 ms".
P2* is **10 ms units** per ISO 14229-1 — confirmed independently by
iso14229 (`UnpackBEu16(...) * 10U`) and udsoncan
(`(b * 10) / 1000`). The B1 bytes decoded to **50 s**, not 5000 ms.
Fixed: P2* raw `0x01F4` (500 x 10 ms = 5000 ms). P2 is 1 ms units
(`0x0032` = 50 ms, unchanged). The oracle test now pins the scaling via
`DiagnosticSessionControl.interpret_response` (P2 = 0.05 s, P2* = 5.0 s).

## 3. isotp-c read-only cross-check (SimonCahill/isotp-c)

- STmin decode matches ours exactly: 0x00–0x7F = ms, 0xF1–0xF9 =
  100–900 µs. `ISO_TP_DEFAULT_ST_MIN_US = 0`, so its max() clamp is a
  no-op — STmin used exactly as received, as in our sim.
- FC WAIT **restarts N_Bs** (timer refreshed on every valid FC). This
  confirms the knowledge-pack Job C finding that our *firmware* does
  not restart N_Bs on WAIT. Our *sim* aborts on the first WAIT, which
  is stricter than isotp-c (`ISO_TP_MAX_WFT_NUMBER = 1`: allows one
  WAIT, aborts on the second).
- Wrong SN → protocol result `WRONG_SN` + abort. Matches our sim's
  abort.
- Default FC BS = 8 (`ISO_TP_DEFAULT_BLOCK_SIZE`), matching can-isotp.
- Timeouts: isotp-c defaults N_Bs/N_Cr to 100 ms. Our sim has **no**
  receive/transmit timeouts (tests drive sequences to completion).
  Design decision for a test sim, documented here so it is not mistaken
  for a conformance claim.

## 4. iso14229 read-only cross-check (driftregion/iso14229)

- Its ISO-TP layer **delegates to isotp-c** (`UDSTpISOTpC_t` wraps
  `IsoTpLink`). It is not an independent second transport
  implementation — the iso14229 transport cross-check collapses to §3.
- Client parses P2 (1 ms units) and P2* (10 ms units) from the 0x50
  response — the second confirmation behind the §2 fix.
- Client handles RCRRP (NRC 0x78) with a P2* timer. Our sim ECU never
  sends 0x78. Difference noted, not a gap for a test sim.
- Server has SecurityAccess brute-force hardening (auth-fail timer,
  boot delay). Our sim's 3-strikes lockout is a simplified version of
  the same idea; the concept aligns.
- Client has a `cfg_ignore_srv_sess_timing` option (ignore P2/P2*) —
  mirrors the pack finding that our *firmware* ignores P2/P2* in the
  0x50 response (firmware-side, out of B2 scope).

## 5. ELM327 differential vs ELM327-emulator (68 commands)

Raw output: `sim/oracle/elm_diff_20261015.txt`. Recorded run:
39 SAME / 29 DIFF (an earlier run gave 36/32 — the count itself is
run-dependent, see the ATMR finding below).

**Agreement (the common v1.5 surface matches):** echo, headers,
linefeeds, spaces, allow-long, CAN auto-formatting, adaptive timing,
protocols 6/7/8/9/B/C, PC, D, IB, KW0/KW1. Both report `ELM327 v1.5`.

**Intentional differences:** ATI appends our version + SHA (`ELM327
v1.5 vA2.0 d354db4`); AT@1 returns `M2-SuperB`; ATDP/ATDPN report the
fixed protocol (`6`) where the emulator reports AUTO (`A6`); ATRV
12.4V vs 13.1V (both sim values).

**Findings (follow-ups, NOT fixed in B2 — oracle scope is report-only):**

1. **ATMR poisons our ELM's command sequencing.** After `ATMR`, our
   side enters a monitor mode that does not return to command mode
   cleanly: subsequent commands get shifted, fragmented, or lost
   responses (`STOPPED`, `TMT ?`, one-command lag), and the outcome is
   timing-dependent (hence the run-to-run SAME/DIFF count drift). The
   emulator answers `?` and stays in command mode. Our ATMR/ATMT
   monitor path needs a look before any app that sends ATMR is trusted.
2. **OBD modes 03/04/07/09 return UDS NRCs** (`7F 03 11`, `7F 09
   11`, …) where the emulator returns `NO DATA`. Our ELM forwards the
   sim ECU's NRC for unimplemented services; a real ELM returns `NO
   DATA` when the ECU doesn't answer an OBD-mode request. Whether the
   fix belongs in the ELM layer (map unimplemented OBD modes to
   NO DATA) or the ECU layer is an open design question.
3. **PID coverage gaps (both directions):** ours implements 012F
   (fuel level) where the emulator returns NO DATA; the emulator
   implements 011F (run time) and 0121 (distance with MIL) where ours
   returns NO DATA.

**Emulator quirks (their side, for calibration):** duplicates OBD
responses (`010C`/`010D` returned twice); `SEARCHING...` prefix on
`0100`; multi-frame VIN displayed with `0:`/`1:`/`2:` line prefixes.
ATWS returns the version banner (`ELM327 v1.5`) where ours returns
`OK`. ATSPA (J1939 protocol A) and ATFI (KWP fast init) are accepted
by the emulator and rejected (`?`) by ours — consistent with our
protocol set.

## Upstream re-run (2026-10-18, Ircama/ELM327-emulator 4.0.0)

The 2026-10-15 differential used the serignemor fork; this run re-drives
the same 68-command set (`sim/oracle/elm_diff.py`, unmodified) against
Ircama upstream 4.0.0 (verified Ircama's: PyPI metadata, CC-BY-NC-SA 4.0
badge). Raw table: `sim/oracle/elm_diff_20261018_upstream.txt`. Firmware
under test: vA9.0 (`0a607ff`); sim binaries rebuilt from that HEAD.

- **Counts:** upstream 37 SAME / 31 DIFF vs fork-run 39 SAME / 29 DIFF.
  Only 2 verdict flips, both inside the ATMR fallout zone (`ATSW00`:
  fork SAME OK|OK -> upstream DIFF, ours `? >ATSW00` | emu OK; `ATTP`:
  fork SAME ?|? -> upstream DIFF, ours `OK >ATTP` | emu `?`). All other
  verdicts identical.
- **Upstream's ATMR answer:** `?`, staying in command mode — identical
  to the fork snapshot. Upstream does not implement monitor mode via
  ATMR either.
- **Our ATMR monitor-poisoning CONFIRMED on vA9.0:** after ATMR our side
  still enters monitor mode and never returns cleanly (`ATMT` ->
  `STOPPED`, `ATRD` -> `TMT ?`, `ATSH7E0` -> `STOPPED`, `ATSR7E8` ->
  `TSH7E0 ? >ATSR7E8` one-command lag). This run's cascade lasted
  longer than the fork run's (still lagged at `0100`, recovered by
  `0101`) — consistent with the documented timing-dependence, not a
  new bug. **The ATMR finding is not a fork artifact.**
- **New vs the fork run:** upstream implements `0900` (`49 00 E0 20 00
  00`, mode-09 supported PIDs) where the fork snapshot returned `NO
  DATA`. Finding 2 stands unchanged (`0300`/`0400`/`0700`/`0902` still
  our NRCs vs upstream `NO DATA` / multi-frame VIN). Finding 3
  confirmed on upstream (we answer `012F`, upstream `NO DATA`;
  upstream answers `011F`/`0121`, we answer `NO DATA`).
- Caveat: the diff is timing-sensitive by design (finding 1's drift),
  so exact SAME/DIFF counts wobble run to run; the verdict-level
  conclusions above are stable.
