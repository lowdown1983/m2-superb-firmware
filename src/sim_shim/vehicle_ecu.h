#pragma once
// sim_shim/vehicle_ecu.h — scripted virtual ECU for host-native sim.
//
// Driven from CANRaw::sendFrame(): OBD Mode 01 and UDS services are answered
// via injectFrame(). Multi-frame responses (e.g. VIN DID 0xF190) use FF +
// CF after the tester's Flow Control (ISO 15765-2):
//   - BS=0  → send all remaining CFs after one CTS FC
//   - BS=N  → send at most N CFs, then wait for the next FC
//   - FS=1/2 (Wait/Overflow) → abort, no further CFs
//   - STmin is enforced (B1): real sleep between CFs per the FC's STmin
//   - 11-bit and 29-bit FC gated to the transfer's owning ECU
//
// Request-side MF (B1): FF → FC (BS=0, STmin=0) → CF reassembly → UDS
// dispatch. 32-bit FF escape supported. One outstanding MF request per bus.
// Buffer 256 B; oversize FF → FC Overflow, no dispatch.
//
// UDS notes (B1, P2* bytes corrected in B2): 0x10 0x50 carries P2/P2*
// FIXTURE bytes (P2 = 50 ms at 1 ms units; P2* = 5000 ms at 10 ms units,
// raw 0x01F4) and resets SecurityAccess state. 0x27: varying seed,
// TEST-ONLY key formula (key = seed ^ 0xA5A5A5A5, NOT an OEM algorithm),
// NRC 0x36 lockout after 3 bad keys.
//
// P2-2 AE-aware responder: requests with a leading address-extension byte
// (EXTENDED / MIXED_11) are parsed with AE-shifted PCI; the same AE is
// echoed on every response frame. Normal framing is unchanged.
//
// P1 test-only 0x78 knob: 31 01 F0 <mode> (modes 1–4) emits NRC 0x78
// sequences with deferred final response via non-blocking scheduleInjectSf.
// Other 0x31 requests remain NRC 0x11 (serviceNotSupported).
//
// Multi-ECU (slice 1): two hardcoded ECUs
//   ECU0: phys 7E0 / 18DA10F1 → resp 7E8 / 18DAF110  (default functional responder)
//   ECU1: phys 7E1 / 18DA11F1 → resp 7E9 / 18DAF111
// Functional 7DF / 18DB33F1 → ECU0 only (multi-response parked).
//
// Broadcasts (slice 1): fire-and-forget on Can0 only; default OFF.
//   IDs 0x0C9 / 0x3E9 / 0x1A1 / 0x1F5 (payloads INFERRED).
//   Advanced only by console `vehicle broadcast tick` (deterministic).
//
// Runtime knobs (sim console, intercepted in SerialUSB stdio path — no
// src/m2 changes):
//   vehicle set  rpm|speed|coolant|throttle <value>
//   vehicle ramp rpm|speed|coolant|throttle <from> <to> <steps>
//   vehicle show
//   vehicle broadcast on|off|status|tick
//   vehicle faultresp off|wrongsn|stall
//   vehicle faultresp shortsf|shortff|shortcf|shortfc <1..7>
//   vehicle faultresp badfc <0..15>
//   vehicle faultresp waitfc <0..3>   // A2-2: N WAIT FCs then CTS
//   can inject <0|1> <idHex> <dataHex>   // RX only (MITM/tests)
//   can tx <0|1> <idHex> <dataHex>       // sendFrame → vehicle_ecu onTx
//   can rx <0|1>                         // drain/print RX queue
// Ramp advances one step each time that signal is read (OBD PID request).
// Purpose: encoding-boundary sweeps, not a car model.
//
// Evidence: INFERRED vehicle values / broadcast payloads. Paths VERIFIED in sim pytest.

#include "due_can.h"

namespace vehicle_ecu {

void onTx(CANRaw* bus, const CAN_FRAME& tx);
void setEnabled(bool on);
bool enabled();

// Console intercept for `vehicle ...` and `can inject ...`. Returns true
// if consumed (caller must NOT feed the line to the firmware).
bool handleConsoleLine(const char* line,
                       void (*reply)(const char* msg, void* ctx),
                       void* ctx);

}  // namespace vehicle_ecu
