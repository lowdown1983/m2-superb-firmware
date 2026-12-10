# Muse Audit — 2026-10-29

## Scope, tree, and method

- Tree: `~/workspace/m2-superb-firmware`, HEAD `202c8b2` vA23.0
  (SWCAN monitor-only, Stage 1; R1–R4 fixes). Working tree clean at sweep start.
- Method: fresh read of current source, layer by layer, in five passes —
  silicon/driver-HAL, protocol/transport, mode/application, interfacing
  (both sides of every boundary), system/process. Governing docs read:
  `docs/OVERVIEW.md`, `docs/RESOURCE_OWNERSHIP.md`, `docs/SAFETY_REVIEW.md`,
  `docs/FLASH_WRITE_POLICY.md`, `docs/SIM.md` (scope sections only).
- Prior-audit rule honoured: paths under `audit-2026-10-08/`,
  `docs/audits/`, `docs/oracle-crosscheck.md`, and `sim/oracle/*.txt`
  were **not opened**; they are noted only from directory listings.
  No finding below cites them, and no finding was narrowed by them.
  Headline locations were spot-checked again during synthesis
  (e.g. `j1850.cpp:149/257`, `kline.cpp:314/363`,
  `sign_ota.py:47/63` vs `src/superb/main.cpp:634/645/4285`,
  `mode_uds.cpp:284/376`, `mode_gateway.cpp:55/340/510/526/570`,
  `vharness.cpp:191`).
- No file in the firmware tree was edited by this audit, no device was
  written to, nothing was transmitted on a bus, and no OTA image was
  signed or pushed. Tier A items below are ready diff sketches, **not**
  applied edits: the standing rule for this project is that nothing
  mutates without explicit sign-off, and five parallel layer passes
  must not race each other into the same files. Say "apply" and the
  Tier A sketches can be applied as one checked change set.
- Evidence labels, as used throughout:
  **VERIFIED** = checked against current source and, where stated, a
  primary/framework/standard source. **INFERRED** = reasoned from what
  was found but not independently confirmed. **UNVERIFIED** = assumed,
  or blocked by a tool/access limit — the block is named.
  INFERRED/UNVERIFIED is never presented as VERIFIED.
- Severity: CRITICAL = wrong/unsafe behaviour reachable in normal use,
  or an interop-breaking standards violation. MAJOR = real bug, narrower
  trigger or lower impact. NOTE = friction worth fixing, not urgent.
- SAE J1850 is an SAE standard, not ISO. It is labelled as such below
  and never folded into an "ISO non-compliance" finding.

## Mode list actually discovered (not assumed)

`src/m2/mode_manager.h` enum `Mode`, all `modeImplemented()` true
(`mode_manager.cpp:115-120`) — **10 modes**, not seven or eight:

M2RET (`mode_m2ret.*`), ELM327 (`mode_elm.*`), STN (`mode_stn.cpp`,
27-line adapter over the ELM core), UDS (`mode_uds.*`),
MITM (`mode_mitm.*`), OBD2 (`mode_obd2.*`), PROG (`mode_prog.*`),
GATEWAY (`mode_gateway.*`), SLCAN (`mode_slcan.*`),
HARNESS (`vharness.*`, not `mode_harness.*`).

## Counts

- **CRITICAL: 2** (C1–C2)
- **MAJOR: 37** (M1–M37)
- **NOTE: 31** (N1–N31)
- Tier B plans pending human review: all OTA/key/flash/pairing items
  (M1–M5, M27), all quiesce/safety-interlock items (M8, M10, M13, M14,
  M17–M21, M22, M26), and the UDS/PROG destructive-sequencing items
  (M10, M13, M20). Everything else is a Tier A sketch awaiting a
  single apply decision.

## CRITICAL

### C1 — SAE J1850 VPW: TX emits 2 pulses/bit, RX shifts 1 bit/pulse, RX bit values inverted, passive EOD aborts every frame
- Location: `src/m2/j1850.cpp:257` `vpwTransmit()`, `:149-170` `vpwEdge()`,
  `:122` `endFrameIsr()`, `:100` `abortRxIsr()`.
- Layer: Protocol/transport — J1850 VPW (SAE J1850).
- Spec: SAE J1850 VPW symbol table, as restated in Motorola AN1731
  Fig.2/Table 3 (fetched): logic 0 = passive 64 µs / active 128 µs;
  logic 1 = passive 128 µs / active 64 µs; one transition per bit.
- Evidence: code side VERIFIED (TX loop drives passive then active per
  data bit — two pulses per bit; RX shifts exactly one bit per ended
  pulse). Standard side INFERRED (SAE text paywalled; AN1731 + summary
  sources agree). Three independent defects: (1) TX/RX inconsistent by
  construction — looping TX back into RX decodes 2 bits per bit;
  (2) RX mapping inverted on all four cases vs AN1731 (code
  active-long→1 / active-short→0 / passive-short→1 / passive-long→0;
  AN1731 says the reverse in each case; the RX windows themselves match);
  (3) no passive EOD/EOF end-frame path — `vpwEdge` passive branch aborts
  on any gap >163 µs, and EOD/EOF are passive (200/280 µs), so a legal
  frame's trailing gap hits `abortRxIsr()` and the frame is discarded.
- Trigger: any VPW traffic — ELM protocol 2 (`ATSP 2`), auto-detect
  (`AUTO_ORDER` includes 2), or J1850 monitor. VPW `transact()` always
  times out; monitor never delivers a frame.
- Blast radius: `j1850.cpp:149` `vpwEdge`, `:257` `vpwTransmit`,
  `:545` `transact()` VPW branch, `:560+` `pollFrame()`→`monitorPipeline()`;
  `mode_elm.cpp:120` `AUTO_ORDER`, `:390` `obdJ1850()`, `:1030+` monitor
  J1850 branch, `:193+` `busActivate()` J1850 acquire. PWM side is not
  implicated (checked clean below).
- Correction (Tier A sketch, bench-gated): rewrite `vpwTransmit` to one
  pulse per bit (polarity by alternation after SOF, width = f(bit,
  polarity): active 64/passive 128 = 1, active 128/passive 64 = 0);
  invert all four `vpwEdge` mappings; add a passive-gap end-frame path
  (gap >239 µs / EOD-length passive → `endFrameIsr()`, not abort).
  Verify before shipping: logic-analyser capture of a real VPW frame
  vs decode, plus loopback self-test (TX must decode byte-identical).
  Do not ship on sim alone — no `sim/tests/test_j1850*` exists.

### C2 — K-line TX dies permanently after any bit-banged init (GPIO→USART mux never restored)
- Location: `src/m2/kline.cpp:314` `initSlow()`, `:363` `initFast()`
  (comment at `:373-377` / initSlow tail asserting the switchback).
- Layer: Driver/HAL — USART0/1 pin multiplexing. Spec: ISO 9141-2 /
  ISO 14230 (K-line init).
- Evidence: VERIFIED against framework source, not just comments.
  `variants/m2/variant.cpp:415+` `init()` configures USART0/1 pins to
  PERIPH_A once at boot. `pinMode(K_TX, OUTPUT)` in `wiring_digital.c`
  calls `PIO_Configure(PIO_OUTPUT_0)`, moving PA11 (K_TX, Arduino 55) /
  PA13 (L_TX, 58) from peripheral to GPIO. `USARTClass::begin()` →
  `UARTClass::init()` in framework-arduino-sam contains **no**
  `PIO_Configure` call, and `UARTClass::end()` likewise has none — so
  `Serial1.begin()` after bit-banging does **not** re-mux the pin.
  The in-code comment claiming the re-mux ("INFERRED") is wrong for
  this framework.
- Trigger: any 5-baud init or fast-init wake — ELM `ATSP 3/4/5` + first
  OBD request (`mode_elm.cpp:223-224`), console `kline init`
  (`mode_manager.cpp:1738`), mm `CMD_KLINE_INIT`
  (`mode_manager.cpp:434`). After it, every `Serial1.write()` shifts
  the USART THR but never reaches the pin (pin sits GPIO-driven at the
  last bit-bang level). RX (PA10, never re-muxed) still works, so the
  failure is clean NO DATA / init-FAILED, not garbage. Persists across
  release/re-acquire (acquire only calls `Serial1.begin()`); only a
  reboot restores it.
- Blast radius: `kline.cpp:314-336,363-377` (both init paths),
  `:213-229` acquire (no mux restore), `:282-360` `sendOnly`/`transact`
  dead post-init, `mode_elm.cpp:223-224`, `mode_manager.cpp:434,1738-1747`
  (console `kline tx` also dead once any init has run), L-line via
  `useL` in `initSlow`.
- Correction (Tier A sketch): after bit-bang, before `Serial1.begin()`,
  restore mux explicitly, e.g.
  `PIO_Configure(PIOA, PIO_PERIPH_A, PIO_PA11A_TXD0, PIO_DEFAULT)`
  (and `PIO_PA13A_TXD1` for L-line), or via the variant's
  `g_APinDescription` entry. Verify on bench: scope K-line during
  5-baud init + fast init, and confirm `kline tx` still works after an
  init attempt. Note: pre-init `kline tx` works today, which is why
  testing that never runs init first hides this.

## MAJOR

### M1 — OTA signature format mismatch: signer emits raw r‖s, device verifies with a DER-expecting API (fail-closed: OTA likely dead on hardware)
- Location: `scripts/sign_ota.py:47` `der_to_raw` + `:63` `build_package`
  (DER→raw 64 B) vs `src/superb/main.cpp:634-646` `ota::verifySig()`
  (passes 64 raw bytes, `slen=64`, to `mbedtls_ecdsa_read_signature`);
  consumed at `:4285`.
- Layer: System/process — OTA signing/verification.
- Spec: Mbed TLS 2.28.7 (bundled in the PlatformIO
  `framework-arduinoespressif32` SDK used by this build):
  `mbedtls_ecdsa_write_signature` requires "twice the curve size, plus
  9" (73 B for P-256) — the classic API's encoding is ASN.1 DER, not
  fixed 64 B raw. Raw r‖s (JWA/PSA style) is a different encoding.
- Evidence: VERIFIED (code-level mismatch + bundled header sizing) that
  signer and verifier disagree on encoding; INFERRED (pending one
  hardware OTA attempt or a host build against mbed TLS 2.28 source)
  that the device rejects every package — raw bytes lack the
  `0x30 … 0x02 …` framing the DER parser expects.
- Trigger: any genuine `/ota_upload` of a `sign_ota.py` package on real
  SuperB hardware → `verifySig` fails → `ota::fail("signature
  invalid")`, `Update.abort()`, old image keeps booting.
- Blast radius: `sign_ota.py:build_package`, `sign_ota.py:verify_package`
  (masks it — see M4), `src/superb/main.cpp:596-660` (ota namespace),
  `:4195-4302` (upload handlers), `src/superb/ota_pubkey.h` (baked
  pubkey is fine; the encoding, not the key, is wrong),
  `src/sim_shim_esp/mbedtls_stub.cpp:63-71` (always-valid stub masks
  it in sim).
- Correction (Tier B plan): decide the wire format first — either emit
  DER from `sign_ota.py` (variable length, so the 80-byte fixed head
  buffer and `SIG_LEN=64` in `main.cpp` must become length-prefixed /
  variable) or parse raw r‖s into MPIs on device and call
  `mbedtls_ecdsa_verify` directly. Fix both sides + the `/ota` page
  format doc + `docs/PHASE11_NOTES.md` in the same change; never ship a
  signer/device pair built from different format assumptions. Verify:
  host test signing with the real key and verifying with real mbed TLS
  2.28 (not the sim stub, not `sign_ota --verify` alone), then one
  real-hardware OTA of a known-good image, then negative tests
  (tampered byte → rejection, wrong-key image → rejection). If done
  wrong in the other direction, verification could accept malformed
  input or be "fixed" by skipping verification — keep the
  verify-before-`Update.end()` ordering at `main.cpp:4285-4295` intact.

### M2 — `ota_ver` is recorded BEFORE `Update.end()` commits, and failure does not roll it back
- Location: `src/superb/main.cpp:4294` (`prefs.putUInt("ota_ver", …)`)
  before `:4295` (`Update.end()`); `ota::fail()` at `:651-660` sets
  only `ota_last=2`, never restores `ota_ver`.
- Layer: System/process — OTA version accounting.
- Evidence: VERIFIED from current source (the in-code comment at
  `:4289-4293` acknowledges the same-version-retry consequence).
- Trigger: `Update.end()` fails, or power is lost between the NVS write
  and `end()` → device still boots the OLD image, but NVS now claims
  the NEW version; `/ota` page (`:4160-4161`) displays the new number
  as "Installed OTA version" (false), and a retry of the same version
  is anti-rollback-rejected — the operator must mint a new version
  number to retry an image that never installed.
- Blast radius: `main.cpp:632` (`storedVer`), `:651-660` (`fail`),
  `:4152-4194` (`handleOta` display), `:4294-4299`,
  `:1594` (`/api/status` `ota_ver`).
- Correction (Tier B plan): record `ota_ver` only after `Update.end()`
  succeeds AND the new image has booted at least once (e.g. a "pending
  ver" key cleared/confirmed on first boot of the new image, or
  confirm-on-boot with otadata as the commit point); on `end()`
  failure, restore the previous `ota_ver`. Verify with failed-`end`
  injection if testable, power-cut between staging and reboot, and a
  same-version retry succeeding after a failed attempt. Moving the
  write to after `end()` but before reboot without a boot-confirm
  still leaves a stale-version window — the boot-confirm step is the
  part that actually closes it.

### M3 — Anti-rollback is NVS-only and unbound to firmware identity; a USB/NVS wipe resets it
- Location: `src/superb/main.cpp:608,632,4239-4240` (fresh NVS = 0,
  `ver <= storedVer` reject); `scripts/sign_ota.py:88` (`--version`
  free operator counter, default 1, no check against the image's
  embedded `FW_VERSION`); `partitions/superb_ota_4m.csv` (NVS erased on
  first partition-table rewrite, per `platformio.ini` comment).
- Layer: System/process — OTA anti-rollback.
- Evidence: VERIFIED from source. The OTA "version" is an
  operator-chosen monotonic counter, not the `vA23.0`/`FW_GIT_SHA` build
  identity, and nothing in `sign_ota.py` or the device binds them.
- Trigger: any USB reflash that wipes/recreates NVS (including the
  documented OTA recovery path and the first flash after a
  partition-table change) resets `ota_ver` to 0, after which any
  previously signed package (even superseded version 1) is again
  acceptable over `/ota`. An operator can also sign any `.bin` under
  any version number.
- Blast radius: `sign_ota.py:58-64,88`,
  `main.cpp:632,4239-4240,4294`, `partitions/superb_ota_4m.csv`,
  `main.cpp:4715` (`prefs.begin`).
- Correction (Tier B plan): (1) document the boundary honestly on the
  `/ota` page — anti-rollback holds only while NVS survives; USB
  reflash resets it; (2) bind signing to build identity — have
  `sign_ota.py` read/require the image's `FW_VERSION`/`FW_GIT_SHA` and
  record it in the header or an operator-visible manifest, and have the
  device log (not necessarily enforce, until pairing semantics are
  decided) incoming version vs its own build stamp; (3) if true
  rollback resistance is ever required, that is an ESP32
  secure-boot/eFuse design change, not a patch to this file — flag for
  human decision, do not improvise it. Scope caveat: this requires
  USB/physical access or an NVS wipe, so it is not a remote bypass of
  the web OTA gate — but the `/ota` page claim ("anti-rollback …
  before it can become bootable") overstates what NVS alone guarantees
  without secure boot/eFuse.

### M4 — No check that the signing key matches the baked public key; host self-test masks mismatches
- Location: `scripts/sign_ota.py:verify_package` (verifies against the
  *signing* key's own public key, never against
  `src/superb/ota_pubkey.h`); `scripts/ota_keygen.py:--force`
  (overwrites with no backup/transition).
- Layer: System/process — OTA key custody.
- Evidence: VERIFIED from source. A package signed with the wrong /
  rotated key passes `sign_ota.py --verify` and fails only on the
  device. `--force` rotation silently orphans all deployed devices
  from OTA until USB-reflashed (the script docstring does warn
  "reflash needed", but there is no dual-key or fingerprint-comparison
  step). No private key material was found in the firmware tree; the
  baked header contains public material only (described, not
  reproduced here).
- Trigger: operator signs with a stale/rotated key, or runs `--force`
  and distributes a new pubkey only in a future USB image.
- Blast radius: `sign_ota.py:66-84`, `scripts/ota_keygen.py`,
  `src/superb/ota_pubkey.h`, `src/superb/main.cpp:4163` (fingerprint
  shown in UI — the one place an operator could compare, but no
  tooling does it).
- Correction (Tier B plan): add a `sign_ota.py --check-pubkey
  src/superb/ota_pubkey.h` step (compare the signing key's public
  point/fingerprint to the baked header) and run it in the signing
  procedure before distribution; add a pre-`--force` backup
  prompt/confirmation naming the orphan consequence. Verify with a
  wrong-key signing attempt that must fail the check step. If done
  wrong (e.g. comparing only fingerprints as strings without parsing
  the header), a malformed header could pass — parse the byte array,
  don't string-match.

### M5 — No M2↔SuperB version/pairing handshake anywhere on the mm channel
- Location: M2 `CMD_GET_STATUS` reply (`src/m2/mm_channel.cpp`) is
  `[status, mode, can0, can1, swcan, features]` — no version/SHA field.
  SuperB `fetchM2Status` (`src/superb/main.cpp:1051-1075`) parses
  exactly that; the only version strings SuperB ever shows are its
  *own* (`FW_VERSION`/`FW_GIT_SHA` on the status page foot and
  `/api/status`, `:1144,1599`). The M2 build stamp exists only on
  `SerialUSB` (`mode_manager.cpp:begin()`).
- Layer: Interfacing + System/process — version pairing.
- Evidence: VERIFIED on both sides; grep for a version query over mm
  finds none. Neither side queries, compares, warns, or refuses on
  version mismatch; there is no capability negotiation before
  `CMD_PROFILE_SAVE` (`0x31`), `CMD_SET_FEATURE` (`0x05`), or settings
  saves. This duplicates the README's own "Version pairing" rule
  (mixed pairs unsupported, settings save can fail silently) with no
  mechanical backstop.
- Trigger / blast radius: any mixed pair degrades per-command with
  misleading labels — new `CMD_LINK_EVENT` → `ST_UNKNOWN_CMD` on an
  old M2 (SuperB `linkrep` retries every 5 s for ~2 min, each attempt
  blocking the loop up to 800 ms, then silently stops reporting
  baselines — the log has a hole, not an error); 2-byte
  `CMD_SDLOG_CFG` → `ST_BAD_ARG` on an M2 that only knows the 1-byte
  form; short replies to length-checked SuperB parsers (MITM stats
  <39 B, GW stats <31 B, ELM cfg <32 B) surface as "M2 unreachable"
  rather than "version skew". The one good case (SDLOG fallback:
  SuperB `handleLog` accepts `rlen>=6` and assumes level 2 for a
  6-byte old-M2 reply) is ad hoc, not a pairing rule.
- Correction (Tier B plan): extend `CMD_GET_STATUS` with a trailing
  version/SHA blob in a backward-compatible way (old parsers already
  gate on `rlen>=16`; new SuperB gates features/commands on the
  reported M2 version and shows "M2 vX (SHA) — matched/mismatched" on
  every page foot), or add a dedicated `CMD_GET_VERSION`. Decide with
  human approval whether mismatch only warns or also blocks
  settings/profile saves — warning-only preserves the current
  "ordinary traffic still works" behaviour; blocking changes it and
  must be deliberate. Verify with an old↔new reply-length matrix in
  sim plus a mixed-pair bench check. If done wrong (strict length
  check on the status reply), older M2s break entirely instead of
  degrading gracefully; any new command byte on an old M2 returns
  `ST_UNKNOWN_CMD`, which the UI must render as skew, not link failure.

### M6 — HARNESS mode never pumps the Bee link: all web/BT control dies on entry
- Location, M2 side: `src/m2/vharness.cpp:191-195` `loop()` =
  `if (!begun) return; pumpSim();` — no `Serial` read, no
  `mm::divertByte`/`feedByte` anywhere in `vharness.{h,cpp}` (only
  `SerialUSB` console prints). SuperB side: `src/superb/main.cpp`
  `/phase12` harness-run handler (`mmcTransact(CMD_HARNESS_RUN…)`) and
  `/mode_set` (SET_MODE out).
- Layer: Interfacing — M2↔SuperB Bee link.
- Evidence: VERIFIED (read both files; `mode_manager.cpp:loop()` pumps
  no Serial itself — only the active mode's loop does, so no fallback
  pump exists).
- Trigger: enter HARNESS via web (or button/USB), then any Bee command
  — `CMD_HARNESS_RUN`, `CMD_HARNESS_STATUS`, or SET_MODE to leave —
  sits in the M2 UART buffer until it overflows; SuperB reports
  timeout / "M2 did not answer".
- Blast radius: `vharness.cpp:loop()`; `mode_manager.cpp:loop()`
  dispatch to `vharness::loop()`; SuperB harness-run handler,
  `handlePhase12`, `handleModeSet`; the advertised web harness flow is
  entirely non-functional remotely. Escape exists only via physical
  Button1 (`mode_manager.cpp:pollButton()`, still runs before the mode
  loop) or USB console.
- Correction (Tier A sketch): add the SLCAN/MITM-pattern divert pump
  at the top of `vharness::loop()` (`while (Serial.available())
  mm::divertByte(divert, b);` with a file-static `mm::Divert`),
  before `pumpSim()`. Verify in sim: enter HARNESS via mm, then
  `CMD_HARNESS_STATUS` and SET_MODE→ELM both answer; confirm
  `pumpSim` timing unaffected.

### M7 — Suspended GATEWAY mode never pumps the Bee link: same dead-control, reachable via normal PROG flow
- Location, M2 side: `src/m2/mode_gateway.cpp:523-531` `loop()`:
  `if (!active) return; if (suspendedFlag) return;` — both returns
  precede the `mm::divertByte` pump. `begin()` (`:509-511`) deliberately
  leaves `suspendedFlag` set with only a USB notice.
- Layer: Interfacing — M2↔SuperB Bee link.
- Evidence: VERIFIED (loop/begin/suspend/add path read;
  `addFromPayload` clears the flag on success, but that success is
  unreachable over Bee while suspended).
- Trigger chain: `mode_manager.cpp:enterProg()` calls
  `gateway::suspend()` (`mode_gateway.cpp:566-574`: clears the table,
  sets flag) → user later re-enters GATEWAY → suspended until a map is
  added → but `CMD_GW_MAP_ADD` itself arrives via the unpumped Bee
  link and times out.
- Blast radius: `mode_gateway.cpp:loop/begin/suspend/addFromPayload`;
  `mode_manager.cpp:enterProg/exitProg`; SuperB `/gateway`,
  `/gw_map_add`, `/mode_set`. Escape again only via Button1/USB.
  Asymmetry worth noting: MITM's PROG suspend clears rules but MITM's
  loop always pumps, so MITM recovers over Bee and gateway does not.
- Correction (Tier A sketch): move the divert pump above both early
  returns in `gateway::loop()` (pump first, then `if (suspended)
  return;` before CAN/SWCAN work). Verify: suspend → re-enter gateway
  → `CMD_GW_MAP_ADD` over mm succeeds and clears the flag; SET_MODE
  out also answers while suspended.

### M8 — `SET_MODE` ST_OK means "accepted, maybe deferred", but SuperB reports "switched, buses quiesced"
- Location, M2 side: `src/m2/mode_manager.cpp:requestMode()` in-
  `inModeLoop` branch — records `pendingMode/hasPending`, returns
  `true`; `mm_channel.cpp:CMD_SET_MODE` therefore replies ST_OK before
  any switch. `loop()` applies the pending switch at the next boundary.
  SuperB side: `src/superb/main.cpp:handleModeSet` — on ST_OK prints
  "Switched to \<mode\>. Buses were quiesced first."
- Layer: Interfacing — mode-manager handoff.
- Evidence: VERIFIED (both sides read; the deferral is even documented
  in the M2 comment as "accepted, not yet switched").
- Trigger / worst case: nearly every web SET_MODE arrives inside a mode
  loop (ELM pump, MITM/GW loop), so the 1-iteration delay is the norm,
  not the exception. In an ELM **ATMA monitor session**
  (`mode_elm.cpp:monitor()`, which never returns to the manager loop
  until break/timeout/user-break), the pending switch **never lands at
  all** while the monitor runs — yet SuperB already told the user the
  switch happened. A second in-pass SET_MODE silently overwrites
  `pendingMode` (latest-wins, no notice), so the first accepted switch
  is lost without any error.
- Blast radius: `mode_manager.cpp:requestMode/reacquire/loop/switchTo`;
  `mm_channel.cpp:CMD_SET_MODE`; SuperB `handleModeSet`, `/api/status`
  (reads `m2status.mode`, refreshed only on page fetch — see N10);
  any SuperB handler that sends a follow-up mm command assuming the
  new mode.
- Correction (Tier B plan — mode-manager handoff / bus-quiescing):
  root cause is a single ST_OK conflating accept vs completion with no
  sequence/ack-back. Options: (a) M2 replies ST_OK only after the switch
  lands (requires the divert path to defer the *reply* until the
  boundary — careful: reply must not be sent from inside the old mode's
  pass); or (b) add a switch-sequence/pending flag to `CMD_GET_STATUS`
  and have SuperB poll until `mode == requested` before claiming
  success, with a timeout message ("switch pending — monitor session
  active") for the ATMA case; or (c) make the ELM monitor loop check
  `hasPending` and exit promptly on a pending switch. What breaks if
  done wrong: replying from inside a pass reintroduces the
  quiesce-break the deferral was built to prevent; changing monitor
  exit semantics affects app break behaviour. Verification: sim test —
  SET_MODE during ATMA returns ST_OK, monitor exits or status shows
  pending, and a subsequent GET_STATUS shows the new mode; plus a
  double-SET_MODE test asserting either both applied in order or the
  first is explicitly superseded.

### M9 — SuperB cannot send mm commands `0x1A–0x28`: no web path to capability escalation, filters, ISO-TP, K-line, or discovery
- Location: M2 `src/m2/mm_channel.h` defines `CMD_TXSCHED_* (0x1A–0x1D)`,
  `CMD_FILTER_* (0x1E–0x20)`, `CMD_BUS_STATS (0x21)`,
  `CMD_ISOTP_CFG (0x22)`, `CMD_KLINE_* (0x23–0x24)`,
  `CMD_DISCOVER_* (0x25–0x27)`, `CMD_CAP_GRANT (0x28)`. SuperB
  `src/superb/main.cpp:94-175` enum jumps from `0x19` to `0x29`; grep
  confirms no sender for any of them.
- Layer: Interfacing — M2↔SuperB command set.
- Evidence: VERIFIED (enum diff + grep for senders).
- Trigger / blast radius — this is the sharp edge: M2 `capgate.cpp`
  defaults are UDS=`ALLOW_TRANSMIT`, MITM=`READ_ONLY`,
  GATEWAY=`ALLOW_TRANSMIT`. M2 `mode_uds.cpp:mmTx` enforces `grantFor()`
  (0x11/0x14/0x2E/0x28/0x85/0x86→`DIAGNOSTIC_WRITE`,
  0x2F→`ACTUATOR_CONTROL`); `mode_gateway.cpp:addFromPayload` requires
  `DIAGNOSTIC_WRITE` for MODIFY maps; `mode_mitm.cpp:mmRuleAdd`
  requires `ALLOW_TRANSMIT` for MODIFY rules. A web-only user (no USB
  console for `cap grant`) therefore gets ST_ERR on: every UDS write
  from `/uds`, every gateway MODIFY map (SuperB reports "missing
  grant/arm" with no web remedy), and every MITM MODIFY rule — while
  the GUI presents those controls as usable. Separately, the shared
  busfilter table, ISO-TP defaults, K-line init, and discovery are
  console-only with no GUI indication of that.
- Correction (Tier B plan — spans version pairing + capability grants):
  either expose `CMD_CAP_GRANT` in the SuperB enum + a gated UI (ADMIN
  role, with the M2's upward-only/ceiling semantics and a visible
  current-grant readout — note `capgate.cpp:escalate()` silently no-ops
  for modes ≥8, so the UI must display the *returned* grant, not the
  requested one), or document the console-only escalation step on each
  affected page. What breaks if done wrong: a web grant button without
  the M2 ceiling/mode-reset semantics would imply a durable privilege
  that resets on every mode switch (`switchTo`→`enterMode`).
  Verification: web-only flow — UDS mode → grant → 0x2E succeeds; mode
  switch → grant resets → 0x2E refused again; gateway MODIFY succeeds
  only post-grant.

### M10 — UDS mm (web) path skips the console's repeat-identical arm-confirm for destructive services
- Location, M2 side: console `mode_uds.cpp:sendRaw()` gates 0x11/0x2E
  through `confirmGate()` (stage, then require the *identical* command
  within 10 s, `:284-313`); `mode_uds.cpp:mmTx()` (`:852-891`) applies
  only `capgate::require()` + the 0x34/0x36/0x37 raw refusal — no
  `confirmGate` call. SuperB side: `handleUdsSend` requires only a
  single web checkbox for 0x11/0x2E, and no confirm at all for
  0x14/0x28/0x85/0x86 (DIAGNOSTIC_WRITE) or 0x2F (ACTUATOR_CONTROL).
- Layer: Mode/application + Interfacing — UDS destructive sequencing.
  Spec: ISO 14229-1 services (numbers as in code; standard text not
  fetched in this pass — see "Could not verify").
- Evidence: VERIFIED (both paths read; `grep confirmGate` finds no
  `mmTx` call site). PROG is *not* similarly exposed:
  `mode_prog.cpp:mmTx` requires live arm + power attestation for
  0x11/0x2E/0x31/0x34/0x36/0x37 — the asymmetry is UDS-specific.
- Trigger: one checked box + one POST from any OPERATOR web session
  executes ECUReset / WriteDataByIdentifier /
  ClearDiagnosticInformation / CommunicationControl /
  ControlDTCSetting; a CSRF-style or mistaken single click has no
  second step. (Web auth role is the only gate, and `requireRole`
  passes outright when auth is unconfigured —
  `src/superb/main.cpp:1159-1166` setup mode.)
- Blast radius: `mode_uds.cpp:mmTx/sendRaw/confirmGate/grantFor`;
  SuperB `handleUdsSend/handleUdsSession` (session 0x10 is not
  confirm-gated on either path — read-only side, fine).
- Correction (Tier B plan — destructive sequencing, plan only): root
  cause is two unequal confirm policies for the same services.
  Candidate: apply `confirmGate` on the mm path too (stage on first
  `CMD_UDS_TX` for 0x11/0x2E, execute only on an identical repeat
  within 10 s), with the SuperB page rendering the staged state and
  re-posting identically (mirroring the existing gateway arm-confirm
  page pattern, `handleGwMapAdd`/`handleGwMapAddConfirm`); extend the
  same treatment to 0x14/0x28/0x85/0x86/0x2F or justify their
  exclusion. What breaks if done wrong: a naive repeat requirement
  breaks scripted single-shot diagnostic flows and the
  tester-present/session flows if applied to 0x10/0x3E; the staged
  state must be per-service and must not survive a mode switch.
  Verification: single web 0x2E → staged, no bus TX (logic-analyser /
  sim assertion); identical repeat <10 s → executes; different
  payload or >10 s → re-stages; console behaviour unchanged. Note the
  companion console bug M37 (truncation before confirm) must be fixed
  in the same review, or the shared confirm helper will inherit it.

### M11 — UDS_TX timeout skew: SuperB gives up at 800 ms, M2 waits 1000 ms (+ ISO-TP multi-frame time)
- Location: SuperB `mmcTransact` default `timeoutMs = 800`
  (`src/superb/main.cpp:1014`, used by `udsSendRaw` with no override);
  M2 `mode_uds.cpp:transact()` default `timeoutMs = 1000` plus
  `requestMulti(…, 200 ms)` inter-response gap. PROG paths already
  carry longer timeouts (DL/DONE 3000 ms, chunk 8000 ms) — the UDS path
  is the outlier.
- Layer: Interfacing — M2↔SuperB timing.
- Evidence: VERIFIED for both timeout constants; that a legitimate ECU
  reply can exceed 800 ms (P2\* / multi-frame) is INFERRED (ISO 14229-1
  P2\* timing — no standard text fetched in this pass; bench capture
  or the standard clause would settle it).
- Trigger: slow ECU (wake-up, multi-frame DTC/VIN list) → SuperB
  reports "M2 did not answer" while the M2 is still waiting; when the
  M2 reply finally arrives, SuperB `handleReply` drops it
  (`pending.active == false`), so the transaction is lost even though
  the bus work completed. Compounding: every `pwr::poll` voltage fetch
  and `linkrep::poll` event send can block the SuperB loop up to
  800 ms; during that window app TX is not pumped except inside
  `pumpBeeRx` in the transact loop, so a flooded Bee link can overrun
  the 1024-byte SuperB RX buffer — INFERRED, not bench-proven.
- Blast radius: SuperB `mmcTransact/udsSendRaw/pwr::fetchVolt/
  linkrep::send`; M2 `mode_uds.cpp:transact/mmTx`.
- Correction (Tier A sketch): give `udsSendRaw` a 3000–5000 ms
  transact timeout (matching the PROG precedent) and surface a
  distinct "M2 answered late / ECU slow" state instead of "M2 did not
  answer" where the reply arrives after timeout; alternatively have the
  M2 report progress. Verify in sim with a delayed-responder ECU:
  reply at 900 ms and at 2500 ms both surface to the web UI.

### M12 — Shared busfilter gates SWCAN RX but never CAN0 RX in gateway/MITM: a stale table silently drops one leg only
- Location: `src/m2/swcan.cpp:getFrame()` — when `bypassFilter == false`
  and the table is non-empty, non-matching SWCAN frames are dropped
  and counted (`noteDropped(SWCAN)`). Callers: gateway
  (`mode_gateway.cpp:loop` → `swcan::getFrame(f)`, bypass defaults
  false), M2RET, ISO-TP paths. ELM monitor passes `bypassFilter = true`
  (vA23 F7, CAN-monitor parity). **But** gateway `handleRx` for CAN0
  frames and MITM `pumpBus/handleFrame` never call
  `busfilter::accept()` at all — only `idMatch()` for their own
  rules/mappings.
- Layer: Interfacing — bridging.
- Evidence: VERIFIED (grep for `busfilter::accept` callers: `isotp.cpp`,
  `j1850.cpp`, `kline.cpp`, `mode_m2ret.cpp`, `swcan.cpp` — gateway
  and MITM absent; `switchTo` clears no filter table, so a table set
  in one mode persists into the next).
- Trigger: any filter entry left in the table (console `FILTER_ADD` —
  the only path, per M9) makes gateway SWCAN→CAN frames vanish while
  CAN→SWCAN frames flow, and makes M2RET SWCAN frames vanish while
  native CAN frames flow — with no per-mode indication; the ELM
  monitor's F7 bypass fix does not extend to gateway.
- Blast radius: `swcan.cpp:getFrame`;
  `mode_gateway.cpp:loop/handleRx`;
  `mode_mitm.cpp:pumpBus/handleFrame`;
  `busfilter.cpp:accept/add/clear`; `mode_manager.cpp:switchTo` (no
  table reset).
- Correction (Tier A sketch): pick one documented semantics and
  enforce it in both legs — either gateway/MITM explicitly bypass the
  shared table (like the ELM monitor, with a comment) or explicitly
  apply `accept()` on the CAN leg too — and clear or re-scope the
  table on mode switch (or at least surface "filter table non-empty"
  in gateway/MITM status). Verify: with a filter installed, gateway
  forwards symmetric test frames on both legs or drops both legs
  identically, and the drop is visible in gateway stats, not only
  SWCAN busstat.

### M13 — ELM/STN raw-hex and STPX transmit any UDS service, bypassing UDS/PROG gates
- Location: `src/m2/mode_elm.cpp:obdRequest` (~1770-1830),
  `obdCan` (~303-390), `stpxExec` (~1402-1500); `mode_elm.cpp:1813-1820`
  (only gate in `obdRequest`).
- Layer: Mode/application — ELM/STN. Spec: ISO 14229-1 services
  0x11/0x14/0x2E/0x2F/0x31/0x34/0x36/0x37 (UNVERIFIED against standard
  text; service numbers as in code).
- Evidence: VERIFIED (code). `obdRequest` gates only first bytes
  `0x04`/`0x08` to `ALLOW_DIAGNOSTIC_WRITE`; every other first byte
  falls through to `obdCan`/`obdJ1850`/`obdKline`, which call
  `isotp::requestMulti` / `kwpService` with caller-supplied bytes and
  no `grantFor()`, no `confirmGate`, no arm/power/configured check.
  `stpxExec` has no `capgate::require` at all and transmits
  caller-chosen TX ID + payload via `isotp::transmit`. ELM/STN default
  grant is already `ALLOW_DIAGNOSTIC_WRITE` (`capgate.cpp:28-29`), so
  no escalation is even needed.
- Trigger: in ELM or STN mode, send a hex line such as `34…` / `11…` /
  `2E…`, or `STPX h:… d:…`, from any Bee-link app. The ECU still
  enforces session/security, but the M2-side policy is gone.
- Blast radius: `mode_elm.cpp:obdRequest`, `obdCan`, `obdJ1850`,
  `obdKline`, `stpxExec`, `stpx` DATA> path (`handleLine` stpxPend
  branch); contrast the gated paths `mode_uds.cpp:sendRaw` (0x34/0x36/
  0x37 refused, 0x11/0x2E confirm-gated) and `mode_prog.cpp:mmTx`
  (armed+power). Also `mode_slcan.cpp:parseTx` and
  `mode_m2ret.cpp` GVRET TX are raw-frame paths with the same property
  (see N31).
- Correction (Tier B plan): first decide with Marcus whether ELM/STN
  are intentionally unrestricted — if yes, correct
  `docs/SAFETY_REVIEW.md` §10 and `mode_elm.h` to state the UDS/PROG
  gates are mode-local, not system-wide, and stop; if no, add a single
  transport-side service gate in `obdCan`/`obdKline`/`stpxExec`
  reusing the `uds::grantFor`-equivalent mapping + confirm for
  0x11/0x2E + refusal of raw 0x34/0x36/0x37 outside PROG's engine,
  applied identically to console, mm-adjacent, and STPX DATA> paths.
  Verify: sim tests sending `11`, `2E`, `34` via ELM hex, STPX, and
  UDS console/mm all refuse identically; regression-check Torque-style
  `01 0C` still passes. If done wrong, Torque/FORScan break (false
  refusal of legitimate OBD) or the gate is bypassed via J1850/K-line
  fall-through — test all three transports.

### M14 — TX-scheduler slots transmit in any mode, with no capgate, and survive mode switches — including into PROG
- Location: `src/m2/txsched.cpp:fire` (~30-60), `add` (~70-85);
  `src/m2/mode_manager.cpp:consoleTxsched` (~1245-1340),
  `mmTxschedAddCb` (~262-290), `ModeManager::loop` (~1136-1138,
  `txsched::poll()` after the mode loop);
  `src/m2/mode_manager.cpp:switchTo` (~1055-1100, no `txsched::clear`).
- Layer: Mode/application — shared transport service.
- Evidence: VERIFIED (code). Neither console add, mm add, nor `fire()`
  calls `capgate::require`. `fire()` transmits whenever
  `busstat::present(bus)` — i.e. whenever the current mode happens to
  hold that bus. `switchTo` never clears user TX slots (only OBD2's
  own callback-only slot is removed by `obd2::exit`/`stopPoller`). So
  a slot added in M2RET keeps firing after a switch to MITM (default
  `READ_ONLY`), UDS, or PROG mid-flash.
- Trigger: add a periodic TX slot (`txsched add 0 7DF …` or mm
  `CMD_TXSCHED_ADD`), switch modes, observe frames on the new mode's
  bus.
- Blast radius: `txsched.cpp:fire/poll/add`,
  `mode_manager.cpp:consoleTxsched`, `mmTxschedAddCb`,
  `mmTxschedCtlCb`, `switchTo`,
  `mode_obd2.cpp:slotArm/slotRemove` (the one well-behaved owner).
- Correction (Tier B plan — bus activity during safety-critical
  modes): (1) require `ALLOW_TRANSMIT` on add/start (console + mm),
  (2) on `switchTo`, either clear TX-enabled slots or suspend them and
  require explicit re-start in the new mode (decide; OBD2's
  callback-only slot must be exempt by `txEn==false`), (3) suppress
  firing while current mode is PROG (or while a PROG download is open)
  even for pre-existing slots. Verify: slot added in M2RET stops at
  switch to PROG and does not resume silently on switch back; OBD2
  poller still works; MITM READ_ONLY mode cannot be made to transmit
  via a pre-added slot. If done wrong: legitimate scheduled polling
  breaks, or slots are lost without notice — surface the
  clear/suspend in `txsched list` and on the console.

### M15 — `busAcquire()` in UDS/PROG/OBD2 (and entry in MITM/Gateway/Harness) ignores `canBegin` failure and claims the bus anyway
- Location: `src/m2/mode_uds.cpp:71-82`,
  `src/m2/mode_prog.cpp:101-110`, `src/m2/mode_obd2.cpp:69-80` (all
  `busUp = true` unconditionally); `src/m2/mode_mitm.cpp:begin`
  (~327-328), `src/m2/mode_gateway.cpp:begin` (~499, CAN0 only — SWCAN
  failure is warned), `src/m2/vharness.cpp:begin` (~175-190).
- Layer: Mode/application — driver/HAL boundary as used by modes.
- Evidence: VERIFIED (code + vendored source). `modes::canBegin0/1`
  (`mode_manager.cpp:2755-2787`) return `Can0.begin(baud,255)!=0` and
  set the begun flag only on success — the ELM path honours this
  (`mode_elm.cpp:busActivate`, comment "G2: honor the begin() result").
  UDS/PROG/OBD2 discard the return, set `busUp=true`, and install RX
  filters on a possibly un-synced controller. Vendored
  `lib/due_can/src/due_can.cpp:init` returns 0 on WAKEUP timeout
  *after* `enable()` has run, so a "failed" controller can be left
  enabled yet un-synced while the mode believes it owns it; subsequent
  `busAcquire` short-circuits on `busUp` and never retries, and
  `busRelease`→`canEnd` no-ops because the manager flag is false.
  Result is silent NO DATA, not an init error.
- Trigger: CAN init failure / no-sync at the configured baud (e.g.
  wrong baud for the vehicle, bus fault), then any UDS/PROG/OBD2
  command.
- Blast radius: `mode_uds.cpp:busAcquire/transact`,
  `mode_prog.cpp:busAcquire/txService`,
  `mode_obd2.cpp:busAcquire/detectOnce/pollPid/dtcScan` (detect flips
  baud but never sees the init failure), `mode_mitm.cpp:begin/mmCfg`,
  `mode_gateway.cpp:begin/mmCfg`, `vharness.cpp:begin`; contrast
  `mode_elm.cpp:busActivate`, `mode_manager.cpp:enterM2RET` and
  `mmSetCanBaud` (all honour the return).
- Correction (Tier A sketch, narrow, non-destructive): mirror ELM:
  `bool ok = modes::canBegin0(baud); if (!ok) return false;` before
  setting `busUp`/installing filters, in all three `busAcquire`
  functions; MITM/Gateway/Harness `begin()` should set `active` only
  for legs that began and warn + refuse bridging on a failed leg (or
  at minimum report which leg failed in status). Verify in sim by
  forcing `begin` failure (sim shim) and asserting `busUp==false`, a
  retry on next command, and no stale `busstat present`.

### M16 — SLCAN: extended-frame RX is dead (all mailboxes standard-only), and TX is attempted when the channel is closed
- Location: `src/m2/mode_slcan.cpp:doOpen` (~74-88,
  `setRXFilter(f,0,0,false)` for all 7), `parseTx` (~110-145, no
  `open_` check), `handleLine` `S` case (~205-212, replies `z` even if
  reopen fails).
- Layer: Mode/application — SLCAN (Lawicel dialect; Lawicel reference
  not fetched — UNVERIFIED against dialect doc, VERIFIED against code
  + due_can).
- Evidence: VERIFIED (code + vendored source).
  `CANRaw::_setFilterSpecific` (`lib/due_can/src/due_can.cpp:1386-1395`)
  sets the mailbox ID/mask with the `extended` flag; the M2RET/ELM/
  Gateway promiscuous pattern is mailboxes 0-2 extended + 3-6 standard
  (`mode_m2ret.cpp:setPromiscuousMode`). SLCAN sets all 7 standard, so
  no mailbox accepts an extended frame — `emitFrame`'s `T…` path is
  unreachable on RX even though TX of `T…` works (TX uses a separate
  mailbox). Separately, `parseTx` checks only the capgate, not `open_`:
  a `t/T/r/R` before `O`, or after `C`, still calls `Can0.sendFrame`
  on a disabled controller. The `S` handler calls `doClose();
  doOpen();` then replies `z` unconditionally, masking a failed reopen.
- Trigger: open SLCAN, send an extended frame on the bus (never
  emitted); or send `t…` before `O`.
- Blast radius: `mode_slcan.cpp:doOpen/doClose/parseTx/handleLine/
  loop/pollAll/emitFrame`; contrast `mode_m2ret.cpp:setPromiscuousMode`,
  `mode_elm.cpp:busActivate` (0-2 ext, 3-6 std).
- Correction (Tier A sketch): in `doOpen`, copy the promiscuous
  pattern (0-2 ext, 3-6 std); in `parseTx`, `if (!open_) return false;`
  (BEL reply, matching the existing error path); in the `S` handler,
  reply `z` only if `doOpen()` succeeded (and `S` when closed should
  only stage the speed, as it does today, without claiming success for
  a bus it did not open). Verify: sim test with an extended frame
  queued on CAN0 is emitted as `T…`; TX before `O` yields BEL and no
  `sendFrame`.

### M17 — Harness simulator answers on CAN1 without the selfcheck gate; only `runSuite` is gated
- Location: `src/m2/vharness.cpp:loop` (~191-195, `pumpSim()`
  unconditionally when `begun`), `pumpSim` (~90-135), `runSuite`
  (~220-225, gated on `loopbackOk`), `begin` (~175-190, no selfcheck).
- Layer: Mode/application — HARNESS confinement.
- Evidence: VERIFIED (code). `loop()` calls `pumpSim()` whenever
  `begun`, regardless of `loopbackOk`. `pumpSim` answers any
  single-frame `0x7E0` request on CAN1 for OBD `01 0C` (fake RPM),
  `09 02` (fake 20-byte VIN), `22 F190` (fake DID), and any other
  `0x22` DID (fake NRC 0x31). The selfcheck (`txMarker` both
  directions) gates only `runSuite`. `docs/SAFETY_REVIEW.md` §14.2
  and `docs/OVERVIEW.md` HARNESS row describe the mode as "refused
  without selfcheck" / loopback-only — true for the suite, false for
  the always-on simulator.
- Trigger: enter HARNESS mode (see M18 — even by button cycle) with
  CAN1 wired to anything other than the loopback pair; any `0x7E0`
  request on CAN1 gets a fabricated ECU answer.
- Blast radius: `vharness.cpp:loop/pumpSim/txCan1/txMulti/begin/exit`,
  `mode_manager.cpp:enterHarness/exitHarness/loop` dispatch,
  `mmHarnessRunCb` (`mode_manager.cpp:594-600`, correctly gated via
  `runSuite`).
- Correction (Tier B plan — confinement is a safety property): (1)
  gate `pumpSim` on `loopbackOk` (require a passing `selfcheck()` in
  this session before any answer, re-checked after every re-entry),
  (2) require an explicit console/mm `harness selfcheck` step before
  `loop()` answers, not just before `runSuite`, (3) correct SAFETY
  §14.2/OVERVIEW wording to match the implemented gate, (4) verify:
  HARNESS entry alone produces zero CAN1 frames; after failed
  selfcheck, a `0x7E0` probe on CAN1 gets nothing; after passing
  selfcheck, scripted answers appear. If done wrong, the sim stops
  answering its own suite — the suite must run selfcheck first in the
  same session (already its contract).

### M18 — Button short-press cycles into PROG and HARNESS with no confirmation, and merely passing through PROG destroys MITM rules + gateway mappings
- Location: `src/m2/mode_manager.cpp:pollButton` (~1145-1195, cycles
  to next implemented mode, all 10), `enterProg` (~1015-1030,
  `mitm::suspendRules()` + `gateway::suspend()` unconditionally),
  `mode_mitm.cpp:suspendRules`, `mode_gateway.cpp:suspend`.
- Layer: Mode/application — mode_manager + PROG safety.
- Evidence: VERIFIED (code). Button cycle has no mode exclusion:
  OBD2 → PROG → GATEWAY → SLCAN → HARNESS are all one press away.
  `enterProg` clears both tables on every entry, with no restore, even
  if the user only cycles through PROG to reach another mode or enters
  PROG by accident and immediately leaves. `docs/OVERVIEW.md` §1 and
  `docs/SAFETY_REVIEW.md` §2 describe the suspend as a PROG-entry
  property, but neither warns that button cycling triggers it.
- Trigger: one short Button1 press from OBD2 while MITM rules or
  gateway mappings are configured.
- Blast radius: `mode_manager.cpp:pollButton/requestMode/switchTo/
  enterProg`, `mode_mitm.cpp:suspendRules/console` (re-add is manual),
  `mode_gateway.cpp:suspend/clearSuspended`.
- Correction (Tier B plan — mode-switch safety interlock): (1) exclude
  PROG and HARNESS from button cycling (console/mm only), or require
  a long-press + console confirm for them, (2) defer the MITM/gateway
  suspend until the first destructive PROG step is armed (or snapshot
  the tables on PROG entry and restore only on a clean PROG exit
  without any destructive step — decide explicitly; the current
  no-restore rule exists to prevent a loaded-gun restore, so any
  restore must be opt-in and loudly reported), (3) verify: button
  cycling never lands in PROG/HARNESS and never clears tables;
  console/mm PROG entry still suspends as documented. If done wrong,
  users lose the quick button path they rely on, or a restore re-arms
  a bridge during a flash — test the cycle ring end-to-end.

### M19 — mm autodet path quiesces buses synchronously inside the mode loop, bypassing the vA19 deferred-switch protection
- Location: `src/m2/mode_manager.cpp:mmAutodetStartCb` (~572-580:
  `quiesceBuses(); autodet::start(); reacquire();`),
  `ModeManager::loop` (~1115-1145, `inModeLoop` set only around the
  mode dispatch, cleared before `txsched::poll` etc.),
  `consoleAutodetect` (~1936-1951, safe: runs from `pollSerialConsole`
  before `inModeLoop`).
- Layer: Mode/application — mode_manager + autodet.
- Evidence: VERIFIED (code). `requestMode`/`reacquire` defer when
  `inModeLoop` is true, precisely so "the old mode's loop [does not]
  keep running the rest of that pass on buses the new mode now owns"
  (`mode_manager.h` F1 comment). But `mmAutodetStartCb` calls
  `quiesceBuses()` immediately — it is dispatched from inside a mode
  loop (ELM/UDS/PROG pump divert, or the monitor loop's divert) — and
  only the *reacquire* is deferred. Between the scan's end and the next
  loop boundary, the interrupted mode's pass continues with its buses
  released and its ownership flags stale (ELM `canActive`/`swcanActive`,
  UDS/PROG `busUp` are not cleared by `quiesceBuses`, which works on
  manager flags + driver releases directly). The console path does not
  have this hole (it runs outside the mode loop).
- Trigger: web GUI autodet start while any mode loop is running (e.g.
  during an ELM monitor session, whose divert pump handles mm frames).
- Blast radius: `mode_manager.cpp:mmAutodetStartCb`, `quiesceBuses`,
  `reacquire`, `loop`, `mode_elm.cpp:monitor` (mm divert inside the
  monitor loop), `autodet.cpp:start` (blocking scan, seconds).
- Correction (Tier B plan — bus-quiescing logic): make the mm autodet
  path defer *both* quiesce and reacquire to the loop boundary (queue
  a pending autodet action, run it between passes like a pending
  switch), or document + enforce that mm autodet is refused while
  `inModeLoop` with a retry-after-boundary status. Verify: mm autodet
  during a monitor session leaves the monitor's buses untouched until
  the session breaks, then runs, then re-enters cleanly; console
  autodet behaviour unchanged. If done wrong, the scan runs against a
  half-released bus set or the mode resumes on a bus it no longer owns.

### M20 — PROG mm paths: raw TX skips the `configured` interlock, and chunk upload never re-checks the arm
- Location: `src/m2/mode_prog.cpp:mmTx` (~845-885, armed+power only),
  `mmData`/`feedChunk` (~429-455, `state != ST_DOWNLOADING` only),
  `mmDownload` (~920-935, all four checks), console
  `download`/`done` (~780-830, armed+power+configured for download,
  armed only for done), `ARM_MS = 120000` (~32).
- Layer: Mode/application — PROG (ISO 14229-1, UNVERIFIED against text).
- Evidence: VERIFIED (code). `mmDownload` correctly requires
  active+configured+armed+power. `mmTx` requires armed+power for
  0x11/0x2E/0x31/0x34/0x36/0x37 but never checks `configured` — so a
  web client that arms + attests power without ever setting bus/tx/rx
  can still reset/write/download via the raw path to the default
  `7E0/7E8`. Separately, once `ST_DOWNLOADING` is reached,
  `feedChunk` checks only state: the 120 s arm can expire mid-upload
  (large image, slow chunks, each within the 30 s chunk watchdog) and
  flashing continues to `ST_STREAM_DONE`/`mmDone` (which checks armed
  again — but by then the bytes are already in the ECU; `mmDone`
  refusing only blocks `0x37`, not the written blocks).
- Trigger: (a) mm arm + power attestation, no `mmCfg`, then mm raw
  `0x11`; (b) start a download at t=0, feed chunks slowly for >120 s,
  observe chunks still accepted.
- Blast radius: `mode_prog.cpp:mmTx/mmData/feedChunk/mmDone/mmDownload/
  mmArm`, `mode_manager.cpp:mmProgTxCb/mmProgDataCb/mmProgDownloadCb/
  mmProgArmCb`, console `prog key/erase/download/done/reset`
  (correctly gated — the mm path is the outlier).
- Correction (Tier B plan — destructive arming/sequencing): (1) add
  `configured` to `mmTx`'s destructive branch, (2) re-check armed (and
  power) in `feedChunk` on every chunk, or replace the wall-clock arm
  with a download-session token that is created by `mmDownload` and
  invalidated on abort/timeout, (3) decide the policy for an arm
  expiring mid-stream (abort with best-effort `0x37` vs. finish the
  current block then refuse the next — the abort path already exists
  in `abortTransfer`), (4) verify: unconfigured mm TX refused; chunk
  after arm expiry refused/aborts loudly; a normal fast upload is
  unaffected. If done wrong, legitimate long uploads abort spuriously
  (tune the token to the download, not the 120 s arm) or a mid-stream
  abort bricks a half-flashed ECU — the abort must still attempt
  `0x37` as today.

### M21 — OBD2 sweep (a txsched callback) runs outside `inModeLoop`, so a mode switch arriving mid-sweep executes synchronously mid-sweep
- Location: `src/m2/mode_manager.cpp:loop` (~1130-1145:
  `inModeLoop=false` before `txsched::poll()`),
  `src/m2/mode_obd2.cpp:sweep` (~245-275, pumps mm divert between
  PIDs), `pollPid` (~150-200, no `active`/`busUp` check before
  `isotp::requestMulti`), `stopPoller/slotRemove` (~320-335).
- Layer: Mode/application — mode_manager + OBD2.
- Evidence: VERIFIED (code, interleaving INFERRED, not bench-tested).
  `inModeLoop` guards only the mode-dispatch switch. `txsched::poll()`
  runs after it is cleared, and the OBD2 sweep slot's callback
  (`sweepTick`→`sweep`) pumps mm divert bytes between PID requests. A
  `SET_MODE` frame arriving during a sweep (sweeps last up to
  `nPids × 1000 ms`) therefore calls `switchTo` synchronously —
  including `exitObd2`/`busRelease` — while `sweep` continues iterating
  PIDs and `pollPid` transmits without checking `active`/`busUp`, on
  whatever bus the new mode now owns. This is the same quiesce-break
  the vA19 deferral was built to prevent, in the one path the deferral
  does not cover.
- Trigger: start the OBD2 poller, send mm `SET_MODE` from the web GUI
  mid-sweep.
- Blast radius: `mode_manager.cpp:loop/requestMode/switchTo`,
  `mode_obd2.cpp:sweep/pollPid/sweepTick/slotArm`,
  `txsched.cpp:poll/fire` (slot removal during `fire`'s iteration is a
  second, lesser hazard: `exitObd2`→`slotRemove` marks the slot unused
  while `fire` continues on its reference).
- Correction (Tier B plan — mode-switch/quiesce logic): (1) extend the
  guarded window to cover `txsched::poll()` (set `inModeLoop` around
  it, or make sweep's divert defer switches the same way), (2) add
  `active && running && busUp` guards at the top of `sweep`/`pollPid`
  so a sweep aborts cleanly if the mode was exited, (3) verify:
  SET_MODE mid-sweep either defers to the sweep end or aborts the
  sweep with no post-switch TX; the OBD2 slot is removed exactly once.
  If done wrong, sweeps stall forever on a deferred switch, or a
  switch is lost — test both the defer and abort variants.

### M22 — `quiesceBuses()` never restores TJA1051 S pins: silent mode leaks across mode switches
- Location: `src/m2/mode_manager.cpp:800-837` (omission);
  `src/m2/silent_pins.h:19-20,41-56`.
- Layer: Driver/HAL — transceiver control / resource handoff.
- Evidence: VERIFIED from current source. `quiesceBuses()` disables
  CAN controllers, sleeps SWCAN, releases J1850/K-line — but contains
  zero references to `silentpins`. The only `exit()` sites are M2RET
  listen-only toggle-off (`mode_m2ret.cpp:181`) and ELM monitor exits
  (`mode_elm.cpp:939,950,1000`, all verified present for
  break/timeout/count, plus SWCAN count/bus-released restores). Mode
  switches from inside a mode loop are deferred to the loop boundary
  (`mode_manager.cpp:1024-1031`), so the mid-monitor variant is
  mitigated — but the M2RET variant is not.
- Trigger: M2RET mode, GVRET SETUP_CANBUS with listen-only bit set →
  `silentpins::enter(which)` (`mode_m2ret.cpp:178`, S HIGH = silent)
  → mode switch to ELM/UDS/MITM/etc. `exitM2RET()` + `quiesceBuses()`
  leave S HIGH. Next mode's normal CAN TX is disabled at the
  transceiver: OBD requests get NO DATA, no ACKs, with no error
  indicating the transceiver is silent. Persists until M2RET is
  re-entered and listen-only toggled off.
- Blast radius: `mode_manager.cpp:800-837` (quiesce),
  `mode_manager.cpp:868` (`exitM2RET` — no S restore),
  `mode_m2ret.cpp:175-182`, `mode_elm.cpp:830` (monitor enter; its
  exits are correct, but a leaked HIGH from M2RET also defeats
  non-monitor ELM TX), `autodet.cpp:45-67` (its `weRaised` guard
  correctly refuses to clear another owner's S — which means a stale
  M2RET claim also survives autodet's quiesce+reacquire cycle).
- Correction (Tier B plan — touches quiesce logic): add S-pin restore
  to the quiesce path (exit both S pins as part of mode-exit ownership
  reset, since the exiting mode's silence claim dies with the mode);
  audit `silentpins::exit()` for the no-prior-enter case (currently
  drives LOW without `pinMode`, i.e. latch-only on an INPUT pin —
  harmless but should explicitly `pinMode(OUTPUT)` first for
  determinism). Verify: M2RET listen-only → switch to ELM → confirm a
  CAN OBD request transmits (scope S pin LOW after switch, frames on
  bus). Regression check: autodet's `weRaised` semantics unchanged
  (autodet is not a mode switch, quiesce is not involved there).

### M23 — Vendored MCP2515 `sendFrame()` has no return: SWCAN TX success is undefined behaviour
- Location: `.pio/libdeps/m2/MCP2515/src/MCP2515.cpp:369-372`
  (registry lib `macchina/MCP2515@0.3.1` actually built per
  `platformio.ini`); consumed at `src/m2/swcan.cpp:454-470`.
- Layer: Driver/HAL — SWCAN controller driver.
- Evidence: VERIFIED from the built lib source: `bool
  MCP2515::sendFrame(CAN_FRAME& txFrame) { EnqueueTX(txFrame); }` —
  falls off the end with no `return` (and `EnqueueTX` itself returns
  `void`, `MCP2515.h:82`). `swcan::sendFrame()` treats the garbage
  register as `ok`: `busstat::noteTx` vs `noteTxFail` and the CRTD tap
  (`if (ok) sdlog::canTapNote(...)`) are therefore both unreliable.
- Trigger: any SWCAN TX (M2RET GVRET SWCAN transmit, Gateway SWCAN leg).
  A successfully queued frame can be counted as failed (and omitted
  from the log), or a dropped frame counted as sent.
- Blast radius: `swcan.cpp:454-470`, `mode_m2ret.cpp:152`,
  `mode_gateway.cpp:171-175` (gateway drop accounting consumes this
  `ok`).
- Correction (Tier A sketch): do not trust the vendored return.
  Durable options: (a) vendor/patch the MCP2515 lib to `return true`
  from `sendFrame` (still weak — see M24), or (b) in
  `swcan::sendFrame`, replace the return-value check with an explicit
  post-state check (e.g. `Status()` TXREQ bits, public per
  `MCP2515.h:74`) and treat EnqueueTX's silent-drop cases as failure.
  Verify in sim + bench: burst TX with all 3 HW buffers busy, confirm
  TX-fail counter and CRTD tap agree with bus observation.

### M24 — Vendored MCP2515 software TX queue is dead code: frames dropped silently under burst TX
- Location: `.pio/libdeps/m2/MCP2515/src/MCP2515.cpp:770-790`
  (`EnqueueTX`).
- Layer: Driver/HAL — SWCAN controller driver.
- Evidence: VERIFIED from lib source logic. When all 3 HW TX buffers
  are busy, `EnqueueTX` takes the software-queue branch, which enqueues
  only `if (tx_frame_write_pos != tx_frame_read_pos)`. Positions start
  equal (empty, `InitBuffers`), and nothing ever makes them unequal
  from this branch (the HW-open branch bypasses the ring; `intHandler`
  TX branches advance `read_pos` only when `read != write`). So the
  queue can never accept its first frame: **every frame arriving while
  all 3 HW buffers are busy is silently dropped**. Full-vs-empty is
  additionally indistinguishable (mod-8 positions, no count).
- Trigger: sustained SWCAN TX exceeding 3 outstanding buffers
  (M2RET/Gateway forwarding bursts). Combined with M23, the drop is
  also misreported.
- Blast radius: same as M23, plus `swcan.cpp:454` (no swcan-side TX
  queue exists to compensate) and `MCP2515.cpp:808-853` (`intHandler`
  TX-drain branches, unreachable for queued frames).
- Correction (Tier A sketch): implement the TX queue in `swcan.cpp`
  (bounded ring with drop counter feeding `busstat::noteTxFail`,
  drained from `swcan::poll()` when `Status()` shows a free buffer),
  or patch the vendored `EnqueueTX` with a proper count-based ring.
  Verify: queue 10 frames back-to-back with a stalled bus, confirm 0
  silent drops (all accounted as queued or counted failures).

### M25 — MCP2515 error interrupt permanently kills SWCAN TX with no log and no recovery
- Location: `.pio/libdeps/m2/MCP2515/src/MCP2515.cpp:850-870`
  (`intHandler` ERRIF/MERRF); `src/m2/swcan.cpp:508-588`
  (`poll`/`recover` — never checks this state).
- Layer: Driver/HAL — SWCAN controller driver / error handling.
- Evidence: VERIFIED from lib + driver source. On ERRIF or MERRF,
  `intHandler` sets `running = 0` (re-init lines are commented out).
  `EnqueueTX` then returns immediately when `running == 0` — all TX
  silently dropped. The RX path in `intHandler` does not check
  `running`, so RX continues, masking the failure. `swcan::poll()`
  checks EFLG/TEC and unreadable registers, but never `running`
  (public field, `MCP2515.h:100`) or the ERRIF condition, so no
  `recover()` is triggered and no message is logged (the ERRIF/MERRF
  branches contain no logging).
- Trigger: any MCP2515 error interrupt (bus error, message error)
  during an acquired SWCAN session. TX dead until release/re-acquire;
  RX alive, so the session looks half-working.
- Blast radius: `swcan.cpp:508-588`, all `swcan::sendFrame` callers
  (M23 list), `mode_gateway.cpp` SWCAN leg, `mode_m2ret.cpp` SWCAN TX.
- Correction (Tier A sketch): in `swcan::poll()`, if `hw.running == 0`
  (or CANINTF ERRIF observed), log loudly and call `recover()` (Reset
  + re-Init restores `running = 1`). Verify: inject an error condition
  on bench, confirm TX resumes after recovery and the event is
  logged/counted.

### M26 — M2RET's shared `canSafeToDisable` flag + vharness's unchecked disable can drive Arduino 50/48
- Location: `src/m2/mode_m2ret.cpp:71,194,204,585-589`;
  `src/m2/vharness.cpp:178-179,201-202`.
- Layer: Driver/HAL — native CAN enable-pin safety (the
  `begin(baud,255)` invariant).
- Evidence: VERIFIED from current source. `due_can.h:55-56` defaults
  are `CAN0_EN 50`, `CAN1_EN 48`; `CANRaw::disable()`
  (`lib/due_can/src/due_can.cpp:467-472`) drives `enablePin` LOW when
  it is not 255. The manager's flags are per-controller and correct
  (`mode_manager.cpp:77-79,2707-2708,2755-2785`), and every other mode
  uses them (MITM/Gateway/UDS/OBD2 via `modes::canBegin/canEnd`; SLCAN
  guards on `open_`). But M2RET collapses both controllers into one
  global: `begin(can0Begun && can1Begun)` (`mode_manager.cpp:861`),
  and `applyCanBusConfig` sets the global `true` on *either* bus's
  successful begin (`mode_m2ret.cpp:194`), while the disable path
  (`:204`) checks only the global. The comment at `:199-203` ("cannot
  happen via the boot path") misses the GVRET path.
- Trigger (narrow, hence MAJOR not CRITICAL): M2RET entry with one
  controller's begin failed (e.g. GVRET SETUP_CANBUS with an
  unachievable speed on one bus — `set_baudrate` returns 0 for
  out-of-range prescale — while the other bus succeeds) → GVRET enables
  the good bus (global becomes true) → GVRET disable (word 0) for the
  failed bus → `disable()` on a never-begun controller drives Arduino
  50 (J1850_PWM_VPW, PB8) or 48 (PS_BUCK/BUCK_DIS, PC10) LOW. Vharness
  variant: `begin()` ignores both `begin()` returns
  (`vharness.cpp:178-179`) and `exit()` disables both unconditionally
  (`:201-202`); begin-failure there is near-unreachable (fixed 500
  kbaud init), so this half is defense-in-depth only. Note `switchTo()`
  always runs `exitHarness()` before `quiesceBuses()`
  (`mode_manager.cpp:1065+`), so vharness does not additionally leak
  controllers into quiesce — the vharness issue is only the unchecked
  disable.
- Blast radius: `mode_m2ret.cpp:71,171-205,585-589`,
  `vharness.cpp:175-205`, `mode_manager.cpp:848-861` (entry AND-gate
  that feeds the global).
- Correction (Tier B plan — pin-safety interlock logic): make M2RET's
  guard per-bus (two flags, set/cleared only by that bus's own
  begin/disable outcomes) and make `vharness::begin()` honour
  `begin()` returns (only disable begun controllers in `exit()`).
  Verify: partial-failure GVRET sequence on bench/sim — failed bus
  disable must be a no-op and must not move pins 50/48
  (scope/logic-analyser check); full-failure entry must leave
  `canSafeToDisable` false for both.

### M27 — Flashstore EFC wait has no timeout while IRQs are masked
- Location: `src/m2/flashstore.cpp:57-71` (`writePhysPage`).
- Layer: Silicon/peripheral + Driver/HAL — EFC1 flash writes.
  Tier B (internal-flash write path): plan only.
- Evidence: VERIFIED from source: `__disable_irq()`, latch writes,
  EWP command (`EEFC_FCR_FCMD(0x3)`), then
  `while (!(EFC1->EEFC_FSR & EEFC_FSR_FRDY)) {}` with no timeout, no
  FSR error-bit check (FLOCKE/CMDE), then `__enable_irq()`. The
  read-back verify after re-enable does catch ordinary failures
  (locked page, bad write) and `save()` correctly keeps the old slot
  active on failure (`flashstore.cpp:82-90,157-175`) — that part is
  sound. The gap is only the wedged-EFC case: if FRDY never sets, the
  device hard-hangs with IRQs masked (no SysTick, no watchdog recovery)
  until power cycle.
- Trigger: EFC fault that never completes a command (rare; ordinary
  command errors still set FRDY per the EFC completion model — that
  completion behaviour itself is UNVERIFIED against the datasheet
  here, see "Could not verify").
- Blast radius: all `flashstore::save` callers —
  `src/m2/profiles.cpp:225,258,286,377` (`save`,
  `updateSdIgnoreCd`, `updateLinkLogLevel`, `clearProfile`), reached
  via console `profile save` and mm persist callbacks
  (`mode_manager.cpp` mm ops). All are explicit user actions,
  consistent with `docs/FLASH_WRITE_POLICY.md` — no background-write
  violation found.
- Correction (Tier B plan): add a bounded FRDY poll (timeout in loop
  iterations, since SysTick is masked) that on expiry re-enables IRQs,
  reports failure loudly, and leaves `activeSlot` unchanged; also
  record FSR error bits (FLOCKE/CMDE) in the failure message. Verify:
  fault-injection review + a locked-page test if a bench lock-bit
  setup exists; never test by writing to a live device's code pages.
  What would resolve the datasheet question: SAM3X EFC section stating
  FRDY/error-bit behaviour on failed commands.

### M28 — UDS adopts ECU P2/P2\* but never sizes the first-response wait with them
- Location: `src/m2/mode_uds.cpp:141` `transact()` (default
  `timeoutMs=1000`), P2-adopt block inside `transact()` (0x50-response
  branch); `src/m2/isotp.h` `Config.p2InfoMs/p2StarMs`.
- Layer: Protocol/transport — UDS timing (ISO 14229-1).
- Spec: ISO 14229-1: 0x50 response bytes 2–3 = P2_server_max in **ms**,
  bytes 4–5 = P2\*_server_max in **10 ms units**; P2\* governs the
  window after NRC 0x78. (Units confirmed against secondary refs —
  Rust `uds_protocol`/`iso14229-1` docs stating 1 ms/count and
  10 ms/count; ISO text itself not fetched → units claim INFERRED,
  code behaviour VERIFIED.)
- Evidence: VERIFIED against current source. The P2 parse itself is
  correct (`p2` raw ms, `p2s = raw*10`, clamped to `uint16_t` width
  60000). But `p2InfoMs` is documented "INFORMATIONAL ONLY: it sizes
  nothing," and the only consumer of `p2StarMs` as a window is
  `isotp::requestMulti` when `timeoutMs==0` — and no UDS caller passes
  0 (defaults are 1000 ms console/mm, 5000 ms transfer-data, 500 ms
  TP). The adopted P2\* *does* extend the post-0x78 hold (`isotp.cpp`
  0x78 block) but *not* the initial window.
- Trigger: ECU whose P2_server_max >1000 ms that stays silent past
  1000 ms before its first response (or its first 0x78): UDS reports
  NO DATA even though the ECU is within its declared timing. Slow
  programming-session ECUs and routine-control waits are the realistic
  case.
- Blast radius: `mode_uds.cpp:141` `transact()` and all its callers:
  `:376` `sendRaw()` (1000 ms), `:852` `mmTx()` (1000 ms),
  `udsTransferExit()` (1000 ms), TP keepalive (500 ms, `loop()`);
  `isotp.cpp` `requestMulti()` `timeoutMs==0 → p2StarMs` path (dead
  for UDS today); `mode_prog.cpp:873` `mmTx()` (1000 ms, same pattern
  — PROG lane, flag to that lane's owner).
- Correction (Tier A sketch): in `transact()`, when a session-adopted
  P2 is known, size the initial window as `max(caller timeoutMs,
  adopted P2 + margin)` — or pass an explicit per-call config carrying
  adopted P2/P2\* into `requestMulti` instead of mutating the global
  default (which today leaks adopted timing into ELM auto-detect/STPX/
  discover callers that pass `nullptr`; see code comment at the adopt
  site). Also document that values >60000 ms (raw P2\* >6000)
  silently keep the old default rather than clamping to 60000.

### M29 — UDS `secLevel` is set by a seed response too, not only by a successful sendKey
- Location: `src/m2/mode_uds.cpp:413` (`secLevel = r0.data[1]` on any
  `0x67` response in `sendRaw()`).
- Layer: Protocol/transport — UDS SecurityAccess 0x27 (ISO 14229-1;
  0x27 remains a stub — no key algorithm, correctly documented).
- Spec: ISO 14229-1: 0x67 + *odd* subfunction = seed response; 0x67 +
  *even* subfunction = sendKey positive response (unlock). Only the
  even case evidences unlock.
- Evidence: VERIFIED against current source: the branch checks
  `buf[0]==0x27 && r0.data[0]==0x67` with no subfunction-parity check.
  (The TX-side log redaction at `transact()` *does* check parity —
  `(svc[1]%2)==0` — proving the distinction is known elsewhere in the
  same file.)
- Trigger: console `uds 27 01` (requestSeed) with a positive response
  prints "security level now 0x01" and `uds sec` reports 0x01, implying
  level 1 unlocked when nothing was unlocked. The reverse error also
  exists: a seed response for level 3 (`27 03` → `67 03`) reports level
  0x03.
- Blast radius: `mode_uds.cpp:413` `sendRaw()` 0x27 branch; `:743`
  `uds sec` display (reads `secLevel`); `:61`/`648`/`674`
  session-timeout/mode-entry resets (correct, keep); `mmTx()` (does
  *not* update `secLevel` at all — GUI 0x27 success leaves `secLevel`
  stale at 0, the opposite divergence from the console path).
- Correction (Tier A sketch): set `secLevel` only when `r0.data[1]`
  is even (sendKey positive); on odd subfunctions print "seed
  received, not unlocked" and leave `secLevel` unchanged. Mirror the
  same rule into `mmTx()` or explicitly document that `mmTx` never
  updates `secLevel`. Severity is MAJOR (misleading security state;
  no enforcement bypass today because `capgate` never consults
  `secLevel` — but any future gate that does would inherit a
  false-unlocked state).

### M30 — Tester-present interval may exceed the S3 session timeout, spuriously killing the session and `secLevel`
- Location: `src/m2/mode_uds.cpp:61` `SESSION_TIMEOUT_MS=5000`;
  `:648` session-timeout block in `loop()`; console `tp` clamp
  100–10000 ms; `:889-898` `mmCfg()` (no clamp at all, `uint16_t tpMs`
  up to 65535).
- Layer: Protocol/transport — UDS session handling (ISO 14229-1
  S3_server ≈ 5000 ms, secondary-ref confirmed).
- Evidence: VERIFIED against current source. `lastActivity` is
  refreshed only by `transact()` (TP included), so with TP at 10000 ms
  (console-legal) or 60000 ms (mm-legal), the 5000 ms check fires
  between keepalives: local `session` resets to 0x01 and `secLevel`
  to 0 while the user believes TP is maintaining the session. Default
  TP 2000 ms is safe, which is why this hides.
- Trigger: `uds tp 10000` (or GUI TP >5000 ms) in a non-default
  session, then ~5 s of no other traffic.
- Blast radius: `mode_uds.cpp:61`, `:648`, console `tp` branch,
  `:889` `mmCfg()`; `mode_uds.cpp:31` `secLevel` (collateral reset);
  SuperB GUI TP control (accepts mm range unchecked).
- Correction (Tier A sketch): clamp TP interval to < S3 on both paths
  (e.g. console 100–4000 ms, `mmCfg` same, reject or clamp with a
  message); and/or make the timeout check TP-aware (`now - lastTp <
  tpIntervalMs` while `tpEnabled` suppresses the local reset). Prefer
  the clamp — it also matches the ECU's own S3, which TP at 10 s would
  violate on the wire too.

### M31 — K-line fast init ignores `ATIIA` target address (hardcoded 0x33); slow init honours it
- Location: `src/m2/kline.cpp:363` `initFast()`, `:380`
  `sc[4] = {0xC1, 0x33, 0xF1, 0x81}`, `:386` `tgtAddr = 0x33`;
  contrast `:initSlow(targetAddr)` honoured via `src/m2/mode_elm.cpp`
  `busActivate()` → `kline::setAddrs(isoInitAddr, 0xF1)` +
  `initSlow(isoInitAddr)`.
- Layer: Protocol/transport — KWP2000 fast init (ISO 14230-2).
- Spec: ISO 14230-2 StartCommunication: target address byte is the
  addressed ECU, not a constant.
- Evidence: VERIFIED against current source. `initFast()` takes no
  address parameter and overwrites the `setAddrs()` value with 0x33.
- Trigger: `ATIIA hh` (hh ≠ 0x33) + `ATSP 5` + any OBD command → fast
  init addresses 0x33 regardless: init fails (NO DATA) if the ECU is
  at hh, or — worse — initializes the wrong ECU if one answers at 0x33.
- Blast radius: `kline.cpp:363` `initFast()`; `mode_elm.cpp`
  `busActivate()` K-line branch, `ATFI` handler (calls
  `kline::initFast()` directly, same bug); `kline.h` `initFast()`
  signature.
- Correction (Tier A sketch): `initFast(uint8_t targetAddr)`
  defaulting to current `tgtAddr` (not 0x33); build `sc` as
  `{0xC1, targetAddr, 0xF1, 0x81}` with checksum appended by
  `transact()` as today; set `tgtAddr = targetAddr` on success;
  update both call sites (`busActivate` passes `isoInitAddr`, `ATFI`
  passes current target).

### M32 — ST timing/addressing commands are stored-only: STCTOR, STCSTM, STCAF, STCSEGR/T never reach the transport
- Location: `src/m2/mode_elm.cpp:1142-1147` state
  (`stCaf/stCafTt/stSegRx/stSegTx/stCstmMs/stCtorFc/stCtorCf`); set at
  `:1644` (STCAF), `:1665` (STCSEGR/T), `:1675` (STCSTM), `:1695`
  (STCTOR); never read except reset at `:1911`.
- Layer: Protocol/transport — STN dialect (FRPM) over ISO-TP.
- Spec: OBDLink FRPM: STCTOR sets FC/CF timeouts used by STPX; STCSTM
  is an STmin offset; STCAF selects addressing format; STCSEGT/R gate
  segmentation.
- Evidence: VERIFIED against current source (grep: the five symbols
  appear only at declaration, set, and `begin()` reset — zero reads in
  `stpxExec`, `isotp` config construction, or OBD paths). Genuine-STN
  apps (FORScan) that set STCTOR then STPX will get the global-default
  1000 ms FC/CF windows, not the 75/150 ms they asked for; STCSTM
  offsets are silently dropped; STCAF 1/2 does not change addressing
  (only STPX `x:` does, via a separate mechanism).
- Trigger: any ST session that sets STCTOR/STCSTM/STCAF/STCSEG before
  STPX/OBD and depends on the setting (timing-sensitive ECUs,
  extended-addressing ECUs).
- Blast radius: `mode_elm.cpp:1142-1147`, `:1400` `stpxExec()` (builds
  `isotp::Config` from global default or fresh defaults — never from
  ST state), `:1498` `stpx()` param parsing, `:328` `obdCan()` (uses
  15765-4 profile, never ST state); `isotp.h` `Config` (the fields
  these commands *should* map to:
  `nAsMs/nBsMs/nCrMs/stMin/addrType/addrExt`).
- Correction (Tier A sketch): wire `stpxExec`'s config construction
  from ST state: FC wait ← `stCtorFc`, CF wait ← `stCtorCf`, STmin ←
  base + `stCstmMs` (clamped to the 0–127 ms STmin range), addressing ←
  `stCaf`/`stCafTt` (format 1 = extended AE, 2 = mixed) unless `x:`
  overrides; honour `STCSEGT 0` by refusing to segment (return `?` /
  error) instead of segmenting anyway. If the project prefers
  stored-only, answer `?` for these commands instead of `OK` — the
  current `OK`-without-effect is the defect either way.

### M33 — ELM AT cluster answers OK with zero effect (sharpest: ATCFC0, ATIB)
- Location: `src/m2/mode_elm.cpp:51-78` state; set at `:585` (ATAT),
  `:595` (ATCAF), `:598` (ATCFC), `:607-608` (ATAL/ATNL), `:702` (ATKW),
  `:718-720` (ATIB), `:732` (ATSW), `:746` (ATWM), `:765` (ATAR); never
  read except `cfgGet`/`cfgSet` echo.
- Layer: Protocol/transport — ELM327 AT dialect (v1.5).
- Spec: ELM327: ATCFC0 disables flow-control generation (app manages FC
  manually); ATIB changes ISO baud; ATAL gates long (>7-byte) messages;
  ATAR gates auto-receive; ATKW gates keyword checking.
- Evidence: VERIFIED against current source (grep: `caf/cfc/allowLong/
  kwCheck/isoBaud/wakeupMult/wakeupMsg/autoRx/adaptive` have no reads
  in any TX/RX/formatting path; `obdCan()` always uses ISO-TP with
  auto-FC regardless of `cfc`; K-line always runs `KLINE_BAUD` 10400
  regardless of `isoBaud`; multi-frame is always allowed regardless of
  `allowLong` — the code comment at `:53` admits this one).
- Trigger: app sends `ATCFC0` then a multi-frame request expecting no
  FC from the adapter → adapter still sends FC (extra bus traffic,
  possible ECU FC-state confusion); app sends `ATIB96` expecting 9600
  baud K-line → adapter stays at 10400 and all K-line traffic fails
  with NO DATA and no hint the baud setting was ignored.
- Blast radius: `mode_elm.cpp` `atCommand()` (all listed handlers),
  `obdCan()`, `busActivate()` K-line branch, `kline::acquire()` (fixed
  baud), `cfgGet/cfgSet` (faithfully persists the fiction to the GUI).
- Correction (Tier A sketch): either wire them (ATCFC0 →
  `autoFlowControl=false` on the ELM ISO-TP config; ATIB → re-`begin()`
  K-line UARTs at `isoBaud` on next K-line activation; ATAL0 → cap ELM
  responses at 7 bytes with the genuine ELM behaviour) or answer `?`
  for the unwired ones. Minimum honest fix: ATIB and ATCFC0 must not
  answer OK while ignored.

### M34 — OBD2 GUI config (`mmCfg`) does not reset services: stale console service survives a GUI PID-list change
- Location: `src/m2/mode_obd2.cpp` `mmCfg()` (copies `pidsIn[]` into
  `pids[]`, never touches `pidsvc[]`); contrast console `pids` handler
  (sets both arrays, line ~623).
- Layer: Protocol/transport — OBD2 polling profiles (SAE J1979).
- Evidence: VERIFIED against current source (`grep pidsvc` shows
  writes only in console handler and initializers; `mmCfg` writes
  `pids[]`/`nPids` only).
- Trigger: console `obd2 pids 0902` (sets `pidsvc[0]=0x09`), then GUI
  reconfigures the list to `[0C, 0D]` → poller sends service 09 PID
  0C/0D (nonsense/NO DATA) instead of service 01, with no indication
  the service is stale. `sweep()`/`pollPid()` use `pidsvc[i]`
  unconditionally.
- Blast radius: `mode_obd2.cpp` `mmCfg()`, `:234` `sweep()`/`pollPid()`,
  console `pids` handler, `startPoller()` poll-list log line (logs the
  wrong pair as if intended).
- Correction (Tier A sketch): in `mmCfg()`, set `pidsvc[i] = 0x01`
  for all `i < nPidsIn` (mm payload carries PID bytes only, so service
  01 is the only honest interpretation), or extend the mm payload with
  service bytes and reject mismatched lengths.

### M35 — PID decoder ignores the registry's byte count: truncated payloads decode as plausible values
- Location: `src/m2/pidreg.cpp:78` `extractRaw()` (missing bytes read as
  0), `:133` `decode()` (never checks `e->nBytes` against `n`).
- Layer: Protocol/transport — OBD2 PID decoding (SAE J1979).
- Spec: SAE J1979: each PID has a fixed response length (e.g. 010C =
  2 data bytes).
- Evidence: VERIFIED against current source. `extractRaw` substitutes
  `b=0` when `n<2`, and `decode()` returns success regardless of `n`.
  Callers check only SID/PID echo, not length: `mode_obd2.cpp`
  `pollPid()` requires `r.len>=2` (SID+PID) but not `>=2+nBytes`;
  `freezeFrame()` requires `>=3`; `vehInfo()` requires `>=2`.
- Trigger: short/malformed ECU response, e.g. `41 0C 12` (RPM missing
  byte B) → decodes as (0x1200)/4 = 1152 rpm instead of an error; a
  1-byte speed/temperature payload similarly decodes shifted. CSV
  consumers and the GUI display a confident wrong number.
- Blast radius: `pidreg.cpp:78`, `:133`; callers `mode_obd2.cpp`
  `pollPid()`, `freezeFrame()`, `vehInfo()`; `udsreg.cpp` `decodeDid()`
  (same no-length-check pattern, display-only — fix together).
- Correction (Tier A sketch): in `decode()`, return false unless
  `n >= e->nBytes` for LINEAR (and `n >= 1` for others as applicable);
  callers already fall back to raw-hex display on false, so no caller
  rework is needed beyond the poller logging the short response as
  MISMATCH (it already has that log path).

### M36 — ISO-TP RX-ID gate admits request-direction 29-bit IDs as "responses"
- Location: `src/m2/isotp.cpp:117` `isResponseId()` — first pattern
  `(id & 0x1FFF00FF)==0x18DA00F1` matches request-direction
  `0x18DAxxF1`.
- Layer: Protocol/transport — ISO-TP RX gating (ISO 15765-2 addressing).
- Spec: ISO 15765-2 normal 29-bit addressing: responses *to* tester F1
  are `0x18DAF1xx`; `0x18DAxxF1` are requests *from* tester F1 (code
  comment admits both directions are kept deliberately for
  "discovery-style use").
- Evidence: VERIFIED against current source (mask arithmetic checked:
  `0x18DA33F1 & 0x1FFF00FF == 0x18DA00F1` ✓;
  `0x18DAF133 & 0x1FFFFF00 == 0x18DAF100` ✓ for the genuine response
  pattern).
- Trigger: a second tester/tool on the same bus sending a single-frame
  request (e.g. `0x10 0x03`) with ID `0x18DAxxF1` while this firmware
  awaits a response: the foreign request passes the gate, parses as a
  single-frame "response," and is returned to the UDS/ELM/OBD2 caller
  as if an ECU answered it.
- Blast radius: `isotp.cpp:117`, `:150` `waitFrame()` gate application;
  all gated callers with `rxAnyId==0`: `mode_elm.cpp` `obdCan()`/
  `autoDetect()`, `mode_obd2.cpp` `endpoint()`, `discover.cpp`
  functional endpoints. Exact-match endpoints (`rxAnyId!=0`) and
  `rxGateOff` (STPX, discovery-physical) are unaffected.
- Correction (Tier A sketch): drop the request-direction pattern from
  the default gate (keep it only behind an explicit opt-in, e.g. a
  discovery flag), so the default set is exactly `0x18DAF1xx` (+ 11-bit
  `0x7E8–0x7EF`, which is already correct).

### M37 — UDS console silently truncates raw services longer than 12 bytes, then executes the truncated service
- Location: `src/m2/mode_uds.cpp:831` `svc[12]` parse loop
  (`svcLen < sizeof(svc)` drops extra tokens without any message).
- Layer: Protocol/transport — UDS console path (ISO 14229-1).
- Evidence: VERIFIED against current source. Contrast: `mmTx()`
  correctly returns `ST_BAD_ARG` for `svcLen>12` (`:852`), and
  `sendRaw()`'s own `buf[12]` copy is bounded — but the console parser
  never reports the drop, and `confirmGate` then compares the
  *truncated* payload, so repeating the same long command "confirms"
  the truncated version and executes it.
- Trigger: typing any UDS command with >11 data bytes (e.g. a long
  0x2E write) on console: first invocation arms on the truncated
  bytes, second executes a write the user never typed.
- Blast radius: `mode_uds.cpp:831` console parse loop, `:284`
  `confirmGate()`, `:376` `sendRaw()`; `mode_prog.cpp` console raw
  path should be checked by the PROG lane for the same pattern (not
  verified here).
- Correction (Tier A sketch, human review still advised before
  applying because it changes confirm-gate behaviour): reject with
  "service too long (max 12)" and do not arm on the truncated form.

## NOTES

### N1 — UDS/PROG mm status reports stale state after mode exit
- `mode_uds.cpp:exit` clears `armed`/`secLevel`, not `session`;
  `mmStatus` has no `active` check. `mode_prog.cpp:exit` clears
  `armed`/`tpOn`, not `session`/`configured`/`state` unless aborting;
  `mmStatus` has no `active` check. Evidence VERIFIED. After switching
  away from UDS/PROG, mm status callbacks still report the last
  session/state/configured values; `begin()` resets them on re-entry,
  so the staleness window is "between exit and next entry" — visible
  to any web-GUI status poll in another mode. Tier A sketch: reset
  `session`/`state`/`configured` in `exit()` (matching `begin()`), or
  make `mmStatus` report a defined "inactive" sentinel when `!active`.

### N2 — UDS tester-present failures refresh the session timer, so a dead ECU looks alive forever
- `mode_uds.cpp:transact` (~183, `lastActivity = now`
  unconditionally), `loop` (~640-655, TP every `tpIntervalMs` + 5 s
  session timeout). Evidence VERIFIED (code). `transact` sets
  `lastActivity` even when `nResp==0`. The TP keepalive in `loop`
  calls `transact` every interval regardless of success, so with TP
  on, `lastActivity` advances forever and the 5 s timeout at
  `loop:648` never fires, even if the ECU stopped answering (and, on
  the ECU side, dropped the session). `session` and `secLevel` are
  then reported stale by `mmStatus`. Tier A sketch: update
  `lastActivity` only on a successful transact (or on a positive TP
  response), and let the timeout fire on repeated TP failure; PROG
  should clear `tpOn`/session state after N consecutive failed TP
  attempts (`mode_prog.cpp:loop` has the same pattern: TP
  `isotp::request` result ignored, `lastTp` advanced unconditionally).
  The ECU itself enforces its session, so this is reporting/state
  hygiene, not a direct vehicle hazard.

### N3 — OBD2 poller ignores the staged baud; DTC scan caps at 4 responders
- `mode_obd2.cpp:startPoller` (~300-320, `detectBaud = 500000`
  unconditionally), `detectOnce` (~185-205, flips 500k↔250k only),
  console `baud` (~635-645, stages any `validBaud` incl.
  100k/125k/800k/1M), `begin` (~540-550, same reset). Evidence VERIFIED.
  `startPoller` logs "CANx @ \<staged baud\>" but resets detection to
  500k; `detectOnce` never tries the staged baud or any other valid
  baud. DTC/freeze-frame/control commands *do* use the staged `baud`
  directly, so the same mode uses two different baud policies depending
  on the command. Separately, `dtcScan()` (`:355`) uses `rs[4]` /
  `maxResp=4`, while ELM's `obdCan()` was raised 4→8 precisely because
  the Bolt answers with 5 ECUs — OBD2 DTC scans still drop the 5th
  responder. Tier A sketches: seed `detectBaud` from the staged `baud`
  and try it first, then fall back to 500k/250k; or reject non-500/250k
  staged bauds for the poller path with a clear message (document
  whichever is chosen in `mode_obd2.h`, which currently says
  "auto-detect 500k then 250k" while the console implies a free baud
  choice); raise `dtcScan` to 8 responders like ELM.

### N4 — Manager-level staged settings are dead for most modes; same-mode SET_MODE keeps an escalation; SWCAN speed whitelists disagree
- `mode_manager.cpp:mmSetCanBaud` (~2695-2717, live-apply only in
  M2RET), `mmSetSwcanSpeed` (~2719-2730, whitelist 33333/83333 only),
  `requestMode` (~1010-1020, same-mode early return),
  `mode_mitm.cpp:begin` (uses own `baudA/baudB`),
  `mode_gateway.cpp:mmCfg` (~650-675, allows
  33333/50000/83333/100000), `mode_slcan.cpp:doOpen` (own `speed`),
  `mode_elm.cpp` (protocol-table baud). Evidence VERIFIED.
  `mmSetCanBaud`/`mmSetSwcanSpeed` return `ST_OK` with `applied=0`
  outside M2RET, but the staged values (`can0BaudSet`/`can1BaudSet`/
  `swcanSpeedSet`) are never read by MITM (own bauds), Gateway (own
  `gCanBaud/gSwcanSpeed`), SLCAN (own `speed`), or ELM (protocol table)
  on entry — so a web "CAN baud" change in those modes is staged
  nowhere that matters. `requestMode` returns `true` without resetting
  anything when target == current, so a same-mode re-select does not
  reset the capgate grant despite the "grant resets on EVERY mode
  entry" comment at `switchTo`. SWCAN speed whitelists differ across
  the three paths that accept them (manager 2 values, gateway 4, M2RET
  GVRET clamps any value ≤100000 to itself). Tier A sketch: either
  route each mode's entry through the manager staged values (breaking
  change — needs per-mode review) or, minimally, return `applied=0`
  with a distinct "staged but not consumed by this mode" status and
  document per-mode which setting source wins; make same-mode
  `requestMode` either reset the grant (documented) or explicitly
  document it as a no-op; unify the SWCAN whitelist in one helper.

### N5 — Gateway `suspended` flag is cleared by a map add (or `gateway enable`) in any mode, including during PROG
- `mode_gateway.cpp:addFromPayload` (~340-360, `suspendedFlag=false`
  on any successful add), `clearSuspended` (~575-585), console
  `enable` path, `mode_manager.cpp:enterProg` (sets it via `suspend()`).
  Evidence VERIFIED. `suspend()` clears the table and sets the flag,
  but `addFromPayload` clears the flag as a side effect of *any*
  successful map add, and the console `enable` command clears it —
  neither checks the current mode. A PASS mapping added from the web
  GUI while still in PROG therefore lifts the suspension before the
  user ever returns to Gateway mode. Forwarding itself cannot run
  during PROG (gateway loop only runs in Gateway mode), so the
  exposure is state confusion, not concurrent forwarding — but the
  flag's meaning ("suspended until explicit re-enable after PROG") is
  violated in timing. Tier B sketch (safety flag): only clear
  `suspendedFlag` on a map add / enable that occurs while Gateway is
  the current mode, or record the mode in which the re-enable happened;
  verify the flag survives a PROG session with interleaved map adds
  and clears on the first genuine Gateway-mode re-enable.

### N6 — SLCAN bypasses the manager's begun-flag bookkeeping with raw `Can0.begin/disable`
- `mode_slcan.cpp:doOpen` (`Can0.begin(speed,255)` directly),
  `doClose` (`Can0.disable()` directly);
  `mode_manager.cpp:quiesceBuses` (disables only if `can0Begun`).
  Evidence VERIFIED. SLCAN never sets `can0Begun`, so `quiesceBuses()`
  skips CAN0 while SLCAN holds it open. The normal switch path is safe
  (exitSlcan→doClose first), but the direct-quiesce paths (autodet
  console/mm, M19) leave SLCAN's `open_` flag true over a controller
  that autodet's own `canListen` disabled, and the channel is then
  silently closed by the deferred reacquire. Pin-safety itself is
  *not* violated (SLCAN passes 255, so `disable()` cannot drive
  Arduino 50/48 — VERIFIED against `due_can.cpp:disable`, which only
  drives the pin when `enablePin != 255`). Tier A sketch: use
  `modes::canBegin0/canEnd0` in SLCAN (as ELM/UDS/PROG do) so
  `quiesceBuses` and `busstat present` stay consistent; or document
  SLCAN as intentionally outside the flag scheme and make reacquire
  report the forced close.

### N7 — Documentation drift from code (all VERIFIED by direct comparison)
- `docs/OVERVIEW.md:11` ("The eight modes") vs its own table (10 rows:
  M2RET, ELM, STN, UDS, MITM, OBD2, PROG, GATEWAY, SLCAN, HARNESS);
  `README.md:79` ("All seven modes"), `CHANGELOG.md:3` ("seven-mode
  firmware") vs the 10 implementations; `docs/OVERVIEW.md:26` +
  `mode_manager.h` header ("long press returns to M2RET") vs
  `mode_manager.cpp:pollButton` (long press → ELM327, the current
  default boot mode); `mode_manager.h` ("the seven planned modes") vs
  the 10-value enum; `mode_manager.cpp:printStatus` resources line
  (omits GATEWAY/SLCAN/HARNESS); `docs/OVERVIEW.md` ELM row (no SWCAN
  protocol D — added vA23.0) and §1 PROG paragraph (MITM suspend only
  — code also suspends gateway mappings); `docs/SAFETY_REVIEW.md` §14.2
  harness confinement (see M17); `docs/SAFETY_REVIEW.md` §4 and
  `mode_prog.h` still describe ATRV as an "uncalibrated placeholder,"
  but ELM ATRV now returns the real V_SENSE read
  (`mode_elm.cpp:575`, vA11.0) — the safety conclusion (PROG gates on
  attestation, not ATRV) still holds, the description is stale.
  Tier A (docs only): correct the counts, the long-press target, the
  mode table (add SWCAN-D to ELM/STN rows, gateway to the PROG-suspend
  sentence), and the printStatus resources line; align SAFETY §14.2
  with the M17 fix.

### N8 — Web "SWCAN bus" feature checkbox is a display bit with no M2-side effect
- SuperB `/settings` sends `FEAT_SWCAN (0x02)` on/off; M2
  `mode_manager.cpp:mmSetFeature` stores the bit and only wires
  `FEAT_J1850` (`elm::setJ1850Enabled`); nothing gates
  `swcan::acquire()` on the feature bit, and `enterElm` applies only
  the J1850 bit. `mm_channel.h` even labels `FEAT_SWCAN` "(M2RET
  mode)". Evidence VERIFIED (grep for `features`/`FEAT_SWCAN` uses).
  Trigger: user unchecks "SWCAN bus" expecting SWCAN disabled, then
  `ATSP D` (or `/elm` protocol D) still acquires SWCAN monitor-only;
  conversely the checked state implies a control that does not exist.
  Low harm (monitor-only in vA23 Stage 1), but the GUI↔M2 contract is
  false. Tier A sketch: either wire the bit (refuse protocol-D
  activation while cleared, like J1850's `j1850en` gate in
  `elm::cfgSet`) or remove/annotate the checkbox as informational.
  Verify both directions via `/settings` + ATSP D.

### N9 — Silent 44-byte truncation of UDS/PROG first responses
- M2 `mm_channel.cpp:CMD_UDS_TX` and `CMD_PROG_TX` — `room =
  MAX_PAYLOAD - 4` (44 B); longer first responses are truncated
  without a flag (PROG's `mmTx` clamps to 64 internally first, so no
  overflow — just truncation). SuperB `udsSendRaw` prints "first
  shown" for multi-response cases but gives no truncation warning when
  `rLen` was cut. Evidence VERIFIED (both dispatch cases + SuperB
  display code). Trigger: multi-frame DTC list / VIN / routine results
  >44 B look complete; `nResp` counts the rest but their content is
  never delivered over mm. Tier A sketch: set a truncated flag in the
  reply (spare status bit or a trailing length-vs-actual pair) and
  have SuperB render "truncated — first 44 of N bytes". Verify with a
  >44 B simulated response.

### N10 — Three inconsistent stray-`F1` behaviours; one narrow SuperB TX-filter race
- Divert asymmetry (VERIFIED): M2 `mm_channel.cpp:divertByte` drops a
  stray `F1` and returns `false` ("b delivered to caller") — but
  MITM/GW/PROG loops ignore the return value, so the byte after a stray
  `F1` is also lost there (harmless: those modes have no Serial data
  plane); SLCAN honours the return and delivers it; ELM's own pump
  (`mode_elm.cpp:pumpByte`) drops the stray `F1` but processes the
  following byte normally; SuperB `mmc::rxByte` replays held `F1` +
  byte to apps. Same wire event, four treatments — only the M2RET case
  matters (below).
- Race (INFERRED): SuperB `mmcTransact` bypasses the TX filter without
  resetting `txHoldF1`. If an app chunk ended exactly on `F1` (held),
  a web mm transaction can interleave, and the later `txFilterIdle`
  (50 ms) / `txFilterReset` flush emits the stray `F1` mid-stream. In
  M2RET that `F1` moves the parser to `GET_COMMAND`
  (`mode_m2ret.cpp:handleByte`), so the *next* app byte is parsed as a
  GVRET command byte (e.g. `0x06` = bus-params write path) instead of
  data. Narrow window (chunk-boundary `F1` + concurrent web
  transaction), single-threaded loop makes it rare but reachable.
- Tier A sketch: flush-or-cancel `txHoldF1` inside `mmcTransact`
  before writing the frame (emit the held `F1` first, or drop it with
  a count, deterministically), and document the chosen stray-`F1` rule
  once for all three divert sites. Verify with a split-packet test:
  app sends `F1` at a chunk boundary, web SET_MODE runs, then app
  sends a GVRET frame — no command misparse. Also in this bundle:
  SuperB `pumpBeeRx` gates OBD2 CSV sniffing on `m2status.mode == 5`
  and MITMLOG sniffing on `== 4`, but `m2status` is refreshed only by
  web page fetches — a mode change made by a BT/TCP app leaves
  sniffing mis-gated until the next web fetch (cosmetic).

### N11 — Miscellaneous interfacing mismatches (each small, none invented)
- Mode-switch claim vs staged settings: SuperB `/settings` correctly
  says baud changes are "staged for the next protocol activation" in
  ELM — but `CMD_SET_CAN_BAUD` in MITM/GATEWAY/UDS/OBD2/PROG modes is
  likewise only staged (`mmSetCanBaud` live-applies in M2RET only;
  MITM/GW have their own live cfg commands instead), and the settings
  page does not say so outside M2RET/ELM. Cosmetic.
- Live cfg re-init drops in-flight frames uncounted: MITM `mmCfg`
  live path (`mode_mitm.cpp:mmCfg`) re-`begin`s both CAN controllers
  without draining mailboxes; gateway `mmCfg` live path drops no TX
  queues (queues survive the baud change and drain at the new baud)
  — inconsistent with gateway `exit()`'s drop-and-count rule. Frames
  lost in the MITM case never appear in `dropAB/dropBA`.
- MITM `stealth` is stored/reported only: `mode_mitm.h` says so
  explicitly ("in Phase 4 it has no additional behaviour"); SuperB
  labels it "pure forward" — value agrees, meaning is weaker than the
  label implies. MITM MODIFY with `modOff` out of range forwards
  *unmodified* without a modify count (documented in `mode_mitm.h`)
  — the web UI reports the rule as added with no runtime warning.
- Autodet partial F1 bypass is M19, counted there, not here.
- Gateway queue/rate adapter is as documented: Q_CS=16 / Q_SC=8
  (`mode_gateway.h`), drain 4/loop, per-mapping or global drop policy,
  HS `0x100` batching reorder bounded to one drain — checked, no
  finding beyond the live-cfg note above.

### N12 — SuperB partition table assumes 4 MB flash (still INFERRED); no build-time app-size guard for SuperB
- `partitions/superb_ota_4m.csv` (nvs `0x9000+0x5000`, otadata
  `0xe000+0x2000`, app0 `0x10000+0x1E0000`, app1 `0x1F0000+0x1E0000`,
  spiffs `0x3D0000+0x30000` = exactly `0x400000`);
  `platformio.ini:71-84` (`[env:superb]`, "flash size is unconfirmed…
  standard size; hardware audit still lists flash size as an open
  question"); `src/superb/main.cpp:615` (`MAX_IMG = 0x1E0000`, enforced
  only at OTA runtime, `4243`). Evidence: partition arithmetic
  VERIFIED (no overlaps, sums exactly to 4 MB, standard ESP32
  bootloader/table offsets assumed). The 4 MB premise itself is
  INFERRED/UNVERIFIED — the tree's own comments say so, and no physical
  flash-size read is in the tree. Current built image is 1,708,864 B =
  86.9% of the 1,966,080 B slot (257,216 B headroom), so the "85.5%"
  comment at `src/superb/main.cpp:4545` and in Phase 11 notes is stale.
  Trigger: if the fitted module is not 4 MB, the table overruns
  (smaller) or wastes (larger) flash; if the SuperB app grows past the
  slot, OTA fails at runtime (`Update.begin`/`MAX_IMG`) and there is no
  M2-style build guard — unlike `scripts/check_flash_slots.py` for the
  M2, no script checks the SuperB `.bin` against `0x1E0000` at build
  time. (Whether PlatformIO's ESP32 build itself errors on partition
  overflow is UNVERIFIED from this tree.) Tier A sketch only: add a
  `check_superb_size.py` post-action to `[env:superb]` mirroring
  `check_flash_slots.py` (fail if `firmware.bin > 0x1E0000`), and
  correct the 85.5% comment to the current build's percentage.
  Confirming actual module flash size needs a physical `esptool
  flash_id`/read — human/bench step, not a source edit.

### N13 — Key-location documentation contradicts the code; `.gitignore` leaves key/package material committable
- `scripts/ota_keygen.py:5` (docstring: "written to
  `~/workspace/.ota-keys/`") and `:87` (print: "excluded from all zips
  by location (`~/workspace/.ota-keys/`)") vs `:32` (`KEY_DIR =
  os.path.expanduser("~/.ota-keys")`, i.e. `$HOME/.ota-keys`, outside
  the workspace) and `:71` (generated header comment,
  `~/.ota-keys/...`); `src/superb/main.cpp:610` repeats the
  `~/workspace/.ota-keys/` path while `:4175` (OTA page) uses
  `~/.ota-keys/...`. The actual key directory on this machine is
  `$HOME/.ota-keys` (existence/permissions confirmed by listing only;
  no key material read or reproduced). Evidence VERIFIED from source.
  `.gitignore` (read in full) ignores only `.pio/`, VS Code noise,
  `__pycache__`, OS noise, and `sim/traffic.log`/`elm.log` — it has no
  `*.pem`, `*.ota`, or `.ota-keys` entry, so a key or signed package
  placed inside the tree (exactly what the wrong doc path invites)
  would show up as committable. Trigger: operator follows the
  `~/workspace/.ota-keys/` path, backs up the wrong directory (or
  places a key in-tree), then loses the real key on rotation/machine
  loss → all deployed SuperBs lose OTA until USB-reflashed; or a
  key/package is accidentally committed. Tier A sketch: fix the three
  wrong path strings to `~/.ota-keys/`; add `*.pem`, `*.ota`, and
  `.ota-keys/` to `.gitignore`. No secret handling change is needed
  beyond that.

### N14 — Provisioning defaults and unauthenticated OTA page surface (small, fail-closed where it matters)
- `src/superb/main.cpp:4523` (`prefs.getString("ap_pass", "M2SuperB!")`
  — well-known default AP password until an admin changes it);
  `src/superb/main.cpp:4152-4194` `handleOta()` (serves the OTA
  page/form with no `requireRole` call, unlike `handleOtaUploadData`
  `:4199-4206` and `handleOtaReboot` `:4323+`, which do gate on ADMIN);
  `SETUP.md:406-407` (still says "an open WiFi AP `M2-SuperB`",
  contradicting the WPA2-with-default-password code). Evidence
  VERIFIED from source. The POST path itself is gated (upload START
  checks ADMIN, so an unauthenticated viewer cannot stage an image via
  this handler), and the displayed key fingerprint is public material
  — so this is disclosure/UX, not an OTA bypass. The pre-admin `/pair`
  handler's exact gating was not fully traced in this pass, so no claim
  is made about it beyond the code comment that pairing needs the
  Button2 window. Tier B plan, small: force an AP-password change on
  first admin setup (or generate a per-device password printed at first
  boot), gate `handleOta()` display on at least viewer auth for
  consistency, and correct SETUP.md's "open AP" line. Verify by
  fresh-NVS boot: AP must not accept the published default after the
  change, and the OTA form must not render unauthenticated. If done
  wrong (e.g. locking the OTA page behind admin while leaving the
  upload POST's session handling unchanged), no security is gained —
  the POST gate is already the real control.

### N15 — M2 flash-guard and flashstore bookkeeping gaps (small)
- `platformio.ini` `[env:m2]` (`extra_scripts` includes
  `check_flash_slots.py`) vs `[env:bringup]` (no `extra_scripts` at
  all, yet it builds `src/m2/*` minus `main.cpp` — including
  `flashstore.*` — into the same 512 KB layout,
  `variants/m2/linker_scripts/gcc/flash.ld:37` `rom ORIGIN 0x80000
  LENGTH 0x80000`); `src/m2/flashstore.cpp` `save()` (increments
  `saveCounter` before the write, so a failed save burns a counter
  value); `src/m2/flashstore.h` ("we are at ~45%") vs current M2 `.bin`
  278,068 B / 523,264 B max = 53.1%. Evidence VERIFIED from source and
  built artifacts. Counter burn is harmless (monotonic, newest-wins)
  and the bringup binary is smaller than production, so both are
  low-risk; the guard gap is real but narrow. Trigger: a future
  bringup growth past `0xFFC00` would silently overlap the profile
  slots, since the guard never runs for that env. Tier A sketch: add
  `check_flash_slots.py` to `[env:bringup]`'s `extra_scripts`; correct
  "~45%" to the current percentage. No flash-write-path behaviour
  change is proposed here.

### N16 — Build reproducibility: platforms and one library float; `git_sha.py` "unknown" fallback defeats pairing diagnosis
- `platformio.ini:33,71` (`platform = atmelsam` / `espressif32`,
  unpinned — PlatformIO resolves latest at build time);
  `platformio.ini` `[env:superb]` `lib_deps`
  (`links2004/WebSockets@^2.7.3`, floating minor) vs pinned
  `collin80/can_common@0.4.0`, `macchina/MCP2515@0.3.1`;
  `scripts/git_sha.py` (falls back to `FW_VERSION`/`FW_GIT_SHA =
  "unknown"` when `.git` or `VERSION` is absent — e.g. kits built from
  a zip). Evidence VERIFIED from source. No lockfile exists in the
  tree. Trigger: a rebuild months later (or from a source zip) can
  silently pick different platform/library code, and both boards then
  report `unknown` SHA — exactly when version-pairing diagnosis (M5)
  needs stamps most. Tier A sketch: pin
  `platform = atmelsam@<version>` / `espressif32@<version>` to the
  versions that produced the current known-good builds, pin WebSockets
  exactly, and make the kit-build procedure refuse (or loudly warn)
  when `FW_GIT_SHA` resolves to `unknown` instead of stamping it
  silently.

### N17 — Build guard permits firmware to spill into IFLASH1, where profile saves would then write the executing bank
- `scripts/check_flash_slots.py` (MAX 523,264 B) vs
  `variants/m2/linker_scripts/gcc/flash.ld:37` (`rom ORIGIN 0x80000
  LENGTH 0x80000`). Evidence VERIFIED from tree: flashstore geometry
  itself is correct — CMSIS `sam3x8e.h:422-435` gives
  `IFLASH1_SIZE 0x40000`, `IFLASH1_PAGE_SIZE 256`,
  `IFLASH1_NB_OF_PAGES 1024`, `IFLASH1_ADDR = IFLASH0_ADDR +
  IFLASH0_SIZE`, yielding slots `0xFFC00`/`0xFFE00` = pages 1020–1023,
  exactly as `flashstore.cpp` computes (plus compile-time
  `static_assert`s). The guard fails the build only past 523,264 B,
  i.e. it allows code to fill IFLASH0 (256 KB) *and* spill into IFLASH1
  up to the slots. Current firmware is ~53% of 512 KB per N15 (so code
  sits in IFLASH0 today — no live issue), but nothing prevents future
  growth past 256 KB, at which point a profile save performs EFC1
  erase/write while executing from IFLASH1 — an interaction this tree
  never analyses (bus stall during EFC busy, IRQ masking, lock region
  covering the last 16 KB). Correction (Tier B plan — flash path):
  tighten the guard to 256 KB (IFLASH0 only) *or* document + prove
  EFC1-write-while-executing-from-IFLASH1 safety and lock-region status
  (last lock region is 16 KB, `IFLASH1_LOCK_REGION_SIZE 16384`,
  covering the slots — confirm no lock bit is ever set by the
  bossac/upload path). Also note the guard measures `.bin` span, which
  is conservative if sections are sparse — acceptable direction.

### N18 — SWCAN RX software ring overwrites silently; no counter covers it
- `.pio/libdeps/m2/MCP2515/src/MCP2515.cpp:741-753` (`EnqueueRX`,
  unconditional `% 8` advance); `src/m2/swcan.cpp:508-540` (`poll`
  counts only EFLG RX0OVR/RX1OVR). Evidence VERIFIED from lib source;
  `swcan.cpp`'s own comment already acknowledges "beyond 8 pending
  frames the vendored ring overwrites the oldest" but no counter is
  incremented, so ring overwrites are invisible in `busstat` (unlike
  MCP2515-hardware overruns, which are counted). At 33.33 kbps with the
  50 ms TH8056 settle + 10 ms detach windows elsewhere in `swcan.cpp`,
  the 8-frame ring is the binding constraint on drain latency. Tier A
  sketch: track ring occupancy in `swcan.cpp` (or patch `EnqueueRX`
  with an overwrite counter) and surface it via
  `busstat::noteRxOverflow`. Minor related: `swcan::poll()`'s `static
  badReads` persists across sessions (2 pre-release bad reads make the
  next session's recover trigger faster) — reset it in
  `acquire()`/`release()`.

### N19 — SWCAN bit timing: SJW fixed at 1, accuracy unverified
- `.pio/libdeps/m2/MCP2515/src/MCP2515.cpp:73-107` (`Init(speed,16)` →
  `_init(...,SJW=1,...)`); `src/m2/swcan.cpp:254-271` (`acquire` passes
  no SJW). Evidence: VERIFIED that SJW=1 is hardcoded by the call
  chain; UNVERIFIED that the float best-match CNF1/2/3 values for
  33,333 bps meet MCP2515/TH8056 timing tolerance (the computed
  registers were not validated against the MCP2515 datasheet timing
  table). Single-wire buses with ground shift are the case where a
  wider SJW is usually wanted; no failure evidence exists in-tree, so
  this is a bench-check item, not a bug claim. Tier A sketch: expose
  SJW through `swcan::acquire` (or at least log the computed CNF values
  at acquire) and bench-verify 33.33 k timing tolerance; what resolves
  it: MCP2515 datasheet § bit-timing + scope measurement on a live
  SWCAN bus.

### N20 — `due_can::set_baudrate(0)` is not rejected by the library (currently unreachable)
- `lib/due_can/src/due_can.cpp:67-135` (no `baud == 0` guard; division
  by `ul_baudrate * i` with 0 yields garbage prescale yet returns 1).
  Evidence VERIFIED from lib source; checked, no live finding: every
  current caller validates — mm path whitelist `validCanBaud`
  (`mode_manager.cpp:2689-2698`), ELM protocol table bauds, M2RET word-0
  = disable path (not begin), MITM `validBaud`, Gateway whitelist,
  SLCAN `SPEEDS[]` table (`mode_slcan.cpp:24,159-161`),
  vharness/autodet constants. Defence-in-depth only: a future caller
  passing 0 would enable the controller with nonsense timing. Tier A
  sketch: `if (ul_baudrate == 0) return 0;` at the top of
  `set_baudrate` (vendored fork, so the patch is durable in-tree).

### N21 — V_SENSE ADC: single sample, uncalibrated, reference assumed
- `src/m2/mode_manager.cpp:512-527` (`mmGetVoltageCb`),
  `src/m2/main.cpp:33-38` (`analogReadResolution(12)`),
  `src/m2/mode_elm.cpp:575-582` (ATRV). Evidence: formula arithmetic
  VERIFIED (raw × 446932 / 100000; full-scale 4095 → ~18.3 V; 12.6 V →
  raw ≈ 2819; 32-bit product max ≈ 1.83 × 10⁹, no overflow). UNVERIFIED:
  3.3 V reference (no `analogReference()` call in-tree; Due ADVREF tied
  to 3.3 V is assumed, not confirmed against the M2 schematic), divider
  ratio 0.18033 (rests on the knowledge pack, a secondary source — not
  independently re-derived here), and per-unit calibration (code comment
  itself states ±4.8% worst-case resistor stack). Single-sample reads
  with no averaging/filtering will also jitter the SuperB sleep/wake
  decisions that consume this value. Positive check: `analogRead`'s
  only call site is this callback, so the global 12-bit setting has no
  side effects; 12-bit ADC itself is corroborated by the SAM3X datasheet
  summary (12-bit ADC) and the CMSIS header. No PROG voltage-gate
  violation: PROG still uses user attestation per `SAFETY_REVIEW.md`
  §4; this value feeds ELM ATRV + SuperB sleep/wake only. Tier A
  sketch: average N samples + document the reference/divider provenance
  in the comment; what resolves calibration: per-unit measurement
  against a known supply (the OVERVIEW §6 "ADC calibration constants"
  item is still open).

### N22 — ISO-TP length API ceilings and reserved-STmin handling
- `src/m2/isotp.h:212` `transmit()` / `requestMulti()` take
  `uint8_t reqLen`, and `isotp.h` `request()` takes `uint8_t
  respCap/respLen` — so `ISOTP_BUF_MAX=256` / `maxPayload=256` are
  unreachable: a 256-byte payload wraps to 0 (`SEND_FAIL`) and a
  256-byte response is silently truncated by `request()` while still
  returning true. Affected callers: `mode_prog.cpp` `mmTx`/`transact`
  (`r[64]` — safe in practice), `mode_elm.cpp:475` auto-detect probe
  (`r[8]` — checks only 2 bytes, safe), `vharness.cpp` probes. Fix
  sketch: widen `transmit`/`requestMulti` lengths to `uint16_t` or
  clamp `maxPayload` to 255 and document it; make `request()` report
  truncation (return false or an out-param).
- `src/m2/isotp.cpp:177` `stminToUs()`: reserved STmin bytes
  (0x80–0xF0, 0xFA–0xFF) map to 0 µs — i.e. a peer sending a reserved
  STmin gets full-rate CF bursts. ISO 15765-2 STmin encoding
  (0x00–0x7F ms, 0xF1–0xF9 = 100–900 µs, rest reserved) confirmed via
  Linux kernel ISO-TP docs (secondary ref; ISO text not fetched →
  INFERRED). The ms/µs decode itself is correct. Fix sketch: treat
  reserved STmin as a conservative default (e.g. 127 ms or abort the
  transfer) rather than 0; at minimum log it.
- `src/m2/isotp.cpp` 0x78 hold: a final response from a *different* ECU
  than the 0x78 sender does not clear the hold, so the stashed 0x78 is
  appended as an extra response at deadline (`holding78` fallback).
  Callers using `r[0]` are unaffected; multi-response callers can see a
  phantom 0x78. Fix sketch: clear the hold when *any* final response
  arrives if only one ECU is expected, or tag held responses per-sender
  in multi-ECU mode.

### N23 — `ATST 00` silently becomes a 5000 ms window
- `src/m2/mode_elm.cpp:588` (`ATST hh`, `v>=0` allowed) →
  `obdTimeoutMs()=0` → `src/m2/isotp.cpp` `requestMulti()` treats
  `timeoutMs==0` as "use P2\*" (5000 ms). So `ATST 00` does not mean "no
  wait" — it means the longest wait. ATST also never affects
  N_As/N_Bs/N_Cr (by design: separate timers, correctly commented at
  `obdCan()`). Fix sketch: reject `ATST 00` with `?` (genuine ELM range
  starts at 01) or document the 0→P2\* mapping in the ATST handler
  comment. Evidence VERIFIED (source only).

### N24 — STPX with `x:` ignores live ISO-TP defaults
- `src/m2/mode_elm.cpp:1422` `stpxExec()`: with `x:` given it builds a
  fresh `isotp::Config` (hardcoded 1000 ms timers, BS=0, STmin=0,
  64-byte cap) instead of starting from the live global default as the
  non-`x:` path does. A user `isotp set` (BS/STmin/maxPayload) is
  silently dropped exactly when extended addressing is used. Fix
  sketch: `tpCfg = getDefault()` first, then override
  `addrType/addrExt`. Evidence VERIFIED.

### N25 — `busfilter` OR semantics cannot express pass-then-block; inverted filters are bypassable
- `src/m2/busfilter.cpp:12` `matchOne()` (invert returns `!ok`, so a
  filter that matches *nothing* — e.g. wrong bus — passes when
  inverted) and `:32` `accept()` (first matching filter passes; empty
  table passes all). A "block pattern B" expressed as an inverted filter
  is defeated whenever any other pass filter matches the same frame.
  ST tables (`mode_elm.cpp` `stPassBlockOk`) implement true
  pass-then-block and do not share this flaw — the two models diverge
  by design, but nothing warns a caller that `busfilter` cannot block.
  Affected: `isotp.cpp` RX filter, `mode_m2ret.cpp` `emitFrame()`,
  J1850/K-line `pollFrame()` paths. Fix sketch: document the
  limitation at `busfilter.h`, or add an explicit block-list pass
  evaluated before the OR pass. Evidence VERIFIED.

### N26 — `busstat` overflow ≠ controller RX loss
- `src/m2/busstat.cpp` `noteRxOverflow()` is called only by software
  paths (ISO-TP N_Cr/oversize/slot-full/SN-error, K-line queue
  overflow). Native CAN mailbox/ring overflow inside `due_can` is never
  counted, so the OBD2 vA22.1 `busstat` summary line
  (`mode_obd2.cpp` `dbgBusstat()`) reading `ovf=0` does *not* prove zero
  CAN RX loss. Fix sketch: feed `due_can`'s RX-error/overflow counters
  into `busstat` if the library exposes them, or annotate the summary
  line "ovf = software reassembly overflow only." Evidence VERIFIED
  (grep of `noteRxOverflow` call sites).

### N27 — GVRET `SETUP_CANBUS` accepts arbitrary bauds; reported speed need not equal actual baud
- `src/m2/mode_m2ret.cpp:163` `applyCanBusConfig()` masks speed to 20
  bits, clamps only above 1 Mbaud, no allow-list, no lower bound;
  `speed` is recorded on any nonzero `begin()` return even though
  `due_can`'s prescale computation truncates for bauds that don't
  divide the 84 MHz clock evenly. Contrast: UDS/OBD2 use fixed
  allow-lists, SLCAN a fixed table. Fix sketch: allow-list GVRET speeds
  to the UDS/OBD2 set (or verify `begin()` achieved baud within
  tolerance and report failure otherwise); SavvyCAN sends standard
  speeds, so this is a robustness note, not a live bug. Evidence
  VERIFIED; due_can prescale truncation is INFERRED from
  `lib/due_can/src/due_can.cpp` `init()` (`uc_prescale = ul_mck /
  (ul_baudrate * uc_tq)`, integer division, no residual check).

### N28 — J1850 monitor/transact divergences (secondary to C1)
- `src/m2/j1850.cpp:122` `endFrameIsr()` silently drops a trailing
  partial byte (bits in `acc` never counted, never flagged);
  `:decodeHeader()` 1-byte-header `source = h0` is labelled INFERRED
  and is really "message ID," so filter-address matching on 1-byte
  headers is approximate; monitor path CRC gate defaults OFF
  (`crcGateOn=false`) so ATMA shows CRC-bad frames as valid while
  `transact()` rejects them and keeps waiting — same wire data,
  opposite verdicts depending on path. Evidence VERIFIED (source).
  Fix sketches: count partial-byte discards in `cnt.symErr`; document
  1-byte-header addr approximation; mark CRC-failed monitor frames or
  default the gate on for monitor too.

### N29 — K-line TX fails closed if the transceiver doesn't echo (assumption is INFERRED, undiagnosable)
- `src/m2/kline.cpp` `sendOnly()` requires full echo (incl. checksum)
  within a fixed 200 ms; code labels echo behaviour INFERRED. If the
  TJA1027 path doesn't loop TX back to RX, *every* K-line transaction
  fails and ELM reports plain NO DATA — indistinguishable from "ECU
  silent." The keepalive path (`testerPresentFire()`) already bypasses
  echo for exactly this reason. Evidence VERIFIED (source) + INFERRED
  (hardware echo behaviour, no bench). Fix sketch: on echo timeout,
  log a distinct `echo timeout` busstat/dbg reason (already logged to
  dbg, but ELM surfaces only NO DATA) and/or add a one-time echo-probe
  at acquire that reports "no echo path" instead of failing every
  transaction opaquely.

### N30 — SETUP §4 SuperB-flash procedure is stale (matters because it is the OTA recovery path)
- `SETUP.md:229-339` (§4, SuperB flashing via M2/Arduino IDE, transcribed
  2026-10-04, itself flagged "the docs procedure is old") and
  `docs/OVERVIEW.md` §6 (PlatformIO upload-via-M2 listed as unverified).
  Evidence VERIFIED from the docs' own caveats. Trigger: anyone
  following SETUP §4 as the OTA-failure recovery path (M1/M2) is
  following a procedure the tree itself calls old/unverified for
  PlatformIO. Tier A (docs only): rewrite or explicitly deprecate
  SETUP §4 with a verified PlatformIO SuperB-flash procedure before
  relying on it as OTA recovery.

### N31 — Grant-model gaps that are design choices, stated here so they are not mistaken for enforcement (no change proposed without Marcus's decision)
- MITM forwarding under `READ_ONLY`: `mode_mitm.cpp:handleFrame`
  forwards (retransmits) every unmatched frame by default with no grant
  check; only `A_MODIFY` rules require `ALLOW_TRANSMIT`
  (`mode_mitm.cpp:499-501, 529`). By the header's definition ("never
  originates, only forwards") this is consistent — but a reader of
  `capgate.h` ("READ_ONLY: no TX") will conclude MITM cannot transmit.
  Either the grant definition or the MITM default needs the forwarding
  carve-out in writing.
- Profile load as grant escalation: `profiles.cpp:load` escalates
  toward the stored `txPerm` via the normal upward-only path, with the
  warning only on USB (`capgate.cpp:escalate`). A stored profile can
  therefore raise the grant without any per-command confirm; it is
  bounded by the current mode's ceiling and reset on mode switch, but
  it is a second escalation path alongside `cap grant` / mm
  `CMD_CAP_GRANT`.
- Raw-frame modes: M2RET GVRET TX (`mode_m2ret.cpp:sendFrame` path, no
  capgate) and SLCAN TX (TRANSMIT-gated, but a raw CAN frame can carry
  single-frame UDS services and, frame-by-frame, multi-frame ISO-TP)
  are unrestricted by design as transport modes — same caveat as M13:
  the UDS/PROG gates are not transport-wide.

## Checked and found sound (no finding)

- Bee framing: `F1 7E LEN PAYLOAD XOR`, 48-byte cap, XOR over payload,
  reply opcode `cmd|0x80` — agree on both sides. M2
  `mm_channel.cpp:encode()` total `5+payloadLen`, SuperB `mmcTransact`
  same; SuperB `handleReply` exact-opcode match matches M2 replies.
  Payload layouts verified byte-for-byte matching: `CMD_ELM_CFG`
  get/set (incl. the set/get index shift), MITM stats 39 B / cfg 17 B /
  rule entries 20 B, gateway stats 31 B / cfg 14 B / map entries 22 B,
  `CMD_UDS_CFG` 16 B, `CMD_OBD2_CFG` `8+nPids`, `CMD_PROG_CFG` 14 B,
  `CMD_PROG_DATA` 41 B max chunk; mode indices 0–9 identical both sides.
  `applied` live-vs-staged reporting and the SD-log reply growth
  fallback (M2 7 B, SuperB accepts `rlen>=6`) are handled correctly.
- OTA streaming/hash scope: device hashes header (16 B) + image
  incrementally (`main.cpp:4253-4262`) and the signer hashes the same
  bytes — the signature itself is correctly excluded on both sides;
  bad magic, `ver==0` or `ver <= storedVer`, out-of-range length, short
  image, and client-abort all fail closed with `Update.abort()`.
  Signature is checked before `Update.end()` (`4285-4295`).
- M2 flashstore A/B design: inactive-slot write, read-back + CRC32
  verify before switching the active slot, newest-valid-wins on
  `init()`, torn write strands only the inactive slot. M2 image
  (278,068 B) fits the `check_flash_slots.py` ceiling (523,264 B) with
  margin. Partition arithmetic sums exactly to 4 MB with no overlaps.
  SPIFFS (192 KB) is dormant and never mounted in `src/superb/main.cpp`,
  consistent with `docs/FLASH_WRITE_POLICY.md`.
- NVS write discipline: all `prefs.put*` sites found are
  handler-driven settings (WiFi, auth salt/hash, OTA version/result,
  power thresholds) or SDK-internal WiFi/BT persistence — no per-loop
  or logging writes to NVS, consistent with the flash-write policy.
  M2 `profile save` is console/mm-command only. No private key material
  was found in the firmware tree.
- ISO-TP core: SF/FF/CF PCI layout incl. AE shift, SN 1…F→0 wrap on
  both sides, BS=0 send-all, per-block FC re-send (`blkCount`), FC WAIT
  restarts the N_As/N_Bs window with the per-window `nWftMax=3` cap,
  OVFLW + reserved-FS → `FC_TIMEOUT`, N_Cr watchdog,
  oversize/slot-full OVFLW, 11/29-bit endpoints, mixed-29 ID construction
  left to caller (documented). STmin ms (0x00–0x7F) and µs (0xF1–0xF9)
  decode correct; only reserved values (N22) and the `uint8_t` ceiling
  (N22) noted.
- UDS: 0x50 P2/P2\* field positions and units parse correctly; NRC
  table matches ISO 14229-1 values checked
  (0x10/11/12/13/21/22/24/31/33/35/36/37/70/71/72/73/78/7E/7F); 0x14 bare
  → FFFFFF (all DTCs) correct; 0x31 subfunctions 01/02 → WRITE, 03 →
  TRANSMIT; raw 0x34/0x36/0x37 refused on *both* console and mm paths;
  session-change clears `secLevel`; TP uses 0x3E 0x80
  (suppress-positive-response bit) correctly.
- xfer engine: 0x34-declared length invariant, byte-count-equals-declared
  on finish, CRC32 compare, block-sequence echo check, ECU max-block
  enforcement, 30 s watchdog, `streamDone` gating — all present and
  consistent between UDS and PROG callers.
- K-line (except C2/M31/N29): 5-baud bit order/timing (200 ms/bit, LSB
  first), sync 0x55 → KB1/KB2 → ~KB2 → ~address handshake, fast-init
  wake 25/25 ms + StartCommunication frame, KWP format byte `0x80|len`,
  8-bit-sum checksum both directions, frame-queue drop-new discipline,
  P4 pacing at 5 ms (within the 5–20 ms P4 range).
- J1850 PWM: TX one active pulse per bit (8 µs=1, 16 µs=0, 24 µs bit
  time) with RX shifting only on active pulses — internally consistent,
  unlike VPW (C1). CRC-8 init 0xFF/poly 0x1D/final complement matches
  the J1850 CRC definition (implementation via the matafonoff bit-trick,
  not independently re-derived — INFERRED).
- ELM/STN (except M32/M33/N23/N24): ATZ/ATWS/ATD bus-release discipline
  (incl. the vA23.0 SWCAN orphan fix), ATSH caps (0x7FF/0x1FFFFFFF,
  SWCAN 0x7FF), ATCRA/CF/CM mask handling (mask 0 = filter off), ST
  filter tables (pass/block/FC separation, dedup, OUT OF MEMORY over 8,
  STMA pass-all with no table mutation), STPX `d`/`l` exclusivity,
  STCFCPA pair matching, SWCAN Stage-1 refusals (OBD → NO DATA, STPX →
  `?`, no SWCAN TX from ELM), monitor break-drain (no phantom commands).
- GVRET/SLCAN: GVRET XOR checksum enforced on host frames (both BUILD
  and ECHO paths), ID bit-31 = extended, bus nibble in length byte,
  listen-only S-pin + ABM handling; SLCAN rejects `len>8` and
  out-of-format IDs, fixed speed table, `M`/`m` acceptance filter
  (extended-form only, with the ≤0x7FF → standard adjustment).
- txsched/busstat/due_can: slot ID/len validation at `add()` (11/29-bit
  caps, len ≤8), callback-only slots don't fabricate frames, catch-up
  burst suppression, `begin(baud,255)` pin-safety everywhere (manager,
  UDS/OBD2 acquire, SLCAN open, GVRET config), SWCAN speed-0 refusal.
- PID formulas spot-checked against SAE J1979 and found correct: 010C
  (AB/4), 0110 (AB/100), 0114 (A/200), 0142 (AB/1000), 0144 (AB·2/65535),
  0106 (A·100/128−100), 010E (A/2−64), 015E (AB/20). Only the
  missing-byte behaviour (M35) is wrong.
- ELM monitor listen-only restore: all exits traced (user break,
  timeout, max-frames, SWCAN mid-session release, count completion)
  restore `disable_autobaud_listen_mode`/`silentpins::exit` and the
  SWCAN pre-session listen-only flag.
- STN adapter lifecycle: `stn::begin` sets the flag before `elm::begin`
  (which does not clear it); `stn::exit` clears it before `elm::exit`
  — no flag leak on ELM↔STN switches.
- UDS/PROG transfer abort on exit: `uds::exit` aborts an open download;
  `prog::exit` aborts `ST_DOWNLOADING`/`ST_STREAM_DONE` — both before
  `busRelease`.
- Discover engine: `discover.cpp:busAcquire` honours the `canBegin`
  return (contrast M15); `autodet.cpp:canListen/swcanListen/j1850Listen`
  honour acquire failures and restore the listen-only flag on every
  exit path traced.
- Gateway overflow accounting: queues drop by explicit policy with
  per-mapping + `busstat` counters, never silently
  (`mode_gateway.cpp:enqueue`); MODIFY mappings are grant- + arm-confirm-
  gated on the shared `addFromPayload` path for both console and mm.
- OBD2 DTC-clear / service-08 gating: correctly require
  `ALLOW_DIAGNOSTIC_WRITE` on the console path
  (`mode_obd2.cpp:dtcClear/obdControl`); the gap is only the ELM/STN
  raw paths (M13) and the poller's baud handling (N3).
- Flash-write policy as it touches modes: no mode writes logs/telemetry
  to internal flash; `profile save` is the only mode-serving flash write
  and goes through `flashstore` with CRC (explicit, user-initiated).
  `sdlog`/`logrec` are RAM/SD only.
- ELM SWCAN Stage 1 containment: OBD on D and STPX on D are refused
  before any TX; monitor sessions re-assert listen-only. No SWCAN TX
  path from ELM/STN was found.
- SPI0: sole claimant is the SWCAN MCP2515 (`SPI.begin()` in
  `main.cpp:31`; no other SPI users in `src/m2/`); `swcan.cpp`'s
  SPI-arbiter design (no `noInterrupts()` across delay-carrying vendored
  calls, detach+drain+reattach, CANSTAT readback gating) was read
  end-to-end and is internally consistent.
- SD/HSMCI: HSMCI pins (PA19–PA24) and DMAC ch0 are the driver's alone;
  no other firmware touches HSMCI/DMAC; SD drain budgets, keep-N
  pruning, halt-on-failure, and ignore-CD semantics were read and are
  coherent (the ~12 s worst-case mount stall is already documented in
  `sdlog.h`).
- Bee link: `Serial` (UART, PA8/PA9 @115200, immutable) is distinct from
  USART0/1 (K-line) and USB console; no flow-control lines are
  configured (XBEE_RTS/CTS exist in the variant but are unused) — a
  known, pinned constraint, not a new finding.
- Rail `rail9141`: refcount logic read and correct (pin 49 LOW only when
  both owners released; J1850 settles pin 50 before power-up; K-line has
  no mode pin so ordering is trivially satisfied); `transceiversSleep`
  drives SLP LOW, but SLP_N active-LOW polarity itself is INFERRED per
  code comment, unconfirmed against the TJA1027 datasheet here.
- Gateway queue/rate adapter is as documented (see N11).

## What I could NOT verify and why

- **SAE J1850 full text** (VPW symbol table beyond AN1731 summaries,
  PWM EOD/IFS values, IFR rules): not fetched — SAE text is paywalled;
  AN1731 (Motorola, fetched) + Oliver-paper summaries were used
  instead. Resolves with: the SAE J1850 document or a scope capture of
  a real VPW frame. This gates C1's standard-conformance half; its
  internal-inconsistency half needs no standard.
- **ISO 15765-2 / ISO 14229-1 / ISO 14230-2 normative text** (N_As/N_Bs/
  N_Cr defaults, N_WFTmax semantics, P2/P2\*/S3 values, KWP P1–P4 ranges,
  KWP TesterPresent subfunction semantics): not fetched — pack v1.5.31
  filings were deliberately not used as evidence per task rules, and no
  ISO source was reachable in this session. Secondary refs (Linux
  ISO-TP docs, Rust UDS docs) corroborate the units/defaults cited.
  Resolves with: the Tier 1 ISO documents themselves.
- **ELM327/STN dialect details beyond what the code cites** (genuine ELM
  v1.5 datasheet, STN FRPM Rev E full text): not fetched; dialect
  findings rest on the code's own stated semantics plus the
  FRPM/datasheet citations already in the code comments. Resolves with:
  the ELM327 datasheet and FRPM PDF.
- **All hardware-dependent claims** (TJA1027 SLP polarity, TJA1051 S-pin
  behaviour, MCP2515 CNF bit timing at 33333 baud, SAM3X CAN bit-timing
  table accuracy per baud, J1850 transceiver polarity, K-line echo path,
  GPIO↔USART mux switchback beyond the framework source cited in C2):
  no bench, no scope, sim only. Every such claim above is tagged
  INFERRED or noted as sim-unproven. Resolves with: bench/scope time on
  a K-line vehicle, a VPW vehicle, and the Bolt SWCAN pin.
- **SAM3X flash endurance figure** (policy doc cites "30K @ 25 °C /
  10K @ 85 °C, Table 45-63"; `flashstore.h` itself labels it INFERRED):
  web search returned only the datasheet summary (512 KB in 2×256 KB
  banks, 12-bit ADC), not the endurance table. Resolves via the full
  SAM3X datasheet §45 or Microchip parametric data.
- **EFC FRDY-on-error behaviour** (whether a failed command still sets
  FRDY, bounding M27's hang): needs the SAM3X EFC section; not retrieved.
- **Whether Arduino `Update.end()`/bootloader re-validates the ESP32 app
  image** (header/checksum beyond this firmware's ECDSA check): needs
  ESP-IDF/Arduino-ESP32 Update + bootloader documentation or a
  corrupted-image boot test — UNVERIFIED; the firmware's own signature
  check is the only verified gate in-tree.
- **Actual SuperB module flash size** (4 MB premise): needs a physical
  flash-ID read — INFERRED until then.
- **Whether a PlatformIO ESP32 build fails when the app exceeds its
  partition:** needs a build-system check or an oversize test build —
  UNVERIFIED; the tree has no explicit guard either way.
- **SETUP §4 SuperB-via-M2 flashing procedure under PlatformIO:**
  unverified by the tree's own admission — needs a bench run.
- **SuperB WiFi join/drop behaviour and the vA18 pairing fault:** out of
  this sweep's evidence — the WiFi surface (`/wifi`, AP+STA, NVS creds)
  sends no mm command, so it cannot be confirmed or cleared from source
  alone; it needs bench time, not more reading.
- **Sim coverage gaps that limit confidence (all VERIFIED from shims/
  docs):** `src/sim_shim_esp/mbedtls_stub.cpp` SHA-256 zero-fills,
  ECDSA verify **always succeeds** — a sim OTA/auth pass proves nothing
  about real verification, and directly masks M1;
  `src/sim_shim_esp/Update.h` `begin/write/end/abort` are no-ops
  returning success — no partition, otadata, rollback, or
  image-validation semantics are modelled;
  `src/sim_shim_esp/Preferences.h` file-backed plaintext
  `sim/nvs/<ns>.dat` — no NVS wear-levelling, encryption, namespace
  isolation beyond filename, or erase-on-partition-change behaviour;
  `sim/nvs/m2sb.dat` is **tracked in git** and contains sim admin
  salt/hash keys (keys only, not values, confirmed by listing) — sim
  credential-shaped material should be generated/ignored, not committed;
  `src/m2/flashstore.cpp` under `SIM_M2` stubs `init()`/`save()`/`load()`
  (profiles RAM-only) — no EFC, endurance, or torn-write behaviour is
  exercised; zero OTA coverage — grep over `sim/tests/*.py`,
  `sim/ci.sh`, `sim/run.sh`, `docs/SIM.md` finds no OTA/sign/verify test;
  `docs/SIM.md:41-46` itself lists NVS wear, WiFi/BT radios, and related
  hardware as not proven by sim; `scripts/hooks/pre-commit` fires only
  when staged files match `sim/|src/sim_shim/|pytest.ini|
  .github/workflows/sim-ci.yml` — changes to `platformio.ini`,
  `partitions/*`, `scripts/sign_ota.py`, `scripts/ota_keygen.py`, or
  `src/superb/ota_pubkey.h` get **no** pre-commit gate; `sim/ci.sh`
  builds only `sim_m2`/`sim_superb` (no hardware `m2`/`superb` build,
  no partition/size check).
- **Runtime interleavings not executed:** the M21 mid-sweep and M19
  mid-monitor quiesce interleavings are verified as code paths, but
  the exact runtime interleaving was not executed; a sim run driving mm
  `SET_MODE` during an OBD2 sweep and during an ELM monitor session
  would confirm both. The M25/M23/M24 SWCAN paths, C1/C2, and M5
  mixed-pair behaviour are likewise code-traced, not field-proven.

## Highest-value order (if you triage in one pass)

1. C2 (K-line TX dead after init) and C1 (VPW TX/RX incoherent) — both
   are whole-protocol losses, both fail as silent NO DATA, both will
   mislead any vehicle session planned around them.
2. M6 + M7 (dead Bee control in HARNESS and suspended GATEWAY) — small
   pump reorders, each restores web/BT control that is currently
   unreachable in a normal flow, escapable today only via Button1/USB.
3. M1 (OTA format mismatch) — before relying on OTA at all; verify with
   one real-hardware OTA attempt, not sim.
4. M10 + M13 + M20 (unequal destructive-service gates across console /
   mm / ELM paths) — decide the intended policy once, then enforce it
   at one place, not per entry-point.
5. M5 + M9 (no version handshake; no web CAP_GRANT) — these two together
   explain most "web says one thing, M2 does another" reports.
6. M23–M25 (MCP2515 TX accounting) — SWCAN TX counts and drops cannot be
   trusted until the vendored return/queue/error paths are fixed.

## Closing

Nothing in this report was edited into the firmware. Tier A sketches
are ready to apply as a single checked change set on your go-ahead;
Tier B items above are plans only and stop at human review, as
instructed. No tool in this sweep wrote to a real device's flash,
transmitted a UDS programming-session frame or anything else onto a
physical bus, or signed/pushed an OTA image.
