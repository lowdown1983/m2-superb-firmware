#pragma once
// M2 multi-mode firmware — ELM327 mode (Phase 2).
//
// A genuine-protocol ELM327 implementation (not an emulator): AT commands are
// answered in real ELM327 response formats (prompt '>', OK, '?', NO DATA,
// STOPPED), and OBD-II requests perform REAL bus transactions — CAN via the
// shared ISO-TP module (isotp.h), J1850 PWM/VPW via j1850.h. Anything the
// bus doesn't answer within the ATST timeout returns NO DATA.
//
// Transport: Serial (Bee UART @115200, immutable) — the SuperB bridges app
// traffic (BT SPP / WiFi TCP) to it. The multimode control channel
// (F1 7E ...) is diverted in the byte pump before line assembly, so the
// SuperB's web GUI can supervise this mode without polluting the AT stream.
//
// AT SUBSET: the commands Torque/FORScan actually use (see mode_elm.cpp).
// Response-format conventions follow the ELM327 datasheet behavior and
// Collin Kidder's ELM327_Emulator (M2RET tree) where the datasheet is
// ambiguous; deviations are marked INFERRED.
//
// Resource claims: CAN0 (for CAN protocols), J1850 block (for protocols
// 1/2, only if FEAT_J1850 enabled), SWCAN block (vA23.0 Stage 1:
// protocol D only, monitor-only, listen-only). exit() releases before
// the manager's quiesceBuses() runs.

#include <Arduino.h>

namespace elm {

void begin();   // reset ELM state to power-on defaults; enter mode
void loop();    // pump Serial (AT lines + mm-channel divert)
void exit();    // release bus resources (idempotent)

// Feature gate from the mode manager (mm SET_FEATURE / web GUI).
void setJ1850Enabled(bool en);

// Phase 4: STN extension. STN mode reuses this ELM core with ST-command
// parsing enabled (genuine STN chips are ELM327 supersets — FRPM:
// "fully compatible with the ELM327 AT command set"). All AT commands
// keep working; ST commands are dispatched in stCommand() (mode_elm.cpp).
// The STN subset boundary is documented in docs/PHASE4_NOTES.md.
void setStnMode(bool en);

// Web GUI supervision (mm CMD_ELM_CFG): get/set the adjustable ELM
// settings. Blob layout (vA7.0: ATSH J1850/K-line headers appended):
//   [0] protoNum (0=auto, else 1,2,3,4,5,6,7,8,9,0xB,0xC,0xD SWCAN)
//   [1] flags: bit0 echo(ATE), bit1 linefeed(ATL), bit2 headers(ATH),
//        bit3 spaces(ATS), bit4 allowLong(ATAL), bit5 caf(ATCAF),
//        bit6 cfc(ATCFC), bit7 kwCheck(ATKW)
//   [2] stSetting (ATST, 4ms units)   [3] adaptive (ATAT 0..2)
//   [4..7] canTxIdOvr LE32   [8] canTxIdSet (ATSH for CAN)
//   [9..12] canRxFilter LE32  [13..16] canRxMask LE32  [17] canRxFilterSet
//        (ATCRA/ATCF/ATCM)
//   [18] isoInitAddr (ATIIA)  [19..22] isoBaud LE32 (ATIB: 10400/4800/9600)
//   [23] activeProto (get only; read-only, 0 = none resolved yet)
//   Get [24..26] hdr1850[3] (ATSH for J1850), [27..29] hdrKline[3]
//        (ATSH for K-line). Any byte value is valid; no range check.
//        Get blob is [0..29] (30 bytes). Set payload is [0..28]
//        (29 bytes: [0..22] as above + the 6 header bytes at
//        [23..25] hdr1850, [26..28] hdrKline — one lower than the
//        get positions, because set carries no activeProto byte).
//        cfgSet validates everything before
//        applying anything; a protocol change releases the bus like
//        ATSP does. Header semantics unchanged: the K-line header
//        resets to the per-protocol default on the next successful
//        K-line busActivate (9141 -> 68 6A F1, KWP -> C1 33 F1),
//        the J1850 header persists across activations, and
//        ATZ/begin() resets both to 68 6A F1.
void cfgGet(uint8_t* out);
bool cfgSet(const uint8_t* p);

} // namespace elm
