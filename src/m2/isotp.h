#pragma once
// M2 multi-mode firmware — ISO 15765-2 transport layer (Phases 2+6).
//
// SHARED module: ELM/STN/UDS/OBD2/PROG all use it; single-frame,
// first-frame / flow-control / consecutive-frame in both directions.
//
// Phase 6: first-class configurability — STmin, block size, P2/P2*
// timers, N_Bs/N_Cr timeouts, extended + mixed addressing, manual vs
// automatic flow-control generation, cancellation/timeout API, and
// payloads above 64 bytes (up to ISOTP_BUF_MAX). The F5 (2026-10-08)
// BS/STmin enforcement is folded into this design (txPayload honors the
// peer's FC BS/STmin; our own FC advertises cfg.maxBlockSize/cfg.stMin).
//
// SEAM FOR PHASE 9/12 (OEM database): AddrType + addrExt are the
// transport-level addressing knobs the OEM database will drive —
// physical vs functional addressing, ECU target addresses (extended /
// mixed addressing AE byte), per-ECU ISO-TP timing (N_Bs/N_Cr/P2/P2*,
// block size, STmin). Phase 6 plumbs the knobs; Phase 9's PID/DID
// registries and discovery engine will populate them from the OEM
// database's diagnostic-access data without a transport refactor.
//
// SOURCES: ISO 15765-2 frame layout (PCI nibble in data[0]: 0x0N single
// frame, 0x1N first frame, 0x2N consecutive, 0x3N flow control) is the
// public standard layout; N_As/N_Bs/N_Cr = 1000 ms defaults are the
// standard's defaults. No bench exists — label INFERRED where noted.
//
// Evidence: VERIFIED = compiles. INFERRED = untested against real ECUs.

#include <Arduino.h>
#include <due_can.h>  // CANRaw, CAN_FRAME (collin80/due_can 2.1.6)

namespace isotp {

struct Endpoint {
    CANRaw* bus;       // &Can0 or &Can1 (due_can globals)
    uint32_t txId;     // arbitration ID we transmit on
    uint32_t rxAnyId;  // 0 = accept any RX ID (gated, see below), else exact
    bool extended;     // 29-bit (true) vs 11-bit (false); see AddrType::AUTO
    // vA17.0 RX-ID gate fields (apply only when rxAnyId == 0; exact-match
    // endpoints are never gated). waitFrame() drops frames whose ID is
    // not a plausible diagnostic response BEFORE ISO-TP parsing, so
    // vehicle broadcasts stop churning the reassembly slots (counted
    // via busstat::noteDropped). Default rule = the standard response
    // set in isResponseId() (isotp.cpp). When rxFilterSet is true, the
    // caller's ATCRA/ATCF/ATCM filter REPLACES the standard set
    // (genuine ELM327 semantics). rxGateOff opts an endpoint out of the
    // gate entirely (discovery: hearing ECUs whose response IDs are not
    // known in advance; STPX: user-addressed physical-style TX).
    uint32_t rxFilterId;
    uint32_t rxFilterMask;
    bool rxFilterSet;
    bool rxGateOff;

    // Explicit constructors, NOT in-class initializers: env:m2 builds
    // as C++11 (Arduino SAM core), where in-class initializers make the
    // struct a non-aggregate and the brace-init call sites in mode_elm
    // stop compiling (found at the vA17.0 kit build — the sim envs are
    // C++14+ and compiled it fine, so the sim gate could not see this).
    Endpoint()
        : bus(nullptr), txId(0), rxAnyId(0), extended(false),
          rxFilterId(0), rxFilterMask(0), rxFilterSet(false),
          rxGateOff(false) {}
    Endpoint(CANRaw* b, uint32_t tx, uint32_t rxAny, bool ext)
        : bus(b), txId(tx), rxAnyId(rxAny), extended(ext),
          rxFilterId(0), rxFilterMask(0), rxFilterSet(false),
          rxGateOff(false) {}
};

// ISO 15765-2 addressing types. EXTENDED/MIXED_11 put the address
// extension (target address) byte first in the CAN payload and shift the
// PCI by one byte. MIXED_29: the AE rides in the 29-bit CAN ID (built by
// the caller into txId); on-the-wire framing is 29-bit normal — the ID
// construction rules are ECU/OEM-specific and live in Phase 9's data,
// not here.
enum class AddrType : uint8_t {
    AUTO = 0,      // derive from Endpoint.extended (11 vs 29-bit normal)
    NORMAL_11 = 1,
    NORMAL_29 = 2,
    EXTENDED = 3,
    MIXED_11 = 4,
    MIXED_29 = 5,
};

// Hard reassembly ceiling (buffer size). Config.maxPayload sets the
// live cap, clamped to 255 (Tier A N22): the public APIs take uint8_t
// lengths, so 256 is not a representable payload length.
constexpr uint16_t ISOTP_BUF_MAX = 256;

struct Config {
    AddrType addrType = AddrType::AUTO;
    uint8_t addrExt = 0;        // AE / target-address byte (EXTENDED, MIXED_11)
    uint16_t nAsMs = 1000;      // vA21.0 (E1): N_As — how long TX waits for the
                                //   FIRST Flow Control after a First Frame.
                                //   Previously shared with N_Bs in nBsMs;
                                //   splitting it is what makes an OBD
                                //   profile with N_As != N_Bs expressible.
    uint16_t nBsMs = 1000;      // N_Bs: how long TX waits for the NEXT Flow
                                //   Control between blocks (per-block wait)
    uint16_t nCrMs = 1000;      // N_Cr: how long RX waits for the next CF
    // vA21.0 (E5, RENAME ONLY — no behaviour change): formerly named p2Ms.
    // P2 (request -> first response) as reported by the ECU in a 0x50
    // response. Reported for Phase 9 / `isotp show`, and — Tier A
    // (M28) — now also sizes the UDS transact() first-response window
    // (max(caller timeoutMs, adopted P2 + 500 ms)); it does not size
    // other callers' windows. The transport's real first-response
    // window is the caller's timeoutMs, or p2StarMs when timeoutMs == 0.
    // The mm CMD_ISOTP_CFG wire layout, the profiles blob layout, and
    // the console `p2` token are all UNCHANGED by this rename — same
    // field, same bytes, new name.
    uint16_t p2InfoMs = 50;
    uint16_t p2StarMs = 5000;   // P2*: extended timing; used as the overall RX
                                //   window when requestMulti gets timeoutMs == 0
    uint8_t maxBlockSize = 0;   // BS we advertise in OUR Flow Control (0 = send-all)
    uint8_t stMin = 0;          // STmin byte we advertise in OUR Flow Control
    bool autoFlowControl = true;  // false: caller sends FC via sendFlowControl()
    uint16_t maxPayload = 64;     // reassembly cap, 8..255 (Tier A N22;
                                  // 256 is the buffer size, not a live cap)
    uint8_t nWftMax = 3;        // vA21.0 (E6): max CONSECUTIVE Flow Control
                                //   WAIT frames before FC_TIMEOUT.
                                //   Default 3 preserves prior behaviour
                                //   (tolerates 2 WAITs, fails on the 3rd).
                                //   This is a per-window cap, not a total
                                //   cap: WAIT,WAIT,CTS,WAIT,WAIT,CTS can
                                //   still stretch a transfer.
                                //   0 means ZERO tolerance, not
                                //   "unlimited": the first WAIT aborts
                                //   the transfer. (Review MINOR-1.)
    const volatile bool* cancel = nullptr;  // cooperative cancel flag
};

// Named timing profiles (vA21.0, E2). The boot default is the 15765-2
// profile (today's behaviour, named, not changed). The 15765-4 profile
// is passed EXPLICITLY by OBD call sites only — never by mutating the
// global default on mode entry/exit, so UDS/PROG callers that pass
// nullptr cannot inherit OBD timing by surprise.
//   15765-2: N_As/N_Bs/N_Cr 1000 ms (standard defaults).
//   15765-4 (legislated OBD): N_As 25 ms, N_Bs 75 ms, N_Cr 150 ms.
//     NOTE: the corrected profile needs E1's split field. A single
//     shared field set to 75 would satisfy N_Bs but violate N_As.
//     The 25/75/150 set itself remains single-source preview in the
//     knowledge pack, not VERIFIED ISO text — these presets encode
//     that set, they do not certify it.
//   Risk, stated plainly: the OBD profile is STRICTER than the
//   permissive 1000 ms defaults. A slow ECU that answered under
//   1000 ms can now time out. That is why it is OBD-only.
inline Config profileIso15765_2()
{
    Config c;
    c.nAsMs = 1000;
    c.nBsMs = 1000;
    c.nCrMs = 1000;
    c.p2InfoMs = 50;
    c.p2StarMs = 5000;
    c.maxBlockSize = 0;
    c.stMin = 0;
    c.autoFlowControl = true;
    c.maxPayload = 64;
    c.nWftMax = 3;
    c.cancel = nullptr;
    return c;
}

inline Config profileIso15765_4()
{
    Config c;
    c.nAsMs = 25;
    c.nBsMs = 75;
    c.nCrMs = 150;
    c.p2InfoMs = 50;
    c.p2StarMs = 5000;
    c.maxBlockSize = 0;
    c.stMin = 0;
    c.autoFlowControl = true;
    // vA29.0 (M2 multi-frame fix F1): OBD reassembly cap 64 -> 255.
    // 64 was the historical default, not a buffer limit: the reassembly
    // buffer is ISOTP_BUF_MAX (256) and Response.data is the same size,
    // so 255 is the largest representable payload (see Tier A N22).
    // The vA28.0 Bolt field run proved 64 is wrong for Mode 09: the
    // 0904 calibration replies are 115/211/227 bytes, and the code
    // answered every one with flow-control Overflow by design. 255
    // covers the largest observed Bolt reply (227) with headroom.
    // This is the OBD profile only (obdCan); UDS/PROG callers keep
    // the 15765-2 default 64 unless they pass an explicit config.
    c.maxPayload = 255;
    c.nWftMax = 3;
    c.cancel = nullptr;
    return c;
}

// One fully reassembled response.
struct Response {
    uint32_t senderId;              // CAN ID the response arrived on
    uint8_t data[ISOTP_BUF_MAX];    // payload bytes (PCI + AE stripped)
    uint16_t len;
};

// Blocking multi-response transact: sends req[reqLen], collects up to
// maxResp complete responses. Stops early once at least one response is in
// and the bus has been quiet for quietMs. Returns number collected (0 =
// none / timeout / cancelled). timeoutMs == 0 selects the P2* window
// (cfg->p2StarMs). Single-threaded; drains stale RX frames before TX.
// When the shared busfilter table is non-empty, received frames must also
// pass busfilter::accept() (drops are counted in busstat).
uint8_t requestMulti(const Endpoint& ep,
                     const uint8_t* req, uint8_t reqLen,
                     Response* out, uint8_t maxResp,
                     uint16_t timeoutMs = 1000, uint16_t quietMs = 200,
                     const Config* cfg = nullptr);

// Convenience single-response wrapper.
inline bool request(const Endpoint& ep, const uint8_t* req, uint8_t reqLen,
                    uint8_t* resp, uint8_t respCap, uint8_t& respLen,
                    uint16_t timeoutMs = 1000, const Config* cfg = nullptr)
{
    Response r;
    uint8_t n = requestMulti(ep, req, reqLen, &r, 1, timeoutMs, 0, cfg);
    if (n == 0) return false;
    respLen = (r.len <= respCap) ? (uint8_t)r.len : respCap;
    for (uint8_t i = 0; i < respLen; i++) resp[i] = r.data[i];
    return true;
}

// Transmit-only (Phase 4): sends req as a single frame or ISO-TP-
// segmented (with FC handling). No RX phase. Used by STPX, which
// collects raw response frames itself (real STN behavior).
enum class TxResult : uint8_t { OK, SEND_FAIL, FC_TIMEOUT, CANCELLED };
TxResult transmit(const Endpoint& ep, const uint8_t* req, uint8_t reqLen,
                  const Config* cfg = nullptr);

// Manual Flow Control generation (cfg->autoFlowControl == false, or STN
// STCFC* style explicit control): send one FC frame for this endpoint.
// fs: 0=CTS, 1=WAIT, 2=OVFLW. Uses cfg addressing (AE byte when set).
TxResult sendFlowControl(const Endpoint& ep, uint8_t fs, uint8_t bs,
                         uint8_t stMin, const Config* cfg = nullptr);

// Global default config: used whenever a caller passes cfg == nullptr.
// Initialized to the historical behavior (normal addressing from the
// endpoint flag, 1000 ms N_Bs/N_Cr, auto FC, 64-byte cap). CMD_ISOTP_CFG
// (mm) and the `isotp set` console command mutate it; `isotp show`
// reports it. Phase 9 will drive per-ECU configs explicitly instead.
void setDefault(const Config& cfg);
void getDefault(Config& cfg);

} // namespace isotp
