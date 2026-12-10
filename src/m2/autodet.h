#pragma once
// M2 multi-mode firmware — auto-detection engine (Phase 12).
//
// Ordered probe: CAN (125k/250k/500k/1M x 11/29-bit, LISTEN-ONLY) ->
// K-line (5-baud / fast init) -> J1850 (VPW/PWM) -> SWCAN
// (normal/high-speed/wake). Looks for valid frames, stable timing, and
// known arbitration IDs (0x7DF functional, 0x7E8-0x7EF responses).
//
// SAFETY-CRITICAL DESIGN (documented, enforced in code):
//  - The engine is EXPLICITLY USER-INITIATED ONLY: `autodetect start`
//    on the USB console or CMD_AUTODET_START on the mm channel. It NEVER
//    runs on boot, NEVER in the background, and NEVER from any other
//    mode's normal operation.
//  - CAN probing is LISTEN-ONLY (due_can setListenOnlyMode): zero
//    transmit. TX consent (`autodetect start tx` / mm flag byte = 1,
//    plus the Phase 9 capgate ALLOW_TRANSMIT) currently enables NO
//    active probe — vA35.0 (vA27 Tier A N33 port): the K-line probe
//    is a stub, and the J1850/SWCAN stages are passive-only, so a
//    bus that only answers to an init/wake reports NOT FOUND even
//    with TX consent. Real active probing is a separate (Tier B)
//    design, not a flag flip.
//  - Passive stages first: J1850 and SWCAN are observed passively
//    (live buses chatter); active probing does not exist yet.
//
// Builds on the Phase 9 discover engine (CAN ECU find) — autodet adds
// the baud/format sweep and the multi-protocol ordering around it.
//
// vA35.0 (vA27 Tier A N34 port, doc only): 29-bit CAN has a known-ID
// blind spot — isKnownId() returns false for every extended frame,
// so a 29-bit diagnostic bus can never earn a "known ID" hit and
// caps at confidence 60/30, potentially losing selection to a stray
// 11-bit hit. No 29-bit known set is invented here: a 29-bit known
// set is OEM-specific (INFERRED). Distinguishing a cancelled scan
// from a completed NOT FOUND over the mm path stays Tier B (it
// needs a cancelled flag in the status wire format, a SuperB-side
// coordination item, deliberately not changed unilaterally).
//
// Evidence: VERIFIED = compiles. INFERRED = every detection behavior
// untested on hardware (no multi-protocol test vehicle here).

#include <Arduino.h>
#include <stdint.h>

namespace autodet {

enum : uint8_t {
    PROTO_NONE = 0,
    PROTO_CAN_11 = 1,
    PROTO_CAN_29 = 2,
    PROTO_KLINE = 3,
    PROTO_J1850_VPW = 4,
    PROTO_J1850_PWM = 5,
    PROTO_SWCAN = 6,
};

struct Result {
    bool done = false;
    bool found = false;
    uint8_t proto = PROTO_NONE;
    uint32_t baud = 0;        // CAN baud (0 for non-CAN)
    uint8_t bus = 0;          // CAN bus index used
    uint8_t confidence = 0;   // 0-100 heuristic score
    uint32_t framesSeen = 0;
    char note[48];            // human-readable stage detail
};

// Start a detection run. allowTx = true is a separate explicit user
// decision from starting the engine and requires capgate
// ALLOW_TRANSMIT — but today it enables NO active probe (see the
// header note above: K-line probe is a stub, J1850/SWCAN are
// passive-only), so TX consent changes nothing about what the scan
// can find. Returns false when refused (gates) or already running.
// Blocking; pumps the USB console for cancel ('q' + enter is NOT needed —
// the run is short; use the mm cancel path for remote abort).
bool start(bool allowTx);

// Cooperative cancel (mm/console).
void cancel();

// Last completed (or attempted) run.
const Result& lastResult();

// Human-readable report on SerialUSB.
void print(const Result& r);

} // namespace autodet
