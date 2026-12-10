// sim_shim/vehicle_ecu.cpp — scripted OBD + UDS ECU for [env:sim_m2].
//
// Slice 1 (multi-ECU + broadcasts):
//   - Two hardcoded ECUs with distinct physical/response IDs.
//   - Functional addressing (7DF / 18DB33F1) answered only by ECU 0
//     (default responder). Multi-response parked.
//   - Periodic fire-and-forget broadcasts on Can0 only; default OFF;
//     advanced only by console `vehicle broadcast tick` (deterministic,
//     not wall-clock). Continuous ON would break exact-count assertions
//     in test_vehicle_mf.py (BS=1 len==1, BS=2 len==2).
//
// B1 (sim ECU gaps):
//   - Request-side MF reassembly: FF → FC (BS=0, STmin=0) → CF → handleUds.
//     32-bit FF escape supported. One outstanding MF request per bus.
//   - STmin enforced on TX: real sleep between CFs per the FC's STmin.
//   - 0x27 real unlock flow: varying seed, TEST-ONLY key formula,
//     NRC 0x36 after 3 bad keys. 0x10 0x50 carries P2/P2* fixture bytes.
//
// Fault injection (vehicle faultresp …, one dialect):
//   Transfer-level: wrongsn | stall — next MF response only.
//   Frame-level: shortsf|shortff|shortcf|shortfc <1..7> — next frame of
//     that type gets a declared-DLC override (backing bytes intact).
//   badfc <0..15> — next FC we emit gets that Flow Status.
//   waitfc <0..3> — next request-side MF: emit N WAIT FCs then CTS
//     (A2-2 N_Bs restart coverage; 0 clears). Cap matches firmware
//     consecutive-WAIT limit of 3.
//   faultresp off clears every arm.
//
// P1 (0x78 emission knob, test-only):
//   RoutineControl 31 01 F0 <mode> emits NRC 0x78 sequences for exercising
//   the firmware's requestCorrectlyReceived_ResponsePending hold-open.
//   Modes 0x01–0x04; deferred positives use a non-blocking thread + injectSf.
//   Completely inert unless the RID is invoked; other 0x31 → NRC 0x11.
//
#include "vehicle_ecu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <thread>
#include <chrono>

namespace vehicle_ecu {
namespace {

bool g_enabled = true;

// ---- mutable vehicle state (defaults match prior static INFERRED values) ----
// rpm: engineering RPM 0..16383; OBD raw = rpm * 4 (clamped to 0xFFFF)
// speed: km/h 0..255
// coolant_c: degrees C -40..215; OBD byte = c + 40
// throttle_pct: 0..100; OBD byte = pct * 255 / 100
int g_rpm = 3000;
int g_speed = 80;
int g_coolant_c = 90;
int g_throttle_pct = 25;

constexpr uint8_t  MAP_KPA = 100;
constexpr uint8_t  IAT = 60;          // 20 °C (still static)
constexpr uint8_t  FUEL_LEVEL = 128;  // 50% (still static)

static const char VIN17[] = "1G1YY25R6X5100001";
static const char PART_NO[] = "M2-SIM-ECU";
static uint8_t g_session = 0x01;

// ---- SecurityAccess (0x27) fixture state (B1, sim-only) ----
// Seed: deterministic LCG so runs are reproducible. Key formula is an
// arbitrary TEST-ONLY fixture (key = seed ^ 0xA5A5A5A5) — NOT an OEM
// algorithm. Lockout after 3 bad keys (NRC 0x36); a successful 0x10
// session change resets attempts + lockout + unlock.
static uint32_t g_sec_seed = 0x12345678;
static int g_sec_attempts = 0;
static bool g_sec_unlocked = false;
static bool g_sec_locked = false;

enum class Sig : uint8_t { RPM, SPEED, COOLANT, THROTTLE, NONE };

struct Ramp {
    bool active = false;
    int from = 0;
    int to = 0;
    int steps = 0;   // number of intervals (>=1)
    int i = 0;       // 0..steps inclusive (steps+1 samples)
};

Ramp g_ramp_rpm, g_ramp_speed, g_ramp_coolant, g_ramp_throttle;

Ramp& rampFor(Sig s)
{
    switch (s) {
    case Sig::RPM: return g_ramp_rpm;
    case Sig::SPEED: return g_ramp_speed;
    case Sig::COOLANT: return g_ramp_coolant;
    case Sig::THROTTLE: return g_ramp_throttle;
    default: return g_ramp_rpm;
    }
}

int* valuePtr(Sig s)
{
    switch (s) {
    case Sig::RPM: return &g_rpm;
    case Sig::SPEED: return &g_speed;
    case Sig::COOLANT: return &g_coolant_c;
    case Sig::THROTTLE: return &g_throttle_pct;
    default: return &g_rpm;
    }
}

// Advance ramp one step and write into the live value. Called on PID read.
void advanceOnRead(Sig s)
{
    Ramp& r = rampFor(s);
    if (!r.active) return;
    int* v = valuePtr(s);
    // value at sample i: from + (to-from)*i/steps
    long num = (long)r.from + ((long)r.to - r.from) * r.i / r.steps;
    *v = (int)num;
    if (r.i >= r.steps) {
        r.active = false;  // hold at `to`
        *v = r.to;
    } else {
        r.i++;
    }
}

int clampRpm(int v) { return v < 0 ? 0 : (v > 16383 ? 16383 : v); }
int clampSpeed(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }
int clampCoolant(int v) { return v < -40 ? -40 : (v > 215 ? 215 : v); }
int clampThrottle(int v) { return v < 0 ? 0 : (v > 100 ? 100 : v); }

uint16_t rpmRaw()
{
    long raw = (long)g_rpm * 4;
    if (raw > 65535) raw = 65535;
    if (raw < 0) raw = 0;
    return (uint16_t)raw;
}

uint8_t coolantByte()
{
    int b = g_coolant_c + 40;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    return (uint8_t)b;
}

uint8_t throttleByte()
{
    return (uint8_t)((g_throttle_pct * 255) / 100);
}

// ---- Multi-ECU table (hardcoded; no config file) ----
// ECU 0 = default functional responder (preserves prior 7E0/7E8 path).
// ECU 1 = second physical-only ECU for multi-ECU coverage.
struct EcuSlot {
    uint32_t phys11;
    uint32_t resp11;
    uint32_t phys29;
    uint32_t resp29;
};

constexpr int kNumEcus = 2;
const EcuSlot g_ecus[kNumEcus] = {
    { 0x7E0ul, 0x7E8ul, 0x18DA10F1ul, 0x18DAF110ul },  // ECU 0
    { 0x7E1ul, 0x7E9ul, 0x18DA11F1ul, 0x18DAF111ul },  // ECU 1
};

bool isFunctional11(uint32_t id) { return id == 0x7DFul; }
bool isFunctional29(uint32_t id) { return id == 0x18DB33F1ul; }

// Resolve response ID for a request. Functional → ECU 0 only.
// Physical → matching ECU. Returns false if no ECU claims the request.
bool resolveResp(uint32_t txId, bool ext, uint32_t* respOut)
{
    if (!respOut) return false;
    if (!ext) {
        if (isFunctional11(txId)) {
            *respOut = g_ecus[0].resp11;
            return true;
        }
        for (int i = 0; i < kNumEcus; i++) {
            if (txId == g_ecus[i].phys11) {
                *respOut = g_ecus[i].resp11;
                return true;
            }
        }
        return false;
    }
    if (isFunctional29(txId)) {
        *respOut = g_ecus[0].resp29;
        return true;
    }
    for (int i = 0; i < kNumEcus; i++) {
        if (txId == g_ecus[i].phys29) {
            *respOut = g_ecus[i].resp29;
            return true;
        }
    }
    return false;
}

// ---- Fire-and-forget broadcasts (Can0 only; default OFF) ----
// Payloads INFERRED from Bolt-shaped test doc references; not claimed-real.
struct BcastFrame {
    uint32_t id;
    uint8_t data[8];
};

constexpr int kNumBcast = 4;
// Coherent parked-idle set, decoded per docs/bolt-ev/BOLT_EV_TEST.md §4:
// 0x0C9: d[0]&0xC0 ign ON, RPM = GET16(d,1)>>2 = 750.
// 0x3E9: GET16(d,0)/100 = 0 mph. 0x1A1: d[7]*100/256 = 0% throttle.
// 0x1F5: d[4] = 1 = Park.
const BcastFrame g_bcast_tbl[kNumBcast] = {
    { 0x0C9ul, { 0xC0, 0x0B, 0xB8, 0x00, 0x00, 0x00, 0x00, 0x00 } },
    { 0x3E9ul, { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } },
    { 0x1A1ul, { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } },
    { 0x1F5ul, { 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00 } },
};

bool g_bcast_enabled = false;
unsigned g_bcast_ticks = 0;  // how many tick commands have run

// ---- Fault-injection arms (vehicle faultresp …) ----
// Transfer-level (consumed at startMulti for the next MF response):
//   wrongsn | stall
// Frame-level one-shots (consumed on the next emit of that frame type;
// backing bytes stay intact, only the on-wire DLC / FC status changes):
//   shortsf|shortff|shortcf|shortfc <1..7>
//   badfc <0..15>
// `faultresp off` clears every arm. One dialect — no parallel short*/badfc
// command family.
enum class XferFault : uint8_t { Off = 0, WrongSn, Stall };
XferFault g_xfer_fault = XferFault::Off;
// -1 = unset; else declared DLC 1..7 (or 0..8 for FC) / FS 0..15
int8_t g_dlc_sf = -1;
int8_t g_dlc_ff = -1;
int8_t g_dlc_cf = -1;
int8_t g_dlc_fc = -1;
int8_t g_fs_fc  = -1;
// A2-2 WAIT-FC knob: number of WAIT FCs to emit before CTS on the next
// request-side multi-frame (startRxMulti). 0 = off. One-shot arm.
int8_t g_wait_fc = 0;

// vA17.0 gatejunk knob (test-only, RX-ID gate coverage): when armed, the
// next mode-01 response is preceded IN THE SAME receive window by
// hostile broadcast-shaped traffic on non-response IDs — Sf: one forged
// Single Frame on 0x0C9 carrying a 41 <pid> BE EF payload; Ff: six
// First Frames (len 20) on six distinct IDs, more than the firmware's
// 4 reassembly slots. One-shot: disarms as it fires. Needed because
// isotp::requestMulti drains the bus before transmitting, so traffic
// injected from the console between requests can never land inside a
// receive window — only the vehicle model can speak mid-window.
enum class GateJunk : uint8_t { Off = 0, Sf, Ff };
GateJunk g_gatejunk = GateJunk::Off;

void clearAllFaults()
{
    g_xfer_fault = XferFault::Off;
    g_dlc_sf = g_dlc_ff = g_dlc_cf = g_dlc_fc = -1;
    g_fs_fc = -1;
    g_wait_fc = 0;
}

// P2-2 AE-aware responder: heuristic AE detection state.
// g_ae_active set by detectAeOffset on each new SF/FF request.
bool g_ae_active = false;
uint8_t g_ae = 0;

// Pending multi-frame TX (ISO 15765-2 responder side).
// BS=0 → send all remaining CFs after one CTS FC (ISO default).
// BS=N → send at most N CFs, then wait for the next FC.
// STmin is enforced (B1): real sleep between CFs per the FC's STmin.
// FS≠CTS (Wait=1, Overflow=2) aborts the transfer.
// Single outstanding transfer only; a new SF request mid-transfer is a
// known stale-g_mf gap (out of scope for this change).
// Transfer-level fault is a one-shot copy of g_xfer_fault taken at startMulti.
struct MfPending {
    bool active;
    CANRaw* bus;
    uint32_t id;       // response CAN ID (7E8 / 18DAF110 / …)
    bool ext;
    uint32_t reqId;    // request CAN ID that started this transfer
    bool reqExt;       // request frame format
    bool reqFunctional; // request was functional (7DF / 18DB33F1)
    uint8_t data[64];
    uint16_t len;
    uint16_t sent;
    uint8_t sn;
    uint8_t stmin;     // last FC STmin byte (enforced: sleep between CFs)
    bool cfStarted;    // a CF has been emitted (STmin paces gaps, not first CF)
    XferFault fault;   // transfer-level fault for this transfer (Off = normal)
};
MfPending g_mf = {};

// True if txId is an FC address for the in-progress multi-frame.
// Physical requests: FC must come on the same request ID (a cross-ECU FC
// must not continue another ECU's transfer). Functional requests keep the
// loose rule: FC on any ECU address in the request's frame format.
bool isFcAddress(uint32_t id, bool ext)
{
    if (ext != g_mf.reqExt) return false;
    if (!g_mf.reqFunctional) return id == g_mf.reqId;
    if (!ext) {
        if (isFunctional11(id)) return true;
        for (int i = 0; i < kNumEcus; i++)
            if (id == g_ecus[i].phys11) return true;
        return false;
    }
    if (isFunctional29(id)) return true;
    for (int i = 0; i < kNumEcus; i++)
        if (id == g_ecus[i].phys29) return true;
    return false;
}

// Inject a frame. dlc defaults to 8; frame-level short* arms override it.
void injectRaw(CANRaw* bus, uint32_t id, bool ext, const uint8_t d[8],
               uint8_t dlc = 8)
{
    if (!bus) return;
    if (dlc > 8) dlc = 8;
    CAN_FRAME f;
    f.id = id;
    f.extended = ext ? 1 : 0;
    f.rtr = 0;
    f.length = dlc;
    memcpy(f.data.bytes, d, 8);
    bus->injectFrame(f);
}

inline bool isPciType(uint8_t b)
{
    const uint8_t t = b >> 4;
    return t <= 0x3;
}

uint8_t detectAeOffset(const CAN_FRAME& tx)
{
    if (tx.length >= 1 && isPciType(tx.data.bytes[0])) {
        g_ae_active = false;
        g_ae = 0;
        return 0;
    }
    if (tx.length >= 2 && isPciType(tx.data.bytes[1])) {
        g_ae_active = true;
        g_ae = tx.data.bytes[0];
        return 1;
    }
    return 0;  // unrecognisable — caller will drop
}

void injectSf(CANRaw* bus, uint32_t id, bool ext,
              const uint8_t* payload, uint8_t n)
{
    // With AE active the SF payload capacity shrinks by one (PCI + AE).
    const uint8_t ao = g_ae_active ? 1 : 0;
    const uint8_t maxN = (uint8_t)(7 - ao);
    if (!bus || n == 0 || n > maxN) return;
    uint8_t d[8];
    memset(d, 0, 8);
    if (ao) d[0] = g_ae;
    d[ao] = n;
    memcpy(d + ao + 1, payload, n);
    // shortsf: declared DLC override; backing bytes intact.
    uint8_t dlc = 8;
    if (g_dlc_sf >= 0) {
        dlc = (uint8_t)g_dlc_sf;
        g_dlc_sf = -1;
    }
    injectRaw(bus, id, ext, d, dlc);
}

void injectNrc(CANRaw* bus, uint32_t id, bool ext, uint8_t sid, uint8_t nrc)
{
    uint8_t p[3] = { 0x7F, sid, nrc };
    injectSf(bus, id, ext, p, 3);
}

// Test-only deferred single-frame response (P1 0x78 knob).
// Non-blocking: detaches a thread that sleeps then injects via the normal
// injectSf path so the real RX path is exercised. bus/id lifetime is the
// process; payload is copied. Keep delay well inside the firmware P2*
// window (default 5000 ms) with margin.
void scheduleInjectSf(CANRaw* bus, uint32_t id, bool ext,
                      const uint8_t* payload, uint8_t n, int delay_ms)
{
    if (!bus || !payload || n == 0 || n > 7 || delay_ms < 0) return;
    uint8_t copy[8];
    memcpy(copy, payload, n);
    std::thread([bus, id, ext, copy, n, delay_ms]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        injectSf(bus, id, ext, copy, n);
    }).detach();
}

void startMulti(CANRaw* bus, uint32_t id, bool ext,
                const uint8_t* payload, uint16_t len,
                uint32_t reqId, bool reqExt, bool reqFunctional)
{
    const uint8_t ao = g_ae_active ? 1 : 0;
    const uint8_t ffFirst = (uint8_t)(6 - ao);
    // With AE, SF capacity is 6; multi starts at len > (7-ao).
    if (!bus || len <= (uint8_t)(7 - ao) || len > sizeof(g_mf.data)) return;
    memcpy(g_mf.data, payload, len);
    g_mf.len = len;
    g_mf.bus = bus;
    g_mf.id = id;
    g_mf.ext = ext;
    g_mf.reqId = reqId;
    g_mf.reqExt = reqExt;
    g_mf.reqFunctional = reqFunctional;
    g_mf.sn = 1;
    g_mf.stmin = 0;
    g_mf.cfStarted = false;
    // Consume transfer-level one-shot for this MF only.
    g_mf.fault = g_xfer_fault;
    g_xfer_fault = XferFault::Off;
    g_mf.active = true;

    uint8_t ff[8];
    memset(ff, 0, 8);
    if (ao) ff[0] = g_ae;
    ff[ao]     = (uint8_t)(0x10 | ((len >> 8) & 0x0F));
    ff[ao + 1] = (uint8_t)(len & 0xFF);
    memcpy(ff + ao + 2, payload, ffFirst);
    g_mf.sent = ffFirst;
    // shortff: declared DLC override on the First Frame; backing bytes intact.
    uint8_t dlc = 8;
    if (g_dlc_ff >= 0) {
        dlc = (uint8_t)g_dlc_ff;
        g_dlc_ff = -1;
    }
    injectRaw(bus, id, ext, ff, dlc);
}

// Decode an ISO-TP STmin byte to a sleep.
// 0x00–0x7F → milliseconds; 0xF1–0xF9 → 100–900 µs;
// reserved (0x80–0xF0, 0xFA–0xFF) → 0.
void sleepStmin(uint8_t stmin)
{
    if (stmin <= 0x7F) {
        if (stmin == 0) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(stmin));
    } else if (stmin >= 0xF1 && stmin <= 0xF9) {
        std::this_thread::sleep_for(
            std::chrono::microseconds((stmin - 0xF0) * 100));
    }
}

// Emit up to `budget` consecutive frames (budget==0 → unlimited for this block).
// Returns true if the transfer is fully complete.
// STmin paces the gaps between CFs (sleep before every CF after the first).
// Faults applied here:
//   WrongSn  — after the first CF (SN=1), next SN is forced to 3 (skip 2)
//   shortcf  — one-shot declared DLC on the next CF only (backing bytes intact)
bool emitCfBlock(uint8_t budget)
{
    const uint8_t ao = g_ae_active ? 1 : 0;
    const uint8_t cfCap = (uint8_t)(7 - ao);
    uint8_t emitted = 0;
    while (g_mf.sent < g_mf.len) {
        if (budget != 0 && emitted >= budget) return false;
        if (g_mf.cfStarted) sleepStmin(g_mf.stmin);
        uint8_t cf[8];
        memset(cf, 0, 8);
        if (ao) cf[0] = g_ae;
        cf[ao] = 0x20 | (g_mf.sn & 0x0F);
        uint8_t n = (uint8_t)((g_mf.len - g_mf.sent > cfCap)
                                  ? cfCap : (g_mf.len - g_mf.sent));
        memcpy(cf + ao + 1, g_mf.data + g_mf.sent, n);
        uint8_t dlc = 8;
        if (g_dlc_cf >= 0) {
            dlc = (uint8_t)g_dlc_cf;
            g_dlc_cf = -1;  // one-shot: only the next CF
        }
        injectRaw(g_mf.bus, g_mf.id, g_mf.ext, cf, dlc);
        g_mf.sent = (uint16_t)(g_mf.sent + n);
        // Advance SN; WrongSn skips 2 after the first CF.
        if (g_mf.fault == XferFault::WrongSn && !g_mf.cfStarted) {
            // Just emitted SN=1; next must be 3 (skip 2).
            g_mf.sn = 3;
        } else {
            g_mf.sn = (uint8_t)((g_mf.sn + 1) & 0x0F);
        }
        g_mf.cfStarted = true;
        emitted++;
    }
    g_mf.active = false;
    return true;
}

void continueMultiOnFc(CANRaw* bus, const CAN_FRAME& tx)
{
    if (!g_mf.active || g_mf.bus != bus) return;
    const uint8_t ao = g_ae_active ? 1 : 0;
    if (tx.length < (uint8_t)(3 + ao)) return;
    // AE mismatch → ignore (not our FC).
    if (ao && tx.data.bytes[0] != g_ae) return;
    const uint8_t pci = tx.data.bytes[ao];
    if ((pci & 0xF0) != 0x30) return;  // not FC
    const uint8_t fs = pci & 0x0F;
    if (fs == 1 || fs == 2) {
        // Wait or Overflow → abort
        g_mf.active = false;
        return;
    }
    if (fs != 0) return;  // unknown FS

    // stall: ignore the FC entirely — no CFs, so the firmware's N_Cr fires.
    if (g_mf.fault == XferFault::Stall) {
        g_mf.active = false;
        return;
    }

    g_mf.stmin = tx.data.bytes[ao + 2];
    const uint8_t bs = tx.data.bytes[ao + 1];
    emitCfBlock(bs);  // bs==0 → all remaining
}

// Forward: defined below (UDS service dispatch).
bool handleUds(CANRaw* bus, uint32_t respId, bool ext,
               const uint8_t* req, uint16_t reqLen, uint32_t reqId);

// ---- Multi-frame request receive (B1, ISO 15765-2 requester side) ----
// FF → FC (BS=0, STmin=0) → CF reassembly → dispatch to handleUds.
// One outstanding MF request per bus (Can0/Can1 slots); a new FF/SF on a
// bus aborts that bus's in-progress reception. No wall-clock timeout —
// tests drive sequences to completion. Buffer 256 B; FF length > 256 →
// FC Overflow (FS=2), no dispatch. 32-bit FF escape supported
// (FF length 0 → 32-bit length from bytes 2–5).
struct RxPending {
    bool active;
    CANRaw* bus;
    uint32_t reqId;
    uint32_t respId;
    bool ext;
    uint8_t data[256];
    uint16_t total;
    uint16_t received;
    uint8_t nextSn;  // expected CF sequence number (starts at 1)
};
RxPending g_rx[2] = {};

RxPending* rxSlot(CANRaw* bus)
{
    for (int i = 0; i < 2; i++)
        if (g_rx[i].bus == bus) return &g_rx[i];
    for (int i = 0; i < 2; i++)
        if (g_rx[i].bus == nullptr) { g_rx[i].bus = bus; return &g_rx[i]; }
    return nullptr;
}

void abortRx(CANRaw* bus)
{
    RxPending* rx = rxSlot(bus);
    if (rx) rx->active = false;
}

void sendFlowControl(RxPending* rx, uint8_t fs)
{
    // badfc: one-shot Flow Status override on the next FC we emit.
    if (g_fs_fc >= 0) {
        fs = (uint8_t)(g_fs_fc & 0x0F);
        g_fs_fc = -1;
    }
    const uint8_t ao = g_ae_active ? 1 : 0;
    uint8_t fc[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    if (ao) fc[0] = g_ae;
    fc[ao]     = (uint8_t)(0x30 | (fs & 0x0F));
    fc[ao + 1] = 0x00;  // BS
    fc[ao + 2] = 0x00;  // STmin
    // shortfc: one-shot declared DLC override; backing bytes intact.
    uint8_t dlc = 8;
    if (g_dlc_fc >= 0) {
        dlc = (uint8_t)g_dlc_fc;
        g_dlc_fc = -1;
    }
    injectRaw(rx->bus, rx->respId, rx->ext, fc, dlc);
}

// Start RX reassembly on an FF. Consumes the frame.
void startRxMulti(CANRaw* bus, const CAN_FRAME& tx, uint32_t respId)
{
    const bool ext = tx.extended != 0;
    const uint8_t ao = g_ae_active ? 1 : 0;
    if (tx.length < (uint8_t)(2 + ao)) return;
    const uint8_t* p = tx.data.bytes + ao;
    const bool escaped = ((p[0] & 0x0F) << 8 | p[1]) == 0;
    uint32_t total = 0;
    uint8_t hdr = (uint8_t)(2 + ao);  // offset of first payload byte in the FF
    if (escaped) {
        // 32-bit escape: length in bytes (ao+2)..(ao+5), payload at ao+6.
        if (tx.length < (uint8_t)(6 + ao)) return;
        total = ((uint32_t)p[2] << 24) |
                ((uint32_t)p[3] << 16) |
                ((uint32_t)p[4] << 8) |
                (uint32_t)p[5];
        hdr = (uint8_t)(6 + ao);
    } else {
        total = (uint32_t)(((p[0] & 0x0F) << 8) | p[1]);
    }
    // FF with SF-sized length is invalid (capacity shrinks by ao).
    if (total < (uint8_t)(8 - ao)) return;
    RxPending* rx = rxSlot(bus);
    if (!rx) return;
    // New FF aborts any in-progress reception on this bus.
    rx->active = false;
    rx->bus = bus;
    rx->respId = respId;
    rx->ext = ext;
    if (total > sizeof(rx->data)) {
        // Too big for the buffer: FC Overflow, no dispatch, no reassembly.
        sendFlowControl(rx, 2);
        return;
    }
    rx->active = true;
    rx->reqId = tx.id;
    rx->total = (uint16_t)total;
    // FF never completes the transfer (payload in FF is at most 6-ao).
    uint8_t n = tx.length > hdr ? (uint8_t)(tx.length - hdr) : 0;
    memcpy(rx->data, tx.data.bytes + hdr, n);
    rx->received = n;
    rx->nextSn = 1;
    // A2-2: emit N WAIT FCs then CTS (instant back-to-back). Firmware
    // restarts N_Bs on each WAIT and fails on the 3rd consecutive WAIT.
    while (g_wait_fc > 0) {
        sendFlowControl(rx, 1);  // FS=WAIT
        g_wait_fc--;
    }
    sendFlowControl(rx, 0);  // CTS, BS=0, STmin=0
}

// Continue RX reassembly on a CF. Consumes the frame.
void continueRxMulti(CANRaw* bus, const CAN_FRAME& tx)
{
    RxPending* rx = rxSlot(bus);
    if (!rx || !rx->active) return;
    const uint8_t ao = g_ae_active ? 1 : 0;
    // AE mismatch on a CF aborts (firmware does the same).
    if (ao && tx.data.bytes[0] != g_ae) { rx->active = false; return; }
    if (tx.length < (uint8_t)(1 + ao)) return;
    const uint8_t sn = tx.data.bytes[ao] & 0x0F;
    if (sn != rx->nextSn) { rx->active = false; return; }  // wrong SN → abort
    uint16_t remain = (uint16_t)(rx->total - rx->received);
    uint8_t avail = tx.length > (uint8_t)(1 + ao)
                        ? (uint8_t)(tx.length - 1 - ao) : 0;
    uint8_t n = avail < remain ? avail : (uint8_t)remain;
    memcpy(rx->data + rx->received, tx.data.bytes + 1 + ao, n);
    rx->received = (uint16_t)(rx->received + n);
    rx->nextSn = (uint8_t)((rx->nextSn + 1) & 0x0F);
    if (rx->received >= rx->total) {
        rx->active = false;
        handleUds(bus, rx->respId, rx->ext, rx->data, rx->total, rx->reqId);
    }
}

uint8_t buildMode01(uint8_t pid, uint8_t* out, uint8_t outMax)
{
    if (outMax < 2) return 0;
    out[0] = 0x41;
    out[1] = pid;
    switch (pid) {
    case 0x00:
        // ISO 15031 / SAE J1979: PID 0x00 bitfield covers PIDs 0x01–0x20.
        // Bit for PID n = byte[(n-1)/8] bit[7-((n-1)%8)].
        // Implemented in this range: 05,0B,0C,0D,0F,11,1C.
        // Also set PID 0x20 so clients know to query 0120 (we implement 0x2F).
        if (outMax < 6) return 0;
        out[2] = 0x08; // 05
        out[3] = 0x3A; // 0B,0C,0D,0F
        out[4] = 0x80; // 11
        out[5] = 0x11; // 1C (bit4) + 20 (bit0, next-range pointer)
        return 6;
    case 0x20:
        // PIDs 0x21–0x40. Implemented: 0x2F only.
        // offset from 0x21: 0x2F-0x21=14 → byte1 bit1 → 0x02
        if (outMax < 6) return 0;
        out[2] = 0x00;
        out[3] = 0x02; // 2F
        out[4] = 0x00;
        out[5] = 0x00; // no 0x40 pointer (nothing in 41–60)
        return 6;
    case 0x05:
        advanceOnRead(Sig::COOLANT);
        if (outMax < 3) return 0;
        out[2] = coolantByte();
        return 3;
    case 0x0B:
        if (outMax < 3) return 0;
        out[2] = MAP_KPA;
        return 3;
    case 0x0C:
        advanceOnRead(Sig::RPM);
        if (outMax < 4) return 0;
        {
            uint16_t raw = rpmRaw();
            out[2] = (uint8_t)(raw >> 8);
            out[3] = (uint8_t)(raw & 0xFF);
        }
        return 4;
    case 0x0D:
        advanceOnRead(Sig::SPEED);
        if (outMax < 3) return 0;
        out[2] = (uint8_t)clampSpeed(g_speed);
        return 3;
    case 0x0F:
        if (outMax < 3) return 0;
        out[2] = IAT;
        return 3;
    case 0x11:
        advanceOnRead(Sig::THROTTLE);
        if (outMax < 3) return 0;
        out[2] = throttleByte();
        return 3;
    case 0x1C:
        if (outMax < 3) return 0;
        out[2] = 0x01;
        return 3;
    case 0x2F:
        if (outMax < 3) return 0;
        out[2] = FUEL_LEVEL;
        return 3;
    default:
        return 0;
    }
}

bool handleUds(CANRaw* bus, uint32_t respId, bool ext,
               const uint8_t* req, uint16_t reqLen, uint32_t reqId)
{
    if (reqLen < 1) return false;
    const uint8_t sid = req[0];
    const bool reqFunctional =
        ext ? isFunctional29(reqId) : isFunctional11(reqId);

    switch (sid) {
    case 0x10: {
        if (reqLen < 2) { injectNrc(bus, respId, ext, sid, 0x13); return true; }
        uint8_t sess = req[1];
        if (sess != 0x01 && sess != 0x02 && sess != 0x03) {
            injectNrc(bus, respId, ext, sid, 0x12);
            return true;
        }
        g_session = sess;
        // Session change resets SecurityAccess state (B1).
        g_sec_attempts = 0;
        g_sec_unlocked = false;
        g_sec_locked = false;
        // 0x50 + session + P2/P2* FIXTURE bytes. P2 is 1 ms units
        // (0x0032 = 50 ms); P2* is 10 ms units per ISO 14229-1
        // (0x01F4 = 500 x 10 ms = 5000 ms). B2 cross-check caught the
        // original 0x1388, which decodes to 50 s, not 5000 ms.
        uint8_t p[6] = { 0x50, sess, 0x00, 0x32, 0x01, 0xF4 };
        injectSf(bus, respId, ext, p, 6);
        return true;
    }
    case 0x3E: {
        if (reqLen < 2) { injectNrc(bus, respId, ext, sid, 0x13); return true; }
        if (req[1] == 0x80) return true;
        uint8_t p[2] = { 0x7E, (uint8_t)(req[1] & 0x7F) };
        injectSf(bus, respId, ext, p, 2);
        return true;
    }
    case 0x22: {
        if (reqLen < 3) { injectNrc(bus, respId, ext, sid, 0x13); return true; }
        uint16_t did = (uint16_t)((req[1] << 8) | req[2]);
        uint8_t buf[48];
        buf[0] = 0x62;
        buf[1] = req[1];
        buf[2] = req[2];
        uint16_t plen = 3;

        switch (did) {
        case 0xF186:
            buf[3] = g_session;
            injectSf(bus, respId, ext, buf, 4);
            return true;
        case 0xF187: case 0xF188: case 0xF18A: case 0xF197: {
            size_t sl = strlen(PART_NO);
            memcpy(buf + 3, PART_NO, sl);
            plen = (uint16_t)(3 + sl);
            if (plen <= 7) injectSf(bus, respId, ext, buf, (uint8_t)plen);
            else startMulti(bus, respId, ext, buf, plen,
                            reqId, ext, reqFunctional);
            return true;
        }
        case 0xF190: {
            memcpy(buf + 3, VIN17, 17);
            startMulti(bus, respId, ext, buf, 20, reqId, ext, reqFunctional);
            return true;
        }
        default:
            injectNrc(bus, respId, ext, sid, 0x31);
            return true;
        }
    }
    case 0x19: {
        if (reqLen < 2) { injectNrc(bus, respId, ext, sid, 0x13); return true; }
        if (req[1] == 0x02) {
            uint8_t p[3] = { 0x59, 0x02, 0xFF };
            injectSf(bus, respId, ext, p, 3);
            return true;
        }
        injectNrc(bus, respId, ext, sid, 0x12);
        return true;
    }
    case 0x27: {
        // SecurityAccess, levels 1 (seed) / 2 (key) only (B1).
        // Key = seed ^ 0xA5A5A5A5 — TEST-ONLY fixture formula, NOT an OEM
        // algorithm. 3 bad keys → lockout (NRC 0x36) until a 0x10 reset.
        if (reqLen < 2) { injectNrc(bus, respId, ext, sid, 0x13); return true; }
        uint8_t level = req[1];
        if (level != 0x01 && level != 0x02) {
            injectNrc(bus, respId, ext, sid, 0x12);
            return true;
        }
        if (g_sec_locked) {
            injectNrc(bus, respId, ext, sid, 0x36);
            return true;
        }
        if (level == 0x01) {
            // Varying seed: deterministic LCG step per request.
            g_sec_seed = g_sec_seed * 1103515245ul + 12345ul;
            uint8_t p[6] = { 0x67, level,
                             (uint8_t)(g_sec_seed >> 24),
                             (uint8_t)(g_sec_seed >> 16),
                             (uint8_t)(g_sec_seed >> 8),
                             (uint8_t)g_sec_seed };
            injectSf(bus, respId, ext, p, 6);
            return true;
        }
        // level == 0x02: key check (needs 4 key bytes).
        if (reqLen < 6) { injectNrc(bus, respId, ext, sid, 0x13); return true; }
        uint32_t key = ((uint32_t)req[2] << 24) | ((uint32_t)req[3] << 16) |
                       ((uint32_t)req[4] << 8) | (uint32_t)req[5];
        if (key == (g_sec_seed ^ 0xA5A5A5A5ul)) {
            g_sec_unlocked = true;
            g_sec_attempts = 0;
            uint8_t p[2] = { 0x67, level };
            injectSf(bus, respId, ext, p, 2);
            return true;
        }
        if (++g_sec_attempts >= 3) g_sec_locked = true;
        injectNrc(bus, respId, ext, sid, g_sec_locked ? 0x36 : 0x35);
        return true;
    }
    case 0x11:
        injectNrc(bus, respId, ext, sid, 0x22);
        return true;
    case 0x14: {
        // D1 test support (2026-10-30): ClearDiagnosticInformation
        // positive response 0x54. The sim ECU holds no DTC list
        // (0x19 sub 02 returns a fixed fixture), so this is an ack
        // only — it pins arm/execute in test_uds_arm_confirm.py, not
        // actual DTC clearing. Short form (no group bytes) → NRC 0x13,
        // matching the other services' length checks.
        if (reqLen < 4) { injectNrc(bus, respId, ext, sid, 0x13); return true; }
        uint8_t p[1] = { 0x54 };
        injectSf(bus, respId, ext, p, 1);
        return true;
    }
    case 0x31: {
        // Test-only RoutineControl RID F0xx — 0x78 emission knob (P1).
        // Completely inert unless invoked with sub-function 0x01 and RID
        // 0xF0 <mode>. Default path (any other 0x31) stays NRC 0x11 so
        // existing tests are unchanged. Modes:
        //   0x01: 7F 31 78 immediately, then 71 01 F0 01 after ~2000 ms
        //   0x02: 7F 31 78, 7F 31 78 (~400 ms later), then positive
        //   0x03: 7F 31 78, then 7F 31 22 after ~1500 ms
        //   0x04: 7F 31 78, then silence
        // All responses are real single frames via injectSf / scheduleInjectSf.
        if (reqLen < 4 || req[1] != 0x01 || req[2] != 0xF0) {
            injectNrc(bus, respId, ext, sid, 0x11);
            return true;
        }
        const uint8_t mode = req[3];
        const uint8_t nrc78[3] = { 0x7F, 0x31, 0x78 };
        const uint8_t pos[4]   = { 0x71, 0x01, 0xF0, 0x01 };
        const uint8_t nrc22[3] = { 0x7F, 0x31, 0x22 };

        switch (mode) {
        case 0x01:
            injectSf(bus, respId, ext, nrc78, 3);
            scheduleInjectSf(bus, respId, ext, pos, 4, 2000);
            return true;
        case 0x02:
            injectSf(bus, respId, ext, nrc78, 3);
            scheduleInjectSf(bus, respId, ext, nrc78, 3, 400);
            scheduleInjectSf(bus, respId, ext, pos, 4, 2000);
            return true;
        case 0x03:
            injectSf(bus, respId, ext, nrc78, 3);
            scheduleInjectSf(bus, respId, ext, nrc22, 3, 1500);
            return true;
        case 0x04:
            injectSf(bus, respId, ext, nrc78, 3);
            return true;
        default:
            injectNrc(bus, respId, ext, sid, 0x12);  // subFunctionNotSupported
            return true;
        }
    }
    default:
        injectNrc(bus, respId, ext, sid, 0x11);
        return true;
    }
}

Sig parseSig(const char* name)
{
    if (!name) return Sig::NONE;
    if (!strcasecmp(name, "rpm")) return Sig::RPM;
    if (!strcasecmp(name, "speed")) return Sig::SPEED;
    if (!strcasecmp(name, "coolant")) return Sig::COOLANT;
    if (!strcasecmp(name, "throttle")) return Sig::THROTTLE;
    return Sig::NONE;
}

const char* sigName(Sig s)
{
    switch (s) {
    case Sig::RPM: return "rpm";
    case Sig::SPEED: return "speed";
    case Sig::COOLANT: return "coolant";
    case Sig::THROTTLE: return "throttle";
    default: return "?";
    }
}

// Inject one period of all broadcast frames onto Can0. No-op if disabled.
void tickBroadcasts()
{
    if (!g_bcast_enabled) return;
    for (int i = 0; i < kNumBcast; i++) {
        injectRaw(&::Can0, g_bcast_tbl[i].id, false, g_bcast_tbl[i].data);
    }
    g_bcast_ticks++;
}

}  // namespace

void setEnabled(bool on) { g_enabled = on; }
bool enabled() { return g_enabled; }

bool handleConsoleLine(const char* line,
                       void (*reply)(const char* msg, void* ctx),
                       void* ctx)
{
    if (!line || !reply) return false;
    // skip leading whitespace
    while (*line == ' ' || *line == '\t') line++;

    // ---- can inject|tx|rx ----
    // inject: RX queue only (no vehicle_ecu). tx: sendFrame → onTx.
    // rx: drain/print RX queue (vehicle_ecu responses land here).
    if (strncasecmp(line, "can", 3) == 0 &&
        (line[3] == '\0' || line[3] == ' ' || line[3] == '\t')) {
        const char* p = line + 3;
        while (*p == ' ' || *p == '\t') p++;
        char buf[160];
        strncpy(buf, p, sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';
        char* args[6] = {};
        int nargs = 0;
        char* save = nullptr;
        for (char* t = strtok_r(buf, " \t", &save); t && nargs < 6;
             t = strtok_r(nullptr, " \t", &save)) {
            args[nargs++] = t;
        }
        if (nargs == 0 || !strcasecmp(args[0], "help")) {
            reply("can inject <0|1> <idHex> <dataHex>  # RX only", ctx);
            reply("can tx <0|1> <idHex> <dataHex>      # sendFrame → vehicle_ecu", ctx);
            reply("can rx <0|1>                        # drain/print RX queue", ctx);
            return true;
        }

        if ((!strcasecmp(args[0], "inject") || !strcasecmp(args[0], "tx"))
            && nargs >= 4) {
            const bool do_tx = !strcasecmp(args[0], "tx");
            char* e = nullptr;
            long busn = strtol(args[1], &e, 10);
            if (*e || (busn != 0 && busn != 1)) {
                reply("ERR bus must be 0 or 1", ctx);
                return true;
            }
            unsigned long id = strtoul(args[2], &e, 16);
            if (*e || id > 0x1FFFFFFFul) {
                reply("ERR bad idHex", ctx);
                return true;
            }
            const char* hex = args[3];
            size_t hlen = strlen(hex);
            if (hlen == 0 || (hlen % 2) != 0 || hlen > 16) {
                reply("ERR dataHex must be 1..8 bytes (even hex digits)", ctx);
                return true;
            }
            CAN_FRAME f{};
            f.id = (uint32_t)id;
            f.extended = (id > 0x7FFul) ? 1 : 0;
            f.rtr = 0;
            f.length = (uint8_t)(hlen / 2);
            for (uint8_t i = 0; i < f.length; i++) {
                char pair[3] = { hex[i * 2], hex[i * 2 + 1], 0 };
                f.data.bytes[i] = (uint8_t)strtoul(pair, nullptr, 16);
            }
            CANRaw* busp = (busn == 0) ? &Can0 : &Can1;
            if (do_tx) {
                if (!busp->begun()) busp->begin(500000);
                if (!busp->sendFrame(f)) {
                    reply("ERR sendFrame (bus not begun?)", ctx);
                    return true;
                }
                reply("OK tx", ctx);
            } else {
                busp->injectFrame(f);
                reply("OK inject", ctx);
            }
            return true;
        }

        if (!strcasecmp(args[0], "rx") && nargs >= 2) {
            int bus = atoi(args[1]);
            if (bus != 0 && bus != 1) {
                reply("ERR bus must be 0 or 1", ctx);
                return true;
            }
            CANRaw* busp = (bus == 0) ? &Can0 : &Can1;
            uint16_t n = busp->available();
            if (n == 0) {
                reply("OK rx empty", ctx);
                return true;
            }
            char hdr[40];
            snprintf(hdr, sizeof(hdr), "OK rx bus=%d count=%u", bus, (unsigned)n);
            reply(hdr, ctx);
            for (uint16_t i = 0; i < n && i < 32; i++) {
                CAN_FRAME f;
                if (!busp->read(f)) break;
                char linebuf[96];
                int pos = snprintf(linebuf, sizeof(linebuf), "  %s%lX#",
                                   f.extended ? "ext:" : "",
                                   (unsigned long)f.id);
                for (uint8_t b = 0; b < f.length && pos < (int)sizeof(linebuf) - 3;
                     b++) {
                    pos += snprintf(linebuf + pos, sizeof(linebuf) - (size_t)pos,
                                    "%02X", f.data.bytes[b]);
                }
                reply(linebuf, ctx);
            }
            return true;
        }

        reply("ERR can help", ctx);
        return true;
    }

    // ---- vehicle … ----
    if (strncasecmp(line, "vehicle", 7) != 0 ||
        (line[7] != '\0' && line[7] != ' ' && line[7] != '\t')) {
        return false;
    }
    const char* p = line + 7;
    while (*p == ' ' || *p == '\t') p++;

    if (*p == '\0' ||
        (strncasecmp(p, "help", 4) == 0 &&
         (p[4] == '\0' || p[4] == ' ' || p[4] == '\t'))) {
        reply("vehicle set  rpm|speed|coolant|throttle <value>", ctx);
        reply("vehicle ramp rpm|speed|coolant|throttle <from> <to> <steps>", ctx);
        reply("vehicle show", ctx);
        reply("vehicle broadcast on|off|status|tick", ctx);
        reply("vehicle faultresp off|wrongsn|stall", ctx);
        reply("vehicle faultresp shortsf|shortff|shortcf|shortfc <1..7>", ctx);
        reply("vehicle faultresp badfc <0..15>", ctx);
        reply("vehicle faultresp waitfc <0..3>", ctx);
        reply("vehicle gatejunk off|sf|ff  # vA17.0: hostile traffic before next mode-01 response (one-shot)", ctx);
        return true;
    }

    // vehicle faultresp …  (transfer-level + frame-level one-shots)
    if (strncasecmp(p, "faultresp", 9) == 0 &&
        (p[9] == '\0' || p[9] == ' ' || p[9] == '\t')) {
        const char* q = p + 9;
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '\0' || !strcasecmp(q, "status")) {
            char msg[96];
            const char* xf = "off";
            if (g_xfer_fault == XferFault::WrongSn) xf = "wrongsn";
            else if (g_xfer_fault == XferFault::Stall) xf = "stall";
            snprintf(msg, sizeof(msg),
                     "faultresp xfer=%s sf=%d ff=%d cf=%d fc=%d fs=%d waitfc=%d",
                     xf, (int)g_dlc_sf, (int)g_dlc_ff, (int)g_dlc_cf,
                     (int)g_dlc_fc, (int)g_fs_fc, (int)g_wait_fc);
            reply(msg, ctx);
            return true;
        }
        if (!strcasecmp(q, "off")) {
            clearAllFaults();
            reply("OK faultresp off", ctx);
            return true;
        }
        if (!strcasecmp(q, "wrongsn")) {
            g_xfer_fault = XferFault::WrongSn;
            reply("OK faultresp wrongsn (one-shot)", ctx);
            return true;
        }
        if (!strcasecmp(q, "stall")) {
            g_xfer_fault = XferFault::Stall;
            reply("OK faultresp stall (one-shot)", ctx);
            return true;
        }
        // shortsf|shortff|shortcf|shortfc <1..7>
        {
            char kind[16] = {};
            int dlc = -1;
            char extra[2] = {};
            if (sscanf(q, "%15s %d %1s", kind, &dlc, extra) == 2 &&
                dlc >= 1 && dlc <= 7) {
                if (!strcasecmp(kind, "shortsf")) {
                    g_dlc_sf = (int8_t)dlc;
                    reply("OK faultresp shortsf (one-shot)", ctx);
                    return true;
                }
                if (!strcasecmp(kind, "shortff")) {
                    g_dlc_ff = (int8_t)dlc;
                    reply("OK faultresp shortff (one-shot)", ctx);
                    return true;
                }
                if (!strcasecmp(kind, "shortcf")) {
                    g_dlc_cf = (int8_t)dlc;
                    reply("OK faultresp shortcf (one-shot)", ctx);
                    return true;
                }
                if (!strcasecmp(kind, "shortfc")) {
                    g_dlc_fc = (int8_t)dlc;
                    reply("OK faultresp shortfc (one-shot)", ctx);
                    return true;
                }
            }
        }
        // badfc <0..15>
        {
            char kind[16] = {};
            int fs = -1;
            char extra[2] = {};
            if (sscanf(q, "%15s %d %1s", kind, &fs, extra) == 2 &&
                !strcasecmp(kind, "badfc") && fs >= 0 && fs <= 15) {
                g_fs_fc = (int8_t)fs;
                reply("OK faultresp badfc (one-shot)", ctx);
                return true;
            }
        }
        // waitfc <0..3> — A2-2: N WAIT FCs before CTS on next request MF
        {
            char kind[16] = {};
            int n = -1;
            char extra[2] = {};
            if (sscanf(q, "%15s %d %1s", kind, &n, extra) == 2 &&
                !strcasecmp(kind, "waitfc") && n >= 0 && n <= 3) {
                g_wait_fc = (int8_t)n;
                if (n == 0)
                    reply("OK faultresp waitfc off", ctx);
                else
                    reply("OK faultresp waitfc (one-shot)", ctx);
                return true;
            }
        }
        reply("ERR usage: vehicle faultresp off|wrongsn|stall", ctx);
        reply("ERR        vehicle faultresp shortsf|shortff|shortcf|shortfc <1..7>", ctx);
        reply("ERR        vehicle faultresp badfc <0..15>|waitfc <0..3>", ctx);
        return true;
    }

    // vehicle show
    if (!strcasecmp(p, "show")) {
        char msg[128];
        snprintf(msg, sizeof(msg),
                 "rpm=%d speed=%d coolant=%d throttle=%d bcast=%s ticks=%u",
                 g_rpm, g_speed, g_coolant_c, g_throttle_pct,
                 g_bcast_enabled ? "on" : "off", g_bcast_ticks);
        reply(msg, ctx);
        auto rampNote = [&](Sig s) {
            Ramp& r = rampFor(s);
            if (!r.active) return;
            char m[80];
            snprintf(m, sizeof(m), "  ramp %s %d->%d step %d/%d",
                     sigName(s), r.from, r.to, r.i, r.steps);
            reply(m, ctx);
        };
        rampNote(Sig::RPM);
        rampNote(Sig::SPEED);
        rampNote(Sig::COOLANT);
        rampNote(Sig::THROTTLE);
        return true;
    }

    // vehicle broadcast on|off|status|tick
    if (strncasecmp(p, "broadcast", 9) == 0 &&
        (p[9] == '\0' || p[9] == ' ' || p[9] == '\t')) {
        const char* q = p + 9;
        while (*q == ' ' || *q == '\t') q++;
        if (!strcasecmp(q, "on")) {
            g_bcast_enabled = true;
            reply("OK broadcast on", ctx);
            return true;
        }
        if (!strcasecmp(q, "off")) {
            g_bcast_enabled = false;
            reply("OK broadcast off", ctx);
            return true;
        }
        if (!strcasecmp(q, "status") || *q == '\0') {
            char msg[80];
            snprintf(msg, sizeof(msg), "broadcast %s ticks=%u frames=%d",
                     g_bcast_enabled ? "on" : "off",
                     g_bcast_ticks, kNumBcast);
            reply(msg, ctx);
            return true;
        }
        if (!strcasecmp(q, "tick")) {
            if (!g_bcast_enabled) {
                reply("OK tick (broadcast off — no frames)", ctx);
                return true;
            }
            tickBroadcasts();
            char msg[64];
            snprintf(msg, sizeof(msg), "OK tick %d frames (ticks=%u)",
                     kNumBcast, g_bcast_ticks);
            reply(msg, ctx);
            return true;
        }
        reply("ERR usage: vehicle broadcast on|off|status|tick", ctx);
        return true;
    }

    // vehicle gatejunk off|sf|ff (vA17.0, one-shot; see g_gatejunk)
    if (strncasecmp(p, "gatejunk", 8) == 0 &&
        (p[8] == '\0' || p[8] == ' ' || p[8] == '\t')) {
        const char* q = p + 8;
        while (*q == ' ' || *q == '\t') q++;
        if (!strcasecmp(q, "off")) {
            g_gatejunk = GateJunk::Off;
            reply("OK gatejunk off", ctx);
            return true;
        }
        if (!strcasecmp(q, "sf")) {
            g_gatejunk = GateJunk::Sf;
            reply("OK gatejunk sf", ctx);
            return true;
        }
        if (!strcasecmp(q, "ff")) {
            g_gatejunk = GateJunk::Ff;
            reply("OK gatejunk ff", ctx);
            return true;
        }
        reply("ERR usage: vehicle gatejunk off|sf|ff", ctx);
        return true;
    }

    // vehicle set <sig> <value>
    if (strncasecmp(p, "set", 3) == 0 &&
        (p[3] == ' ' || p[3] == '\t')) {
        char name[16];
        char extra[2] = {};
        long v = 0;
        // %li = strtol base 0 (decimal / 0x-hex / 0-octal, as before).
        // A third field means trailing garbage → reject.
        if (sscanf(p + 3, " %15s %li %1s", name, &v, extra) != 2) {
            reply("ERR usage: vehicle set <sig> <value>", ctx);
            return true;
        }
        Sig s = parseSig(name);
        if (s == Sig::NONE) {
            reply("ERR sig: rpm|speed|coolant|throttle", ctx);
            return true;
        }
        switch (s) {
        case Sig::RPM: g_rpm = clampRpm((int)v); rampFor(s).active = false; break;
        case Sig::SPEED: g_speed = clampSpeed((int)v); rampFor(s).active = false; break;
        case Sig::COOLANT: g_coolant_c = clampCoolant((int)v); rampFor(s).active = false; break;
        case Sig::THROTTLE: g_throttle_pct = clampThrottle((int)v); rampFor(s).active = false; break;
        default: break;
        }
        char msg[64];
        snprintf(msg, sizeof(msg), "OK %s=%d", sigName(s), *valuePtr(s));
        reply(msg, ctx);
        return true;
    }

    // vehicle ramp <sig> <from> <to> <steps>
    if (strncasecmp(p, "ramp", 4) == 0 &&
        (p[4] == ' ' || p[4] == '\t')) {
        char name[16];
        char extra[2] = {};
        long from = 0, to = 0, steps = 0;
        const char* rp = p + 4;
        while (*rp == ' ' || *rp == '\t') rp++;
        // %li = strtol base 0; a fifth field means trailing garbage → reject.
        if (sscanf(rp, "%15s %li %li %li %1s", name, &from, &to, &steps, extra) != 4) {
            reply("ERR usage: vehicle ramp <sig> <from> <to> <steps>", ctx);
            return true;
        }
        Sig s = parseSig(name);
        if (s == Sig::NONE || steps < 1 || steps > 10000) {
            reply("ERR usage: vehicle ramp <sig> <from> <to> <steps>", ctx);
            return true;
        }
        int f = (int)from, t = (int)to;
        switch (s) {
        case Sig::RPM: f = clampRpm(f); t = clampRpm(t); break;
        case Sig::SPEED: f = clampSpeed(f); t = clampSpeed(t); break;
        case Sig::COOLANT: f = clampCoolant(f); t = clampCoolant(t); break;
        case Sig::THROTTLE: f = clampThrottle(f); t = clampThrottle(t); break;
        default: break;
        }
        Ramp& r = rampFor(s);
        r.active = true;
        r.from = f;
        r.to = t;
        r.steps = (int)steps;
        r.i = 0;
        *valuePtr(s) = f;
        char msg[80];
        snprintf(msg, sizeof(msg), "OK ramp %s %d->%d in %d steps",
                 sigName(s), f, t, (int)steps);
        reply(msg, ctx);
        return true;
    }

    reply("ERR vehicle help", ctx);
    return true;
}

void onTx(CANRaw* bus, const CAN_FRAME& tx)
{
    if (!g_enabled || !bus) return;
    if (tx.rtr) return;
    if (tx.length < 1) return;

    const bool ext = tx.extended != 0;

    // Peek AE offset without mutating state yet. AE state is committed
    // only on SF/FF (a new request). FC/CF inherit the AE from the
    // request that opened the transfer so multi-frame stays consistent.
    uint8_t ao_peek = 0;
    if (tx.length >= 1 && isPciType(tx.data.bytes[0])) {
        ao_peek = 0;
    } else if (tx.length >= 2 && isPciType(tx.data.bytes[1])) {
        ao_peek = 1;
    }

    // Flow Control for an in-progress multi-frame TX.
    // Accept FC on any ECU physical or functional address.
    // Use the AE state from the original request (g_ae_active), not the
    // peek — the tester's FC must carry the same AE we are echoing.
    if (g_mf.active) {
        if (isFcAddress(tx.id, ext)) {
            continueMultiOnFc(bus, tx);
            const uint8_t ao_fc = g_ae_active ? 1 : 0;
            if (tx.length > ao_fc && (tx.data.bytes[ao_fc] & 0xF0) == 0x30)
                return;
        }
    }

    uint32_t rid = 0;
    if (!resolveResp(tx.id, ext, &rid)) return;

    if (tx.length <= ao_peek) return;
    const uint8_t pci = tx.data.bytes[ao_peek];

    if ((pci & 0xF0) == 0x10) {
        // First Frame → commit AE state, start request-side reassembly.
        detectAeOffset(tx);
        startRxMulti(bus, tx, rid);
        return;
    }
    if ((pci & 0xF0) == 0x20) {
        // Consecutive Frame → continue (AE already locked by the FF).
        continueRxMulti(bus, tx);
        return;
    }
    if ((pci & 0xF0) != 0x00) return;  // SF only for request path

    // Single Frame → commit AE state for this request/response.
    detectAeOffset(tx);
    const uint8_t ao = g_ae_active ? 1 : 0;
    abortRx(bus);  // new SF supersedes any in-progress reception on this bus
    const uint8_t n = pci & 0x0F;
    const uint8_t maxN = (uint8_t)(7 - ao);
    if (n < 1 || n > maxN || tx.length < (uint8_t)(1 + ao + n)) return;

    const uint8_t* req = tx.data.bytes + 1 + ao;
    const uint8_t sid = req[0];

    if (sid == 0x01) {
        if (n < 2) return;
        uint8_t payload[8];
        uint8_t plen = buildMode01(req[1], payload, sizeof(payload));
        if (plen == 0) return;
        // vA17.0 gatejunk: hostile traffic first, genuine response
        // second — both inside this request's receive window.
        if (g_gatejunk != GateJunk::Off) {
            const GateJunk junk = g_gatejunk;
            g_gatejunk = GateJunk::Off;  // one-shot
            if (junk == GateJunk::Sf) {
                const uint8_t d[8] = { 0x04, 0x41, req[1], 0xBE, 0xEF,
                                       0, 0, 0 };
                injectRaw(bus, 0x0C9, false, d, 8);
            } else {
                static const uint32_t kJunkIds[6] =
                    { 0x0C9, 0x3E9, 0x1A1, 0x1F5, 0x200, 0x300 };
                const uint8_t d[8] = { 0x10, 0x14, 0, 0, 0, 0, 0, 0 };
                for (int i = 0; i < 6; i++)
                    injectRaw(bus, kJunkIds[i], false, d, 8);
            }
        }
        injectSf(bus, rid, ext, payload, plen);
        return;
    }

    handleUds(bus, rid, ext, req, n, tx.id);
}

}  // namespace vehicle_ecu
