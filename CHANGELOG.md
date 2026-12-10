# Changelog — M2/SuperB Firmware

All notable changes to the M2/SuperB ten-mode firmware. Dates are the dates
work landed, per the phase notes and audit reports in `docs/` and
`audit-2026-10-08/`. Evidence labels used throughout the source notes:
**VERIFIED** = compiles and/or sourced from a primary source;
**INFERRED** = hardware behavior assumed but untested (no bench until
2026-10-08; Bolt EV in-vehicle testing from 2026-10-08 is CAN-only).

## [Unreleased]

### vA27 Tier A M24 decision: option (a) reset-on-reselect (2026-11-02 — vA36.0)
- **Why.** M24 was the one Tier A item held out of Waves 1–5
  by design: same-mode SET_MODE was a no-op that preserved
  an escalated grant, contradicting the documented "grant
  resets on EVERY mode entry" rule, while the SuperB UI
  reported "Switched to …" either way. Marcus decided
  option (a) on 2026-11-02, after Wave 5 finished.
- **What.** One line in `ModeManager::requestMode()`: on
  the same-mode early return, `capgate::enterMode()` now
  runs before `return true`, resetting the grant to the
  mode default. The console keeps its pinned line
  verbatim ("Already in that mode.") and reports the
  reset on a second line ("[cap] grant reset to mode
  default."). This covers the console, mm, and web
  paths alike — all of them go through `requestMode()`.
- **What this is not.** A grant-only reset: no bus
  quiesce, no mode re-entry, no session/bus state
  touched — unlike `reacquire()`, which re-enters fully
  (and also resets the grant). PROG's default IS
  ALLOW_FLASH_PROGRAMMING, so resetting there changes
  nothing; MITM (default READ_ONLY) is where it bites.
  The SuperB "/mode_set" success text still reads
  "Switched to … . Buses were quiesced first." for a
  same-mode request — both claims in that sentence are
  still false (no switch happened, no buses were
  quiesced); what is now true is the safety assumption
  behind it, that an escalation no longer survives a
  reported switch. That text remains a leftover
  inaccuracy, deliberately NOT bundled here (it needs
  its own small web-text decision).
- **Pass/fail.** Builds green; sim gate green on the final
  tree (222 passed, 1 skipped — oracle, pio-venv lacks
  udsoncan — 0 failures; a first gate run on the
  pre-review-fix tree was stopped early once review
  showed it would fail sim T4 on the old console
  message, and re-run in full after the fix);
  bench proof owed: escalate in MITM, re-select MITM,
  confirm the next gated command refuses until re-grant.
- **What this completes.** With M24 decided, the vA27
  Tier A set is fully closed: 52 of 56 items ported or
  decided across Waves 1–5 + M24 (4 SKIP were already
  present via vA28.0). Tier B remainders stay open and
  are not bundled here.

### vA27 Tier A Wave 5 port: M5, N2, N3, N6, N4, N26, N33, N34, N38, N39, N13, N14, N43, N44 (2026-11-02 — vA35.0)
- **Why.** Wave 5 of the port list
  (`~/workspace/your_files/va27-tier-a-port-list-DRAFT-2026-11-01.md`):
  scripts, docs, and labels. Cheap, and no device behaviour
  change except where noted.
- **What.** (1) M5, `git_sha.py` now warns when the tree is
  dirty ("do not use this build for a kit") and when the
  VERSION-SHA stamp exceeds 30 chars (the M2 blob truncates
  there). No dirty suffix is appended — that would break
  `confirmBoot` equality unless `sign_ota.py` changed in
  lockstep (Tier B). (2) N2, `sign_ota.py`: a missing
  `ota_pubkey.h` is now an error unless `--no-pubkey-check`
  is explicitly given (warning-only fallback inverted), and
  `--verify` also runs `check_pubkey()` against the baked
  header when present and reports both results, so a
  package that self-verifies but mismatches the baked key
  is caught before it reaches a device that will reject
  it. (3) N3, `ota_keygen.py`: `KEY_DIR` is re-tightened
  to 0700 unconditionally (makedirs honours mode only on
  creation), and the rotation-backup suffix now loops
  (.1, .2, …) until unused instead of overwriting on a
  second collision. (4) N6, `[env:bringup]`
  `extra_scripts` now matches `[env:m2]`
  (`pre:scripts/git_sha.py` + `scripts/check_flash_slots.py`).
  (5) N4, `flashstore.h` no longer carries the stale
  hard-coded byte count; it points at the
  `check_flash_slots.py` guard output as the source of
  truth. The 256 KiB bank-boundary / RAM-placement question
  stays Tier B — this comment change settles nothing about
  it. (6) N26, the M2-branch HSMCI MCDA3 `PIO_Configure`
  now takes its configuration field from
  `g_APinDescription` like the other five pins — one-token
  fix, zero behaviour change today (both tables list
  PA24/MCDA3 as PIO_PERIPH_A, PIO_DEFAULT). (7) N33,
  doc-only truth correction: `autodet.h`, the console
  `autodetect` message, and the NOT FOUND scan-result
  print now state that TX consent currently enables no
  active probe (K-line probe is a stub, J1850/SWCAN
  stages are passive-only). Real active probing stays
  Tier B. (8) N34, doc only: `autodet.h` documents the
  29-bit known-ID blind spot (no 29-bit known set
  invented — OEM-specific, INFERRED); the cancelled-flag
  wire change stays Tier B. (9) N38, "suspended on arm"
  corrections: `prog status` label, both headers, both
  docs, the manager resources print, and six user-visible
  "PROG entry" suspension strings (MITM/gateway suspend
  notices, gateway re-enable notice, SuperB safety summary
  and status row) now say arm, not entry — and
  `mitmSuspended` now reports the most recent arm's
  suspend count in this session via new
  `prog::setMitmSuspended()`, called from console
  `prog arm` and `mmProgArmCb` (previously the count
  was discarded, so status always reported 0 while rules
  had in fact been cleared; re-entering PROG without an
  arm resets it to 0, while rules cleared by an earlier
  session's arm stay cleared).
  Suspension behaviour unchanged by design; reverting to
  entry-suspension is Tier B and NOT recommended without
  revisiting the B6 button-cycle rationale. (10) N39,
  `capgate::escalate()` in SLCAN/HARNESS modes now
  prints a SerialUSB warning + dbg line (grant unchanged,
  still fail-closed); semantics unchanged, and the
  same-mode grant question stays M24. (11) N13, comment
  fix only: the UDS session timeout fires regardless of
  tester-present traffic (transact() advances lastActivity
  only on a response, suppressed tester-present yields
  none). Plumbing transmit success into lastActivity, or
  a written fail-safe acceptance, stays a separate
  decision. (12) N14, log only: an ECU P2* the clamp
  rejects now logs instead of silently keeping the 5000 ms
  default; widening `p2StarMs` to uint32_t and the legal
  maximum stay Tier B. (13) N43, label only: the web baud
  log now reads "(staged — applies on next M2RET entry
  only)" and the settings page says so too; whitelist
  unification and per-mode staged consumption stay Tier
  B. (14) N44, one-comment fix: the GET_STATUS version
  contract now says "1..30" (was "1..32", which cannot
  fit the 48-byte frame cap); behaviour unchanged and
  already correct (verLen clamped to 30).
- **Pass/fail.** Builds green (all 5 envs incl. bringup);
  sim gate green on the final tree (222 passed, 1 skipped
  — oracle, pio-venv lacks udsoncan — 0 failures; an
  earlier gate run was killed by a runtime restart 7
  minutes in and re-run in full on the final tree, with
  its log kept in the workspace);
  bench/field proof: none of these fourteen changes a
  device behaviour that needs a car run, except N38's
  status count (console `prog status` after an arm with
  rules present) and N26's SD path (any SD read/write
  after the pin-table fix) — both bench-checkable.
- **What this is not.** This is Wave 5 only, and it
  completes the Tier A port list: 51 of 56 items ported
  across Waves 1–5 (4 SKIPs were already present via
  vA28.0, 1 DECIDE). What remains is the M24 decision
  (same-mode grant semantics, option (a) reset-on-reselect
  or (b) honest "already in mode, grant unchanged" text),
  plus every Tier B remainder named above — none bundled
  here.

### vA27 Tier A Wave 4 port: M12, N7, N8, N9, N31, N32, N30, N15, N10, N11, N12, N18, N19 (2026-11-01 — vA34.0)
- **Why.** Wave 4 of the port list
  (`~/workspace/your_files/va27-tier-a-port-list-DRAFT-2026-11-01.md`):
  M2RET/SLCAN/OBD2 correctness and visibility, ported as
  written in the vA27 report's Correction paragraphs.
- **What.** (1) M12, SLCAN `begin()` now resets the five
  power-on defaults — `accMask=0`, `accCode=0`,
  `accExt=false`, `timestamps=false`, `speed=500000` — so a
  reopened channel no longer silently filters frames or uses
  stale settings the host never asked for. (2) N7, M2RET
  parser per-state 10 ms expiry: a timestamp is recorded on
  every state entry, and `handleByte()` expires any non-IDLE
  state after `mm::kSawF1TimeoutMs` (10 ms) back to IDLE
  with step = 0, generalising the old GET_COMMAND-only
  expiry. (3) N8, M2RET `applyCanBusConfig()`: the baud
  allow-list check now runs before the flag-bit/S-pin block;
  on an invalid baud with flag bits set, `enabled = false`,
  `listenOnly = false`, and it returns before touching the
  S-pin. (4) N9, M2RET SET_EXT_BUSES: `swcanSpeed` is now
  assigned only after a successful `reconfigure()`/`acquire()`
  (previous value kept on failure). The listen-only flag
  stays unconditional (it stages safely even when
  unacquired); guarding it behind reconfigure success would
  have left a stale listen mode for a later re-acquire.
  (5) N31,
  MITM loop suppression now compares the frame format:
  `FwdRec` gained `ext`, stored in `recordForward()` and
  compared in `loopSuppressed()`, so a genuine 29-bit frame
  can no longer be suppressed as an 11-bit frame's echo.
  (6) N32, MODIFY out-of-range visibility only: MITM gained
  a `stats.modSkipped` counter (console stats; the 37-byte
  mm blob is a fixed wire format and deliberately
  unchanged) and gateway gained a per-mapping `modSkipped`
  counter (shown in `gateway map list`), each with a dbg
  line carrying rule/mapping index, id, and length. The
  forward-vs-drop decision is deliberately NOT changed.
  (7) N30, gateway `handleRx()` fallthrough now counts
  `stats.dropUnmatched`, feeds `busstat::noteDropped()` on
  the source bus, and is shown in `gateway status`; the
  `mmStats()` wire blob is deliberately unchanged (fixed
  format). (8) N15, ISO-TP: `waitFrame()` cross-format
  drops now go through the existing drop-counting path
  (`busstat::noteDropped`) instead of the uncounted
  `continue`, and `requestMulti()` moves the
  `lastActivity` assignment to after the AE check, so
  stray-address-extension frames no longer prolong the
  collection window. Slot-reuse counting stays Tier B.
  (9) N10, SLCAN half only: an overlong SLCAN line now
  replies BEL (0x07) on the Bee link and resyncs, instead
  of being silently discarded. The ELM half is already
  present via vA28 M09 — do NOT re-port it. (10) N11,
  OBD2 console only: a PID list over 16 now warns
  ("truncated to 16, first 16 kept") instead of silently
  reporting the truncated count as set, and `interval` /
  `baud` gained `strtoul` end-pointer checks, so
  "100abc"/"500000x" are rejected instead of silently
  becoming 100/500000. The `pids`/`hexByte` fixes are
  already in master via vA28 M32a/M32b — do NOT re-port
  them. (11) N12, two small parts only: `cfgSet` now
  accepts ATIB 10400-only (4800/9600 were stored while the
  K-line UARTs hardcode 10400, so `cfgGet` reported a baud
  the hardware was not running), and STCMM 2 now answers
  `?` instead of OK-while-behaving-like-1. The stored-only
  set (ATAT/ATAL/ATAR/ATPP/ATSW/ATWM) and session-scoped
  ATM are documentation only, and the STCSTM override
  stays a decision. (12) N18, UDS `sendRaw()` console path
  now refuses `svcLen > 64` ("service too long (max 64)")
  before the copy. Latent in-tree: current callers cap at
  64 (console) and 12 (mm path). (13) N19, UDS `nrcText()`
  gained `case 0x14: "responseTooLong"`; the full NRC audit
  against ISO 14229-1 stays open.
- **Pass/fail.** Builds green; sim gate green on the final
  tree (222 passed, 1 skipped — oracle, pio-venv lacks
  udsoncan — 0 failures; a first gate on the pre-review-fix
  tree was identically green, and the gate was re-run after
  the two review fixes landed); bench/field proof still
  owed per item, in particular
  M2RET parser expiry on a real aborted host frame (N7)
  and the SWCAN reported-speed behaviour on a failed
  reconfigure (N9). None of these thirteen is car-verified
  by this commit.
- **What this is not.** This is Wave 4 only. Wave 5 and
  the M24 decision are not in this commit; the N15
  slot-reuse counting, the N12 STCSTM override, and the
  N19 full NRC audit are Tier B / separate decisions, not
  bundled here.

### vA27 Tier A Wave 3 port: M23, M22, M1, M2, M3, N1, N41, N42, N40 (2026-11-01 — vA33.0)
- **Why.** Wave 3 of the port list
  (`~/workspace/your_files/va27-tier-a-port-list-DRAFT-2026-11-01.md`):
  SuperB and protocol hardening, ported as written in the
  vA27 report's Correction paragraphs. Waves 1–2 are the
  safety-critical and PROG-integrity waves; this wave does not
  re-litigate them.
- **What.** (1) M23, SuperB UDS timeout mitigation only:
  `udsSendRaw` now passes an explicit 8000 ms timeout to
  `mmcTransact` instead of the 800 ms default, covering the
  M2's legitimate ISO-TP wait (up to ~5.5 s); the web server
  is single-threaded and `pumpBeeRx` runs during the wait, so
  broadcast continues. Replies are still matched by opcode
  only — a transaction sequence byte, or quarantining the
  next same-opcode frame after a timeout, is Tier B, and
  whether the P2* path up to 60000 ms can extend `mmTx`
  further was UNVERIFIED in the report. (2) M22, SuperB
  `progSendRaw` plen `1+nParams` → `2+nParams` (buffer stays
  safe: `req[34]`, max plen 34), plus the rejection message
  now surfaces the M2's actual status byte (`resp[1]`)
  instead of asserting a mode error for every rejection.
  End-to-end web wizard behaviour was NOT run in the sim
  harness (no sim test covers `progSendRaw`) — proven
  arithmetically, not by a wizard run. (3) M1, OTA
  confirm-mismatch failure flag (interim): `confirmBoot()`
  now sets `ota_last=2` plus a new `ota_confirm_fail` NVS
  flag BEFORE clearing `ota_pend`/`ota_pend_id` on mismatch,
  and the failure is surfaced on `/ota` and `/api/status`
  (new `ota_confirm_fail` key); the flag clears on the next
  successful confirm. Anti-rollback semantics unchanged —
  never confirm on mismatch. Tier B still owed: validate
  `build_id` against the image's embedded stamp before
  `Update.end()`. (4) M2, version-pairing "unknown" display
  fix (interim, display-only): `m2VersionMatched()` returns
  false if either stamp contains "unknown", and the footer
  renders "pairing unverified (unknown build stamp)"
  (plus a new additive `m2_pairing` API key, so API
  consumers can tell it apart from a known mismatch; an
  old 16-byte reply with no stamp at all reports
  "unknown", not "mismatched").
  Pairing stays warn-only — whether a mismatch should block
  saves, and a SuperB→M2 version field, are Tier B.
  (5) M3, SuperB 4 MB flash-size runtime guard (interim):
  `setup()` compares `ESP.getFlashChipSize()` to 4 MB, logs
  loudly, and OTA staging refuses on mismatch, guarded
  `#ifndef SIM_SUPERB` (sim has no ESP flash API). Tier B
  still owed: verify the module size on hardware (esptool
  flash_id), record it, then pin it. (6) N1, OTA `build_id`
  charset/empty rejection: after the header-length checks,
  `handleOtaUploadData()` rejects `idLen == 0` or any
  `build_id` byte outside `[A-Za-z0-9._-]` with
  `ota::fail("bad OTA build_id")`, mirroring the M2-stamp
  charset check. (7) N41, SuperB RX diverter LEN clamp only:
  the LEN state now rejects `dLen > MAXP` (48) instead of
  accepting up to `sizeof(dBuf)` (64); no legitimate M2 reply
  exceeds 48. A diverter frame timeout for a stalled partial
  control frame is Tier B. (8) N42, mm status `rxLen != 1`
  → `ST_BAD_ARG` on `CMD_UDS_STATUS`, `CMD_OBD2_STATUS`,
  `CMD_MITM_STATS`, `CMD_PROG_STATUS` (`CMD_GW_STATS`
  already had the check — nothing added there). TX
  strictness (`svcLen == rxLen-2` for UDS/PROG TX) is
  deliberately NOT applied: it would reject trailing-byte
  frames that today execute, so it stays a separate
  decision. (9) N40, mm reply-cap enforcement at the choke
  point: `discoverList` contract documents `nRet <= 4`,
  dispatch clamps DISCOVER to 4 and GW_MAP_LIST to 1
  (mirroring the existing list-command clamps), and
  `sendReply` drops any `len > MAX_PAYLOAD` with
  `linklog::noteBadLen()` instead of writing past `frame`.
- **Pass/fail.** Builds green; sim gate green via `./sim/ci.sh`:
  pin-255 gate OK, 222 passed, 1 skipped (oracle, pio-venv
  lacks udsoncan), 0 failures. The gate ran on the port tree;
  the two review fixes applied after it are SuperB
  wording-only (the `m2_pairing` unknown branch, the M22
  message branches) and were rebuilt, not re-gated — no sim
  test covers either string;
  bench/field proof still owed per item, in particular the
  web PROG wizard end-to-end (M22) and a real OTA
  confirm-mismatch + flash-size-mismatch run (M1/M3).
  None of these nine is car-verified by this commit.
- **What this is not.** This is Wave 3 only. Waves 4–5 and
  the M24 decision are not in this commit; the M23 protocol
  fix, the M1 build_id validation, the M2 save-blocking
  decision, the M3 hardware pinning, the N41 frame timeout,
  the N42 TX strictness, and the N40 output-capacity
  plumbing into the ops callbacks are Tier B / separate
  decisions, not bundled here.

### vA27 Tier A Wave 2 port: N35, M21, M20, M15, M17, N45, N37, N36, N29, N24 (2026-11-01 — vA32.0)
- **Why.** Wave 2 of the port list
  (`~/workspace/your_files/va27-tier-a-port-list-DRAFT-2026-11-01.md`):
  safety-adjacent guards and PROG integrity, ported as written in
  the vA27 report's Correction paragraphs. Wave 1 (vA31.0) is the
  safety-critical five; this wave does not re-litigate them.
- **What.** (1) N35, autodet vs PROG: a new `prog::isTransferActive()`
  (active + DOWNLOADING or STREAM_DONE) refuses autodet on all
  three paths — `requestAutodet()` (mm), the loop-boundary
  deferred executor (re-checked, because a transfer may start
  after queueing; on refusal it drops the scan and does NOT
  quiesce or reacquire, since reacquire re-enters PROG and
  re-entry exits it), and console `autodetect start` (which runs
  its own quiesce/scan/reacquire and needed its own check).
  Autodet during SESSION/IDLE/DONE is unchanged. (2) M21,
  STREAM_DONE stall (interim): `prog::loop()` now bounds a
  complete-but-unfinalized transfer at 300 s from the last chunk
  (`dl.lastChunkAt`) — on expiry it stops tester-present,
  disarms, and prints a loud once-per-episode warning, while
  PRESERVING stream state and sending NO 0x37, so re-arm +
  `prog done` can still finalize, if the ECU session is still
  alive — it may itself have timed out once keepalive stops
  (re-arming sets `armed` only; it does not restart
  tester-present, and no second stall warning fires for the
  same episode). The 300 s value is
  PROVISIONAL in the code comment and here: it must exceed any
  legitimate human CRC-computation delay, and Marcus must
  confirm it — changing it later is one constant. A naive
  abort on stall would trigger M20 and is deliberately not
  done; the vA30 watchdog does not supersede this (the loop is
  alive and kicking during a stall). (3) M20, STREAM_DONE abort
  warning (interim only): `abortTransfer()` from STREAM_DONE
  now prints an explicit SerialUSB + dbg warning that 0x37 was
  sent, the ECU may treat the transfer as complete, this is NOT
  a verified finalize and NOT a discard, and CRC was never
  compared. Abort is NOT gated on armed. A true discard
  primitive is still owed as Tier B. (4) M15, flashstore
  header-last: `writeSlot()` now writes the second physical
  page first, then the header page, so a second-page failure
  leaves the slot invalid or stale-but-older — never a
  "failed" save whose newer-counter header wins after reboot.
  Sim stubs EFC, so a host-side unit check of write order or a
  bench save with a forced second-page fault is still owed.
  (5) M17, MITM enforcement-time grant check (partial):
  `handleFrame()` re-checks the grant at forward time —
  MODIFY and DROP rules need current grant ≥ ALLOW_TRANSMIT,
  else the frame forwards unmodified (fail-safe pass-through);
  a denied MODIFY counts as suppressed (loopSupp), not
  modified, and a denied DROP counts as forwarded, not
  dropped (when the forward send succeeds; a TX-ring-full
  loss still counts as a drop in doForward, which is not a
  rule drop). The check is silent per frame (capgate::require()
  prints, and this runs per frame). The add-time DROP gate is
  deliberately NOT re-applied: sim evidence forced its revert
  in the vA27 copy (test_mitm.py::test_m2_drop_rule adds a
  DROP rule under the default READ_ONLY grant and expects
  "rule added"); re-applying it needs that test updated to
  escalate first — a separate decision. Rules are NOT cleared
  in `begin()` (would break the documented staged-config
  design — Tier B decision). Residual, stated plainly: a DROP
  rule added without TRANSMIT is inert until a later grant
  escalation, when it becomes active without a new add.
  (6) N45, `quiesceBuses()` now clears `can0Begun`/`can1Begun`
  after disable (flag tracks current ownership, like
  canEnd0/1); the exitM2RET occurrence is deliberately left
  untouched. (7) N37, `vharness::begin()` follows the
  begun-flag pattern: filters only on begun controllers,
  presence per controller, `begun` only if both began, with a
  failure dbg line; exit() already begun-only, untouched.
  (8) N36, discover Phase 2 skips responders whose computed
  TX ID is 0 or whose RX ID is outside the diagnostic
  response range (11-bit 0x7E8–0x7EF, 29-bit
  0x18DAF100–0x18DAF1FF), with a dbg skip log; the functional
  probe itself is unchanged. (9) N29, `gateway::exit()` clears
  `armPending` (one line, only that site, not exitGateway()),
  so a mapping staged before leaving cannot be confirmed
  after re-entering within the 10 s window. (10) N24, due_can
  `_setFilterSpecific()` returns −1 for a mailbox ≥
  `getNumRxBoxes()`, so a TX box can never be reprogrammed as
  RX; the ≥8→7 clamps in the lower mailbox helpers are
  unchanged, as in the report.
- **Pass/fail.** Builds green; sim gate green via `./sim/ci.sh`:
  pin-255 gate OK, 222 passed, 1 skipped (oracle, pio-venv
  lacks udsoncan), 0 failures — including the updated mitm
  DROP tests (READ_ONLY pass-through + escalated drop);
  bench/field proof still owed per item, in particular M15
  write-order/forced-fault proof (not simulable — sim stubs
  EFC), M21 300 s stall behaviour on a real transfer, and
  M17 grant-denied pass-through on a live MITM bridge. None
  of these ten is car-verified by this commit.
- **What this is not.** This is Wave 2 only. Waves 3–5 and the
  M24 decision are not in this commit; the M21 300 s value is
  provisional, not confirmed; the M20 true discard primitive
  and the M17 add-time DROP gate are Tier B / separate
  decisions, not bundled here.

### vA27 Tier A Wave 1 port: C1, M16, M14, M10, M19 (2026-11-01 — vA31.0)
- **Why.** The vA27 audit's Tier A fixes were applied in that audit's
  working copy only and never merged to master, so master still
  carried all five of these defects. Wave 1 is the safety-critical
  five from the port list
  (`~/workspace/your_files/va27-tier-a-port-list-DRAFT-2026-11-01.md`),
  ported as written in the vA27 report's Correction paragraphs.
- **What.** (1) C1, pin-49 rail: `rail9141::powerUp()` captured
  `powered()` after setting its owner's flag, so the drive-HIGH
  branch was dead on every call and the shared J1850/K-line rail
  never rose. It now captures `wasPowered` before the flag and
  drives pin 49 HIGH only on the first owner. Bench proof still
  owed: pin 49 actually rising on first acquire, falling only on
  last release. (2) M16, PROG mm gating: `mmTx()` gated only the
  destructive set, so 0x10/0x27/0x23 went out ungated while the
  console path gated them. Every service now requires
  `configured`; a 0x27 sendKey (svcLen >= 3) requires a live arm;
  a bare 2-byte seed request stays arm-free, matching console
  `prog seed`. The stale "No M2-side arm on PROG_TX" comments in
  `mm_channel.h` and `mode_prog.cpp` are corrected. Deliberately
  NOT done: moving 0x10/0x27 into the full destructive set
  (configured+armed+power) — Tier B remainder, needs a decision
  (should session entry itself require arm?). (3) M14, due_can
  WAKEUP timeout: `CANRaw::init()` returned 0 with the controller
  enabled and its NVIC IRQ on, leaving a live controller no
  begun-flag would ever disable, and M2RET entry programmed its
  filters (which enable mailbox interrupts) unconditionally. The
  timeout path now tears down first (disable all interrupts,
  NVIC_DisableIRQ, disable()) and `enterM2RET()` programs filters
  only on begun controllers via `setPromiscuousModeBegun()`.
  Whether a silent/faulted bus can actually trip the WAKEUP
  timeout was UNVERIFIED in the vA27 report (no SAM3X datasheet
  reached) and remains so. (4) M10, OBD2 bus acquire: `busAcquire()`
  discarded the CAN-begin result, programmed filters, set
  `busUp=true` and returned true unconditionally. It now returns
  false on begin failure with an init-failure dbg line and
  `busUp=false`; `detectOnce()` returns false immediately, and
  the five single-shot paths (dtc scan/clear, freeze frame,
  service 08 control, vehicle info) print NO DATA with an
  init-failure line instead of a generic timeout. (5) M19,
  profile MODIFY load: `profiles::load()` escalated `txPerm`
  after the gateway map loop, so MODIFY maps staged by a single
  `mmMapAdd()` call could never install (clear-all disarms
  before every load), yet load reported success. It now
  escalates before the loop, calls `mmMapAdd()` twice in
  immediate succession for each MODIFY map (stage, then
  identical confirm, no clear between), requires a real index
  (not 0xFE) on the second call, and returns false with a
  WARNING line if any map fails to install — earlier maps in
  the loop stay installed and unrelated settings (ignore-CD,
  link level) still apply; only the success claim is withheld.
  The false "MODIFY entries need a second identical load"
  comment is removed. The Tier B alternative (bypass
  arm-confirm for profile loads) was not taken.
  Mode-ceiling note (review nit N4): `capgate::escalate()`
  clamps to the mode ceiling, and MITM/SLCAN/HARNESS/M2RET
  ceilings are TRANSMIT, below DIAGNOSTIC_WRITE — so a MODIFY
  profile loaded from one of those modes fails loudly (the old
  silent success was the bug), while the same profile loads
  fine from GATEWAY/ELM/STN/UDS/OBD2/PROG; retry from a
  diagnostic mode succeeds. Review fixes F1 (detect baud
  advances on begin failure) and F2 (console-visible WARNING
  + distinct load-failure message, never "No stored profile"
  for a half-installed stored profile) are included.
- **Pass/fail.** Builds green (m2, superb, sim_m2, sim_superb);
  sim gate green via `sim/ci.sh`: pin-255 gate OK, 221 passed,
  1 skipped (oracle module, pio-venv lacks udsoncan — the
  system-python gate covered those tests at vA30.0), 0 failures.
  Adversarial review PASS WITH FIXES, all 3 blocking items
  fixed (F1 detect-baud advance, F2 console map-failure
  message, F3 this gate citation) plus nits N1/N2/N4;
  field/bench proof still owed for each item: C1 pin-49 rise/fall
  on a meter, M16 refusal of an unconfigured/unkeyed mm PROG_TX,
  M14 teardown on a WAKEUP-timeout bus, M10 NO DATA + init-failure
  line on a failed begin, M19 MODIFY map installed + load true
  after a single profile load (and load false when a map cannot
  install). None of these five is car-verified by this commit.
- **What this is not.** This is Wave 1 only. Waves 2–5 of the
  port list are not in this commit, M24 (same-mode grant
  semantics) is still decision-only, and no Tier B redesign
  (M16 session-arm question, M19 bypass option) is included.

### M2 watchdog + SuperB unresponsive note (2026-11-01 — vA30.0)
- **Why.** The M2 main loop has frozen twice in the car (vA28 ride,
  vA29 parked test): heartbeat LED stops, SD logging stops, no freeze
  line, SuperB stays alive. A dead loop writes no log, so the freeze
  could only be recovered by a manual power cycle, and left no record.
- **What.** (1) SAM3X hardware watchdog, ~16 s, armed by a
  `watchdogSetup()` override before M2 `setup()` (reviewer fix F1/F7).
  WDT_MR is write-once, so the Arduino core's default disable would
  have consumed the one write and silently ignored a later enable;
  the override makes the enable the first and only write, and
  arming before `setup()` also covers a hang inside `setup()`
  itself. `watchdogEnable(16000)` clamps to the 12-bit counter:
  4095 ticks at 256 Hz = ~16.0 s, the chip maximum (the earlier
  30 s proposal is not achievable as one timer). After enabling,
  WDT_MR is read back and the result is printed loudly on boot,
  so a silent no-op is impossible to miss. (2) Kick rule, per
  PROGRESS not per loop pass (reviewer fix F2–F6): the main kick
  is in Arduino `loop()` after `modeManager.loop()` returns, plus
  progress kicks inside long jobs that legitimately do not return
  for >16 s — monitor() each loop iteration and every 32 drained
  frames, STPX wait each turn and every 32 drained frames (its
  t: timeout runs to 60 s), discover() at the Phase 1 lock and
  each completed ECU (~8.7 s per ECU worst case: 4.0 s PID
  support + 3.5 s service probes + 1.2 s VIN), OBD2 sweep() each
  completed PID, SD mount() each completed Init() attempt
  (3 attempts, ~15.2 s worst case with ignore-CD + no card),
  HARNESS runSuite() each completed test, PROG read-back verify
  each completed 128-byte chunk, and ISO-TP waitFrame() each
  poll turn plus each TX FC-wait loop turn (STCTOR can set
  nAs/nBs to 60,000 ms, restartable on WAIT to ~180 s per FC
  wait (up to 3 x 60 s windows); the CF-send loop itself is
  bounded — max 255-byte payload, ≤42 frames x 127 ms STmin
  worst case ≤~5.3 s).
  Each kick point is reached only
  after a bounded job completed, so a kick proves progress; a
  hang inside any one job never reaches its kick and still
  resets in ~16 s plus that job's bound. No blind wait,
  transport, or helper kicks it.
  (3) Boot reset-cause log: `setup()` reads RSTC_SR RSTTYP first
  (2 = watchdog is the datasheet value; reading does not clear
  the field). Bench proof that a deliberate watchdog reset
  produces RSTTYP 2 is still owed, so the value is
  datasheet-derived, not field-verified. On a watchdog reset it
  prints to USB and queues `boot: watchdog restart` for the SD
  log — the line lands in the file only if the card mounts and a
  file opens before the 32-slot queue overwrites it.
  (4) SuperB-side unresponsive note (not freeze proof): the
  existing ~30 s voltage poll (`CMD_GET_VOLTAGE`) counts
  consecutive failures; 3 in a row (at least ~60–90 s of M2
  silence, longer if the SuperB light-sleeps) sets a flag shown
  on `/power` and as additive `/api/status` keys, with a sticky
  episode count that survives an M2 watchdog recovery. It
  changes no sleep or voltage logic, and nothing is printed to
  the Bee link (SuperB `Serial` is the Bee UART, not a console).
  Honest limits: a loose Bee socket fails the same way, a
  normal reflash/power cycle with >60–90 s of silence counts as
  an episode, an M2 rebooting every ~16 s answers between resets
  and stays invisible, and with sleep disabled there is no note
  at all. (5) Timer stays on in every mode, including PROG: a
  frozen flash job restarts instead of sitting in flash mode.
  A watchdog reset sends no 0x37 abort and no tester-present, and
  PROG state is lost, so the job cannot be finalised after the
  reset. For a partial stream (DOWNLOADING) the ECU discarding
  the unfinished image is expected but UNVERIFIED for the Bolt
  ECU; for a complete stream (STREAM_DONE, CRC never compared)
  the ECU's handling is OEM-dependent and UNVERIFIED. Bench can
  prove the M2 side only (no 0x37, no TP resume, boot to ELM);
  field PROG after a watchdog reset must remain unproven, not
  cleared by bench.
- **What this is not.** A freeze fix or a multi-frame fix. It only
  recovers from a freeze faster and leaves a record of it. Sim
  builds compile the watchdog calls out (`SIM_M2` guard): the sim
  cannot prove a hardware reset, so bench proof is owed — see the
  test plan in the watchdog edit list.
- **Pass / fail.** Bench: a test build that deliberately stops the
  loop restarts in ~16 s and logs the watchdog boot line; a
  normal run shows no watchdog restarts; an ATMA session longer
  than 30 s with traffic does not reset; a 16-PID OBD2 sweep on a
  silent bus does not reset; a 60 s STPX `t:` wait does not
  reset, and a 60 s STCTOR transmit wait does not reset;
  `/power` shows an unresponsive
  episode after M2 silence and clears it on recovery.

### M2 multi-frame fixes + diagnostics (2026-11-01 — vA29.0)
- **Why.** The first vA28.0 field run (2026-11-01, Bolt EV, log
  LOG00001 + CAN00001/2) proved Mode 09 multi-frame responses fail in
  STN/ELM: `0902`/`0904`/`090A` report NO DATA while the CAN captures
  show first frames arriving and flow control queued, and zero
  consecutive frames ever read, in two runs. A clone dongle pulls VIN
  every time on the same car, and the M2 pulls it sometimes (often
  only ~5 minutes into a drive), so the failure is M2-specific and
  intermittent, not a constant format error and not ECU refusal.
- **F1 — OBD reassembly cap 64 → 255** (`src/m2/isotp.h`,
  `profileIso15765_4` only). The buffer is already 256 bytes, so 255
  is the largest representable payload. The 0904 calibration replies
  are 115/211/227 bytes and were answered with flow-control Overflow
  by design at 64. The profile is used by `obdCan` AND by the OBD2
  poller (`kObdTp`) — both are OBD, so both get 255. UDS/PROG
  callers keep the 15765-2 default 64.
- **F2 — reassembly slots 4 → 8** (`src/m2/isotp.cpp`,
  `MAX_REASM`). The Bolt has 5 answering ECUs and `obdCan` already
  allows 8 responses; the 5th sender (0x7EE on 090A) got Overflow for
  slot exhaustion alone. RAM cost ~1 KB static.
- **F3 — flow-control retry + diagnostic logging**
  (`src/m2/isotp.cpp`, `requestMulti` RX path). A stream with no
  consecutive frame yet gets a CTS re-send at 50 ms and 100 ms after
  the previous FC (max 2 retry ticks; one broadcast CTS per tick for
  all eligible streams, not one per sender — a per-sender CTS would
  be an undefined ISO 15765-2 sequence). The retry is coherent only
  for the "FC lost, sender answers promptly after the retry"
  hypothesis: it does not touch the N_Cr clock, so the 150 ms OBD
  N_Cr still kills the stream. New SD log lines, all via the
  always-on `dbg::` mirror: FF (sender, ext, total), FC send failure,
  FC retry (broadcast, stream count, sender list), CF complete
  (sender, ext, length, retries), CF sequence error (expected vs
  seen), N_Cr drop (sender, total, got), FF oversize (sender, total,
  cap), FF slot-full (sender, total), streams still open at RX exit
  (sender, total, got, retries, exit reason: deadline / quiet /
  cancelled / maxResp), and RX ring drops during the RX window
  (counter delta from a baseline captured after TX, before the RX
  loop — not a "last call" delta, which would misattribute idle
  drops). These lines make the next field run attributable to
  FF-seen / FC-queued-ok-or-failed / CF-count / ring-drop-delta
  without a CAN capture — but FC-on-wire still needs a sniffer:
  a queued FC is not proof it was arbitrated/transmitted.
- **F4 — RX ring 32 → 128 + drop counter**
  (`lib/due_can/src/due_can.h/.cpp`, sim shim mirror). At ~800 fps
  the old 32-frame ring held ~40 ms of traffic and dropped unread
  frames silently, with no counter anywhere — and the CAN capture
  tap fires on read, so a ring-lost consecutive frame was invisible
  in the capture too. 128 frames (~160 ms; CAN_FRAME is 24 bytes, so
  3,072 B/bus, delta 2,304 B/bus / 4,608 B both buses; slots add
  ~1.1 KB, total delta ~5.7 KB) plus `numRxRingDrops` (volatile,
  incremented in the ISR path when the ring is full, reset in
  `init()` alongside `numRxFrames` — so the counter is per-begin,
  not cumulative across mode switches), reported as an RX-window
  delta from `requestMulti`. Sim cannot exercise F4: the shim
  counter is hardwired 0 over an unbounded deque, so F4 is
  hardware-only / INFERRED until a field run.
- **Explicitly NOT in this change.** No watchdog (Marcus chose
  safe-fixes-first; watchdog is a separate approval), no pacing
  experiment (FC block-size/STmin change stays an experiment, not a
  default), no FC format change, no global timeout change. Raising
  the cap and the slot count alone do not fix the VIN case (20 bytes
  already fit, 1 sender already fit a slot) — the FC retry, the
  ring, and the logging are the VIN-facing changes, and their field
  proof is still owed. Adversarial review (separate reviewer, PASS
  WITH FIXES) found 3 blocking items, all fixed in this commit:
  ring-drop delta misattributing idle drops, per-sender duplicate
  CTS frames, and wrong RAM numbers — plus exit-reason logging,
  TX-fail double-count removal, volatile counter, and the wording
  corrections above. Evidence: VERIFIED = compiles + sim gate + M2
  link (RAM 57.6%, 56,660 of 98,304 B; flash binary 286,476 B, under
  the flashstore guard); INFERRED = all hardware behavior, and F4
  counter behavior in particular, until the next Bolt field run.

### Tier A groups G1–G4 (2026-10-31 — vA28.0, NOT shipped, NOT flashed, NOT committed)

- **What.** Implements 25 Tier A items from the vA26.0 sweep draft
  (`~/workspace/your_files/tier-a-vA26-edit-list-DRAFT.md`), groups
  G1–G4 only, stacked on unflashed vA27.0 per Marcus's 2026-10-31
  sequencing option B. All other groups, all Tier B items, and all
  §0 items (N24, M13, N04, N25, N27, M23) are untouched. M05/M09 stay
  at MAJOR as drafted (the promotion-to-CRITICAL question is not
  decided here). New sim tests in `sim/tests/test_tier_a_g1_g4.py`.
- **G1 ELM/STN core** (`src/m2/mode_elm.cpp`, docs notes).
  M05: ATSP/ATTP validate the digit before mapping — punctuation
  (`:; < = >? @`) no longer selects protocols 3–9 or transmits a
  K-line init on a never-chosen protocol. M06: ATSH on J1850/K-line
  with anything but exactly 6 hex digits (including bare ATSH)
  answers `?` instead of `OK`. M07: `busActivate()` K-line branch
  no longer resets `hdrKline` on every activation; per-protocol
  defaults live only in `begin()` (ATZ/ATD). M08: `monitor()` applies
  the node filter on J1850 (first header byte) and K-line (source
  byte 2) branches, as CAN/SWCAN already did. M09: ELM line buffer
  96 → 192 bytes (worst-case STPX line) with a sticky overflow flag:
  one `?`, tail discarded, never re-parsed. M10: `monitor()` rechecks
  bus validity each turn (after the mm divert pump) and exits with
  `NO DATA` when the bus was released mid-monitor. M11a: mm `cfgSet`
  rejects ATST byte 0 (`ST_BAD_ARG`, prior value intact) — the AT
  handler already rejected it, the mm path did not. M11b (mm-path
  `isoBaud` non-10400: reject vs document stored-not-applied) is
  LEFT OUT pending Marcus's pick. N16/N22: honest-deviation doc
  notes only (ATCAF stored-only, ATBI no real bypass, STCSEGR
  stored-only; ATRV/ATRD/ATDPN/ATMR/ATMT and STCAF/STCSEGT/STCSTM/
  STCTOR rows corrected to match vA27.0 behavior). N19: STPX RX loop
  pumps `sdlog`/`linklog` each turn; the mm divert half is DEFERRED
  (STPX has no break-on-keypress semantics to preserve — adding a
  divert pump would invent one). N20: full STCFCPA table answers
  `OUT OF MEMORY`; identical pairs dedup to `OK` without a slot.
  N21: `obdCan()` comment corrected — ATCRA-only filtering yields
  `NO DATA` via the RX-ID gate; the empty-prompt fall-through is
  defensive code only (branch untouched). N23: ELM-layer J1850 guard
  is now header + data + CRC (`reqLen + 4 > 16`), so a 13-byte
  request answers `?` instead of `NO DATA`; the driver limit is
  untouched and 12-byte requests are unchanged.
- **G2 drivers, J1850, K-line** (`src/m2/mode_manager.cpp`,
  `mode_m2ret.cpp/.h`, `mode_obd2.cpp`, `src/m2/j1850.cpp`,
  `lib/due_can` untouched). M01a (due_can WAKEUP-timeout path clears
  CANEN + disables IRQ) is LEFT OUT: the SAM3X CAN chapter is not
  in-repo, so the LPM/WAKEUP semantics stay INFERRED and unverified
  — the two-line fix must not land on an unverified premise. M01
  STRIPPED 2026-10-31 on Marcus's call (all of M01, including the
  implemented b/c/d halves, reverted to vA27.0 behavior; revisit
  later as its own decision): no `setEnabled`, no `exitM2RET` flag
  clearing, no OBD2 begin-failure propagation. M12: `pwmEndOnPassiveGap()` mirrors
  `vpwEndOnPassiveGap()` (150 µs INFERRED gap) and is called from
  `transact()`'s wait loop and `pollFrame()` — a PWM response on a
  quiet bus no longer sits in `IN_FRAME` until timeout. N26:
  `vpwTransmit()` EOD activity is no longer arbitration loss (all
  data bits have completed by construction, so EOD activity can only
  be an IFR, which the RX side already ignores) — log and continue
  to the response wait; genuine DATA-phase loss still returns
  `ARB_LOST`. M12/N26 verification is bench/loopback-only by
  construction (sim cannot prove the pin-timing path).
- **G3 UDS / PROG-adjacent** (`src/m2/mode_uds.cpp`,
  `mode_prog.cpp`). M14: `printTx()` applies `transact()`'s
  redaction rule to the USB console — a 0x27 sendKey (even
  subfunction) prints only the 2 header bytes plus a marker; seed
  requests (odd) and non-0x27 lines are byte-identical. This is
  console log redaction only; 0x27 remains a stub, no key math
  anywhere. M20: `doDone()` snapshots the finalized TX CRC32 before
  `xfer::finish()` resets `dl`, and `doVerify()` uses the snapshot
  in `ST_DONE` — console download → done → verify no longer reports
  MISMATCH on a good flash. DEVIATION (flagged for review): the
  draft's formula alone would regress mmDone → verify (mmDone is
  the second `ST_DONE` producer and never set the snapshot, so it
  would read the begin()-reset 0); `mmDone()` therefore also
  snapshots its already-computed `txCrc`, changing no mmDone
  control flow, return, or bus traffic. `xfer::finish()` is
  untouched. N28: console `uds discover` aborts an open transfer
  (draft-preferred ABORT, symmetric with `mmDiscover`; reversible
  to REFUSE if Marcus prefers). N30: console `sendRaw` 0x27 handling
  stores the level (`subfunction / 2`), not the echoed subfunction
  — `uds sec` now reports 0x1 after a level-1 unlock. The mm-path
  rule (mmTx never updates `secLevel`) is LEFT OUT as undecided.
  N31a: console UDS cap unified to 8 (`TxResult::r[8]`,
  `requestMulti` count 8); mm reply format unchanged (nResp + first
  payload only). N31b: the ELM auto-detect probe notes (dbg) when
  its 8-byte reply hits the cap, since `isotp::request()` truncates
  silently. N31c (FC-vs-data busfilter agreement) is LEFT OUT,
  undecided. N32 is LEFT OUT entirely (advance-`lastActivity`-on-TP
  vs document-divergence unpicked; current behavior is the
  fail-safe direction). N34: `prog key` (64 bytes) and `uds ul`
  (`CHUNK_MAX` 41) refuse over-long input with "too long, nothing
  sent" instead of executing the truncated command; a trailing
  `last` alone on `uds ul` is still honored (it consumes no data
  slot, so an exact-length final chunk can still be marked last).
  Over-long branches are unreachable via the 64-byte USB console
  line (parser-level defensive code only); the sim test covers
  parser logic plus the console-reachable boundary.
- **G4 OBD2** (`src/m2/mode_obd2.cpp`). M31: `slotArm()` returns
  false on `0xFF`; `startPoller()` then reports "poll: scheduler
  full, poller not started" (console + dbg) with `running` false,
  so `mmStatus`/`mmCtl`/`printStatus` surface running=0/stopped.
  Freeing suspended foreign slots was deliberately NOT added
  (ownership decision). M32 (remainder only; the
  temporaries/commit-only-on-success half was already present):
  `pids` accepts only L==2 (bare PID, svc 01) or L==4 (validated svc
  1..10) — anything else (e.g. `0100C`) is "Bad PID hex." with no
  state change; `hexByte()` now requires `t[1]`, closing the
  1-char out-of-bounds read (other callers' accepted inputs
  unchanged — the OOB case becomes a deterministic reject).
- **Not verified in sim (stated per item, not hidden).** M01
  (stripped 2026-10-31, see above); M07/M08 (no K-line /
  J1850 responder in sim); M10 (no reliable GUI-mid-monitor
  staging); M12/N26 (bench-only); M20 (no sim vehicle with a full
  flash + 0x23 read-back flow); N19 log-drop claim (not BT
  observable); N31 5+ responders (sim vehicle is a single ECU).
  Everything else above has a test in
  `sim/tests/test_tier_a_g1_g4.py` or is docs/comment-only.

### C02 Bee TX-filter injection fix (2026-10-30 — vA27.0, NOT shipped, NOT flashed, NOT committed)

- **What.** Closes sweep C02 from the Muse 2026-10-30 firmware sweep
  (vA26.0): the SuperB TX filter's idle flush (held `0xF1` emitted
  after 50 ms quiet) and disconnect emit, combined with the M2's
  never-expiring `sawF1`, let a raw-pipe owner send `[0xF1]`, wait,
  then `[0x7E + mm frame]` and have it dispatched as a genuine mm
  frame — including `CMD_SET_MODE`, `CMD_CAP_GRANT`, and the PROG
  chain — past the web ADMIN gates, which this path never consults.
  The fix is the sweep's defense-in-depth pair, both halves, in one
  change (neither half alone was shipped as the fix).
- **M2 — 10 ms prefix expiry** (`src/m2/mm_channel.h/.cpp`,
  `mode_elm.cpp`, `mode_obd2.cpp`, `mode_uds.cpp`,
  `mode_m2ret.cpp`, plus timestamp resets in `mode_mitm.cpp` and
  `mode_prog.cpp`). `mm::kSawF1TimeoutMs = 10`: a held `0xF1`
  prefix expires on the next byte if more than 10 ms old, so a late
  `0x7E` is ordinary data. The bound sits between legitimate
  sub-ms `F1`→`7E` gaps (single writes at 115200 baud) and the
  ≥50 ms attack floor. Covered sites: shared `divertByte` (SLCAN,
  Gateway, MITM, PROG, HARNESS), ELM/STN pump + monitor + monitor
  drain, OBD2 poller + loop divert, UDS loop divert, and M2RET
  `GET_COMMAND` (expiry drops back to IDLE so the byte is handled
  fresh). The `F1 F1 7E` edge keeps its meaning (second `0xF1`
  re-arms and refreshes the stamp). The timeout value is 10 ms by
  decision, not measurement: if sim ever shows a legitimate gap
  over 10 ms, that is a stop-and-report item, not a silent raise.
- **SuperB — drop, never flush, never across owners**
  (`src/superb/main.cpp`). `txFilterIdle` drops a held `0xF1`
  after 50 ms (threshold unchanged); `txFilterReset` drops instead
  of emitting; the drop-reset is now called on BT disconnect, TCP
  disconnect, TCP slot eviction, WebSocket disconnect, both web/WS
  release paths, net-down, owner idle-timeout release, and new-owner
  claim (previously only TCP disconnect reset, and it emitted).
  `mmcTransact` drops any held app `0xF1` before its control frame
  instead of emitting it; the web frame itself is unchanged.
  Filter state is per source (BT + 3 TCP slots + 4 WS slots), so
  one source's held byte cannot pair with another's.
- **Documented tradeoff (D1).** A lone `0xF1` and an attack `0xF1`
  are the same byte, so dropping costs a real behaviour: any held
  `0xF1` is now lost — a trailing lone `0xF1` after >50 ms quiet,
  and a split frame header (`0xF1` at a chunk end, command byte
  >50 ms later); M2-side, a Bee-wire header split by >10 ms
  likewise expires. Mid-frame `0xF1`
  bytes are unaffected (the next byte arrives in the same chunk and
  the held byte is emitted immediately). The rejected alternative —
  keep the flush and rely on the M2 timeout alone — leaves an
  aimable ~10 ms window after each 50 ms flush and was not adopted.
  Trust model written down in `docs/SAFETY_REVIEW.md` §10.6: the Bee
  UART is not a trusted channel for raw-pipe clients; mm origin
  authentication remains an undecided, out-of-scope question.
- **Tests (sim only, no hardware proof).**
  `sim/tests/test_c02_m2_divert.py` (12 tests: T1 stale-F1
  no-dispatch in all 10 modes with an adjacent-frame positive
  control per mode, T1b M2RET expiry, T1c ELM survival) and
  `sim/tests/test_c02_superb_filter.py` (6 tests: T2 disconnect
  variant, T3 50 ms boundary, T4 cross-owner, T5 SavvyCAN connect
  + mid-line F1 survival, T6 trailing-F1 drop pinned, T7 web
  GET_STATUS/CAP_GRANT/SET_MODE intact). Negative control: the
  same 18 tests run against unpatched vA26.0 fail differentially
  (all 10 T1 modes, T1b, T2, T3, T6 fail; T1c passes alone as a
  survival check should; T4 passes on old code too; one unconfirmed
  hypothesis is that the SuperB's 5 s link-reporter transact
  consumes the stale arm in the window (a systematic landing in a
  0.5 s window is unlikely at that cadence, so this is not
  established) — so T4 is a no-dispatch regression guard, and the
  differential proof rests on T1/T1b/T2/T3/T6). One test-design fix
  made during the control run: T1 drains any dispatch reply before
  polling, so one dispatched injection cannot desync later cases.
  Honest scope notes in the test files: a `0xF1` data byte inside a
  BUILD_CAN_FRAME has no sim-observable reply (sim CAN does not
  loop transmitted frames back), so that sub-case is code review,
  not runtime proof; T5's SavvyCAN assertions cover the connect
  replies (GET_NUMBUSES, GET_DEV_INFO, KEEPALIVE).
- **Out of scope, untouched.** C01 HARNESS starvation/false-pass;
  mm origin authentication; BT/TCP role gating beyond the filter;
  any other sweep Tier A sketch or Tier B plan; `CMD_CAP_GRANT` /
  `prog::mmArm` authentication itself (protected by this barrier,
  not changed by it).
- **Status.** Adversarial review (separate reviewer): PASS WITH
  FIXES — F1 (processing-gap residual wording in the divert comment
  and §10.6), F2 (T4 docstring/CHANGELOG reporter theory softened
  to an unconfirmed hypothesis), F3 (divert resets in SLCAN,
  Gateway, and HARNESS `begin()`), and F4 (drop-cost wording
  widened to split headers, plus a source-count guard and a
  `static_assert` tying `kTxSrcCount` to `ws::MAXW`) all applied
  before commit. Kit + flash are later, separate decisions, not
  claimed here. A rollback to vA26.0 would reintroduce C02, so
  vA26 bins are a boot-failure rollback only, not a safe fallback
  for this issue. Nothing in this change is flashed, bench- or
  vehicle-verified — sim evidence only.

### Tier B implementation, all groups B1–B7 (2026-10-30 — vA26.0, NOT shipped, NOT flashed)

- **Scope.** Implements every Tier B plan from the Muse 2026-10-29
  firmware sweep (OTA/key/flash/pairing M1–M5/M27, quiesce/safety
  M8/M10/M13/M14/M17–M22/M26, destructive sequencing M10/M13/M20,
  plus the M9 capability-grant plan and the OTA-page/IFLASH notes).
  Where Marcus's per-group decisions were not answered, the
  fail-safe defaults below were applied and are flagged here so
  any can be reversed: B1 DER from the signer; B2 warn-only;
  B3 full destructive scope + abort-with-0x37 on mid-stream
  expiry; B4 pending-flag poll; B6 suspend deferred to arming;
  B7 guard NOT tightened (see below). Adversarial review
  (separate reviewer): PASS, no blocking findings; its N1–N9
  notes were all closed in this change except the documented
  residuals below. Sim gate on the pre-fix tree: 190 passed, 2
  failed — both failures were test fallout from intended
  behaviour changes (see below), fixed test-side; the commit
  hook re-ran the full gate. Nothing in this change is flashed
  or bench-verified — see "Field tests owed" below.
- **B1 — OTA integrity (`src/superb/main.cpp`,
  `scripts/sign_ota.py`, `scripts/ota_keygen.py`).** Package
  format v2, signer and device changed together: 19-byte fixed
  header (magic, version, image length, sig length, id length)
  + build_id ASCII "FW_VERSION-FW_GIT_SHA" + variable DER
  ECDSA P-256 signature; SHA covers header_fixed + build_id +
  image, never the signature; the old v1 format (raw r‖s) is
  rejected with a re-sign message. `ota_ver` is now
  confirm-on-boot only: a successful `Update.end()` records
  only `ota_pend` (+ `ota_pend_id`), and `setup()` confirms it
  into `ota_ver` on first boot of the new image; `ota::fail()`
  touches neither key, so a same-version retry succeeds after
  a failed attempt. Review fix (N4): the pending build_id is
  compared to the booting stamp — on mismatch (USB recovery
  flashed an older image with NVS intact) the stale pend is
  discarded and `ota_ver` left untouched; legacy pends without
  an id, and builds stamped "unknown", fall back to
  version-only confirm. `sign_ota.py` auto-checks the signing
  key against the baked header (byte-array parse) on every
  sign, plus standalone `--check-pubkey`; `--force` rotation
  backs up the old key (0600) and requires typing YES naming
  the orphan consequence. The /ota page documents the
  NVS-only anti-rollback boundary honestly (USB reflash
  resets it; not secure-boot/eFuse resistance). Signer
  scripts were exercised with test keys only (sign/verify,
  tamper rejection, v1 rejection, keygen YES/NO paths); the
  real `~/.ota-keys` key was never touched.
- **B2 — Version pairing + capability grants
  (`src/m2/mm_channel.*`, `src/m2/mode_manager.*`,
  `src/superb/main.cpp`).** `CMD_GET_STATUS` appends a
  backward-compatible trailing blob: byte 16 = verLen (M2
  clamps to 30 for the 48-byte frame cap), version stamp
  bytes, then a pending byte (0xFF = none, else the queued
  Mode); 16-byte old replies parse as version/pending
  unknown, never an error. SuperB shows "M2 <ver> —
  matched/mismatched" on every page foot and in /api/status,
  warn-only (nothing blocks saves), and validates the stamp
  charset before embedding it in HTML/JSON. New ADMIN-only
  /cap page for `CMD_CAP_GRANT` (0x28) displays the RETURNED
  grant and warns that grants reset on every mode switch.
  Parent wiring closed after the passes: `mmGetPendingCb`
  registered in the Ops table (field order verified 67/67
  by the reviewer).
- **B3 — Destructive sequencing (`src/m2/mode_uds.cpp`,
  `src/m2/mode_prog.cpp`, `src/superb/main.cpp`).** `mmTx`
  now applies `confirmGate` to 0x11/0x14/0x28/0x85/0x86/0x2E/
  0x2F with new status `ST_STAGED = 4` (no bus TX on stage;
  identical repeat within 10 s executes; per-service staged
  state cleared on mode entry/exit; cap-gate still precedes
  staging; 0x34/0x36/0x37 raw refusal and 0x10/0x3E
  exemption unchanged); SuperB renders staged state with an
  identical re-post, mirroring the gateway arm-confirm page.
  PROG `mmTx` destructive branch now requires `configured`
  in addition to armed + power, and `feedChunk` re-checks
  armed + power on every chunk, aborting via the existing
  abortTransfer path (best-effort 0x37) on expiry — chunks
  can no longer continue to `ST_STREAM_DONE` after the 120 s
  arm lapses. Review fix (N3): the PROG residual services
  (0x14/0x28/0x85/0x86/0x2F) were added to the armed branch
  instead of falling through the default branch unarmed.
  New `sim/tests/test_tierb_destructive.py` (mm staging,
  PROG configured interlock, ELM/STPX refusals).
- **B4 — Mode-switch / quiesce safety
  (`src/m2/mode_manager.*`, `src/m2/mode_obd2.cpp`,
  `src/m2/silent_pins.h`).** mm autodet queues to the loop
  boundary (pendingAutodet, run after any pending switch);
  `inModeLoop` stays true through `txsched::poll()` so a
  SET_MODE arriving mid-sweep defers to the next boundary;
  sweep/pollPid carry `active && running && busUp` guards;
  `quiesceBuses()` restores both TJA1051 S pins (exit()
  configures OUTPUT first, then drives LOW — it can never
  silence a bus). SET_MODE semantics are option (b):
  SuperB polls GET_STATUS pending until the mode lands,
  with a timeout message for the ATMA case.
- **B5 — Transport safety gates (`src/m2/txsched.*`,
  `src/m2/mode_elm.cpp`).** txsched add/start require
  `ALLOW_TRANSMIT` for TX-enabled slots only (callback-only
  slots — OBD2 sweep, K-line tester-present — exempt);
  `switchTo` SUSPENDS (not clears) TX-enabled slots with a
  notice, restart being itself capgated; `poll()` suppresses
  TX slots while current mode is PROG without consuming
  them (no catch-up burst). New `elmTxGate` at obdCan,
  obdJ1850, obdKline, and stpxExec (including STPX DATA>):
  0x11/0x2E and raw 0x34/0x36/0x37 answer '?' with no TX —
  outright refuse, not stage/repeat, because the ELM channel
  has no safe staged-acknowledgement (an app auto-retrying
  '?' would turn stage+repeat into accidental execution).
  OBD 04/08 grant enforcement unchanged; Torque-style 01 0C
  passes on every transport. SAFETY_REVIEW §10 wording
  updated to the implemented gate (its "every transmit path"
  claim is what made gate, not document-only, the correct
  fix). Gate fallout, fixed test-side: the pre-existing
  STPX multi-frame FC-wait test used a 0x2E payload, now
  refused by design — its payload is now 0x31 with the same
  multi-frame shape, and its "STPX is gate-exempt" docstring
  corrected.
- **B6 — Confinement, button, pin safety
  (`src/m2/vharness.cpp`, `src/m2/mode_manager.cpp`,
  `src/m2/mode_m2ret.cpp`).** HARNESS `loop()` returns
  before `pumpSim` unless begun && loopbackOk (Bee divert
  pump still runs first, so leaving HARNESS works; entry
  alone produces zero CAN1 frames; re-entry requires a
  fresh selfcheck). Button short-press cycling skips PROG
  and HARNESS (final check re-excludes them too, review
  N5). PROG suspend deferred to arming: mm arm hook and
  console `prog arm` branch both suspend MITM rules +
  gateway mappings (idempotent); entering PROG and leaving
  without arming leaves both tables intact. M2RET's
  `canSafeToDisable` is now per-bus; vharness `begin()`
  honours `begin()` returns and `exit()` disables only
  begun controllers (never drives Arduino 50/48 for a
  never-begun bus).
- **B7 — Flash path (`src/m2/flashstore.cpp`).**
  `writePhysPage` FRDY wait bounded at 1,000,000 loop
  iterations (SysTick is masked, so iterations, not time);
  on expiry it re-enables IRQs first, reports FSR +
  FCMDE/FLOCKE bits loudly, and returns false leaving
  `activeSlot` unchanged. **IFLASH guard tightening NOT
  applied:** the guard constant lives in
  `scripts/check_flash_slots.py` (measures .bin file size),
  and the current M2 bin is already 274,076 bytes >
  262,144 — tightening as written would fail the current
  build. Whether "256 KB" means the IFLASH0 section span
  (a different measurement) is an open decision for Marcus;
  until then the EFC1-write-while-executing-from-IFLASH1
  question stays open and is claimed nowhere.
- **B7 SuperB side (`src/superb/main.cpp`, `SETUP.md`).**
  First admin setup now requires a new 8+ character AP
  password (pre-existing setups that never changed it get
  a warning banner on /pair until /wifi changes it); the
  factory default is reachable only on fresh NVS before
  any admin exists. Review judgment (N9, kept): `handleOta()`
  is gated on OPERATOR, not VIEWER, because unauthenticated
  requests already ARE the VIEWER role (a VIEWER gate
  would be a no-op); the upload POST gate (ADMIN) is
  untouched and remains the real control, and setup mode
  still passes outright. SETUP.md's "open AP" line
  corrected. A parent fix during the gate: the new
  `handleCapSet` called `parseDecArg` before its
  definition — a forward declaration was added (the only
  compile error in the first gate run).
- **Documented residuals (not silently claimed).** ELM/STN
  residual set still passes on the default
  `ALLOW_DIAGNOSTIC_WRITE` grant: raw 0x14/0x28/0x85/0x86/
  0x2F and 0x31 startRoutine (the B5 brief named only
  0x11/0x2E/0x34–0x37) — closing that set touches FORScan
  STPX flows and is a follow-up decision. UDS mm confirm
  excludes 0x31 startRoutine (cap-gated only). PROG
  feedChunk arm-expiry has no sim test (120 s wall clock,
  no hook) — code-reviewed only. GET_STATUS pending-value
  behaviour (a queued switch reporting its target) has no
  mid-deferral query test yet — the footer "pending" line
  should not be relied on until that lands. STPX 0x11/0x2E
  refusal may affect legitimate FORScan reset/write flows
  — bench check before shipping.
- **Field tests owed (not blockers for commit).** One
  real-hardware OTA of a known-good v2 package (plus
  tampered-byte and wrong-key rejections, and a power-cut
  between staging and reboot); mixed-pair bench check for
  the version blob + pending display; FORScan STPX impact
  check; HARNESS loopback + button-cycle end-to-end;
  PROG mid-stream abort behaviour on a real (non-bricking)
  target; M2RET listen-only → ELM switch S-pin check.

### Deferred-hardening D1–D7 completion (2026-10-30 — vA25.0, NOT shipped, NOT flashed)

- **Scope.** Closes all seven decisions from
  `~/workspace/your_files/deferred-hardening-edit-lists.md` (drafted
  against vA18.0) following the doc's own recommendations, against
  vA24.0: Item 1 (UDS 0x14 arm-confirm) edits 1.1–1.4 and Item 2
  (stored-only ELM commands) edits 2.1, 2.3, 2.6, plus ATAR/ATM
  documented exceptions. Sim gate: full run 181 passed, 1 failed,
  1 skipped — the single failure was a malformed test command in
  T3 (see below), fixed test-only, then all 5 arm-confirm tests
  passed in isolation against the same binaries; sim_m2 +
  sim_superb builds SUCCESS. Adversarial review (separate
  reviewer): PASS, no blocking findings. Nothing in this change
  is flashed or bench-verified — see "Field tests owed" below.
- **D1 = NO (ELM OBD service 04 out of scope).** `obdRequest()`
  unchanged: services 04/08 stay cap-gated to
  `ALLOW_DIAGNOSTIC_WRITE` and send immediately. No ELM-side
  arm-confirm was added anywhere.
- **D2 = SuperB checkbox mirror only (Item 1.3).** The web
  `/uds_send` refusal condition and checkbox label now include
  0x14 alongside 0x11/0x2E. No M2-side arm state was added to
  `mmTx()` — it stays cap-gate-only for all services.
- **Item 1 — 0x14 joins the console arm-confirm
  (`src/m2/mode_uds.cpp`).** `sendRaw()`'s arm branch is now
  0x11/0x14/0x2E; `confirmGate()` warns "ClearDiagnosticInformation
  erases stored DTCs."; help line updated. The bare-`14` →
  `14 FF FF FF` expansion still runs before the gates, so bare
  and explicit spellings arm and match identically, and a
  pending arm for one service/group never satisfies a different
  one. New `sim/tests/test_uds_arm_confirm.py` (T1–T5) plus a
  sim-ECU 0x14 case returning positive 0x54 (ack only — the sim
  ECU holds no DTC list, so the test pins arm/execute, not DTC
  clearing). Test correction during the gate: T3's "different
  group" was originally the short `14 00 07`; a genuine 0x14
  carries a 3-byte group (4 bytes total), so the sim ECU
  rightly answered NRC 0x13 — T3 now uses `14 00 07 00`.
- **D3 — ATKW plumbed (`src/m2/kline.*`, `src/m2/mode_elm.cpp`).**
  New `kline::setKwCheck(bool)`, pushed from the ATKW handler,
  `begin()`, and the `cfgSet` restore (all three sites verified
  against `cfgGet`'s 0x80 bit). With checking ON (the default),
  slow and fast init accept only the known pairs {08,08}
  (ISO 9141-2), {94,94}, {8F,E9}, {8F,6B}, {8F,6D}, {8F,EF}
  (KWP2000 slow), {EF,8F} (KWP2000 fast); an unknown pair fails
  that attempt and retries (the check sits before inverted-KB2
  is sent in slow init, and before the KB values are stored in
  fast init). With checking OFF (ATKW0), any present pair is
  accepted, matching the genuine "still requires the two bytes,
  does not look at the values" semantics. **Behaviour change
  warning (review N1):** ATKW defaults to 1, so a K-line ECU
  whose keyword pair is outside this set and that previously
  initialised will now fail init until ATKW0 is sent. The pair
  set is labelled INFERRED / secondary-sourced (SAE J1699-4
  OBD pairs, K-line reference summaries) — NOT ISO normative
  text; ISO 14230-2:2016 final text is unconsulted here.
- **D4 — ATAR documented exception (b), no behaviour change.**
  `autoRx` stays stored and ATZ-reset but deliberately never
  read: the architecture always receives (ISO-TP reassembly,
  monitors, mm channel depend on unsolicited RX), so there is
  no honest "off"; suppress-printing was rejected as a footgun.
- **D5 — ATPP bounded parse + table, no mapping
  (`src/m2/mode_elm.cpp`).** The blanket-OK handler is replaced
  by collapsed-form parsing (`handleLine()` strips spaces):
  `PPALLON`/`PPALLOFF`, `PPxxON`/`PPxxOFF`, `PPxxSVyy`,
  `PPS` summary (checked first, so it is not swallowed by the
  `PP` prefix branch); malformed forms, bad hex, and indices
  outside 0x00–0x1F answer `?`. State is `ppVal[0x20]` /
  `ppOn[0x20]`, defaults OFF/0x00 (INFERRED), reset by
  `begin()` (ATZ/ATD), deliberately OUT of the mm cfg blob
  (layout byte-stable). SV sets the value only and leaves
  `ppOn` unchanged (ON/OFF is a separate switch). NO PP is
  wired to behaviour in this step. Note: PP indices above
  0x1F now answer `?` where they previously got a blanket OK
  — nothing was ever stored for them, so this is not a
  regression, only a table-size limit if an app ever needs
  higher indices.
- **D6 — ATM documented exception, no persistence.** Settings
  stay session-scoped by design: ATZ resets to defaults, apps
  re-send their init string every connect, and persistence
  would mean internal-flash writes under
  `docs/FLASH_WRITE_POLICY.md` plus an undecided ATZ-under-
  memory-on semantics — neither decided, so ATM stays
  accepted-but-not-persisting.
- **D7 — adjacent commands OUT.** ATAT, ATSW, ATWM, ATCAF
  untouched; ATCFC already wired in vA24.0, untouched.
- **Field tests owed / follow-ups (not blockers for commit).**
  ATKW keyword acceptance/rejection is bench-only: the sim
  has no K-line init path and the Bolt is CAN-only — a K-line
  vehicle/rig run is owed before field use. Review note N2
  (follow-up, not implemented): the web path does not expand a
  bare 0x14 the way the console does, so a web 0x14 with empty
  params gets NRC 0x13 from a real ECU rather than an
  all-DTC clear — fail-safe direction, but inconsistent with
  the console; the web form should default params to FFFFFF
  for 0x14 or say so.

### Tier A audit fixes from the Muse 2026-10-29 firmware sweep (2026-10-30 — vA24.0, NOT shipped, NOT flashed)

- **Scope.** Audit report: `docs/audits/muse-2026-10-29-firmware-sweep.md`
  (70 findings: 2 CRITICAL, 37 MAJOR, 31 NOTE). This change applies the
  Tier A narrow fixes only. Tier B is untouched: no OTA format/key
  change, no M2↔SuperB version handshake, no quiesce/safety-interlock
  change, no TX-scheduler mode gating, no PROG/HARNESS/button safety
  change, no flashstore timeout/IFLASH guard, no ELM/STN service gate.
  Adversarial review of the patch set (separate reviewer) found 3
  blocking findings (B1–B3 below); all three were fixed and re-checked
  before commit. Sim gate: 184/184 passed, sim_m2 + sim_superb builds
  SUCCESS. Nothing in this change is flashed or bench-verified — see
  "Field tests owed" below.
- **C1 — SAE J1850 VPW TX/RX incoherence, fixed (`src/m2/j1850.*`).**
  All four `vpwEdge` mappings inverted to AN1731 (ONE = short active
  or long passive; ZERO = long active or short passive); TX rewritten
  to one pulse per bit, alternating polarity after SOF; a passive
  pulse over bit length now ends the frame (`endFrameIsr`) instead of
  aborting it; new `vpwEndOnPassiveGap()` (>239 µs passive gap ends
  the frame under masked interrupts) called from `transact()` and
  `pollFrame()`. Side effect by design: a truncated frame ended by
  the gap path reaches the queue and fails CRC (counted `crcErr`)
  instead of being ISR-aborted. Bench-gated: no sim test covers
  J1850; logic-analyser capture + TX loopback are owed.
- **C2 — K-line TX dead after bit-banged init, fixed
  (`src/m2/kline.*`).** New `restoreUsartMux()` re-applies
  `PIO_Configure` (PIOA, PERIPH_A, PA11 TXD0 / PA13 TXD1) before
  `Serial1/2.begin()` in `initSlow()` (inside the retry loop) and
  `initFast()`; the framework `UARTClass::init()` never restores the
  GPIO→USART mux, so TX stayed on GPIO forever after any bit-banged
  init. Bench owed: scope K-line on 5-baud + fast init.
- **M31 — K-line fast-init target address (`src/m2/kline.*`,
  `src/m2/mode_elm.cpp`).** `initFast(targetAddr, retries)`; 0 =
  "use current `tgtAddr`" so existing call sites compile unchanged;
  StartCommunication is now `{0xC1, addr, 0xF1, 0x81}` and success
  sets `tgtAddr`. Parent follow-up applied: ATFI now passes the
  current ATIIA address (`isoInitAddr`) instead of the stale driver
  address.
- **M32 — STPX/STN config wiring (`src/m2/mode_elm.cpp`).** ST config
  starts from `isotp::getDefault()`; FC wait = `stCtorFc`, CF wait =
  `stCtorCf`, STmin = live default + `stCstmMs` (clamped 0–127 ms);
  STCAF 1 = EXTENDED, 2 = MIXED_29/MIXED_11, 0 = leave AUTO; explicit
  `x:` overrides all. STCSEGT 0 now refuses payloads over the true
  single-frame capacity (6 with AE byte, 7 without — review B3 fixed
  an off-by-one that used frame sizes 7/8), guarded by `stSegTxSet`
  so the default (always segment) is unchanged. Behaviour change:
  STPX FC waits drop from the global 1000 ms to FRPM defaults
  (75 ms FC / 150 ms CF) — slow-FC ECUs will now time out; bench
  check owed. Deferred, not guessed: STCSEGR (RX) is stored-only
  (raw STPX RX never reassembles); STCSTM has no sender-side
  STmin effect (TX pacing comes from the peer's FC STmin).
- **M33 — ATCFC0 wired, ATIB answered honestly (`src/m2/mode_elm.cpp`).**
  ATCFC0 now genuinely suppresses FC in `obdCan` (multi-frame replies
  stall to ATST timeout/NO DATA, single frames unaffected). ATIB48/96
  reply `?` (kline hardcodes 10400 in acquire/init; full ATIB wiring
  needs a `kline::acquire(baud)` API — follow-up, not guessed);
  ATIB10 replies OK. mm `cfgSet` still stores `isoBaud`, now
  documented as stored-not-applied.
- **M28/M29/M30/M37 — UDS console/mm (`src/m2/mode_uds.*`).** P2:
  `transact()` uses `max(caller timeout, adopted P2 + 500 ms)` capped
  at 65535 (500 ms is poll slack, not a standard value); suppressed
  TesterPresent is exempt from the adopted-P2 wait. SecurityAccess:
  `secLevel` set only on even 0x67 subfunctions (sendKey positive);
  odd subfunctions print "seed received, not unlocked". TP clamp
  100–4000 ms on console and mm (mm validates before any bus/baud
  assignment; TP must stay below the 5000 ms S3 timeout). M37
  corrected (see below): console buffers widened to 64 B.
- **M37 corrected — the audit's 12 B reject was the wrong fix.**
  The first Tier A pass rejected console UDS commands over 12 B, which
  broke legitimate multi-frame WriteDID commands (sim FC tests use
  23-byte payloads) and failed 8 gate tests. Root cause: the 12 B cap
  lived in the console parser, `sendRaw`, AND the arm-confirm buffer,
  so a longer typed service was silently truncated and executed.
  Fix: all three buffers widened to 64 B (ISO-TP default maxPayload);
  the full typed command is now confirmed and executed, and only
  commands over 64 B are rejected with a message. mmTx keeps its own
  12 B wire-format limit, which already rejects with ST_BAD_ARG.
- **M34/M35/M36/N1/N2/N3/N22 — UDS/ISO-TP/OBD2
  (`src/m2/mode_uds.*`, `src/m2/isotp.*`, `src/m2/mode_obd2.*`,
  `src/m2/pidreg.*`, `src/m2/mode_prog.cpp`).** OBD2 mmCfg sets
  `pidsvc[i] = 0x01`; pidreg LINEAR decode refuses short payloads
  (other kinds need ≥ 1 byte; callers fall back to raw-hex, so
  `41 0C 12` no longer decodes as 1152 rpm); ISO-TP RX gate accepts
  only response-direction `0x18DAF1xx` + 11-bit `0x7E8–0x7EF`
  (request-direction dropped; `rxGateOff`/exact-match endpoints
  remain for callers that need it); UDS + PROG `exit()` reset session/
  state/configured/powerOk/seedLevel to begin-state; UDS
  `lastActivity` updates only on a response (a failed transact no
  longer holds the session alive — TP-only traffic therefore drops
  the local session after 5 s, re-established by re-issuing 0x10);
  OBD2 detect cycles staged → 500k → 250k → staged and seeds
  `detectBaud` from the staged baud; DTC scan raised 4 → 8 responders
  (the Bolt's 5th ECU is no longer dropped); maxPayload clamped to
  255 (not widened — all length APIs are `uint8_t`); reserved STmin
  → 127 ms + log. Deferred, not guessed: PROG TP (suppressed TP has
  no failure signal — counting no-response as failure would kill the
  keepalive after ~6 s); 0x78-hold phantom (per-sender clear is the
  correct granularity for multi-ECU holds); udsreg has no length
  field to check against (display-only hex/ASCII).
- **M6/M7/M12/M15/M23/M24/M25/N18/N21/N4/N7 — manager, gateway, MITM,
  harness, SWCAN (`src/m2/mode_manager.cpp`,
  `src/m2/mode_gateway.cpp`, `src/m2/mode_mitm.cpp`,
  `src/m2/vharness.*`, `src/m2/swcan.*`).** HARNESS and suspended
  GATEWAY now pump the Bee divert above their early returns, so
  SET_MODE out and `CMD_GW_MAP_ADD` (which clears suspension) are
  answered. Gateway SWCAN leg and MITM both explicitly bypass the
  shared busfilter table (their own mapping/rule table is the
  filter); the table is NOT cleared on mode switch (separate
  decision). Gateway/MITM `begin()` honour leg results (`active`
  requires both legs, filters only on begun controllers, failed leg
  warned by name); review B2 extended the same invariant to the
  web `mmCfg` live re-init paths. SWCAN: direct-load TX (review B1 —
  see below), 8-frame bounded TX queue drained in `poll()` (at most
  3 per poll, noteTx/CRTD deferred to the drain step, queue counted
  as failed on release), listen-only TX refused outright, poll
  recovery on refused-with-free-slot + CANINTF ERRIF/MERRF
  (`hw.running` is private and cannot be read — public observables
  used instead). SWCAN bad-read counter reset on acquire/release
  (no ring-overwrite counter — needs a vendored-lib change, which is
  forbidden). V_SENSE now averages 8 samples (formula unchanged;
  3.3 V reference assumed, not schematic-verified; divider 0.18033
  from the knowledge pack; ±4.8% until per-unit calibration).
  Manager comments document that staged baud/SWCAN values are not
  consumed on entry by MITM/Gateway/SLCAN/ELM and that same-mode
  `requestMode` is a no-op that does not reset the capgate grant.
  `printStatus` resources line now covers GATEWAY, SLCAN, HARNESS.
- **Review B1 — SWCAN TX proof rewritten (`src/m2/swcan.cpp`).**
  The first Tier A pass proved a load by "some TXREQ bit went
  clear→set" across the vendored call. Review showed that proof can
  miss a load (a buffer completing during the call can be reloaded
  by that same call with no net mask change) and that the suggested
  first-free-buffer check still has a hole (a different buffer
  completing mid-call changes which buffer the vendored code picks).
  Fix: the hardware path bypasses the vendored send entirely and
  loads the chosen buffer directly (`LoadBuffer` + `SendBuffer`,
  same pattern as `drainTxQueue`), checking that buffer's TXREQ bit.
  A free buffer cannot complete, and the ISR loader is masked, so
  the check is unambiguous. The TXREQ-after-RTS check still assumes
  the frame has not completed in the microsecond SPI window (same
  assumption the drain path already makes; ~3 ms per frame at
  33.33 kbps).
- **M16/N6/N23/N24/N25/N26/N27 — ELM/SLCAN/GVRET/busfilter/busstat
  (`src/m2/mode_elm.cpp`, `src/m2/mode_slcan.cpp`,
  `src/m2/busfilter.h`, `src/m2/busstat.cpp`,
  `src/m2/mode_m2ret.cpp`).** SLCAN: promiscuous mailboxes 0–2
  extended / 3–6 standard, TX before `O` returns BEL, `S` replies `z`
  only if reopen succeeded, and SLCAN now uses
  `modes::canBegin0/canEnd0` instead of raw `Can0.begin/disable`.
  ATST range is now 1–255 (ATST 00 → `?`; mm `cfgSet` can still store
  `stSetting` 0 — documented caveat, validation follow-up).
  `stpxExec` always builds its config from `isotp::getDefault()` so
  live `isotp set` values survive `x:` use. Busfilter OR semantics
  documented (pass-then-block is inexpressible; true blocking needs
  an explicit block-list pass, not implemented). Busstat `ovf`
  documented as software reassembly overflow only (display-string
  qualifier is a comment in `mode_obd2.cpp`, not a format change).
  GVRET: CAN speeds outside {100k, 125k, 250k, 500k, 800k, 1M} now
  disable the bus instead of clamping to a silently different baud
  (a client sending e.g. 33333 or 1500000 as a CAN speed gets a
  disabled bus; standard SavvyCAN speeds unaffected). Note: the
  GVRET "disabled" path sets the software flag without calling
  `disable()` on a previously begun controller — comment accuracy
  follow-up, not a regression.
- **N7/N8/N9/N10/N12/N13/N15/N16/N30 — SuperB, system, docs.**
  Mode count corrected seven → ten in README, OVERVIEW (including
  the long-press target: long = ELM327, the default boot mode, not
  M2RET), and `mode_manager.h`; OVERVIEW ELM/STN rows note SWCAN
  protocol D (monitor-only vA23.0 Stage 1) and the PROG-suspend
  sentence covers MITM rules and gateway mappings. SETUP §4 carries
  a deprecation banner (old/unverified for PlatformIO; procedure
  text untouched). SuperB web SWCAN checkbox labelled informational
  only (no behaviour wired). OTA key path corrected to
  `~/.ota-keys/` (keygen, SuperB status) and `.gitignore` covers
  `*.pem`, `*.ota`, `.ota-keys/`. mm stray-F1 rule documented and
  `mmcTransact` flushes a held F1 before a control frame (split-
  packet bench test owed; the flush comment's "preserves the app
  byte" rationale overclaims — M2 drops a stray F1 before a control
  frame regardless, so the flush is a timing choice, not a
  preservation). New `scripts/check_superb_size.py` (0x1E0000 ceiling,
  confirmed against `partitions/superb_ota_4m.csv`) wired into
  `[env:superb]`; `scripts/check_flash_slots.py` wired into
  `[env:bringup]`. Platform versions pinned from installed versions
  (`atmelsam@9.0.0`, `espressif32@7.1.3`, WebSockets@2.7.3) —
  UNVERIFIED as the exact versions that produced the vA23.0 kit.
  `scripts/git_sha.py` now warns loudly (not a build failure) when
  the stamp is `unknown`. `flashstore.h` size comment corrected to
  ~53%. Deferred: N9 (mm UDS/PROG reply truncation — the 48 B frame
  has no room for an original-length byte, and a genuine 44-byte
  response is indistinguishable from a truncated one; honest fix
  needs a versioned format change paired with Tier B M5).
- **Field tests owed (nothing flashed, no kit built).** C1 VPW
  logic-analyser capture + TX loopback byte-identical test; C2
  K-line scope after 5-baud + fast init; STPX slow-FC ECU, STCAF 1/2
  + `x:` override, STCSEGT 0 boundary payloads (6/7 AE, 7/8 normal);
  ATCFC0 multi-frame vs single-frame, ATIB48/96 `?`, ATST 00 `?`;
  SLCAN extended RX, TX-before-O BEL, `S` reopen failure BEL;
  GVRET non-listed speed disabled; N10 split-packet F1; SWCAN burst
  past 3 buffers with TX-fail/CRTD agreement + error-injection
  recover(); M15 per-leg failure injection (begin + mmCfg);
  gateway symmetric forwarding with a shared filter installed;
  N21 averaged ATRV vs a known supply. Hardware builds owed before
  any kit: `pio run -e m2` (compiles the `#ifndef SIM_M2` C2/SWCAN
  paths the sim gate cannot), `-e superb` (size guard),
  `-e bringup` (flash-slot guard) — plus pinning verification.
- **Known follow-ups (not in this change).** confirmGate still clamps
  oversize lengths to `armedData` capacity (unreachable in-tree now
  that buffers are 64 B; make it fail-closed instead of clamping);
  M2RET "bus left disabled" comment (software flag only, controller
  not disabled if previously begun); SLCAN closed-channel `S` still
  replies `z` after staging a speed (pre-existing convention);
  STCSEGR stored-only, STCSTM no sender-side effect, ATIB full
  wiring, `cfgSet` stored-only validation (`isoBaud`, `stSetting`),
  mm `secLevel` console-only, gateway/MITM `mmCfg` revival after
  deactivation requires mode re-entry (by design, same as begin).

### SWCAN monitor-only in ELM/STN, Stage 1 only (2026-10-29 — vA23.0, NOT shipped, NOT flashed)

- **Why.** The Bolt's second bus (low-speed GMLAN / SWCAN, 33.33 kbps,
  OBD pin 1, body modules) was reachable only from M2RET and the
  parked Gateway mode, never from the ELM/STN diagnostic modes Marcus
  actually uses with Torque/FORScan. Stage 1 adds passive SWCAN
  monitoring to ELM/STN so the Bolt's body traffic can be seen and
  recorded before anyone decides whether SWCAN diagnostics (Stage 2)
  are worth building. Stage 1 was approved 2026-10-29; Stage 2 was
  explicitly NOT approved and is not in this change.
- **E0 — SWCAN acquire hang, root-caused and fixed
  (`src/m2/swcan.cpp`, `src/m2/swcan.h`).** The 2026-10-25
  Gateway-enter hang (last log `[swcan] acquire @ 33333`, loop dead
  until power cycle) was NOT a vehicle-bus problem and NOT a loop
  in the vendored MCP2515 Init: Init() is a fixed register sequence
  with one bounded Mode() delay. The deadlock was in this driver's
  own SPI arbiter. acquire() held noInterrupts() across Init(), and
  Init() -> _init() -> Mode(MODE_NORMAL) -> delay(10) — but on SAM3X
  delay() advances only in SysTick_Handler (framework-arduino-sam
  wiring.c: delay() loops on GetTickCount(), incremented by that
  handler), and noInterrupts() is __disable_irq(), which blocks
  that handler. So delay() never returned, interrupts() was never
  reached, and the loop was frozen. The pre-existing comment
  claiming "delay() inside guarded sections is safe on SAM3X" was
  wrong for delay() (micros() reads a free-running counter, but
  delay() uses the interrupt-incremented tick) and is corrected.
  Fix (same deadlock class everywhere it occurred): delay-carrying
  vendored calls (Init, setListenOnlyMode, SetRXFilter, SetRXMask,
  Mode) are now guarded by detachInterrupt(SWC_INT) instead of
  noInterrupts(), which stops intHandler() from interleaving SPI
  while SysTick keeps running; where the ISR is not attached yet
  (acquire, recover after its detach, release after its detach)
  no guard is needed at all. Delay-free SPI calls keep the
  noInterrupts() guard. acquire() now contains no unbounded wait:
  a dead chip returns 0 / 0xFF promptly and acquire() returns
  false, which callers turn into NO DATA / a warning. Gateway
  and M2RET callers are unchanged in behavior except that their
  acquire/release/poll paths no longer deadlock on the same
  calls; Gateway itself stays PARKED (no forwarding change, no
  un-parking) and its field hang is still owed a car/bench
  re-test, because the host sim has no SAM delay/interrupt
  semantics and cannot prove a silicon deadlock is gone.
- **E1 — Protocol D (`src/m2/mode_elm.cpp`).** New `PROTOS[]`
  entry: 0xD, "ISO 15765-4 (SWCAN 11/33.33k)", 33333 bps, 11-bit,
  user-defined (genuine ELM numbers 0-C are taken — D is not a
  genuine ELM protocol and apps will not auto-select it; the user
  must send ATSP D). ATSP D / ATTP D / ATDP / ATDPN all report D.
  D is deliberately NOT in AUTO_ORDER: ATSP0 never probes SWCAN
  (same exclusion rationale as K-line) and reports A0 when
  nothing is resolved.
- **E2 — Lazy acquire, quiesce-before-switch
  (`src/m2/mode_elm.cpp`, `mode_elm.h`, `mode_stn.h`,
  `src/m2/mode_manager.cpp` comments only).** Mode entry touches
  no bus. The first OBD/monitor command acquires SWCAN at the
  table rate (33333) in listen-only — set BEFORE acquire so the
  MCP2515 never sees the live bus in normal mode — and
  busRelease() releases SWCAN (TH8056 to sleep) and restores the
  shared swcan listen-only flag to false, so a later Gateway/M2RET
  acquire is not silently left listen-only (the same restore
  discipline autodet uses). cfgGet/cfgSet round-trip D
  explicitly: cfgSet accepts D via findProto() and caps its TX ID
  at 0x7FF like other 11-bit protocols (ATSH on D likewise takes
  the 11-bit path and stores an override; it transmits nothing in
  Stage 1). The round-trip check also caught a real SuperB-side
  gap, fixed here (`src/superb/main.cpp`): the /elm dropdown had
  no D option and /elm_set rejected proto 13 as "Bad value", so a
  GUI submit after ATSP D would silently revert the protocol
  (no option selected). The dropdown now lists D as "ISO 15765-4
  SWCAN 11/33.33k (monitor-only)" and /elm_set accepts 13; the
  M2 re-validates regardless. The version file is the single version source in this
  repo (scripts/git_sha.py reads VERSION; there is no version.h)
  — bumped vA22.1 -> vA23.0 here because this is a functional
  change (new protocol + monitor path + driver fix).
- **E3 — Monitor-only SWCAN branch in monitor()
  (`src/m2/mode_elm.cpp`).** ATMA / STM / STMA (and ATRD, which is
  a 1-frame monitor) drain swcan::getFrame() and print ID+data
  exactly like the CAN branch, with ATCRA and ST pass/block
  filters applied and node sessions keeping the 11-bit single-ID
  filter. The session is always listen-only regardless of STCMM
  (STCMM is CAN-transceiver silence and does not touch the
  MCP2515), and the pre-session listen-only flag is restored on
  every exit (user break, timeout, count reached). getFrame()
  already feeds busstat and the CRTD tap, so the branch does NOT
  count RX again (same rule as Gateway's SWCAN leg); swcan::poll()
  runs once per monitor iteration for MCP2515 health/bus-off.
  stAutoInstall(D) is an EXPLICIT no-op install: the CAN 11-bit
  FC default (07E8/07F8) is the HS diagnostic-response range and
  is wrong for SWCAN body traffic, and no verified SWCAN FC range
  exists — so auto tables stay cleared (pass-all except
  user-added blocks) and the monitor branch applies ST filters as
  non-CAN (pass-then-block), pending Stage 1 field data.
- **What this does NOT do (Stage 2, explicitly out of scope).**
  No ISO-TP-over-SWCAN adapter, no OBD query over SWCAN, no STPX
  over SWCAN. An OBD hex request on protocol D answers NO DATA
  with a debug note and transmits NOTHING on SWCAN (the branch
  sits before the capgate and the K-line fall-through so a SWCAN
  request can never reach obdKline() by accident); STPX on D
  answers '?' via its existing isCan check, unchanged. No Bee
  throughput change, no 0x27 change, no Gateway un-parking, no
  flash writes for logs (SD only, per docs/FLASH_WRITE_POLICY.md).
- **Sim tests (`sim/tests/test_elm_swcan_stage1.py`, 7 tests).**
  New SIM-only console hooks (compiled out on hardware, following
  the `sdlog cannote` precedent): `swcan inject <idHex>
  <dataHex>` queues a frame in the shim RX queue, `swcan
  failnext` arms a one-shot acquire refusal. Tests: T1 ATSP D /
  ATDP / ATDPN / ATTP D / ATSP0 -> A0; T2 OBD on D -> NO DATA,
  mode alive; T3 ATMA prints an injected SWCAN frame then
  STOPPED on break; T4 ATCRA filters the SWCAN monitor; T5
  acquire failure -> NO DATA promptly, ATI alive, ATDPN still D,
  `swcan status` acquired=0; T6 STN STM drains a SWCAN frame and
  STPX on D answers '?'; T7 /elm_set accepts proto 13 and ATDPN
  then reports D (the SuperB-side round-trip). New tests: 7/7
  passed in isolation.
- **Sim evidence at commit.** Full gate via sim/ci.sh (pin-255
  gate + sim_m2/sim_superb builds + full pytest): 180/180 passed
  in a single run, "OK: sim CI gate passed". That is the prior
  173 tests plus the 7 new Stage 1 tests, and the 4 test_elm_a3
  tests that failed in the vA22.1 full run (sim not responding
  in that run) passed in this run — so unlike vA22.1, this gate
  IS green as a single run. The m2 hardware build
  (pio run -e m2) also succeeded, which matters here because the
  E0 guard changes are hardware-path code the sim cannot
  exercise. Sim evidence is still NOT car proof for E0 (see
  above) or for real SWCAN traffic.
- **FIELD TEST OWED (INFERRED until the car answers).** Parked
  Bolt, key ON, matched M2+SuperB pair: ATSP D then ATMA, record
  the SWCAN IDs actually seen on pin 1 and confirm (a) the
  monitor shows body traffic, (b) switching back to HS leaves
  Torque working (busRelease quiesce), and (c) a SWCAN acquire
  on silicon returns instead of hanging (the E0 fix's real
  proof). Stage 2 must not be started until that recording shows
  what, if anything, lives on SWCAN worth querying.
- **Adversarial-review fixes F1–F8 (same unshipped vA23.0 — no
  version bump; these are delivery fixes for the change above,
  not a new release).** The vA23.0 commit received a separate
  adversarial review: PASS WITH FIXES, with kit/flash blocked
  until F1, F2, F4, F5 were fixed and F3 fixed or bench-proven.
  All eight are addressed here; a re-review of this fix commit
  is still required before any kit ships.
  - **F1 — ATWS/ATD orphan SWCAN (HIGH, `src/m2/mode_elm.cpp`).**
    begin() cleared swcanActive without releasing, and busRelease()
    only released SWCAN when that flag was true, while
    swcan::acquire() refuses when already acquired — so ATSP D ->
    ATMA -> break -> ATWS -> ATSP D -> monitor answered NO DATA
    forever, and ATZ could not recover it either (its busRelease()
    skipped the same flag-cleared bus); only a mode switch (via
    quiesceBuses) or power cycle recovered, with the TH8056 left
    in NORMAL. Fix: busRelease() now releases SWCAN whenever
    swcan::acquired() is true, not only when swcanActive is true
    (ELM is the current mode when busRelease runs, so an acquired
    SWCAN here is ELM's own, possibly orphaned one; release() is
    idempotent), AND ATWS/ATD now call busRelease() before begin(),
    exactly as ATZ already did. Sim tests T8/T9 run the exact
    reproducer for both commands.
  - **F2 — bus-off broke listen-only (HIGH, `src/m2/swcan.cpp`).**
    poll()'s bus-off branch re-requested MODE_NORMAL without
    re-applying wantListenOnly, so a monitor session started
    ACKing (and, for non-ELM callers, able to transmit) for the
    rest of the session — the "session is always listen-only"
    claim was false on this path. Fix: after Mode(MODE_NORMAL)
    the branch resets the applied-mode tracker and calls
    applyListenOnly(), which re-applies listen-only when wanted
    (and skips the Mode call when it is not). NOTE: poll() is a
    no-op in sim, so this path is hardware-only until a bench
    bus-off test exists; sim cannot catch a regression here.
  - **F3 — detachInterrupt windows (HIGH, fix in code, bench
    proof still owed, `src/m2/swcan.cpp`).** A ~10 ms Mode() delay
    spans about three 33.33 kbps frames against two MCP2515 RX
    buffers, and a FALLING edge arriving while the interrupt is
    detached may never refire intHandler, leaving INT low with
    full buffers (getFrame() deaf until release/re-acquire). The
    reviewer could not prove the PIO-latching behaviour from
    core sources, so the stall is treated as a credible risk, not
    a certainty. Code fixes: applyListenOnly() now tracks the
    controller mode last programmed (curListenOnlyApplied) and
    skips the Mode() call entirely when already in the desired
    mode — this removes the redundant monitor entry/exit windows
    (busActivate already set listen-only) and the redundant
    Mode calls in general; and after every delay-carrying call,
    pending buffers are drained while still detached, then the
    ISR is reattached, with one more detach/drain/attach if INT
    is still low (reattachSwcInt()). The tracker is reset after
    every Init (acquire, recover) and on release, so a stale
    value can never make a fresh acquire skip a needed LISTEN
    call. Residual, INFERRED: a frame arriving in the final
    few-instruction attach window can still be missed; bench
    proof of frame delivery across a monitor start/stop on a
    busy SWCAN bus is still owed before flashing, and sim
    cannot prove any of this (no PIO/INT line).
  - **F4 — speed 0 auto-baud (MEDIUM-HIGH, `src/m2/swcan.cpp`,
    `src/m2/mode_gateway.cpp`).** The "acquire() contains no
    unbounded wait" claim was false for speed 0: vendored
    Init(0) loops candidates 5..995 kbps with 500 ms dwells
    (up to ~100 s of blocked loop). ELM was safe (fixed 33333
    from the protocol table), but the shared contract was not.
    Fix: acquire() rejects speed 0 promptly with false, and
    reconfigure() rejects 0 without touching a live bus or
    staging a poisoned speed; Gateway console cfg now rejects
    swcanspeed 0 with a usage error, like drain already did.
    (mmCfg's whitelist and the web UI's whitelist already
    rejected 0 downstream; the console/acquire checks are
    defense in depth with clearer errors.) No legitimate caller
    passes 0 as a sentinel — verified: M2RET replaces 0 with
    33333 before acquiring, and all other speed setters are
    whitelisted. The acquire contract wording is narrowed to
    speed > 0 in swcan.h and swcan.cpp.
  - **F5 — protocol D renamed (MEDIUM, `src/m2/mode_elm.cpp`,
    `src/superb/main.cpp`).** D was "ISO 15765-4 (SWCAN
    11/33.33k)"; ISO 15765-4 is legislated HS-CAN OBD (250/500
    kbps), not GM single-wire GMLAN, so an app reading ATDP
    would apply wrong protocol assumptions. D is now "GMLAN
    SWCAN 11/33.33k" in the firmware table and in the SuperB
    elmProtoName/dropdown (single source for both). The 0x7FF
    TX-ID cap and 11-bit handling are unchanged — verified, and
    now sim-tested (see T7 below).
  - **F6 — recover() failure left a deaf, misreported bus
    (MEDIUM, pre-existing, `src/m2/swcan.cpp`).** recover()
    detached the ISR and, on failure, returned false without
    reattaching, without clearing isAcquired, and possibly with
    the MCP2515 in NORMAL — while poll() ignored the return —
    so a monitor session went silently deaf while `swcan
    status` still reported acquired=1. Fix: on recover failure
    the bus is now released to a safe, honestly reported state
    (TH8056 sleep, MCP2515 sleep, acquired()=false, presence
    cleared); the console `swcan recover` command still prints
    FAILED (it reports the return value), and a later acquire
    can retry cleanly. The swcan.h recover() contract now
    states this.
  - **F7 — SWCAN monitor inherited an invisible filter
    (MEDIUM, `src/m2/swcan.cpp`, `src/m2/swcan.h`,
    `src/m2/mode_elm.cpp`).** getFrame() applied the shared
    Phase-6 busfilter table before the monitor's own ATCRA/ST
    filters, while Can0.read() in the CAN monitor branch does
    not — so a stale entry left from a MITM/Gateway session
    could make a Stage-1 Bolt field test show zero SWCAN frames
    with no indication to the ELM user. Ownership check: the
    table is global (added by discover, M2RET, mode-manager mm
    commands, and profiles) and is NOT cleared on mode switch,
    so clearing it on ELM monitor entry would silently destroy
    another mode's filters — rejected as unsafe. Fix instead:
    getFrame() takes bypassFilter (default false); only the
    ELM/STN SWCAN monitor passes true, for CAN-monitor parity
    (its own ATCRA/ST filters still apply), and the monitor
    logs a debug-channel note when the table is non-empty so
    the bypass is visible. The table itself is never cleared;
    Gateway, M2RET, and ISO-TP callers keep the gate.
  - **F8 — test evidence strengthened (`sim/tests/
    test_elm_swcan_stage1.py`, `src/sim_shim/
    MCP2515_sw_can.h`).** T1 now actually runs autoDetect()
    (OBD request on ATSP0) and checks `swcan status`
    acquired=0, instead of only asserting A0. The shim now
    clears its RX queue on acquire (matching hardware Init()
    resetting the MCP2515 RX buffers); T3/T4/T6 inject AFTER
    acquire (ATTP D), and T3 additionally proves a pre-acquire
    injection is cleared rather than drained. T7 now tests the
    0x7FF TX-ID cap for D (ATSH 800 refused, 7FF/123 accepted;
    Stage 1 transmits nothing, so this proves the stored cap
    only). New T10 is a Gateway/M2RET lifecycle regression
    guard for the shared guard change (entry acquires, exit
    releases, via `swcan status`) — it explicitly cannot prove
    guard timing (sim has no SAM delay/SysTick, no PIO/INT,
    poll() is a no-op in sim) and asserts no forwarding.
    Test count: 10 (was 7). The "180/180" gate figure from
    vA23.0 must be read with the vA23.0 test caveats above;
    this fix commit re-runs the gate (see below).
- **Adversarial re-review fixes R1–R4 (same unshipped vA23.0 —
  no version bump; delivery fixes, not a new release).** The
  F1–F8 fix commit received a second adversarial review: PASS
  WITH FIXES, with kit/flash blocked until R1 and R2 were
  fixed. R5 (SetRXFilter/SetRXMask CANSTAT 0xFF restore) is
  deliberately NOT fixed here — it is theoretical only (no
  caller sets hardware filters yet) and stays a documented
  open nit.
  - **R1 — poll() bus-off reattach without drain
    (MEDIUM-HIGH, `src/m2/swcan.cpp`).** The bus-off branch
    reattached with a plain attachInterrupt() after
    applyListenOnly(), which drains only when the mode
    changed; when wantListenOnly was false, applyListenOnly()
    skipped entirely, so the plain attach was the sole
    reattach with no drain — a frame arriving in the detach
    window could leave INT low with full buffers and no new
    falling edge, deafening Gateway/M2RET normal-mode
    sessions. Fix: the branch now calls reattachSwcInt()
    for BOTH want cases (when the mode changed it re-drains,
    harmlessly; when it did not change it is the drain the
    plain attach lacked). The redundant plain attach is
    removed. Hardware-only: poll() is a no-op in sim, so
    bench proof of a bus-off cycle is still owed.
  - **R2 — first attach without drain in acquire()/recover()
    (MEDIUM-HIGH, `src/m2/swcan.cpp`).** Both attached plainly
    after a settle window (50 ms in acquire()) during which
    the TH8056 was already NORMAL and the controller already
    listening, so a frame could already be buffered with INT
    low — same missed-edge deafness, on all modes. SAM PIO
    latching of a pre-attach edge is unproven, so this is
    not waved away by assumption. Fix: drainIfIntLow() runs
    before both attaches (SIM-guarded in acquire(), where
    the helper does not exist; recover() is already
    hardware-only there). Queue semantics, VERIFIED from
    the vendored lib: intHandler() moves RX buffers into
    the 8-frame software ring (EnqueueRX via
    handleFrameDispatch, falling through to the ring when
    no callback/listener claims the frame), and GetRXFrame()
    pops that same ring — so drained frames are QUEUED for
    a later getFrame(), not discarded (pre-existing ring
    caveat: beyond 8 pending frames the vendored ring
    overwrites the oldest). In acquire() the drain runs
    while isAcquired is still false, but the ring persists
    across the flag flip, so the frames survive to the
    first monitor drain.
  - **R3 — monitor spins silently after a terminal release
    (MEDIUM, `src/m2/mode_elm.cpp`, `src/m2/swcan.h`,
    `src/m2/swcan.cpp`, `src/m2/mode_manager.cpp`).**
    Recover() failure releases the bus and poll() becomes a
    permanent no-op, but the ELM monitor loop never checked
    acquired() afterwards, so an unlimited ATMA session
    spun silently with no frames and no user-visible error.
    Fix: the SWCAN monitor branch now exits with NO DATA
    (plus a debug note) when swcan::acquired() is false
    after poll(), on the same listen-only-restore discipline
    as the break/timeout exits. ATRD already timed out on
    its own; this check makes it answer NO DATA promptly
    at the next loop turn instead of waiting out its 2 s.
    Recover-failure is documented as TERMINAL-BY-DESIGN
    (swcan.h): no unbounded re-acquire loop is added; a
    later mode re-entry re-acquires cleanly. Sim test T11
    covers the exit: a SIM-only `swcan relnext` console
    hook arms a one-shot release on the next poll() through
    the real release() path (the trigger is SIM-only; the
    exit path is the real hardware path). T11 does NOT
    prove the hardware recover() path itself — sim has no
    bus-off and poll() is a no-op there.
  - **R4 — listen-only tracker trusted an unchecked Mode()
    (MEDIUM, `src/m2/swcan.cpp`).** applyListenOnly() set
    curListenOnlyApplied unconditionally after
    setListenOnlyMode(), which returns void and discards
    vendored Mode()'s result — a transient LISTEN-transition
    failure would be latched as applied and the F3 skip
    would remove the retry, leaving a whole monitor session
    ACKing. Fix: after setListenOnlyMode(), the tracker is
    set only on a CANSTAT OPMOD readback confirming the
    programmed mode. Bit mapping VERIFIED from vendored
    MCP2515_defs.h and MCP2515.cpp Mode(): OPMOD is
    CANSTAT bits 7:5, MODE_LISTEN 0x60, MODE_NORMAL 0x00,
    so (CANSTAT & 0xE0) must equal the wanted mode — a
    masked compare that is meaningful for NORMAL too
    (unlike Mode()'s own (data & mode)==mode check, which
    is vacuous for 0x00). The read is delay-free and runs
    while the ISR is detached (or not yet attached in
    acquire()), so it cannot deadlock. On mismatch the
    tracker keeps its old value and the next
    applyListenOnly() call retries; a dead chip (CANSTAT
    0xFF) mismatches both modes and retries once per
    caller call, never in a loop here. A debug note logs
    the mismatch.

### pack-directory index regenerated (2026-10-28 — metadata only, no version bump, NOT shipped separately)

- **Why.** The index shipped inside the vA21.0 complete zip was generated
  2026-10-21 at vA16.1 and missed 7 files added since
  (`src/m2/linklog.cpp`, `src/m2/linklog.h`, and 5 sim tests), so
  name/symbol/tag searches in that copy missed them. Content search was
  unaffected (it reads the files on disk, not the index).
- **What (generated files only).** `pack-directory/index.json`,
  `index.csv`, and `DIRECTORY.md` regenerated from HEAD with
  `build_index.py --git` (tracked files only, so untracked logs/caches
  stay out). `pack_sha` stays blank in-repo by design — a commit cannot
  name its own SHA; the zip filename and `git log` carry the shipping
  commit. Verified after regeneration: index file count matches the
  tracked tree minus the 3 self-excluded generated files, and the 7
  previously-missing files are now present.
- **What this does NOT do.** No `src/`, `lib/`, `sim/`, or build change;
  no VERSION bump (no firmware behaviour changed — metadata-only, same
  as the docs-only precedent); the shipped vA21.0 zip is NOT rebuilt
  (its filename SHA is its identity). The refreshed index ships with
  the next complete zip.

### OBD2 logging only (2026-10-28 — vA22.1, on top of vA22.0; NOT shipped, NOT flashed)

- **Why.** The vA21.0 field run (LOG00001_1_e5ak.LOG + CAN00001_0_jzyf.CRD,
  2026-10-28) could not answer three questions from the SD log alone:
  which PIDs the OBD2 poller actually sent after the first sweep, whether
  a fast failure was a timeout or a late response from an earlier request,
  and whether "no overflow lines" meant overflow = 0. The poller already
  sent a CSV line per answered PID over the Bee link, but nothing per PID
  reached the SD log, the poll list was never logged, and there was no
  periodic busstat summary.
- **What (`src/m2/mode_obd2.cpp` only, logging only, no bus protocol,
  request, timeout, or interval change; SD/USB logging load only).**
  `pollPid()` now mirrors every outcome to the SD log via
  `dbg::` (always-on for SD, independent of the USB debug flag): answered
  PIDs as `[obd2] poll 01 42 -> 7E8 <value> (<ms> ms)`, timeouts as
  `[obd2] poll 01 0C NO DATA (<ms> ms)`, and a first response whose
  SID/PID does not match the request as `[obd2] poll 01 0C MISMATCH got
  41 00 from 7E9 (<ms> ms)`. Return values, CSV output, request bytes,
  and timeouts are unchanged — a mismatch still returns false, it is
  now visible instead of silent. `startPoller()` logs the staged poll
  list as `[obd2] poll list: 01 0C, 01 0D, ...`. `sweep()` logs a
  cumulative busstat summary on the first sweep after each poller
  start and every 60 s after:
  `[obd2] busstat CAN0 tx=.. rx=.. ovf=.. txfail=.. dropped=.. busoff=..
  CAN1 ...` — counters are read only, never reset here, so the summary
  cannot change what mm status or ELM report. Scoped to OBD2 sweeps by
  design; ELM mode still has no periodic summary (deliberate follow-on).
- **What this does NOT do.** No filtering, pruning, timeout, interval,
  or request change; no ELM/UDS/PROG change; no STN change. This change
  was held uncommitted while STN filtering landed as vA22.0 (`8a8fe20`),
  then carried forward in the working tree onto vA22.0 — the version
  candidate moved from vA21.1 to vA22.1 (minor, non-functional) for that
  reason. No zip and no flash yet. Sim evidence at commit: full gate on
  vA22.0 + this change, 169/173 passed, with the 4 failures all in
  `test_elm_a3.py` and all showing empty sim output (`b''` — sim not
  responding in that full run, not a code assertion); all 4 passed
  4/4 in isolated re-run (5 s). Targeted tests on vA22.0 + this change
  also passed 22/22 (OBD2 poller, diag events, STN filters). Adversarial
  review PASS WITH FIXES, all three fixes applied (gate wording,
  claim qualification + vA22.1 comments, busstat reset in
  `startPoller()`). The full gate was therefore NOT green as a single
  run — that is stated here, not hidden — and the isolated evidence is
  what supports this commit as a revert point, not as a ship claim.
- **FIELD TEST OWED.** Flash a kit built from this change, enter OBD2,
  and confirm the SD log shows the poll list, one poll line per PID per
  sweep (including MISMATCH lines if late 0100 responses recur), and a
  busstat line on the first sweep and every 60 s. Evidence at write
  time is sim gate only — NOT car-verified.

### Release (2026-10-28 — vA22.0: STN filtering family — STFA/STFAC/STFBA/STFBC/STFPA/STFPC/STFFCA/STFFCC)

- **Why.** The 2026-10-25 STN FRPM parity audit found all 8 filtering
  spellings answering `?` in STN mode, so no app could set the filters
  FORScan and other STN-aware tools expect. The filtering edit list at
  `~/workspace/your_files/stn-filtering-edit-list.md` (E1–E11, D1–D9
  as recommended, baseline re-based from vA20.1 to vA21.0 `1cc452f`
  before building) was approved 2026-10-28 with "Implement".
- **What — tables + parser + dispatch (`src/m2/mode_elm.cpp`, STN
  block).** Three RAM-only tables (pass, block, flow-control), 8
  entries each, pattern/mask 1–5 bytes, same byte length after
  odd-length leading-zero padding, hex-only, validate-then-apply.
  Mask byte `00` = ignore that byte only (deliberately NOT
  `busfilter::idMatch()`'s mask-0 = accept-all shortcut). Over-cap
  add → `OUT OF MEMORY`; duplicate add → `OK` without a slot;
  empty/malformed filter → `?`; clearing an empty list → `OK`.
  Dispatch is exact-first (`STFACO`/`STFAX` → `?`). No clear touches
  STCFCPA pairs, and STCFCPC does not touch these tables.
- **What — application.** CAN monitor: FC match classifies a frame
  as ISO 15765 (pass bypass, block only); otherwise pass (when any
  pass filter exists) then block; node filter, then ATCRA, all ANDed.
  CAN OBD: block only at the display layer, ISO-TP `waitFrame()`
  gate untouched; all ST-blocked → `NO DATA`, while ATCRA-only
  all-filtered keeps its historical empty prompt. Non-CAN OBD and
  monitor: pass then block over header+data bytes (INFERRED layout,
  D9 — no sim traffic exists for it, field-test-only). Filtered
  monitor frames never count toward the count exit.
- **What — STMA/ATMA, auto, reset.** STMA suspends ST filters +
  ATCRA for the session by never mutating the tables, so restore is
  automatic on count, break, and timeout exits; node sessions
  suspend ST checks and keep node + ATCRA. ATMA in STN mode is
  pass-all like STMA (review fix m1); in ELM mode ATMA is unchanged.
  STFA clears custom filters, sets auto on, and installs defaults
  (CAN 11-bit FC `07E8/07F8`; CAN 29-bit FC `18DAF100/1FFFFF00`,
  verified against the FRPM PDF text layer; J1850 pass
  `006B00/14FF00`; KWP pass `80F100/C0FF00`; ISO 9141-2 pass-all),
  recomputed on ATSH (only on actual header change) and on protocol
  activation via `busActivate()`; any STF add/clear or ATCRA/ATCF/
  ATCM set in STN mode switches auto off (D3 simplification,
  documented as such). `elm::begin()` clears all three tables and
  resets auto to true, so ATZ/ATD/ATWS and mode entry cannot leak
  filters across sessions. STPX, STCFCPA/CPC, ATAR0/1, STI/STDI
  strings, `isotp::waitFrame()`, `busfilter`, and the
  `cfgGet/cfgSet` blob are unchanged.
- **Tests + review.** New `sim/tests/test_stn_filters.py` (11 tests:
  T1 parser, T2 dispatch, T3 match, T4 OBD, T5 monitor, T6 STMA
  restore, T6b ATMA-in-STN pass-all, T7 auto, T8 capacity, T9
  reset, T10 ELM-mode `?`). Sim gate 173/173 (162 prior + 11 new),
  all 4 PlatformIO environments build (sim_m2, sim_superb, m2,
  superb). Adversarial review PASS WITH FIXES, all fixed (M1: 0x0C9
  display constant `00 C9`, not `0C C9`; M2: 5-byte test patterns
  corrected to `00C9…`; m1 ATMA decision; m2–m6 docs precision;
  n1–n3 nits). No zip, no flash.
- **FIELD TEST OWED.** FORScan against STN mode on a matched
  M2+SuperB pair (connect, read DTCs/PIDs, init string containing
  STFPA/STFBA/STFFCA must not break the session, STM filtered,
  STMA all) — sim passage alone is not parity, and non-CAN
  filtering remains INFERRED until a car or bench source confirms it.

### Release (2026-10-28 — vA21.0: corrected ISO-TP timing profiles — N_As split, OBD profile, configurable WAIT cap)

- **Why.** Grok audit 5's ISO-TP gap analysis was verified against the
  vA20.1 tree and corrected before use: its OBD preset set a shared
  N_Bs field to 75 ms and called it 15765-4 compliant, but 75 ms
  satisfies N_Bs ≤ 75 ms while violating N_As ≤ 25 ms. The corrected
  edit list at `~/workspace/your_files/corrected-isotp-edit-list.md`
  (E1, E2, E3, E5, E6 only; E4 STCTOR wiring NOT included) was
  approved 2026-10-28. The udssimulator.com scrape (2026-10-28)
  narrowed only the S3 / TesterPresent question (S3 5000 ms,
  keep-alive < 4500 ms, 2000 ms safe margin); it gave no numeric
  ISO-TP values, so the 25/75/150 set remains single-source preview
  in the knowledge pack, not VERIFIED ISO text. No S3 or
  TesterPresent value changes in this release: UDS and PROG already
  send `3E 80` every 2000 ms against a 5000 ms session timeout.
- **What — E1 (`src/m2/isotp.h`, `isotp.cpp`).** `isotp::Config`
  gains `nAsMs` (default 1000). The first Flow Control wait after a
  First Frame now uses N_As; every per-block Flow Control wait
  keeps using N_Bs. Previously one field did both jobs, so
  N_As != N_Bs was inexpressible. Boot behaviour is unchanged
  (both defaults 1000 ms).
- **What — E2 (`src/m2/isotp.h`).** Named profiles
  `profileIso15765_2()` (1000/1000/1000 ms) and
  `profileIso15765_4()` (N_As 25 / N_Bs 75 / N_Cr 150 ms, P2* 5000 ms).
  Boot default is the 15765-2 profile — today's behaviour, named.
  Risk, stated plainly: the OBD profile is STRICTER than the
  permissive 1000 ms defaults, so a slow ECU that answered under
  1000 ms can now time out on OBD paths. That is why E3 scopes it
  to OBD only.
- **What — E3 (`src/m2/mode_elm.cpp`, `src/m2/mode_obd2.cpp`).**
  ELM's CAN request path (`obdCan`) and all seven OBD2
  `requestMulti` call sites pass the 15765-4 profile explicitly.
  The global default is NOT mutated on mode entry or exit, so
  UDS/PROG callers passing `nullptr` keep the 15765-2 profile.
  The per-call `timeoutMs` arguments (application timeouts,
  ATST-driven in ELM) are unchanged — a different timer from
  N_As/N_Bs/N_Cr. J1850/K-line ELM paths never reach ISO-TP and
  are untouched; STPX/UDS/PROG callers are untouched.
- **What — E5 (rename only, no behaviour change).** The
  `isotp::Config` member formerly named `p2Ms` is now `p2InfoMs`,
  because it is informational only (it sizes nothing; the real
  first-response window is the caller's `timeoutMs`, or `p2StarMs`
  when that is 0). Documented so the rename is not mistaken for a
  behaviour change: the mm CMD_ISOTP_CFG 15-byte wire layout, the
  profiles blob layout, and the console `p2` token and `isotp show`
  `p2=` output are all UNCHANGED — same field, same bytes, new
  internal name.
- **What — E6 (`src/m2/isotp.h`, `isotp.cpp`).** The consecutive
  Flow Control WAIT cap is now `Config.nWftMax` (default 3,
  preserving prior behaviour: tolerates 2 WAITs, fails on the
  3rd, per FC-wait window). Console `isotp set nas|wftmax` and
  `isotp show` now report `nAs=` and `nWftMax=`; existing show
  substrings (`p2=`, `p2*=`) are preserved by appending, not
  inserting, the new fields.
- **Tests.** New `sim/tests/test_isotp_v21_profiles.py` (6 tests):
  boot defaults; console round-trip and restore; N_As/N_Bs split
  boundary (nAs=0 fails a TX multi-frame, nBs=0 with nAs=1000
  passes it); WAIT-cap override in the FIRST-FC window only
  (wftmax 5 passes waitfc 3, default 3 fails it — the per-block
  WAIT cap is code-inspection only, untested in sim); ELM
  profile-use (with the global default set to nAs=0, a long ELM
  TX multi-frame still succeeds, proving ELM uses its explicit
  profile rather than falling back to the global default);
  ELM no-leak (after an ELM 0100, `isotp show` still reports
  1000/1000/1000). Honest limits, stated in the test file: sim
  cannot prove the per-block N_Bs wait (sim ECU always answers
  TX FC with BS=0), and OBD2 profile-use cannot be distinguished
  in sim (the poller sends single-frame requests only, so the
  OBD profile's TX timers never engage there — OBD2 profile-use
  is a code-inspection claim: all seven sites pass `&kObdTp`).
  Field verification on the Bolt is still owed before any claim
  that the OBD profile improves a real vehicle.
- **Adversarial-review fixes (same commit, before shipping).**
  MAJOR-1: mm `CMD_ISOTP_CFG` writes and profile loads now start
  from the live default and overwrite only the 15-byte blob
  fields, so they preserve (but do not restore — the blob cannot
  carry them) a console-set nAs/nWftMax instead of silently
  resetting them to 1000/3. MAJOR-2: each FC wait now bounds its
  `waitFrame` poll by the remaining window instead of a flat
  100 ms, so a 25 ms N_As actually fires at ~25 ms rather than
  ~100 ms. MINOR: `wftmax=0` documented as zero tolerance
  (first WAIT aborts); console uint16 fields now reject values
  over 65535 instead of silently truncating; the UDS adoption
  comment now names only the nullptr paths that inherit it.
- **Not in this release.** E4 (STCTOR wiring) — approved scope
  excluded it; STCTOR/STCSTM remain stored-only. GATEWAY, Bee
  baud/flow control, service 0x83, and all other Grok P0–P3 items
  are out. No zip is shipped with this commit; field test first.

### Release (2026-10-26 — vA20.1: security-audit narrowed fixes — strcpy removal + session-cookie SameSite)

- **Why.** External adversarial security audit report
  (`workspace/user/files/adversarial-audit-report_4_x778.md`, claims
  vA19.0) was verified claim-by-claim against the vA20.0 tree and mostly
  rejected: line counts inflated 5–47x, zero unbounded `sprintf` calls,
  0x27 a stub, J1939 not implemented, web surface 62 routes with
  cookie-session roles (not /ota-only + HTTP Basic). The narrowed edit
  list at `~/workspace/your_files/security-audit-narrowed-edit-list.md`
  carries forward only what survived verification; Marcus approved
  E1, E2, and E3-Lax on 2026-10-26. E4 (Origin check) stays parked;
  the TLS question (D4) stays undecided.
- **What — E1 (`src/m2/mode_elm.cpp`, ST parser).** The two remaining
  `strcpy` calls (STCFCPA second half, STCTOR second half) are replaced
  with `memcpy` using the length the gate line above each call already
  proved fits (`rl < 12`, `l2 < 12` into 12-byte buffers), mirroring the
  `memcpy` already used for the first half of each pair. Behaviour is
  identical for valid, empty, and overlong input (overlong still `?`).
  Correction to the edit list's first wording, from adversarial review:
  the gate remains the *sole* bound on the copy — `memcpy` does not cap
  anything itself, it only removes the unsafe function.
- **What — E2 (`src/m2/sdlog.cpp`, SIM-only).** The two `strcpy` calls
  in `simCanOpen()` are replaced with size-bounded `snprintf` into the
  13-byte `simCanFiles_` rows. This code sits inside the `#ifdef
  SIM_M2` block and cannot affect a flashed M2 or a vehicle. After
  E1+E2, a tree-wide `strcpy` grep over `src/` returns nothing.
- **What — E3 (`src/superb/main.cpp`, session cookie).** The SuperB
  session cookie now carries `SameSite=Lax` on both login
  (`handleAuthLogin`) and logout (`handleAuthLogout`, same name and
  path so the clear matches). A browser will not attach a Lax cookie
  to a cross-site POST, so such a POST arrives as VIEWER through
  `requireRole()`; same-origin GUI POSTs and bookmark/direct access
  are unaffected. Exceptions, from adversarial review: `/pair_set` is
  gated by the physical pairing window (or by no admin existing yet),
  not by the cookie, so SameSite does not protect it during an open
  window; `/auth_login`/`/auth_logout` are not cookie-gated by
  definition. This does not encrypt anything (GUI stays HTTP port 80);
  the network perimeter remains WPA2 / trusted LAN. Note: current
  Chrome/Firefox already default an unset cookie to Lax, so for those
  browsers this makes the protection explicit and covers older
  browsers (browser behaviour, not code-verified).
- **Tests.** Full sim gate 156/156 (`sim/ci.sh`: pin-255 gate, both sim
  builds, all pytest) on the E1/E2/E3 code. The gate ran with build
  stamp vA20.0 (VERSION bump to vA20.1 landed after the gate); the bump
  changes only the stamp string, and a clean sim rebuild with the new
  stamp was verified before commit. Adversarial review PASS WITH FIXES
  (wording only — W1 gate-as-sole-bound, W2 `/pair_set` exception and
  browser-default softening — both applied to the edit list; no code
  rework). Evidence after ship: sim + review only — NOT field-verified.
  E3's field check is owed on a matched M2 + SuperB pair: normal GUI
  login and POSTs still succeed, and a cross-site POST while logged in
  must not execute as admin.

### Release (2026-10-25 — vA20.0: ELM trailing-nibble tolerance, Car Scanner app-compat deviation)

- **Why.** Car Scanner Pro ELM session 2026-10-25 (SD log
  `LOG00001_1_gewh.LOG`): every OBD request arrived with a trailing
  `F` (`0100F`, `22F810F`, `22F400F`) — odd-length hex, which
  `obdRequest()` rejected with `?` before the bus, so the ECU never
  connected. The probe `?` answers in the same log (STI, VTI, ATD0)
  are genuine-correct and were NOT the blocker; the trailing nibble
  was.
- **What (`src/m2/mode_elm.cpp`, `obdRequest()` only).** Odd length
  AND a trailing hex digit (0-9, A-F; input arrives uppercased from
  `handleLine()`) drops exactly that one char, then parsing proceeds
  as before. Non-hex trailing (`0100Z`) stays `?`; a single char
  drops to empty and stays `?`; the length cap applies to the
  post-drop length (≤64 chars accepted); the 04/08 capability gate
  runs on the parsed bytes, so `04F` is gated exactly like `04`.
  STPX `parseHexBytes`, the AT parser, monitor mode, echo, and the
  reported `ELM327 v1.5` string are untouched.
- **Deviation framing (read this before calling it genuine).** The
  code comment states this is a documented app-compat deviation, NOT
  genuine ELM behavior: strict ELM rejects odd-length input, and no
  ELM327DS excerpt was found stating a drop-trailing-nibble rule
  (the OBDPro derivative doc states only that an even number of hex
  digits must be received). `22F810`/`22F400` are UDS DID reads on
  functional broadcast and may still return NO DATA even with the
  nibble dropped — `0100` is the gating field check.
- **Tests.** New `sim/tests/test_elm_trailing_nibble.py` (T1 `0100F`
  == `0100` bitfield; T2 `22F810F` byte-identical to `22F810`, with a
  non-vacuous guard that the base reply is not `?` — the sim vehicle
  answers genuine UDS NRC `7F 22 31`; T3 `0100Z` → `?`; T4 lone `F`
  → `?`; T5 = existing `test_f`/`test_g` rerun). Negative control:
  the pre-fix tree fails exactly T1+T2. Full gate 156/156 (152 + 4).
  Adversarial review PASS WITH FIXES (one Minor docs fix — the
  edit-list status line — applied; no code rework). Evidence after
  ship: sim + review only — NOT car-verified.

### Release (2026-10-25 — vA19.0: deferred mode switch, F1 quiesce fix)

- **Why.** Topology/Blast Radius audit finding F1 (triaged 2026-10-23,
  edit list approved by Marcus 2026-10-25): the quiesce-before-switch
  contract was broken. A mode switch commanded over the mm control
  link ran synchronously inside the old mode's own loop (mm divert →
  dispatch → `requestMode()` → `switchTo()`), so the old loop kept
  running the rest of that pass on buses the new mode now owned.
  Sharp instances: MITM `pumpBus()` had no `active` guard after its mm
  divert; GATEWAY's `active` check sits at the top of `loop()`, so
  mid-loop drains still ran after `exit()`.
- **What (ModeManager-only; per-mode `active` guards rejected).** New
  `pendingMode` + `hasPending` + `inModeLoop` (`src/m2/mode_manager.{h,
  cpp}`): `loop()` applies a pending switch at the TOP of `loop()`,
  before `pollButton()`/`pollSerialConsole()`/dispatch, and sets
  `inModeLoop` around the dispatch switch. `requestMode()` keeps its
  guards verbatim (same-mode early return, `modeImplemented()`
  refusal), then defers when `inModeLoop` — latest request wins,
  applied once. `reacquire()` follows the same rule, with a reviewer
  fix: it never clobbers an existing pending switch (`!hasPending`
  guard — a SET_MODE accepted earlier in the same pass would
  otherwise be silently lost to a deferred re-entry, since the
  pending `switchTo()` already performs exit + quiesce + enter).
  `switchTo()` itself is unchanged. Button and console switches run
  in `loop()` BEFORE dispatch with `inModeLoop == false`, so they
  stay immediate by construction.
- **ST_OK semantic change.** An mm `ST_OK` reply to `CMD_SET_MODE`
  now means "accepted, will switch at next loop boundary" — not
  "already switched." The SuperB GUI's "Switched to" page text is
  therefore one pass early; `/api/status` is the proof a switch has
  landed, not the GUI page. No functional break: the deferred branch
  returns immediately, so no `mmcTransact` timeout risk, and the GUI
  handler issues no mode-dependent follow-up in the same handler.
- **Tests** (`sim/tests/test_f1_deferred_switch.py`, 5 new): T1/T2
  are GUI end-to-end REGRESSION guards (MITM/GATEWAY → ELM327: burst
  forwarded, counters frozen after the change — per-frame
  exactly-once is not asserted, the default rate cap may drop
  frames); T3 proves a lone in-pass request applies exactly once at
  the boundary (sim-only `mmdefer` hook); T4 proves console switches
  still work and same-mode is a no-op (immediacy by construction,
  see the test note — a timing measurement cannot observe "same
  pass"); T5 proves supersession (latest wins, intermediate never
  entered). Sim gate 152/152 (147 baseline + 5 new); negative
  control: pre-fix tree fails exactly T3+T5, passes T1/T2/T4; all 4
  envs (m2, superb, sim_m2, sim_superb) build. Adversarial review
  PASS WITH FIXES, fixes applied (reacquire guard, T4 claim
  correction, T1 wording).
- **T3 substitution, recorded.** The edit list specified T3 as an ELM
  app-channel tail test ("ELM TX" after the switch print). Two
  designs were built and both failed the same way: ELM app input and
  the mm frame share one Serial stream, so a stream fast enough to
  sustain a tail also backlogs the mm frame past the SuperB's 800 ms
  `mmcTransact` timeout ("Switch failed or M2 did not answer" in
  both the flood and the 2 ms-stream designs). Tail-accumulation
  and mm-answering are mutually exclusive through that shared stream
  in sim, so T3 is a `mmdefer` single-target test instead. Recorded
  hole: no test observes a genuine mm frame diverted mid-loop in a
  real mode taking the deferred branch — a structural sim
  limitation, not untested code: every real `CMD_SET_MODE` funnels
  through `requestMode()`, and the deferral the hook tests prove is
  the branch every real mid-loop divert takes.
- **Evidence:** SIM + adversarial review only. FIELD TEST OWED:
  bench pair on matched versions (per the pairing rule); GUI
  MITM→ELM327 and GATEWAY→ELM327 switches with a bus witness
  confirming no forwarded/drained frames after the switch command.

### Docs (2026-10-23 — version-pairing rule; /log mixed-pairing fix dropped)

- README.md gains a **version pairing** rule: run the M2 and SuperB on
  matching versions from the same reflash kit; a mixed pair is not a
  supported configuration. Field find behind it (2026-10-23): a vA18
  SuperB's /log save carries the D9 link-level byte (2-byte
  CFG/PERSIST payloads), which a pre-vA18 M2 rejects (`rxLen != 2` →
  ST_BAD_ARG), so ignore-CD can be neither applied nor persisted in that
  pairing. A code fix (send the level byte only to a known-new M2) was
  drafted as a checkable edit list and **dropped by Marcus's decision**
  in favor of this documented rule; the edit list is preserved at
  `~/workspace/your_files/log-save-mixed-pairing-edit-list.md` marked
  DROPPED. Docs only — no code change, no version bump.

### Release (2026-10-22 — vA18.0: SuperB↔M2 link logging (D9))

- **Why.** The 2026-10-22 field night produced two symptoms the SD
  flight recorder could not discriminate: Torque painting a yellow
  (ECU-lost) icon for ~1 minute while the M2 answered every poll, and
  the SuperB web GUI reporting "M2 unreachable" while ELM traffic was
  healthy. The mm control channel — the SuperB's only path to the M2 —
  left **no trace at all** in the log: bad-checksum and bad-length
  frames were dropped silently, and nothing recorded what the SuperB
  asked for or what the M2 answered. D9 closes that gap. Approved by
  Marcus 2026-10-22 ("I say go") from the D9 edit list in
  `~/workspace/firmware-project-todo.md`; the GUI-selectable level and
  its default (Option 2) are his picks.
- **What is logged** (new `src/m2/linklog.{h,cpp}`, all lines tagged
  `[link]`, through the existing `dbg::` always-on SD mirror — no new
  log path, no format change):
  - *L1 Health only:* `[link] link up: first mm frame (<CMD>)`; quiet
    transition at 150 s without a valid frame (~5 missed SuperB
    voltage polls — the de-facto heartbeat, since the SuperB has no
    background status poll) as `[link] link quiet: no mm frame for
    150 s (last <CMD>)`, and recovery as `[link] link back after
    <N> s quiet`; a 10-minute summary (`[link] summary lvl=<n>
    frames=<n> status=<n> volt=<n> badXor=<n> badLen=<n> unknown=<n>
    events=<n> last=<CMD> idle=<n>s`); anomaly first-occurrence lines.
  - *L2 Events + health (shipping default):* L1 plus one line per
    dispatched command, `[link] mm <NAME> -> <ST>` — **except**
    `CMD_GET_VOLTAGE` (the ~30 s heartbeat would drown real events)
    and `CMD_LINK_EVENT` (L3). Anomaly lines rate-limited to 1/s per
    kind. Level changes log as `[link] level <a> -> <b> (<source>)`.
  - *L3 Full trace:* L2 plus `CMD_GET_VOLTAGE` lines, link-event
    lines (`[link] link event: BT connected` / `TCP disconnected`),
    and uncapped anomaly lines. For supervised troubleshooting.
  - Anomalies (previously silent drops in `mm_channel.cpp feedByte()`):
    `[link] anomaly: bad XOR frame dropped (count <n>)`, `bad LEN`,
    and `unknown cmd 0x<XX>` from the dispatch default case.
- **Instrumentation approach.** No dispatch restructure: `noteFrame()`
  at `dispatch()` entry, `noteReply()` inside `sendReply()` (verified
  single choke point — no callers outside `mm_channel.cpp`), the two
  `feedByte()` drop branches, and the default case. `linklog::tick()`
  is pumped from `ModeManager::loop()` and the ELM monitor loop.
- **GUI selection + persistence.** The /log page gains a level
  selector (same form as ignore-CD). It rides the existing rails:
  `CMD_SDLOG_CFG`/`CMD_SDLOG_PERSIST` write payloads grow an optional
  second byte `[ignoreCd, linkLevel]`; both fields are validated
  before either applies (bad level → `ST_BAD_ARG`, nothing changes).
  The CFG **read reply grows 6 → 7 bytes** (blob appends `linkLevel`)
  — the one wire change; old SuperBs gate on `rlen >= 6` and simply
  won't show the selector value, new SuperB against an old M2 shows
  "(M2 did not report a level — assumed 2)". Persistence is
  `Profile.reserved` bits 1–2 via a new `profiles::updateLinkLogLevel`
  RMW mirroring `updateSdIgnoreCd` (bit 0 behaviour untouched;
  `save()` now carries bits 1–2 from the live level so a profile save
  can't silently unset it; `deserialize()` never rejected reserved
  bits and still doesn't). Console: `linklog` (status counters),
  `linklog level <1|2|3>` (live + persist), `linklog summary`.
- **SuperB link-state forwarding.** New `CMD_LINK_EVENT = 0x3D`
  (both mm enums). A SuperB watcher (5 s gate beside `pwr::poll()`)
  reports Bluetooth and TCP:23 client transitions — reusing the same
  `SerialBT.hasClient()` / `tcpClients[i].connected()` counts the
  status page shows — plus the boot state, retried on the 5 s tick
  until the M2 acks it (ST_OK, ~2 min cap) so a SuperB that boots
  before the M2 still lands its baseline. The M2 counts these
  as link activity at every level and prints them at L3.
- **Evidence.** VERIFIED in sim: all 4 envs build; full gate green
  including 7 new tests in `sim/tests/test_linklog.py` (console
  default/set/bad-arg, GET_STATUS line at L2, broker corruption
  counted as badXor + anomaly line + recovery, L1 counts without
  dispatch lines, /log round-trip with out-of-range rejection, BT
  shim connect/disconnect forwarded, direct-mm bad-level writes
  rejected ST_BAD_ARG with nothing applied — validate-before-apply
  exercised through the real parser via the sim-only `mminject`
  console hook; the adversarial reviewer's one SHOULD-FIX, fixed
  pre-ship along with its boot-baseline retry nit). Quiet/summary cadence and the
  GET_VOLTAGE L3 gate are review-verified (too slow / too
  timing-fragile for the gate; the summary line itself is exercised
  via the console hook). INFERRED on hardware: everything — no flash
  yet. **FIELD TEST OWED:** flash vA18.0, flip levels in the GUI and
  confirm the SD lines per level, confirm ignore-CD still persists,
  confirm /log renders against the new 7-byte read reply, and confirm
  a Torque session still shows no behaviour change (reply bytes for
  every pre-existing command are unchanged except the CFG read).

### Release (2026-10-22 — vA17.0: RX-ID gate for promiscuous ISO-TP receive)

- **The fix.** `isotp::waitFrame()` now gates promiscuous endpoints
  (`rxAnyId == 0`) by CAN ID *before* ISO-TP parsing. Until now every
  frame on the bus was fed to the reassembly engine, so vehicle
  broadcasts churned the 4 reassembly slots (`MAX_REASM`) and inflated
  `[busstat] RX overflow` (field: 18,597 / 1,101 on vA6.0 logs, 4,969 on
  vA8.0 — roughly 9–22 false alarms/second) and a broadcast First Frame
  could make the firmware transmit an OVFLW Flow Control on `0x7DF` for
  traffic that was never addressed to it. Behavior change = major bump
  per the versioning scheme. Approved by Marcus 2026-10-22 as Option A
  of the RX-ID gating decision brief (edit list originally drafted
  2026-10-16), with the discovery amendment below.
- **The standard set** (`isResponseId()`, `src/m2/isotp.cpp`): 11-bit
  `(id & 0x7F8) == 0x7E8` → `0x7E8..0x7EF`, the legislated OBD-II
  response range — exactly a genuine ELM327's default receive filter;
  29-bit `(id & 0x1FFF00FF) == 0x18DA00F1` (`0x18DAxxF1`) or
  `(id & 0x1FFFFF00) == 0x18DAF100` (`0x18DAF1xx`), the ISO 15765
  tester-pair patterns (`F1` = tester address). Gate drops are counted
  via the existing `busstat::noteDropped()` — the `dropped` counter is
  already in the `pack()` wire format (8× LE32), so **no wire-format
  change**. With the broadcasts gated out, `rxOverflow` becomes a
  trustworthy signal again.
- **ATCRA replaces, not unions.** `isotp::Endpoint` gains
  `rxFilterId / rxFilterMask / rxFilterSet`; when an app has set
  ATCRA/ATCF/ATCM, `busfilter::idMatch()` against that filter replaces
  the standard set in the gate (genuine ELM327 semantics). `mode_elm`
  passes its existing ATCRA state through at the `obdCan()` and
  auto-detect-probe endpoint sites. The post-parse display filter in
  `obdCan()` is unchanged. Note: ATCM 0 (filter off) falls back to the
  standard set, not full promiscuity — raw visibility remains available
  via the monitor paths and the SD CAN tap (which sits below
  `waitFrame()` by design and keeps logging everything). Pre-existing
  state semantics inherited from the Phase 9 display filter (review
  F4): setting ATCM before any ATCRA arms the filter with ID 0, which
  passes nothing — the visible result was already NO DATA before this
  change, so it is not a regression, just newly transport-visible.
- **Discovery is exempt (approved amendment to the 2026-10-16 draft).**
  `discover::funcEndpoint()` sets the new `Endpoint.rxGateOff`:
  discovery's job is hearing ECUs whose response IDs are not known in
  advance, and gating the scan would make non-standard responders
  undiscoverable (universal-connectivity goal). Discovery is
  user-initiated and brief, so slot churn during a scan costs nothing.
- **STPX is exempt (adversarial-review fix F1).** The first cut passed
  ATCRA through at STPX's endpoint too, which gated its transmit FC
  wait — but STPX is user-addressed, physical-style transmission (the
  user names the exact TX ID; STCFCPA pairs govern its FC/response
  pairing), the same class as the exact-match endpoints. Gating it
  broke multi-frame STPX to ECUs answering FC outside the standard set
  (`FC RX TIMEOUT`). `stpxExec()` now sets `rxGateOff` as well, so STPX
  behaves exactly as pre-vA17.0. Single-frame STPX was never affected.
- **Untouched, by construction:** exact-match endpoints (`rxAnyId != 0`
  — UDS physical, PROG, harness) are never gated, so custom/OEM ID pairs
  behave exactly as before; `monitor()` (ATMA/ATMR/ATMT/STM), STPX raw
  RX, M2RET/MITM/GATEWAY/SLCAN, J1850, K-line and `drain()` are not on
  this path; the OVFLW FC logic itself is unchanged.
- **Sim support (test-only):** `vehicle gatejunk off|sf|ff` one-shot
  knob in `src/sim_shim/vehicle_ecu.cpp` — the ECU precedes its next
  mode-01 response, inside the same receive window, with a forged SF on
  `0x0C9` (`sf`) or six First Frames on six distinct non-response IDs
  (`ff`). Needed because `requestMulti()` drains the bus before
  transmitting, so console-injected traffic can never land mid-window.
- **Tests:** new `sim/tests/test_rx_id_gate.py` (9 tests: genuine 11-bit
  accept, forged-SF drop + drop counting, FF storm → dropped ≥ 6 /
  rxOverflow 0 / no FC transmitted, multi-frame VIN reassembly, 29-bit
  accept, ATCRA override replaces the set + ATCM 0 restore, ATMA still
  sees broadcasts, STPX multi-frame transmit, UDS physical + functional
  regression). Negative control (gate code stashed): the forged-SF and
  FF-storm tests fail pre-fix (forged frame displayed as a response;
  storm produced tx=7 / ovf=2) and pass with the gate. The discovery
  and STPX exemptions are not sim-testable (the sim ECU fleet answers
  only on standard-set IDs) and are pinned by review. Full sim gate
  green (see release evidence in the delivery note). Evidence label:
  VERIFIED in sim; **not yet car-verified** — field check after
  flashing: Bolt + Torque drive → `[busstat] RX overflow` near 0,
  `dropped` climbing instead, Torque connects with live PIDs, `0902`
  returns the VIN, ATMA still shows broadcasts.
- **Adversarial review (pre-delivery): PASS WITH FIXES**, all applied in
  the follow-up commit under this same version (vA17.0 was never
  shipped in between): F1 STPX FC-wait exemption (above); F2 test
  labels/coverage (test 4 relabeled to the receive loop it actually
  proves; STPX transmit + UDS functional tests added); F3 gate moved
  after the extended-format check in `waitFrame()` so cross-format
  frames are discarded uncounted, as before; F6 stale FC-wait comment
  clarified. F4/F5 recorded as accepted/pre-existing (ATCM-first state
  semantics; the `0x18DAxxF1` request-direction pattern, brief Q2).
- **Kit-build find (post-review, same version):** the first cut used
  in-class initializers for the new `Endpoint` fields, which made the
  struct a non-aggregate under env:m2's C++11 (Arduino SAM core) and
  broke the real-hardware build at the three brace-init sites in
  `mode_elm` — the sim envs are C++14+ and compiled it, so neither the
  sim gate nor the review could see it. Fixed with explicit
  constructors in `isotp.h` (defaults identical); all four envs
  (m2, superb, sim_m2, sim_superb) build and the gate tests pass.
  Standing lesson: a change is not build-verified until env:m2 and
  env:superb compile, not just the sim pair.

### Tooling (2026-10-21 — pin-255 CI gate; no version bump)

- `sim/ci.sh` now opens with a **pin-255 gate**, mirrored as a step in
  `.github/workflows/sim-ci.yml` (the two are the same gate, local + cloud;
  keep them in sync). The rule it enforces: every due_can `begin()` must
  pass **255** as the transceiver-enable pin. Why that value: due_can's
  constructors default the enable pin to Arduino 50/48, which on the M2 are
  J1850_PWM_VPW (50) and the 5V buck-boost control (48) — a default-pin
  begin would drive both during init and corrupt J1850/power state; 255
  makes due_can `init()` skip pin driving entirely (VERIFIED from due_can
  + variant sources; see the `mode_manager.cpp` header). Until now the
  invariant rested on convention alone.
- Mechanics: the gate greps every `begin()` call in the due_can trees
  (`src/m2`, `src/bringup`; the SuperB/ESP32 tree has no due_can and is
  out of scope). A call passes if it takes the `, 255)` form (any
  receiver, including `CANRaw*`) or is a known non-CAN receiver
  (Serial/SerialUSB/Serial1/Serial2/SPI/modeManager). Anything else
  **fails closed** — a new call site gets a human review instead of a
  silent pass. Full-line comments are excluded (they document the rule).
  Known lint limits, stated in the script: a `begin()` split across lines
  or inside a `/* */` block would evade the grep; diff review of new
  begin() sites remains the backstop.
- Evidence: VERIFIED — gate passes on the current tree (all 10 code call
  sites pass 255: mode_manager ×6, autodet, mode_m2ret `CANRaw&`,
  mode_slcan, vharness ×2, plus bringup ×2); negative controls in a
  scratch copy each fired correctly (one-arg `Can0.begin(baud)`,
  `Can1.begin(baud, 48)`, `can.begin(word, 50)`, pointer `bus->begin(baud)`,
  unreviewed receiver `Wire.begin()`), and safe controls passed
  (`bus->begin(baud, 255)`, a full-line comment, `Serial.begin(115200)`).
- Tooling only: no firmware source or behavior change, the built binary
  is identical, so **no version bump and no flash** — the gate only
  changes when CI fails. Origin: the one salvageable kernel of Hermes
  adversarial audit report #32 (its 1.1 pin-safety item, minus its
  severity/mechanism errors — see the 2026-10-20 triage in project
  memory). `pack-directory/` index regeneration stays a pack-time step,
  as designed at vA16.1.

### Release (2026-10-20 — vA16.1: searchable pack directory)

- New `pack-directory/` folder, shipped inside the pack so any agent (or
  human) handed the pack can find files instead of guessing paths:
  `DIRECTORY.md` (catalog grouped by area), `index.json` / `index.csv`
  (per file: area, kind, size, lines, sha256, purpose line extracted from
  the file's own first heading/comment — never a summary, blank when a
  file has no comment — defined symbols, `#include`/imports, tags),
  `search.py` / `search.sh` (search by name, content, symbol, tag, area,
  extension; exit 0/1/2 = match / no match / setup error), and
  `build_index.py` (regenerates the index; `--git` mode indexes tracked
  files only, so untracked working-tree logs/caches stay out).
- Coverage: every tracked file except the three generated index files
  themselves — a generated index cannot list its own hash, since writing
  it changes it. The tool scripts and the folder README are indexed (256
  files total). Per-file sha256 values are exact; the in-repo index
  leaves `pack_sha` blank by design (a commit cannot name its own SHA —
  the zip filename and `git log` carry the shipping commit).
- Non-functional change only: no firmware source or behavior change
  (`src/`, `lib/`, `sim/` untouched), hence a minor version bump.
  Evidence: VERIFIED — index file set and per-file hashes cross-checked
  against the tracked tree; search commands exercised from the repo root
  and from inside `pack-directory/`, against both the working tree and a
  cold unpack of the previous pack zip.
- Adversarial review (pre-commit): PASS WITH FIXES; all fixes applied in
  this same change. F1: symbol extraction hardened — comments stripped
  before extraction, the definition match is confined to the signature's
  own line, and keyword captures are rejected (call sites such as
  `memcpy(...)`, a control keyword after `default:`, and example code in
  doc comments were previously listed as defined symbols). F2: search
  error paths now honor the documented exit-code contract — a bad regex
  or a missing index exits 2 (setup error), never 1 ("no match"). Lows:
  generated-file exclusion also holds when `--out` is the pack root;
  the builder skips-and-warns on tracked files missing from disk instead
  of crashing; content search warns when indexed files are missing under
  the resolved root instead of silently skipping them; README wording
  on untracked files qualified to `--git` mode.

### Release (2026-10-20 — vA16.0: ATMR monitor-exit fix)

- E1 (`src/m2/mode_elm.cpp`, `monitor()` user-break path): breaking a
  monitor session (ATMA/ATMR/ATMT, STN STM/STMA/STMR/STMT — the path is
  shared) now DRAINS the rest of the interrupting line before replying
  `STOPPED`: queued bytes are consumed until CR/LF (cap 96), with a
  50 ms idle grace for bytes still in flight (INFERRED value). Drained
  bytes are discarded, never parsed; mm-channel bytes inside the
  drain keep their divert handling exactly as in the monitor loop.
  After the drain, `sawF1` is forced false and `linePos` is reset, so
  no monitor-era byte state leaks into the next line. Defect evidence:
  VERIFIED vs the B2 oracle trace (one monitor session corrupted five
  later exchanges — the interrupting line's tail parsed as a phantom
  command, shifting every reply). Behavior change, deliberate: typing
  `ATI<CR>` to break now yields just `STOPPED` (the ATI is swallowed;
  retype it) instead of `STOPPED` then a phantom `?`. The `lineBuf`/
  `linePos` declarations moved beside the other pump state they are
  shared with (declaration order only, no logic change).
- E2 (same file, `atCommand()` MR/MT branch): bare `ATMR`/`ATMT`
  (no `hh` byte) now answers `?`, matching genuine v1.5 (which
  requires the byte) and the STN side's existing STMR/STMT guard.
  Previously `strtol("")` silently entered a filter-0 monitor.
- Tests: `sim/tests/test_monitor_exit.py` (8 tests) — full-command
  break, single-byte no-CR break (no hang), ATMR break + bare forms,
  bounded paths untouched (ATRD NO DATA; counted STM auto-exit), STN
  monitor break, gapped-byte partial drain under broadcast load, and
  a module-wide pairing ledger (prompts seen == exchanges completed).
  Negative control (independently re-run at adversarial review):
  6/8 fail on the pre-fix firmware. The 2 passing are T2 (a lone
  break byte leaves no tail to desync — passes on both firmwares by
  design; it is the no-hang check) and T4b (counted STM, a
  never-broken bounded path). T4a fails pre-fix only through cascade
  bleed — T3's bare ATMR leaves a live filter-0 monitor running and
  the abandoned session eats T4a's ATRD bytes — which makes the
  control stronger than a clean-room check: the desync crosses
  session boundaries. (This sentence corrects the original entry's
  attribution; the 6/8 count was always right.)

### Release (2026-10-20 — vA15.1: adversarial review fixes)

- Two log-accuracy fixes from the adversarial review of the vA15.0
  batch (verdict PASS WITH FIXES; F3/F4 were INFO-only). No behavior
  change: (F1) the PROG enter line no longer claims MITM rules were
  auto-suspended (or a gateway suspended) when the suspended count
  is 0 — it now reports the count itself; (F2) a DLC-truncated
  consecutive frame in `isotp.cpp` now counts to `noteDropped`
  instead of `noteRxOverflow`, so malformed-frame drops are not
  misattributed to reassembly-slot exhaustion in busstat (the
  confusion class behind the 2026-10-16 RX-overflow flag).

### Added (2026-10-20 — D8 sim tests: diagnostic events, sim-only)

- `sdlog evdump` console hook (SIM_M2 stub only, D-F1): peeks the
  queued SD event lines oldest-first, non-consuming — the CAN ring
  already had `candump`; events now have the equivalent. Declared in
  `sdlog.h`, implemented in the `sdlog.cpp` stub, dispatched with the
  other `sdlog can*` hooks in `mode_manager.cpp`. Zero hardware change.
- `sim/tests/test_diag_events.py`: one test per D-group asserting the
  SD-bound lines via `evdump` with `debug off` (the always-on mirror
  is the property under test): D1 FC OVFLW reason, D2 TX + session
  adopt + raw-0x34 refusal, D3 not-armed refusal + arm + abort, D4
  poller start/stop, D5 rule added/full + exit summary, D6 STZZ
  unsupported, D7 MODE line regression pin.

### Release (2026-10-20 — vA15.0)

- Version bump for the batch below (single bump after D7, per D-F3):
  the D1–D7 diagnostic-event series (ISO-TP, UDS, PROG, OBD2, MITM,
  STN, mode-manager triggers now reach the SD log via `dbg::`) plus
  the phase2 ISO-TP DLC hardening (no payload reads beyond a frame's
  declared DLC; reserved Flow Status rejected). Sim gate 116/116 at
  the D7 commit; D8 sim tests for the event lines follow.

### Added (2026-10-20 — D7 diagnostic events: mode manager triggers)

- `src/m2/mode_manager.cpp`: the trigger behind each mode switch now
  reaches the SD log via `dbg::`: button short press (with target
  mode), button long press (-> ELM327), the short-press no-other-mode
  case, and the `requestMode` "not implemented yet" refusal — so the
  existing `MODE a -> b` line always has its cause visible just
  above it. `quiesceBuses()` deliberately unchanged (release events
  are already logged by their owners).

### Added (2026-10-20 — D6 diagnostic events: STN outcomes)

- `src/m2/mode_elm.cpp` (STN block only — mode_stn.cpp is a thin
  adapter and needs no edits): STN outcomes now reach the SD log via
  `dbg::`: the unsupported-command fallthrough in `stCommand`
  (covers STSL/STCS/STWCF/STDP/STDPN and any unknown ST command,
  logged with the command text); STPX on a non-CAN protocol; all 11
  STPX parameter-error sites (one scoped label: bad params); STPX
  transmit outcomes with the target ID (FC RX TIMEOUT / NO DATA —
  the underlying reason is logged at the source by D1); STCMM mode
  changes (the silent-ACK bus-behavior decision); and STM/STMA/
  STMR/STMT monitor sessions — start (filter/count) and end (frames
  seen; reason: count reached | user break | timeout), gated on
  STN mode so AT monitor sessions are untouched. Malformed-parameter
  rejections of the other supported ST commands (STCFCPA/STCAF/
  STCSEG/STCSTM/STCTOR) are not separately logged: the offending
  input line is already in the log via the `ELM<` line.

### Added (2026-10-20 — D5 diagnostic events: MITM mode)

- `src/m2/mode_mitm.cpp`: MITM lifecycle now reaches the SD log via
  `dbg::`: bridge-up line with bauds, direction, stealth, rule count;
  ONE cumulative stats summary at exit (forwarded / dropped /
  modified per direction, loop-suppressed, rate-limited, bus load)
  — the session's "why frames didn't arrive", emitted once, never
  per frame; rule add at the `addRule` choke point (covers console +
  mm paths) and the rule-table-full event; rule delete / clear at
  the console and mm sites; rule-table auto-suspend on PROG entry.

### Added (2026-10-20 — D4 diagnostic events: OBD2 mode)

- `src/m2/mode_obd2.cpp`: OBD2-mode transitions now reach the SD log
  via `dbg::` (state changes only — never per-poll success): poller
  start (interval, PID count, bus/baud) and poller stop with the
  reason at each caller (console stop, mode exit, bus/baud change,
  discover, mm reconfig, mm stop); protocol-lock mirror and bounded
  pre-lock detect baud-flip attempts; sweep response transitions
  (falling edge "no responses (was responding)", rising edge
  "responses resumed") tracked across the PID list; user-command
  NO DATA mirrors (dtc scan/clear, freeze frame, control, veh info);
  bus acquire with baud.

### Added (2026-10-20 — D3 diagnostic events: PROG mode)

- `src/m2/mode_prog.cpp`: PROG-mode reasons now reach the SD log via
  `dbg::` (previously USB-console-only): interlock refusals (not
  active / not armed / power not attested / addressing not
  configured), `txService` outcomes with service context (NO DATA
  with timeout, NEGATIVE with NRC + text, UNEXPECTED SID),
  `progNote` mirrored (captures every shared-engine abort incl. the
  30 s chunk watchdog), `abortTransfer` with reason + prior state,
  per-service results (session, seed level only — seed/key bytes are
  never logged, sendKey result, erase, download accept/reject with
  ECU max block, chunk rejected-not-in-state, `prog done` CRC32
  compare MATCH/MISMATCH, verify read-back CRC32 verdict + 0x23
  no-answer, ECU reset), mode enter/exit, and the arm / power
  attestation events.

### Fixed (2026-10-20 — phase2 ISO-TP DLC hardening, firmware)

- `src/m2/isotp.cpp`: CAN payload bytes are no longer read beyond a
  frame's declared DLC, and reserved Flow Status values are no longer
  treated as Continue-To-Send (rebased from the audited ChatGPT phase2
  patch onto the current tree):
  - `waitFrame` drops remote frames, frames longer than a classic-CAN
    payload, and frames too short to contain a PCI byte.
  - Both TX flow-control waits drop FCs shorter than PCI+BS+STmin and
    fail with FC_TIMEOUT on reserved FS (3–15) instead of falling
    through to CTS on attacker/broken-ECU-controlled BS/STmin.
  - `requestMulti` validates single frames (declared length must fit
    the DLC — also guards the P1 0x78 byte reads), first frames
    (length field + declared initial payload must fit the DLC), and
    consecutive frames (a truncated CF invalidates the stream instead
    of copying bytes beyond the DLC).
  - Sim coverage: the faultresp DLC/FS tests in
    `sim/tests/test_isotp_p2_faults.py` now assert rejection (NO DATA,
    no reassembled payload) for shortsf/shortff/shortcf/shortfc, assert
    reserved-FS rejection (badfc 5), and pin DLC=3 as the boundary-valid
    FC length. Rides the vA15.0 batch (single bump after D7, per D-F3).

### Added (2026-10-19 — A2-2 WAIT-FC knob + DLC/FS hardening tests, sim-only)
- `vehicle faultresp waitfc <0..3>`: on the next request-side multi-frame
  (FF → FC path in `startRxMulti`), the sim ECU emits N consecutive
  WAIT FCs then CTS. Exercises firmware A2-2 N_Bs restart and the
  3-WAIT cap (`isotp.cpp`). `waitfc 0` clears. One-shot; cleared by
  `faultresp off`. Docs: `docs/SIM.md`. Coverage:
  `sim/tests/test_isotp_a2.py::test_a2_wait_fc` and
  `sim/tests/test_isotp_p2_faults.py` (waitfc 2 success / waitfc 3 timeout).
- Extended-faultresp DLC/FS suite for the five frame-level cases:
  `shortsf`, `shortff`, `shortcf`, `shortfc`, `badfc` — each proves
  arm → request resolves (data or NO DATA) within timeout, follow-up
  command still works (no hang), and one-shot auto-disarm. Lands the
  tests deferred from the extended-faultresp drop.

### Added (2026-10-19 — D2 diagnostic events: UDS mode)
- `src/m2/mode_uds.cpp` now emits `dbg::` events (always mirrored to the
  SD log; previously this file had zero): `transact()` logs
  `[uds] TX`/`[uds] RX` hex at the choke point (console + mm + xfer +
  keepalive callers), `NO DATA (timeout <ms>)`, and negative responses
  with NRC code + text. 0x27 sendKey is redacted (2 header bytes only,
  key material never logged). A new `quiet` flag on `transact()` keeps
  the tester-present keepalive and the xfer-engine block steps
  success-silent (their failures still log) so the SD ring isn't
  churned. Also logged: transact refusals (mode not active / bus
  acquire failed), session changes with the adopted P2/P2* timing,
  session timeout + download watchdog mirrors, raw 0x34/0x36/0x37
  policy refusals (console + mm paths), confirm-gate ask/match for
  0x11/0x2E, `udsNote()` mirrored (single choke point for all xfer
  abort reasons), mode enter config snapshot + exit, and the
  console dl/ul/xferdone/discover not-active refusals. Additive only —
  no behavior change. Checkable list: Appendix D (D2 of D1–D8).

### Added (2026-10-19 — D1 diagnostic events: ISO-TP TX failure reasons)
- `src/m2/isotp.cpp`: every silent `txPayload()` failure return now emits a
  `dbg::` line (always mirrored to the SD log), so a "NO DATA" is
  distinguishable: bad payload length, SF/FF/CF `sendCan` failure,
  `FC_TIMEOUT` with the reason (`WAIT cap (3 consecutive)` incl. the
  per-block window, `FC OVFLW (FS=2)` incl. per-block, `N_Bs expired`
  incl. per-block FC), and TX-cancelled with the phase (FC wait / CF
  send / per-block FC wait). The RX-side reasons were already logged;
  `requestMulti()`'s generic `[isotp] TX cancelled` still fires on its
  path (the new phase-specific lines are adjacent, not duplicates).
  Additive only — no behavior change. Checkable list: Group 2 item 7 /
  Appendix D (D1 of D1–D8, draft approved by Marcus; single vA15.0 bump
  lands after D7).

### Added (2026-10-19 — P2-2 AE-aware responder, sim-only)
- `src/sim_shim/vehicle_ecu.cpp` now parses requests with a leading
  address-extension byte (EXTENDED / MIXED_11) and echoes the same AE on
  every response frame (SF, FF, CF, FC). Normal framing is unchanged and
  byte-identical when no AE is present. Docs: short section in
  `docs/SIM.md`. Coverage: `sim/tests/test_isotp_ae.py` (round-trip).

### Added (2026-10-19 — extended vehicle faultresp, sim-only)
- Single fault-injection dialect under `vehicle faultresp`:
  - Transfer-level: `off|wrongsn|stall` (next MF response only).
  - Frame-level: `shortsf|shortff|shortcf|shortfc <1..7>` (one-shot
    declared-DLC override; backing bytes intact).
  - `badfc <0..15>` (one-shot Flow Status override on the next FC we emit).
  `injectRaw` accepts a DLC argument. `shortdlc` spelling removed — use
  `shortcf 4`. Docs: `docs/SIM.md`. Coverage:
  `sim/tests/test_isotp_p2_faults.py` (wrongsn / stall / shortcf 4).
  DLC/FS hardening tests land with the firmware rebase.

### Added (2026-10-19 — P2-3 hostile MF response faults, sim-only)
- `vehicle faultresp off|wrongsn|stall|shortdlc` one-shot arm for the next
  multi-frame ECU response only (auto-disarms). Modes: skip SN 2 on CFs,
  stall after FF (ignore FC), short-DLC CFs (DLC=4). Trigger is the VIN
  multi-frame path (`22 F1 90`). `injectRaw` now accepts a DLC argument.
  Docs: short section in `docs/SIM.md`. Coverage:
  `sim/tests/test_isotp_p2_faults.py` (3 tests).

### Fixed (2026-10-19 — safety audit: CAN ID width validation, vA14.0)
- CAN identifiers are now range-checked against their frame format at every TX
  entry point. `t`/`r` SLCAN commands reject IDs > 0x7FF and `T`/`R` reject IDs
  > 0x1FFFFFFF (`mode_slcan.cpp::parseTx` — previously only hex *syntax* was
  validated, so `t8000` queued an 11-bit frame with ID 0x800). `txsched::add()`
  enforces the width at the shared scheduler boundary (`s.id > (s.ext ?
  0x1FFFFFFF : 0x7FF)`), and the binary mm-channel (`mmTxschedAddCb`) returns
  `ST_BAD_ARG` on the same condition; the `txsched add` console command rejects
  IDs > 0x1FFFFFFF with "Bad CAN ID (maximum 29-bit identifier)." Only input
  that was never valid is rejected — no pin, quiesce, flash, or security-policy
  changes. External safety-audit patch, verified against source before applying.
  Coverage: `sim/tests/smoke.py::test_f_slcan_id_bounds` (BEL on out-of-range
  IDs, `z` on max legal IDs over the :14023 bridge) and
  `test_g_txsched_rejects_out_of_range_can_id` (console rejection of
  `txsched add 0 20000000 1000`); MODE_NAMES extended with gateway/slcan/harness.

### Added (2026-10-19 — P1 0x78 emission knob, sim-only)
- Test-only RoutineControl RID `31 01 F0 <mode>` in
  `src/sim_shim/vehicle_ecu.cpp` so the firmware’s NRC 0x78
  (requestCorrectlyReceived_ResponsePending) hold-open / P2* path can be
  exercised without a slow real ECU. Modes:
  - 0x01: immediate `7F 31 78`, then `71 01 F0 01` after ~2000 ms
  - 0x02: two `7F 31 78`, then the positive
  - 0x03: `7F 31 78`, then final negative `7F 31 22`
  - 0x04: `7F 31 78`, then silence
  Deferred frames use a non-blocking thread + the normal `injectSf` path
  (real single frames, real RX path). Completely inert unless invoked;
  any other 0x31 remains NRC 0x11. Docs: short section in `docs/SIM.md`.
  Coverage: `sim/tests/test_isotp_p1_78.py` (skips cleanly until the
  knob is present; requires the vA13.0 0x78 hold-open in `isotp.cpp`).

### Fixed (2026-10-19 — P1: NRC 0x78 request lifecycle, vA13.0)
- `isotp::requestMulti()` now holds the request open when the ECU answers with
  NRC 0x78 (requestCorrectlyReceived_ResponsePending): the 0x78 is stashed, not
  reported as the final answer, and the collection deadline is extended by the
  P2* window (adopted from the 0x50 response since vA10.0; default 5000 ms).
  Each repeated 0x78 restarts P2* per ISO 14229-1, capped at 4 restarts
  (INFERRED bound) so a chattering ECU can't hold the path forever. Silence
  after the last 0x78 falls back to the previous behavior (the 0x78 is
  returned). The quiet-window early exit is suppressed while holding. This is
  the shared choke point for the UDS console (`transact`), ELM (`obdCan`), and
  OBD2 paths — one fix covers all three. Previously a slow ECU operation
  (routine, security) that sent 0x78 then answered seconds later had its real
  response dropped. Sim-ECU 0x78-emission knob requested in the sim thread
  (Grok's lane); tests pending that knob.

### Fixed (2026-10-19 — adversarial review fixes, vA12.0)
- P2* clamp overflowed the `uint16_t` field: values 65536..60000 ms passed
  the sanity clamp then wrapped on assignment (e.g. 70000 -> 4464). Now
  clamped to the field width (<= 60000). (Review should-fix 1.)
- ATRD timeout path emitted a doubled prompt (`NO DATA\r\r>\r>`):
  `reply()` already ends with `prompt()`; the extra call is removed.
  (Review should-fix 2.)
- The A2-4 sim test was vacuous (B1 fixture values equal the firmware
  defaults): it now pre-seeds different p2/p2star values and asserts the
  0x50 overwrites them. (Review should-fix 3.)
- Review nits: WAIT-cap comment now states the exact semantics (fails on
  the 3rd consecutive WAIT; cap is per FC-wait window); failed FC re-send
  counts `busstat::noteTxFail`; P2/P2* adoption notes its process-wide
  coupling; test `_cmd()` no longer takes a decorative timeout parameter.
- Honest labeling (review item 4): A2-2 (FC WAIT restarts N_Bs + the 3-WAIT
  cap) is verified by code inspection only — the sim ECU never emits WAIT
  FCs. Follow-up for the sim thread (Grok's lane): a WAIT-emission knob in
  `vehicle_ecu.cpp` plus a test (WAIT,WAIT,CTS -> completes; endless WAIT ->
  FC_TIMEOUT). No zip ships on A2-2's test coverage until that lands.

### Fixed (2026-10-19 — ELM/STN emulation, vA11.0, per Marcus: A3 approved selective)
- ATRV returned a hardcoded "12.4V" (`mode_elm.cpp`): now reads the real
  V_SENSE divider (Arduino 92 / PA6, 12-bit ADC, VIN = raw x 4.469 mV —
  same calibrated read as `mmGetVoltageCb()`, whose linkage was opened for
  reuse) and replies in genuine format (e.g. "12.6V"). Read-only change.
- Auto protocol detection never printed anything: now prints "SEARCHING..."
  like a genuine ELM327 when the ATSP0 probe runs.
- ATRD had two problems: a dead duplicate handler later in the dispatch
  that replied "?" with a contradictory comment (deleted), and
  `monitor(0, false, 1)` with no traffic spun until the user interrupted.
  `monitor()` gains an optional bounded-wait parameter; ATRD passes
  2000 ms (INFERRED) and answers "NO DATA" on timeout. ATMA/MR/MT/STN
  paths unchanged (default: no timeout).
- Deferred from A3 (not in this change): stored-only commands actually
  applying (ATKW/ATAR/ATPP/ATM — behavior apps may depend on); ATMR
  monitor-poisoning fix (needs its own checkable edit list).

### Fixed (2026-10-19 — ISO-TP correctness, vA10.0, per Marcus: A2 approved)
- RX sent Flow Control only once after the First Frame (`isotp.cpp`,
  `requestMulti()`): with our advertised `maxBlockSize > 0`, a compliant
  sender stalled after its first block waiting for another FC. Each
  reassembly slot now tracks CFs since the last FC and re-sends FC when a
  block completes with the stream incomplete (ISO 15765-2). `maxBlockSize
  == 0` behavior unchanged.
- FC(WAIT) did not restart N_Bs in the TX wait loops: a slow ECU could
  false-timeout. Each WAIT now restarts N_Bs (ISO 15765-2), with a cap of
  3 consecutive WAITs -> FC_TIMEOUT so a stuck sender cannot hold TX.
- TesterPresent keepalive sent `{0x3E, 0x00}` (mode_uds.cpp, mode_prog.cpp):
  subfunction 0x00 asks the ECU to reply to every keepalive. Now `0x80`
  (suppressPosRspMsgIndicationBit, ISO 14229-1).
- 0x10 positive response (0x50) parsed the session but ignored the P2/P2*
  server timing bytes: now adopted (sanity-clamped) into the ISO-TP
  default config, so RX windows follow ECU-negotiated timing.
- Deferred from A2 (not in this change): 0x14 arm-confirm — needs its own
  decision; 0x14 remains cap-gated ALLOW_DIAGNOSTIC_WRITE.

### Docs (2026-10-18 — ELM differential re-run vs Ircama upstream)
- `sim/oracle/elm_diff.py` re-run against Ircama/ELM327-emulator 4.0.0
  (upstream, verified; the 2026-10-15 run used the serignemor fork).
  Raw table: `sim/oracle/elm_diff_20261018_upstream.txt`; analysis
  appended to `docs/oracle-crosscheck.md`. Firmware under test: vA9.0
  (`0a607ff`). Result: the ATMR monitor-poisoning finding is NOT a fork
  artifact — upstream also answers `?` to ATMR, and our side's
  post-ATMR sequencing corruption reproduces on vA9.0. Upstream newly
  implements `0900` (mode-09 supported PIDs) vs the fork's `NO DATA`.
  Docs-only; no code changed.

### Fixed (2026-10-18 — bounded background SD mount retry, vA9.0, per Marcus)
- Field finding (Marcus, vA8.0): with ignore-CD on, inserting the SD
  card after a cardless boot produced no insert edge, so tick() never
  mounted — logging required a manual web-GUI "Start logging".
  Marcus also reported a card present at boot still not saving.
- Root causes (code-read): (1) ignore-CD masks the CD pin, so a late
  insert generates no edge; (2) the boot edge fires ~50 ms after
  power-on while the card may still be initializing — mount()'s 3x
  Init retry (~350 ms) can lose that race, and a failed mount was
  NEVER retried (the old comment's "retry by re-inserting the card"
  is wrong under ignore-CD: no edge is generated).
- Fix: tick() now retries mount() on a bounded backoff while
  unmounted — 30 s, 60 s, 120 s, 240 s, then every 8 min — until
  mounted. Cost accrues only while unmounted (one ~3 s worst-case
  Init block per gap). Files open via the existing 1/s open logic
  once mounted. Explicit `sdlog unmount` disarms the retry
  (auto-remounting a half-pulled card risks FAT corruption —
  preserves the documented unmount contract); insert/remove edges
  and manual start()/mount re-arm it. Mounting runs even when
  capturing is stopped (mounting is not logging — unchanged).
- Evidence: `pio run -e m2 -e superb -e sim_m2 -e sim_superb` SUCCESS,
  `sim/ci.sh` green. Mount path is hardware-only (no sim coverage);
  field verification pending (Marcus: boot with card in, confirm
  LOGnnnnn.LOG + CANnnnnn.CRD open without manual Start).

### Added (2026-10-18 — SD logging Phase 3: CAN frames to SD as CRTD, vA8.0, per Marcus)
- Vendored `collin80/due_can@2.1.6` into `lib/due_can/` (+
  `README-FORK.md`); fork change #1 = the CRTD tap hook, the fork's
  ONLY functional change (the SJW timing change stays a separate,
  unapproved change-plan item). `can_common` stays a registry dep.
  `platformio.ini`: `due_can` removed from `[env:m2]`/`[env:bringup]`
  `lib_deps`, added to `[env:sim_m2]` `lib_ignore` (vA4.0 pattern).
- Funnel tap: `CANRaw::get_rx_buff()` (RX) and both `sendFrame()`
  overloads (TX) call `sdlog::canTapNote(bus, isTx, frame, micros())`
  after `irqRelease()`; `m_busIdx` (1=CAN0, 2=CAN1 — 1-based, matching
  the documented CRTD bus map; see the review fix below) set in
  `CANRaw::init()` (all begin paths dispatch through it — `CANRaw`
  has no `begin()` of its own). SWCAN taps in `swcan.cpp`
  (`getFrame`/`sendFrame`, bus 3, after the filter gate). The tap
  does NO SD I/O — ring push only (~2 instructions when not
  capturing). `setGeneralCallback()` deliberately NOT used (it
  diverts frames from the RX ring — would break every mode's
  polling). The tap sees all bus traffic, including what the
  RX-ID gating draft would filter (gating filters above the funnel)
  — deliberate, so the log preserves diagnosable raw traffic.
- 32,760 B binary CAN ring (1638 x 20 B entries), overwrite-oldest
  with a `canDrops` counter (never silent). Formatting at DRAIN, not
  enqueue. CRTD lines `<sec>.<usec:06> <bus> <R/T><11/29> <ID> <bytes>`
  (bus 1=CAN0, 2=CAN1, 3=SWCAN); CBC header comment on every file
  open (bus map + "timestamps = seconds since boot" + RX=funnel
  time / TX=queue time). Timestamps are `micros()` extended to 64
  bit with epoch-accumulate on 32-bit wrap.
- Files `CANnnnnn.CRD` (8.3 — FatFs `_USE_LFN` is 0; the header notes
  the file IS CRTD text, rename to `.crtd` on the PC for SavvyCAN),
  numbered one past the highest existing per mount, 10 MB rotation.
  keep-N=10 pruning (100 MB cap) on every new file open, for
  `CAN*.CRD` AND `LOG*.LOG` (new; Phase 2 did no
  deletion); `canPruned` counter. Drain <=4 KB or ~5 ms per tick,
  LOG drained before CRD; `f_sync` every 1 s or every 256 KB
  written. `sdlog stop()`/`start()` gate LOG and CRD together.
  Mid-file CAN write/sync failure halts under the existing halt rule
  (both files closed).
- `sdlog status` gains `SD CAN: frames/dropped/pruned/files/bytes`,
  `SD CAN file:`, `SD CAN pending:` (same labels in sim).
- Sim: same ring + counters + CRTD formatter as a RAM file model,
  plus SIM_M2-only console test hooks (`sdlog cannote/candump/
  candrain/canfiles/canopen/canrotsize/canflood`); the sim shim's
  `due_can.h` does NOT call the tap (hook placement verified by
  review). New `sim/tests/test_sdlog_can.py` (6 tests: counters,
  bad-arg rejection, CRTD line format + CBC header, overwrite-oldest
  + drop counting at 2000>1638, drain/rotation/keep-10 pruning,
  stop/start gating).
- Item-7 audit: no new `tick()` pump needed. The ELM monitor (the
  only truly unbounded `for(;;)`) already pumps `sdlog::tick()`
  (vA5.0); M2RET/MITM/GATEWAY loops are bounded per-pass and return
  to `ModeManager::loop()`, which pumps centrally; blocking
  transacts stay deliberately unpumped (ring absorbs).
- `VERSION` vA7.0 -> vA8.0 (functional change -> major bump, per the
  versioning scheme).
- Docs: `docs/SDLOG_PHASE3_NOTES.md` (design deltas vs the research
  memo, evidence labels; bench results PENDING — no bench available;
  adversarial review + bench are the parent's follow-up, not this
  commit). NOTE: the memo's item 10 named `docs/PHASE3_NOTES.md`,
  but that file already documents the original roadmap Phase 3
  (UDS/diagnostics mode) — overwriting it would destroy history, so
  the notes live under the SDLOG_ prefix instead.
- Evidence: `pio run -e m2 -e superb -e sim_m2 -e sim_superb`
  SUCCESS (4/4 envs), `sim/ci.sh` green including the 6 new tests.
  Adversarial review + bench verification (§6 of the memo) are
  PENDING — handled after this commit, not in it.

### Fixed (2026-10-18 — adversarial review of vA8.0 Phase 3, same release line)
- BLOCKER: CRTD bus column was off-by-one — the hardware emitted
  0/1/2 while every doc, the CBC header, and the sim tests say
  1=CAN0, 2=CAN1, 3=SWCAN (the sim `cannote` hook takes 1..3 from
  the user, which masked it). Producers now emit the documented
  1-based map: `m_busIdx = (m_pCan == CAN0) ? 1 : 2`, SWCAN taps
  pass bus 3; comments + `README-FORK.md` updated. No test changes
  needed. VERIFIED against the review report's file:line evidence.
- 64-bit timestamp extension silently corrupted across idle gaps:
  the entry-chained `WrapExt` ("at most one wrap between
  consecutive entries") is false after a silent gap spanning >=2
  wraps (>~143 min zero traffic). Replaced by the live-clock-driven
  `WrapClock`: `tick()` samples `micros()` every pass so the epoch
  can never miss a wrap; entries are placed against the current
  epoch (pulled back one wrap only if they'd land >2^31 us in the
  future). Residual limit is fundamental to 32-bit stamps (an entry
  older than one full wrap period still in the ring is ambiguous —
  unreachable in practice).
- "No card ≈ 2 instructions" overclaim: the tap gates on the
  *capturing* switch, not card presence — cardless with capturing
  on, frames queue as flight-recorder pre-roll (drained on card
  insert) and `canDrops` climbs. Documented in `sdlog.h`,
  `README-FORK.md`, `SDLOG_PHASE3_NOTES.md`; `sdlog status` drops
  with "SD CAN file: none" are pre-roll churn, not SD-stall loss.
- NITs: RTR bit now stored in entry flags bit 2 (rendered as
  0-length data lines; CBC header notes the CRTD limitation);
  `canFiles()`/`canBytes()` comments corrected to boot-cumulative;
  RAM §3 restated with measured numbers (58,732 B static, ~39.6 KB
  free); `canTestDrain` rotation loop gets a break-guard against
  the 32-file RAM model cap; rotation flush-failure behavior
  consciously kept as the Phase 2 pattern (count, continue —
  halting would lose the rotation); item-7 "bounded" claim carries
  the uncapped-`Serial.available()` caveat; "pre-any-filter"
  reworded (hardware mailbox filters sit below the tap).
- CBC header buffer `kCbcHdrLen` 512 -> 768 B (the added RTR note
  line pushed the header past 512; clamped before, complete now).

### Added (2026-10-16 — ATSH J1850/K-line headers on the /elm page, vA7.0, per Marcus)
- ELM `ATSH` J1850/K-line header bytes exposed on the SuperB `/elm`
  page (vA7.0): two form fields, J1850 header + K-line header, 6 hex
  digits each. Empty, missing, or malformed (not exactly 6 hex
  digits — no `0x` prefix, no embedded spaces, no short forms) ->
  "Bad value", nothing changed. Surrounding whitespace is trimmed
  (same as the other hex fields on the page). The console `ATSH`
  command is unchanged.
- `CMD_ELM_CFG` blob grows by 6 bytes: get 24 -> 30 bytes, set 23 ->
  29 bytes. Get layout appends `[24..26] hdr1850`, `[27..29]
  hdrKline` after the existing `[23] activeProto`. Set layout puts
  the headers at `[23..25] hdr1850`, `[26..28] hdrKline` — one lower
  than get, because set carries no activeProto byte. `mm_channel`
  read reply becomes 32 bytes, write expects rxLen 30 (both still
  inside the 48-byte payload cap). SuperB `fetchElmCfg()` now
  requires rlen >= 32.
- `elm::cfgSet` validate-then-apply preserved: header bytes need no
  range check (any byte value valid) and are copied only after every
  other field validates, so a bad set payload changes nothing.
  `mode_manager` no-owner fallback now zeroes all 30 get bytes
  (was 24 — the new 6 would otherwise have leaked stale stack into
  the reply).
- Header semantics UNCHANGED: the K-line header resets to the
  per-protocol default on the next successful K-line `busActivate`
  (9141 -> 68 6A F1, KWP -> C1 33 F1; a failed K-line activation
  returns before the overwrite, and CAN/J1850 activations never
  touch it), the J1850 header persists across activations, and
  `ATZ`/`begin()` resets both to 68 6A F1. The `/elm` page
  states these rules under the new fields, including the trap they
  imply: set the K-line header only while the K-line bus is already
  active (after an OBD command on it), and do not set protocol +
  K-line header in the same submit — the next successful K-line
  activation wipes the header you just set. (A sticky-header
  semantic change was considered and NOT made — it would change
  documented behavior.)
- Sim: new `sim/tests/test_elm_atsh.py` (4 tests: power-on defaults
  686AF1/686AF1; set round-trip 112233/AABBCC via the real mm
  channel; malformed/short/0x/embedded-space/missing headers for
  EACH field rejected with nothing changed, plus surrounding-
  whitespace trim + lowercase acceptance pinned; cross-path oracle
  — `ATSH` via BT/AT under ATSP2 lands in the J1850 field only,
  under ATSP3 in the K-line field only, so a J1850<->K-line swap
  in the blob code cannot cancel out undetected). The
  `busActivate` K-line reset itself is verified by code inspection
  (`busActivate` overwrites `hdrKline` on successful K-line
  activation, not unconditionally), not sim-pinned — the Bolt is
  CAN-only, so no K-line/J1850 bus exists to field-verify it
  against either.
- `VERSION` vA6.0 -> vA7.0 (functional change -> major bump, per the
  versioning scheme). NOTE: the pre-build plan labeled this vA6.0,
  but vA6.0 was already taken by the SD ignore-CD change
  (field-verified) — reusing it would have collided, so ATSH is
  vA7.0.
- Evidence: `pio run -e m2 -e superb -e sim_m2 -e sim_superb`
  SUCCESS (4/4 envs), sim gate 78 passed (74 prior + 4 new,
  including the cross-path oracle). Adversarial review: round 1
  FAIL (2 blockers: K-line wipe trap undocumented, blob-only test
  blind to a swap) — both fixed; round 2 FAIL (doc/evidence nits
  only: stale gate count, unqualified "next activation", ATZ
  coverage understated) — all fixed, gate re-run after the fixes.
  Field checks pending (vA7.0 flash session): open `/elm`, confirm
  both headers show 686AF1; set J1850 112233 + K-line AABBCC,
  Apply, reload shows the new values; set a malformed header,
  confirm "Bad value" and values unchanged; `ATSH 112233` via BT
  under a J1850 protocol still sets the J1850 header (unchanged
  path). K-line/J1850 bus behavior cannot be field-verified on the
  Bolt (CAN-only).

### Added (2026-10-16 — SD ignore-CD setting + mount retry + /log page, vA6.0, per Marcus)
- `sdlog` "ignore CD" setting (vA6.0): when on, the wrapper AND the
  vendored driver never consult the SD_SW detect pin — `cardPresent()`
  returns true without touching pinMode, and
  `sd_mmc_set_ignore_cd(true)` makes `sd_mmc_select_slot()` skip its
  `digitalRead(CD)` check on every file op. The CD define is NOT
  removed — ignore is a runtime setting, so boards with a working
  switch keep detection (default off). Persisted in
  `Profile.reserved` bit 0 (no struct size change, no profile version
  bump; old profiles with reserved=0 mean off). Applied at boot in
  `profiles::init()` (ONLY the flag — full `profile load()` is never
  called at boot, so stored CAN bauds / filters / gateway / txPerm
  are never silently applied) and on explicit `profile load`.
  Persisted via `CMD_SDLOG_PERSIST` (below), NOT via `profile save`.
  Console: `sdlog ignore-cd [on|off]` (query / set, live only —
  use the web `/log` toggle to persist). `sdlog status` prints
  `SD ignore CD: on/off`. Tradeoff, documented in `sdlog.h`: with
  ignore-CD on, card removal is NOT detected via the pin — a pulled
  card is caught only by a write/sync failure → halt. Swap cards
  only idle / powered off.
- `sdlog::mount()` retries `SD.Init()` up to 3x with ~100 ms gaps
  instead of aborting on the first failure (each Init() call still
  counts as one attempt / one failure in `status`). Worst case the
  3x retry can stall the main loop ~12s (each Init up to ~3s
  UNUSABLE delay + ~1s overhead) — e.g. ignore-CD on with no card.
  The stall is bounded: one mount() per boot / insert edge / explicit
  `sdlog mount` / `start`, never every tick, never in the background.
- New `CMD_SDLOG_CFG = 0x3B` (next free after 0x3A): READ `[]` ->
  `[status, ignoreCd, cardPresent, mounted, capturing]`; WRITE
  `[ignoreCd 0/1]` -> `[status]` (`ST_BAD_ARG` otherwise). WRITE
  sets the live flag only — it does NOT persist.
  `CMD_LOG_CTL` (0x30) now also drives the SD log (op 0=start,
  1=stop; op 2=clear stays logrec-only) — the logrec semantics are
  unchanged, sdlog calls run alongside.
- New `CMD_SDLOG_PERSIST = 0x3C`: req `[ignoreCd 0/1]` -> `[status]`.
  Read-modify-write ONLY `Profile.reserved` bit 0 via
  `profiles::updateSdIgnoreCd()` — preserves every other stored
  field, so it cannot clobber a stored vehicle profile the way a
  `profile save` (live capture) would after a reboot. If no stored
  profile exists it creates one named `default` with fixed defaults.
  (Adversarial-review fix: the original `/log` toggle called
  `CMD_PROFILE_SAVE`, which would have overwritten a stored "Bolt"
  profile with post-reboot defaults.)
- New SuperB web GUI `/log` page (+ `/log_set` POST, nav `Log` link):
  SD status (card / mounted / logging), checkbox "Ignore SD
  card-detect (broken switch)", Start/Stop logging buttons. View is
  open to any web role; toggle + Start/Stop require OPERATOR. On
  toggle, the page sends `CMD_SDLOG_CFG` (live) + `CMD_SDLOG_PERSIST`
  (stored) so the setting survives reboot for car use with no web
  GUI. After Start/Stop the page re-reads `CMD_SDLOG_CFG` and shows
  the true SD state (mounted / file / capturing) instead of just
  "ok" — an accepted Start can still fail its SD open.
- Sim: stub implements `ignoreCd()` / `setIgnoreCd()` (RAM flag;
  `cardPresent()` mirrors the flag); new `sim/tests/test_sdlog_v6.py`
  (4 tests: default off, set/query/status, bad-arg keeps flag, mount
  still fails gracefully with ignore-CD on). The mount retry loop,
  the driver CD skip, the boot-apply in `profiles::init()`, and the
  `CMD_SDLOG_PERSIST` read-modify-write are hardware-only (sim
  flashstore is a stub: save always false, load always 0; no SD
  hardware on host) — verified by code inspection + field checks,
  not sim-pinned, and NOT faked in sim.
- `VERSION` vA5.0 -> vA6.0 (functional change -> major bump, per the
  versioning scheme).
- Evidence: field-proven need — Marcus's M2 has a broken SD_SW switch
  (pin 36 stuck HIGH in all scenarios; stock + vA5.0 firmware both
  failed every file op with FatFs error 3). A CD-bypass M2RET build
  proved removing the CD check fixes file ops (CANBUS7.TXT MARK,
  59 MB car ride log, Micro Center 32GB SDHC, MBR + FAT32) — that
  CD-removal fix is field-VERIFIED. SD.Init flakiness is also
  field-observed (sometimes `UNUSABLE` at boot, succeeds on a
  MANUAL power-cycle retry). The automatic 3x mount retry is
  INFERRED to fix the same flakiness — pending field verification,
  NOT field-verified. Field checks pending (vA6.0 flash session):
  toggle on via `/log`, reboot, `sdlog status` shows
  `SD ignore CD: on` + `SD card: present`, `sdlog test` succeeds,
  insert -> auto-mount + new `LOGnnnnn.LOG` (one past highest
  existing), pull card -> read `.log`
  on PC, toggle off via `/log` restores pin detection; verify the
  stored "Bolt" profile (CAN bauds / filters / gateway) is
  unchanged after a `/log` toggle; verify a failed SD open still
  reports its true state on `/log_set` Start.

### Added (2026-10-15 — SD logging Phase 2: system/debug .log, vA5.0, per Marcus)
- `sdlog` Phase 2: the actual log writer. Plain-text `.log` events,
  one file per mount/session (`LOGnnnnn.LOG`, number = one past the
  highest existing LOG file, scanned once per mount and cached),
  10 MB rotation (close + open next number), sync after every 32 lines
  or 1 s (attempts rate-limited to 1/s). Lines are
  `[millis] <msg>\n`, boot-relative (no RTC); over-long lines end with
  `...\n`, never a silent mid-value cut. The `SD log opened ...`
  header is written directly as the first line of each file.
- `sdlog::event()` / `start()` / `stop()` / `tick()` / counters
  (`eventsQueued/Dropped/Written`, `bytesWritten`, `syncs`,
  `openStreak`, `pending`). Capturing is ON by default (always-on
  while powered); `stop()` sticks off until `start()` or reboot.
  No card = dormant (events queue in a bounded 32x256 ring,
  overwrite-oldest, drops counted, never silent).
- `tick()` (called from `ModeManager::loop()` + the ELM monitor loop,
  which never returns): insert/remove edges with 50 ms SD_SW
  debounce, mount-on-insert (exactly one `SD.Init()` per insert;
  failed mounts NOT retried in the background), open with 1 s
  backoff + give-up after 5 consecutive failures (a full card must
  not starve CAN RX with a root scan + failed open per tick), drain
  bounded by 32 lines AND ~5 ms, close on removal (no futile flush
  to a gone card). Mid-file write/sync failure HALTS logging (close
  file, drop mounted, queue a halt event) — the present pin cannot
  distinguish a card swap from continuous presence if tick missed
  the absent window, so the halt limits further writes after the
  first failure (it cannot prevent a first misdirected write).
  Swap cards with the device idle or powered off.
- `debug.h` mirror: EVERY `dbg::` line is also queued to SD,
  INDEPENDENT of the USB `debug on/off` flag (in the car there is no
  USB console — gating the mirror on `debug on` would leave the
  flight recorder empty exactly when it matters). One global
  fragment buffer (`debug.cpp`), so SD matches USB exactly.
  `hexBytes()` prints the full dump to USB (unchanged bytes) and a
  capped + marked line to SD. Ten vestigial `if (dbg::enabled)`
  guards at call sites (K-line init/KB bytes/RX, rail power, txsched
  slot-fire, ELM KLINE RX) removed — they were suppressing the
  mirror for the hardest-to-diagnose protocol family.
- `mode_manager.cpp`: `sdlog start|stop` console commands, MODE
  switch / reacquire events, boot event. Bus-off / error-warning
  transitions already emitted `dbg::` lines from `busstat`, so they
  land in the SD log via the mirror with no new code.
- Sim: stub implements the same API as a RAM recorder (same status
  labels); new `sim/tests/test_sdlog_phase2.py` (5 tests: status
  shape + boot event, dbg mirror, stop gate / start re-enable,
  no-card failures, MODE event).
- `VERSION` vA4.0 -> vA5.0 (functional change -> major bump, per the
  versioning scheme).
- Evidence: all 4 envs build, sim gate 70 passed (65 + 5 new). M2
  flash 47.0% -> 48.0%, RAM 19.5% -> 21.7% (8KB ring + 256B
  mirror buffer). Adversarial review: THREE rounds before delivery —
  round 1 FAIL (LOG-scan FileInfo init + open-retry starvation
  blockers), round 2 FAIL (10 `dbg::enabled` guards suppressing the
  mirror), round 3 FAIL on one comment-only overstatement, fixed.
  Also fixed on re-read (reviewer missed it): log lines had no `\n`
  terminator. Field checks pending (Phase 1 + Phase 2 in one flash
  session, per Marcus): `sdlog status` flips with card in/out,
  `sdlog test` succeeds, insert -> auto-mount + `LOG00001.LOG`,
  mode switch -> line in log, pull card -> read `.log` on PC,
  second session -> `LOG00002.LOG`, pull mid-logging, reinsert,
  `sdlog stop`/`start`, `sdlog unmount` needs manual remount.
  Rotation at 10 MB is not quickly field-testable; it shares
  `openLogFile()` with session open (reviewed). Full-card backoff /
  halt path: check `status` shows open failures and CAN still works.

### Added (2026-10-15 — SD logging Phase 1: driver + smoke test, vA4.0, per Marcus)
- Vendored fork of `M2_SD_HSMCI` 0.0.1 (MIT) in `lib/M2_SD_HSMCI/` — the
  SAM3X HSMCI SD driver + FatFs. No registry package provides it. Fork
  README records source, license, known upstream behaviors, and the one
  fork fix: `SD_MMC_0_CD_GPIO` 64 -> 36 (`SD_HSMCI.h` M2 branch) — the
  bundle read card-detect from SWC_M0, not SD_SW, so mount failed
  whenever SWCAN left SLEEP (adversarial-review blocker, fixed before
  delivery).
- New `src/m2/sdlog.*` wrapper — the ONLY firmware code touching the
  driver. Phase 1: card-detect (SD_SW = Arduino 36, inserted = LOW),
  mount (gated on card present, never called with no card), unmount,
  `smokeTest()` (writes `SDTEST.TXT`, verifies Length > 0), `status()`
  + never-silent counters. No logging yet, no boot-time init.
- Console: `sdlog status|mount|unmount|test`. Sim builds get a stub
  (no SD hardware); `lib_ignore = M2_SD_HSMCI` in `[env:sim_m2]`.
- `VERSION` vA3.0 -> vA4.0 (functional change -> major bump, per the
  versioning scheme).
- Evidence: all 4 envs build, sim gate 65 passed. M2 flash 43.6% ->
  47.0% (FatFs + HSMCI cost ~18KB, within the 30–60KB estimate).
  Hardware smoke test pending: flash + `sdlog test` with a card.

### Removed (2026-10-15 — SPIFFS log sink retired, vA3.0, per Marcus)
- Removed the SuperB-only Phase 12 SPIFFS log sink: the `p12::` sink
  namespace (`SPIFFS.begin`, `sinkTick`, ping-pong `/logs/log_*.bin`),
  the `/logs` + `/log_dl` + `/p12_logsink` routes, the Phase 12 page
  "Session logging" section, the nav `Logs` link, and the orphaned sim
  SPIFFS shim (`src/sim_shim_esp/SPIFFS.h`). This also closes the F-07
  open log-download surface for logs (`/logs`, `/log_dl` had no role
  check). The 192 KB SPIFFS partition is left dormant — no format, no
  partition-table change.
- Why now: the logger was inert — zero call sites for
  `logrec::record()`, so nothing ever fed records into the M2 ring and
  retirement loses no working logging. Waiting for SD Phase 4 would
  have kept the footgun + open surface indefinitely.
- Kept: M2 `logrec` RAM ring + `log` commands + `CMD_LOG_POLL` /
  `CMD_LOG_CTL` (RAM-only, the future SD feed); NVS settings;
  `profile save` (allowed class, see below).
- New standing rule in `docs/FLASH_WRITE_POLICY.md`: no continuous,
  high-frequency, or unbounded writes to internal flash — logs go to
  SD only. Permitted internal-flash writes are rare, explicit,
  user-initiated settings (`profile save`, NVS settings) and firmware
  updates. Gate comments added at `flashstore.h` and the SuperB NVS
  section. Retirement note appended to `docs/PHASE12_NOTES.md`.
- `VERSION` vA2.0 -> vA3.0 (functional change -> major bump, per the
  versioning scheme).
- Evidence: all 4 envs build, 58 passed, 1 skipped (sim gate). Post-flash checks:
  `/logs`, `/log_dl`, `/p12_logsink` return 404; `SPIFFS` grep clean
  except history; `profile save` + NVS settings still work.

### Chore (2026-10-15)
- `.gitignore`: ignore `elm.log` — ELM327-emulator writes it to the cwd
  on every `elm_diff.py` run; keep it from being committed by accident.

### Fixed (2026-10-15 — docs, no firmware change, no version bump)
- `docs/bolt-ev/BOLT_EV_TEST.md` §UDS: `Target 0x7E4 (BECM)` → `Target
  0x7E4 (HPC2)`. 0x7E4 is HPC2, not "BECM" — the module named BECM is
  at 0x7E7 (ECU scan 2026-10-10; OEM DB v1.5.0 files the same
  correction). One stale label; the rest of the doc already said HPC2.
  Docs-only: no firmware binary change, nothing to reflash.

### Added (2026-10-15 — sim B2: oracle cross-checks, test-side only)
- `sim/tests/test_oracle_udsoncan.py` — udsoncan + can-isotp (the ISO-TP
  stack udsoncan wraps) encode/decode vs our fixed vectors: VIN FF/CF
  byte-identical, BS=1 FC flow, 32-bit FF escape format, wrong-SN error,
  UDS codec (22 F1 90 / VIN / NRC / 0x50+P2 with P2* scaling pinned).
  Skipped unless the packages are installed; CI installs them.
- `sim/oracle/elm_diff.py` — differential ELM327 test: same 68-command
  AT/OBD set against our ELM mode (BT shim) and ELM327-emulator (TCP).
  Raw output `sim/oracle/elm_diff_20261015.txt` (39 SAME / 29 DIFF on the
  recorded run; ATMR cascade makes the count run-dependent).
- `docs/oracle-crosscheck.md` — findings note: isotp-c + iso14229
  read-only cross-checks (no code import), ELM differential analysis.

### Fixed (2026-10-15 — sim B2: P2* scaling, caught by the oracle)
- 0x50 P2* fixture bytes `0x1388` → `0x01F4`. P2* is **10 ms units**
  per ISO 14229-1 (confirmed by iso14229 `* 10U` and udsoncan
  `(b * 10) / 1000`): the B1 bytes decoded to 50 s, not 5000 ms. P2 is
  1 ms units (0x0032 = 50 ms, unchanged). Tests + docs updated.

### Added (2026-10-15 — sim B1: close sim ECU gaps)
- Sim-only (`src/sim_shim/vehicle_ecu.{cpp,h}`, tests, docs — no `src/m2` /
  `src/superb` changes).
- **Request-side MF reassembly:** `onTx` accepts FF → sends FC (BS=0,
  STmin=0) → reassembles CFs → dispatches to `handleUds`. 32-bit FF escape
  supported (FF length 0 → 32-bit length, bytes 2–5). One outstanding MF
  request per bus; new FF/SF on a bus aborts that bus's reception. No
  wall-clock receive timeout. RX buffer 256 B; oversize FF → FC Overflow
  (FS=2), no dispatch.
- **STmin pacing on TX:** `emitCfBlock` sleeps between CFs per the FC's
  STmin (0x00–0x7F ms, 0xF1–0xF9 = 100–900 µs, reserved → 0). Replaces the
  earlier "STmin treated as 0" behavior.
- **0x27 real unlock flow:** varying seed (deterministic LCG), key =
  seed ^ 0xA5A5A5A5 (TEST-ONLY fixture formula, NOT an OEM algorithm),
  NRC 0x36 lockout after 3 bad keys; a successful 0x10 session change
  resets attempts + lockout + unlock. Levels other than 1/2 → NRC 0x12.
- **0x10:** 0x50 response now carries P2/P2* FIXTURE bytes (P2 = 50 ms,
  P2* = 5000 ms).
- Tests: MF receive / escape / overflow / wrong-SN / STmin pacing in
  `sim/tests/test_vehicle_mf.py`; 0x27 flow + 0x10 P2/P2* in
  `sim/tests/test_vehicle_uds.py` (new raw `can tx`/`can rx` fixture).

### Added (2026-10-15 — sim slice 1: multi-ECU + fire-and-forget broadcasts)
- Sim-only (`src/sim_shim/vehicle_ecu.{cpp,h}`, tests, docs — no `src/m2` /
  `src/superb` changes).
- **Multi-ECU (hardcoded):** two scripted ECUs with distinct response IDs.
  - ECU0 (default functional responder): phys 7E0 / 18DA10F1 → resp 7E8 /
    18DAF110 (prior single-ECU behavior preserved).
  - ECU1: phys 7E1 / 18DA11F1 → resp 7E9 / 18DAF111.
  - Functional 7DF / 18DB33F1 → ECU0 only (multi-response parked).
- **Broadcasts (Can0 only, default OFF):** fire-and-forget frames for Bolt-
  shaped IDs 0x0C9 (ign+RPM), 0x3E9 (speed), 0x1A1 (throttle), 0x1F5 (PRNDL).
  Payloads INFERRED. Advanced only by console `vehicle broadcast tick`
  (deterministic — not wall-clock). Continuous ON would break exact-count
  assertions in `test_vehicle_mf.py` (BS=1 len==1, BS=2 len==2).
- Console: `vehicle broadcast on|off|status|tick`.
- Tests: `sim/tests/test_vehicle_multi.py` (ECU0/ECU1 physical, functional
  single-responder, 29-bit ECU1, broadcast off/on/off, MF exact-count safety).
- Scope: prove multi-ECU + broadcast mechanism; no config file, no second
  vehicle personality, no SWCAN ECU, no request-side multi-frame yet.
- **Review fixes applied at merge (assistant, 2026-10-15):** the drop as
  delivered did not build (link error) and failed 11/48 gate tests; all fixed
  here, gate re-verified green before merge.
  - `tickBroadcasts`: `extern CANRaw Can0` inside the anonymous namespace
    declared the wrong symbol — use global `::Can0`.
  - `can tx`: restored `busp->begin(500000)` auto-begin (removal made TX
    timing-dependent: `ERR sendFrame (bus not begun?)`) and the 0x1FFFFFFF
    ID cap.
  - Broadcast payloads made coherent + decodable per BOLT_EV_TEST.md §4
    (parked-idle set: 0x0C9 ign ON + 750 rpm, 0x3E9 0 mph, 0x1A1 0%,
    0x1F5 Park); tests pin the decoded values.
  - Restored `coolantByte` clamping, `vehicle show` ramp lines, PID 0x00 /
    0x20 derivation comments.
  - `vehicle set` / `ramp`: `%li` (strtol base 0 — 0x-hex works again) +
    trailing-garbage rejection; tests pin both.
  - FC now gated to the transfer's owning ECU (physical requests: same
    request ID only; functional keeps the loose rule); test pins
    cross-ECU FC rejection.

### Added (2026-10-14 — status LEDs, vA2.0, per Marcus)
- New `src/m2/leds.h` / `src/m2/leds.cpp`: heartbeat + activity + fault LEDs
  (Marcus's chosen scheme, 2026-10-14). DS6 green 1 Hz heartbeat (firmware
  alive); DS3/4/5 yellow activity blips for CAN0/CAN1/SWCAN (~50 ms on any
  TX/RX counter change); DS2 red fault (lights on a new bus-off /
  error-warning transition, self-clears 2 s after the last one). All pins
  active-LOW; DS7 RGB left free (its blue channel shares TC2_CH6 with
  J1850 RX). Reads `busstat` counters only — no driver touched, so every
  mode gets LEDs.
- Wired into `ModeManager::begin()` / `loop()`.
- `VERSION` vA1.0 -> vA2.0 (functional change -> major bump, per the
  versioning scheme).
- Evidence: all 4 envs build, 26/26 sim pass. The sim cannot observe
  physical pins — field verification = watch the LEDs on the M2.
- Review follow-ups: `leds::reseed()` after `busstat::resetAll()` (a stats
  reset no longer flashes the fault LED as a spurious transition);
  `begin()` writes HIGH before `pinMode(OUTPUT)` so no LED blips at boot.

### Fixed (2026-10-12 — sim vehicle ECU multi-frame Flow Control + PID mask,
### merged from Grok's drop; supersedes 589c668; re-applied onto vA2.0 line)
- Sim-only (`src/sim_shim/vehicle_ecu.cpp`, no `src/m2`/`src/superb` changes):
  `continueMultiOnFc` honors ISO 15765-2 Block Size — BS=0 sends all remaining
  CFs, BS=N sends at most N then waits for the next FC. FS=Wait/Overflow
  aborts the transfer cleanly (no further CFs). STmin is parsed and stored
  but treated as 0 (no wall-clock inter-CF delay in the host sim —
  documented). Flow Control accepted on 11-bit 7E0/7DF and 29-bit
  18DA10F1/18DB33F1 (was 11-bit only, stalling 29-bit transfers after FF).
- Mode 01 PID 0x00 mask corrected to `08 3A 80 11` (was `08 3A 80 00`, which
  left implemented PIDs 1C/2F undiscoverable): claims 05,0B-0F,11,1C plus the
  0x20 next-range pointer; new PID 0x20 response `00 02 00 00` advertises the
  implemented 0x2F. Mask now exactly matches the implemented PID set.
- Sim console: `can tx <0|1> <idHex> <dataHex>` (sendFrame → vehicle_ecu),
  `can rx <0|1>` (drain/print RX queue, 32 frames max per call),
  `can inject <0|1> <idHex> <dataHex>` (RX queue only, for MITM/tests).
- Sim bus model: removed the automatic Can0↔Can1 cross-bridge on `sendFrame`
  (it re-injected MITM forwards onto the peer controller); dual buses are
  independent, peer traffic uses `can inject` / vehicle_ecu. `extern CANRaw
  Can0/Can1` now declared in `due_can.h`.
- Bee TCP `Serial.write` spins bounded (drop tail after 50 EAGAIN retries) so
  MITMLOG cannot stall the firmware loop when the SuperB reader lags
  (`src/sim_shim/sim_support.cpp`, sim-only policy).
- Evidence: VERIFIED in sim pytest — new `sim/tests/test_vehicle_mf.py`
  (BS=0 send-all, BS=1 one-CF-per-FC, BS=2 one block, FS=1/2 abort incl.
  stays-dead, 29-bit FC continuation), `sim/tests/test_mitm.py` (drop/log/
  default-pass rules), `sim/tests/test_obd2_poller.py` (OBD2 CSV via SuperB
  `/api/obd2`); existing VIN multiframe test still passes through the real
  M2 ISO-TP client (BS=0 path).
- Known gaps (unchanged, still open): stale `g_mf` if a new SF arrives
  mid-transfer (startMulti overwrites it — a reset, not a hang); STmin has
  no wall-clock enforcement in the host sim.

### Added (2026-10-14 — firmware versioning vA1.0, per Marcus)
- Human version label `vA1.2` format (v + series letter + major.minor):
  series = lineage (A = post-rollback line from 9405769; bump the letter on
  any future baseline reset), major = functional changes, minor =
  non-functional iterations. One version per change, bumped in the same
  commit as the change.
- `VERSION` file at repo root (single source of truth, currently `vA1.0`);
  `scripts/git_sha.py` now also injects `-D FW_VERSION="<ver>"` ("unknown"
  fallback) for all envs, alongside `FW_GIT_SHA`.
- The version is reported ALONGSIDE the SHA everywhere it appears: M2 USB
  boot banner (`build vA1.0 (<sha>)`), ELM327 `ATI` (version line, then SHA
  line — both after the standard `ELM327 v1.5` first line), console `status`
  (`Version:` + `Build:` lines), SuperB `/api/status` (`version` field), and
  the web GUI footer. Version = human label; SHA = exact identity.
- Zip naming becomes `<name>-vA1.0-<sha>.zip`.

### Added (2026-10-14 — ELM settings page, per Marcus)
- SuperB web GUI `/elm` page (nav: ELM) restoring the ELM settings page that
  was removed when the default mode changed: protocol (ATSP), echo/linefeeds/
  headers/spaces, ATST timeout, ATAT adaptive timing, CAN framing (ATAL, ATCAF,
  ATCFC, ATSH TX-header override, ATCRA/CF/CM RX filter+mask), and K-line
  (ATKW, ATIIA init address, ATIB baud). Read-only display of the resolved
  protocol. POSTs to `/elm_set` (OPERATOR role).
- New mm control-channel command `CMD_ELM_CFG` (0x3A): WRITE takes a 23-byte
  config payload, READ returns a 24-byte blob plus the resolved protocol.
  `elm::cfgSet()` validates every field before applying anything (no partial
  application); a protocol change releases the bus, mirroring ATSP semantics.
  Non-destructive — no arm/confirm needed.
- Note: a connected app sends its own AT init on every connect and overrides
  these values; the page sets live values for manual use, and ATZ still
  resets to power-on defaults (genuine ELM327 behavior).

### Added (2026-10-14 — build identity stamp, re-applied per Marcus)
- Re-applied commit `3b78d06` from the archived stack
  (`archive/pre-reset-20261014`) onto the `9405769` baseline — the first
  one-at-a-time change under the flash-then-test rule.
- `scripts/git_sha.py` (new PlatformIO `pre:` extra_script, wired into all
  four firmware envs): injects the short git SHA as `-D FW_GIT_SHA="<sha>"`
  (`"unknown"` fallback when git is unavailable; the build never fails for
  this). Motivation: twice on 2026-10-11 Marcus lost track of what build was
  actually on the M2 — the device can now answer "what build is this?".
- M2 USB boot banner (`ModeManager::begin()`) prints `build <sha>`.
- M2 ELM327 `ATI` reply prints the SHA on its own line AFTER the standard
  `ELM327 v1.5` response — app version parsers read only the first line, so
  this is display-safe.
- SuperB `/api/status` gains a `git_sha` field (compile-time string-literal
  concatenation — no runtime cost, a few bytes of flash).
- SuperB web GUI footer (`pageFoot()`, all pages) shows `build <sha>`.
- 2026-10-14 follow-up (per Marcus): the banner prints once at boot, so a
  monitor opened later never shows it — `status` now also prints
  `Build: <sha>`, making the version queryable on demand.
- Flash cost: M2 +tens of bytes; SuperB +a few bytes.

### Fixed (2026-10-14 — CRITICAL flash geometry, re-applied per Marcus)
- Re-applied commit `9beea04` from the archived stack
  (`archive/pre-reset-20261014`) onto the `9405769` baseline + build stamp —
  the second one-at-a-time change under the flash-then-test rule.
- `src/m2/flashstore.h` / `src/m2/flashstore.cpp`: the SAM3X8E has
  256-byte flash pages (CMSIS `IFLASH1_PAGE_SIZE`), not 512. The old code
  computed EFC page numbers 510/511 for the profile slots — targeting
  0x000DFE00/0x000DFF00 instead of 0x000FFC00/0x000FFE00. An EFC erase to
  the wrong page is potentially destructive. **Do not use `profile save`
  on any older build.**
- Fix: separated `PHYS_PAGE_BYTES = 256` from `SLOT_BYTES = 512`; each
  slot is now programmed as two physical pages with correct FARG values
  (1020/1021, 1022/1023). Added compile-time `static_assert` geometry
  guards. On-flash format unchanged.
- Adversarial review fixes (carried over): `pageBuf` is now `alignas(4)`
  (32-bit EFC latch writes from a `uint8_t` array are UB without it); new
  `scripts/check_flash_slots.py` fails the build if the firmware grows
  into the profile region.
- Evidence: EFC sequence is build-verified only — needs hardware validation
  of save/load on a real M2 before trusting profile persistence.
- 2026-10-14 review follow-up: fixed stale comments in `flashstore.h`
  (still cited the old buggy EFC pages 510/511 and "510 KB"); now documents
  pages 1020–1023 and the 511 KiB firmware ceiling enforced by the guard.


### Fixed (2026-10-10 — ELM327 genuine-behavior deviations, found by differential probe)
- `reply()` now terminates text replies `\r\r>` like a genuine ELM327 (was
  `\r>`); ATZ prints `\rELM327 v1.5\r` so its framing is also `\r\r>`.
  Strict parsers (Car Scanner) are the likely victim of the old form —
  prime suspect for its ECU connection failure.
- Multi-ECU response buffer in `obdCan()`: `resps[4]` -> `[8]`. The Bolt EV
  has five modules answering functional requests; the 5th response was
  dropped, hiding one ECU's PIDs from app sensor scans.
- ATDPN now answers `A0` when protocol is AUTO and nothing has connected
  yet (was `0`); matches genuine ELM327 behavior in app init sequences.
- New probe harness `sim/tests/elm_probe.py` drives Torque's and Car
  Scanner's init sequences through the BT-shim -> SuperB -> Bee -> M2 path.
  (`src/m2/mode_elm.cpp`)
- Evidence: 5/5 sim smoke tests pass via the probe. In-vehicle Car Scanner
  connect still needs a `debug on` in-car log to confirm. Speed gap vs the
  clone is partly architectural (phone -> BT -> SuperB -> Bee 115200 ->
  M2 -> CAN round trip), not all of it fixable in firmware.

### Added (2026-10-10 — pre-commit gate made clone-safe)
- Tracked hook copy `scripts/hooks/pre-commit` + installer
  `scripts/install-git-hooks.sh` (re-run after a fresh clone; the previous
  `.git/hooks/pre-commit` is now a symlink to the tracked copy, verified
  byte-identical). Fresh clones no longer lose the sim gate silently.

### Changed (2026-10-10 — raw UDS 0x34/0x36/0x37 policy, Marcus's decision)
- Raw 0x34/0x36/0x37 (RequestDownload/TransferData/RequestTransferExit)
  are now refused on both raw paths: the USB console (`uds 34 ...` in
  `uds::sendRaw`) and the web GUI raw send (`uds::mmTx` via mm-channel).
  Flashing goes only through the confirm+CRC download engine (`uds dl` /
  `uds ul` / `uds xferdone`), which keeps its capability-gate +
  confirm-gate + CRC-verified finalize. The web `/uds_send` page explains
  the refusal and points at the console engine. Rationale: a mistyped raw
  0x34 (wrong address/length) could start a destructive write with no
  second chance; the engine is the single reviewed flashing road.
  Re-opening the raw path later is a small, deliberate code change.
  (`src/m2/mode_uds.cpp`, `src/superb/main.cpp`)
- F-07 log-access policy decided: LEAVE OPEN — SuperB `/logs` and
  `/log_dl` keep no role check for now, explicitly accepting the
  trusted-network (WPA2 passphrase) boundary. Rationale: field-operation
  focus, no added friction while testing; revisit later. No code change.

### Added (2026-10-10 — sim CI gate; Grok-built, independently reviewed)
- GitHub Actions workflow `.github/workflows/sim-ci.yml`: on push to
  `main`/`master` and on PRs, installs PlatformIO + pytest on
  `ubuntu-latest`, builds `sim_m2` + `sim_superb`, runs the full pytest
  suite (`python -m pytest sim/tests/ -v --tb=short`).
- Local mirror `sim/ci.sh` — same gate, no cloud: `./sim/ci.sh` from the
  project root (needs `pio` and `pytest` on PATH).
- `pytest.ini` at the repo root: collects `smoke.py` alongside
  `test_*.py` under `sim/tests/` (smoke was previously skipped by
  default test-file naming); `testpaths = sim/tests`.
- Docs: `docs/SIM.md` CI-gate section; Roadmap CI bullet closed.
- Local pre-commit hook (`.git/hooks/pre-commit`, untracked) now
  delegates to `sim/ci.sh` — one gate definition, used both locally and
  in CI.
- Scope: CI/docs only — no `src/m2/`, `src/superb/`, or `src/sim_shim/`
  changes. Evidence: 22 passed on this VM via the new gate command.
- Review notes: workflow pins official actions to major versions
  (`actions/checkout@v4`, `actions/setup-python@v5`); pip packages are
  unpinned (standard practice, minor reproducibility caveat — CI ran
  green today). The workflow is inert until the repo is pushed to
  GitHub; the local gate works now.

### Added (2026-10-10 — sim Step 3: Bee-link fault injection; Grok-built,
independently reviewed)
- `sim/broker.py` gains a fault-control console on `127.0.0.1:14003` (text,
  one command per line; localhost-only, no auth): `none | status | drop
  A|B|both <0-100> | corrupt A|B|both <0-100> | dropn A|B <n> | help`.
- Faults apply per recv *chunk* on the named source side before forward —
  `drop A 100` kills A→B (M2→SuperB). Default policy is transparent so the
  existing smoke tests stay green.
- Tests: `sim/tests/test_bee_fault.py` (5 cases): full `drop both 100`
  drives SuperB `/api/status` to `m2_ok:false`; `none` recovers
  `m2_ok:true` without restarting either sim; `dropn` and `corrupt` paths
  exercised with recovery. Full suite: 22 passed.
- Scope: Python broker + tests + docs only — no `src/m2/`, `src/superb/`,
  or `src/sim_shim/` changes. Docs: `docs/SIM.md` fault-injection
  section; port 14003 added to the ports table.
- Evidence: drop→`m2_ok:false` and `none`-recovery **VERIFIED** in pytest;
  proves host byte-pipe loss/recovery only — does NOT model silicon UART
  framing or electrical noise.
- Review notes: direction is source-side (consistent between the handler
  and the docstring); `dropn` is per-side only (`both` rejected with a
  usage error, which is fine). Fault granularity is chunk- (recv buffer-)
  sized, timing-dependent — coarse by design, documented in the broker
  docstring.

### Fixed (2026-10-10 — ChatGPT same-day hardware-interface audit, applied on Marcus's approval)
- Finding 1 (Major): the auto-detect CAN listen sweep (`autodet::canListen`)
  never asserted the TJA1051 silent-mode pin — the only listen-only path in
  violation of our own INV-SILENT invariant (F-2; ELM and M2RET paths
  comply). `silentpins::enter(0)` now runs before `Can0.begin()` and
  `silentpins::exit(0)` after `disable()` on every exit path, so even the
  brief normal-mode window between `begin()` and `setListenOnlyMode(true)`
  cannot ACK (`src/m2/autodet.cpp`).
- Finding 2 (Major): `swcan::acquire()` left the MCP2515 in `MODE_NORMAL`
  (where `Init()` leaves it) through the TH8056 wake and 50 ms settle before
  applying listen-only — the "passive" SWCAN stage could ACK live-bus
  frames. `applyListenOnly()` now runs immediately after the Init/health
  check, while the TH8056 is still asleep (same ordering `recover()` already
  used; no-op for non-passive callers). The `swcanListen` comment that
  falsely claimed the controller "never participates in the live bus in
  normal mode" is corrected (`src/m2/swcan.cpp`, `src/m2/autodet.cpp`).
- Finding 3 (Minor): SWCAN shutdown never slept the MCP2515 — only the
  TH8056 GPIOs — violating the card's quiesce rule. `swcan::release()` now
  aborts queued TX (CANCTRL ABAT, W-5 pattern) and requests
  `MODE_SLEEP` under the SPI arbiter when the controller was acquired, and
  `m2ret::swcanSleep()` routes through `release()` so the mode-change
  quiesce path complies too. Pure-GPIO fallback preserved when the MCP2515
  was never initialized. Note: up to ~100 ms TH8056 settle on mode switch,
  only when SWCAN was actually acquired (`src/m2/swcan.cpp`,
  `src/m2/mode_m2ret.cpp`, `src/m2/mode_manager.cpp`).
- Auditor question 1 resolved (card bug, not firmware): the auditor hardware
  card listed CAN pins as 62/63/68/69; the knowledge pack (VERIFIED from
  schematic + variant files) gives CANRX0=69/CANTX0=70/CANRX1=72/CANTX1=73
  with silent pins 71/74. The Bolt vehicle run (Torque over Can0)
  VEHICLE-VALIDATES 69/70; CAN1's 72/73 remain VERIFIED from schematic +
  variant, not vehicle-tested. Card row corrected
  (`auditor-brief/AUDITOR_HARDWARE_CARD.md`).
- Still open (unchanged): F-07 log-access policy (`/logs`, `/log_dl` have
  no role check) and the raw `0x34/0x36/0x37` console path — both are
  Marcus's policy calls, not decided.

### Fixed (2026-10-10 — adversarial review of the same-day audit batch)
- Reviewer-found regression in this batch's Finding-1 fix: `canListen()`
  unconditionally drove the S pin LOW on exit, clearing transceiver silence
  owned by another mode (M2RET's silent monitor holds pin 71 HIGH across the
  quiesce → auto-detect → reacquire round trip, and `enterM2RET()` re-begins
  the controller in normal mode without restoring listen-only from its
  flag). `silent_pins.h` now tracks ownership (`held()`); `canListen()`
  only exits what it raised (`src/m2/silent_pins.h`, `src/m2/autodet.cpp`).
- Removed dead `swcan::sleepGpio()` (zero callers since `swcanSleep()` was
  rerouted through `release()`) and its stale comments (`src/m2/swcan.cpp`,
  `src/m2/swcan.h`, `src/m2/mode_manager.cpp`).
- Known wart, not fixed (out of scope): `quiesceBuses()` still doesn't
  establish S-pin state when leaving a mode, so a HIGH S pin can ride into
  the next mode.

### Fixed (2026-10-10 — 2026-10-09 firmware audit findings F-02/F-03 + hardening
fixes, applied on Marcus's approval)
- F-02 (Major): DBC physical-value scaling was wrong by a factor of 1000 —
  `dbcsig::decode()` divided milli-units back down to plain physical units,
  destroying fractional precision. `phys1000` is now true milli-units per
  the `SignalVal` contract, with int32 saturation on narrowing
  (`src/m2/dbcsig.cpp`).
- F-03 (Moderate): five CAN IDs occur in more than one embedded DBC and
  `decode()` silently took the first table entry, decoding shadowed
  vehicles' frames under the wrong layout. `scripts/dbc_extract.py` now
  emits a per-message DBC index (`dbc_gen.h` regenerated with the new
  `Msg.dbc` field); `dbcsig::selectDbc(idx)` / `selectedDbc()` scope ID
  lookup to one DBC (`-1` = legacy first-match default); new console
  command `dbc select <idx|name|all>` (`src/m2/mode_manager.cpp`).
- O-1: the ISO-TP reassembly table (`Reasm r[MAX_REASM]`, ~1 KB) lived on
  the stack in `isotp::requestMulti()` — moved to function-static storage
  with an explicit reset each call (single-threaded by firmware contract:
  console paths only) (`src/m2/isotp.cpp`).
- W-2: the K-line tester-present keep-alive ran through `sendOnly()`'s
  200 ms transceiver-echo wait from a `txsched` callback, stalling the main
  loop every period. New `testerPresentFire()` is fire-and-forget
  (0x3E is response-suppressed by definition); echo verification stays in
  `sendOnly()`/`transact()` for real traffic (`src/m2/kline.cpp`).
- W-4: J1850 PWM arbitration now concedes on a stuck bus — if the bus stays
  active past `onUs + tolerance` with no release, the frame reports
  ARB_LOST instead of spinning on the sanity bound (`src/m2/j1850.cpp`).
- W-5: SWCAN `poll()` now clears stale MCP2515 error flags and aborts
  queued TX (CANCTRL ABAT bit, set directly — the vendored MCP2515 lib
  exposes no Abort API) before re-requesting NORMAL, so a bus-off caused
  by a flooding `txsched` slot can't resume transmitting the stale queue
  on recovery (`src/m2/swcan.cpp`).
- C-1: J1850 TX no longer masks interrupts for the whole frame (~34 ms
  blackout that starved CAN RX ISRs and the Bee UART ring). Each
  drive+spin pair is now masked individually (`vpwDriveSpin`/
  `pwmDriveSpin`); arbitration polls run unmasked. Worst-case continuous
  blackout is one driven section (VPW SOF 200 us) (`src/m2/j1850.cpp`).
- Grok audit: `Can0/Can1.begin()` return values are now honored — M2RET
  `applyCanBusConfig()` and `mmSetCanBaud()` only set the begun/applied
  flags on success; a failed begin leaves the bus disabled instead of
  claiming it live (`src/m2/mode_m2ret.cpp`, `src/m2/mode_manager.cpp`).
- Defensive: `mm_channel` logPoll reply clamps `nRec` to the documented
  <=1 contract before framing the reply (`src/m2/mm_channel.cpp`).
- Still open (unchanged): F-07 log-access policy (`/logs`, `/log_dl` have
  no role check) and the raw `0x34/0x36/0x37` console path — both are
  Marcus's policy calls, not decided.

### Added (2026-10-10)
- Bolt EV test-support package (`docs/bolt-ev/`): `BOLT_EV_TEST.md`
  per-mode test plan for the 2023 Chevy Bolt EV (PROG excluded; safety
  boundaries: no contactor commands, no TX while driving),
  `ATTRIBUTION.md`, and vendored `bolt17.json`/`bolt19.json` PID data
  from iternio/ev-obd-pids (Apache 2.0).

### Added (2026-10-10 — sim Step 2: scripted vehicle ECU, ELM + UDS;
Grok-built, independently reviewed)
- Host-native scripted vehicle ECU under `src/sim_shim/` only — no
  `src/m2/` or `src/superb/` changes; production firmwares still compile
  unmodified against the shims.
- `vehicle_ecu.*`: OBD Mode 01 PID responses (00/05/0B/0C/0D/0F/11/1C/2F)
  and UDS services 0x10 / 0x22 / 0x3E / 0x19 / 0x27 (plus NRC 0x11
  default). Multi-frame ISO-TP for DID 0xF190 (VIN). Payload **values**
  are **INFERRED** static constants; request/response **paths** are
  **VERIFIED** in sim via pytest.
- Bus model change (`due_can.h`, `SimCAN_globals.cpp`): same-controller
  TX→RX loopback removed (it poisoned ISO-TP RX with the tester's own
  request); CAN0↔CAN1 cross-bridged on `sendFrame` (models the HARNESS
  loopback wire); `vehicle_ecu::onTx()` called on every `sendFrame`.
- Tests: `sim/tests/test_vehicle_elm.py` (3 cases),
  `sim/tests/test_vehicle_uds.py` (5 cases) — full suite with smoke:
  13 passed. Docs: `docs/SIM.md` Step 2 section.
- Review notes: 0x27 seed (`DEADBEEF`) lives sim-side only — the M2
  firmware's 0x27 stub policy is unchanged. (The 0100 mask over-claim
  noted at Step 2 was fixed by the Option 1 increment below.)
  Multi-frame continuation ignores FC block-size /
  STmin (blasts all CFs at once) — acceptable for a scripted ECU,
  documented in the header.

### Added (2026-10-10 — sim Option 1: vehicle set / ramp; Grok-built,
independently reviewed)
- `vehicle set|ramp|show` on the M2 sim console: mutable rpm / speed /
  coolant (°C) / throttle (%) with OBD Mode 01 encodings applied on read
  (rpm×4, coolant+40, throttle%→0..255, all clamped); `vehicle ramp <sig>
  <from> <to> <steps>` advances one step per PID read (steps+1 samples,
  holds at `to`). Purpose is encoding-boundary sweeps, not a car model.
- Intercept lives in `src/sim_shim` (`Arduino.h` line buffer +
  `sim_support.cpp` `stdioFlushLine()`, `#ifdef SIM_M2`): lines starting
  with `vehicle` are consumed before the firmware console parser, so
  `src/m2` is untouched. Non-vehicle lines are forwarded unchanged
  (`\r` stripped, `\n` terminated); the firmware has no `vehicle`
  command, so nothing is shadowed.
- The 0100 support mask now claims exactly the implemented 01-20 PIDs
  (05/0B/0C/0D/0F/11); PIDs 1C/2F stay implemented but undiscoverable via
  0100, which is correct per ISO 15031 (they belong to higher groups).
- Tests: `sim/tests/test_vehicle_set.py` (4 cases: rpm 0/8000 encoding,
  coolant 99/100 boundary, speed ramp 0→30, `vehicle show`); full suite
  with smoke: 17 passed. Docs: `docs/SIM.md` Option 1 section.
- Reviewer cleanup: removed dead intermediate assignments in the 0100
  mask builder (final values were correct; comments now derive the bits).
  Cosmetic note: `vehicle set` echoes the unclamped input value in its
  `OK` reply while `vehicle show` reports the clamped value.

### Fixed (2026-10-09 — ChatGPT audit Section 03, applied on Marcus's approval)
- F-03-01 (HIGH): the UDS/PROG transfer engine now enforces the declared
  image length end to end — `xfer::State.declaredLen`, `open()` takes the
  length and rejects zero, `feedChunk()` rejects overrun chunks mid-stream,
  `finish()` requires `bytesRx == declaredLen`; both 0x34 callers updated.
- F-03-02 (HIGH): the SuperB web UDS sender (`udsSendRaw()`) transmitted
  `1+nParams` bytes for a `2+nParams` buffer, so the M2 rejected every
  request and the whole web UDS path was dead; corrected to `2+nParams`.
- F-03-03 (HIGH): `uds::mmTx` copied an unbounded ISO-TP response into
  `rdata[64]` (stack overwrite when the ISO-TP cap exceeded 64). `respCap`
  is now carried through the `udsTx` op signature (`mm_channel.h/.cpp`,
  `mode_manager.cpp`, `mode_uds.h/.cpp`) with a clamp before the copy —
  same pattern as the `mmcTransact` `outCap` fix.
- New invariants proven with an 8-case host harness against the real
  `xfer.cpp`: zero-open rejected, overrun → abort, short finish refused,
  exact-length stream + valid CRC accepted. All envs build clean, zero new
  warnings.
- Open decision (unchanged): the raw console path can send UDS programming
  services `0x34/0x36/0x37` directly with `ALLOW_FLASH_PROGRAMMING`,
  bypassing the managed transfer engine. Recommendation is to refuse and
  force the managed path (fail-closed); a legitimate power-user case for
  keeping raw access was noted. Marcus's call — not decided.

## [2026-10-09] — Post-roadmap audit triage (ChatGPT audits)

ChatGPT's firmware audit reports (in `~/workspace/user/files/`) triaged
against the code and the original opendbc DBCs. All fixes build-verified
(all envs clean, zero new warnings); consolidated zip refreshed.

### Fixed
- Bee-link S2: `pumpBeeRx()` now stops one byte short of `PIPE_CHUNK` so the
  diverter's 2-byte `F1 7E` replay always fits the pipe.
- Bee-link S3: `handleReply()` now requires the exact reply opcode
  (`cmd|0x80`) instead of accepting any reply.
- Bee-link S4: `mm::encode()` total length corrected to `5+payloadLen`
  (was undercounting by one; latent — zero production callers).
- UDS-XFER-001 (MAJOR, order-dependent): the shared transfer engine's CRC32
  table was initialized only by PROG `begin()`, so a UDS download on a fresh
  boot (PROG never entered) verified against a zero-filled table. Fixed
  structurally: `xfer::crc32feed()` now lazily calls the idempotent
  `crcInit()`; verified with the IEEE known-answer vector (`0xCBF43926`)
  against the real `xfer.cpp` with no explicit init.
- DBC extractor byte-order inversion (MAJOR, build tooling): ChatGPT's
  "130 out-of-DLC signals" diagnosis was wrong (@0 is Motorola per the DBC
  standard and cantools 44.x — 0 of 17,771 signals truly overflow), but it
  exposed a real worse bug: our `dbc_extract.py` had the same inversion,
  flipping every byte-order flag in `dbc_gen.h`. Extractor mapping corrected
  and the signal table regenerated (inventory byte-identical, only the flag
  bit flipped).

### Changed
- Bee-link S1 (unescaped `F1 7E` corrupting binary streams) left alone: it is
  the deferred F4 framing issue, architectural by Marcus's decision. Noted a
  possible future direction (gate the RX diverter on `pending.active` IF the
  M2 never sends unsolicited control frames — premise unverified).

## [Phase 12] — 2026-10-08 — Profiles, auto-detect, logging, test harness

Last phase of the approved roadmap (`docs/ROADMAP_PHASES_6_PLUS.md`).
Build-verified (pio clean, zero new warnings). Everything vehicle-facing is
INFERRED except where HARNESS-VALIDATED (new label: exercised against the
loopback harness on real silicon).

### Added
- Vehicle profiles (`flashstore.*`, `profiles.*`): versioned, CRC32-protected
  records in the last two IFLASH1 pages (A/B slots, `0x000FFC00`/`0x000FFE00`),
  save-to-inactive-slot with read-back verify, monotonic save counter,
  explicit saves only. Round-trips the Phase 6/9/10 knobs
  (CAN0/CAN1 baud, SWCAN speed, ISO-TP blob, busfilter entries, gateway
  mappings, capgate ceiling, log mode, retry limit). Console
  `profile save|load|show|clear`; mm `CMD_PROFILE_SAVE/LOAD/INFO`
  (0x31–0x33); web UI on `/phase12`.
- Multi-protocol auto-detect engine: explicitly user-initiated, layered
  transmit gates; console `harness selfcheck | run | status`;
  mm `CMD_HARNESS_RUN` (0x36) / `CMD_HARNESS_STATUS` (0x37).
- Diagnostic session logging: M2 produces → Bee → SuperB persists to SPIFFS.
- Virtual-ECU self-test harness on the CAN0↔CAN1 loopback pair — the first
  real validation path for the INFERRED CAN behaviors.
- DBC/custom-PID signal engine fed by build-time extraction from the OEM
  database's 45 curated DBCs (`oem_extract.py`, `dbc_extract.py`,
  `dbc_gen.h`).
- SLCAN/Lawicel ASCII transport + M2RET modernization commands.

### Changed
- Sim builds stub the EFC out (`#ifdef SIM_M2`): profiles stay RAM-only on
  the host.

## [Phase 11] — 2026-10-08 — SuperB as communications appliance

Build-verified. Adversarial review: 7 findings fixed. M2's only change is
one new mm query (`CMD_GET_VOLTAGE = 0x2E`) for the sleep manager.

### Added
- WebSocket transport (`ws::`, port 81; port 80 stays the web GUI):
  binary frames = the raw byte stream (same bytes as TCP:23),
  text frames = tiny JSON control (`status`/`claim`/`release`/`auth`).
- Multi-client ownership policy: one control owner across TCP:23, BT SPP,
  and WS binary; everyone else is a passive monitor whose TX is dropped
  and counted (never silently). First-TX-wins claim, no silent preemption.
- Web authentication with roles (viewer/operator/admin) mapped to the Phase 9
  capability gates; physical pairing authorization (3 s Button2 hold +
  120 s window); salted SHA-256 passwords; 64-bit session tokens; device
  identity `M2SB-XXXXXX` from eFuse MAC.
- Signed OTA (P-256 ECDSA, verify-then-commit, anti-rollback via NVS).
  Honest limitation: no TLS — the WPA2 passphrase is part of the trust
  boundary. BLE GATT deferred.
- Sleep/wake manager: voltage via M2 `CMD_GET_VOLTAGE`, engine-off +
  inactivity → light sleep, wake on timer/GPIO0/UART0, modem doze.

## [Phase 10] — 2026-10-08 — Gateway mode (CAN0 ↔ SWCAN)

Build-verified. A new separate GATEWAY mode, not a MITM extension: crossing
bitrates (~15:1), controllers, and GM-LAN frame semantics needs ID remapping
and an explicit overflow policy. The MITM rule engine is untouched.

### Added
- Mapping tables (`mode_gateway.h/.cpp`): srcBus/srcId/srcMask → dstBus/dstId,
  PASS | MODIFY byte-replace actions, 8 entries max, first-match-wins,
  versioned (`tableVersion` bumps on every mutation), RAM-resident.
- Rate adaptation: per-direction queues (CAN0→SWCAN 16, SWCAN→CAN0 8),
  overflow policy drop-oldest (default) / drop-newest, never-silent drop
  accounting, TX drain cap per loop iteration, SWCAN 0x100 via the
  high-speed hop (GMLAN quirk VERIFIED from M2RET.ino:1052–1067).
- TX queues dropped (counted) on mode exit — a mode switch must quiesce
  fast, not flush stale frames.

## [Phase 9] — 2026-10-08 — Diagnostic layer depth

Build-verified. The OEM database's first firmware use: a build-time
extraction pipeline.

### Added
- Capability gates (`capgate.h/.cpp`): hierarchical transmit authority
  `READ_ONLY < ALLOW_TRANSMIT < ALLOW_DIAGNOSTIC_WRITE <
  ALLOW_ACTUATOR_CONTROL < ALLOW_FLASH_PROGRAMMING`; per-mode defaults
  (MITM ceiling = TRANSMIT); upward-only escalation, never silent, never
  surviving a mode switch. Documented in SAFETY_REVIEW §10.
- OBD-II PID registry (`pidreg.h/.cpp`): ~50 data-driven entries (service
  01 scalars + support masks, service 06 monitors, service 09 infos incl.
  0902 VIN ASCII); integer-math-only decoders (LINEAR/BITMASK/ASCII/RAW).
- UDS depth: DID/RID registries, services 0x23/0x24/0x2F/0x31, security-level
  tracking, shared 0x34/0x36/0x37 transfer engine.
- Discovery engine: `discover start|status|list|apply|cancel` console;
  mm `CMD_DISCOVER_START` (0x25) / `STATUS` (0x26) / `LIST` (0x27).
- Build-time OEM extraction (`oem_extract.py`): PID/DID tables generated
  from the OEM database at build time.

### Changed
- ELM `ATSH` now applies; ATCRA/ATCF/ATCM parity gaps closed.

## [Phase 8] — 2026-10-08 — J1850 + SWCAN production hardening

Build-verified (both envs green, zero new warnings; sim-shim syntax check).
No J1850/SWCAN vehicle available — INFERRED until tested (Bolt EV is
CAN-only).

### Added
- J1850 hardening (`j1850.h/.cpp` reworked): explicit RX/TX state machines,
  PWM arbitration, 1- and 3-byte header decode, formal idle detection,
  error counters, optional CRC gate on the monitor path, Phase 6 transport
  wiring. Phase 7's `rail9141` integration kept verbatim.
- SWCAN hardening (new `swcan.h/.cpp`): TH8056 state machine (sleep /
  normal / high-speed / high-voltage wake-up) with datasheet transition
  timings, wake detection, listen-only, MCP2515 health monitoring +
  recovery, bus-off detection, hardware filter support, drain-time
  timestamps. Wraps the vendored Macchina SWcan lib; `mode_m2ret.cpp` no
  longer touches the MCP2515 directly.
- Timer/power allocation map: `RESOURCE_OWNERSHIP.md` gains the explicit
  TC6/TC7/PWM6/SPI0/PIOC16/pin-49 allocation.

### Fixed
- M2RET upstream deviations (`mode_m2ret.cpp`): incoming checksum now
  validated (was calculated-but-not-checked); SWCAN control unified through
  the hardened driver (listen-only actually applied, mode-before-setup
  ordering fixed, ISR detached on disable); echo honors the bus bit;
  bus index validated; LIN words handled truthfully (no LIN driver —
  non-zero LIN words reported, not silently "accepted"); `SET_SW_MODE`
  consumes its byte and maps it onto the TH8056 (was: byte fell through
  into the command parser).

## [Phase 7] — 2026-10-08 — K-line / ISO 9141 / KWP2000 stack

Build-verified. No K-line vehicle available — INFERRED until tested
(Bolt EV is CAN-only).

### Added
- K-line driver (`kline.h/.cpp`): 5-baud init, fast init, K/L line
  sequencing, inter-byte timing, checksum, framing, echo handling,
  wake/sleep, ISO 9141 request/response, KWP2000 init + timing + block
  transfers, tester/ECU addressing. Hardware: TJA1027 (U7/U8), USART0/1
  (pins 55–60), OBD-II pin 7 — pin truth from the knowledge pack only.
- Shared rail owner (`rail9141.h/.cpp`): the `J1850 9141 ON` net (pin 49)
  refcounted between the J1850 and K-line drivers; also fixes the Phase 2
  pin-50-before-49 ordering violation.
- ELM integration: ATSP 3/4/5 (+ATTP/ATDP/ATDPN/ATSH/ATMA), OBD-II request
  dispatch over K-line; Phase 6 transport wiring (busfilter KLINE enums,
  busstat K-line bus, tester-present via txsched).
- SAFETY_REVIEW.md §9 (K-line init transmit authority: three-part gate —
  ELM/STN active + user-initiated + no J1850 session).

## [Phase 6] — 2026-10-08 — Transport layer completion

Build-verified (both envs green, zero new warnings; new modules also pass
the host-sim shim syntax check). One shared core in `src/m2/`, modes
consume it — no parallel stacks.

### Added
- ISO-TP configurability (`isotp.h/.cpp`): `isotp::Config` — STmin, block
  size, P2/P2* timers, N_Bs/N_Cr timeouts, extended + mixed addressing,
  manual vs automatic flow-control generation, cancellation API, payloads
  up to 256 bytes. Byte-compatible with existing callers.
- Generic TX scheduler (`txsched.h/.cpp`): ID, bus, payload, period,
  offset, count, start/stop, one-shot, fire callback. The OBD2 poller now
  runs on it.
- Unified bus filter model (`busfilter.h/.cpp`): bus → protocol →
  address → ID → mask → direction → payload mask; one table, one
  `accept()`, consumed by M2RET, ELM/STN, UDS, OBD2, MITM.
- Error/status reporting (`busstat.h/.cpp`): bus-off notification, RX
  overflow + dropped-frame counters, TX fail counters, per-bus tx/rx
  frames+bytes.

## [2026-10-08] — Bring-up hardening (between phases)

Build-verified (`pio run -e m2 -e superb -e sim_m2 -e sim_superb` all
SUCCESS; `pytest sim/tests/smoke.py` 5/5 pass). Marcus-approved.

### Fixed
- Boot-hang saga RESOLVED: root cause was a missing `SPI.begin()` —
  `MCP2515 SPI.transfer()` blocked forever inside
  `swcanEnter()->setupSW()` on the uninitialized peripheral. Fix:
  `SPI.begin()` in `src/m2/main.cpp` `setup()` before
  `modeManager.begin()`. (Earlier confusion explained: SAM CDC drops all
  USB prints unless the host asserts DTR, and the boot banner raced the
  monitor reconnect.)
- ChatGPT audit F1: `sendReply` buffer overflow — guarded.
- ChatGPT audit F2: `progSendRaw` — guarded.
- ChatGPT audit F3: PROG powerOk interlock added.
- ChatGPT audit F5: ISO-TP BS/STmin handling fixed.
- ChatGPT audit F6: MITM uninitialized variables fixed.
- Fresh-eyes audit (88 files / ~25k lines, three findings-only audits:
  pins vs knowledge pack, buffer bounds, resource ownership) — 2 CRITICAL
  + 3 MAJOR, all fixed same night:
  - C1: SuperB `mmcTransact()` stack overflow — new `uint8_t outCap`
    parameter, copy clamps to `min(respLen, outCap)`; all 42 call sites
    pass `sizeof(resp)`; the four `resp[8]` buffers enlarged to `resp[64]`.
  - F-1: V_SENSE ADC read 4x low (10-bit ADC scaled as 12-bit) —
    `analogReadResolution(12)` added in M2 `setup()`.
  - M-1: auto-detect silently skipped its SWCAN stage —
    `swcan::sleepGpio()` now clears `isAcquired`.
  - M-2: GATEWAY/SLCAN had no mm control-channel pump —
    `mm::divertByte` pump added to both loops.
  - M-3: `mmSetFeature(FEAT_J1850, off)` didn't release in STN mode —
    now releases there too.
  - (Two agent-scored MAJORs downgraded to MINOR, fixed anyway:)
    F-2: TJA1051 silent pins 71/74 — new `src/m2/silent_pins.h`,
    driven HIGH on listen-only entry, LOW on exit.
    F-3: `j1850::release()` — drives pin 50 LOW only when the rail is
    confirmed down (`!rail9141::powered()`).
- Collateral sim-shim repairs (pre-existing breakage found during build
  verification): sim shim lacked `SPI.h` and `setListenOnlyMode()`;
  `analogReadResolution` stub added; smoke-test expectations updated for
  the ELM327 default boot mode.
- G1–G3 CAN init fixes (per parent agent notes; detail not in the phase
  notes — date approximate).

### Changed
- Default boot mode changed M2RET → ELM327 (Marcus's request; ELM
  auto-detects, long-press returns to ELM327).
- Unified debug instrumentation (`src/m2/debug.h`): `debug on` /
  `debug off` console command, zero-cost when off; ELM/STN wired, other
  modes carry the framework. Added for the Bolt EV in-vehicle retest.
- ChatGPT audit F4 (F1-7E framing) DEFERRED — architectural; F7/F8 polish
  deferred.
- Adversarial review adopted as a standing practice (2026-10-08): a
  separate reviewer subagent audits each phase against the phase
  requirements and the safety invariants before any zip goes to Marcus.
  Self-review alone is not sign-off. (Phase 11: 7 findings fixed.
  Phase 12's reviewer pass was interrupted before reporting — open.)

## [2026-10-07] — Host-native simulation harness

### Added
- Host-native sim harness (`sim/`, `docs/SIM.md`): both firmwares compile
  **unmodified** as Linux programs (`[env:sim_m2]` / `[env:sim_superb]`,
  PlatformIO native). Bee link = byte pipe via `sim/broker.py`
  (127.0.0.1:14001/14002, logs `sim/traffic.log`); SuperB web GUI on
  :18080, TCP:23 bridge shim on :14023, Bluetooth-SPP shim on :14024.
  Interactive launcher `sim/run.sh`.
- Smoke tests (`sim/tests/smoke.py`): **5/5 pass** on Linux — M2 console
  alive, SuperB HTTP GUI alive, real `F1 7E CMD_GET_STATUS` round-trip
  across the virtual Bee link, web-driven mode switch reaching the M2's
  mode manager, `ATI` over the Bluetooth shim returning `ELM327 v1.5`
  through the full chain.
- Additive only: no `src/m2`, `src/superb`, `lib`, or hardware env
  touched.

### Known limitations (documented, not bugs)
- Virtual CAN is loopback, not real arbitration; baud not enforced;
  J1850/GPIO interrupts not simulated; Wi-Fi presence faked.
  Vehicle-behavior simulation deferred (Marcus's decision).
  The sim mocks the HW layer and cannot catch SAM3X boot faults —
  phase-by-phase sim re-testing declined for that reason.

## [Phase 5] — 2026-10-04 — PROG (programming) mode

Build-verified (both envs green, zero project warnings). No bench —
INFERRED until in-vehicle testing.

### Added
- PROG mode (`src/m2/mode_prog.h/.cpp`): ECU flashing/tuning over UDS
  (ISO 14229-1) on CAN ISO-TP — 0x10 programming session → 0x27 security
  access (stub) → optional 0x31 erase → 0x34 RequestDownload → 0x36
  TransferData (streamed) → 0x37 RequestTransferExit → 0x11 reset, plus
  optional 0x23 read-back verify. State machine
  IDLE → SESSION → UNLOCKED → ERASED? → DOWNLOADING → STREAM_DONE → DONE,
  with loud ABORTED/ERROR terminal states.
- `docs/SAFETY_REVIEW.md`: the safety case, written BEFORE the code —
  MITM brick-vector rule, the three interlocks, voltage limitation, abort
  behavior, seed/key stub policy, dual-use statement.
- mm_channel CMD 0x11–0x19 (PROG supervision + chunked data path).
- SuperB web GUI `/prog` page: safety summary on the page itself, config,
  per-step wizard with confirms, streaming file upload with progress,
  finalize/verify/reset/abort, `/api/prog`.
- `docs/OVERVIEW.md`: the whole seven-mode system in one place.

### Security
- Destructive steps need arm-confirm (console `prog arm`, 120 s window;
  web per-step checkbox); PROG entry auto-suspends the MITM rule table
  and exit never restores it; explicit bus/ECU addressing required;
  `erase`/`download` refuse without power attestation; `0x27` is a stub
  forever — no OEM seed/key algorithm is or will be invented here.

## [Phase 4] — 2026-10-04 — MITM bridge mode + STN command set

Build-verified (both envs green, zero project warnings). No bench —
INFERRED until in-vehicle testing.

### Added
- MITM mode (`src/m2/mode_mitm.h/.cpp`): dual-CAN bridge CAN0↔CAN1 with
  an ordered rule engine (first match wins; actions pass/drop/modify/
  count; max 8 rules), loop suppression, per-rule rate limiting, stats,
  SerialUSB rule console, web supervision. Eager bus acquire at mode
  entry (a bridge that doesn't own both buses is not a bridge).
- STN mode (`src/m2/mode_stn.h/.cpp`): STN11xx-compatible command subset,
  implemented as an extension of the ELM parser (no duplication).
- SuperB web GUI `/mitm` page: rule table, config, live stats + LOG-frame
  view via `/api/mitm`; MITMLOG sniff ring.
- mm_channel CMD 0x0C–0x10 (MITM rule add/del/list, stats, config).

## [Phase 3] — 2026-10-04 — UDS/diagnostics mode + OBD2 poller

Build-verified. No bench — INFERRED until in-vehicle testing.
Standards cited (public, never invented): ISO 14229-1, ISO 15765-2,
SAE J1979, SAE J2012.

### Added
- UDS mode (`src/m2/mode_uds.h/.cpp`): CAN ISO-TP, 11-bit; services 0x10
  session control, 0x11 ECU reset (arm-confirm), 0x14 clear DTC,
  0x19 read DTC, 0x22 read data by identifier, 0x2E write data by
  identifier (arm-confirm), 0x28 communication control, 0x3E tester
  present, 0x85 control DTC setting. Physical (0x7E0/0x7E8) or functional
  (0x7DF) addressing; `7F <svc> <NRC>` decoded from the ISO 14229-1 NRC
  table. Console `uds` terminal + web UDS page.
- OBD2 poller mode: generic Mode 01/09 polling.
- Phase 6 filter/scheduler integration seams; Phase 12 auto-detect hooks.

### Security
- `0x27` security access is a stub: passes requestSeed/sendKey through
  and prints the seed, but no key algorithm is implemented and none ever
  will be — OEM seed/key algorithms are proprietary per-ECU secrets.
  Arm-confirm (10 s) on 0x11 and 0x2E; never automatic.

## [Phase 2] — 2026-10-04 — ELM327 mode + SuperB web GUI

Build-verified. No bench — INFERRED until in-vehicle testing.

### Added
- Mode-switch command channel (the Phase 1 blocker, resolved):
  **in-band binary channel `0xF1 0x7E LEN PAYLOAD XOR` in ALL modes**,
  verified against M2RET's own parser (0x7E is free in GVRET traffic;
  SavvyCAN never emits it; no legitimate AT text contains 0xF1). The
  SuperB filters app→M2 traffic (drops injected `F1 7E`) and diverts
  M2→app replies to the pending web-GUI request. `CMD_SET_MODE`
  dispatches exclusively through `ModeManager::requestMode()` — quiesce
  all buses, then acquire; no backdoor.
- ELM327 mode (`src/m2/mode_elm.h/.cpp`): genuine-protocol implementation
  (real AT response formats, real bus transactions, `NO DATA` on timeout),
  not an emulator. AT subset covering what Torque/FORScan actually use;
  `?` for unknown commands (genuine ELM327 behavior). Reports
  `ELM327 v1.5` (what most adapters and clones report; Torque and generic
  apps accept it — standing guidance is STN mode for FORScan).
- SuperB web GUI: mode switching, per-mode config pages, live status.

### Fixed
- Phase 2 pin-50-before-49 ordering violation (fixed again properly in
  Phase 7 via `rail9141`).

## [Phase 1] — 2026-10-04 — M2RET mode + SuperB wireless bridge (initial build)

Build-verified (both envs green, zero project warnings; third-party
warnings left as-is). No bench — INFERRED until in-vehicle testing.

### Added
- Mode manager (`mode_manager.h/.cpp`): modes {m2ret, elm327, stn, uds,
  mitm, obd2, prog}; safe switching — `quiesceBuses()` (CAN controllers
  to init/off, TH8056 to sleep, J1850 rail off) before the new mode
  acquires resources. Button1 (short = cycle, long >1 s = back to
  default) + SerialUSB console (`help`, `mode list`, `mode <name>`,
  `status`).
- M2RET mode (`mode_m2ret.h/.cpp`): GVRET binary protocol on Serial
  (Bee UART @115200, immutable); commands 0–14 plus 0xE7 binary-enable,
  faithful to M2RET @ ad9d5af (primary source, cloned for reference).
- SuperB bridge: Bluetooth Classic SPP (`M2-SuperB`), WiFi AP+STA (open
  AP `M2-SuperB`), TCP server port 23 (raw byte pipe to Bee UART,
  SavvyCAN GVRET-TCP target), up to 3 clients with documented
  last-writer-wins eviction.
- due_can enable-pin hazard neutralized: every `begin()` passes 255 so
  pins 50/48 (J1850_PWM_VPW, 5 V buck-boost) are never driven
  (`CAN_COMMON::begin(baud, 255)`).

### Known simplifications (Phase 1)
- No EEPROM persistence (RAM-only GVRET settings); no Lawicel ASCII;
  digital/analog inputs reply zeros; device info reports build 1.
- One upstream discrepancy found and documented: M2RET's DIG_INPUTS
  handler writes byte 1 = 6 (copy-paste from GET_CANBUS_PARAMS); this
  implementation follows the documented protocol (byte 1 = 2).
