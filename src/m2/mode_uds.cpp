// M2 multi-mode firmware — UDS/diagnostics mode implementation (Phase 3).
// See mode_uds.h for the contract.
//
// Service/NRC semantics per ISO 14229-1 (public standard); transport per
// ISO 15765-2 via the shared isotp module. Nothing about the standard is
// invented here; anything not testable without a bench is INFERRED.

#include "mode_uds.h"
#include "mode_manager.h"  // modes::canBegin0/1, canEnd0/1
#include "mm_channel.h"    // mm::ST_* codes
#include "isotp.h"
#include "udsreg.h"   // Phase 9: DID/RID registries
#include "capgate.h"  // Phase 9: capability gates
#include "xfer.h"     // Phase 9: shared 0x34/0x36/0x37 download engine
#include "discover.h" // Phase 9: vehicle discovery engine
#include "debug.h"    // D2: diagnostic events (dbg -> SD log)
#include <due_can.h>

namespace uds {

namespace {

// ---- config (staged; survives mode switches) ----
uint8_t busSel = 0;            // 0 = CAN0, 1 = CAN1
uint32_t baud = 500000;        // allow-listed
uint32_t txId = 0x7E0;         // physical request ID
uint32_t rxId = 0x7E8;         // physical response ID
bool funcMode = false;         // true = functional 0x7DF
bool tpEnabled = false;
uint16_t tpIntervalMs = 2000;  // INFERRED default
uint8_t secLevel = 0;          // Phase 9: highest unlocked 0x27 level
                               // (tracked only; 0x27 stays a stub — the
                               // user supplies keys, we track successes)

// Phase 9: shared download engine state (0x34/0x36/0x37 via UDS mode).
xfer::State dl;

// ---- runtime state ----
bool active = false;           // mode entered
bool busUp = false;            // CAN begun for the current config
uint8_t session = 0x01;        // current diagnostic session
uint32_t lastActivity = 0;     // last ECU response (tester-present TX alone does not advance it)
uint32_t lastTp = 0;

// Arm-confirm for destructive services (0x11 ECUReset, 0x14
// ClearDiagnosticInformation, 0x2E WriteDID).
// First invocation arms; the identical command within ARM_MS executes.
constexpr uint32_t ARM_MS = 10000;
bool armed = false;
uint32_t armedAt = 0;
uint8_t armedSvc = 0;
// M1 fix (review): armedData must cover the full service buffer.
// It was 8B while confirmGate could be called with len up to 11 — the
// compare loop read past the end (UB) and confirms could never match.
// Corrected M37 (2026-10-30): widened to 64B with the console/sendRaw
// buffers below, so a long WriteDID is confirmed in full, not truncated.
uint8_t armedData[64];
uint8_t armedLen = 0;
// Tier B B3: mm-path arm state, SEPARATE from the console `armed`
// slot above. Console and mm arms must never satisfy each other (a
// console arm must not authorize a web repeat or vice versa), and
// both are cleared on mode entry/exit so staging never survives a
// mode switch. Comparison is identical to confirmGate: service byte
// + full data + length.
bool mmArmed = false;
uint32_t mmArmedAt = 0;
uint8_t mmArmedSvc = 0;
uint8_t mmArmedData[64];
uint8_t mmArmedLen = 0;

// mm-channel divert state for the Serial pump (same pattern as ELM).
bool mmBinActive = false;
bool sawF1 = false;
uint32_t sawF1At = 0;  // vA27.0 (C02): valid only while sawF1 is true

// vA27.0 (C02): expire a stale F1 prefix before handling the next byte
// (see mm_channel.h for the 10 ms bound).
inline void sawF1Expire()
{
    if (sawF1 && (uint32_t)(millis() - sawF1At) > mm::kSawF1TimeoutMs) {
        sawF1 = false; sawF1At = 0;
    }
}

constexpr uint32_t SESSION_TIMEOUT_MS = 5000;  // INFERRED (ISO 14229 S3)

bool validBaud(uint32_t b)
{
    return b == 100000 || b == 125000 || b == 250000 || b == 500000 ||
           b == 800000 || b == 1000000;
}

CANRaw* busPtr() { return (busSel == 0) ? &Can0 : &Can1; }

bool busAcquire()
{
    if (busUp) return true;
    if (busSel == 0) modes::canBegin0(baud);
    else modes::canBegin1(baud);
    // Promiscuous RX (ELM pattern): functional 0x7DF gets 0x7E8..0x7EF
    // answers; isotp filters by rxAnyId in software.
    CANRaw* b = busPtr();
    for (int m = 0; m < 7; m++) b->setRXFilter(m, 0, 0, (m < 3));
    busUp = true;
    return true;
}

void busRelease()
{
    if (!busUp) return;
    if (busSel == 0) modes::canEnd0(); else modes::canEnd1();
    busUp = false;
}

isotp::Endpoint endpoint()
{
    isotp::Endpoint ep;
    ep.bus = busPtr();
    ep.extended = false;  // Phase 3: 11-bit only (documented)
    if (funcMode) { ep.txId = 0x7DF; ep.rxAnyId = 0; }
    else { ep.txId = txId; ep.rxAnyId = rxId; }
    return ep;
}

// ---- hex helpers ----
bool hexByte(const char* t, uint8_t& out)
{
    if (t[0] == '\0' || t[2] != '\0') return false;
    char* e; long v = strtol(t, &e, 16);
    if (*e != '\0' || v < 0 || v > 0xFF) return false;
    out = (uint8_t)v;
    return true;
}
bool hexU32(const char* t, uint32_t& out)
{
    if (t[0] == '\0') return false;
    char* e; unsigned long v = strtoul(t, &e, 16);
    if (*e != '\0' || v > 0x1FFFFFFF) return false;
    out = (uint32_t)v;
    return true;
}
void printHex2(uint8_t b)
{
    const char* H = "0123456789ABCDEF";
    SerialUSB.write((uint8_t)H[(b >> 4) & 0xF]);
    SerialUSB.write((uint8_t)H[b & 0xF]);
}
void printBytes(const uint8_t* d, uint8_t n)
{
    for (uint8_t i = 0; i < n; i++) {
        if (i) SerialUSB.write(' ');
        printHex2(d[i]);
    }
}

// ---- core transact: send svc[], collect responses ----
struct TxResult {
    uint8_t nResp = 0;
    // vA28.0 (N31a): unified UDS cap of 8 — ELM obdCan() already uses
    // resps[8] and OBD2 uses rs[8], but the UDS console path capped
    // at 4, silently dropping the 5th+ responder on a functional
    // request (the Bolt EV answers with 5 ECUs). mmTx still reports
    // nResp and copies only the first payload, so the mm reply
    // format is unchanged by this widening.
    isotp::Response r[8];
};

// D2: `quiet` (tester-present keepalive, xfer-engine block steps) skips
// the TX/RX hex lines — those callers fire on a cadence or per block and
// would churn the SD ring; their FAILURES (NO DATA, NRC) still log.
TxResult transact(const uint8_t* svc, uint8_t svcLen, uint16_t timeoutMs = 1000,
                  bool quiet = false, bool sizeWithAdoptedP2 = true)
{
    TxResult t;
    if (!active) {
        dbg::println(F("[uds] transact refused: mode not active"));
        return t;
    }
    if (!busAcquire()) {
        dbg::println(F("[uds] transact refused: bus acquire failed"));
        return t;
    }
    // Tier A (M28): size the first-response window from the session-
    // adopted P2 when one is known. The adopted P2 lives in the global
    // ISO-TP default (see the 0x50 adoption below, kept so `isotp show`
    // still reports it); this reads it here, in UDS only, and does not
    // hand adopted timing to any other caller. 500 ms of poll slack
    // covers the requestMulti poll quantum at the P2 boundary. The
    // tester-present keepalive passes sizeWithAdoptedP2=false: it is a
    // suppressed 0x3E 0x80 with no response expected, so sizing its
    // 500 ms wait by P2 would stall the loop for seconds per keepalive.
    uint16_t effTimeoutMs = timeoutMs;
    if (sizeWithAdoptedP2) {
        isotp::Config adopted;
        isotp::getDefault(adopted);
        uint32_t p2Window = (uint32_t)adopted.p2InfoMs + 500;
        if (p2Window > 65535) p2Window = 65535;  // no uint16 wrap
        if (p2Window > effTimeoutMs) effTimeoutMs = (uint16_t)p2Window;
    }
    isotp::Endpoint ep = endpoint();
    if (!quiet) {
        // D-F2: full request hex (ELM precedent), except 0x27 sendKey
        // (even subfunction): log only the 2 header bytes — key material
        // must never reach the log.
        if (svcLen >= 2 && svc[0] == 0x27 && (svc[1] % 2) == 0)
            dbg::hexBytes(F("[uds] TX (key redacted)"), ep.txId, svc, 2);
        else
            dbg::hexBytes(F("[uds] TX"), ep.txId, svc, svcLen);
    }
    t.nResp = isotp::requestMulti(ep, svc, svcLen, t.r, 8, effTimeoutMs, 200);
    if (t.nResp == 0) {
        dbg::print(F("[uds] NO DATA (timeout "));
        dbg::print((uint32_t)effTimeoutMs);
        dbg::println(F(" ms)"));
    } else {
        if (!quiet) {
            for (uint8_t i = 0; i < t.nResp; i++)
                dbg::hexBytes(F("[uds] RX"), t.r[i].senderId, t.r[i].data,
                              t.r[i].len);
        }
        if (t.r[0].len >= 3 && t.r[0].data[0] == 0x7F) {
            dbg::print(F("[uds] NEGATIVE, NRC 0x"));
            dbg::print((uint32_t)t.r[0].data[2], HEX);
            dbg::print(F(" ("));
            dbg::print(nrcText(t.r[0].data[2]));
            dbg::println(F(")"));
        }
    }
    // Tier A (N2): lastActivity advances only on a response (any
    // response, positive or negative, counts as ECU activity). A
    // failed transact must not keep the session alive forever — the
    // old unconditional update let a dead ECU look alive as long as
    // tester-present kept firing. Consequence, stated plainly:
    // suppressed tester-present (0x3E 0x80) yields no response by
    // design, so with TP on and no other successful traffic the local
    // session still times out after SESSION_TIMEOUT_MS; that is the
    // fail-safe direction (local state drops, the ECU session is
    // re-established by re-issuing 0x10), not proof the ECU dropped.
    uint32_t now = millis();
    if (t.nResp > 0) lastActivity = now;
    // Session tracking: positive 0x10 response adopts the requested session.
    // m6 fix (review): a session change invalidates any unlocked security
    // level — secLevel must not go stale across sessions.
    if (svcLen >= 2 && svc[0] == 0x10) {
        for (uint8_t i = 0; i < t.nResp; i++) {
            if (t.r[i].len >= 1 && t.r[i].data[0] == 0x50) {
                bool changed = (svc[1] != session);
                if (changed) secLevel = 0;
                session = svc[1];
                // vA10.0 (A2-4): adopt the ECU's P2/P2* server timing
                // (ISO 14229-1: byte 1 = session type, bytes 2-3 =
                // P2_server_max in ms, bytes 4-5 = P2*_server_max in
                // 10 ms units). Sanity-clamped; insane values keep
                // the defaults.
                if (t.r[i].len >= 6) {
                    uint16_t p2 = (uint16_t)((t.r[i].data[2] << 8) |
                                             t.r[i].data[3]);
                    uint32_t p2s = (uint32_t)(((t.r[i].data[4] << 8) |
                                               t.r[i].data[5]) * 10);
                    isotp::Config cfg;
                    isotp::getDefault(cfg);
                    if (p2 > 0 && p2 <= 5000) cfg.p2InfoMs = p2;
                    // Review fix (vA12.0): p2StarMs is uint16_t — clamp to the
                    // field width, not the ISO legal range, or values
                    // 65536..600000 wrap on assignment (e.g. 70000 -> 4464).
                    if (p2s > 0 && p2s <= 60000) cfg.p2StarMs = (uint16_t)p2s;
                    // vA35.0 (vA27 Tier A N14 port, log only): an ECU
                    // P2* the clamp rejects used to be silently
                    // dropped, keeping the 5000 ms default with no
                    // trace. Widening p2StarMs to uint32_t and
                    // deciding the legal maximum stay Tier B.
                    else if (p2s > 0) {
                        SerialUSB.print(F("[uds] P2* "));
                        SerialUSB.print(p2s);
                        SerialUSB.println(F(" ms rejected by clamp (keeping 5000 ms default)"));
                    }
                    // NOTE (vA12.0, corrected vA21.0): this mutates the
                    // process-wide default config, so only callers that
                    // pass nullptr inherit the adopted timing until the
                    // next 0x10 — ELM auto-detect probe, STPX, and
                    // discover. ELM obdCan and all OBD2 sites pass an
                    // explicit 15765-4 profile (vA21.0 E3) and do NOT
                    // inherit it. Harmless in practice (one vehicle at
                    // a time), but it is cross-mode coupling by design,
                    // not accident. Tier A (M28): transact() now also
                    // sizes its own first-response window from this
                    // adopted p2InfoMs (max(caller timeout, P2 + 500 ms)),
                    // so p2InfoMs is no longer purely informational for
                    // UDS callers; the P2* hold in requestMulti still
                    // comes from the adopted p2StarMs here.
                    isotp::setDefault(cfg);
                }
                // D2: log the session change with the timing it adopted, so
                // a later timeout trace shows what the timing basis was.
                if (changed) {
                    dbg::print(F("[uds] session -> 0x"));
                    dbg::print((uint32_t)session, HEX);
                    if (t.r[i].len >= 6) {
                        isotp::Config now;
                        isotp::getDefault(now);
                        dbg::print(F(" (P2="));
                        dbg::print((uint32_t)now.p2InfoMs);
                        dbg::print(F(" ms, P2*="));
                        dbg::print((uint32_t)now.p2StarMs);
                        dbg::print(F(" ms)"));
                    }
                    dbg::println(F(""));
                }
                break;
            }
        }
    }
    return t;
}

void printTx(const uint8_t* svc, uint8_t svcLen)
{
    SerialUSB.print(F("TX "));
    SerialUSB.print(funcMode ? F("7DF") : String(txId, HEX));
    SerialUSB.print(F(": "));
    // vA28.0 (M14): same redaction rule as transact()'s SD-log path
    // — a 0x27 sendKey (even subfunction) prints only the 2 header
    // bytes plus a marker. The key bytes previously leaked here on
    // the USB console even though transact() redacted the SD log;
    // every console caller (including the uds dl path) goes through
    // printTx, so this one site covers them all. 0x27 seed requests
    // (odd subfunction) print in full, as before.
    if (svcLen >= 2 && svc[0] == 0x27 && (svc[1] % 2) == 0) {
        printBytes(svc, 2);
        SerialUSB.print(F(" [key redacted]"));
    } else {
        printBytes(svc, svcLen);
    }
    SerialUSB.println();
}

void printResponses(const TxResult& t, uint8_t svc)
{
    if (t.nResp == 0) {
        SerialUSB.println(F("NO DATA"));
        return;
    }
    for (uint8_t i = 0; i < t.nResp; i++) {
        const isotp::Response& r = t.r[i];
        SerialUSB.print(F("RX "));
        SerialUSB.print(String(r.senderId, HEX));
        SerialUSB.print(F(" ("));
        SerialUSB.print(r.len);
        SerialUSB.print(F("): "));
        printBytes(r.data, r.len);
        if (r.len >= 3 && r.data[0] == 0x7F && r.data[1] == svc) {
            SerialUSB.print(F("  -> NEGATIVE, "));
            SerialUSB.print(nrcText(r.data[2]));
            SerialUSB.print(F(" (NRC 0x"));
            printHex2(r.data[2]);
            SerialUSB.print(F(")"));
        } else if (r.len >= 1 && r.data[0] == (uint8_t)(svc + 0x40)) {
            SerialUSB.print(F("  -> positive"));
        } else {
            SerialUSB.print(F("  -> UNEXPECTED response SID"));
        }
        SerialUSB.println();
    }
}

// Arm-confirm gate for 0x11 / 0x14 / 0x2E. Returns true if the command may run.
bool confirmGate(uint8_t svc, const uint8_t* data, uint8_t len)
{
    // M1 fix (review): clamp len to the armedData capacity so the compare
    // and copy loops can never run past the buffer.
    if (len > sizeof(armedData)) len = sizeof(armedData);
    uint32_t now = millis();
    if (armed && (uint32_t)(now - armedAt) < ARM_MS &&
        armedSvc == svc && armedLen == len) {
        bool same = true;
        for (uint8_t i = 0; i < len; i++)
            if (armedData[i] != data[i]) { same = false; break; }
        if (same) {
            armed = false;
            dbg::print(F("[uds] confirm matched, executing svc=0x"));
            dbg::println((uint32_t)svc, HEX);
            return true;
        }
    }
    armed = true; armedAt = now; armedSvc = svc; armedLen = len;
    for (uint8_t i = 0; i < len; i++)
        armedData[i] = data[i];
    SerialUSB.println(F("WARNING: this service can change vehicle behavior."));
    if (svc == 0x11) SerialUSB.println(F("ECUReset will reset the ECU."));
    if (svc == 0x14) SerialUSB.println(F("ClearDiagnosticInformation erases stored DTCs."));
    if (svc == 0x2E) SerialUSB.println(F("WriteDataByIdentifier writes to the ECU."));
    SerialUSB.println(F("Repeat the IDENTICAL command within 10 s to execute."));
    dbg::print(F("[uds] confirm required svc=0x"));
    dbg::print((uint32_t)svc, HEX);
    dbg::println(F(" (repeat identical cmd within 10 s)"));
    return false;
}

// Tier B B3: mm-path arm-confirm, mirroring confirmGate's comparison
// but on the separate mm arm slot. Returns true when the command may
// run (identical repeat within ARM_MS); returns false and STAGES the
// command otherwise. The caller returns ST_STAGED on a stage — the
// ST_STAGED reply IS the staged signal to SuperB (no SerialUSB
// warning text: the mm user is the web GUI, not the USB console).
// Cap-gate still precedes this: the caller checks the grant first,
// so a missing grant refuses before any staging happens.
bool mmConfirmGate(uint8_t svc, const uint8_t* data, uint8_t len)
{
    if (len > sizeof(mmArmedData)) len = sizeof(mmArmedData);
    uint32_t now = millis();
    if (mmArmed && (uint32_t)(now - mmArmedAt) < ARM_MS &&
        mmArmedSvc == svc && mmArmedLen == len) {
        bool same = true;
        for (uint8_t i = 0; i < len; i++)
            if (mmArmedData[i] != data[i]) { same = false; break; }
        if (same) {
            mmArmed = false;
            dbg::print(F("[uds] mm confirm matched, executing svc=0x"));
            dbg::println((uint32_t)svc, HEX);
            return true;
        }
    }
    mmArmed = true; mmArmedAt = now; mmArmedSvc = svc; mmArmedLen = len;
    for (uint8_t i = 0; i < len; i++)
        mmArmedData[i] = data[i];
    dbg::print(F("[uds] mm confirm staged svc=0x"));
    dbg::print((uint32_t)svc, HEX);
    dbg::println(F(" (identical repeat within 10 s executes)"));
    return false;
}

// Phase 9: service -> minimum capability grant. This is the enforcement
// point that keeps a 0x2E/0x31/flash command from behaving like a read.
capgate::Grant grantFor(uint8_t svc, const uint8_t* data, uint8_t len)
{
    switch (svc) {
        case 0x11:  // ECUReset
        case 0x14:  // ClearDiagnosticInformation
        case 0x2E:  // WriteDataByIdentifier
        // M2 fix (review): these change ECU state but were falling through
        // to ALLOW_TRANSMIT (write-as-read). 0x28 disables communication,
        // 0x85 disables DTC storage, 0x86 configures unsolicited responses.
        case 0x28:  // CommunicationControl
        case 0x85:  // ControlDTCSetting
        case 0x86:  // ResponseOnEvent
            return capgate::Grant::ALLOW_DIAGNOSTIC_WRITE;
        case 0x2F:  // InputOutputControlByIdentifier
            return capgate::Grant::ALLOW_ACTUATOR_CONTROL;
        // M2 fix (review): 0x02 is stopRoutine (state-changing), 0x03 is
        // requestRoutineResults (a pure read). The old code had them
        // swapped — 0x03 gated as WRITE, 0x02 as TRANSMIT.
        case 0x31:  // RoutineControl
            if (len >= 1 && (data[0] == 0x01 || data[0] == 0x02))
                return capgate::Grant::ALLOW_DIAGNOSTIC_WRITE;
            return capgate::Grant::ALLOW_TRANSMIT;
        case 0x34: case 0x36: case 0x37:  // transfer/download
            return capgate::Grant::ALLOW_FLASH_PROGRAMMING;
        case 0x27:  // SecurityAccess stub: passthrough only
        default:
            return capgate::Grant::ALLOW_TRANSMIT;
    }
}

void sendRaw(const uint8_t* svc, uint8_t svcLen)
{
    if (svcLen == 0) return;
    // vA34.0 (vA27 Tier A N18 port): the copy below is bounded,
    // but svcLen itself was never clamped, so a future caller
    // passing svcLen > 64 would make grantFor(), printTx(), and
    // transact() read past buf[]. Latent in-tree: current callers
    // cap at 64 (console) and 12 (mm path, ST_BAD_ARG above 12).
    if (svcLen > 64) {
        SerialUSB.println(F("Refused: service too long (max 64)"));
        return;
    }
    // 0x14 with no group: default to FFFFFF (all DTCs) — ISO 14229-1.
    // Corrected M37: 64B, matching the console parse buffer and the
    // ISO-TP default maxPayload. The old 12B buffer silently truncated
    // any longer typed service before confirm/transact.
    uint8_t buf[64]; uint8_t n = svcLen;
    for (uint8_t i = 0; i < svcLen && i < sizeof(buf); i++) buf[i] = svc[i];
    if (svc[0] == 0x14 && svcLen == 1) {
        buf[1] = 0xFF; buf[2] = 0xFF; buf[3] = 0xFF; n = 4;
    }
    if (!active) {
        SerialUSB.println(F("UDS mode is not active. Switch to 'uds' mode first."));
        dbg::println(F("[uds] sendRaw refused: mode not active"));
        return;
    }
    // Policy (2026-10-10, Marcus): raw 0x34/0x36/0x37 refused — flashing
    // goes only through the confirm+CRC download engine below
    // ('uds dl' / 'uds ul' / 'uds xferdone').
    if (buf[0] == 0x34 || buf[0] == 0x36 || buf[0] == 0x37) {
        SerialUSB.println(F("Refused: 0x34/0x36/0x37 need the download engine —"));
        SerialUSB.println(F("use 'uds dl <addrHex> <lenHex>', 'uds ul [last]', 'uds xferdone <crc>'."));
        dbg::print(F("[uds] refused raw svc 0x"));
        dbg::print((uint32_t)buf[0], HEX);
        dbg::println(F(" (policy: use dl/ul/xferdone)"));
        return;
    }
    // Phase 9: capability gate first (formalized authority).
    if (!capgate::require(grantFor(buf[0], buf + 1, (uint8_t)(n - 1)), "uds service")) return;
    // Arm-confirm stays as defense-in-depth for 0x11/0x14/0x2E.
    if ((buf[0] == 0x11 || buf[0] == 0x14 || buf[0] == 0x2E)) {
        if (!confirmGate(buf[0], buf + 1, (uint8_t)(n - 1))) return;
    }
    printTx(buf, n);
    TxResult t = transact(buf, n);
    printResponses(t, buf[0]);
    // Phase 9: registry-assisted output.
    if (t.nResp > 0) {
        const isotp::Response& r0 = t.r[0];
        if (buf[0] == 0x22 && r0.len >= 3 && r0.data[0] == 0x62) {
            // ReadDataByIdentifier positive: decode each DID.
            uint16_t did = (uint16_t)r0.data[1] * 256 + r0.data[2];
            const udsreg::DidEntry* de = udsreg::findDid(did);
            char dec[64];
            if (de != nullptr) {
                SerialUSB.print(F("  DID 0x"));
                SerialUSB.print(String(did, HEX));
                SerialUSB.print(F(" ")); SerialUSB.print(de->name);
                if (de->flags & udsreg::DID_SEC)
                    SerialUSB.print(F(" [may need 0x27]"));
                if (udsreg::decodeDid(did, r0.data + 3, (uint8_t)(r0.len - 3),
                                      dec, sizeof(dec))) {
                    SerialUSB.print(F(" = ")); SerialUSB.print(dec);
                }
                SerialUSB.println();
            }
        } else if (buf[0] == 0x31 && r0.len >= 4 && r0.data[0] == 0x71) {
            uint16_t rid = (uint16_t)r0.data[2] * 256 + r0.data[3];
            const udsreg::RidEntry* re = udsreg::findRid(rid);
            if (re != nullptr) {
                SerialUSB.print(F("  routine 0x"));
                SerialUSB.print(String(rid, HEX));
                SerialUSB.print(F(" ")); SerialUSB.println(re->name);
            }
        } else if (buf[0] == 0x27 && r0.len >= 2 && r0.data[0] == 0x67) {
            // Phase 9: track the unlocked security level (stub passthrough;
            // the user supplies the key, we only record success).
            // Tier A (M29): only an EVEN subfunction (sendKey positive)
            // evidences an unlock. An ODD subfunction is a seed response
            // (requestSeed) and must not set secLevel: the old code set
            // it on any 0x67, so `uds 27 01` falsely reported level 1
            // unlocked. mmTx() deliberately never updates secLevel
            // (console-only tracking; see mmTx below).
            if ((r0.data[1] % 2) == 0) {
                // vA28.0 (N30): store the LEVEL, not the echoed
                // subfunction. A sendKey subfunction is level*2
                // (0x02 = level 1, 0x04 = level 2), so the old store
                // reported level 2 after a level-1 unlock. Today
                // only the `uds sec` display reads secLevel, so the
                // impact is display-only — but any future gate
                // reading it would inherit the doubled value.
                // (Undecided, reported: mmTx still deliberately
                // never updates secLevel — see the comment below.)
                secLevel = (uint8_t)(r0.data[1] / 2);
                SerialUSB.print(F("  security level now 0x"));
                SerialUSB.println(String(secLevel, HEX));
                SerialUSB.println(F("  (tracked only — 0x27 remains a stub)"));
            } else {
                SerialUSB.println(F("  seed received, not unlocked"));
                SerialUSB.print(F("  (security level unchanged, still 0x"));
                SerialUSB.print(String(secLevel, HEX));
                SerialUSB.println(F(")"));
            }
        }
    }
}

void printHelp()
{
    SerialUSB.println(F("UDS console (config works any time; bus commands need 'uds' mode):"));
    SerialUSB.println(F("  uds bus 0|1 | uds baud <n> | uds tx <hex> | uds rx <hex> | uds func|phys"));
    SerialUSB.println(F("  uds tp on|off|<ms> | uds session | uds sec | uds discover"));
    SerialUSB.println(F("  uds <svcHex> [dataHex...]   e.g. uds 1003 | uds 22 F190 | uds 19 02 FF"));
    SerialUSB.println(F("  0x34/0x36/0x37 refused here — use uds dl/ul/xferdone (confirm+CRC engine)."));
    SerialUSB.println(F("  uds didinfo <didHex> | uds ridinfo <ridHex>   (registry lookup)"));
    SerialUSB.println(F("  uds dl <addrHex> <lenHex> [alfidHex]  (0x34, gated+confirm)"));
    SerialUSB.println(F("  uds ul <hex...> [last]  (0x36 blocks; `last` ends the stream)"));
    SerialUSB.println(F("  uds xferdone <fileCrc32Hex>  (CRC-verified 0x37 finalize)"));
    SerialUSB.println(F("  0x11/0x14/0x2E need repeat-to-confirm. 0x27 is a stub (no key algorithm)."));
    SerialUSB.println(F("  Writes need `cap grant` escalation (see docs/SAFETY_REVIEW.md)."));
}

// ---- Phase 9: shared download engine (0x34/0x36/0x37) via xfer ----
bool udsTransferData(void* ctx, uint8_t blockSeq,
                     const uint8_t* data, uint8_t len,
                     uint8_t* resp, uint8_t respCap, uint8_t& respLen)
{
    (void)ctx;
    uint8_t req[2 + xfer::CHUNK_MAX];
    req[0] = 0x36; req[1] = blockSeq;
    for (uint8_t i = 0; i < len; i++) req[2 + i] = data[i];
    TxResult t = transact(req, (uint8_t)(2 + len), 5000, true);
    respLen = 0;
    if (t.nResp == 0) return false;
    uint8_t n = (t.r[0].len <= respCap) ? (uint8_t)t.r[0].len : respCap;
    for (uint8_t i = 0; i < n; i++) resp[i] = t.r[0].data[i];
    respLen = n;
    return true;
}
bool udsTransferExit(void* ctx)
{
    (void)ctx;
    const uint8_t req[1] = { 0x37 };
    TxResult t = transact(req, 1, 1000, true);
    return t.nResp > 0 && t.r[0].len >= 1 && t.r[0].data[0] == 0x77;
}
void udsNote(void* ctx, const char* msg)
{
    (void)ctx;
    SerialUSB.print(F("[uds xfer] "));
    SerialUSB.println(msg);
    // D2: this is the single choke point for every shared-engine abort
    // reason (sequence error, CRC16 mismatch, 0x36 NRC/timeout, block
    // counter mismatch, 30 s watchdog, CRC32 mismatch, 0x37 failure).
    dbg::print(F("[uds xfer] "));
    dbg::println(msg);
}
xfer::Io udsXferIo()
{
    xfer::Io io;
    io.ctx = nullptr;
    io.transferData = udsTransferData;
    io.transferExit = udsTransferExit;
    io.note = udsNote;
    return io;
}

void udsDownload(uint32_t addr, uint32_t len, uint8_t alfid)
{
    // 0x34 RequestDownload: [0x34, dfi, alfid, addr..., size...]
    uint8_t aLen = (uint8_t)(alfid & 0x0F);
    uint8_t sLen = (uint8_t)((alfid >> 4) & 0x0F);
    if (aLen == 0 || aLen > 4 || sLen == 0 || sLen > 4) {
        SerialUSB.println(F("Bad alfid (nibbles must be 1..4)."));
        return;
    }
    uint8_t req[3 + 8];
    req[0] = 0x34; req[1] = 0x00; req[2] = alfid;
    for (uint8_t i = 0; i < aLen; i++)
        req[3 + i] = (uint8_t)((addr >> (8 * (aLen - 1 - i))) & 0xFF);
    for (uint8_t i = 0; i < sLen; i++)
        req[3 + aLen + i] = (uint8_t)((len >> (8 * (sLen - 1 - i))) & 0xFF);
    uint8_t reqLen = (uint8_t)(3 + aLen + sLen);
    if (!capgate::require(capgate::Grant::ALLOW_FLASH_PROGRAMMING, "uds 0x34 download"))
        return;
    // M1 fix (review): pass the request payload (minus the service byte)
    // directly — confirmGate clamps to its 12B capacity. The old cgData[9]
    // staging array could not hold the full payload (up to 10B).
    if (!confirmGate(0x34, req + 1, (uint8_t)(reqLen - 1))) return;
    printTx(req, reqLen);
    TxResult t = transact(req, reqLen);
    printResponses(t, 0x34);
    if (t.nResp == 0 || t.r[0].len < 1 || t.r[0].data[0] != 0x74) return;
    uint32_t maxBlock = 0;
    if (t.r[0].len >= 2) {
        uint8_t mbLen = (uint8_t)((t.r[0].data[1] >> 4) & 0x0F);
        for (uint8_t i = 0; i < mbLen && 2 + i < t.r[0].len; i++)
            maxBlock = (maxBlock << 8) | t.r[0].data[2 + i];
    }
    // F-03-01: the 0x34-declared length is now the engine's invariant.
    if (!xfer::open(dl, len, maxBlock, millis())) {
        SerialUSB.println(F("Download rejected: zero declared length."));
        return;
    }
    SerialUSB.print(F("Download open. ECU max block: "));
    SerialUSB.println(maxBlock ? String(maxBlock) : F("(unknown)"));
    SerialUSB.println(F("Send blocks with `uds ul <hex...> [last]`;"));
    SerialUSB.println(F("finish with `uds xferdone <fileCrc32Hex>` (CRC enforced in code)."));
}

// M3 fix (review): flags carries the end-of-stream marker (console `ul`
// ... last). xferdone now requires the file CRC32 and goes through
// xfer::finish(), which enforces the CRC32 compare + streamDone + 0x37
// IN CODE — not as a printed warning.
void udsUpload(const uint8_t* data, uint8_t len, uint8_t flags)
{
    if (!capgate::require(capgate::Grant::ALLOW_FLASH_PROGRAMMING, "uds 0x36 upload"))
        return;
    if (!dl.open || dl.streamDone) {
        SerialUSB.println(F("No open download (run `uds dl` first)."));
        return;
    }
    xfer::Io io = udsXferIo();
    uint16_t ack = 0;
    uint8_t rc = xfer::feedChunk(dl, io, dl.expectedSeq, flags,
                                 data, len, xfer::crc16(data, len), ack);
    if (rc != 0) SerialUSB.println(F("Block rejected (see above)."));
    else {
        SerialUSB.print(F("Block ")); SerialUSB.print(ack);
        SerialUSB.println(F(" accepted."));
    }
}

void printSession()
{
    SerialUSB.print(F("Session: 0x")); printHex2(session);
    SerialUSB.print(F("  bus: CAN")); SerialUSB.print(busSel);
    SerialUSB.print(F(" @ ")); SerialUSB.print(baud);
    SerialUSB.print(F("  addressing: "));
    if (funcMode) SerialUSB.print(F("functional 0x7DF"));
    else {
        SerialUSB.print(F("physical TX 0x")); SerialUSB.print(String(txId, HEX));
        SerialUSB.print(F(" RX 0x")); SerialUSB.print(String(rxId, HEX));
    }
    SerialUSB.print(F("  tester-present: "));
    SerialUSB.print(tpEnabled ? F("on") : F("off"));
    if (tpEnabled) { SerialUSB.print(F(" every ")); SerialUSB.print(tpIntervalMs); SerialUSB.print(F(" ms")); }
    SerialUSB.print(F("  bus: ")); SerialUSB.println(busUp ? F("up") : F("down (lazy)"));
}

} // namespace (anonymous)

const char* nrcText(uint8_t nrc)
{
    // ISO 14229-1 negative response codes (public standard values).
    switch (nrc) {
        case 0x10: return "generalReject";
        case 0x11: return "serviceNotSupported";
        case 0x12: return "subFunctionNotSupported";
        case 0x13: return "incorrectMessageLengthOrInvalidFormat";
        case 0x14: return "responseTooLong";  // vA34.0 (N19)
        case 0x21: return "busyRepeatRequest";
        case 0x22: return "conditionsNotCorrect";
        case 0x24: return "requestSequenceError";
        case 0x25: return "noResponseFromSubnetComponent";
        case 0x26: return "failurePreventsExecutionOfRequestedAction";
        case 0x31: return "requestOutOfRange";
        case 0x33: return "securityAccessDenied";
        case 0x35: return "invalidKey";
        case 0x36: return "exceedNumberOfAttempts";
        case 0x37: return "requiredTimeDelayNotExpired";
        case 0x70: return "uploadDownloadNotAccepted";
        case 0x71: return "transferDataSuspended";
        case 0x72: return "generalProgrammingFailure";
        case 0x73: return "wrongBlockSequenceCounter";
        case 0x78: return "requestCorrectlyReceived_ResponsePending";
        case 0x7E: return "subFunctionNotSupportedInActiveSession";
        case 0x7F: return "serviceNotSupportedInActiveSession";
        default:   return "unknown NRC";
    }
}

void begin()
{
    active = true;
    busUp = false;      // lazy: first command acquires (ownership rule)
    session = 0x01;
    secLevel = 0;       // Phase 9: security state never survives mode entry
    xfer::reset(dl);    // Phase 9: no transfer survives mode entry
    tpEnabled = false;
    armed = false;
    mmArmed = false;  // Tier B B3: staging never survives mode entry
    mmBinActive = false; sawF1 = false; sawF1At = 0;
    lastActivity = millis();
    SerialUSB.println(F("UDS mode: CAN ISO-TP only (11-bit). Bus acquired on first command."));
    dbg::print(F("[uds] enter (bus CAN"));
    dbg::print((uint32_t)busSel);
    dbg::print(F(" @ "));
    dbg::print(baud);
    dbg::print(F(", tx=0x"));
    dbg::print(txId, HEX);
    dbg::print(F(", rx=0x"));
    dbg::print(rxId, HEX);
    dbg::println(funcMode ? F(", func)") : F(", phys)"));
}

void loop()
{
    // mm-channel divert on the Bee link (same pattern as ELM).
    while (Serial.available() > 0) {
        uint8_t c = (uint8_t)Serial.read();
        if (mmBinActive) {
            if (mm::feedByte(c)) mmBinActive = false;
            continue;
        }
        sawF1Expire();  // vA27.0 (C02)
        if (sawF1) {
            sawF1 = false;
            if (c == mm::CMD_MULTIMODE) { mm::reset(); mmBinActive = true; continue; }
            if (c == mm::SYNC) { sawF1 = true; sawF1At = millis(); continue; }
        } else if (c == mm::SYNC) {
            sawF1 = true; sawF1At = millis();
            continue;
        }
        // Non-control bytes in UDS mode are ignored (no AT stream here).
    }
    if (!active) return;
    uint32_t now = millis();
    // Tester-present keepalive.
    if (tpEnabled && busUp && (uint32_t)(now - lastTp) >= tpIntervalMs) {
        // vA10.0 (A2-3): 0x80 = suppressPosRspMsgIndicationBit (ISO 14229-1).
        // The old 0x00 subfunction asked the ECU to reply to EVERY keepalive.
        const uint8_t tp[2] = { 0x3E, 0x80 };
        // Tier A (M28): do not size this suppressed keepalive by P2.
        transact(tp, 2, 500, true, false);
        lastTp = now;
    }
    // Session timeout (ISO 14229 S3_server) — vA35.0 (vA27 Tier A N13
    // port, comment fix only): the timeout fires regardless of
    // tester-present traffic, because transact() advances
    // lastActivity only on a response and suppressed tester-present
    // yields none by design. Do NOT simply gate this on tpEnabled
    // (that reintroduces the dead-ECU-looks-alive bug); plumbing
    // tester-present transmit success into lastActivity, or a
    // written fail-safe acceptance, stays a separate decision.
    if (session != 0x01 && (uint32_t)(now - lastActivity) >= SESSION_TIMEOUT_MS) {
        session = 0x01;
        secLevel = 0;  // Phase 9: security state dies with the session
        SerialUSB.println(F("[uds] session timed out -> default (0x01)"));
        dbg::println(F("[uds] session timed out -> default (0x01)"));
        lastActivity = now;
    }
    // Phase 9: shared download-engine watchdog (stalled 0x36 stream).
    if (dl.open) {
        xfer::Io io = udsXferIo();
        if (xfer::watchdog(dl, io, now)) {
            SerialUSB.println(F("[uds] download watchdog fired (see above)."));
            dbg::println(F("[uds] download watchdog fired (see above)."));
        }
    }
}

void exit()
{
    if (dl.open) {
        xfer::Io io = udsXferIo();
        xfer::abort(dl, io, "mode exit during transfer");
    }
    busRelease();   // idempotent; manager's quiesceBuses() follows
    active = false;
    armed = false;
    mmArmed = false;  // Tier B B3: staging never survives mode exit
    secLevel = 0;
    // Tier A (N1): reset runtime state in exit, matching begin(), so
    // mmStatus between exit and the next entry does not report a stale
    // session or a tester-present that is no longer running. Bus/baud/
    // addressing config is staged and intentionally survives (see the
    // config block at the top of this file); it is not runtime state.
    session = 0x01;
    tpEnabled = false;
    dbg::println(F("[uds] exit"));
}

void console(char* line)
{
    // line: text after "uds" (may be empty/"uds").
    while (*line == ' ') line++;
    if (*line == '\0') { printHelp(); return; }

    char* save = nullptr;
    char* tok = strtok_r(line, " \t", &save);
    if (!tok) { printHelp(); return; }

    if (strcasecmp(tok, "bus") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        if (a && (a[0] == '0' || a[0] == '1') && a[1] == '\0') {
            uint8_t nb = (uint8_t)(a[0] - '0');
            if (nb != busSel) { busSel = nb; busRelease(); }  // re-acquire lazily
            SerialUSB.print(F("UDS bus: CAN")); SerialUSB.println(busSel);
        } else SerialUSB.println(F("usage: uds bus 0|1"));
        return;
    }
    if (strcasecmp(tok, "baud") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        uint32_t b = a ? (uint32_t)strtoul(a, nullptr, 10) : 0;
        if (validBaud(b)) {
            if (b != baud) { baud = b; busRelease(); }
            SerialUSB.print(F("UDS baud: ")); SerialUSB.println(baud);
        } else SerialUSB.println(F("usage: uds baud <100000|125000|250000|500000|800000|1000000>"));
        return;
    }
    if (strcasecmp(tok, "tx") == 0 || strcasecmp(tok, "rx") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        uint32_t v = 0;
        if (a && hexU32(a, v) && v <= 0x7FF) {
            if (tok[0] == 't' || tok[0] == 'T') txId = v; else rxId = v;
            SerialUSB.print(tok); SerialUSB.print(F(" ID: 0x"));
            SerialUSB.println(String(v, HEX));
        } else SerialUSB.println(F("usage: uds tx|rx <hex, 11-bit>"));
        return;
    }
    if (strcasecmp(tok, "func") == 0) {
        funcMode = true; SerialUSB.println(F("Functional addressing (0x7DF)."));
        return;
    }
    if (strcasecmp(tok, "phys") == 0) {
        funcMode = false; SerialUSB.println(F("Physical addressing."));
        return;
    }
    if (strcasecmp(tok, "tp") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        if (a && strcasecmp(a, "off") == 0) {
            tpEnabled = false; SerialUSB.println(F("Tester-present off."));
        } else if (a && strcasecmp(a, "on") == 0) {
            tpEnabled = true; lastTp = 0; SerialUSB.println(F("Tester-present on."));
        } else if (a) {
            uint32_t ms = (uint32_t)strtoul(a, nullptr, 10);
            // Tier A (M30): TP must stay below the 5000 ms S3 session
            // timeout, or the local session resets between keepalives
            // even while TP is on. 4000 ms leaves margin on both sides
            // (the ECU's own S3, and our 5000 ms check).
            if (ms >= 100 && ms <= 4000) {
                tpIntervalMs = (uint16_t)ms; tpEnabled = true; lastTp = 0;
                SerialUSB.print(F("Tester-present every "));
                SerialUSB.print(ms); SerialUSB.println(F(" ms."));
            } else SerialUSB.println(F("usage: uds tp on|off|<100..4000 ms>"));
        } else SerialUSB.println(F("usage: uds tp on|off|<ms>"));
        return;
    }
    if (strcasecmp(tok, "session") == 0) { printSession(); return; }
    if (strcasecmp(tok, "sec") == 0) {
        SerialUSB.print(F("Security level: 0x"));
        SerialUSB.println(String(secLevel, HEX));
        SerialUSB.println(F("(tracked only — 0x27 remains a stub, no key algorithm)"));
        return;
    }
    if (strcasecmp(tok, "didinfo") == 0 || strcasecmp(tok, "ridinfo") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        uint32_t v = 0;
        bool isDid = (tok[0] == 'd' || tok[0] == 'D');
        if (!a || !hexU32(a, v) || v > 0xFFFF) {
            SerialUSB.println(isDid ? F("usage: uds didinfo <didHex>") : F("usage: uds ridinfo <ridHex>"));
            return;
        }
        if (isDid) {
            const udsreg::DidEntry* de = udsreg::findDid((uint16_t)v);
            if (de == nullptr) { SerialUSB.println(F("Unknown DID.")); return; }
            SerialUSB.print(de->name);
            if (de->flags & udsreg::DID_SEC) SerialUSB.print(F(" [may need 0x27]"));
            SerialUSB.println();
        } else {
            const udsreg::RidEntry* re = udsreg::findRid((uint16_t)v);
            if (re == nullptr) { SerialUSB.println(F("Unknown RID.")); return; }
            SerialUSB.println(re->name);
        }
        return;
    }
    if (strcasecmp(tok, "dl") == 0) {
        char* aA = strtok_r(nullptr, " \t", &save);
        char* aL = strtok_r(nullptr, " \t", &save);
        char* aF = strtok_r(nullptr, " \t", &save);
        uint32_t addr = 0, len = 0; uint8_t alfid = 0x44, f = 0;
        if (!active) { SerialUSB.println(F("UDS mode is not active.")); dbg::println(F("[uds] dl refused: mode not active")); return; }
        if (!aA || !hexU32(aA, addr) || !aL || !hexU32(aL, len) || len == 0 ||
            (aF && !hexByte(aF, f))) {
            SerialUSB.println(F("usage: uds dl <addrHex> <lenHex> [alfidHex]"));
            return;
        }
        if (aF) alfid = f;
        udsDownload(addr, len, alfid);
        return;
    }
    if (strcasecmp(tok, "ul") == 0) {
        // M3 fix (review): `last` marks the final block (end-of-stream).
        if (!active) { SerialUSB.println(F("UDS mode is not active.")); dbg::println(F("[uds] ul refused: mode not active")); return; }
        uint8_t data[xfer::CHUNK_MAX]; uint8_t n = 0; uint8_t b = 0;
        uint8_t flags = 0;
        for (char* a = strtok_r(nullptr, " \t", &save);
             a && n < sizeof(data);
             a = strtok_r(nullptr, " \t", &save)) {
            if (strcasecmp(a, "last") == 0) { flags |= 0x01; continue; }
            if (!hexByte(a, b)) { SerialUSB.println(F("Bad hex byte.")); return; }
            data[n++] = b;
        }
        // vA28.0 (N34): the loop stops at CHUNK_MAX (41) bytes, so
        // an over-long chunk used to be silently truncated and sent
        // (per-chunk CRC16 still passes; the failure only surfaces
        // at finalize as an end-to-end CRC32 / declared-length
        // error). Drain what is left: any further DATA token means
        // over-long — refuse with nothing sent. A trailing "last"
        // alone is not truncation (it consumes no data slot), so it
        // is still honored — otherwise an exact-length final chunk
        // could never be marked last.
        for (char* a = strtok_r(nullptr, " \t", &save); a != nullptr;
             a = strtok_r(nullptr, " \t", &save)) {
            if (strcasecmp(a, "last") == 0) { flags |= 0x01; continue; }
            SerialUSB.println(F("chunk too long (max 41 bytes), nothing sent."));
            return;
        }
        if (n == 0) { SerialUSB.println(F("usage: uds ul <hex...> [last]")); return; }
        udsUpload(data, n, flags);
        return;
    }
    if (strcasecmp(tok, "xferdone") == 0) {
        // M3 fix (review): the file CRC32 is REQUIRED and enforced in
        // code via xfer::finish() (CRC compare + streamDone + 0x37).
        // A printed warning is documentation, not an interlock.
        if (!active) { SerialUSB.println(F("UDS mode is not active.")); dbg::println(F("[uds] xferdone refused: mode not active")); return; }
        if (!capgate::require(capgate::Grant::ALLOW_FLASH_PROGRAMMING, "uds xferdone"))
            return;
        char* aC = strtok_r(nullptr, " \t", &save);
        uint32_t fileCrc = 0;
        if (!aC || !hexU32(aC, fileCrc)) {
            SerialUSB.println(F("usage: uds xferdone <fileCrc32Hex>"));
            return;
        }
        xfer::Io io = udsXferIo();
        if (xfer::finish(dl, io, fileCrc)) {
            SerialUSB.println(F("Transfer exited (0x37 positive, CRC verified)."));
            dbg::println(F("[uds] transfer finalized (0x37 positive, CRC verified)"));
        } else
            SerialUSB.println(F("Finalize FAILED (see above) — transfer aborted."));
        return;
    }
    if (strcasecmp(tok, "discover") == 0) {
        if (!active) { SerialUSB.println(F("UDS mode is not active.")); dbg::println(F("[uds] discover refused: mode not active")); return; }
        // vA28.0 (N28, ABORT — the draft-preferred option, symmetric
        // with mmDiscover): a console discovery scan must not run
        // silently inside an open flash transfer. The old code
        // released the bus and scanned while dl stayed open, so
        // scan traffic went out mid-transfer and a scan longer than
        // the 30 s xfer watchdog left the transfer to be aborted by
        // the next loop() instead of by this explicit decision.
        // Reversible to REFUSE (report a message, run no scan) if
        // Marcus prefers refusing over aborting.
        if (dl.open) {
            xfer::Io io = udsXferIo();
            xfer::abort(dl, io, "discovery requested during transfer");
        }
        busRelease();
        discover::Result r;
        SerialUSB.println(F("Discovering (CAN)..."));
        if (discover::run(busSel, r)) discover::print(r);
        else SerialUSB.println(F("No ECU answered."));
        return;
    }

    // Otherwise: raw service request. First token = service byte.
    // Corrected M37 (2026-10-30): the console buffer is 64B, not 12B.
    // Rejecting at 12B broke legitimate multi-frame WriteDID commands
    // (the sim FC tests use 23-byte payloads) — the real defect was
    // silent truncation, so the fix is to execute the full typed
    // command (confirmed in full by confirmGate) and reject only above
    // the ISO-TP default maxPayload of 64B, rather than truncating.
    // Note: the mm path (mmTx) keeps its own 12B wire-format limit and
    // already rejects longer services with ST_BAD_ARG — that limit is
    // honest, not silent, and is unchanged here.
    uint8_t svc[64]; uint8_t svcLen = 0;
    uint8_t b = 0;
    if (!hexByte(tok, b)) { printHelp(); return; }
    svc[svcLen++] = b;
    for (char* a = strtok_r(nullptr, " \t", &save);
         a;
         a = strtok_r(nullptr, " \t", &save)) {
        if (!hexByte(a, b)) {
            SerialUSB.println(F("Bad hex byte."));
            return;
        }
        if (svcLen >= sizeof(svc)) {
            SerialUSB.println(F("service too long (max 64)"));
            return;
        }
        svc[svcLen++] = b;
    }
    if (svc[0] == 0x27) {
        SerialUSB.println(F("NOTE: 0x27 SecurityAccess is a stub — the seed is"));
        SerialUSB.println(F("passed through and printed, but NO key algorithm is"));
        SerialUSB.println(F("implemented (OEM algorithms are proprietary)."));
    }
    sendRaw(svc, svcLen);
}

// Tier A (M29, documentation choice): mmTx() deliberately never
// updates secLevel. Security-level tracking is console-only (see the
// parity rule in sendRaw: even 0x67 subfunction = sendKey positive,
// odd = seed, not an unlock). Mirroring the console rule into mmTx
// would add a second, GUI-visible security-state writer; the smaller,
// safer change is to state the divergence here so a future gate that
// consults secLevel knows the mm path leaves it stale at 0.
uint8_t mmTx(const uint8_t* svc, uint8_t svcLen,
             uint8_t* resp, uint8_t respCap,
             uint8_t* respLen, uint8_t* nResp)
{
    *nResp = 0; *respLen = 0;
    if (!active) {
        dbg::println(F("[uds] mmTx refused: mode not active"));
        return mm::ST_ERR;   // UDS_TX is only valid in UDS mode
    }
    if (svcLen == 0 || svcLen > 12) return mm::ST_BAD_ARG;
    // Policy (2026-10-10, Marcus): raw 0x34/0x36/0x37 refused on the mm
    // path too — the web GUI's raw send must not bypass the confirm+CRC
    // download engine ('uds dl' / 'uds ul' / 'uds xferdone' on console).
    if (svc[0] == 0x34 || svc[0] == 0x36 || svc[0] == 0x37) {
        dbg::print(F("[uds] refused raw svc 0x"));
        dbg::print((uint32_t)svc[0], HEX);
        dbg::println(F(" (policy, mm path)"));
        return mm::ST_ERR;
    }
    // Phase 9: the capability gate applies to the mm path too — a 0x2E
    // from the web GUI must not behave like a read. The gate precedes
    // the confirm stage: a missing grant refuses before staging.
    if (!capgate::require(grantFor(svc[0], svc + 1, (uint8_t)(svcLen - 1)),
                          "uds mm service"))
        return mm::ST_ERR;
    // Tier B B3: destructive services need the identical repeat on
    // the mm path too (the web checkbox is the first factor; this
    // stage is the second). 0x10/0x3E session/tester-present flows
    // are NOT in this set and are never confirm-gated. 0x31
    // startRoutine is cap-gated only here (not in the brief's mm
    // confirm list) — see the report's residual note.
    if (svc[0] == 0x11 || svc[0] == 0x14 || svc[0] == 0x28 ||
        svc[0] == 0x85 || svc[0] == 0x86 || svc[0] == 0x2E ||
        svc[0] == 0x2F) {
        if (!mmConfirmGate(svc[0], svc + 1, (uint8_t)(svcLen - 1)))
            return mm::ST_STAGED;  // staged, NO bus TX
    }
    TxResult t = transact(svc, svcLen);
    *nResp = t.nResp;
    if (t.nResp > 0) {
        // F-03-03: clamp to the caller's capacity — t.r[0].len follows the
        // configurable ISO-TP maxPayload (up to 255, Tier A N22) and can
        // exceed resp.
        uint8_t n = t.r[0].len;
        if (n > respCap) n = respCap;
        for (uint8_t i = 0; i < n; i++) resp[i] = t.r[0].data[i];
        *respLen = n;
    }
    return mm::ST_OK;
}

uint8_t mmCfg(uint8_t bus, uint32_t baudIn, uint32_t txIdIn, uint32_t rxIdIn,
              uint8_t func, uint16_t tpMs)
{
    // Tier A (M30): same TP clamp as the console path (100..4000 ms,
    // 0 = off). Validate before assigning anything, so a bad tpMs
    // cannot partially apply a bus/baud change.
    if (bus > 1 || !validBaud(baudIn) || txIdIn > 0x7FF || rxIdIn > 0x7FF ||
        (tpMs != 0 && (tpMs < 100 || tpMs > 4000)))
        return mm::ST_BAD_ARG;
    bool busChanged = (bus != busSel) || (baudIn != baud);
    busSel = bus; baud = baudIn; txId = txIdIn; rxId = rxIdIn;
    funcMode = (func != 0);
    if (tpMs == 0) tpEnabled = false;
    else { tpEnabled = true; tpIntervalMs = tpMs; lastTp = 0; }
    if (busChanged) busRelease();  // re-acquire lazily with new settings
    return mm::ST_OK;
}

void mmStatus(uint8_t& sSession, uint8_t& sBus, uint32_t& sBaud,
              uint32_t& sTxId, uint32_t& sRxId, uint8_t& sFunc, uint8_t& sTpOn)
{
    sSession = session; sBus = busSel; sBaud = baud;
    sTxId = txId; sRxId = rxId;
    sFunc = funcMode ? 1 : 0; sTpOn = tpEnabled ? 1 : 0;
}

// Phase 9: mm-channel discovery (releases our bus first, like the console).
uint8_t mmDiscover(uint8_t bus)
{
    if (bus > 1) return mm::ST_BAD_ARG;
    if (!active) return mm::ST_ERR;  // only valid in UDS mode
    if (dl.open) {
        xfer::Io io = udsXferIo();
        xfer::abort(dl, io, "discovery requested during transfer");
    }
    busRelease();
    discover::Result r;
    busSel = bus;
    return discover::run(bus, r) ? mm::ST_OK : mm::ST_ERR;
}

} // namespace uds
