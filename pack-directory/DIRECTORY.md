# m2-superb-firmware — searchable directory

Version: vA22.1 · Commit:  · Files: 264 · Total: 3090093 bytes · Generated: 2026-10-29T01:52:36+00:00

Purpose lines are extracted from each file itself (first heading or first comment) — not summaries. Search with `search.py` / `search.sh`; see README.md.

## (root) (9 files)

- `.gitignore` (273 B, 17 lines) — .pyc
- `CHANGELOG.md` (137803 B, 2275 lines) — Changelog — M2/SuperB Firmware
- `LICENSE` (1069 B, 21 lines)
- `README.md` (3353 B, 80 lines) — M2/SuperB Multi-Mode Firmware
- `SETUP.md` (26688 B, 585 lines) — M2 + SuperB Firmware — Setup Guide (Phase 0)
- `VERSION` (7 B, 1 lines)
- `f4-framing-fix.patch` (7027 B, 161 lines) — commands.
- `platformio.ini` (7151 B, 150 lines) — M2 + SuperB multi-mode firmware — PlatformIO project.
- `pytest.ini` (135 B, 4 lines) — Collect smoke.py as well as the test_*.py modules under sim/tests/.

## .github/workflows (1 files)

- `.github/workflows/sim-ci.yml` (2262 B, 62 lines) — Host-native sim gate — build sim envs and run the full pytest suite.

## audit-2026-10-08/AUDIT-TRIAGE.md (1 files)

- `audit-2026-10-08/AUDIT-TRIAGE.md` (7906 B, 136 lines) — Audit triage — 2026-10-08 (Cortana, post-verification)

## audit-2026-10-08/audit-buffers.md (1 files)

- `audit-2026-10-08/audit-buffers.md` (11021 B, 85 lines) — Buffer-Bounds Audit — M2/SuperB Firmware (2026-10-08)

## audit-2026-10-08/audit-ownership.md (1 files)

- `audit-2026-10-08/audit-ownership.md` (13427 B, 94 lines) — Resource-Ownership Audit — M2/SuperB Firmware

## audit-2026-10-08/audit-pins.md (1 files)

- `audit-2026-10-08/audit-pins.md` (14887 B, 220 lines) — Pin Audit — M2/SuperB Firmware (2026-10-08)

## boards/macchina_m2.json (1 files)

- `boards/macchina_m2.json` (1153 B, 58 lines)

## docs/FLASH_WRITE_POLICY.md (1 files)

- `docs/FLASH_WRITE_POLICY.md` (2317 B, 53 lines) — Internal-Flash Write Policy (standing rule, 2026-10-15)

## docs/OVERVIEW.md (1 files)

- `docs/OVERVIEW.md` (9271 B, 176 lines) — System Overview — M2 + SuperB Multi-Mode Firmware

## docs/PHASE10_NOTES.md (1 files)

- `docs/PHASE10_NOTES.md` (11706 B, 220 lines) — Phase 10 — Gateway mode (CAN0 ↔ SWCAN) (2026-10-08)

## docs/PHASE11_NOTES.md (1 files)

- `docs/PHASE11_NOTES.md` (13657 B, 249 lines) — Phase 11 — SuperB as communications appliance (2026-10-08)

## docs/PHASE12_NOTES.md (1 files)

- `docs/PHASE12_NOTES.md` (20126 B, 376 lines) — Phase 12 — Profiles, auto-detect, logging, test harness (2026-10-08)

## docs/PHASE1_NOTES.md (1 files)

- `docs/PHASE1_NOTES.md` (8944 B, 159 lines) — Phase 1 Notes — M2RET mode + SuperB wireless bridge

## docs/PHASE2_NOTES.md (1 files)

- `docs/PHASE2_NOTES.md` (11002 B, 203 lines) — Phase 2 Notes — ELM327 mode + SuperB web GUI

## docs/PHASE3_NOTES.md (1 files)

- `docs/PHASE3_NOTES.md` (8292 B, 154 lines) — Phase 3 Notes — UDS/diagnostics mode + OBD2 poller + web GUI extensions

## docs/PHASE4_NOTES.md (1 files)

- `docs/PHASE4_NOTES.md` (17779 B, 285 lines) — Phase 4 Notes — MITM Bridge Mode + STN Command Set (2026-10-04)

## docs/PHASE5_NOTES.md (1 files)

- `docs/PHASE5_NOTES.md` (10419 B, 188 lines) — Phase 5 Notes — PROG (Programming) Mode (2026-10-04)

## docs/PHASE6_NOTES.md (1 files)

- `docs/PHASE6_NOTES.md` (14855 B, 274 lines) — Phase 6 Notes — Transport Layer Completion (2026-10-08)

## docs/PHASE7_NOTES.md (1 files)

- `docs/PHASE7_NOTES.md` (13259 B, 247 lines) — Phase 7 Notes — K-line / ISO 9141 / KWP2000 Stack (2026-10-08)

## docs/PHASE8_NOTES.md (1 files)

- `docs/PHASE8_NOTES.md` (19131 B, 343 lines) — Phase 8 Notes — J1850 + SWCAN Production Hardening (2026-10-08)

## docs/PHASE9_NOTES.md (1 files)

- `docs/PHASE9_NOTES.md` (10717 B, 205 lines) — Phase 9 — Diagnostic layer depth (2026-10-08)

## docs/RESOURCE_OWNERSHIP.md (1 files)

- `docs/RESOURCE_OWNERSHIP.md` (16007 B, 241 lines) — Resource Ownership — Design-Critical Collisions (M2)

## docs/ROADMAP_PHASES_6_PLUS.md (1 files)

- `docs/ROADMAP_PHASES_6_PLUS.md` (13957 B, 267 lines) — Roadmap — Phases 6+ (APPROVED 2026-10-06)

## docs/SAFETY_REVIEW.md (1 files)

- `docs/SAFETY_REVIEW.md` (31885 B, 602 lines) — Safety Review — PROG (Programming) Mode (2026-10-04)

## docs/SDLOG_PHASE3_NOTES.md (1 files)

- `docs/SDLOG_PHASE3_NOTES.md` (10366 B, 190 lines) — SD Logging Phase 3 Notes — CAN frames to SD as CRTD (vA8.0)

## docs/SIM.md (1 files)

- `docs/SIM.md` (17104 B, 417 lines) — SIM — host-native simulation harness

## docs/audits (1 files)

- `docs/audits/chatgpt-2026-10-13-flash.md` (1945 B, 41 lines) — ChatGPT Audit — 2026-10-13 (flash geometry)

## docs/bolt-ev (5 files)

- `docs/bolt-ev/ATTRIBUTION.md` (878 B, 15 lines) — Attribution — Bolt EV PID sources
- `docs/bolt-ev/BOLT_EV_TEST.md` (8422 B, 171 lines) — 2023 Chevy Bolt EV — in-vehicle test support
- `docs/bolt-ev/bolt17.json` (1954 B, 102 lines)
- `docs/bolt-ev/bolt19.json` (1955 B, 102 lines)
- `docs/bolt-ev/ecu-scan-2026-10-10.txt` (2430 B, 82 lines)

## docs/oracle-crosscheck.md (1 files)

- `docs/oracle-crosscheck.md` (8044 B, 150 lines) — B2 oracle cross-checks (2026-10-15)

## lib/M2_SD_HSMCI (45 files)

- `lib/M2_SD_HSMCI/LICENSE` (1074 B, 21 lines)
- `lib/M2_SD_HSMCI/README-FORK.md` (3011 B, 54 lines) — M2_SD_HSMCI — vendored fork
- `lib/M2_SD_HSMCI/README.md` (1651 B, 35 lines) — SD HSMCI for Macchina M2
- `lib/M2_SD_HSMCI/examples/DataLogger_dif/DataLogger_dif.ino` (4066 B, 84 lines) — DataLogger - non-due-pins and data logger
- `lib/M2_SD_HSMCI/examples/DirManipulation/DirManipulation.ino` (2925 B, 62 lines) — DirManipulation - create, rename and delete directory
- `lib/M2_SD_HSMCI/examples/Dumpdata_SDtoSerial/Dumpdata_SDtoSerial.ino` (3071 B, 67 lines) — Dumpdata: SD to Serial - reading from SD and printing on SerialUSB (Arduino Due Native port)
- `lib/M2_SD_HSMCI/examples/Dumpdata_SerialtoSD/Dumpdata_SerialtoSD.ino` (2993 B, 66 lines) — Dumpdata: Serial to SD - reading from SerialUSB (Arduino Due Native port) and writing to file
- `lib/M2_SD_HSMCI/examples/FileList/FileList.ino` (5567 B, 128 lines) — FileList - creates files and writes to them, creates list of files, speed test
- `lib/M2_SD_HSMCI/examples/FileManipulation/FileManipulation.ino` (3181 B, 58 lines) — FileManipulation - open/create, close, rename, delete file
- `lib/M2_SD_HSMCI/examples/directory/directory.ino` (143 B, 10 lines)
- `lib/M2_SD_HSMCI/library.properties` (445 B, 10 lines)
- `lib/M2_SD_HSMCI/src/Arduino_Due_SD_HSMCI.cpp` (38192 B, 1020 lines) — Debug Functions (Change output channel if needed)
- `lib/M2_SD_HSMCI/src/Arduino_Due_SD_HSMCI.h` (8998 B, 345 lines) — Macchina M2 #define to use Macchine M2 specific defines in Macchina M2 variant files
- `lib/M2_SD_HSMCI/src/Configuration.h` (1333 B, 45 lines) — String lengths
- `lib/M2_SD_HSMCI/src/SD_HSMCI/SD_HSMCI.h` (4034 B, 112 lines) — SD_HSMCI ver 0.1
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/00readme.txt` (6375 B, 130 lines) — The FatFs module is a free software and there is NO WARRANTY.
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/ccsbcs.c` (29626 B, 540 lines) — Unicode - Local code bidirectional converter  (C)ChaN, 2009            */
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/compiler.h` (32769 B, 1017 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/conf_access.h` (6797 B, 162 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/conf_fatfs.h` (9383 B, 237 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/ctrl_access.c` (13054 B, 636 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/ctrl_access.h` (10147 B, 389 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/diskio.c` (8567 B, 349 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/diskio.h` (2360 B, 78 lines) — Low level disk interface modlue include file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/dmac.c` (12865 B, 484 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/dmac.h` (5363 B, 147 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/fattime_rtc.c` (2730 B, 91 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/ff.c` (137866 B, 4089 lines) — FatFs - FAT file system module  R0.09                  (C)ChaN, 2011
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/ff.h` (12022 B, 339 lines) — FatFs - FAT file system module include file  R0.09     (C)ChaN, 2011
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/ffconf.h` (7355 B, 192 lines) — FatFs - FAT file system module configuration file  R0.09  (C)ChaN, 2011
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/hsmci.c` (23149 B, 848 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/hsmci.h` (6165 B, 208 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/integer.h` (819 B, 37 lines) — Integer type definitions for FatFs module */
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/mrepeat.h` (23438 B, 336 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/preprocessor.h` (1892 B, 52 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/rtc.c` (16609 B, 672 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/rtc.h` (6128 B, 166 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/sd_mmc.c` (57909 B, 2174 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/sd_mmc.h` (10429 B, 330 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/sd_mmc_mem.c` (8072 B, 360 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/sd_mmc_mem.h` (7554 B, 225 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/sd_mmc_protocol.h` (44015 B, 1004 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/status_codes.h` (4143 B, 110 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/stringz.h` (2732 B, 82 lines) — \file
- `lib/M2_SD_HSMCI/src/SD_HSMCI/utility/tpaste.h` (3979 B, 102 lines) — \file

## lib/SWcan (4 files)

- `lib/SWcan/License.txt` (1080 B, 21 lines)
- `lib/SWcan/library.properties` (413 B, 10 lines)
- `lib/SWcan/src/MCP2515_sw_can.cpp` (2291 B, 68 lines) — Initalize the two mode pins and also set them to mode 3 which is normal mode
- `lib/SWcan/src/MCP2515_sw_can.h` (1593 B, 45 lines)

## lib/due_can (17 files)

- `lib/due_can/LICENSE` (26461 B, 504 lines)
- `lib/due_can/README-FORK.md` (3319 B, 64 lines) — due_can — vendored fork
- `lib/due_can/README.md` (381 B, 13 lines) — due_can
- `lib/due_can/examples/CAN_AutoBaud/CAN_AutoBaud.ino` (1722 B, 66 lines) — Arduino Due - Attempts to automatically figure out bus speed for each bus then show the trafic on the buses
- `lib/due_can/examples/CAN_EchoTest/CAN_EchoTest.ino` (2190 B, 87 lines) — Arduino Due - CAN Sample 1
- `lib/due_can/examples/CAN_ExtendedPingPong/CAN_ExtendedPingPong.ino` (3128 B, 108 lines) — Arduino Due - CANbus Library - Extended Frames with Ping/Pong sending
- `lib/due_can/examples/CAN_SendingTest/CAN_SendingTest.ino` (1109 B, 55 lines) — Reads all traffic on CAN0 and forwards it to CAN1 (and in the reverse direction) but modifies some frames first.
- `lib/due_can/examples/CAN_SnoopCB_WithObjects/CAN_SnoopCB_WithObjects.ino` (3288 B, 93 lines) — Arduino Due - Displays all traffic found on either canbus port
- `lib/due_can/examples/CAN_SnooperCB_Range/CAN_SnooperCB_Range.ino` (2583 B, 101 lines) — Required libraries
- `lib/due_can/examples/CAN_SnooperCallback/CAN_SnooperCallback.ino` (2576 B, 97 lines) — Arduino Due - Displays all traffic found on either canbus port
- `lib/due_can/examples/CAN_TrafficModifier/CAN_TrafficModifier.ino` (1758 B, 68 lines) — Reads all traffic on CAN0 and forwards it to CAN1 (and in the reverse direction) but modifies some frames first.
- `lib/due_can/examples/CAN_TrafficSnooper/CAN_TrafficSnooper.ino` (1571 B, 65 lines) — Arduino Due - Displays all traffic found on either canbus port
- `lib/due_can/howtouse.txt` (9070 B, 195 lines)
- `lib/due_can/keywords.txt` (2925 B, 117 lines) — classes, datatypes, C++ keywords
- `lib/due_can/library.properties` (398 B, 9 lines)
- `lib/due_can/src/due_can.cpp` (39679 B, 1500 lines) — Set the debugging interface for autobaud. You can switch serial ports or cause the calls to be removed entirely
- `lib/due_can/src/due_can.h` (11656 B, 286 lines) — ---- Fork change #1 (SD logging Phase 3, vA8.0): CRTD tap hook ----

## pack-directory/README.md (1 files)

- `pack-directory/README.md` (5035 B, 108 lines) — Pack Directory — Searchable Index & Agent Search Scripts

## pack-directory/build_index.py (1 files)

- `pack-directory/build_index.py` (15552 B, 368 lines) — Build a searchable directory (index) of the M2/SuperB firmware pack.

## pack-directory/search.py (1 files)

- `pack-directory/search.py` (7694 B, 205 lines) — Search the M2/SuperB firmware pack using the directory index.

## pack-directory/search.sh (1 files)

- `pack-directory/search.sh` (319 B, 6 lines) — Thin wrapper so an agent can call ./search.sh with the exact same

## partitions/superb_ota_4m.csv (1 files)

- `partitions/superb_ota_4m.csv` (536 B, 10 lines)

## scripts/bazzite-usb-check.sh (1 files)

- `scripts/bazzite-usb-check.sh` (5383 B, 132 lines) — bazzite-usb-check.sh — diagnose M2/SuperB USB connectivity on Bazzite.

## scripts/check_flash_slots.py (1 files)

- `scripts/check_flash_slots.py` (1144 B, 31 lines) — PlatformIO extra_script: fail the build if the M2 firmware grows into

## scripts/dbc_extract.py (1 files)

- `scripts/dbc_extract.py` (13935 B, 353 lines) — Build-time DBC extraction for the M2/SuperB firmware (Phase 12).

## scripts/git_sha.py (1 files)

- `scripts/git_sha.py` (1957 B, 55 lines) — PlatformIO extra_script: inject the short git SHA as FW_GIT_SHA and the

## scripts/hooks (1 files)

- `scripts/hooks/pre-commit` (978 B, 29 lines) — Local pre-commit gate: delegates to sim/ci.sh (the same gate CI runs).

## scripts/install-git-hooks.sh (1 files)

- `scripts/install-git-hooks.sh` (873 B, 29 lines) — Install the repo's tracked git hooks into .git/hooks/.

## scripts/oem_extract.py (1 files)

- `scripts/oem_extract.py` (7809 B, 189 lines) — Build-time OEM database extraction for the M2/SuperB firmware (Phase 9).

## scripts/ota_keygen.py (1 files)

- `scripts/ota_keygen.py` (3449 B, 91 lines) — Generate the SuperB OTA signing keypair (Phase 11).

## scripts/sign_ota.py (1 files)

- `scripts/sign_ota.py` (4128 B, 120 lines) — Sign a SuperB firmware image for OTA update (Phase 11).

## sim/broker.py (1 files)

- `sim/broker.py` (9926 B, 269 lines) — Bee-link broker: bridges sim_m2 <-> sim_superb, logs bytes, injects faults.

## sim/ci.sh (1 files)

- `sim/ci.sh` (2694 B, 58 lines) — Local mirror of .github/workflows/sim-ci.yml — same gate, no cloud required.

## sim/nvs (1 files)

- `sim/nvs/m2sb.dat` (126 B, 3 lines)

## sim/oracle (4 files)

- `sim/oracle/elm_diff.py` (7732 B, 235 lines) — B2: differential ELM327 test — our sim ELM mode vs ELM327-emulator.
- `sim/oracle/elm_diff_20261015.txt` (4582 B, 72 lines)
- `sim/oracle/elm_diff_20261018_upstream.txt` (4592 B, 72 lines)
- `sim/oracle/elm_diff_20261020_va16.txt` (4582 B, 72 lines)

## sim/run.sh (1 files)

- `sim/run.sh` (2345 B, 75 lines) — sim/run.sh — interactive sim session (docs/SIM.md).

## sim/tests (31 files)

- `sim/tests/__init__.py` (0 B, 0 lines)
- `sim/tests/elm_probe.py` (4673 B, 146 lines) — Differential probe: run app init sequences through the real
- `sim/tests/smoke.py` (9226 B, 271 lines) — Automated smoke test for the host-native sim harness (docs/SIM.md).
- `sim/tests/test_bee_fault.py` (5963 B, 203 lines) — Bee-link fault injection via broker :14003.
- `sim/tests/test_diag_events.py` (9036 B, 264 lines) — D8: diagnostic-event lines reach the SD log (D1-D7 verification).
- `sim/tests/test_elm_a3.py` (6142 B, 169 lines) — A3 ELM/STN emulation verification (vA11.0).
- `sim/tests/test_elm_atsh.py` (10110 B, 250 lines) — ATSH J1850/K-line headers on the /elm page (vA7.0) contract tests.
- `sim/tests/test_elm_trailing_nibble.py` (7107 B, 205 lines) — ELM trailing-nibble tolerance (vA20.0): one trailing hex nibble forgiven
- `sim/tests/test_f1_deferred_switch.py` (12739 B, 329 lines) — F1 (vA19.0): deferred mode switch — the quiesce-before-switch contract.
- `sim/tests/test_isotp_29bit.py` (7741 B, 222 lines) — P2 ISO-TP 29-bit client-path coverage (vA13.0).
- `sim/tests/test_isotp_a2.py` (9205 B, 242 lines) — A2 ISO-TP hardening verification (vA10.0).
- `sim/tests/test_isotp_ae.py` (5645 B, 175 lines) — P2-2 AE-aware responder round-trip.
- `sim/tests/test_isotp_p1_78.py` (7891 B, 226 lines) — P1 NRC 0x78 request-lifecycle verification (vA13.0).
- `sim/tests/test_isotp_p2_faults.py` (17206 B, 408 lines) — P2-3 hostile multi-frame response faults + extended DLC/FS / waitfc suite.
- `sim/tests/test_isotp_v21_profiles.py` (14028 B, 366 lines) — vA21.0 ISO-TP timing profiles (corrected edit list E1/E2/E3/E5/E6).
- `sim/tests/test_linklog.py` (14985 B, 421 lines) — D9: SuperB<->M2 link logging (vA18.0).
- `sim/tests/test_mitm.py` (5509 B, 186 lines) — MITM rule engine vs sim can inject.
- `sim/tests/test_monitor_exit.py` (12624 B, 371 lines) — vA16.0 (ATMR fix): monitor-exit drain — no phantom commands, no lag.
- `sim/tests/test_obd2_poller.py` (7398 B, 236 lines) — OBD2 poller mode vs scripted vehicle_ecu.
- `sim/tests/test_oracle_udsoncan.py` (8348 B, 244 lines) — B2: oracle cross-check — our ISO-TP/UDS formats vs udsoncan + can-isotp.
- `sim/tests/test_rx_id_gate.py` (15651 B, 391 lines) — vA17.0: RX-ID gate in isotp::waitFrame() — contract tests.
- `sim/tests/test_sdlog_can.py` (9972 B, 238 lines) — SD logging Phase 3 (vA8.0, CAN frames to CRTD) contract tests — sim-side.
- `sim/tests/test_sdlog_phase2.py` (5422 B, 137 lines) — SD logging Phase 2 (vA5.0) contract tests — sim-side only.
- `sim/tests/test_sdlog_v6.py` (4698 B, 122 lines) — SD ignore-CD setting (vA6.0) contract tests — sim-side only.
- `sim/tests/test_stn_filters.py` (19652 B, 502 lines) — vA22.0: STN filtering family — contract tests.
- `sim/tests/test_uds_policy.py` (1806 B, 51 lines) — Policy regression tests (Marcus decision 2026-10-10).
- `sim/tests/test_vehicle_elm.py` (6566 B, 195 lines) — Step 2: scripted vehicle ECU answers ELM327 Mode 01 PIDs in sim.
- `sim/tests/test_vehicle_mf.py` (13660 B, 350 lines) — vehicle_ecu multi-frame Flow Control via can tx / can rx.
- `sim/tests/test_vehicle_multi.py` (9946 B, 270 lines) — vehicle_ecu multi-ECU + fire-and-forget broadcasts (slice 1).
- `sim/tests/test_vehicle_set.py` (8514 B, 268 lines) — Option 1: vehicle set / ramp — encoding-boundary sweeps in sim.
- `sim/tests/test_vehicle_uds.py` (12055 B, 350 lines) — Step 2b: scripted vehicle ECU answers UDS services in sim.

## src/bringup (1 files)

- `src/bringup/main.cpp` (1407 B, 47 lines) — BRINGUP v5 — bisect ModeManager::begin() step by step.

## src/m2 (72 files)

- `src/m2/autodet.cpp` (9645 B, 291 lines) — M2 multi-mode firmware — auto-detection engine (Phase 12).
- `src/m2/autodet.h` (2733 B, 72 lines) — M2 multi-mode firmware — auto-detection engine (Phase 12).
- `src/m2/busfilter.cpp` (2999 B, 109 lines) — M2 multi-mode firmware — unified bus filter model (Phase 6).
- `src/m2/busfilter.h` (3427 B, 97 lines) — M2 multi-mode firmware — unified bus filter model (Phase 6).
- `src/m2/busstat.cpp` (3872 B, 151 lines) — M2 multi-mode firmware — per-bus error/status reporting (Phase 6).
- `src/m2/busstat.h` (2875 B, 69 lines) — M2 multi-mode firmware — per-bus error/status reporting (Phase 6).
- `src/m2/capgate.cpp` (4474 B, 115 lines) — M2 multi-mode firmware — capability gates implementation (Phase 9).
- `src/m2/capgate.h` (2854 B, 62 lines) — M2 multi-mode firmware — capability gates (Phase 9).
- `src/m2/dbc_gen.h` (103307 B, 1949 lines) — GENERATED by scripts/dbc_extract.py -- do not hand-edit.
- `src/m2/dbcsig.cpp` (6981 B, 203 lines) — M2 multi-mode firmware — DBC signal engine (Phase 12). See dbcsig.h.
- `src/m2/dbcsig.h` (3596 B, 81 lines) — M2 multi-mode firmware — DBC / custom-PID signal engine (Phase 12).
- `src/m2/debug.cpp` (288 B, 10 lines) — Single global fragment buffer for the SD mirror (see debug.h).
- `src/m2/debug.h` (6777 B, 194 lines) — Unified bus-level debug logging for all M2 modes (2026-10-08).
- `src/m2/discover.cpp` (9688 B, 283 lines) — M2 multi-mode firmware — vehicle discovery engine (Phase 9).
- `src/m2/discover.h` (2792 B, 74 lines) — M2 multi-mode firmware — vehicle discovery engine (Phase 9).
- `src/m2/flashstore.cpp` (8059 B, 215 lines) — M2 multi-mode firmware — flash-page emulated EEPROM (Phase 12).
- `src/m2/flashstore.h` (3744 B, 81 lines) — M2 multi-mode firmware — flash-page emulated EEPROM (Phase 12).
- `src/m2/isotp.cpp` (27234 B, 647 lines) — M2 multi-mode firmware — ISO 15765-2 implementation (Phases 2+6).
- `src/m2/isotp.h` (11009 B, 229 lines) — M2 multi-mode firmware — ISO 15765-2 transport layer (Phases 2+6).
- `src/m2/j1850.cpp` (23700 B, 609 lines) — M2 multi-mode firmware — SAE J1850 implementation (Phases 2, 7, 8).
- `src/m2/j1850.h` (5729 B, 121 lines) — M2 multi-mode firmware — SAE J1850 driver (Phases 2, 7, 8).
- `src/m2/kline.cpp` (20216 B, 561 lines) — M2 multi-mode firmware — ISO 9141-2 / KWP2000 K-line implementation (Phase 7).
- `src/m2/kline.h` (7323 B, 152 lines) — M2 multi-mode firmware — ISO 9141-2 / KWP2000 (ISO 14230) K-line driver (Phase 7).
- `src/m2/leds.cpp` (3787 B, 112 lines) — M2 multi-mode firmware — status LED implementation (vA2.0).
- `src/m2/leds.h` (1661 B, 38 lines) — M2 multi-mode firmware — status LEDs (vA2.0, per Marcus 2026-10-14).
- `src/m2/linklog.cpp` (10579 B, 316 lines) — M2 multi-mode firmware — SuperB<->M2 link logging (D9, vA18.0).
- `src/m2/linklog.h` (3960 B, 91 lines) — M2 multi-mode firmware — SuperB<->M2 link logging (D9, vA18.0).
- `src/m2/logrec.cpp` (4802 B, 181 lines) — M2 multi-mode firmware — diagnostic session logging (Phase 12).
- `src/m2/logrec.h` (3527 B, 91 lines) — M2 multi-mode firmware — diagnostic session logging (Phase 12).
- `src/m2/main.cpp` (2003 B, 52 lines) — M2 multi-mode firmware — Phase 1.
- `src/m2/mm_channel.cpp` (33735 B, 888 lines) — M2 multi-mode firmware — control channel implementation (Phase 2).
- `src/m2/mm_channel.h` (30884 B, 489 lines) — M2 multi-mode firmware — SuperB<->M2 control channel (Phase 2).
- `src/m2/mode_elm.cpp` (81439 B, 1853 lines) — M2 multi-mode firmware — ELM327 mode implementation (Phase 2).
- `src/m2/mode_elm.h` (3538 B, 70 lines) — M2 multi-mode firmware — ELM327 mode (Phase 2).
- `src/m2/mode_gateway.cpp` (29300 B, 779 lines) — M2 multi-mode firmware — GATEWAY mode implementation (Phase 10).
- `src/m2/mode_gateway.h` (5197 B, 107 lines) — M2 multi-mode firmware — GATEWAY mode (Phase 10): CAN0 <-> SWCAN.
- `src/m2/mode_m2ret.cpp` (35775 B, 818 lines) — M2RET mode — GVRET binary protocol over Serial (Bee UART @115200).
- `src/m2/mode_m2ret.h` (3087 B, 59 lines) — M2RET mode — GVRET binary protocol over the Bee UART (Serial @115200).
- `src/m2/mode_manager.cpp` (112035 B, 2735 lines) — M2 multi-mode firmware — mode manager implementation (Phase 1).
- `src/m2/mode_manager.h` (6493 B, 159 lines) — M2 multi-mode firmware — mode manager (Phase 1).
- `src/m2/mode_mitm.cpp` (23172 B, 629 lines) — M2 multi-mode firmware — MITM mode implementation (Phase 4).
- `src/m2/mode_mitm.h` (4392 B, 89 lines) — M2 multi-mode firmware — MITM (man-in-the-middle) mode (Phase 4).
- `src/m2/mode_obd2.cpp` (28707 B, 764 lines) — M2 multi-mode firmware — OBD2 poller implementation (Phase 3).
- `src/m2/mode_obd2.h` (2412 B, 57 lines) — M2 multi-mode firmware — OBD2 poller mode (Phase 3).
- `src/m2/mode_prog.cpp` (37896 B, 983 lines) — M2 multi-mode firmware — PROG (programming) mode implementation (Phase 5).
- `src/m2/mode_prog.h` (5806 B, 110 lines) — M2 multi-mode firmware — PROG (programming) mode (Phase 5).
- `src/m2/mode_slcan.cpp` (8219 B, 286 lines) — M2 multi-mode firmware — SLCAN / Lawicel ASCII transport (Phase 12).
- `src/m2/mode_slcan.h` (1666 B, 42 lines) — M2 multi-mode firmware — SLCAN / Lawicel ASCII transport (Phase 12).
- `src/m2/mode_stn.cpp` (646 B, 27 lines) — M2 multi-mode firmware — STN mode implementation (Phase 4).
- `src/m2/mode_stn.h` (2195 B, 45 lines) — M2 multi-mode firmware — STN mode (Phase 4).
- `src/m2/mode_uds.cpp` (38562 B, 926 lines) — M2 multi-mode firmware — UDS/diagnostics mode implementation (Phase 3).
- `src/m2/mode_uds.h` (3707 B, 75 lines) — M2 multi-mode firmware — UDS/diagnostics mode (Phase 3).
- `src/m2/oem_gen.h` (1597 B, 39 lines) — GENERATED by scripts/oem_extract.py -- do not hand-edit.
- `src/m2/pidreg.cpp` (8625 B, 188 lines) — M2 multi-mode firmware — OBD-II PID registry data + decoders (Phase 9).
- `src/m2/pidreg.h` (2787 B, 73 lines) — M2 multi-mode firmware — data-driven OBD-II PID registry (Phase 9).
- `src/m2/profiles.cpp` (15046 B, 430 lines) — M2 multi-mode firmware — vehicle profiles (Phase 12). See profiles.h.
- `src/m2/profiles.h` (5537 B, 114 lines) — M2 multi-mode firmware — vehicle profiles (Phase 12).
- `src/m2/rail9141.cpp` (1638 B, 61 lines) — M2 multi-mode firmware — shared 'J1850 9141 ON' power rail (Phase 7).
- `src/m2/rail9141.h` (1799 B, 40 lines) — M2 multi-mode firmware — shared 'J1850 9141 ON' power rail (Phase 7).
- `src/m2/sdlog.cpp` (49345 B, 1291 lines) — M2 SD logging — Phase 2 (vA5.0): system/debug .log to SD.
- `src/m2/sdlog.h` (17775 B, 327 lines) — M2 SD logging — Phase 2 (vA5.0): system/debug .log to SD.
- `src/m2/silent_pins.h` (2190 B, 57 lines) — silent_pins.h — TJA1051 silent-mode pin helpers.
- `src/m2/swcan.cpp` (14703 B, 415 lines) — M2 multi-mode firmware — SWCAN hardened driver implementation (Phase 8).
- `src/m2/swcan.h` (5968 B, 127 lines) — M2 multi-mode firmware — SWCAN (single-wire CAN) hardened driver (Phase 8).
- `src/m2/txsched.cpp` (4061 B, 148 lines) — M2 multi-mode firmware — generic TX scheduler (Phase 6).
- `src/m2/txsched.h` (2219 B, 55 lines) — M2 multi-mode firmware — generic TX scheduler (Phase 6).
- `src/m2/udsreg.cpp` (4950 B, 129 lines) — M2 multi-mode firmware — UDS DID/RID registry data (Phase 9).
- `src/m2/udsreg.h` (1631 B, 51 lines) — M2 multi-mode firmware — UDS DID/RID registries (Phase 9).
- `src/m2/vharness.cpp` (12524 B, 382 lines) — M2 multi-mode firmware — virtual ECU / self-test harness (Phase 12).
- `src/m2/vharness.h` (3269 B, 82 lines) — M2 multi-mode firmware — virtual ECU / self-test harness (Phase 12).
- `src/m2/xfer.cpp` (6595 B, 201 lines) — M2 multi-mode firmware — shared download engine (Phase 9).
- `src/m2/xfer.h` (3770 B, 85 lines) — M2 multi-mode firmware — shared ISO 14229-1 download engine (Phase 9).

## src/sim_shim (9 files)

- `src/sim_shim/Arduino.h` (11909 B, 300 lines) — sim_shim/Arduino.h — host-native Arduino API shim for the M2/SuperB sim envs.
- `src/sim_shim/MCP2515_sw_can.h` (1458 B, 44 lines) — sim_shim/MCP2515_sw_can.h — host-native SWcan stand-in for [env:sim_m2].
- `src/sim_shim/SPI.h` (435 B, 16 lines) — SPI.h — sim shim (native Linux build).
- `src/sim_shim/SimCAN_globals.cpp` (734 B, 22 lines) — sim_shim/SimCAN_globals.cpp — Can0/Can1 instances + sendFrame bus model.
- `src/sim_shim/due_can.h` (4732 B, 158 lines) — sim_shim/due_can.h — host-native due_can stand-in for [env:sim_m2].
- `src/sim_shim/sim_main.cpp` (692 B, 20 lines) — sim_shim/sim_main.cpp — host entry point for [env:sim_m2] / [env:sim_superb].
- `src/sim_shim/sim_support.cpp` (9319 B, 303 lines) — sim_shim/sim_support.cpp — host implementations for the Arduino API shim.
- `src/sim_shim/vehicle_ecu.cpp` (50658 B, 1413 lines) — sim_shim/vehicle_ecu.cpp — scripted OBD + UDS ECU for [env:sim_m2].
- `src/sim_shim/vehicle_ecu.h` (3395 B, 72 lines) — sim_shim/vehicle_ecu.h — scripted virtual ECU for host-native sim.

## src/sim_shim_esp (11 files)

- `src/sim_shim_esp/BluetoothSerial.h` (3121 B, 103 lines) — sim_shim_esp/BluetoothSerial.h — host-native BT SPP stand-in.
- `src/sim_shim_esp/Preferences.h` (4593 B, 143 lines) — sim_shim_esp/Preferences.h — file-backed NVS stand-in for [env:sim_superb].
- `src/sim_shim_esp/Update.h` (898 B, 35 lines) — sim_shim_esp/Update.h — host-native stub of ESP32 Arduino Update for
- `src/sim_shim_esp/WebServer.h` (15877 B, 439 lines) — sim_shim_esp/WebServer.h — host-native WebServer for [env:sim_superb].
- `src/sim_shim_esp/WebSocketsServer.h` (2097 B, 57 lines) — sim_shim_esp/WebSocketsServer.h — host-native stub of links2004/WebSockets
- `src/sim_shim_esp/WiFi.h` (5338 B, 188 lines) — sim_shim_esp/WiFi.h — host-native WiFi stand-in for [env:sim_superb].
- `src/sim_shim_esp/WiFi_globals.cpp` (107 B, 3 lines) — sim_shim_esp/WiFi_globals.cpp — WiFi instance for [env:sim_superb].
- `src/sim_shim_esp/mbedtls/ecdsa.h` (809 B, 27 lines) — sim_shim_esp/mbedtls/ecdsa.h — host-native stub of mbedTLS ECDSA for
- `src/sim_shim_esp/mbedtls/ecp.h` (842 B, 34 lines) — sim_shim_esp/mbedtls/ecp.h — host-native stub of mbedTLS ECP for
- `src/sim_shim_esp/mbedtls/sha256.h` (1125 B, 34 lines) — sim_shim_esp/mbedtls/sha256.h — host-native stub of mbedTLS SHA-256 for
- `src/sim_shim_esp/mbedtls_stub.cpp` (2288 B, 75 lines) — sim_shim_esp/mbedtls_stub.cpp — host-native stub implementations for the

## src/superb (2 files)

- `src/superb/main.cpp` (198470 B, 4853 lines) — SuperB (ESP32-WROOM-32D) firmware — Phase 2: wireless bridge + web GUI.
- `src/superb/ota_pubkey.h` (878 B, 18 lines) — GENERATED by scripts/ota_keygen.py — do not hand-edit.

## variants/m2 (9 files)

- `variants/m2/README.md` (489 B, 10 lines) — M2 board variant
- `variants/m2/libsam_sam3x8e_gcc_rel.a` (117430 B, binary)
- `variants/m2/linker_scripts/gcc/flash.ld` (4643 B, 146 lines) — SAM Software Package License
- `variants/m2/linker_scripts/gcc/sram.ld` (4432 B, 145 lines) — SAM Software Package License
- `variants/m2/linker_scripts/iar/flash.icf` (3096 B, 49 lines) — ###ICF### Section handled by ICF editor, don't touch! ****/
- `variants/m2/linker_scripts/iar/sram.icf` (1716 B, 33 lines) — ###ICF### Section handled by ICF editor, don't touch! ****/
- `variants/m2/pins_arduino.h` (823 B, 21 lines) — API compatibility
- `variants/m2/variant.cpp` (30994 B, 520 lines) — variant.cpp for Macchina M2
- `variants/m2/variant.h` (13095 B, 456 lines) — variant.h for Macchina M2
