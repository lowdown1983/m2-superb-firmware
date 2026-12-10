// M2 multi-mode firmware — ELM327 mode implementation (Phase 2).
// See mode_elm.h for the contract.
//
// AT response formats follow genuine ELM327 behavior:
//   - every response ends with "\r" (+ "\n" if ATL1) and the ">" prompt;
//   - "OK" for accepted AT commands, "?" for unknown, "NO DATA" on timeout,
//   - "STOPPED" when a monitor session is interrupted (genuine ELM327).
// Echo (ATE, default on), spaces (ATS, default on), headers (ATH, default
// off), linefeeds (ATL, default off) match ELM327 power-on defaults.
// (INFERRED: verified against the ELM327 command summary, not a live chip.)
//
// OBD-II over CAN uses ISO 15765-4 11/29-bit with the shared isotp module;
// over J1850 it uses 3-byte headers (default 68 6A F1, ATSH-overridable)
// with the j1850 driver (CRC handled there).

#include "mode_elm.h"
#include "debug.h"
#include "sdlog.h"  // vA5.0: sdlog::tick() pumped inside monitor()
#include "linklog.h"  // vA18.0 (D9): linklog::tick() pumped alongside
#include "mode_manager.h"  // modes::canBegin0/canEnd0
#include "mm_channel.h"
#include "isotp.h"

// Build identity stamp (2026-10-13): FW_GIT_SHA is injected at build time
// by scripts/git_sha.py (-D FW_GIT_SHA="<short-sha>", "unknown" fallback).
// FW_VERSION (2026-10-14): human version label from the VERSION file.
#ifndef FW_GIT_SHA
#define FW_GIT_SHA "unknown"
#endif
#ifndef FW_VERSION
#define FW_VERSION "unknown"
#endif
#include "j1850.h"
#include "kline.h"      // Phase 7: ISO 9141-2 / KWP2000
#include "swcan.h"      // vA23.0 Stage 1: SWCAN monitor-only protocol D
#include "busfilter.h"  // Phase 6: shared idMatch() primitive
#include "busstat.h"    // Phase 6: RX stats in the monitor path
#ifndef SIM_M2
#include <watchdog.h>
#endif
#include "capgate.h"    // Phase 9: capability gates
#include "silent_pins.h"  // Audit fix F-2: TJA1051 S-pin drive on listen-only
#include <due_can.h>

namespace elm {

namespace {

// ---- ELM state (power-on defaults = genuine ELM327) ----
bool echoOn = true;
bool linefeed = false;
bool headers = false;
bool spaces = true;
uint8_t adaptive = 1;        // ATAT: stored, timing not adapted (INFERRED)
uint8_t stSetting = 32;      // ATST: timeout in 4ms units (genuine default 32)
bool allowLong = true;       // ATAL (we always allow multi-frame anyway)
bool caf = true, cfc = true; // ATCAF (stored); ATCFC is WIRED — see obdCan():
                               // ATCFC0 sets autoFlowControl=false on the
                               // ELM ISO-TP config (Tier A M33)
bool j1850en = true;         // feature gate from manager
bool protoAuto = true;       // ATSP0
uint8_t protoNum = 0;        // 0=auto, else 1,2,6,7,8,9,0xB,0xC,0xD (SWCAN)
uint8_t activeProto = 0;     // resolved protocol in use (0 = none yet)
uint8_t hdr1850[3] = { 0x68, 0x6A, 0xF1 };  // ATSH for J1850 (INFERRED default)
uint8_t hdrKline[3] = { 0x68, 0x6A, 0xF1 };  // Phase 7: ATSH for K-line
                                            // (INFERRED default; reset per
                                            // protocol at busActivate)
// Phase 9: ELM depth.
// ATSH CAN header-override application (was accepted-but-not-applied):
uint32_t canTxIdOvr = 0;   // override TX arbitration ID...
bool canTxIdSet = false;   // ...when true (reset on ATZ/protocol change)
// ATCRA/ATCF/ATCM CAN RX filtering (software, via shared idMatch):
uint32_t canRxFilter = 0;
uint32_t canRxMask = 0;    // 0 = accept all (default)
bool canRxFilterSet = false;
// KWP2000 init controls (v1.5-era AT commands; INFERRED defaults):
bool kwCheck = true;       // ATKW0/1: keyword checking
uint8_t isoInitAddr = 0x33;  // ATIIA: init (target) address
uint32_t isoBaud = 10400;  // ATIB echo value ONLY (Tier A M33): the K-line
                           // UARTs always run KLINE_BAUD 10400 — kline.cpp
                           // hardcodes it in acquire()/initSlow()/initFast()
                           // and this file must not edit that driver (outside
                           // this patch's file set). ATIB10 is therefore the
                           // only value that is already true; ATIB48/96 are
                           // answered '?' by the handler. Honouring 48/96
                           // needs a kline baud API (acquire(baud) or
                           // setBaud()) in a follow-up patch.
uint8_t wakeupMult = 0;    // ATSW: wakeup interval multiplier (stored)
uint8_t wakeupMsg[8];      // ATWM: wakeup message bytes (stored)
uint8_t wakeupLen = 0;
bool autoRx = true;        // ATAR0/1: documented exception (D4b, see
                           // the ATAR handler) — stored, never read:
                           // this architecture always receives, so
                           // there is no honest "off" to wire it to.
// ATPP (Item 2.3, bounded): programmable-parameter table. RAM state
// ONLY — no PP is wired to any behaviour in this step, and the table
// stays OUT of the mm cfg blob (blob layout is byte-stable). Defaults
// all OFF, values 0x00 (INFERRED). Reset by begin() (ATZ/ATD).
uint8_t ppVal[0x20] = {};
bool ppOn[0x20] = {};

// ELM327 protocol numbers (genuine). B/C are user-defined on real chips;
// here B = CAN 11/125k, C = CAN 11/100k (documented assignment).
// Phase 7: 3/4/5 are the K-line protocols (ISO 9141-2, KWP2000 5-baud,
// KWP2000 fast init). A (genuine: SAE J1939) is deliberately NOT added —
// J1939 needs different addressing/transport semantics, out of Phase 7's
// K-line scope (see docs/PHASE7_NOTES.md).
// vA23.0 Stage 1: D is user-defined (genuine ELM numbers 0-C are taken),
// NOT a genuine ELM protocol — apps will not auto-select it; the user
// must send ATSP D explicitly. SWCAN is monitor-only in Stage 1: there
// is no ISO-TP-over-SWCAN transport yet, so OBD queries and STPX on D
// are refused (see obdRequest / stpxExec) and nothing is transmitted
// on SWCAN from this mode. isSwcan is the last struct field so the
// existing initializers value-initialize it to false (C++11 aggregate).
struct PDesc {
    uint8_t num; const char* desc; bool isCan; bool isJ1850; bool isKline;
    uint32_t canBaud; bool ext; j1850::Proto jp; kline::Init kInit;
    bool isSwcan;
};
const PDesc PROTOS[] = {
    { 1,    "SAE J1850 PWM",          false, true,  false, 0,      false, j1850::Proto::JPWM, kline::Init::NONE },
    { 2,    "SAE J1850 VPW",          false, true,  false, 0,      false, j1850::Proto::VPW,  kline::Init::NONE },
    { 3,    "ISO 9141-2",             false, false, true,  0,      false, j1850::Proto::VPW,  kline::Init::SLOW_5BAUD },
    { 4,    "ISO 14230-4 KWP (5 baud init)", false, false, true,  0,      false, j1850::Proto::VPW,  kline::Init::SLOW_5BAUD },
    { 5,    "ISO 14230-4 KWP (fast init)",   false, false, true,  0,      false, j1850::Proto::VPW,  kline::Init::FAST },
    { 6,    "ISO 15765-4 (CAN 11/500)", true, false, false, 500000, false, j1850::Proto::VPW, kline::Init::NONE },
    { 7,    "ISO 15765-4 (CAN 29/500)", true, false, false, 500000, true,  j1850::Proto::VPW, kline::Init::NONE },
    { 8,    "ISO 15765-4 (CAN 11/250)", true, false, false, 250000, false, j1850::Proto::VPW, kline::Init::NONE },
    { 9,    "ISO 15765-4 (CAN 29/250)", true, false, false, 250000, true,  j1850::Proto::VPW, kline::Init::NONE },
    { 0xB,  "USER1 (CAN 11/125)",     true,  false, false, 125000, false, j1850::Proto::VPW, kline::Init::NONE },
    { 0xC,  "USER2 (CAN 11/100)",     true,  false, false, 100000, false, j1850::Proto::VPW, kline::Init::NONE },
    { 0xD,  "GMLAN SWCAN 11/33.33k", false, false, false, 33333, false, j1850::Proto::VPW, kline::Init::NONE, true },
};
const PDesc* findProto(uint8_t n)
{
    for (uint8_t i = 0; i < sizeof(PROTOS) / sizeof(PROTOS[0]); i++)
        if (PROTOS[i].num == n) return &PROTOS[i];
    return nullptr;
}

// Auto-detect order. INFERRED: not specified by ELM; chosen most-common-first.
const uint8_t AUTO_ORDER[] = { 6, 8, 7, 9, 2, 1 };

// ---- bus primitives ----
// vA22.0: STN state and filtering helpers live in the STN block
// below; they are forward-declared here in one block (review n3),
// since busActivate() (auto-install hook), monitor(), and obdCan()
// all use them before their definitions.
extern bool stnMode;
extern uint8_t stCmm;
extern bool stAutoFilter;
bool stMatchBytes(const uint8_t* msg, uint8_t msgLen,
                  const uint8_t* pat, const uint8_t* mask, uint8_t len);
bool stPassBlockOk(const uint8_t* msg, uint8_t msgLen, bool isCan);
bool stBlockOnlyOk(const uint8_t* msg, uint8_t msgLen);
void stAutoInstall(uint8_t pnum);
bool canActive = false;
bool swcanActive = false;  // vA23.0 Stage 1: protocol D holds SWCAN

// mm-channel divert state for the ELM byte pump (shared with monitor()).
bool mmBinActive = false;
bool sawF1 = false;
uint32_t sawF1At = 0;  // vA27.0 (C02): valid only while sawF1 is true

// vA27.0 (C02): expire a stale F1 prefix before handling the next byte,
// so a late 0x7E is ordinary data, not an mm prefix. See mm_channel.h
// for why 10 ms is the right bound (legitimate gaps are sub-ms).
inline void sawF1Expire()
{
    if (sawF1 && (uint32_t)(millis() - sawF1At) > mm::kSawF1TimeoutMs) {
        sawF1 = false; sawF1At = 0;
    }
}

// Command-line assembly state for pumpByte() (declared here, with the
// other pump state monitor() touches: its user-break path resets
// linePos after draining the interrupting line, vA16.0 E1).
// vA28.0 (M09): 192 covers the worst-case STPX line (command +
// params + 128 hex chars for a 64-byte d: payload); the old 96 made
// STPX d: over ~41 bytes unreachable and let an overflow tail be
// re-parsed as a new command (see lineOverflow in pumpByte()).
char lineBuf[192];
uint8_t linePos = 0;
// vA28.0 (M09): sticky overflow — once set, pumpByte() discards
// bytes until CR/LF instead of resetting mid-line and re-parsing
// the tail as a fresh command.
bool lineOverflow = false;

void busRelease()
{
    if (canActive) { modes::canEnd0(); canActive = false; }
    // vA23.0 F1: release SWCAN whenever the driver says it is
    // acquired, NOT only when swcanActive is true. begin() (ATWS/ATD
    // path) clears swcanActive without touching the bus, so a
    // flag-gated release orphaned an acquired SWCAN: the next
    // busActivate(D) refused (acquire refuses when already
    // acquired) and ELM answered NO DATA forever until a mode
    // switch or power cycle. busRelease() runs only while ELM/STN
    // is the current mode, so an acquired SWCAN here is ELM's own
    // (possibly orphaned) one. swcan::release() is idempotent, so
    // calling it when nothing is acquired is harmless.
    if (swcanActive || swcan::acquired()) {
        // vA23.0 Stage 1 (quiesce-before-switch): TH8056 back to sleep
        // and the shared listen-only flag back to its default, so a
        // later Gateway/M2RET acquire is NOT silently left in
        // listen-only (wantListenOnly is swcan-global, shared across
        // modes — the same restore discipline autodet uses).
        swcan::release();
        swcan::setListenOnly(false);
        swcanActive = false;
    }
    j1850::release();
    kline::release();  // Phase 7: idempotent; rail refcount keeps J1850 safe
    activeProto = 0;
}

bool busActivate(uint8_t pnum)
{
    const PDesc* pd = findProto(pnum);
    if (!pd) return false;
    if (pd->isJ1850 && !j1850en) return false;  // feature gate
    busRelease();
    if (pd->isCan) {
        // G2: honor the begin() result — don't claim the bus if init failed.
        if (!modes::canBegin0(pd->canBaud)) return false;
        // Promiscuous RX: ELM filters in software by ID (functional 0x7DF
        // gets 0x7E8-0x7EF answers). Open all mailboxes like M2RET's
        // setPromiscuousMode() (M2RET.ino:398-412).
        for (int m = 0; m < 7; m++) {
            Can0.setRXFilter(m, 0, 0, (m < 3));  // ids 0-2 ext, 3-6 std
        }
        canActive = true;
    } else if (pd->isSwcan) {
        // vA23.0 Stage 1: lazy acquire, like every other ELM protocol —
        // mode entry touches no bus; the first OBD/monitor command gets
        // here via ensureProtocol(). Acquire in listen-only (set BEFORE
        // acquire so the MCP2515 never sees the live bus in normal mode
        // — swcan::acquire() applies wantListenOnly before waking the
        // TH8056): Stage 1 is monitor-only, so this mode must never ACK
        // or transmit on SWCAN. On failure restore the shared flag and
        // return false; ensureProtocol() turns that into NO DATA, and
        // the vA23.0 E0 acquire contract guarantees this returns
        // promptly rather than hanging the loop. Speed comes from the
        // protocol table (33333), single source, not a second literal.
        swcan::setListenOnly(true);
        if (!swcan::acquire(pd->canBaud)) {
            swcan::setListenOnly(false);
            return false;
        }
        swcanActive = true;
    } else if (pd->isJ1850) {
        if (!j1850::acquire(pd->jp)) return false;
    } else {
        // Phase 7: K-line. The init sequence TRANSMITS on the bus by
        // construction (5-baud 0x33 / fast-init wake + StartCommunication) —
        // this call site IS the transmit-authority gate: busActivate runs
        // only from user-initiated OBD/ATTP/monitor activity via
        // ensureProtocol(), the same gate as ELM's CAN/J1850 OBD commands
        // (see docs/SAFETY_REVIEW.md, Phase 7 section).
        if (!kline::acquire()) return false;
        // Phase 9: ATIIA init address feeds the K-line target address.
        kline::setAddrs(isoInitAddr, 0xF1);
        bool ok = (pd->kInit == kline::Init::FAST)
                      ? kline::initFast()
                      : kline::initSlow(isoInitAddr);
        if (!ok) { kline::release(); return false; }
        // vA28.0 (M07): no unconditional header reset here. The
        // per-protocol defaults live in begin() (ATZ/ATD power-on
        // reset); resetting on every activation used to discard a
        // user ATSH set between ATSP and the first OBD command
        // (ensureProtocol activates lazily). Safe: hdrKline is only
        // consumed by protocol 3 (request9141); protocols 4/5 use
        // kwpService, which takes no header — and begin()'s default
        // {68,6A,F1} is exactly the old protocol-3 reset value.
    }
    activeProto = pnum;
    // vA22.0 (E8): protocol activation recomputes auto filters when
    // auto mode is on (STN mode only). This covers ATSP (lazy, via
    // ensureProtocol), ATTP, and auto-detect — every path funnels
    // through busActivate(). busRelease() deliberately does NOT clear
    // auto tables: they are refreshed on the next successful
    // activation, and a failed activation leaves tables that no OBD
    // or monitor command can reach without re-activating first.
    if (stnMode && stAutoFilter) stAutoInstall(pnum);
    return true;
}

uint16_t obdTimeoutMs() { return (uint16_t)stSetting * 4; }

// Forward: defined below atCommand().
// timeoutMs > 0: bounded wait (ATRD); 0 = run until interrupted / maxFrames.
// stAll: true for STMA, and for ATMA in STN mode — those sessions
// suspend ST filters and ATCRA (vA22.0 E7); every other monitor
// session applies them as-set.
void monitor(uint32_t filterId, bool useFilter, int32_t maxFrames,
             uint32_t timeoutMs = 0, bool stAll = false);

// Phase 4: STN state is forward-declared in the bus-primitives block
// above (single block, review n3). monitor() and obdCan() only call
// the ST filtering helpers — they never touch the ST tables directly,
// so the tables stay a single-owner STN-block concern.

// ---- response formatting ----
void printHex2(uint8_t b)
{
    const char* H = "0123456789ABCDEF";
    Serial.write((uint8_t)H[(b >> 4) & 0xF]);
    Serial.write((uint8_t)H[b & 0xF]);
}

void endLine()
{
    Serial.write('\r');
    if (linefeed) Serial.write('\n');
}

void prompt()
{
    Serial.write('\r');
    if (linefeed) Serial.write('\n');
    Serial.write('>');
}

// Print one data line: bytes as hex, spaces per ATS, headers per ATH.
void printDataLine(const uint8_t* hdr, uint8_t hdrLen,
                   const uint8_t* data, uint8_t dataLen)
{
    bool first = true;
    auto put = [&](uint8_t b) {
        if (!first && spaces) Serial.write(' ');
        printHex2(b);
        first = false;
    };
    if (headers) for (uint8_t i = 0; i < hdrLen; i++) put(hdr[i]);
    for (uint8_t i = 0; i < dataLen; i++) put(data[i]);
    endLine();
}

void reply(const char* s)  // single-line text reply + prompt
{
    // Genuine ELM327 framing (2026-10-10): text replies terminate \r\r>
    // (was \r> — a strict-parser deviation found by differential probe).
    Serial.print(s);
    Serial.write('\r');
    prompt();
}

// Tier B B5: transport-side service gate for ELM/STN raw traffic.
// This is the single choke point: obdCan/obdJ1850/obdKline (console
// hex via obdRequest) and stpxExec (STPX + STPX DATA> path) all call
// it before any TX, so the rule is identical on every ELM/STN path.
// (There is no mm ELM TX command — CMD_ELM_CFG only sets config —
// so no mm-adjacent caller exists to gate separately.)
// Rule, reusing the uds::grantFor mapping in spirit:
//  - 0x11 (ECUReset) / 0x2E (WriteDID): refused outright with '?'.
//    A stage/repeat arm-confirm does NOT fit this channel: the ELM
//    reply channel has no staged-acknowledgement that apps parse
//    safely, and an app auto-retrying a '?' would turn stage+repeat
//    into accidental execution. Destructive services belong in UDS
//    mode (arm-confirm) or the PROG engine, not in raw ELM hex.
//  - 0x34/0x36/0x37 (transfer): refused outright with '?'. These
//    are refused regardless of grant: ELM/STN is never PROG's engine,
//    and the confirm+CRC download engine is the only legal path.
//  - Everything else passes (including OBD 04/08, which obdRequest
//    already gates on ALLOW_DIAGNOSTIC_WRITE before dispatch — not
//    duplicated here). OBD modes are 0x01..0x0A, so no legitimate
//    OBD request has a first byte in the refused set, and Torque
//    01 0C is unaffected.
// Residual, stated not hidden: other state-changing services sent as
// raw ELM hex (0x14, 0x28, 0x85, 0x86, 0x2F, 0x31 startRoutine) are
// NOT in the brief's B5 set and still pass on ELM/STN's default
// ALLOW_DIAGNOSTIC_WRITE grant. Closing that set is a follow-up
// decision (it touches FORScan STPX flows), not something this gate
// silently claims to cover.
bool elmTxGate(const uint8_t* req, uint8_t len)
{
    if (len == 0) return true;  // callers handle empty input
    uint8_t svc = req[0];
    if (svc == 0x11 || svc == 0x2E) {
        dbg::print(F("[elm] refused raw svc 0x"));
        dbg::print((uint32_t)svc, HEX);
        dbg::println(F(" (use UDS mode arm-confirm, not ELM hex)"));
        reply("?");
        return false;
    }
    if (svc == 0x34 || svc == 0x36 || svc == 0x37) {
        dbg::print(F("[elm] refused raw svc 0x"));
        dbg::print((uint32_t)svc, HEX);
        dbg::println(F(" (transfer only via PROG download engine)"));
        reply("?");
        return false;
    }
    return true;
}

// ---- OBD-II over CAN ----
void obdCan(const PDesc* pd, const uint8_t* reqBytes, uint8_t reqLen)
{
    if (!elmTxGate(reqBytes, reqLen)) return;
    // Phase 9: ATSH CAN header-override application. When set, the TX
    // arbitration ID comes from ATSH instead of functional addressing.
    uint32_t txId = canTxIdSet ? canTxIdOvr
                               : (pd->ext ? 0x18DB33F1UL : 0x7DF);
    isotp::Endpoint ep{ &Can0, txId, 0, pd->ext };
    // vA17.0: hand the ATCRA state to the waitFrame RX-ID gate. When an
    // app has set ATCRA/ATCF/ATCM the gate uses this filter INSTEAD OF
    // the standard response set; the post-parse display filter below
    // stays as the second, display-layer check it always was.
    ep.rxFilterId = canRxFilter;
    ep.rxFilterMask = canRxMask;
    ep.rxFilterSet = canRxFilterSet;
    dbg::hexBytes(F("ELM TX"), txId, reqBytes, reqLen);
    isotp::Response resps[8];  // 2026-10-10: was [4]; the Bolt EV has 5
    // ECUs answering functional requests — the 5th response was dropped,
    // hiding its PIDs from app sensor scans.
    // 2026-10-08: quietMs 200->25. The 200ms multi-ECU listen window capped
    // throughput at ~5 PIDs/sec; 25ms still collects staggered ECU replies
    // but doesn't idle on single-ECU vehicles (Bolt EV: 6.9 -> ~30/sec).
    // vA21.0 (E3): CAN OBD requests use the corrected 15765-4 profile
    // explicitly (N_As 25 / N_Bs 75 / N_Cr 150 ms). This is obdCan(),
    // the CAN path only — J1850/K-line paths never reach isotp, and
    // STPX/UDS/PROG callers keep the 15765-2 default. The timeoutMs
    // argument (ATST-driven application timeout) is unchanged and is
    // a different timer from N_As/N_Bs/N_Cr.
    isotp::Config obdCfg = isotp::profileIso15765_4();
    // Tier A M33 (ATCFC wiring): ATCFC1 (default) keeps automatic FC
    // generation; ATCFC0 sets autoFlowControl=false, so isotp sends no
    // FC after a First Frame and a multi-frame response stalls to the
    // ATST timeout instead of completing. That is the genuine ATCFC0
    // meaning — and ELM has no manual-FC command, so an app that sets
    // ATCFC0 should expect NO DATA for multi-frame replies. Single
    // frames need no FC and are unaffected.
    obdCfg.autoFlowControl = cfc;
    uint8_t n = isotp::requestMulti(ep, reqBytes, reqLen, resps, 8,
                                    obdTimeoutMs(), 25, &obdCfg);
    if (n == 0) { dbg::println(F("ELM: NO DATA (no ECU response)")); reply("NO DATA"); return; }
    // vA22.0 (E5): display-layer filtering. A response is printed only if
    // it passes ATCRA (when set) AND is not ST-blocked. The ST pass list
    // is deliberately NOT applied here: ISO-TP responses are ISO 15765
    // frames, which bypass pass filters (only the block check applies).
    // The waitFrame() gate is untouched — blocked responses still consume
    // a reassembly slot, they just never print (Stage-1 tradeoff, stated
    // in the filtering edit list). If every response is ST-blocked, the
    // app gets NO DATA (a blocked request is not an empty prompt).
    // vA28.0 (N21): ATCRA-only filtering likewise yields NO DATA,
    // not an empty prompt — the vA17 waitFrame gate applies the
    // identical idMatch predicate, so an ATCRA-filtered response
    // never reaches this loop (requestMulti returns 0 first). The
    // printed == 0 && stBlocked == 0 fall-through to prompt() below
    // is therefore defensive code only; do not "fix" it based on the
    // old comment describing an empty-prompt behaviour that can no
    // longer occur.
    uint8_t printed = 0, stBlocked = 0;
    for (uint8_t i = 0; i < n; i++) {
        // Phase 9: ATCRA/ATCF/ATCM software RX filter (shared idMatch).
        if (canRxFilterSet &&
            !busfilter::idMatch(resps[i].senderId, canRxFilter, canRxMask))
            continue;
        {
            uint8_t msg[12]; uint8_t msgLen = 0;
            if (pd->ext) {
                msg[0] = (uint8_t)(resps[i].senderId >> 24);
                msg[1] = (uint8_t)(resps[i].senderId >> 16);
                msg[2] = (uint8_t)(resps[i].senderId >> 8);
                msg[3] = (uint8_t)resps[i].senderId;
                msgLen = 4;
            } else {
                msg[0] = (uint8_t)(resps[i].senderId >> 8);
                msg[1] = (uint8_t)resps[i].senderId;
                msgLen = 2;
            }
            for (uint8_t k = 0; k < resps[i].len && msgLen < sizeof(msg); k++)
                msg[msgLen++] = resps[i].data[k];
            if (!stBlockOnlyOk(msg, msgLen)) { stBlocked++; continue; }
        }
        dbg::hexBytes(F("ELM RX"), resps[i].senderId, resps[i].data, resps[i].len);
        uint8_t hdr[4]; uint8_t hdrLen = 0;
        if (pd->ext) {
            // 29-bit header echo: priority/type/target/source bytes.
            hdr[0] = (uint8_t)(resps[i].senderId >> 24);
            hdr[1] = (uint8_t)(resps[i].senderId >> 16);
            hdr[2] = (uint8_t)(resps[i].senderId >> 8);
            hdr[3] = (uint8_t)resps[i].senderId;
            hdrLen = 4;
        } else {
            hdr[0] = (uint8_t)(resps[i].senderId >> 8);
            hdr[1] = (uint8_t)resps[i].senderId;
            hdrLen = 2;
        }
        printDataLine(hdr, hdrLen, resps[i].data, resps[i].len);
        printed++;
    }
    if (printed == 0 && stBlocked > 0) reply("NO DATA");
    else prompt();
}

// ---- OBD-II over J1850 ----
void obdJ1850(const PDesc* pd, const uint8_t* reqBytes, uint8_t reqLen)
{
    (void)pd;
    if (!elmTxGate(reqBytes, reqLen)) return;  // Tier B B5
    uint8_t tx[16];
    // vA28.0 (N23): the driver refuses txLen + 1 > 16 (16 payload +
    // CRC = 17), so a 13-byte request (13 + 3 = 16 here) must already
    // answer '?' at the ELM layer instead of surfacing as NO DATA
    // ("no ECU answered") for a request the driver will refuse.
    // Header (3) + data + CRC must fit 16: reqLen + 4 > 16 refuses.
    if ((size_t)reqLen + 4 > sizeof(tx)) { reply("?"); return; }
    tx[0] = hdr1850[0]; tx[1] = hdr1850[1]; tx[2] = hdr1850[2];
    for (uint8_t i = 0; i < reqLen; i++) tx[3 + i] = reqBytes[i];
    uint8_t rx[32]; uint8_t rxLen = 0;
    // INFERRED timeout floor: J1850 ECUs can be slow; use max(ATST, 1s).
    uint16_t to = obdTimeoutMs() < 1000 ? 1000 : obdTimeoutMs();
    if (!j1850::transact(tx, (uint8_t)(reqLen + 3), rx, sizeof(rx), rxLen, to)) {
        reply("NO DATA");
        return;
    }
    // rx = header(3) + data (CRC stripped by driver).
    if (rxLen <= 3) { reply("NO DATA"); return; }
    // vA22.0 (E5, non-CAN): pass-then-block over header+data bytes
    // (INFERRED layout, edit-list D9). A filtered response is NO DATA,
    // matching the CAN all-blocked outcome.
    if (!stPassBlockOk(rx, rxLen, false)) { reply("NO DATA"); return; }
    printDataLine(rx, 3, rx + 3, (uint8_t)(rxLen - 3));
    prompt();
}

// ---- OBD-II over K-line (Phase 7) ----
void obdKline(const PDesc* pd, const uint8_t* reqBytes, uint8_t reqLen)
{
    if (!elmTxGate(reqBytes, reqLen)) return;  // Tier B B5
    uint8_t rx[80]; uint8_t rxLen = 0;
    // INFERRED timeout floor (like J1850): K-line ECUs can be slow.
    uint16_t to = obdTimeoutMs() < 1000 ? 1000 : obdTimeoutMs();
    bool ok;
    if (pd->num == 3) {
        // ISO 9141-2: [hdr0 hdr1 hdr2] + mode/PID + checksum.
        ok = kline::request9141(hdrKline, reqBytes, reqLen,
                                rx, sizeof(rx), rxLen, to);
    } else {
        // KWP2000: first request byte is the SID, rest is data.
        if (reqLen == 0) { reply("?"); return; }
        ok = kline::kwpService(reqBytes[0], reqBytes + 1,
                               (uint8_t)(reqLen - 1),
                               rx, sizeof(rx), rxLen, to);
    }
    // No `dbg::enabled` guard (vA5.0): the SD mirror is independent of
    // the USB flag — USB gating lives inside dbg::hexBytes.
    dbg::hexBytes(F("ELM KLINE RX"), 0, rx, rxLen);
    if (!ok || rxLen == 0) {
        dbg::println(F("ELM: NO DATA (K-line)"));
        reply("NO DATA");
        return;
    }
    // rx = header + data (checksum stripped by driver).
    // vA22.0 (E5, non-CAN): same pass-then-block rule as J1850 (D9).
    if (!stPassBlockOk(rx, rxLen, false)) { reply("NO DATA"); return; }
    if (rxLen <= 3) printDataLine(nullptr, 0, rx, rxLen);
    else printDataLine(rx, 3, rx + 3, (uint8_t)(rxLen - 3));
    prompt();
}

// Auto protocol detect: try 0100 in AUTO_ORDER. INFERRED order.
//
// Phase 12 hook: K-line probing (kline::probe()) belongs to the Phase 12
// auto-detection engine. K-line protocols are deliberately NOT in
// AUTO_ORDER — 5-baud/fast init is slow and transmits on the bus by
// construction, so it must not run as a side effect of ATSP0.
bool autoDetect()
{
    uint8_t probe[2] = { 0x01, 0x00 };
    // vA11.0 (A3-2): genuine ELM327 prints SEARCHING... while probing.
    Serial.print(F("SEARCHING...\r"));
    dbg::println(F("ELM: auto-detect start"));
    for (uint8_t i = 0; i < sizeof(AUTO_ORDER); i++) {
        uint8_t p = AUTO_ORDER[i];
        const PDesc* pd = findProto(p);
        if (!pd || (pd->isJ1850 && !j1850en)) continue;
        dbg::print(F("ELM: trying proto ")); dbg::print(p); dbg::println(F("..."));
        if (!busActivate(p)) continue;
        bool got = false;
        if (pd->isCan) {
            uint32_t txId = pd->ext ? 0x18DB33F1UL : 0x7DF;
            isotp::Endpoint ep{ &Can0, txId, 0, pd->ext };
            // vA17.0: same ATCRA pass-through as obdCan() — the
            // auto-detect probe's receive window is gated too.
            ep.rxFilterId = canRxFilter;
            ep.rxFilterMask = canRxMask;
            ep.rxFilterSet = canRxFilterSet;
            uint8_t r[8]; uint8_t rl = 0;
            got = isotp::request(ep, probe, 2, r, sizeof(r), rl, 500);
            // vA28.0 (N31b, minimal option): isotp::request()
            // truncates to respCap with no indication. The probe
            // only needs presence (got), so truncation cannot change
            // this outcome — but a reply filling the cap exactly
            // may be longer than 8 bytes, and that must be visible
            // rather than silently assumed complete.
            if (got && rl >= sizeof(r))
                dbg::println(F("ELM: probe response hit 8-byte cap (may be truncated)"));
            dbg::print(F("ELM: CAN probe ")); dbg::println(got ? F("GOT RESPONSE") : F("no response"));
        } else {
            uint8_t tx[5] = { hdr1850[0], hdr1850[1], hdr1850[2], 0x01, 0x00 };
            uint8_t rx[32]; uint8_t rl = 0;
            got = j1850::transact(tx, 5, rx, sizeof(rx), rl, 800);
            dbg::print(F("ELM: J1850 probe ")); dbg::println(got ? F("GOT RESPONSE") : F("no response"));
        }
        if (got) { protoNum = p; dbg::print(F("ELM: proto locked: ")); dbg::println(p); return true; }
    }
    busRelease();
    dbg::println(F("ELM: auto-detect FAILED (no ECU answered)"));
    return false;
}

bool ensureProtocol()
{
    if (activeProto != 0) return true;
    if (protoAuto) return autoDetect();
    return busActivate(protoNum);
}

// ---- AT command dispatch ----
void atCommand(const char* c)  // c = text after "AT", already uppercased
{
    // Two-char commands with numeric/on-off suffixes first.
    if (c[0] == 'Z' && c[1] == '\0') {           // ATZ: reset
        busRelease();
        begin();                                 // power-on defaults
        Serial.print(F("\rELM327 v1.5\r"));      // genuine \r\r> framing
        prompt();
        return;
    }
    if (c[0] == 'I' && c[1] == '\0') {
        // Build stamp (2026-10-13): the SHA goes on its OWN line AFTER the
        // standard response — app version parsers read only the first line.
        // FW_VERSION (2026-10-14) goes on the next line: human label first,
        // exact SHA second.
        Serial.print(F("ELM327 v1.5\r"));
        Serial.print(F(FW_VERSION));
        Serial.write('\r');
        Serial.print(F(FW_GIT_SHA));
        Serial.write('\r');
        prompt();
        return;
    }
    if (!strcmp(c, "@1")) { reply("M2-SuperB"); return; }  // device description
    if (c[0] == 'E' && (c[1] == '0' || c[1] == '1') && c[2] == '\0') {
        echoOn = (c[1] == '1'); reply("OK"); return;
    }
    if (c[0] == 'L' && (c[1] == '0' || c[1] == '1') && c[2] == '\0') {
        linefeed = (c[1] == '1'); reply("OK"); return;
    }
    if (c[0] == 'S' && (c[1] == '0' || c[1] == '1') && c[2] == '\0') {
        spaces = (c[1] == '1'); reply("OK"); return;
    }
    if (c[0] == 'H' && (c[1] == '0' || c[1] == '1') && c[2] == '\0') {
        headers = (c[1] == '1'); reply("OK"); return;
    }
    if (!strncmp(c, "SP", 2) && c[2] != '\0' && c[3] == '\0') {
        // ATSP n: n = 0-9, A, B, C, D (hex digit; D = SWCAN, vA23.0).
        // vA28.0 (M05): validate before mapping — punctuation between
        // '9' and 'A' (':', ';', '<', '=', '>', '?', '@') must not map
        // to protocols 3-9; only genuine hex digits select a protocol.
        char d = c[2];
        uint8_t n;
        if (d >= '0' && d <= '9') n = (uint8_t)(d - '0');
        else if (d >= 'A' && d <= 'D') n = (uint8_t)(10 + d - 'A');
        else { reply("?"); return; }
        if (d == '0') { protoAuto = true; protoNum = 0; busRelease(); reply("OK"); return; }
        const PDesc* pd = findProto(n);
        if (!pd || (pd->isJ1850 && !j1850en)) { reply("?"); return; }
        protoAuto = false; protoNum = n;
        busRelease();  // genuine ELM inits on next OBD command
        reply("OK");
        return;
    }
    if (!strncmp(c, "TP", 2) && c[2] != '\0' && c[3] == '\0') {
        // ATTP: try protocol (same parse as ATSP).
        // vA28.0 (M05): same validation as ATSP — ATTP must never
        // transmit a K-line init on a protocol selected by punctuation.
        char d = c[2];
        uint8_t n;
        if (d >= '0' && d <= '9') n = (uint8_t)(d - '0');
        else if (d >= 'A' && d <= 'D') n = (uint8_t)(10 + d - 'A');
        else { reply("?"); return; }
        const PDesc* pd = findProto(n);
        if (!pd || (pd->isJ1850 && !j1850en)) { reply("?"); return; }
        if (!busActivate(n)) { reply("NO DATA"); return; }
        protoAuto = false; protoNum = n;
        reply("OK");
        return;
    }
    if (!strncmp(c, "DP", 2) && c[2] == '\0') {  // ATDP
        if (!ensureProtocol()) { reply("NO DATA"); return; }
        reply(findProto(activeProto)->desc);
        return;
    }
    if (!strncmp(c, "DPN", 3) && c[3] == '\0') {  // ATDPN
        // Genuine: "A0" when protocol is AUTO and nothing connected yet
        // (2026-10-10: was "0", a deviation that can confuse app init).
        char s[3] = { (char)(protoNum < 10 ? '0' + protoNum : 'A' + protoNum - 10), '\0', '\0' };
        if (protoAuto && activeProto == 0) { s[0] = 'A'; s[1] = '0'; }
        else if (protoAuto && activeProto != 0) {
            uint8_t a = activeProto;
            s[0] = (char)(a < 10 ? '0' + a : 'A' + a - 10);
        }
        reply(s);
        return;
    }
    if (!strcmp(c, "RV")) {
        // vA11.0 (A3-1): real V_SENSE reading (was hardcoded "12.4V").
        // Genuine ELM327 format: one decimal, e.g. 12.6V.
        uint16_t mV = 0;
        modes::mmGetVoltageCb(mV);
        char vs[16];
        snprintf(vs, sizeof(vs), "%u.%uV", mV / 1000, (mV % 1000) / 100);
        reply(vs);
        return;
    }
    if (!strncmp(c, "AT", 2) && c[2] >= '0' && c[2] <= '2' && c[3] == '\0') {
        adaptive = (uint8_t)(c[2] - '0'); reply("OK"); return;  // stored only
    }
    if (!strncmp(c, "ST", 2) && c[2] != '\0') {
        // ATST hh: hex timeout in 4ms units (genuine, range 01..FF).
        // Tier A N23: ATST 00 is REJECTED with '?'. The old code stored
        // 0, and obdTimeoutMs() (= stSetting * 4) then became 0, which
        // isotp::requestMulti() treats as "use P2*" (5000 ms) — so
        // "ATST 00" silently meant the LONGEST wait, not "no wait".
        // No existing sim flow uses ATST 00 (checked), so rejecting it
        // breaks no tested flow. Note: the mm cfgSet path can still
        // store stSetting 0; that path keeps the 0 -> P2* mapping and
        // is called out here rather than silently changed.
        char* e; long v = strtol(c + 2, &e, 16);
        if (*e == '\0' && v >= 1 && v <= 255) { stSetting = (uint8_t)v; reply("OK"); }
        else reply("?");
        return;
    }
    if (!strncmp(c, "CAF", 3) && (c[3] == '0' || c[3] == '1') && c[4] == '\0') {
        // vA28.0 (N16): stored only, never read — no CAN formatting
        // change. Documented in PHASE2_NOTES.md; wiring a genuine CAF
        // semantic is a separate decision, not this entry.
        caf = (c[3] == '1'); reply("OK"); return;
    }
    if (!strncmp(c, "CFC", 3) && (c[3] == '0' || c[3] == '1') && c[4] == '\0') {
        cfc = (c[3] == '1'); reply("OK"); return;
    }
    if (!strcmp(c, "PB")) { reply("OK"); return; }  // protocol B options: accepted
    // vA28.0 (N16): accepted, but init still runs on the next OBD
    // command — there is no real bypass flag. Documented in
    // PHASE2_NOTES.md; a genuine bypass is a deferred decision.
    if (!strcmp(c, "BI")) { reply("OK"); return; }  // bypass init (accepted only)
    if (!strcmp(c, "PC")) { busRelease(); reply("OK"); return; }  // protocol close
    // vA23.0 F1: warm start must release first, exactly like ATZ
    // below — begin() alone clears swcanActive without releasing,
    // orphaning an acquired SWCAN (see busRelease()).
    if (!strcmp(c, "WS")) { busRelease(); begin(); reply("OK"); return; }  // warm start
    if (!strcmp(c, "AL")) { allowLong = true; reply("OK"); return; }
    if (!strcmp(c, "NL")) { allowLong = false; reply("OK"); return; }
    if (!strncmp(c, "SH", 2)) {
        // ATSH: set header.
        // Phase 9: the CAN header-override is now APPLIED (was
        // accepted-but-not-applied). Genuine ELM327 semantics:
        //  - CAN 11-bit protocols (6/8/B/C): up to 3 hex digits set the TX
        //    arbitration ID (e.g. ATSH 7E0).
        //  - CAN 29-bit protocols (7/9): up to 8 hex digits set the TX ID
        //    (e.g. ATSH 18DB33F1).
        //  - J1850/K-line: exactly 3 header bytes (INFERRED defaults
        //    68 6A F1). Phase 7: routes to the K-line header when a K-line
        //    protocol is selected (ATSP's protoNum wins; else active).
        const PDesc* apd = nullptr;
        if (protoNum != 0) apd = findProto(protoNum);
        else if (activeProto != 0) apd = findProto(activeProto);
        const char* h = c + 2;
        size_t hl = strlen(h);
        // vA23.0 Stage 1: SWCAN takes the 11-bit CAN path here (up to
        // 3 hex digits, cap 0x7FF) so ATSH on protocol D stores a TX
        // ID override for Stage 2 instead of corrupting the J1850
        // 3-byte header below. It transmits nothing in Stage 1.
        if (apd != nullptr && (apd->isCan || apd->isSwcan)) {
            char* e; unsigned long v = strtoul(h, &e, 16);
            uint32_t maxId = apd->ext ? 0x1FFFFFFFUL : 0x7FFUL;
            if (hl == 0 || hl > 8 || *e != '\0' || v > maxId) { reply("?"); return; }
            canTxIdOvr = (uint32_t)v;
            canTxIdSet = true;
            // vA22.0 (E8): header change recomputes auto filters when
            // auto mode is on (STN mode only — the tables are STN state).
            if (stnMode && stAutoFilter) stAutoInstall(apd->num);
            reply("OK");
            return;
        }
        uint8_t* hdr = (apd != nullptr && apd->isKline) ? hdrKline : hdr1850;
        if (hl == 6) {
            uint8_t b[3]; bool ok = true;
            for (uint8_t i = 0; i < 3; i++) {
                char tmp[3] = { h[2 * i], h[2 * i + 1], '\0' };
                char* e; long v = strtol(tmp, &e, 16);
                if (*e != '\0') ok = false; else b[i] = (uint8_t)v;
            }
            if (ok) {
                hdr[0] = b[0]; hdr[1] = b[1]; hdr[2] = b[2];
                // vA22.0 (E8): same auto recompute as the CAN path,
                // only when the header actually changed.
                if (stnMode && stAutoFilter && apd != nullptr)
                    stAutoInstall(apd->num);
            }
            reply(ok ? "OK" : "?");
        } else {
            // vA28.0 (M06): a malformed J1850/K-line ATSH (anything but
            // exactly 6 hex digits) must answer '?' like the CAN branch —
            // OK here used to leave the app believing a header was set
            // while the old header stayed in effect.
            reply("?");
        }
        return;
    }
    // Phase 9: ATCRA/ATCF/ATCM — CAN RX filter commands (genuine ELM327).
    // ATCRA/ATCF set the receive-address filter; ATCM sets the mask.
    // Applied in software on the RX display paths (monitor + OBD replies).
    if (!strncmp(c, "CRA", 3) || !strncmp(c, "CF", 2)) {
        const char* h = (c[1] == 'R') ? c + 3 : c + 2;  // CRA -> +3, CF -> +2
        char* e; unsigned long v = strtoul(h, &e, 16);
        size_t hl = strlen(h);
        if (hl == 0 || hl > 8 || *e != '\0' || v > 0x1FFFFFFFUL) { reply("?"); return; }
        canRxFilter = (uint32_t)v;
        if (canRxMask == 0) canRxMask = 0x1FFFFFFFUL;  // exact-ID default
        canRxFilterSet = true;
        // vA22.0 (E8/D3): setting the CAN hardware filter in STN mode
        // switches auto filtering off (STN mode only; ELM mode has no
        // ST tables for this to affect).
        if (stnMode) stAutoFilter = false;
        reply("OK");
        return;
    }
    if (!strncmp(c, "CM", 2)) {
        const char* h = c + 2;
        char* e; unsigned long v = strtoul(h, &e, 16);
        size_t hl = strlen(h);
        if (hl == 0 || hl > 8 || *e != '\0' || v > 0x1FFFFFFFUL) { reply("?"); return; }
        canRxMask = (uint32_t)v;
        canRxFilterSet = (v != 0) || canRxFilterSet;
        if (v == 0) canRxFilterSet = false;  // mask 0 = accept all = filter off
        if (stnMode) stAutoFilter = false;  // vA22.0 (E8/D3), as above
        reply("OK");
        return;
    }
    // Phase 9: remaining high-value v1.5-era AT commands (parity gaps).
    if (!strcmp(c, "FI")) {
        // ATFI: fast init (KWP2000). Runs on the K-line when acquired.
        if (!ensureProtocol()) { reply("NO DATA"); return; }
        const PDesc* fpd = findProto(activeProto);
        if (fpd == nullptr || !fpd->isKline) { reply("?"); return; }
        // ATFI uses the current ATIIA target address (M31 follow-up:
        // initFast() with no argument would fall back to the driver's
        // stale tgtAddr, not isoInitAddr).
        reply(kline::initFast(isoInitAddr) ? "OK" : "NO DATA");
        return;
    }
    if ((c[0] == 'K' && c[1] == 'W' && (c[2] == '0' || c[2] == '1') && c[3] == '\0')) {
        // ATKW (Item 2.1): store AND push to the driver, so a mid-session
        // change takes effect on the next init (begin() and cfgSet do
        // the same push). ATKW0 = keyword verification off: any present
        // keyword pair is accepted on init. ATKW1 (default) = only the
        // known pairs in kline.cpp are accepted.
        kwCheck = (c[2] == '1');
        kline::setKwCheck(kwCheck);
        reply("OK"); return;
    }
    if (!strncmp(c, "IIA", 3)) {
        // ATIIA hh: ISO init address (KWP target address).
        const char* h = c + 3;
        if (strlen(h) != 2) { reply("?"); return; }
        char tmp[3] = { h[0], h[1], '\0' };
        char* e; long v = strtol(tmp, &e, 16);
        if (*e != '\0') { reply("?"); return; }
        isoInitAddr = (uint8_t)v;
        reply("OK");
        return;
    }
    if (!strncmp(c, "IB", 2)) {
        // Tier A M33 (ATIB, minimum honest fix): ATIB48/96 are answered
        // '?' — NOT "OK" — because the K-line UARTs never actually run
        // at 4800/9600: kline::acquire(), initSlow() and initFast() all
        // hardcode KLINE_BAUD 10400, and an ELM-side re-begin here would
        // be overwritten by the init that busActivate() runs immediately
        // afterwards, so there is no clean wiring inside this patch's
        // file set (kline.* is out of scope). ATIB10 still answers OK:
        // 10400 is the baud already in use, so that answer is true, not
        // a stored fiction. isoBaud is left untouched on rejection, so
        // cfgGet never reports a baud the bus is not running at because
        // of an AT command (the mm cfgSet path can still store other
        // values — see the isoBaud declaration comment).
        const char* h = c + 2;
        if (!strcmp(h, "10")) { isoBaud = 10400; reply("OK"); }
        else reply("?");
        return;
    }
    if (!strncmp(c, "SW", 2)) {
        // ATSW hh: wakeup interval multiplier (stored; INFERRED use).
        const char* h = c + 2;
        if (strlen(h) != 2) { reply("?"); return; }
        char tmp[3] = { h[0], h[1], '\0' };
        char* e; long v = strtol(tmp, &e, 16);
        if (*e != '\0') { reply("?"); return; }
        wakeupMult = (uint8_t)v;
        reply("OK");
        return;
    }
    if (!strncmp(c, "WM", 2)) {
        // ATWM: set wakeup message (stored hex bytes; INFERRED use).
        const char* h = c + 2;
        size_t hl = strlen(h);
        if (hl == 0 || (hl & 1) || hl > 16) { reply("?"); return; }
        wakeupLen = 0;
        for (size_t i = 0; i < hl; i += 2) {
            char tmp[3] = { h[i], h[i + 1], '\0' };
            char* e; long v = strtol(tmp, &e, 16);
            if (*e != '\0') { reply("?"); return; }
            wakeupMsg[wakeupLen++] = (uint8_t)v;
        }
        reply("OK");
        return;
    }
    if (!strcmp(c, "RD")) {
        // ATRD: read one available CAN frame (INFERRED: ATMA with 1 frame).
        // vA11.0: bounded 2000 ms wait — no traffic answers NO DATA instead
        // of hanging until interrupted (INFERRED timeout value).
        if (!ensureProtocol()) { reply("NO DATA"); return; }
        const PDesc* rpd = findProto(activeProto);
        // vA23.0 Stage 1: ATRD is a monitor variant (1 frame, 2 s
        // timeout), so it follows the monitor branch for SWCAN too —
        // NO DATA on timeout, not '?'.
        if (rpd == nullptr || !(rpd->isCan || rpd->isSwcan)) { reply("?"); return; }
        monitor(0, false, 1, 2000);
        return;
    }
    if (c[0] == 'A' && c[1] == 'R' && (c[2] == '0' || c[2] == '1') && c[3] == '\0') {
        // ATAR (D4b, documented exception — NO behaviour change).
        // This architecture always receives: ISO-TP reassembly, the
        // monitors, and the mm channel all depend on unsolicited RX,
        // so there is no honest "off" that maps onto the receive path.
        // The suppress-printing alternative (option a) was rejected as
        // a footgun: an app that sets ATAR0 then reads PIDs would get
        // silence and conclude the adapter died. autoRx is therefore
        // stored (and reset by ATZ) but deliberately never read.
        autoRx = (c[2] == '1'); reply("OK"); return;
    }
    // ATPPS first: the summary form ("PPS" after the AT strip) must NOT
    // be swallowed by the generic "PP" prefix branch below.
    if (!strcmp(c, "PPS")) {
        // ATPP summary (Item 2.3): one line per parameter, "PP XX ON : YY".
        // This is this firmware's table format, not a verbatim genuine
        // ATPPS transcript.
        for (uint8_t i = 0; i < 0x20; i++) {
            Serial.print(F("PP "));
            printHex2(i);
            Serial.print(ppOn[i] ? F(" ON : ") : F(" OFF : "));
            printHex2(ppVal[i]);
            endLine();
        }
        prompt();
        return;
    }
    if (!strncmp(c, "PP", 2)) {
        // ATPP (Item 2.3, bounded). Token format: handleLine() strips
        // ALL spaces/tabs and uppercases before atCommand(), so the
        // spaced genuine forms arrive collapsed: "ATPP xx ON" ->
        // "PPXXON", "ATPP xx OFF" -> "PPXXOFF", "ATPP xx SV yy" ->
        // "PPXXSVYY", "ATPP ALL ON" -> "PPALLON", "ATPP ALL OFF" ->
        // "PPALLOFF". Accepted forms only; anything else (bad hex,
        // malformed form, index outside 0x00-0x1F, bare "PP") answers
        // '?'. NO PP is wired to behaviour in this step: ON/OFF set
        // ppOn (value unchanged), SV sets ppVal (ppOn unchanged), ALL
        // sets every ppOn (values unchanged). The table is real
        // settable/readable state only (set, read back via ATPPS,
        // reset by ATZ); it stays out of the mm cfg blob.
        size_t n = strlen(c);
        if (!strcmp(c, "PPALLON")) {
            for (uint8_t i = 0; i < 0x20; i++) ppOn[i] = true;
            reply("OK"); return;
        }
        if (!strcmp(c, "PPALLOFF")) {
            for (uint8_t i = 0; i < 0x20; i++) ppOn[i] = false;
            reply("OK"); return;
        }
        // Indexed forms need at least "PP" + 2 hex digits.
        if (n < 4) { reply("?"); return; }
        char tmp[3] = { c[2], c[3], '\0' };
        char* e; long v = strtol(tmp, &e, 16);
        if (*e != '\0' || v < 0 || v > 0x1F) { reply("?"); return; }
        uint8_t idx = (uint8_t)v;
        const char* rest = c + 4;
        if (!strcmp(rest, "ON")) { ppOn[idx] = true; reply("OK"); return; }
        if (!strcmp(rest, "OFF")) { ppOn[idx] = false; reply("OK"); return; }
        if (strlen(rest) == 4 && rest[0] == 'S' && rest[1] == 'V') {
            char tmp2[3] = { rest[2], rest[3], '\0' };
            char* e2; long v2 = strtol(tmp2, &e2, 16);
            if (*e2 != '\0') { reply("?"); return; }
            ppVal[idx] = (uint8_t)v2;
            reply("OK"); return;
        }
        reply("?"); return;
    }
    // vA23.0 F1: set defaults releases first, like ATZ/ATWS — see above.
    if (!strcmp(c, "D")) { busRelease(); begin(); reply("OK"); return; }  // set defaults
    if (!strcmp(c, "M")) {
        // ATM (D6, documented exception — NO behaviour change, NO
        // persistence). Settings are deliberately session-scoped: ATZ
        // resets to defaults, apps re-send their full init string every
        // connect, and persisting would mean internal-flash writes
        // governed by docs/FLASH_WRITE_POLICY.md plus a decision on
        // what ATZ means under memory-on. Neither is decided, so ATM
        // stays accepted-but-not-persisting: nothing is saved, and
        // ATZ still restores the documented power-on defaults.
        reply("OK"); return;
    }
    // vA22.0 (review m1): ATMA in STN mode is pass-all like STMA
    // (stAll=stnMode); in ELM mode stnMode is false, so ATMA is
    // exactly as before. ATMR/ATMT keep node + ATCRA (see monitor()).
    if (!strcmp(c, "MA")) { monitor(0, false, -1, 0, stnMode); return; }
    if (!strncmp(c, "MR", 2) || !strncmp(c, "MT", 2)) {
        // ATMR hh / ATMT hh: monitor with ID filter (INFERRED simplification:
        // CAN 11-bit ID filter, J1850 first-header-byte filter).
        // vA16.0 (E2): bare ATMR/ATMT answers '?' — genuine v1.5 requires
        // the hh byte; strtol("") silently yielded filter 0, a monitor
        // that only matches CAN ID 0 and sits silent.
        if (c[2] == '\0') { reply("?"); return; }
        char* e; long v = strtol(c + 2, &e, 16);
        if (*e != '\0' || v < 0 || v > 0x1FFFFFFF) { reply("?"); return; }
        monitor((uint32_t)v, true, -1);
        return;
    }
    reply("?");  // unknown AT command (genuine ELM327)
}

// ---- monitor (ATMA/MR/MT; STN: STM/STMA/STMR/STMT) ----
// maxFrames < 0 = run until interrupted (genuine ELM327); >= 0 = auto-exit
// after that many frames (STN STM [n] / STMA [n], FRPM §8.9).
// timeoutMs > 0 = give up after this long with no frames (vA11.0, ATRD).
// D6-4: end-of-session line for STN monitor sessions (no-op in ELM mode).
void stnMonEnd(int32_t shown, const __FlashStringHelper* reason)
{
    if (!stnMode) return;
    dbg::print(F("[stn] monitor end: "));
    dbg::print((uint32_t)shown);
    dbg::print(F(" frames, "));
    dbg::println(reason);
}

void monitor(uint32_t filterId, bool useFilter, int32_t maxFrames,
             uint32_t timeoutMs, bool stAll)
{
    // vA22.0 (E6/E7): ST filter application in this loop.
    // - stAll (STMA, and ATMA in STN mode): skip ST checks AND the
    //   ATCRA check. The tables are never mutated during the session,
    //   so there is nothing to restore on exit — "restore" is
    //   automatic, which removes the leak-every-exit-path bug class
    //   entirely.
    // - useFilter (node sessions ATMR/ATMT/STMR/STMT): skip ST checks,
    //   keep the node filter and ATCRA as before.
    // - otherwise (STM, ATMA in ELM mode, ATRD): apply ST checks,
    //   then ATCRA.
    // In ELM mode the ST tables are empty (begin() clears them), so
    // the ST checks are no-ops there and ELM behaviour is unchanged.
    if (!ensureProtocol()) { reply("NO DATA"); return; }
    const PDesc* pd = findProto(activeProto);
    // STCMM 0 (Phase 4): silent monitoring — SAM3X listen-only mode
    // (CAN_MR_ABM via due_can's enable_autobaud_listen_mode()). The
    // controller transmits nothing: no ACKs, no error frames. Restored on
    // every exit path below. INFERRED on silicon (no bench); the ACK
    // suppression is a controller feature (due_can.cpp:530-534), not
    // something firmware can do per-frame.
    bool silent = (stnMode && stCmm == 0 && pd->isCan);
    if (silent) {
        Can0.enable_autobaud_listen_mode();
        silentpins::enter(0);  // HSC_S HIGH: transceiver-level silence (F-2)
    }
    // vA23.0 Stage 1: SWCAN monitor sessions are ALWAYS listen-only,
    // independent of STCMM (STCMM is CAN-transceiver silence; it does
    // not touch the MCP2515). busActivate(D) already acquired in
    // listen-only, but the session re-asserts it here and restores the
    // pre-session flag on every exit below, so a monitor session can
    // never leave the shared swcan listen-only flag changed.
    bool swcanMon = pd->isSwcan;
    bool swcanPrevLo = false;
    if (swcanMon) {
        swcanPrevLo = swcan::listenOnly();
        swcan::setListenOnly(true);
        // vA23.0 F7 (debug channel only — never the app stream):
        // the SWCAN monitor bypasses the shared busfilter table
        // (see the SWCAN branch below), so a stale entry cannot
        // silently hide frames. Say so when the table is non-empty.
        if (busfilter::count() > 0) {
            dbg::print(F("[elm] SWCAN monitor bypasses shared busfilter ("));
            dbg::print((uint32_t)busfilter::count());
            dbg::println(F(" entries) — CAN-monitor parity"));
        }
    }
    // D6-4: STN monitor sessions are logged (AT sessions are not).
    if (stnMode) {
        dbg::print(F("[stn] monitor start ("));
        if (useFilter) {
            dbg::print(F("filter=0x"));
            dbg::print(filterId, HEX);
        } else {
            dbg::print(F("all frames"));
        }
        if (maxFrames >= 0) {
            dbg::print(F(", count="));
            dbg::print((uint32_t)maxFrames);
        } else {
            dbg::print(F(", until break"));
        }
        dbg::println(F(")"));
    }
    int32_t shown = 0;
    uint32_t monStart = millis();  // vA11.0: bounded wait for ATRD
    for (;;) {
        // vA5.0: pump the SD log inside the monitor loop. ATMA never
        // returns, so without this the flight recorder would stop
        // draining (queue fills, then drops) during a monitor session.
        // tick() is bounded (drain budget, open backoff, edge-only
        // mount), so it cannot starve the monitor loop.
        sdlog::tick();
#ifndef SIM_M2
        // vA30.0 watchdog fix F2 (M1 wording): monitor() never
        // returns to the main loop during a session, so a
        // main-loop-only kick would false-reset every ATMA/STMA
        // session longer than ~16 s. The PREVIOUS iteration
        // completed the break/timeout/bus exit checks and pumped
        // the log, so reaching this line again is genuine liveness
        // proof, not a pet inside a blind wait. Frame drains below
        // kick every 32 drained frames (R2), so a flood cannot
        // starve this kick either.
        watchdogReset();
#endif
        linklog::tick(millis());  // vA18.0 (D9): quiet/summary pump —
                                  // monitor() can outlive the manager loop
                                  // for a whole session, same argument.
        // mm-channel divert first: control frames must not stop the monitor.
        while (Serial.available() > 0) {
            uint8_t b = Serial.read();
            if (mmBinActive) {
                if (mm::feedByte(b)) mmBinActive = false;
                continue;
            }
            sawF1Expire();  // vA27.0 (C02)
            if (b == mm::SYNC && !sawF1) { sawF1 = true; sawF1At = millis(); continue; }
            if (sawF1) {
                sawF1 = false;
                if (b == mm::CMD_MULTIMODE) { mm::reset(); mmBinActive = true; continue; }
                if (b == mm::SYNC) { sawF1 = true; sawF1At = millis(); continue; }
            }
            // Any other received character stops the monitor (genuine ELM327).
            //
            // vA16.0 (E1): drain the rest of the interrupting line before
            // returning. Without this, the tail of the line that broke the
            // monitor (e.g. "TI" from a breaking "ATI\r") is parsed by
            // pumpByte() as a phantom command and every later reply shifts
            // one exchange (the ATMR cascade, B2 oracle 2026-10-18).
            // Drained bytes are DISCARDED — never fed to the line parser.
            // mm-channel bytes inside the drain keep their divert handling:
            // they are control traffic, not break material. The drain ends
            // at CR/LF, at 96 bytes, or after 50 ms without a new byte
            // (INFERRED grace for bytes still in flight over BT/USB — a
            // lone keypress with no CR costs one 50 ms wait, never a hang).
            {
                uint32_t lastByte = millis();
                uint8_t drained = 0;
                bool lineDone = false;
                while (!lineDone) {
                    while (Serial.available() > 0 && drained < 96) {
                        uint8_t d = (uint8_t)Serial.read();
                        drained++;
                        lastByte = millis();
                        if (mmBinActive) {
                            if (mm::feedByte(d)) mmBinActive = false;
                            continue;
                        }
                        sawF1Expire();  // vA27.0 (C02)
                        if (d == mm::SYNC && !sawF1) { sawF1 = true; sawF1At = millis(); continue; }
                        if (sawF1) {
                            sawF1 = false;
                            if (d == mm::CMD_MULTIMODE) { mm::reset(); mmBinActive = true; continue; }
                            if (d == mm::SYNC) { sawF1 = true; sawF1At = millis(); continue; }
                        }
                        if (d == '\r' || d == '\n') { lineDone = true; break; }
                    }
                    if (drained >= 96) break;
                    if ((uint32_t)(millis() - lastByte) >= 50) break;
                }
            }
            // No monitor-era byte state may leak into the next line: a SYNC
            // just before the break would otherwise arm the F1 sequence for
            // pumpByte(), and a partial line is meaningless after a
            // swallowed command (Grok audit amendments to E1).
            sawF1 = false; sawF1At = 0;
            linePos = 0; lineOverflow = false;
            if (silent) { Can0.disable_autobaud_listen_mode(); silentpins::exit(0); }
            if (swcanMon) swcan::setListenOnly(swcanPrevLo);
            stnMonEnd(shown, F("user break"));
            reply("STOPPED");
            return;
        }
        // vA11.0 (A3-3): bounded wait — ATRD with no traffic answers
        // NO DATA instead of spinning until the user interrupts.
        // Documented INFERRED (genuine ATRD semantics are unclear).
        // vA12.0 (review): reply() already ends with prompt() — no extra.
        if (timeoutMs > 0 && (uint32_t)(millis() - monStart) >= timeoutMs) {
            if (silent) { Can0.disable_autobaud_listen_mode(); silentpins::exit(0); }
            if (swcanMon) swcan::setListenOnly(swcanPrevLo);
            stnMonEnd(shown, F("timeout, no frames"));
            reply("NO DATA");
            return;
        }
        // vA28.0 (M10): bus-validity recheck every turn. mm callbacks
        // run inside the divert pump above, so a GUI ELM protocol
        // change (cfgSet -> busRelease) or a GUI J1850 disable
        // (j1850::release) mid-session must end the monitor promptly
        // with NO DATA instead of spinning on a disabled bus. SWCAN
        // keeps its own in-branch acquired() check below (it also
        // covers the recover()-failure case); the restore discipline
        // here matches the break/timeout exits.
        {
            bool busOk = true;
            if (pd->isCan) busOk = canActive && activeProto != 0;
            else if (pd->isJ1850) busOk = j1850::acquired();
            else if (!pd->isSwcan) busOk = kline::acquired();
            if (!busOk) {
                if (silent) { Can0.disable_autobaud_listen_mode(); silentpins::exit(0); }
                if (swcanMon) swcan::setListenOnly(swcanPrevLo);
                stnMonEnd(shown, F("bus released"));
                reply("NO DATA");
                return;
            }
        }
        if (pd->isCan) {
            uint16_t drainN = 0;
            while (Can0.available() > 0) {
                CAN_FRAME f;
                Can0.read(f);
#ifndef SIM_M2
                // vA30.0 R2: a flooded bus drains slower than it
                // arrives (Bee link 115200 vs 500k CAN), so this
                // loop can run for a whole session without reaching
                // the loop-top kick. Every 32 drained frames is
                // progress (the frame left the RX ring); a wedged
                // read never reaches the next count.
                if (++drainN % 32 == 0) watchdogReset();
#endif
                busstat::noteRx(busstat::Bus::CAN_BUS0, f.length);
                // vA22.0 (E6): ST pass/block/FC check first, for STM
                // sessions and ATMA in ELM mode only (node sessions and
                // stAll sessions skip it, above).
                if (!stAll && !useFilter) {
                    uint8_t msg[12]; uint8_t msgLen = 0;
                    if (f.extended) {
                        msg[0] = (uint8_t)(f.id >> 24);
                        msg[1] = (uint8_t)(f.id >> 16);
                        msg[2] = (uint8_t)(f.id >> 8);
                        msg[3] = (uint8_t)f.id;
                        msgLen = 4;
                    } else {
                        msg[0] = (uint8_t)(f.id >> 8);
                        msg[1] = (uint8_t)f.id;
                        msgLen = 2;
                    }
                    for (uint8_t k = 0; k < f.length && msgLen < sizeof(msg); k++)
                        msg[msgLen++] = f.data.bytes[k];
                    if (!stPassBlockOk(msg, msgLen, true)) continue;
                }
                // Phase 6: the monitor's single-ID filter goes through the
                // shared idMatch() primitive (one implementation, not a
                // second copy of mask logic).
                if (useFilter &&
                    !busfilter::idMatch(f.id, filterId,
                                        pd->ext ? 0x1FFFFFFFUL : 0x7FFUL))
                    continue;
                // Phase 9: ATCRA/ATCF/ATCM filter also applies in monitor
                // (except stAll sessions, which suspend it — E7/D6).
                if (!stAll && canRxFilterSet &&
                    !busfilter::idMatch(f.id, canRxFilter, canRxMask))
                    continue;
                uint8_t hdr[4]; uint8_t hl = 0;
                if (pd->ext) {
                    hdr[0] = (uint8_t)(f.id >> 24); hdr[1] = (uint8_t)(f.id >> 16);
                    hdr[2] = (uint8_t)(f.id >> 8); hdr[3] = (uint8_t)f.id; hl = 4;
                } else { hdr[0] = (uint8_t)(f.id >> 8); hdr[1] = (uint8_t)f.id; hl = 2; }
                printDataLine(hdr, hl, f.data.bytes, f.length);
                if (maxFrames >= 0 && ++shown >= maxFrames) {
                    if (silent) { Can0.disable_autobaud_listen_mode(); silentpins::exit(0); }
                    stnMonEnd(shown, F("count reached"));
                    prompt();  // auto-exit: back to prompt, not STOPPED (FRPM)
                    return;
                }
            }
        } else if (pd->isJ1850) {
            uint8_t buf[32]; uint8_t n = 0;
            uint16_t drainN = 0;
            while (j1850::pollFrame(buf, sizeof(buf), n)) {
#ifndef SIM_M2
                if (++drainN % 32 == 0) watchdogReset();  // vA30.0 R2
#endif
                // vA22.0 (E6, non-CAN): pass-then-block over frame bytes
                // (D9), STM sessions and ATMA in ELM mode only;
                // node/stAll sessions skip it, matching CAN above.
                if (!stAll && !useFilter &&
                    !stPassBlockOk(buf, n, false))
                    continue;
                // vA28.0 (M08): node sessions (ATMR/ATMT/STMR/STMT)
                // finally apply the single-ID filter here, as the CAN
                // branch does — first header byte, mask 0xFF. Before
                // this, ATMR on J1850 printed the whole bus.
                if (useFilter &&
                    (n < 1 || !busfilter::idMatch(buf[0], filterId, 0xFFUL)))
                    continue;
                printDataLine(nullptr, 0, buf, n);
                if (maxFrames >= 0 && ++shown >= maxFrames) {
                    stnMonEnd(shown, F("count reached"));
                    prompt();
                    return;
                }
            }
        } else if (pd->isSwcan) {
            // vA23.0 Stage 1 (monitor-only): drain MCP2515 frames via
            // swcan::getFrame(). That call ALREADY feeds busstat::noteRx
            // and the CRTD tap — do NOT count RX here or every SWCAN
            // frame counts twice (same rule as Gateway's SWCAN leg).
            // vA23.0 F7: the drain passes bypassFilter=true, so the
            // shared Phase-6 busfilter table does NOT gate this
            // branch — exactly like Can0.read() in the CAN branch
            // above, which has no such gate. A stale table entry left
            // from a MITM/Gateway session could otherwise make a
            // Stage-1 Bolt field test show zero SWCAN frames with no
            // indication to the ELM user. The table itself is NOT
            // cleared (other modes keep their filters; Gateway/M2RET
            // still gate through it), and this branch still applies
            // its own ATCRA and ST filters below. No frame is ever
            // transmitted from this branch; the controller is in
            // listen-only for the whole session (see swcanMon above).
            // ST filtering treats SWCAN as non-CAN (pass-then-block
            // over ID+data bytes): there is no verified SWCAN
            // flow-control range, so the CAN FC-bypass rule must not
            // apply here (see stAutoInstall(D)). Node sessions keep
            // their single-ID filter (11-bit: mask 0x7FF, pd->ext is
            // always false for D) and ATCRA, exactly like the CAN branch.
            swcan::poll();  // MCP2515 health + bus-off (no-op in sim)
            // vA23.0 R3: recover() failure is terminal-by-design
            // (see swcan.h: the bus is released, poll() becomes a
            // permanent no-op, and no caller re-acquires — a later
            // mode re-entry re-acquires; there is deliberately no
            // unbounded re-acquire loop). Before this check an
            // unlimited ATMA session spun silently forever after
            // such a release: no frames, no error. Exit with
            // NO DATA instead, on the same restore discipline as
            // the break/timeout exits (swcanPrevLo restore is a
            // flag-only no-op once released, but keep it for
            // symmetry). ATRD already timed out on its own, but
            // this check makes it answer NO DATA promptly at the
            // next loop turn instead of waiting out its 2 s.
            if (!swcan::acquired()) {
                dbg::println(F("[elm] SWCAN monitor: bus released mid-session -> NO DATA"));
                if (swcanMon) swcan::setListenOnly(swcanPrevLo);
                stnMonEnd(shown, F("bus released"));
                reply("NO DATA");
                return;
            }
            CAN_FRAME f;
            uint16_t drainN = 0;
            while (swcan::getFrame(f, nullptr, true)) {
#ifndef SIM_M2
                if (++drainN % 32 == 0) watchdogReset();  // vA30.0 R2
#endif
                if (!stAll && !useFilter) {
                    uint8_t msg[12]; uint8_t msgLen = 0;
                    if (f.extended) {
                        msg[0] = (uint8_t)(f.id >> 24);
                        msg[1] = (uint8_t)(f.id >> 16);
                        msg[2] = (uint8_t)(f.id >> 8);
                        msg[3] = (uint8_t)f.id;
                        msgLen = 4;
                    } else {
                        msg[0] = (uint8_t)(f.id >> 8);
                        msg[1] = (uint8_t)f.id;
                        msgLen = 2;
                    }
                    for (uint8_t k = 0; k < f.length && msgLen < sizeof(msg); k++)
                        msg[msgLen++] = f.data.bytes[k];
                    if (!stPassBlockOk(msg, msgLen, false)) continue;
                }
                if (useFilter &&
                    !busfilter::idMatch(f.id, filterId, 0x7FFUL))
                    continue;
                if (!stAll && canRxFilterSet &&
                    !busfilter::idMatch(f.id, canRxFilter, canRxMask))
                    continue;
                uint8_t hdr[4]; uint8_t hl = 0;
                if (f.extended) {
                    hdr[0] = (uint8_t)(f.id >> 24); hdr[1] = (uint8_t)(f.id >> 16);
                    hdr[2] = (uint8_t)(f.id >> 8); hdr[3] = (uint8_t)f.id; hl = 4;
                } else { hdr[0] = (uint8_t)(f.id >> 8); hdr[1] = (uint8_t)f.id; hl = 2; }
                printDataLine(hdr, hl, f.data.bytes, f.length);
                if (maxFrames >= 0 && ++shown >= maxFrames) {
                    if (swcanMon) swcan::setListenOnly(swcanPrevLo);
                    stnMonEnd(shown, F("count reached"));
                    prompt();  // auto-exit: back to prompt, not STOPPED (FRPM)
                    return;
                }
            }
        } else {
            // Phase 7: K-line monitor. pollRx() assembles frames from the
            // UART by inter-byte gap; pollFrame() honors the shared filter
            // table (Phase 6 pattern).
            kline::pollRx();
            uint8_t buf[80]; uint8_t n = 0;
            uint16_t drainN = 0;
            while (kline::pollFrame(buf, sizeof(buf), n)) {
#ifndef SIM_M2
                if (++drainN % 32 == 0) watchdogReset();  // vA30.0 R2
#endif
                // vA22.0 (E6, non-CAN): same rule as J1850 above (D9).
                if (!stAll && !useFilter &&
                    !stPassBlockOk(buf, n, false))
                    continue;
                // vA28.0 (M08): node filter on K-line, same shape as
                // J1850 above — received frame layout is [fmt tgt src
                // ...] (INFERRED layout, kline.cpp), so the node is
                // the source byte, buf[2], mask 0xFF.
                if (useFilter &&
                    (n < 3 || !busfilter::idMatch(buf[2], filterId, 0xFFUL)))
                    continue;
                printDataLine(nullptr, 0, buf, n);
                if (maxFrames >= 0 && ++shown >= maxFrames) {
                    stnMonEnd(shown, F("count reached"));
                    prompt();
                    return;
                }
            }
        }
    }
}

// ---- STN extension (Phase 4) ----
// STN mode = this ELM core with ST-command parsing enabled. Genuine STN
// chips are ELM327 supersets (FRPM: "fully compatible with the ELM327 AT
// command set"), so every AT command above keeps working; the commands
// below are the extension. Semantics are from the OBDLink Family Reference
// and Programming Manual (FRPM Rev E, 2025-01-10) and the STN11XX datasheet
// Rev B (2009-12-04). Anything not verifiable there answers '?' — the
// subset boundary is documented in docs/PHASE4_NOTES.md.
bool stnMode = false;

// STN device identity (FRPM §8.4: STI -> "STN<device_id> vX.Y.Z",
// STDI -> "<device_name> rX.Y"). INFERRED: tools detect STN capability by
// the "STN" prefix (measured on a real OBDLink MX+: STI -> "STN2255
// v5.12.4", STDI -> "OBDLink MX+ r3.1.3"); the version string here is ours.
uint8_t stCmm = 0;      // STCMM: 0=rx-only/silent (default), 1=normal node,
                        // 2=rx error frames too (not supported on SAM3X)
uint8_t stCaf = 0;      // STCAF addressing format (0=normal; wired into
                        // stpxExec, Tier A M32, unless STPX x: overrides)
uint8_t stCafTt = 0;    // STCAF target-address extension byte
bool stSegRx = false;   // STCSEGR (stored only — see stpxExec note: the
                        // STPX RX loop is raw frames, not isotp
                        // reassembly, so RX segmentation has nothing
                        // to gate there; deferred, see final report)
bool stSegTx = false;   // STCSEGT (wired into stpxExec, Tier A M32, but
                        // only once explicitly set — see stSegTxSet)
bool stSegTxSet = false;  // true once the app has sent STCSEGT at all.
                        // The pre-fix default was "always segment", and
                        // stSegTx powers on false, so applying the flag
                        // blindly would refuse every multi-frame STPX
                        // by default. Only an explicit STCSEGT 0 refuses.
uint16_t stCstmMs = 0;  // STCSTM STmin offset, ms (wired into stpxExec's
                        // Config.stMin, Tier A M32 — see the ambiguity
                        // note there about advertised vs sender pacing)
uint16_t stCtorFc = 75, stCtorCf = 150;  // STCTOR timeouts, ms (FRPM
                        // defaults; wired into stpxExec, Tier A M32)

struct StFcPair { uint32_t tx; uint32_t rx; };
StFcPair stFcPairs[4];
uint8_t nStFcPairs = 0;

// ---- vA22.0: ST filtering family (FRPM §8.10/§11, edit list) ----
// Three separate tables, not the shared busfilter table: busfilter's
// accept() is OR pass-all semantics shared with MITM, while ST filtering
// needs per-type lists with pass-then-block ordering and a separate
// flow-control classifier. Tables are RAM-only (flash-write policy:
// no profile/flash writes, like stFcPairs). Caps are this list's
// decision (D7): 8 per type; over-cap adds reply OUT OF MEMORY.
// Empty pass list = pass-all (D1); empty block/FC lists = block-none /
// no classification (raw path). stAutoFilter defaults true on begin().
struct StFilter { uint8_t pat[5]; uint8_t mask[5]; uint8_t len; };
constexpr uint8_t ST_MAX_FILTERS = 8;
StFilter stPass[ST_MAX_FILTERS];
uint8_t nStPass = 0;
StFilter stBlock[ST_MAX_FILTERS];
uint8_t nStBlock = 0;
StFilter stFc[ST_MAX_FILTERS];
uint8_t nStFc = 0;
bool stAutoFilter = true;

void stSetFilter(StFilter& f, const uint8_t* pat, const uint8_t* mask,
                 uint8_t len)
{
    for (uint8_t i = 0; i < 5; i++) {
        f.pat[i] = (i < len) ? pat[i] : 0;
        f.mask[i] = (i < len) ? mask[i] : 0;
    }
    f.len = len;
}

void stClearTables(bool clearPass, bool clearBlock, bool clearFc)
{
    if (clearPass) nStPass = 0;
    if (clearBlock) nStBlock = 0;
    if (clearFc) nStFc = 0;
}

// Byte-array match, MSB-first. A message shorter than the filter never
// matches. A mask byte of 00 means "ignore this byte" — this is NOT
// busfilter::idMatch(), whose mask == 0 shortcut means "accept all".
// Reusing idMatch here would make a mask-00 byte pass everything.
bool stMatchBytes(const uint8_t* msg, uint8_t msgLen,
                  const uint8_t* pat, const uint8_t* mask, uint8_t len)
{
    if (len == 0 || msgLen < len) return false;
    for (uint8_t i = 0; i < len; i++)
        if (((msg[i] ^ pat[i]) & mask[i]) != 0) return false;
    return true;
}

bool stAnyMatch(const StFilter* tbl, uint8_t n,
                const uint8_t* msg, uint8_t msgLen)
{
    for (uint8_t i = 0; i < n; i++)
        if (stMatchBytes(msg, msgLen, tbl[i].pat, tbl[i].mask, tbl[i].len))
            return true;
    return false;
}

// Monitor / non-CAN OBD rule. CAN: an FC match classifies the frame as
// ISO 15765, which bypasses the pass list (block only); otherwise the
// frame is raw and goes pass (when any pass filter exists) then block.
// Non-CAN: FC filters are not used; pass then block always.
bool stPassBlockOk(const uint8_t* msg, uint8_t msgLen, bool isCan)
{
    if (isCan && stAnyMatch(stFc, nStFc, msg, msgLen))
        return !stAnyMatch(stBlock, nStBlock, msg, msgLen);
    if (nStPass > 0 && !stAnyMatch(stPass, nStPass, msg, msgLen))
        return false;
    if (stAnyMatch(stBlock, nStBlock, msg, msgLen)) return false;
    return true;
}

// OBD CAN rule: ISO-TP responses are ISO 15765 by construction, so
// only the block list applies. Pass and FC lists are ignored here.
bool stBlockOnlyOk(const uint8_t* msg, uint8_t msgLen)
{
    return !stAnyMatch(stBlock, nStBlock, msg, msgLen);
}

// Auto defaults (E8). CAN: flow-control only. Non-CAN: pass only
// (ISO 9141-2 is pass-all, i.e. no pass entry). These are response-range
// defaults, not ATSH-derived exact IDs — a Stage-1 limitation stated in
// the edit list; FORScan field data will show if exact derivation is
// needed. The 29-bit mask was verified against the FRPM PDF text layer
// (8 hex characters, 1FFFFF00), not the misrendered 9-character form.
void stAutoInstall(uint8_t pnum)
{
    const PDesc* pd = findProto(pnum);
    if (pd == nullptr) return;
    stClearTables(true, true, true);
    if (pd->isSwcan) {
        // vA23.0 Stage 1: EXPLICIT no-op install (not an accidental
        // fall-through). The CAN 11-bit FC default (07E8/07F8) is the
        // HS diagnostic-response range — it is WRONG for SWCAN body
        // traffic, whose IDs are body broadcasts, not 0x7E8-0x7EF
        // responses, and no verified SWCAN FC range exists yet. So
        // the tables stay cleared: STM/ATMA sessions are pass-all
        // except user-added blocks (the monitor branch applies
        // pass-then-block as non-CAN). Field data from Stage 1
        // monitoring is what would justify a real SWCAN default.
    } else if (pd->isCan) {
        // Zero-initialized (review n1): stSetFilter only reads up to
        // len, but no byte should ever be left uninitialized.
        uint8_t pat[5] = {0}, mask[5] = {0};
        if (!pd->ext) {
            pat[0] = 0x07; pat[1] = 0xE8;
            mask[0] = 0x07; mask[1] = 0xF8;
            stSetFilter(stFc[0], pat, mask, 2);
        } else {
            pat[0] = 0x18; pat[1] = 0xDA; pat[2] = 0xF1; pat[3] = 0x00;
            mask[0] = 0x1F; mask[1] = 0xFF; mask[2] = 0xFF; mask[3] = 0x00;
            stSetFilter(stFc[0], pat, mask, 4);
        }
        nStFc = 1;
    } else if (pd->isJ1850) {
        uint8_t pat[5] = {0x00, 0x6B, 0x00, 0, 0};
        uint8_t mask[5] = {0x14, 0xFF, 0x00, 0, 0};
        stSetFilter(stPass[0], pat, mask, 3);
        nStPass = 1;
    } else if (pd->isKline) {
        if (pnum != 3) {  // KWP2000 (4/5); ISO 9141-2 (3) is pass-all
            uint8_t pat[5] = {0x80, 0xF1, 0x00, 0, 0};
            uint8_t mask[5] = {0xC0, 0xFF, 0x00, 0, 0};
            stSetFilter(stPass[0], pat, mask, 3);
            nStPass = 1;
        }
    }
}

// Parse "pattern,mask" (spaces already stripped by handleLine()).
// Each side: hex ASCII, 1-10 characters; odd character count gets a
// leading 0 on its first byte (so 7E8 -> 07 E8). Byte lengths after
// padding must match and be 1-5. Returns false (caller replies '?',
// changes nothing) on any fault.
bool stParseFilter(const char* a, uint8_t* pat, uint8_t* mask, uint8_t* len)
{
    const char* comma = strchr(a, ',');
    if (comma == nullptr) return false;
    size_t ll = (size_t)(comma - a);
    size_t rl = strlen(comma + 1);
    if (ll == 0 || ll > 10 || rl == 0 || rl > 10) return false;
    if (strchr(comma + 1, ',') != nullptr) return false;
    char lb[11], rb[11];
    memcpy(lb, a, ll); lb[ll] = '\0';
    memcpy(rb, comma + 1, rl); rb[rl] = '\0';
    uint8_t lbn = (uint8_t)((ll + 1) / 2);
    uint8_t rbn = (uint8_t)((rl + 1) / 2);
    if (lbn != rbn || lbn > 5) return false;
    // Convert one side, with odd-length leading-zero padding.
    // Hex digits are checked explicitly first: strtol() alone would
    // accept a leading '+'/'-' as a sign, which is not hex.
    auto isHex = [](char ch) -> bool {
        return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F') ||
               (ch >= 'a' && ch <= 'f');
    };
    for (size_t i = 0; i < ll; i++) if (!isHex(lb[i])) return false;
    for (size_t i = 0; i < rl; i++) if (!isHex(rb[i])) return false;
    auto conv = [](const char* s, size_t n, uint8_t* out) -> bool {
        uint8_t bn = (uint8_t)((n + 1) / 2);
        for (uint8_t i = 0; i < bn; i++) {
            char tmp[3];
            if ((n & 1) && i == 0) {
                tmp[0] = '0'; tmp[1] = s[0];
            } else {
                size_t off = (n & 1) ? (size_t)(2 * i - 1) : (size_t)(2 * i);
                tmp[0] = s[off]; tmp[1] = s[off + 1];
            }
            tmp[2] = '\0';
            char* e; long v = strtol(tmp, &e, 16);
            if (*e != '\0') return false;
            out[i] = (uint8_t)v;
        }
        return true;
    };
    if (!conv(lb, ll, pat)) return false;
    if (!conv(rb, rl, mask)) return false;
    *len = lbn;
    return true;
}

// Add with deduplication (D7): an identical entry replies OK without
// consuming a slot. Returns false with full=true only when the table
// is full (caller replies OUT OF MEMORY).
bool stAddFilter(StFilter* tbl, uint8_t& n, const uint8_t* pat,
                 const uint8_t* mask, uint8_t len, bool& full)
{
    full = false;
    for (uint8_t i = 0; i < n; i++)
        if (tbl[i].len == len &&
            memcmp(tbl[i].pat, pat, len) == 0 &&
            memcmp(tbl[i].mask, mask, len) == 0)
            return true;
    if (n >= ST_MAX_FILTERS) { full = true; return false; }
    stSetFilter(tbl[n], pat, mask, len);
    n++;
    return true;
}

// STPX with l: (data length) prints "DATA>" and waits for the next line.
struct StpxPend {
    bool active = false;
    uint32_t txId = 0;
    bool ext = false;
    uint8_t dataLen = 0;
    uint16_t tmoMs = 0;   // 0 = ATST default
    uint8_t rCount = 0;   // 0 = collect until timeout
    uint8_t xAddr = 0;    // Phase 6: STPX x: target address
    bool xGiven = false;
};
StpxPend stpxPend;

// Parse even-length hex into bytes. Returns count, or -1 on error.
int parseHexBytes(const char* s, uint8_t* out, uint8_t cap)
{
    size_t n = strlen(s);
    if (n == 0 || (n & 1)) return -1;
    if (n / 2 > cap) return -1;
    for (size_t i = 0; i < n; i += 2) {
        char tmp[3] = { s[i], s[i + 1], '\0' };
        char* e; long v = strtol(tmp, &e, 16);
        if (*e != '\0') return -1;
        out[i / 2] = (uint8_t)v;
    }
    return (int)(n / 2);
}

// Parse decimal in [lo,hi]; -1 on error.
int32_t parseDec(const char* s, int32_t lo, int32_t hi)
{
    if (*s == '\0') return -1;
    char* e; long v = strtol(s, &e, 10);
    if (*e != '\0' || v < lo || v > hi) return -1;
    return v;
}

// Parse a CAN ID in hex (1-8 digits). Sets ext by digit count (>3 = 29-bit,
// INFERRED convention matching FORScan usage). Returns false on error.
bool parseCanId(const char* s, uint32_t& id, bool& ext)
{
    size_t n = strlen(s);
    if (n == 0 || n > 8) return false;
    char* e; unsigned long v = strtoul(s, &e, 16);
    if (*e != '\0' || v > 0x1FFFFFFFUL) return false;
    id = (uint32_t)v;
    ext = (n > 3);
    return true;
}

void stpxExec(uint32_t txId, bool ext, const uint8_t* data, uint8_t len,
              uint16_t tmoMs, uint8_t rCount,
              uint8_t xAddr = 0, bool xGiven = false)
{
    if (!ensureProtocol()) { reply("NO DATA"); return; }
    const PDesc* pd = findProto(activeProto);
    if (pd == nullptr || !pd->isCan) {
        dbg::println(F("[stn] STPX non-CAN protocol -> ?"));
        reply("?");  // Phase 4: STPX is CAN-only (documented limitation)
        return;
    }
    // Tier B B5: same gate as the ELM hex paths (STPX DATA> reaches
    // here too). Placed after the isCan check so a non-CAN STPX keeps
    // its existing '?' for the same reason as before.
    if (!elmTxGate(data, len)) return;
    isotp::Endpoint ep{ &Can0, txId, 0, ext };
    // vA17.0 + adversarial-review fix F1: STPX is EXEMPT from the
    // waitFrame RX-ID gate. STPX is user-addressed, physical-style
    // transmission (the user names the exact TX ID, and STCFCPA pairs
    // govern which FC/response IDs belong to it) — the same class as
    // the exact-match endpoints the gate never touches. Gating its FC
    // wait to the standard response set broke MF STPX transfers to
    // ECUs answering FC outside that set (FC RX TIMEOUT). The raw RX
    // loop below is likewise ungated, as documented.
    ep.rxGateOff = true;
    // Tier A M32 + N24 (ST wiring, 2026-10-29): build the config from
    // the LIVE global default first (N24 — the old code built a fresh
    // default-constructed Config for x:, silently dropping any live
    // `isotp set` BS/STmin/maxPayload), then apply ST state, then let
    // an explicit STPX x: override the STCAF addressing (x: wins).
    //   FC wait <- stCtorFc: N_As (first FC) and N_Bs (later FCs) — both
    //     are "wait for Flow Control" on the TX path. NOTE the default
    //     therefore changes: STPX FC waits were the global 1000 ms and
    //     are now the FRPM defaults 75 ms unless STCTOR changed them;
    //     bench-verify against slow ECUs before relying on this.
    //   CF wait <- stCtorCf: N_Cr. transmit() never waits for a CF (it
    //     is the sender), so this field has no effect on THIS path; it
    //     is set so the config is consistent and so a future
    //     requestMulti reuse of this config does not re-derive it.
    //   STmin <- live-default stMin + stCstmMs, clamped to 0..127 ms
    //     (STmin byte 0x00..0x7F = ms; above that the byte would encode
    //     reserved/microsecond values). AMBIGUITY, flagged not guessed:
    //     Config.stMin is the STmin we ADVERTISE in our own Flow Control
    //     (receiver side). STPX transmit pacing is governed by the
    //     PEER's FC STmin, not ours, and the raw RX loop below sends no
    //     FC at all — so this STCSTM wiring is config-consistent but
    //     has no observable STPX-TX effect. If STCSTM is meant to pace
    //     OUR consecutive frames, that needs a sender-side STmin
    //     override in isotp::transmit() (no such Config field exists)
    //     and is deferred, not invented here.
    //   Addressing <- stCaf/stCafTt: 1 = EXTENDED + AE byte, 2 = mixed
    //     (MIXED_29 on 29-bit, MIXED_11 on 11-bit) + AE byte, 0 = normal
    //     (leave the live default's AUTO). An explicit x: overrides all
    //     of this with EXTENDED + xAddr, as before.
    //   STCSEGT 0: refuse to segment. Only honoured when STCSEGT was
    //     explicitly set (stSegTxSet) — see the declaration comment.
    //     Single-frame capacity accounts for the AE byte (7 bytes with
    //     EXTENDED/MIXED_11, 8 otherwise). STCSEGR is NOT wired here:
    //     the RX loop below prints raw frames individually and never
    //     reassembles, so there is no RX segmentation to gate; gating
    //     it would mean dropping CFs in the raw loop, which is a
    //     behaviour decision for the parent, not a wiring fix.
    isotp::Config tpCfg;
    isotp::getDefault(tpCfg);
    tpCfg.nAsMs = stCtorFc;
    tpCfg.nBsMs = stCtorFc;
    tpCfg.nCrMs = stCtorCf;
    {
        uint16_t stMinMs = (uint16_t)tpCfg.stMin + stCstmMs;
        if (stMinMs > 127) stMinMs = 127;
        tpCfg.stMin = (uint8_t)stMinMs;
    }
    if (stCaf == 1) {
        tpCfg.addrType = isotp::AddrType::EXTENDED;
        tpCfg.addrExt = stCafTt;
    } else if (stCaf == 2) {
        tpCfg.addrType = ext ? isotp::AddrType::MIXED_29
                             : isotp::AddrType::MIXED_11;
        tpCfg.addrExt = stCafTt;
    }
    // Phase 6: STPX x: is now WIRED to the ISO-TP path (was "stored, not
    // wired" in Phase 4) via extended addressing + the AE byte.
    if (xGiven) {
        tpCfg.addrType = isotp::AddrType::EXTENDED;
        tpCfg.addrExt = xAddr;
    }
    // Segment check AFTER the x: override, so a 7-byte x: payload
    // (single-frame payload capacity 6 with the AE byte, per
    // isotp::txPayload's sfCap = 7 - ao) is correctly refused under
    // an explicit STCSEGT 0 instead of slipping through on the
    // pre-override addressing. Review B3: the old caps 7/8 were CAN
    // frame sizes, not payload capacities — a 7-byte AE payload or
    // an 8-byte normal payload slipped through to multi-frame TX.
    if (stSegTxSet && !stSegTx) {
        uint8_t sfCap = (tpCfg.addrType == isotp::AddrType::EXTENDED ||
                         tpCfg.addrType == isotp::AddrType::MIXED_11)
                            ? 6 : 7;
        if (len > sfCap) { reply("?"); return; }
    }
    isotp::TxResult tr = isotp::transmit(ep, data, len, &tpCfg);
    // "FC RX TIMEOUT" matches genuine STN wording (measured on real HW).
    if (tr == isotp::TxResult::FC_TIMEOUT) {
        dbg::print(F("[stn] STPX tx 0x"));
        dbg::print(txId, HEX);
        dbg::println(F(" -> FC RX TIMEOUT"));
        reply("FC RX TIMEOUT");
        return;
    }
    if (tr != isotp::TxResult::OK) {
        dbg::print(F("[stn] STPX tx 0x"));
        dbg::print(txId, HEX);
        dbg::println(F(" -> NO DATA"));
        reply("NO DATA");
        return;
    }
    // RX: raw frames, printed individually (genuine STN behavior — measured).
    // Response filter: STCFCPA pairs registered for this txId win;
    // otherwise accept any ID (documented). Phase 6: the pair match goes
    // through the shared busfilter::idMatch() primitive.
    bool usePairs = false;
    for (uint8_t i = 0; i < nStFcPairs; i++)
        if (stFcPairs[i].tx == txId) { usePairs = true; break; }
    uint16_t tmo = (tmoMs != 0) ? tmoMs : obdTimeoutMs();
    uint8_t got = 0;
    uint32_t start = millis(), lastAct = start;
    for (;;) {
        // vA28.0 (N19, log-pump half): drain the SD/link logs every
        // turn, as monitor() does — a long no-response STPX wait
        // (default ATST 128 ms, up to 60 s via t:) used to stall log
        // draining for the whole wait. The mm divert half is
        // DEFERRED: this loop has no monitor-style break semantics
        // to preserve (a keypress mid-wait currently does nothing),
        // so pumping the divert here would invent a break behaviour
        // the sketch does not specify; mm frames still queue (bounded
        // by UART buffering) and are processed on return.
        sdlog::tick();
#ifndef SIM_M2
        // vA30.0 R1: this wait runs up to 60 s via t: (default ATST
        // is <=1,020 ms), so a main-loop-only kick would false-reset
        // it at ~16 s. Each turn here is progress (log pumped,
        // timeout/count/quiet checks evaluated); the drain below
        // also kicks every 32 frames, as in monitor().
        watchdogReset();
#endif
        linklog::tick(millis());
        if (rCount != 0 && got >= rCount) break;
        if ((uint32_t)(millis() - start) >= tmo) break;
        // Quiet exit once something arrived (INFERRED, mirrors isotp).
        if (got > 0 && (uint32_t)(millis() - lastAct) >= 200) break;
        uint16_t drainN = 0;
        while (Can0.available() > 0) {
            CAN_FRAME f;
            Can0.read(f);
#ifndef SIM_M2
            if (++drainN % 32 == 0) watchdogReset();  // vA30.0 R1/R2
#endif
            busstat::noteRx(busstat::Bus::CAN_BUS0, f.length);
            if (((bool)f.extended) != ext) continue;
            if (usePairs) {
                // Phase 6: pair match via the shared idMatch() primitive.
                bool ok = false;
                for (uint8_t i = 0; i < nStFcPairs; i++)
                    if (stFcPairs[i].tx == txId &&
                        busfilter::idMatch(f.id, stFcPairs[i].rx, 0x1FFFFFFFUL)) {
                        ok = true; break;
                    }
                if (!ok) continue;
            }
            // Phase 6: with STPX x:, the AE byte leads the payload — it must
            // match the requested target address (the frame is still printed
            // raw, AE byte included, like genuine STN).
            if (xGiven && (f.length == 0 || f.data.bytes[0] != xAddr)) continue;
            uint8_t hdr[4]; uint8_t hl = 0;
            if (ext) {
                hdr[0] = (uint8_t)(f.id >> 24); hdr[1] = (uint8_t)(f.id >> 16);
                hdr[2] = (uint8_t)(f.id >> 8); hdr[3] = (uint8_t)f.id; hl = 4;
            } else {
                hdr[0] = (uint8_t)(f.id >> 8); hdr[1] = (uint8_t)f.id; hl = 2;
            }
            printDataLine(hdr, hl, f.data.bytes, f.length);
            got++;
            lastAct = millis();
            if (rCount != 0 && got >= rCount) break;
        }
    }
    if (got == 0) reply("NO DATA");
    else prompt();
}

// STPX param1 [, ..., paramN] (FRPM §8.8). Params are id:value pairs:
// h: header/CAN ID (else 0x7DF default, INFERRED), d: data hex,
// l: data length -> DATA> prompt, t: timeout ms (INFERRED units),
// r: expected response count, x: extended address (stored, not wired),
// f: flags (accepted, ignored on CAN).
void stpx(const char* a)
{
    uint32_t txId = 0x7DF; bool ext = false;
    uint8_t data[64]; uint8_t dLen = 0;
    bool dGiven = false, lGiven = false;
    uint16_t lLen = 0, tmoMs = 0;
    uint8_t rCount = 0;
    uint8_t xAddr = 0;      // Phase 6: STPX x: extended (target) address
    bool xGiven = false;
    // Tokenize on ','. Spaces were already stripped by handleLine().
    char work[128];
    strncpy(work, a, sizeof(work) - 1);
    work[sizeof(work) - 1] = '\0';
    for (char* tok = strtok(work, ","); tok != nullptr; tok = strtok(nullptr, ",")) {
        if (tok[1] != ':') { dbg::println(F("[stn] STPX bad params -> ?")); reply("?"); return; }  // id:value form (FRPM)
        char id = tok[0];
        const char* v = tok + 2;
        if (id == 'H' || id == 'h') {
            if (!parseCanId(v, txId, ext)) { dbg::println(F("[stn] STPX bad params -> ?")); reply("?"); return; }
        } else if (id == 'D' || id == 'd') {
            int n = parseHexBytes(v, data, sizeof(data));
            if (n < 0) { dbg::println(F("[stn] STPX bad params -> ?")); reply("?"); return; }
            dLen = (uint8_t)n; dGiven = true;
        } else if (id == 'L' || id == 'l') {
            int32_t n = parseDec(v, 1, 64);
            if (n < 0) { dbg::println(F("[stn] STPX bad params -> ?")); reply("?"); return; }
            lLen = (uint16_t)n; lGiven = true;
        } else if (id == 'T' || id == 't') {
            int32_t n = parseDec(v, 1, 60000);
            if (n < 0) { dbg::println(F("[stn] STPX bad params -> ?")); reply("?"); return; }
            tmoMs = (uint16_t)n;
        } else if (id == 'R' || id == 'r') {
            int32_t n = parseDec(v, 1, 255);
            if (n < 0) { dbg::println(F("[stn] STPX bad params -> ?")); reply("?"); return; }
            rCount = (uint8_t)n;
        } else if (id == 'X' || id == 'x') {
            // Phase 6: extended address (ISO 15765) is now WIRED to the
            // ISO-TP path via extended addressing (was stored-only).
            uint8_t xb[1];
            if (parseHexBytes(v, xb, 1) != 1) { dbg::println(F("[stn] STPX bad params -> ?")); reply("?"); return; }
            xAddr = xb[0]; xGiven = true;
        } else if (id == 'F' || id == 'f') {
            // Flags (auto-checksum etc.): accepted, ignored on CAN.
            uint8_t fb[4];
            if (parseHexBytes(v, fb, sizeof(fb)) < 0) { dbg::println(F("[stn] STPX bad params -> ?")); reply("?"); return; }
        } else { dbg::println(F("[stn] STPX bad params -> ?")); reply("?"); return; }
    }
    if (dGiven && lGiven) { dbg::println(F("[stn] STPX bad params -> ?")); reply("?"); return; }  // FRPM: d and l exclusive
    if (!dGiven && !lGiven) { dbg::println(F("[stn] STPX bad params -> ?")); reply("?"); return; }  // FRPM: d or l required
    if (lGiven) {
        // DATA> flow: the next line is the data (FRPM §8.8).
        Serial.print(F("DATA>"));
        stpxPend.active = true;
        stpxPend.txId = txId; stpxPend.ext = ext;
        stpxPend.dataLen = (uint8_t)lLen;
        stpxPend.tmoMs = tmoMs; stpxPend.rCount = rCount;
        stpxPend.xAddr = xAddr; stpxPend.xGiven = xGiven;
        return;
    }
    stpxExec(txId, ext, data, dLen, tmoMs, rCount, xAddr, xGiven);
}

// STM [n] / STMA [n] / STMR hh / STMT hh (FRPM §8.9; STMR/STMT are
// STN-spelled aliases of the ATMR/ATMT filter behavior).
void stMonitorCmd(const char* a)
{
    uint32_t fId = 0; int32_t n = -1;
    if (*a == 'A') {
        a++;
        if (*a != '\0') {
            n = parseDec(a, 1, 32767);
            if (n < 0) { reply("?"); return; }
        }
        // vA22.0 (E7): STMA suspends ST filters + ATCRA for the session.
        // Tables are never mutated, so restore is automatic on exit.
        monitor(fId, false, n, 0, true);
        return;
    }
    if (*a == 'R' || *a == 'T') {
        char* e; long v = strtol(a + 1, &e, 16);
        if (*(a + 1) == '\0' || *e != '\0' || v < 0 || v > 0x1FFFFFFF) {
            reply("?");
            return;
        }
        monitor((uint32_t)v, true, -1);
        return;
    }
    if (*a != '\0') {
        n = parseDec(a, 1, 32767);
        if (n < 0) { reply("?"); return; }
    }
    monitor(0, false, n);
}

void stCommand(const char* c)  // c = text after "ST", uppercased, no spaces
{
    // Device ID (FRPM §8.4).
    if (c[0] == 'I' && c[1] == '\0') { reply("STN1170 v4.0.0"); return; }
    if (!strcmp(c, "DI")) { reply("M2-SuperB r4.0"); return; }
    // Custom transmit (FRPM §8.8).
    if (!strncmp(c, "PX", 2)) { stpx(c + 2); return; }
    // Monitoring (FRPM §8.9).
    if (c[0] == 'M') { stMonitorCmd(c + 1); return; }
    // CAN-specific (FRPM §8.8). Longest prefixes first.
    if (!strncmp(c, "CFCPA", 5)) {
        // STCFCPA txadd,rxadd — flow-control address pair.
        // vA28.0 (N20): full table now reports OUT OF MEMORY like
        // the filter family (stAddFilter), and an identical pair
        // dedups to OK without consuming a slot.
        const char* a = c + 5;
        const char* comma = strchr(a, ',');
        if (comma == nullptr) { reply("?"); return; }
        char txs[12], rxs[12];
        size_t tl = (size_t)(comma - a);
        if (tl == 0 || tl >= sizeof(txs) || strlen(comma + 1) >= sizeof(rxs)) {
            reply("?"); return;
        }
        memcpy(txs, a, tl); txs[tl] = '\0';
        size_t rl = strlen(comma + 1);
        memcpy(rxs, comma + 1, rl);
        rxs[rl] = '\0';
        uint32_t tx, rx; bool ex1, ex2;
        if (!parseCanId(txs, tx, ex1) || !parseCanId(rxs, rx, ex2)) {
            reply("?"); return;
        }
        for (uint8_t i = 0; i < nStFcPairs; i++)
            if (stFcPairs[i].tx == tx && stFcPairs[i].rx == rx) {
                reply("OK"); return;  // duplicate: no slot consumed
            }
        if (nStFcPairs >= 4) { reply("OUT OF MEMORY"); return; }
        stFcPairs[nStFcPairs].tx = tx;
        stFcPairs[nStFcPairs].rx = rx;
        nStFcPairs++;
        reply("OK");
        return;
    }
    if (!strcmp(c, "CFCPC")) { nStFcPairs = 0; reply("OK"); return; }
    if (!strncmp(c, "CAF", 3)) {
        // STCAF format [, tt] — addressing format (Tier A M32: wired
        // into stpxExec, unless an STPX x: overrides it).
        const char* a = c + 3;
        if (a[0] < '0' || a[0] > '2') { reply("?"); return; }
        uint8_t fmt = (uint8_t)(a[0] - '0');
        uint8_t tt = 0;
        if (a[1] == ',') {
            uint8_t tb[1];
            if (parseHexBytes(a + 2, tb, 1) != 1) { reply("?"); return; }
            if (fmt == 0) { reply("?"); return; }  // tt needs format 1/2 (FRPM)
            tt = tb[0];
        } else if (a[1] != '\0') { reply("?"); return; }
        stCaf = fmt; stCafTt = tt;
        reply("OK");
        return;
    }
    if (!strncmp(c, "CMM", 3)) {
        // STCMM mode — the genuine STN "silent" control (FRPM §8.8):
        // 0 = receive-only, no CAN ACKs (default); 1 = normal node.
        // vA34.0 (vA27 Tier A N12 port): 2 (receive error frames,
        // not supported on SAM3X/due_can) used to be accepted with
        // OK although it behaves exactly like 1 — it now answers
        // '?', consistent with the "anything unsupported answers
        // '?'" boundary.
        if ((c[3] == '0' || c[3] == '1') && c[4] == '\0') {
            stCmm = (uint8_t)(c[3] - '0');
            dbg::print(F("[stn] STCMM "));
            dbg::print((uint32_t)stCmm);
            dbg::println(stCmm == 0 ? F(" (silent, CAN ACKs suppressed)")
                                    : F(" (normal node)"));
            reply("OK");
        } else reply("?");
        return;
    }
    if (!strncmp(c, "CSEGR", 5) || !strncmp(c, "CSEGT", 5)) {
        bool isRx = (c[3] == 'R');
        if ((c[5] == '0' || c[5] == '1') && c[6] == '\0') {
            // Tier A M32: STCSEGT is wired — an explicit STCSEGT 0 makes
            // stpxExec refuse multi-frame payloads (see stSegTxSet).
            // STCSEGR remains stored-only (see stpxExec note).
            if (isRx) stSegRx = (c[5] == '1');
            else { stSegTx = (c[5] == '1'); stSegTxSet = true; }
            reply("OK");
        } else reply("?");
        return;
    }
    if (!strncmp(c, "CSTM", 4)) {
        // STCSTM ms — STmin offset, decimal ms up to 3 places (Tier A
        // M32: wired into stpxExec's Config.stMin; see the ambiguity
        // note there about advertised vs sender pacing).
        const char* a = c + 4;
        char* e; double v = strtod(a, &e);
        if (a == e || *e != '\0' || v < 0 || v > 127) { reply("?"); return; }
        stCstmMs = (uint16_t)v;
        reply("OK");
        return;
    }
    if (!strncmp(c, "CTOR", 4)) {
        // STCTOR fcTimeout,cfTimeout — ms pair (Tier A M32: wired into
        // stpxExec's N_As/N_Bs/N_Cr; FRPM defaults 75/150).
        const char* a = c + 4;
        const char* comma = strchr(a, ',');
        if (comma == nullptr) { reply("?"); return; }
        char s1[12], s2[12];
        size_t l1 = (size_t)(comma - a);
        if (l1 == 0 || l1 >= sizeof(s1) || strlen(comma + 1) >= sizeof(s2)) {
            reply("?"); return;
        }
        memcpy(s1, a, l1); s1[l1] = '\0';
        size_t l2 = strlen(comma + 1);
        memcpy(s2, comma + 1, l2);
        s2[l2] = '\0';
        int32_t v1 = parseDec(s1, 0, 60000), v2 = parseDec(s2, 0, 60000);
        if (v1 < 0 || v2 < 0) { reply("?"); return; }
        stCtorFc = (uint16_t)v1; stCtorCf = (uint16_t)v2;
        reply("OK");
        return;
    }
    // vA22.0: ST filtering family (FRPM §8.10/§11). Exact no-arg
    // commands first — a prefix check for "FA" would swallow "FAC",
    // and similarly for the FB/FC/FF families. Adds use the shared
    // parser (E2); clears are idempotent OK even when empty (D8
    // context). No clear here touches STCFCPA pairs, and STCFCPC
    // does not touch these tables (E11).
    if (!strcmp(c, "FA")) {
        // STFA: clear custom filters, auto on, install defaults for
        // the resolved protocol if any (D2/E8).
        stClearTables(true, true, true);
        stAutoFilter = true;
        if (activeProto != 0) stAutoInstall(activeProto);
        reply("OK");
        return;
    }
    if (!strcmp(c, "FAC")) {
        stClearTables(true, true, true);
        stAutoFilter = false;  // D3: any clear switches auto off
        reply("OK");
        return;
    }
    if (!strcmp(c, "FBC")) {
        stClearTables(false, true, false);
        stAutoFilter = false;
        reply("OK");
        return;
    }
    if (!strcmp(c, "FPC")) {
        stClearTables(true, false, false);
        stAutoFilter = false;
        reply("OK");
        return;
    }
    if (!strcmp(c, "FFCC")) {
        stClearTables(false, false, true);
        stAutoFilter = false;
        reply("OK");
        return;
    }
    if (!strncmp(c, "FBA", 3) || !strncmp(c, "FPA", 3) ||
        !strncmp(c, "FFCA", 4)) {
        bool isBlock = (c[0] == 'F' && c[1] == 'B');
        bool isFc = (c[0] == 'F' && c[1] == 'F');
        const char* arg = isFc ? c + 4 : c + 3;
        uint8_t pat[5], mask[5], len = 0;
        if (!stParseFilter(arg, pat, mask, &len)) { reply("?"); return; }
        bool full = false;
        bool ok = isBlock ? stAddFilter(stBlock, nStBlock, pat, mask, len, full)
                  : isFc  ? stAddFilter(stFc, nStFc, pat, mask, len, full)
                          : stAddFilter(stPass, nStPass, pat, mask, len, full);
        if (!ok) { reply(full ? "OUT OF MEMORY" : "?"); return; }
        stAutoFilter = false;  // D3: any add switches auto off
        dbg::print(F("[stn] STF"));
        dbg::print(isBlock ? F("BA") : isFc ? F("FCA") : F("PA"));
        dbg::println(F(" added"));
        reply("OK");
        return;
    }
    // Honest boundary: these are not FRPM ST commands (STSL*/STCS* are
    // PowerSave/CAN-family prefixes, not standalone commands; STWCF,
    // STDP/STDPN don't exist — use ATDP/ATDPN).
    dbg::print(F("[stn] ST"));
    dbg::print(c);
    dbg::println(F(" unsupported -> ?"));
    reply("?");
}

// ---- OBD-II hex request dispatch ----
void obdRequest(const char* hexLine)
{
    // Parse hex pairs into bytes.
    uint8_t req[32]; uint8_t reqLen = 0;
    size_t n = strlen(hexLine);
    // App-compat deviation, NOT genuine ELM behavior (vA20.0): strict ELM
    // rejects odd-length input, but Car Scanner Pro's auto-path appends a
    // trailing nibble (0100F, 22F810F, observed 2026-10-25). Forgive exactly
    // one trailing hex nibble in the ELM OBD path only: odd length AND a
    // hex final char drops that char; anything else keeps today's '?'.
    // (Input arrives uppercased from handleLine(), so A-F suffices here.)
    if ((n & 1) && n > 0) {
        char last = hexLine[n - 1];
        bool hexDigit = (last >= '0' && last <= '9') ||
                        (last >= 'A' && last <= 'F');
        if (hexDigit) n--;
    }
    if (n == 0 || (n & 1) || n > 64) { reply("?"); return; }
    for (size_t i = 0; i < n && reqLen < sizeof(req); i += 2) {
        char tmp[3] = { hexLine[i], hexLine[i + 1], '\0' };
        char* e; long v = strtol(tmp, &e, 16);
        if (*e != '\0') { reply("?"); return; }
        req[reqLen++] = (uint8_t)v;
    }
    if (!ensureProtocol()) { reply("NO DATA"); return; }
    const PDesc* pd = findProto(activeProto);
    if (pd == nullptr) { reply("NO DATA"); return; }
    // vA23.0 Stage 1 (EXPLICIT LIMITATION — do not remove without
    // Stage 2): OBD queries over SWCAN are REFUSED, and nothing is
    // transmitted on SWCAN. There is no ISO-TP-over-SWCAN transport
    // yet (isotp endpoints are &Can0/&Can1 only; SWCAN frames go
    // through the MCP2515 driver), and no verified SWCAN diagnostic
    // responder exists on the Bolt yet. NO DATA (not '?') is the
    // honest answer: the protocol is selected and the bus is acquired,
    // but this request cannot be served in Stage 1. This branch sits
    // BEFORE the capgate and the K-line fall-through on purpose: a
    // SWCAN request must never reach obdKline() by accident, and a
    // refused 04/08 on SWCAN is a Stage 1 refusal, not a capgate one.
    // STPX is refused the same way by its existing isCan check
    // (stpxExec answers '?' for any non-CAN protocol, including D).
    if (pd->isSwcan) {
        dbg::println(F("[elm] SWCAN OBD refused: Stage 1 monitor-only, no TX"));
        reply("NO DATA");
        return;
    }
    // Phase 9: capability gate — services 04 (clear) and 08 (control)
    // change ECU state; they need ALLOW_DIAGNOSTIC_WRITE.
    if (reqLen >= 1 && (req[0] == 0x04 || req[0] == 0x08)) {
        if (!capgate::require(capgate::Grant::ALLOW_DIAGNOSTIC_WRITE,
                              "ELM OBD service")) {
            reply("?");
            return;
        }
    }
    if (pd->isCan) obdCan(pd, req, reqLen);
    else if (pd->isJ1850) obdJ1850(pd, req, reqLen);
    else obdKline(pd, req, reqLen);  // Phase 7
}

void handleLine(char* line)
{
    if (echoOn) { Serial.print(line); Serial.print('\r'); }
    // Uppercase + strip spaces (genuine ELM tolerates spaces in AT).
    char up[96];
    uint8_t p = 0;
    for (uint8_t i = 0; line[i] != '\0' && p < sizeof(up) - 1; i++) {
        char ch = line[i];
        if (ch == ' ' || ch == '\t') continue;
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        up[p++] = ch;
    }
    up[p] = '\0';
    if (p == 0) { prompt(); return; }
    dbg::print(F("ELM< ")); dbg::println(up);
    // STPX l: leaves a pending DATA> — the next line is raw hex data.
    if (stpxPend.active) {
        uint8_t db[64];
        int n = parseHexBytes(up, db, sizeof(db));
        bool ok = (n >= 0 && (uint8_t)n == stpxPend.dataLen);
        uint32_t txId = stpxPend.txId; bool ext = stpxPend.ext;
        uint16_t tmo = stpxPend.tmoMs; uint8_t rc = stpxPend.rCount;
        uint8_t xa = stpxPend.xAddr; bool xg = stpxPend.xGiven;
        stpxPend.active = false;
        if (!ok) { reply("?"); return; }
        stpxExec(txId, ext, db, (uint8_t)n, tmo, rc, xa, xg);
        return;
    }
    // Phase 4: ST commands are dispatched when STN mode is on. "AT" is
    // checked second so ATST etc. still reach the AT parser.
    if (stnMode && up[0] == 'S' && up[1] == 'T') stCommand(up + 2);
    else if (up[0] == 'A' && up[1] == 'T') atCommand(up + 2);
    else obdRequest(up);
}

// ---- Serial pump with mm-channel divert ----
// lineBuf/linePos are declared with the byte-pump state near the top of
// this file (monitor() resets linePos on its user-break path, vA16.0).

void pumpByte(uint8_t c)
{
    if (mmBinActive) {
        if (mm::feedByte(c)) mmBinActive = false;
        return;
    }
    sawF1Expire();  // vA27.0 (C02)
    if (sawF1) {
        sawF1 = false;
        if (c == mm::CMD_MULTIMODE) { mm::reset(); mmBinActive = true; return; }
        if (c == mm::SYNC) { sawF1 = true; sawF1At = millis(); return; }
        // Stray 0xF1 (not a control frame): drop it, process c normally.
    } else if (c == mm::SYNC) {
        sawF1 = true; sawF1At = millis();
        return;
    }
    if (c == '\r' || c == '\n') {
        if (lineOverflow) {
            // Discarded tail ends here: never parsed, no reply —
            // the single '?' was already sent when overflow set.
            lineOverflow = false;
            linePos = 0;
        } else if (linePos > 0) {
            lineBuf[linePos] = '\0';
            handleLine(lineBuf);
            linePos = 0;
        }
    } else if (lineOverflow) {
        // Sticky discard until CR/LF (M09).
    } else if (linePos < sizeof(lineBuf) - 1) {
        lineBuf[linePos++] = (char)c;
    } else {
        // vA28.0 (M09): sticky overflow — reply '?' once, then
        // discard the tail. The old reset let a truncated STPX tail
        // that happened to be valid hex execute as an OBD request
        // the user never typed.
        lineOverflow = true;
        linePos = 0;
        reply("?");
    }
}

} // namespace (anonymous)

void begin()
{
    // Power-on defaults (genuine ELM327).
    echoOn = true; linefeed = false; headers = false; spaces = true;
    adaptive = 1; stSetting = 32; allowLong = true; caf = true; cfc = true;
    protoAuto = true; protoNum = 0; activeProto = 0; canActive = false;
    swcanActive = false;  // vA23.0 Stage 1 (no bus touched here — flag only)
    hdr1850[0] = 0x68; hdr1850[1] = 0x6A; hdr1850[2] = 0xF1;
    hdrKline[0] = 0x68; hdrKline[1] = 0x6A; hdrKline[2] = 0xF1;  // Phase 7
    // Phase 9: ELM depth state reset.
    canTxIdOvr = 0; canTxIdSet = false;
    canRxFilter = 0; canRxMask = 0; canRxFilterSet = false;
    kwCheck = true; isoInitAddr = 0x33; isoBaud = 10400;
    wakeupMult = 0; wakeupLen = 0; autoRx = true;
    // Item 2.3/2.1: ATPP table back to defaults (all OFF, 0x00), and
    // the driver's keyword flag back to the ELM default (ON). ATZ/ATD
    // both funnel through begin(), so this is the power-on reset for
    // both; ATM stays session-scoped by design (D6) — nothing here
    // persists across it.
    for (uint8_t i = 0; i < 0x20; i++) { ppVal[i] = 0; ppOn[i] = false; }
    kline::setKwCheck(true);
    mmBinActive = false; sawF1 = false; sawF1At = 0; linePos = 0; lineOverflow = false;
    // Phase 4: STN state reset (stnMode itself is set by stn::begin()).
    stCmm = 0; stCaf = 0; stCafTt = 0;
    stSegRx = false; stSegTx = false; stSegTxSet = false;
    stCstmMs = 0; stCtorFc = 75; stCtorCf = 150;
    nStFcPairs = 0;
    // vA22.0 (E9): ST filter tables are session state, like the pairs
    // above. Auto mode defaults to on; defaults install lazily on the
    // next successful protocol activation (E8), not here (no protocol
    // is resolved at begin() time).
    nStPass = 0; nStBlock = 0; nStFc = 0;
    stAutoFilter = true;
    stpxPend.active = false;
    // NOTE: no bus is touched here (ownership rule: acquire on first use).
    // The ELM "init" happens lazily in ensureProtocol().
}

void loop()
{
    while (Serial.available() > 0) pumpByte((uint8_t)Serial.read());
}

void exit()
{
    busRelease();  // idempotent; manager's quiesceBuses() follows
}

void setJ1850Enabled(bool en) { j1850en = en; }

void setStnMode(bool en) { stnMode = en; }

// ---- Web GUI supervision (mm CMD_ELM_CFG) ----
// Blob layout (see mode_elm.h): 30 bytes on get, 29 on set (vA7.0).
void cfgGet(uint8_t* out)
{
    out[0] = protoNum;
    out[1] = (uint8_t)((echoOn ? 0x01 : 0) | (linefeed ? 0x02 : 0) |
                       (headers ? 0x04 : 0) | (spaces ? 0x08 : 0) |
                       (allowLong ? 0x10 : 0) | (caf ? 0x20 : 0) |
                       (cfc ? 0x40 : 0) | (kwCheck ? 0x80 : 0));
    out[2] = stSetting;
    out[3] = adaptive;
    out[4] = (uint8_t)(canTxIdOvr & 0xFF);
    out[5] = (uint8_t)((canTxIdOvr >> 8) & 0xFF);
    out[6] = (uint8_t)((canTxIdOvr >> 16) & 0xFF);
    out[7] = (uint8_t)((canTxIdOvr >> 24) & 0xFF);
    out[8] = canTxIdSet ? 1 : 0;
    out[9] = (uint8_t)(canRxFilter & 0xFF);
    out[10] = (uint8_t)((canRxFilter >> 8) & 0xFF);
    out[11] = (uint8_t)((canRxFilter >> 16) & 0xFF);
    out[12] = (uint8_t)((canRxFilter >> 24) & 0xFF);
    out[13] = (uint8_t)(canRxMask & 0xFF);
    out[14] = (uint8_t)((canRxMask >> 8) & 0xFF);
    out[15] = (uint8_t)((canRxMask >> 16) & 0xFF);
    out[16] = (uint8_t)((canRxMask >> 24) & 0xFF);
    out[17] = canRxFilterSet ? 1 : 0;
    out[18] = isoInitAddr;
    out[19] = (uint8_t)(isoBaud & 0xFF);
    out[20] = (uint8_t)((isoBaud >> 8) & 0xFF);
    out[21] = (uint8_t)((isoBaud >> 16) & 0xFF);
    out[22] = (uint8_t)((isoBaud >> 24) & 0xFF);
    out[23] = activeProto;
    out[24] = hdr1850[0]; out[25] = hdr1850[1]; out[26] = hdr1850[2];
    out[27] = hdrKline[0]; out[28] = hdrKline[1]; out[29] = hdrKline[2];
}

// Validate-then-apply: every field is range-checked before ANY state
// changes (no partial application on bad input). Mirrors the AT command
// semantics: a protocol change releases the bus like ATSP does (genuine
// ELM inits on the next OBD command); display/timing/filter values take
// effect immediately.
bool cfgSet(const uint8_t* p)
{
    uint8_t pn = p[0];
    if (pn != 0) {
        const PDesc* pd = findProto(pn);
        if (pd == nullptr) return false;
        if (pd->isJ1850 && !j1850en) return false;
    }
    if (p[3] > 2) return false;  // ATAT: 0..2
    // vA28.0 (M11a): ATST 0 is rejected by the AT handler but was
    // storable via mm, where obdTimeoutMs() = stSetting * 4 = 0
    // selects the P2* 5000 ms path — the exact inversion the ATST
    // fix was made to prevent. Validate-before-apply preserved.
    if (p[2] == 0) return false;
    uint32_t txId = (uint32_t)p[4] | ((uint32_t)p[5] << 8) |
                    ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
    // ATSH parity: 11-bit CAN protocols cap the TX ID at 0x7FF; 29-bit
    // allows 0x1FFFFFFF. Effective protocol = the one being set, else the
    // currently resolved one (same rule ATSH uses).
    uint8_t effProto = (pn != 0) ? pn : activeProto;
    uint32_t maxTxId = 0x1FFFFFFFUL;
    if (effProto != 0) {
        const PDesc* apd = findProto(effProto);
        // vA23.0 Stage 1: SWCAN (D) is 11-bit like CAN 11-bit, so it
        // gets the same 0x7FF cap explicitly — not the 29-bit default.
        if (apd != nullptr && ((apd->isCan && !apd->ext) || apd->isSwcan))
            maxTxId = 0x7FF;
    }
    if (txId > maxTxId) return false;
    uint32_t rxFilt = (uint32_t)p[9] | ((uint32_t)p[10] << 8) |
                      ((uint32_t)p[11] << 16) | ((uint32_t)p[12] << 24);
    uint32_t rxMask = (uint32_t)p[13] | ((uint32_t)p[14] << 8) |
                      ((uint32_t)p[15] << 16) | ((uint32_t)p[16] << 24);
    if (rxFilt > 0x1FFFFFFFUL || rxMask > 0x1FFFFFFFUL) return false;
    uint32_t ib = (uint32_t)p[19] | ((uint32_t)p[20] << 8) |
                  ((uint32_t)p[21] << 16) | ((uint32_t)p[22] << 24);
    // vA34.0 (vA27 Tier A N12 port): ATIB 10400-only via mm cfgSet,
    // mirroring the AT handler — 4800/9600 were stored while the
    // K-line UARTs hardcode 10400, so cfgGet reported a baud the
    // hardware was not running. (Supersedes the Tier A M33 caveat
    // below, which described the stored-not-applied state.)
    if (ib != 10400) return false;  // ATIB10 only
    // Header bytes need no validation (any byte value is valid); they
    // are copied only here, after every check above passed, so a bad
    // set payload changes nothing (validate-then-apply).
    // All valid: apply.
    uint8_t fl = p[1];
    echoOn = (fl & 0x01) != 0;
    linefeed = (fl & 0x02) != 0;
    headers = (fl & 0x04) != 0;
    spaces = (fl & 0x08) != 0;
    allowLong = (fl & 0x10) != 0;
    caf = (fl & 0x20) != 0;
    cfc = (fl & 0x40) != 0;
    kwCheck = (fl & 0x80) != 0;
    // Item 2.1: push the restored ATKW value to the driver, like the
    // ATKW handler and begin() do. The PP table is NOT restored here
    // — it stays out of the cfg blob (byte-stable layout).
    kline::setKwCheck(kwCheck);
    stSetting = p[2];
    adaptive = p[3];
    canTxIdOvr = txId;
    canTxIdSet = p[8] != 0;
    canRxFilter = rxFilt;
    canRxMask = rxMask;
    canRxFilterSet = p[17] != 0;
    if (canRxFilterSet && canRxMask == 0) canRxMask = 0x1FFFFFFFUL;  // ATCRA
    isoInitAddr = p[18];
    // vA34.0 (N12): ib is 10400-only by the check above, so the
    // stored value now always equals the live K-line baud.
    isoBaud = ib;
    // NOTE: set indices differ from get indices by one — the set
    // payload has no activeProto byte, so the headers sit at
    // [23..25]/[26..28], not the get positions [24..26]/[27..29].
    hdr1850[0] = p[23]; hdr1850[1] = p[24]; hdr1850[2] = p[25];
    hdrKline[0] = p[26]; hdrKline[1] = p[27]; hdrKline[2] = p[28];
    if (pn != protoNum || (pn == 0) != protoAuto) {
        protoAuto = (pn == 0);
        protoNum = pn;
        // ATSP releases the bus on a protocol change (genuine ELM inits on
        // the next OBD command); unlike ATSP we skip the release when the
        // protocol didn't actually change, to avoid disrupting a live app.
        busRelease();
    }
    return true;
}

} // namespace elm
