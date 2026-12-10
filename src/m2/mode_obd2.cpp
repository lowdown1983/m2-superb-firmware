// M2 multi-mode firmware — OBD2 poller implementation (Phase 3).
// See mode_obd2.h for the contract. PID formulas: SAE J1979 (public).
// DTC text: SAE J2012 (public). Behavior without a bench: INFERRED.

#include "mode_obd2.h"
#include "mode_manager.h"  // modes::canBegin0/1, canEnd0/1
#include "mm_channel.h"
#include "isotp.h"
#include "txsched.h"  // Phase 6: the scheduler IS the poll engine
#include "pidreg.h"   // Phase 9: data-driven PID registry
#include "capgate.h"  // Phase 9: capability gates
#include "discover.h" // Phase 9: vehicle discovery engine
#include "debug.h"    // D4: diagnostic events -> SD log
#include "busstat.h"  // vA22.1 (logging only): periodic busstat summary in sweep()
#ifndef SIM_M2
#include <watchdog.h>
#endif
#include <due_can.h>

namespace obd2 {

namespace {

// ---- config (staged) ----
uint8_t busSel = 0;
uint32_t baud = 500000;
uint16_t intervalMs = 1000;
// Phase 9: the poll list is (service, PID) pairs. Service 01 default.
uint8_t pids[16] = { 0x0C, 0x0D, 0x05, 0x0F, 0x11, 0x42 };  // RPM, speed, ECT, IAT, TPS, volts
uint8_t pidsvc[16] = { 0x01, 0x01, 0x01, 0x01, 0x01, 0x01 };
uint8_t nPids = 6;

// vA21.0 (E3): OBD2 mode uses the corrected 15765-4 profile
// explicitly (N_As 25 / N_Bs 75 / N_Cr 150 ms) at every requestMulti
// call site below. The global default is NOT mutated, so UDS/PROG
// callers that pass nullptr keep the 15765-2 profile. The timeoutMs
// arguments at each call site (application timeouts) are unchanged.
const isotp::Config kObdTp = isotp::profileIso15765_4();

// ---- runtime ----
bool active = false;
bool running = false;
bool busUp = false;
bool protoLocked = false;
uint32_t detectBaud = 500000;
uint32_t lastDetectAt = 0;
constexpr uint32_t DETECT_RETRY_MS = 5000;  // INFERRED

// Phase 6: the TX scheduler is the poll engine. The sweep is registered as
// a callback-only slot (no CAN frame sent by the scheduler itself — the
// callback does the request/response sweep via isotp, exactly as before).
uint8_t sweepSlot = 0xFF;  // 0xFF = no slot

// mm-channel divert state (same pattern as ELM/UDS).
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

bool validBaud(uint32_t b)
{
    return b == 100000 || b == 125000 || b == 250000 || b == 500000 ||
           b == 800000 || b == 1000000;
}

void busRelease()
{
    if (!busUp) return;
    if (busSel == 0) modes::canEnd0(); else modes::canEnd1();
    busUp = false;
    protoLocked = false;
}

bool busAcquire(uint32_t b)
{
    // vA31.0 (vA27 Tier A M10 port): honour the CAN-begin result.
    // The old code discarded it, programmed filters, set busUp=true
    // and returned true unconditionally, so a controller that never
    // started was reported as up and later requests failed as
    // generic timeouts instead of init failures.
    bool ok = (busSel == 0) ? modes::canBegin0(b) : modes::canBegin1(b);
    if (!ok) {
        busUp = false;
        dbg::print(F("[obd2] bus acquire FAILED CAN"));
        dbg::print((uint32_t)busSel);
        dbg::print(F(" @ "));
        dbg::println(b);
        return false;
    }
    CANRaw* bp = (busSel == 0) ? &Can0 : &Can1;
    for (int m = 0; m < 7; m++) bp->setRXFilter(m, 0, 0, (m < 3));
    busUp = true;
    dbg::print(F("[obd2] bus acquire CAN"));
    dbg::print((uint32_t)busSel);
    dbg::print(F(" @ "));
    dbg::println(b);
    return true;
}

isotp::Endpoint endpoint()
{
    isotp::Endpoint ep;
    ep.bus = (busSel == 0) ? &Can0 : &Can1;
    ep.extended = false;
    ep.txId = 0x7DF;     // functional request (SAE J1979)
    ep.rxAnyId = 0;      // any responder (0x7E8..)
    return ep;
}

// Phase 9: the decodePid() switch is GONE — decoding is data-driven via
// the pidreg registry (SAE J1979 formulas). fmtU/fmt1 removed with it.

void printHex2S(uint8_t b)  // to Serial (Bee link)
{
    const char* H = "0123456789ABCDEF";
    Serial.write((uint8_t)H[(b >> 4) & 0xF]);
    Serial.write((uint8_t)H[b & 0xF]);
}

// Emit one CSV line on the Bee link: ts_ms,<svcHex>,<pidHex>,<value>
void csvLine(uint8_t svc, uint8_t pid, const char* value)
{
    Serial.print(millis());
    Serial.print(F(","));
    printHex2S(svc);
    Serial.print(F(","));
    printHex2S(pid);
    Serial.print(F(","));
    Serial.println(value);
}

// vA22.1 (logging only): two-digit hex for SD log lines. dbg::print()
// with HEX does not zero-pad, so a bare print would turn 01 0C into
// "1 C" and make the SD log unparseable against the CRD.
void dbgHex2(uint8_t v)
{
    if (v < 0x10) dbg::print(F("0"));
    dbg::print((uint32_t)v, HEX);
}

// Poll one (service, PID); returns true if an ECU answered.
// Logging only (vA22.1): every outcome is mirrored to the SD log via
// dbg:: (which is always-on for SD, independent of the USB debug flag).
// Return value, CSV output, timeout, and request bytes are unchanged:
// NO DATA still returns false immediately on timeout, and a mismatched
// first response still returns false — it is now logged as MISMATCH
// with the got SID/PID and sender, instead of silently vanishing.
// That is the exact evidence the vA21.0 field run lacked: a late 0100
// response landing during the next PID's wait shows up here as a
// MISMATCH line, not as an unexplained fast NO DATA.
bool pollPid(uint8_t svc, uint8_t pid)
{
    // Tier B (B4, M21): abort cleanly if the mode was exited mid-sweep.
    // pollPid is only called from sweep() (verified), so the running
    // guard cannot break single-shot polls — those use requestMulti
    // directly. The mode manager's extended inModeLoop window already
    // defers switches out of a sweep; this is the second layer for any
    // other exit path (poller stop via mm reconfig, bus release).
    if (!active || !running || !busUp) return false;
    uint8_t req[2] = { svc, pid };
    isotp::Response r;
    uint32_t t0 = millis();
    uint8_t n = isotp::requestMulti(endpoint(), req, 2, &r, 1, 1000, 0, &kObdTp);
    uint32_t elapsed = millis() - t0;
    dbg::print(F("[obd2] poll "));
    dbgHex2(svc);
    dbg::print(F(" "));
    dbgHex2(pid);
    if (n == 0) {
        dbg::print(F(" NO DATA ("));
        dbg::print(elapsed);
        dbg::println(F(" ms)"));
        return false;
    }
    // Expect (0x40+svc) pid ...; tolerate extra bytes.
    if (r.len < 2 || r.data[0] != (uint8_t)(0x40 + svc) || r.data[1] != pid) {
        dbg::print(F(" MISMATCH got "));
        if (r.len >= 2) { dbgHex2(r.data[0]); dbg::print(F(" ")); dbgHex2(r.data[1]); }
        else dbg::print(F("short"));
        dbg::print(F(" from "));
        dbg::print(r.senderId, HEX);
        dbg::print(F(" ("));
        dbg::print(elapsed);
        dbg::println(F(" ms)"));
        return false;
    }
    char val[48];
    // Phase 9: data-driven decode via the PID registry (replaces the
    // decodePid() switch). Unknown (svc,pid) -> raw hex fallback.
    const pidreg::PidEntry* e = pidreg::find(svc, pid);
    if (e == nullptr || !pidreg::decode(e, r.data + 2, (uint8_t)(r.len - 2),
                                        val, sizeof(val))) {
        size_t p = 0;
        for (uint8_t i = 2; i < r.len && p + 2 < sizeof(val); i++) {
            static const char* H = "0123456789ABCDEF";
            val[p++] = H[(r.data[i] >> 4) & 0xF];
            val[p++] = H[r.data[i] & 0xF];
        }
        val[p] = '\0';
    }
    csvLine(svc, pid, val);
    dbg::print(F("[obd2] poll "));
    dbgHex2(svc);
    dbg::print(F(" "));
    dbgHex2(pid);
    dbg::print(F(" -> "));
    dbg::print(r.senderId, HEX);
    dbg::print(F(" "));
    dbg::print(val);
    dbg::print(F(" ("));
    dbg::print(elapsed);
    dbg::println(F(" ms)"));
    return true;
}

// Advance detectBaud through the staged -> 500k -> 250k -> staged
// cycle (Tier A N3). Shared by the probe-failure and the
// begin-failure paths: both must move on, or a baud that can never
// begin (e.g. a wrong staged baud, if WAKEUP needs bus sync —
// UNVERIFIED, see M14) would be retried forever and auto-detect
// could never reach the correct baud.
void advanceDetectBaud()
{
    if (detectBaud == baud) detectBaud = (baud == 500000) ? 250000 : 500000;
    else if (detectBaud == 500000) detectBaud = 250000;
    else if (detectBaud == 250000)
        detectBaud = (baud != 500000 && baud != 250000) ? baud : 500000;
    else detectBaud = baud;
}

bool detectOnce()
{
    // Tier A (N3): try the staged baud first, then fall back to
    // 500k/250k, cycling staged -> 500k -> 250k -> staged (so a
    // transient miss on a non-standard staged baud is retried on the
    // next 5 s detect pass, not abandoned until poller restart).
    // The staged baud is `baud`; detectBaud is seeded from it in
    // startPoller()/begin().
    busRelease();
    // vA31.0 review fix F1 (M10): on a begin failure, advance before
    // returning — returning without advancing would retry the same
    // un-beginnable baud every 5 s forever.
    if (!busAcquire(detectBaud)) {
        dbg::print(F("[obd2] detect: begin failed at "));
        dbg::print(detectBaud);
        dbg::print(F(", trying "));
        advanceDetectBaud();
        dbg::println(detectBaud);
        return false;
    }
    uint8_t req[2] = { 0x01, 0x00 };
    isotp::Response r;
    uint8_t n = isotp::requestMulti(endpoint(), req, 2, &r, 1, 800, 0, &kObdTp);
    if (n > 0 && r.len >= 2 && r.data[0] == 0x41 && r.data[1] == 0x00) {
        protoLocked = true;
        return true;
    }
    dbg::print(F("[obd2] detect: no 0100 response at "));
    dbg::print(detectBaud);
    dbg::print(F(", trying "));
    advanceDetectBaud();
    dbg::println(detectBaud);
    return false;
}

bool sweepWasResponding = false;  // D4: transition-only sweep logging
uint32_t lastBusstatAt = 0;  // vA22.1 (logging only): last busstat summary

// vA22.1 (logging only): one bus's counters on one dbg line fragment.
// Cumulative totals, never reset here — resetting would change what
// other consumers (mm status, ELM) report, and a summary must not
// mutate the thing it measures. Deltas are for offline analysis.
// NOTE (N26): ovf below is software reassembly overflow only
// (ISO-TP N_Cr/oversize/slot-full/SN-error, K-line queue overflow) —
// ovf=0 does NOT prove zero native CAN mailbox/ring loss.
void dbgBusstat(busstat::Bus b)
{
    const busstat::Stats& s = busstat::get(b);
    dbg::print(F(" tx=")); dbg::print(s.txFrames);
    dbg::print(F(" rx=")); dbg::print(s.rxFrames);
    dbg::print(F(" ovf=")); dbg::print(s.rxOverflow);
    dbg::print(F(" txfail=")); dbg::print(s.txFail);
    dbg::print(F(" dropped=")); dbg::print(s.dropped);
    dbg::print(F(" busoff=")); dbg::print(s.busOff);
}

void sweep()
{
    // Tier B (B4, M21): do not sweep at all unless the poller is
    // running on a live bus. The per-PID re-check below is the point:
    // the divert pump between PIDs can dispatch an mm reconfig that
    // stops the poller, and the next PID must not transmit on a bus
    // the mode no longer owns.
    if (!active || !running || !busUp) return;
    bool anyResp = false;
    for (uint8_t i = 0; i < nPids; i++) {
        if (!active || !running || !busUp) break;
        if (pollPid(pidsvc[i], pids[i])) anyResp = true;
#ifndef SIM_M2
        // vA30.0 watchdog fix F5: pollPid() is bounded by its
        // 1,000 ms deadline, so a completed PID is progress, but a
        // 16-PID sweep on a silent bus is ~16 s plus overhead and
        // would false-reset without this kick. A hang inside one
        // pollPid() never reaches it.
        watchdogReset();
#endif
        // Keep the mm divert alive between requests (blocking TX otherwise
        // starves the control channel).
        while (Serial.available() > 0) {
            uint8_t c = (uint8_t)Serial.read();
            if (mmBinActive) { if (mm::feedByte(c)) mmBinActive = false; continue; }
            sawF1Expire();  // vA27.0 (C02)
            if (sawF1) {
                sawF1 = false;
                if (c == mm::CMD_MULTIMODE) { mm::reset(); mmBinActive = true; continue; }
                if (c == mm::SYNC) { sawF1 = true; sawF1At = millis(); continue; }
            } else if (c == mm::SYNC) { sawF1 = true; sawF1At = millis(); continue; }
        }
    }
    if (anyResp && !sweepWasResponding)
        dbg::println(F("[obd2] sweep: responses resumed"));
    if (!anyResp && sweepWasResponding)
        dbg::println(F("[obd2] sweep: no responses (was responding)"));
    sweepWasResponding = anyResp;
    // vA22.1 (logging only): periodic busstat summary, first sweep after each poller start
    // plus every 60 s after (lastBusstatAt reset in startPoller()). The vA21.0 field run had no busstat summary at
    // all, so "no overflow lines" could not be read as "overflow = 0".
    // This line makes that claim checkable. It reads counters only;
    // it does not reset, filter, or gate any bus traffic. Scoped to
    // OBD2 sweeps by design — ELM mode still has no periodic summary,
    // which is a deliberate follow-on, not part of this change.
    uint32_t now = millis();
    if (lastBusstatAt == 0 || now - lastBusstatAt >= 60000) {
        lastBusstatAt = now;
        dbg::print(F("[obd2] busstat"));
        dbg::print(F(" CAN0"));
        dbgBusstat(busstat::Bus::CAN_BUS0);
        dbg::print(F(" CAN1"));
        dbgBusstat(busstat::Bus::CAN_BUS1);
        dbg::println(F(""));
    }
}

// Phase 6: the scheduler is the poll engine. sweepTick matches the
// txsched::Slot::onFire signature; the slot itself is callback-only
// (txEn=false) — the callback does the request/response sweep via isotp,
// exactly as the old interval timer did.
void sweepTick(uint8_t) { sweep(); }

void slotRemove()
{
    if (sweepSlot != 0xFF) { txsched::remove(sweepSlot); sweepSlot = 0xFF; }
}

// vA28.0 (M31): returns false when the scheduler table is full
// (txsched::add returns 0xFF) — the old void version stored 0xFF
// unchecked and startPoller set running = true anyway, leaving a
// poller that reported running and never swept.
bool slotArm()
{
    slotRemove();
    txsched::Slot s;
    s.txEn = false;          // callback-only: the poll-engine tick
    s.bus = 0;               // unused for callback-only slots
    s.periodMs = intervalMs;
    s.offsetMs = 0;          // sweep immediately (like the old lastSweepAt=0)
    s.count = -1;            // infinite
    s.onFire = sweepTick;
    sweepSlot = txsched::add(s);
    return sweepSlot != 0xFF;
}

void startPoller()
{
    slotRemove();
    // vA28.0 (M31): a full scheduler table means the poller did NOT
    // start — report it explicitly instead of a running-but-dead
    // poller. running stays false, so mmStatus/mmCtl and
    // printStatus all surface running=0/stopped with no further
    // change. (Deliberately NOT freeing suspended foreign slots:
    // slot ownership belongs to the slot's owner.)
    if (!slotArm()) {
        running = false;
        SerialUSB.println(F("poll: scheduler full, poller not started"));
        dbg::println(F("[obd2] poll: scheduler full, poller not started"));
        return;
    }
    // Tier A (N3): seed detection from the staged baud, not 500k.
    running = true; protoLocked = false; detectBaud = baud; lastDetectAt = 0;
    lastBusstatAt = 0;  // vA22.1 (review F3): busstat summary prints on the
    // first sweep after each poller start, not only after boot.
    dbg::print(F("[obd2] poller started: interval "));
    dbg::print((uint32_t)intervalMs);
    dbg::print(F(" ms, "));
    dbg::print((uint32_t)nPids);
    dbg::print(F(" PIDs, CAN"));
    dbg::print((uint32_t)busSel);
    dbg::print(F(" @ "));
    dbg::println(baud);
    // vA22.1 (logging only): the poll list itself, at poller start.
    // The vA21.0 field run could not rule out "the GUI changed the
    // list" because the list was never logged; mm OBD2_CFG was in fact
    // never sent that session, but the SD log did not prove it. This
    // line, together with the per-PID poll lines, closes that gap.
    // It logs the staged list only — it does not change it.
    dbg::print(F("[obd2] poll list:"));
    for (uint8_t i = 0; i < nPids; i++) {
        dbg::print(F(" "));
        dbgHex2(pidsvc[i]);
        dbg::print(F(" "));
        dbgHex2(pids[i]);
        if (i + 1 < nPids) dbg::print(F(","));
    }
    dbg::println(F(""));
}

void stopPoller()
{
    slotRemove();
    running = false;
}

// SAE J2012 DTC text: 2 bytes -> [PCBU][0-3][0-9A-F][0-9A-F][0-9A-F]
void dtcText(uint8_t hi, uint8_t lo, char* out)
{
    static const char T[] = { 'P', 'C', 'B', 'U' };
    static const char H[] = "0123456789ABCDEF";
    out[0] = T[(hi >> 6) & 0x03];
    out[1] = (char)('0' + ((hi >> 4) & 0x03));
    out[2] = H[hi & 0x0F];
    out[3] = H[(lo >> 4) & 0x0F];
    out[4] = H[lo & 0x0F];
    out[5] = '\0';
}

// Phase 9: DTC scan generalized over service 03 (stored), 07 (pending),
// 0A (permanent). SAE J2012 DTC text.
void dtcScan(uint8_t svc)
{
    if (!active) {
        SerialUSB.println(F("OBD2 mode is not active."));
        return;
    }
    // vA31.0 (M10): lazy acquire, but an init failure is NO DATA with
    // an init-failure line — not a generic timeout after a dead bus.
    if (!busUp && !busAcquire(baud)) {
        SerialUSB.println(F("NO DATA"));
        dbg::println(F("[obd2] dtc scan init failure, NO DATA"));
        return;
    }
    uint8_t req[1] = { svc };
    // Tier A (N3): 8 responders, like ELM's obdCan() — the Bolt answers
    // with 5 ECUs, so a 4-responder cap silently dropped the 5th.
    isotp::Response rs[8];
    uint8_t n = isotp::requestMulti(endpoint(), req, 1, rs, 8, 1500, 200, &kObdTp);
    if (n == 0) {
        SerialUSB.println(F("NO DATA"));
        dbg::print(F("[obd2] dtc scan svc=0x"));
        dbg::print((uint32_t)svc, HEX);
        dbg::println(F(" NO DATA"));
        return;
    }
    uint8_t wantSid = (uint8_t)(0x40 + svc);
    for (uint8_t i = 0; i < n; i++) {
        const isotp::Response& r = rs[i];
        if (r.len < 1 || r.data[0] != wantSid) continue;
        SerialUSB.print(F("DTCs from 0x"));
        SerialUSB.print(String(r.senderId, HEX));
        SerialUSB.println(F(":"));
        uint8_t cnt = (uint8_t)((r.len - 1) / 2);
        if (cnt == 0) SerialUSB.println(F("  (none)"));
        for (uint8_t k = 0; k < cnt; k++) {
            char t[6];
            dtcText(r.data[1 + 2 * k], r.data[2 + 2 * k], t);
            SerialUSB.print(F("  ")); SerialUSB.println(t);
        }
    }
}

// Phase 9: service 04 (clear DTCs) — state-changing, needs the
// ALLOW_DIAGNOSTIC_WRITE grant.
void dtcClear()
{
    if (!active) { SerialUSB.println(F("OBD2 mode is not active.")); return; }
    if (!capgate::require(capgate::Grant::ALLOW_DIAGNOSTIC_WRITE, "OBD2 clear DTCs"))
        return;
    if (!busUp && !busAcquire(baud)) {  // vA31.0 (M10)
        SerialUSB.println(F("NO DATA"));
        dbg::println(F("[obd2] dtc clear init failure, NO DATA"));
        return;
    }
    uint8_t req[1] = { 0x04 };
    isotp::Response r;
    uint8_t n = isotp::requestMulti(endpoint(), req, 1, &r, 1, 1000, 0, &kObdTp);
    if (n > 0 && r.len >= 1 && r.data[0] == 0x44)
        SerialUSB.println(F("Clear accepted."));
    else {
        SerialUSB.println(F("NO DATA"));
        dbg::println(F("[obd2] dtc clear (svc 04) NO DATA"));
    }
}

// Phase 9: service 02 freeze frame: 02 <pid> <frame#>.
void freezeFrame(uint8_t pid, uint8_t frame)
{
    if (!active) { SerialUSB.println(F("OBD2 mode is not active.")); return; }
    if (!busUp && !busAcquire(baud)) {  // vA31.0 (M10)
        SerialUSB.println(F("NO DATA"));
        dbg::println(F("[obd2] freeze frame init failure, NO DATA"));
        return;
    }
    uint8_t req[3] = { 0x02, pid, frame };
    isotp::Response r;
    uint8_t n = isotp::requestMulti(endpoint(), req, 3, &r, 1, 1000, 0, &kObdTp);
    if (n == 0 || r.len < 3 || r.data[0] != 0x42 || r.data[1] != pid) {
        SerialUSB.println(F("NO DATA"));
        dbg::print(F("[obd2] freeze frame pid=0x"));
        dbg::print((uint32_t)pid, HEX);
        dbg::println(F(" NO DATA"));
        return;
    }
    char val[48];
    const pidreg::PidEntry* e = pidreg::find(0x02, pid);  // falls back to 01
    if (e == nullptr || !pidreg::decode(e, r.data + 3, (uint8_t)(r.len - 3),
                                        val, sizeof(val)))
        snprintf(val, sizeof(val), "(no decoder)");
    SerialUSB.print(F("FF "));
    if (pid < 0x10) SerialUSB.print('0');
    SerialUSB.print(String(pid, HEX));
    SerialUSB.print(F(" frame ")); SerialUSB.print(frame);
    SerialUSB.print(F(": ")); SerialUSB.println(val);
}

// Phase 9: service 08 (control on-board system) — state-changing, gated.
void obdControl(uint8_t tid)
{
    if (!active) { SerialUSB.println(F("OBD2 mode is not active.")); return; }
    if (!capgate::require(capgate::Grant::ALLOW_DIAGNOSTIC_WRITE, "OBD2 service 08"))
        return;
    if (!busUp && !busAcquire(baud)) {  // vA31.0 (M10)
        SerialUSB.println(F("NO DATA"));
        dbg::println(F("[obd2] control init failure, NO DATA"));
        return;
    }
    uint8_t req[2] = { 0x08, tid };
    isotp::Response r;
    uint8_t n = isotp::requestMulti(endpoint(), req, 2, &r, 1, 1000, 0, &kObdTp);
    if (n > 0 && r.len >= 2 && r.data[0] == 0x48 && r.data[1] == tid)
        SerialUSB.println(F("Control accepted."));
    else {
        SerialUSB.println(F("NO DATA"));
        dbg::print(F("[obd2] control tid=0x"));
        dbg::print((uint32_t)tid, HEX);
        dbg::println(F(" NO DATA"));
    }
}

// Phase 9: service 09 info PIDs via the registry (0902 = VIN).
void vehInfo(uint8_t pid)
{
    if (!active) { SerialUSB.println(F("OBD2 mode is not active.")); return; }
    if (!busUp && !busAcquire(baud)) {  // vA31.0 (M10)
        SerialUSB.println(F("NO DATA"));
        dbg::println(F("[obd2] veh info init failure, NO DATA"));
        return;
    }
    uint8_t req[2] = { 0x09, pid };
    isotp::Response r;
    uint8_t n = isotp::requestMulti(endpoint(), req, 2, &r, 1, 1500, 200, &kObdTp);
    if (n == 0 || r.len < 2 || r.data[0] != 0x49 || r.data[1] != pid) {
        SerialUSB.println(F("NO DATA"));
        dbg::print(F("[obd2] veh info pid=0x"));
        dbg::print((uint32_t)pid, HEX);
        dbg::println(F(" NO DATA"));
        return;
    }
    char val[64];
    const pidreg::PidEntry* e = pidreg::find(0x09, pid);
    if (e == nullptr || !pidreg::decode(e, r.data + 2, (uint8_t)(r.len - 2),
                                        val, sizeof(val)))
        snprintf(val, sizeof(val), "(no decoder)");
    SerialUSB.print(e ? e->name : "info");
    SerialUSB.print(F(": ")); SerialUSB.println(val);
}

bool hexByte(const char* t, uint8_t& out)
{
    // vA28.0 (M32b): the old check never required t[1], so a 1-char
    // entry ("C") read t[2] past the NUL — an out-of-bounds read.
    // Require exactly 2 characters. This only turns the OOB case
    // into a deterministic reject; every other caller's accepted
    // inputs (obd2 info/ff/ctl single-PID paths) are unchanged.
    if (t == nullptr || t[0] == '\0' || t[1] == '\0' || t[2] != '\0') return false;
    char* e; long v = strtol(t, &e, 16);
    if (*e != '\0' || v < 0 || v > 0xFF) return false;
    out = (uint8_t)v;
    return true;
}

void printStatus()
{
    SerialUSB.print(F("Poller: ")); SerialUSB.println(running ? F("running") : F("stopped"));
    SerialUSB.print(F("Bus: CAN")); SerialUSB.print(busSel);
    SerialUSB.print(F(" @ ")); SerialUSB.print(baud);
    SerialUSB.print(F("  protocol: "));
    SerialUSB.println(protoLocked ? F("locked") : F("auto-detecting"));
    SerialUSB.print(F("Interval: ")); SerialUSB.print(intervalMs); SerialUSB.println(F(" ms"));
    SerialUSB.print(F("PIDs: "));
    for (uint8_t i = 0; i < nPids; i++) {
        if (i) SerialUSB.print(F(","));
        if (pidsvc[i] < 0x10) SerialUSB.print(F("0"));
        SerialUSB.print(String(pidsvc[i], HEX));
        if (pids[i] < 0x10) SerialUSB.print(F("0"));
        SerialUSB.print(String(pids[i], HEX));
    }
    SerialUSB.println();
}

} // namespace (anonymous)

void begin()
{
    active = true;
    running = false;
    busUp = false;
    protoLocked = false;
    detectBaud = baud;  // Tier A (N3): staged baud first; startPoller re-seeds.
    lastDetectAt = 0;
    sweepSlot = 0xFF;
    mmBinActive = false; sawF1 = false; sawF1At = 0;
    SerialUSB.println(F("OBD2 poller: 'obd2 start' begins. CSV goes to the Bee link."));
}

void loop()
{
    // mm-channel divert on the Bee link (same pattern as ELM/UDS).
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
    }
    if (!active || !running) return;
    uint32_t now = millis();
    if (!protoLocked) {
        if ((uint32_t)(now - lastDetectAt) >= DETECT_RETRY_MS) {
            lastDetectAt = now;
            if (detectOnce()) {
                SerialUSB.print(F("[obd2] protocol locked at "));
                SerialUSB.println(detectBaud);
                dbg::print(F("[obd2] protocol locked at "));
                dbg::println(detectBaud);
                slotArm();  // Phase 6: scheduler takes over the sweep cadence
            }
        }
        return;
    }
    // Phase 6: the sweep cadence is a txsched slot now (fired from
    // ModeManager::loop via txsched::poll()); nothing to do here.
}

void exit()
{
    dbg::println(F("[obd2] poller stopped: mode exit"));
    stopPoller();
    busRelease();  // idempotent; manager's quiesceBuses() follows
    active = false;
}

void console(char* line)
{
    while (*line == ' ') line++;
    if (*line == '\0') {
        SerialUSB.println(F("obd2 start|stop|interval <ms>|pids <list>|bus 0|1|baud <n>"));
        SerialUSB.println(F("obd2 dtc|dtcpend|dtcperm|clear|vin|ff <pid> [frame]|ctl <tid>|info <pid>"));
        SerialUSB.println(F("obd2 discover|pidinfo <svc> <pid>|status"));
        return;
    }
    char* save = nullptr;
    char* tok = strtok_r(line, " \t", &save);
    if (!tok) return;

    if (strcasecmp(tok, "start") == 0) {
        if (!active) { SerialUSB.println(F("OBD2 mode is not active.")); return; }
        startPoller();
        // vA28.0 (M31): startPoller already printed the scheduler-full
        // error when it failed; do not follow it with a contradictory
        // "Poller started" line.
        if (running)
            SerialUSB.println(F("Poller started (tries staged baud first, then 500k/250k)."));
        return;
    }
    if (strcasecmp(tok, "stop") == 0) {
        dbg::println(F("[obd2] poller stopped: console stop"));
        stopPoller();
        SerialUSB.println(F("Poller stopped."));
        return;
    }
    if (strcasecmp(tok, "interval") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        // vA34.0 (vA27 Tier A N11 port, end-pointer check):
        // unchecked strtoul accepted trailing garbage, so
        // "100abc" silently became 100.
        char* e = nullptr;
        uint32_t ms = a ? (uint32_t)strtoul(a, &e, 10) : 0;
        if (a && (e == a || *e != '\0')) {
            SerialUSB.println(F("usage: obd2 interval <100..60000>"));
            return;
        }
        if (ms >= 100 && ms <= 60000) {
            intervalMs = (uint16_t)ms;
            // Phase 6: live re-arm of the scheduler slot when polling.
            if (sweepSlot != 0xFF) txsched::setPeriod(sweepSlot, intervalMs);
            SerialUSB.print(F("Interval: ")); SerialUSB.println(intervalMs);
        } else SerialUSB.println(F("usage: obd2 interval <100..60000>"));
        return;
    }
    if (strcasecmp(tok, "pids") == 0) {
        // Phase 9: entries are (service,PID): "010C" = svc 01 pid 0C,
        // "0902" = svc 09 pid 02. Bare "0C" still means (01,0C).
        char* a = strtok_r(nullptr, " \t", &save);
        if (!a) { SerialUSB.println(F("usage: obd2 pids 010C,010D,0902")); return; }
        uint8_t np[16], ns[16]; uint8_t nn = 0;
        char* save2 = nullptr;
        // vA34.0 (N11): p is hoisted so the >16 check below can
        // see it — the loop's increment fetches the 17th token
        // into p before the nn < 16 condition fails, so testing
        // with a fresh strtok_r call would only warn at >= 18.
        char* p = nullptr;
        for (p = strtok_r(a, ",", &save2); p && nn < 16; p = strtok_r(nullptr, ",", &save2)) {
            size_t L = strlen(p);
            uint8_t svc = 0x01, pid = 0;
            char* e = nullptr;
            if (L == 4) {
                char sb[3] = { p[0], p[1], '\0' };
                char pb[3] = { p[2], p[3], '\0' };
                long sv = strtol(sb, &e, 16);
                if (*e != '\0' || sv < 1 || sv > 10) { SerialUSB.println(F("Bad service hex.")); return; }
                svc = (uint8_t)sv;
                long pv = strtol(pb, &e, 16);
                if (*e != '\0') { SerialUSB.println(F("Bad PID hex.")); return; }
                pid = (uint8_t)pv;
            } else if (L == 2) {
                // Bare PID, svc 01 (e.g. "0C").
                if (!hexByte(p, pid)) { SerialUSB.println(F("Bad PID hex.")); return; }
            } else {
                // vA28.0 (M32a): only L==2 and L==4 are accepted. The
                // old fall-through took the last 2 chars of ANY
                // other length, so "0100C" (L==5) was silently
                // accepted as PID 0C svc 01, dropping "010" with no
                // signal. Anything else is an error with no state
                // change (the temporaries commit only after the loop).
                SerialUSB.println(F("Bad PID hex.")); return;
            }
            ns[nn] = svc; np[nn] = pid; nn++;
        }
        if (nn == 0) { SerialUSB.println(F("No PIDs parsed.")); return; }
        // vA34.0 (N11, >16 warning): the loop above stops silently
        // at 16 and used to report the truncated count as set. If
        // a 17th token was fetched (p != nullptr), warn — the
        // first 16 are still committed. Exactly 16 fetches NULL
        // in the increment, so no warning; exactly 17 warns.
        if (nn == 16 && p != nullptr)
            SerialUSB.println(F("Warning: PID list truncated to 16 (first 16 kept)."));
        nPids = nn;
        for (uint8_t i = 0; i < nn; i++) { pids[i] = np[i]; pidsvc[i] = ns[i]; }
        SerialUSB.print(nPids); SerialUSB.println(F(" (svc,PID) pair(s) set."));
        return;
    }
    if (strcasecmp(tok, "bus") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        if (a && (a[0] == '0' || a[0] == '1') && a[1] == '\0') {
            uint8_t nb = (uint8_t)(a[0] - '0');
            if (nb != busSel) { busSel = nb; dbg::println(F("[obd2] poller stopped: bus change")); stopPoller(); busRelease(); }
            SerialUSB.print(F("OBD2 bus: CAN")); SerialUSB.println(busSel);
        } else SerialUSB.println(F("usage: obd2 bus 0|1"));
        return;
    }
    if (strcasecmp(tok, "baud") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        // vA34.0 (N11, end-pointer check): "500000x" silently
        // became 500000 under unchecked strtoul.
        char* e = nullptr;
        uint32_t b = a ? (uint32_t)strtoul(a, &e, 10) : 0;
        if (a && (e == a || *e != '\0')) {
            SerialUSB.println(F("usage: obd2 baud <100000|125000|250000|500000|800000|1000000>"));
            return;
        }
        if (validBaud(b)) {
            if (b != baud) { baud = b; dbg::println(F("[obd2] poller stopped: baud change")); stopPoller(); busRelease(); }
            SerialUSB.print(F("OBD2 baud: ")); SerialUSB.println(baud);
        } else SerialUSB.println(F("usage: obd2 baud <100000|125000|250000|500000|800000|1000000>"));
        return;
    }
    if (strcasecmp(tok, "dtc") == 0) { dtcScan(0x03); return; }
    if (strcasecmp(tok, "dtcpend") == 0) { dtcScan(0x07); return; }
    if (strcasecmp(tok, "dtcperm") == 0) { dtcScan(0x0A); return; }
    if (strcasecmp(tok, "clear") == 0) { dtcClear(); return; }
    if (strcasecmp(tok, "vin") == 0) { vehInfo(0x02); return; }
    if (strcasecmp(tok, "info") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        uint8_t pid = 0;
        if (!a || !hexByte(a, pid)) { SerialUSB.println(F("usage: obd2 info <pidHex>")); return; }
        vehInfo(pid);
        return;
    }
    if (strcasecmp(tok, "ff") == 0) {
        char* aP = strtok_r(nullptr, " \t", &save);
        char* aF = strtok_r(nullptr, " \t", &save);
        uint8_t pid = 0, frame = 0;
        if (!aP || !hexByte(aP, pid)) { SerialUSB.println(F("usage: obd2 ff <pidHex> [frame]")); return; }
        if (aF) {
            char* e = nullptr; long f = strtol(aF, &e, 10);
            if (*e != '\0' || f < 0 || f > 255) { SerialUSB.println(F("Bad frame.")); return; }
            frame = (uint8_t)f;
        }
        freezeFrame(pid, frame);
        return;
    }
    if (strcasecmp(tok, "ctl") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        uint8_t tid = 0;
        if (!a || !hexByte(a, tid)) { SerialUSB.println(F("usage: obd2 ctl <testIdHex>")); return; }
        obdControl(tid);
        return;
    }
    if (strcasecmp(tok, "pidinfo") == 0) {
        char* aS = strtok_r(nullptr, " \t", &save);
        char* aP = strtok_r(nullptr, " \t", &save);
        uint8_t svc = 0, pid = 0;
        char* e = nullptr;
        if (!aS || !aP) { SerialUSB.println(F("usage: obd2 pidinfo <svcHex> <pidHex>")); return; }
        long sv = strtol(aS, &e, 16);
        if (*e != '\0' || sv < 1 || sv > 10) { SerialUSB.println(F("Bad service.")); return; }
        svc = (uint8_t)sv;
        if (!hexByte(aP, pid)) { SerialUSB.println(F("Bad PID.")); return; }
        const pidreg::PidEntry* pe = pidreg::find(svc, pid);
        if (pe == nullptr) { SerialUSB.println(F("Unknown (svc,PID) — no registry entry.")); return; }
        SerialUSB.print(pe->name);
        SerialUSB.print(F("  unit: ")); SerialUSB.print(pe->unit);
        SerialUSB.print(F("  bytes: ")); SerialUSB.println(pe->nBytes);
        return;
    }
    if (strcasecmp(tok, "discover") == 0) {
        // Phase 9: stop our own bus activity first, then run the scan.
        dbg::println(F("[obd2] poller stopped: discover"));
        stopPoller();
        busRelease();
        discover::Result r;
        SerialUSB.println(F("Discovering (CAN)..."));
        if (discover::run(busSel, r)) {
            discover::print(r);
        } else {
            SerialUSB.println(F("No ECU answered."));
        }
        return;
    }
    if (strcasecmp(tok, "status") == 0) { printStatus(); return; }
    SerialUSB.println(F("Unknown. See `obd2` for the command list."));
}

uint8_t mmCfg(uint8_t bus, uint32_t baudIn, uint16_t intervalIn,
              const uint8_t* pidsIn, uint8_t nPidsIn)
{
    if (bus > 1 || !validBaud(baudIn)) return mm::ST_BAD_ARG;
    if (intervalIn < 100 || intervalIn > 60000) return mm::ST_BAD_ARG;
    if (nPidsIn == 0 || nPidsIn > 16) return mm::ST_BAD_ARG;
    dbg::println(F("[obd2] poller stopped: reconfig"));
    stopPoller();  // reconfig stops the poller (safe)
    busSel = bus; baud = baudIn; intervalMs = intervalIn;
    nPids = nPidsIn;
    // Tier A (M34): the mm payload carries PID bytes only, so service
    // 01 is the only honest interpretation. Without this, a stale
    // console service (e.g. 09 from `obd2 pids 0902`) survived a GUI
    // list change and the poller sent service 09 PID 0C/0D.
    for (uint8_t i = 0; i < nPidsIn; i++) {
        pids[i] = pidsIn[i];
        pidsvc[i] = 0x01;
    }
    busRelease();
    return mm::ST_OK;
}

uint8_t mmCtl(uint8_t start, uint8_t& runningOut)
{
    if (start > 1) return mm::ST_BAD_ARG;
    if (!active && start) return mm::ST_ERR;  // only valid in OBD2 mode
    if (start) {
        startPoller();
    } else {
        dbg::println(F("[obd2] poller stopped: mm stop"));
        stopPoller();
    }
    runningOut = running ? 1 : 0;
    return mm::ST_OK;
}

void mmStatus(uint8_t& runningOut, uint8_t& busOut,
              uint16_t& intervalMsOut, uint8_t& nPidsOut)
{
    runningOut = running ? 1 : 0;
    busOut = busSel;
    intervalMsOut = intervalMs;
    nPidsOut = nPids;
}

// Phase 9: mm-channel discovery. Stops our own bus activity first (same
// discipline as the console `obd2 discover`).
uint8_t mmDiscover(uint8_t bus)
{
    if (bus > 1) return mm::ST_BAD_ARG;
    if (!active) return mm::ST_ERR;  // only valid in OBD2 mode
    dbg::println(F("[obd2] poller stopped: discover"));
    stopPoller();
    busRelease();
    discover::Result r;
    busSel = bus;
    return discover::run(bus, r) ? mm::ST_OK : mm::ST_ERR;
}

} // namespace obd2
