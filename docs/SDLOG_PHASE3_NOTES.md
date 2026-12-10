# SD Logging Phase 3 Notes — CAN frames to SD as CRTD (vA8.0)

Implements the approved research memo
(`~/workspace/user/files/Phase_3_research_memo_2_0qmd.md`, checkable
edit list §7 items 1–10). One commit on master: code + CHANGELOG +
`VERSION` vA7.0 → vA8.0 + this file. Item 11 (adversarial review +
bench) is a follow-up, not in this commit.

Evidence labels: **VERIFIED** = compiles / sourced from a primary
source; **INFERRED** = reasoned from code or specs, untested on
hardware; **ESTIMATE** = bounded guess. Bench-dependent claims stay
**INFERRED** until §6 of the memo runs.

## 1. What was built (see CHANGELOG for the full entry)

- `lib/due_can/` — vendored fork of `collin80/due_can@2.1.6`
  (verbatim copy + `README-FORK.md`); fork change #1 = the CRTD tap
  hook, the fork's ONLY functional change. `can_common` stays a
  registry dep. `platformio.ini`: `due_can` removed from
  `[env:m2]`/`[env:bringup]` `lib_deps`, added to `[env:sim_m2]`
  `lib_ignore` (the vA4.0 pattern).
- Funnel tap: `CANRaw::get_rx_buff()` (RX) + both `sendFrame()`
  overloads (TX) → `sdlog::canTapNote(bus, isTx, frame, micros())`
  after `irqRelease()`; `m_busIdx` set in `CANRaw::init()`.
  SWCAN taps in `swcan.cpp` (`getFrame`/`sendFrame`, bus 3).
- `src/m2/sdlog.*`: 32,760 B binary CAN ring (1638 × 20 B,
  overwrite-oldest, `canDrops`), CRTD formatting at drain, second
  file `CANnnnnn.CRD` (8.3), 10 MB rotation, keep-N=10 pruning for
  `CAN*.CRD` and `LOG*.LOG`, ≤4 KB / ~5 ms drain budget per tick,
  `f_sync` every 1 s or 256 KB, `stop()`/`start()` gate both paths.
- Sim: same ring + counters + formatter as a RAM file model, plus
  SIM_M2-only console test hooks; new `sim/tests/test_sdlog_can.py`
  (6 tests).

## 2. Design deltas vs the memo

1. **`m_busIdx` is set in `CANRaw::init()`, not `begin()`.**
   `CANRaw` has no `begin()` — `CAN_COMMON::begin()` is concrete and
   dispatches to the virtual `init()` (`can_common.cpp`), and
   `beginAutoSpeed()` also funnels through `init()`
   (`due_can.cpp`). Setting the index in `init()` covers every begin
   path with `m_pCan` already fixed by the constructor.
   **VERIFIED** against upstream source.
2. **Notes file is `docs/SDLOG_PHASE3_NOTES.md`, not
   `docs/PHASE3_NOTES.md`.** The memo's item 10 named the latter,
   but it already documents the original roadmap Phase 3
   (UDS/diagnostics mode). Overwriting it would destroy history, so
   the notes live under the `SDLOG_` prefix.
3. **"Tests drive `canTapNote()` directly" = SIM_M2-only console
   hooks** (`sdlog cannote <bus> <r|t> <idHex> <ext> <len>
   <dataHex>`, `canflood`, `candump`, `candrain`, `canfiles`,
   `canopen`, `canrotsize`). The sim tests are Python driving the
   sim binary over its console — a C++ function is not directly
   callable from Python, so the hooks are the faithful "unit level"
   drive. All are `#ifdef SIM_M2`; zero production surface.
4. **Sim rotation threshold is adjustable** (`sdlog canrotsize`,
   sim-only, default 10 MB like hardware). The production 10 MB
   threshold is unchanged; the hook exists so rotation/pruning is
   testable without pushing ~200k frames through the console.
5. **`start()` return contract unchanged (LOG-based).** `start()`
   opens the CAN file alongside the LOG file, but a CAN open failure
   is only counted (inside `openCanFile()`), not reflected in the
   return — the existing "ERR no log file open" contract and the
   sim test asserting it are untouched. `tick()`'s backoff retries
   the CAN open.
6. **Independent open-failure streaks, shared 1/s gate.** The memo
   did not specify whether the CAN open shares the LOG backoff; the
   implementation gives CAN its own streak (`canOpenStreak_`) under
   the same once-per-second gate, so a sick path on one file cannot
   wedge the other's backoff.
7. **Item-7 audit: no new `tick()` pump added.** Reviewed every
   unbounded loop: the ELM monitor (`mode_elm.cpp`, the only truly
   unbounded `for(;;)`) already pumps `sdlog::tick()` (vA5.0 note);
   M2RET/MITM/GATEWAY `loop()` bodies are bounded per-pass drains
   that return to `ModeManager::loop()`, which pumps centrally.
   Caveat (adversarial review): MITM/GATEWAY/SLCAN `while
   (Serial.available())` serial drains (`mode_mitm.cpp:335`,
   `mode_gateway.cpp:529`, `mode_slcan.cpp:245`) are uncapped — M2RET
   caps its serial pump at 128 with a comment explaining why. A
   flooding Bee link could delay the central `tick()` pump; drops
   are counted so nothing is silent, but the "bounded" claim carries
   this caveat. The bounded transacts (isotp/kline/j1850/xfer,
   seconds-bounded) stay deliberately unpumped per the `sdlog.h`
   design (the ring absorbs their output).
8. **Prune scan capped at 64 entries** (bounded stack). If a series
   ever exceeded 64 files, pruning still converges over successive
   opens. **INFERRED** adequate; 64 files × 10 MB is already 640 MB.
9. **SWCAN tap sits after the busfilter gate** (not before it):
   the tap sees what the mode sees. due_can-side taps are below all
   *software* filtering by construction (the funnel is below all
   software filters) — but above the hardware mailbox filters, which
   sit below the tap. Every `setRXFilter` call in `src/m2` today uses
   id=0, mask=0 (accept-all, e.g. `mode_elm.cpp:139`), so nothing is
   excluded in practice; a future restrictive hardware filter would
   silently exclude traffic from the log. Documented in `swcan.cpp`.

## 3. RAM budget

Measured from `firmware.elf`: `.bss` 54,484 + `.relocate` 4,248 =
58,732 B of 98,304 (~39.6 KB free for stack/heap). Parent `59d5a41`
`.bss` was 21,300; the delta is 33,184 B = 32,760 (ring) + ~424
(second `FileStore` incl. its 256 B buffer + filenames + counters) —
fully accounted, no hidden static. **VERIFIED** from section sizes;
the build confirms the linker agrees.

## 4. Not in this change (scope guards)

- RX-ID gating draft: untouched. SJW fork change-plan item: untouched
  (the tap is the fork's only functional change; SJW lands later as
  a separate change). `sd-logging-scope.md`: untouched. SuperB:
  untouched. SPIFFS: untouched (already retired).
- No LFN: filenames stay 8.3 (`CANnnnnn.CRD`); the CBC header notes
  the rename-to-`.crtd` path for SavvyCAN.
- The tap path does no SD I/O (ring push only); all file I/O is in
  `tick()`'s drain — same as Phase 2's design.

## 5. Build / test evidence (this commit)

- `pio run -e m2 -e superb -e sim_m2 -e sim_superb`: 4/4 SUCCESS.
  (The stale `.pio/libdeps/m2/due_can` registry copy was deleted
  before building, proving the vendored fork stands alone.)
- `sim/ci.sh`: green, including new `sim/tests/test_sdlog_can.py`
  (6 tests: counters, bad-arg rejection, CRTD line format + CBC
  header, overwrite-oldest + drop counting at 2000 > 1638 ring,
  drain/rotation/keep-10 pruning to CAN00004..CAN00013 with
  `canPruned == 3`, stop/start gating).

## 6. Bench results — PENDING (no bench available)

Memo §6 gates (SD throughput ≥1 MB/s, 5-min flood with
`canDrops == 0`, worst single `f_write` latency <200 ms, SavvyCAN
file check, no-card behavior) were not run — no hardware access in
this session. The numbers in §2 of the memo (416 KB/s worst-case
sustained, 200 ms ring coverage at 8,000 fps) remain **INFERRED**
until measured. Adversarial review is likewise pending (follow-up,
not this commit).

## 7. Open questions for later (not blockers)

- ISR-level timestamping (vs funnel-drain time) — possible later
  refinement, not needed for v1 (memo §2e).
- Enabling LFN for a true `.CRTD` extension — future option with a
  measured RAM cost, not now (memo §2f).
- ~~Two-wrap idle gaps (>~143 min of zero CAN traffic while
  capturing): the epoch-accumulate detects one wrap between
  consecutive drained entries; longer silent gaps are out of scope
  (standard limitation of the technique).~~ **Fixed in the review
  pass (commit after 27220bd):** the entry-chained `WrapExt` is
  replaced by the live-clock-driven `WrapClock` — `tick()` samples
  `micros()` every pass, so the epoch can never miss a wrap even
  with zero traffic, and entries are placed against the current
  epoch (pulled back one wrap only if they'd otherwise land >2^31
  µs in the future). Residual limit, fundamental to 32-bit stamps:
  an entry older than one full wrap period still sitting in the
  ring is ambiguous — unreachable in practice (<0.38 fps for
  71.6 min without the ring overwriting it).

## 8. Adversarial review fixes (post-27220bd commit)

Independent review of 27220bd returned 1 BLOCKER, 2 SHOULD-FIX,
8 NITs (report in the review handoff; code untouched by the
reviewer). All fixed in the follow-up commit:

- **BLOCKER — CRTD bus column off-by-one:** the hardware emitted
  0/1/2 while every doc, the CBC header, and the sim tests said
  1/2/3 (the sim `cannote` hook takes 1..3 from the user, which is
  why the tests masked it). Producers now emit the documented
  1-based map: `m_busIdx = (m_pCan == CAN0) ? 1 : 2`,
  `swcan.cpp` taps pass bus 3; comments + `README-FORK.md` updated.
  No test changes needed.
- **SHOULD-FIX — timestamp across idle gaps:** `WrapExt` →
  `WrapClock` (see §7). `tick()` samples the live clock every pass;
  drain extends entries against the current epoch.
- **SHOULD-FIX — "no card ≈ 2 instructions" overclaim:** the tap
  gates on the *capturing* switch, not card presence — cardless with
  capturing on, frames queue as flight-recorder pre-roll (drained on
  card insert) and `canDrops` climbs. Documented in `sdlog.h`,
  `README-FORK.md`, and here; `sdlog status` drops with "SD CAN
  file: none" are pre-roll churn, not SD-stall loss.
- **NITs:** RTR bit stored in entry flags bit 2 (rendered as
  0-length data lines; CBC header notes the CRTD limitation);
  `canFiles()`/`canBytes()` comments corrected to boot-cumulative;
  RAM §3 restated with measured numbers; `canTestDrain` rotation
  loop gets a break-guard against the 32-file RAM model cap;
  rotation flush-failure behavior consciously kept as the Phase 2
  pattern (count the failure, continue opening the next file —
  halting everything on a rotation flush would lose the rotation;
  counted, never silent); item-7 "bounded" claim carries the
  uncapped-`Serial.available()` caveat; "pre-any-filter" reworded
  (nit: hardware mailbox filters sit below the tap).
