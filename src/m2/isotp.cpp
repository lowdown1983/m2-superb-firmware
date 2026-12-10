// M2 multi-mode firmware — ISO 15765-2 implementation (Phases 2+6).
// See isotp.h for the API contract and sources.
//
// Frame layout (ISO 15765-2, public standard), shown WITHOUT the
// optional address-extension byte; with EXTENDED/MIXED_11 addressing the
// AE byte sits at data[0] and every PCI field below shifts by one:
//   Single Frame:      data[0] = 0x0N (N = payload len), data[1..N]
//   First Frame:       data[0] = 0x10 | (len>>8), data[1] = len&0xFF, data[2..7]
//   Consecutive Frame: data[0] = 0x20 | (SN & 0xF), data[1..7]
//   Flow Control:      data[0] = 0x30 | FS (0=CTS,1=WAIT,2=OVFLW),
//                      data[1] = block size, data[2] = STmin
// Timeouts: N_Bs (TX waits for FC) and N_Cr (RX waits for CF) default to
// 1000 ms (the standard's defaults); both are configurable in Phase 6.
// STmin decode: 0x00-0x7F = 0-127 ms, 0xF1-0xF9 = 100-900 us,
// reserved = 127 ms (Tier A N22, conservative, logged — not 0).

#include "isotp.h"
#include "busstat.h"
#include "busfilter.h"
#include "debug.h"
#ifndef SIM_M2
#include <watchdog.h>
#endif

namespace isotp {

namespace {
constexpr uint8_t MAX_REASM = 8;   // concurrent senders (functional addressing)
    // vA29.0 (M2 multi-frame fix F2): was 4. The Bolt EV has 5 ECUs
    // answering functional requests, and obdCan already allows 8
    // responses — so the 5th sender's first frame got flow-control
    // Overflow for slot exhaustion alone (vA28.0 090A, sender 0x7EE).
    // 8 slots match obdCan's response array; RAM cost is ~1 KB static
    // (each slot carries a 256-byte reassembly buffer).

// Global default config (Phase 6): the historical behavior, mutable via
// setDefault(). Used whenever a caller passes cfg == nullptr.
Config g_default;

struct Reasm {
    bool active = false;
    uint32_t sender = 0;
    uint16_t total = 0;
    uint16_t got = 0;
    uint8_t nextSn = 1;
    uint32_t lastCfAt = 0;   // N_Cr watchdog (Phase 6)
    uint8_t blkCount = 0;    // CFs since last Flow Control (vA10.0: FC per block)
    // vA29.0 (M2 multi-frame fix F3): flow-control retry state. fcAt is
    // the last FC send for this stream (first FC, then retries); a
    // stream that has received no CF yet (nextSn == 1) gets a CTS
    // re-send at 50 ms and 100 ms after the previous FC, inside the
    // caller's deadline, in case the first FC was lost on the wire or
    // missed by the sender. fcRetries counts retry ticks in which
    // this stream was eligible (the first FC is not counted), capped
    // at 2 so a silent sender cannot turn one request into an FC
    // storm. Per review: the retry is coherent ONLY for the
    // "FC lost, sender answers promptly after the retry" hypothesis
    // — it deliberately does NOT touch lastCfAt, so the N_Cr watchdog
    // (150 ms OBD) still kills the stream at 150 ms; updating lastCfAt
    // on retry would deviate from N_Cr semantics and must not be done.
    // The retry frame itself is broadcast (one FC per tick for all
    // eligible streams, not one per sender — see the retry loop).
    uint32_t fcAt = 0;
    uint8_t fcRetries = 0;
    bool ext = false;  // vA29.0 diagnostics: sender frame format, for logs
    uint8_t buf[ISOTP_BUF_MAX];
};

struct CfgView {
    AddrType addrType = AddrType::NORMAL_11;
    uint8_t addrExt = 0;
    uint16_t nAsMs = 1000;
    uint16_t nBsMs = 1000;
    uint16_t nCrMs = 1000;
    uint8_t nWftMax = 3;
    uint16_t p2StarMs = 5000;
    uint8_t maxBlockSize = 0;
    uint8_t stMin = 0;
    bool autoFlowControl = true;
    uint16_t maxPayload = 64;
    const volatile bool* cancel = nullptr;
};

CfgView resolve(const Endpoint& ep, const Config* cfg)
{
    CfgView v;
    const Config* c = (cfg != nullptr) ? cfg : &g_default;
    v.addrType = c->addrType;
    if (v.addrType == AddrType::AUTO)
        v.addrType = ep.extended ? AddrType::NORMAL_29 : AddrType::NORMAL_11;
    v.addrExt = c->addrExt;
    v.nAsMs = c->nAsMs;
    v.nBsMs = c->nBsMs;
    v.nCrMs = c->nCrMs;
    v.nWftMax = c->nWftMax;
    v.p2StarMs = c->p2StarMs;
    v.maxBlockSize = c->maxBlockSize;
    v.stMin = c->stMin;
    v.autoFlowControl = c->autoFlowControl;
    // Tier A (N22): the live payload cap is 255, not 256. The public
    // APIs take uint8_t lengths (transmit/requestMulti/request), so a
    // 256-byte payload wraps to 0 and a 256-byte response is silently
    // truncated; ISOTP_BUF_MAX (256) is the buffer size, not a
    // representable payload length. Clamp here (and in setDefault)
    // rather than widening every length to uint16_t — the clamp is the
    // smaller change and every in-tree caller is already <= 64.
    if (c->maxPayload >= 8)
        v.maxPayload = (c->maxPayload > 255) ? 255 : c->maxPayload;
    v.cancel = c->cancel;
    return v;
}

// Address-extension offset: 1 when the AE byte leads the payload.
inline uint8_t aeOff(AddrType t)
{
    return (t == AddrType::EXTENDED || t == AddrType::MIXED_11) ? 1 : 0;
}

inline bool cancelled(const CfgView& v)
{
    return v.cancel != nullptr && *v.cancel;
}

inline busstat::Bus statBus(const Endpoint& ep)
{
    return (ep.bus == &Can1) ? busstat::Bus::CAN_BUS1 : busstat::Bus::CAN_BUS0;
}

bool sendCan(const Endpoint& ep, const uint8_t* d, uint8_t n)
{
    CAN_FRAME f;
    f.id = ep.txId;
    f.extended = ep.extended ? 1 : 0;
    f.length = 8;
    f.rtr = 0;
    for (uint8_t i = 0; i < 8; i++) f.data.bytes[i] = (i < n) ? d[i] : 0x00;
    bool ok = ep.bus->sendFrame(f);
    if (ok) busstat::noteTx(statBus(ep), n);
    else busstat::noteTxFail(statBus(ep));
    return ok;
}

// vA17.0: the standard diagnostic-response ID set for the RX-ID gate.
// 11-bit: 0x7E8..0x7EF — the legislated OBD-II response range (ECU #1
// answers on 0x7E8, #2 on 0x7E9, ...); this is exactly the genuine
// ELM327's default receive filter. 29-bit: ISO 15765 normal addressing
// 0x18DA<Target><Source> with F1 = the tester address, so responses to
// the tester are 0x18DAF1xx only. Tier A (M36): the old second pattern
// (0x18DAxxF1, request direction) is dropped from the DEFAULT gate —
// a second tester/tool's request on the bus previously passed the gate
// and was returned to the caller as if an ECU had answered it. No new
// opt-in API is invented: callers that genuinely need to hear
// request-direction IDs must use the existing rxGateOff (discovery
// functional endpoint, STPX) or an exact-match endpoint, both of which
// already exist and already bypass this gate. VERIFIED against
// ISO 15765 addressing rules.
bool isResponseId(uint32_t id, bool extended)
{
    if (!extended) return (id & 0x7F8UL) == 0x7E8UL;
    return (id & 0x1FFFFF00UL) == 0x18DAF100UL;
}

// Wait for one CAN frame matching the endpoint; INFERRED timeout behavior.
bool waitFrame(const Endpoint& ep, CAN_FRAME& out, uint16_t timeoutMs,
               const CfgView& v)
{
    const uint8_t ao = aeOff(v.addrType);
    uint32_t start = millis();
    while ((uint32_t)(millis() - start) < timeoutMs) {
#ifndef SIM_M2
        // vA30.0 STCTOR fix: this poll is bounded by timeoutMs, but
        // a caller can pass up to 60,000 ms (STCTOR) and restart the
        // window on WAIT frames, so a single FC wait can run far
        // past 16 s. Each poll turn completes a drain check and a
        // time check, so reaching it proves the firmware is
        // progressing; a hang inside bus->available()/read() never
        // reaches it and still resets. This also covers RX waits
        // that use waitFrame with long timeouts.
        watchdogReset();
#endif
        if (cancelled(v)) return false;
        while (ep.bus->available() > 0) {
            CAN_FRAME f;
            ep.bus->read(f);
            if (ep.rxAnyId != 0 && f.id != ep.rxAnyId) continue;
            // Format check BEFORE the gate (review F3): the gate
            // only ever judges frames of the endpoint's own format.
            // vA34.0 (vA27 Tier A N15 port): cross-format frames
            // used to be dropped uncounted, indistinguishable from
            // a slow or absent ECU — count them via the existing
            // drop path before the continue.
            if (((bool)f.extended) != ep.extended) {
                busstat::noteDropped(statBus(ep));
                continue;
            }
            if (ep.rxAnyId == 0 && !ep.rxGateOff) {
                // vA17.0 RX-ID gate: promiscuous endpoints only. The
                // caller's ATCRA filter, when set, replaces the
                // standard response set (genuine ELM327 semantics);
                // otherwise the standard set applies. Drops are
                // counted, never silent (busstat dropped counter —
                // already in the pack() wire format, no format change).
                const bool pass = ep.rxFilterSet
                    ? busfilter::idMatch(f.id, ep.rxFilterId, ep.rxFilterMask)
                    : isResponseId(f.id, ep.extended);
                if (!pass) {
                    busstat::noteDropped(statBus(ep));
                    continue;
                }
            }
            busstat::noteRx(statBus(ep), f.length);
            // ISO-TP has no meaning on remote frames or a classic-CAN
            // payload whose PCI byte is absent. Do not let callers inspect
            // bytes outside the frame's declared DLC.
            if (f.rtr || f.length > 8 || f.length < (uint8_t)(ao + 1)) {
                busstat::noteDropped(statBus(ep));
                continue;
            }
            out = f;
            return true;
        }
    }
    return false;
}

void drain(CANRaw* bus)
{
    CAN_FRAME f;
    while (bus->available() > 0) bus->read(f);
}

uint32_t stminToUs(uint8_t r)
{
    if (r <= 0x7F) return (uint32_t)r * 1000;
    if (r >= 0xF1 && r <= 0xF9) return (uint32_t)(r - 0xF0) * 100;
    // Tier A (N22): reserved STmin values (0x80-0xF0, 0xFA-0xFF) no
    // longer map to 0 (full-rate CF bursts). Use the conservative
    // 127 ms maximum instead, and log it — a peer sending a reserved
    // value is a fault worth seeing, not a licence to go full-rate.
    dbg::println(F("[isotp] reserved STmin: using 127 ms"));
    return 127000;
}

// TX half of requestMulti, extracted for transmit-only use (Phase 4: STPX).
TxResult txPayload(const Endpoint& ep, const uint8_t* req, uint16_t reqLen,
                   const CfgView& v)
{
    if (reqLen == 0 || reqLen > v.maxPayload) {
        dbg::println(F("[isotp] TX SEND_FAIL: bad payload length"));
        return TxResult::SEND_FAIL;
    }
    const uint8_t ao = aeOff(v.addrType);
    const uint8_t sfCap = (uint8_t)(7 - ao);
    const uint8_t ffFirst = (uint8_t)(6 - ao);
    const uint8_t cfCap = (uint8_t)(7 - ao);

    if (reqLen <= sfCap) {
        uint8_t d[8] = { 0,0,0,0,0,0,0,0 };
        if (ao) d[0] = v.addrExt;
        d[ao] = (uint8_t)reqLen;
        for (uint16_t i = 0; i < reqLen; i++) d[ao + 1 + i] = req[i];
        if (!sendCan(ep, d, 8)) {
            dbg::println(F("[isotp] TX SEND_FAIL: SF sendCan failed"));
            return TxResult::SEND_FAIL;
        }
        return TxResult::OK;
    }
    uint8_t d[8] = { 0,0,0,0,0,0,0,0 };
    if (ao) d[0] = v.addrExt;
    d[ao] = (uint8_t)(0x10 | ((reqLen >> 8) & 0x0F));
    d[ao + 1] = (uint8_t)(reqLen & 0xFF);
    for (uint8_t i = 0; i < ffFirst; i++) d[ao + 2 + i] = req[i];
    if (!sendCan(ep, d, 8)) {
        dbg::println(F("[isotp] TX SEND_FAIL: FF sendCan failed"));
        return TxResult::SEND_FAIL;
    }

    // Wait for the FIRST Flow Control after the First Frame (N_As,
    // vA21.0 E1 — previously this window shared nBsMs with the
    // per-block wait below, so N_As != N_Bs was inexpressible).
    uint8_t bs = 0;
    uint32_t stminUs = 0;
    {
        CAN_FRAME fc;
        bool gotFc = false;
        uint8_t waitCount = 0;  // vA10.0 (A2-2): cap consecutive WAIT frames
        uint32_t bsStart = millis();
        while ((uint32_t)(millis() - bsStart) < v.nAsMs) {
#ifndef SIM_M2
            // vA30.0 STCTOR fix: first-FC wait, bounded per window
            // by nAsMs but restartable on WAIT (up to ~3 x nAsMs
            // per window, nAsMs up to 60,000 ms via STCTOR). A
            // completed waitFrame poll is progress; see waitFrame.
            watchdogReset();
#endif
            if (cancelled(v)) {
                dbg::println(F("[isotp] TX cancelled during FC wait"));
                return TxResult::CANCELLED;
            }
            // vA21.0 (review MAJOR-2): bound the poll by the REMAINING
            // window, not a flat 100 ms. waitFrame polls for its full
            // argument before returning, so a flat 100 ms quantum made
            // a 25 ms N_As actually fire at ~100 ms and accepted FCs
            // arriving at 50–90 ms. With the remaining bound, the
            // window fires at nAsMs (within one poll iteration).
            uint16_t remainAs = (uint16_t)(v.nAsMs -
                (uint32_t)(millis() - bsStart));
            if (remainAs == 0) break;
            if (!waitFrame(ep, fc, remainAs, v)) continue;
            if (fc.length < (uint8_t)(ao + 3)) {
                busstat::noteDropped(statBus(ep));
                continue;  // FC needs PCI, BS, and STmin bytes
            }
            uint8_t pci = fc.data.bytes[ao] >> 4;
            if (pci != 0x3) continue;  // not FC
            if (ao && fc.data.bytes[0] != v.addrExt) continue;
            uint8_t fs = fc.data.bytes[ao] & 0x0F;
            if (fs == 1) {
                // WAIT: ISO 15765-2 restarts the FC-wait window on each
                // WAIT. Fail when consecutive WAITs reach nWftMax
                // (default 3: tolerates 2, fails on the 3rd) so a stuck
                // sender cannot hold the TX path forever. The cap is
                // per FC-wait window — WAIT,WAIT,CTS,WAIT,WAIT,CTS...
                // can still stretch a transfer, which matches the
                // standard (no WAIT count limit).
                bsStart = millis();
                if (++waitCount >= v.nWftMax) {
                    dbg::println(F("[isotp] FC_TIMEOUT: WAIT cap (consecutive)"));
                    return TxResult::FC_TIMEOUT;
                }
                continue;
            }
            if (fs == 2) {
                dbg::println(F("[isotp] FC_TIMEOUT: FC OVFLW (FS=2)"));
                return TxResult::FC_TIMEOUT;  // OVFLW
            }
            if (fs != 0) {
                dbg::println(F("[isotp] FC_TIMEOUT: reserved FS (3-15)"));
                return TxResult::FC_TIMEOUT;  // reserved FS is invalid
            }
            gotFc = true;                 // CTS
            bs = fc.data.bytes[ao + 1];
            stminUs = stminToUs(fc.data.bytes[ao + 2]);
            break;
        }
        if (!gotFc) {
            dbg::println(F("[isotp] FC_TIMEOUT: N_As expired, no FC"));
            return TxResult::FC_TIMEOUT;
        }
    }
    // Consecutive frames, SN = 1..F,0,1...
    uint8_t sn = 1;
    uint16_t off = ffFirst;
    while (off < reqLen) {
        uint8_t inBlock = 0;
        while (off < reqLen && (bs == 0 || inBlock < bs)) {
            if (cancelled(v)) {
                dbg::println(F("[isotp] TX cancelled during CF send"));
                return TxResult::CANCELLED;
            }
            uint8_t chunk = (uint8_t)(((uint16_t)(reqLen - off) > cfCap)
                                     ? cfCap : (reqLen - off));
            uint8_t cf[8] = { 0,0,0,0,0,0,0,0 };
            if (ao) cf[0] = v.addrExt;
            cf[ao] = (uint8_t)(0x20 | (sn & 0x0F));
            for (uint8_t i = 0; i < chunk; i++) cf[ao + 1 + i] = req[off + i];
            if (!sendCan(ep, cf, 8)) {
                dbg::println(F("[isotp] TX SEND_FAIL: CF sendCan failed"));
                return TxResult::SEND_FAIL;
            }
            off += chunk;
            sn = (uint8_t)((sn + 1) & 0x0F);
            inBlock++;
            if (off < reqLen && stminUs > 0) {
                if (stminUs >= 1000) delay(stminUs / 1000);
                else delayMicroseconds(stminUs);
            }
        }
        if (off >= reqLen) break;
        // Block complete (BS > 0): wait for the next Flow Control (N_Bs).
        bool nextFc = false;
        uint8_t waitCount2 = 0;  // vA10.0 (A2-2): cap consecutive WAIT frames
        uint32_t bsStart2 = millis();
        while ((uint32_t)(millis() - bsStart2) < v.nBsMs) {
#ifndef SIM_M2
            // vA30.0 STCTOR fix: per-block FC wait, same argument
            // as the first-FC wait above (nBsMs up to 60,000 ms
            // via STCTOR, restartable on WAIT).
            watchdogReset();
#endif
            if (cancelled(v)) {
                dbg::println(F("[isotp] TX cancelled during per-block FC wait"));
                return TxResult::CANCELLED;
            }
            // vA21.0 (review MAJOR-2): same remaining-window bound
            // as the first-FC wait above — a flat 100 ms poll would
            // overshoot a 75 ms N_Bs by ~25 ms and accept late FCs.
            uint16_t remainBs = (uint16_t)(v.nBsMs -
                (uint32_t)(millis() - bsStart2));
            if (remainBs == 0) break;
            CAN_FRAME fc2;
            if (!waitFrame(ep, fc2, remainBs, v)) continue;
            if (fc2.length < (uint8_t)(ao + 3)) {
                busstat::noteDropped(statBus(ep));
                continue;  // FC needs PCI, BS, and STmin bytes
            }
            if ((fc2.data.bytes[ao] >> 4) != 0x3) continue;
            if (ao && fc2.data.bytes[0] != v.addrExt) continue;
            uint8_t fs2 = fc2.data.bytes[ao] & 0x0F;
            if (fs2 == 1) {
                // WAIT: ISO 15765-2 restarts N_Bs on each WAIT (same as
                // above: fails when consecutive WAITs reach nWftMax,
                // default 3, cap is per-window).
                bsStart2 = millis();
                if (++waitCount2 >= v.nWftMax) {
                    dbg::println(F("[isotp] FC_TIMEOUT: WAIT cap (consecutive, per-block)"));
                    return TxResult::FC_TIMEOUT;
                }
                continue;
            }
            if (fs2 == 2) {
                dbg::println(F("[isotp] FC_TIMEOUT: FC OVFLW (FS=2, per-block)"));
                return TxResult::FC_TIMEOUT; // OVFLW
            }
            if (fs2 != 0) {
                dbg::println(F("[isotp] FC_TIMEOUT: reserved FS (3-15, per-block)"));
                return TxResult::FC_TIMEOUT; // reserved FS is invalid
            }
            bs = fc2.data.bytes[ao + 1];
            stminUs = stminToUs(fc2.data.bytes[ao + 2]);
            nextFc = true;                            // CTS
            break;
        }
        if (!nextFc) {
            dbg::println(F("[isotp] FC_TIMEOUT: N_Bs expired, no per-block FC"));
            return TxResult::FC_TIMEOUT;
        }
    }
    return TxResult::OK;
}

} // namespace

void setDefault(const Config& cfg)
{
    g_default = cfg;
    // Tier A (N22): same 255 cap as resolve(), so a stored global
    // config can never reintroduce the 256 wrap through the back door.
    if (g_default.maxPayload > 255) g_default.maxPayload = 255;
}

void getDefault(Config& cfg)
{
    cfg = g_default;
}

TxResult sendFlowControl(const Endpoint& ep, uint8_t fs, uint8_t bs,
                         uint8_t stMin, const Config* cfg)
{
    CfgView v = resolve(ep, cfg);
    const uint8_t ao = aeOff(v.addrType);
    uint8_t d[8] = { 0,0,0,0,0,0,0,0 };
    if (ao) d[0] = v.addrExt;
    d[ao] = (uint8_t)(0x30 | (fs & 0x0F));
    d[ao + 1] = bs;
    d[ao + 2] = stMin;
    return sendCan(ep, d, 8) ? TxResult::OK : TxResult::SEND_FAIL;
}

TxResult transmit(const Endpoint& ep, const uint8_t* req, uint8_t reqLen,
                  const Config* cfg)
{
    drain(ep.bus);
    CfgView v = resolve(ep, cfg);
    return txPayload(ep, req, reqLen, v);
}

uint8_t requestMulti(const Endpoint& ep,
                     const uint8_t* req, uint8_t reqLen,
                     Response* out, uint8_t maxResp,
                     uint16_t timeoutMs, uint16_t quietMs,
                     const Config* cfg)
{
    if (maxResp == 0) return 0;
    CfgView v = resolve(ep, cfg);
    const uint8_t ao = aeOff(v.addrType);
    if (timeoutMs == 0) timeoutMs = v.p2StarMs;  // P2* window (Phase 6)
    drain(ep.bus);

    // ---- TX (shared with transmit()) ----
    TxResult tr = txPayload(ep, req, reqLen, v);
    if (tr != TxResult::OK) {
        if (tr == TxResult::CANCELLED)
            dbg::println(F("[isotp] TX cancelled"));
        return 0;
    }
    // vA29.0 diagnostics (F4, review B1): RX ring-drop baseline for
    // THIS request, captured after TX and before the RX loop. A static
    // "last call" baseline would misattribute idle drops — between
    // requests nothing drains CAN, so at ~800 fps the ring fills in
    // ~160 ms and every further broadcast drops until the next
    // request's drain() — and report them as if they happened during
    // the request. Drops during TX itself are outside this window by
    // construction (TX is one frame, milliseconds).
    uint32_t ringDropsBase = ep.bus->getRxRingDrops();

    // ---- RX: reassemble, keyed by sender ID (functional addressing can
    // interleave several ECUs' FF/CF streams) ----
    // O-1: ~1 KB table lives in static storage, not on the 8 KB-class
    // stack. Single-threaded by firmware contract: no reentrant caller
    // (mode_uds/mode_obd2 console paths only), so a function-static with
    // an explicit reset each call is safe.
    static Reasm r[MAX_REASM];
    memset(r, 0, sizeof(r));
    uint8_t nResp = 0;
    uint32_t start = millis();
    uint32_t lastActivity = start;
    uint32_t deadline = start + timeoutMs;
    // vA13.0 (P1-1): NRC 0x78 hold-open. A UDS negative response with NRC 0x78
    // (requestCorrectlyReceived_ResponsePending) is a pending notification, not
    // a final answer — the ECU is still working. Stash it and extend the
    // collection deadline by the P2* window (adopted from the 0x50 response
    // since vA10.0); each repeated 0x78 restarts P2* per ISO 14229-1, capped so
    // a chattering ECU can't hold the path forever. Silence after the last
    // 0x78 returns the stashed 0x78 (previous behavior, as fallback).
    bool holding78 = false;
    uint32_t holdSender = 0;
    uint8_t holdLen = 0;
    uint8_t holdData[8];  // 0x78 is a 3-byte SF; 8 covers any single frame
    uint8_t n78 = 0;
    constexpr uint8_t MAX_78 = 4;  // INFERRED bound on P2* restarts
    const bool filtering = busfilter::count() > 0;
    const busstat::Bus sb = statBus(ep);

    while (nResp < maxResp && (int32_t)(millis() - deadline) < 0) {
        if (cancelled(v)) {
            dbg::println(F("[isotp] RX cancelled"));
            break;  // return what was collected so far
        }
        // While holding for a 0x78's final response, the P2* deadline governs
        // — the quiet window must not close the request early.
        if (!holding78 && nResp > 0 && quietMs > 0 &&
            (uint32_t)(millis() - lastActivity) >= quietMs) break;

        // N_Cr watchdog: drop stalled reassembly streams (their frames are
        // lost RX data).
        for (uint8_t i = 0; i < MAX_REASM; i++) {
            if (r[i].active &&
                (uint32_t)(millis() - r[i].lastCfAt) >= v.nCrMs) {
                // vA29.0 diagnostics: a bare "stream dropped" line cannot
                // distinguish a slow sender from a lost FC/CF, so log the
                // sender, the declared total, and how much arrived.
                dbg::print(F("[isotp] N_Cr timeout: stream dropped sender="));
                dbg::print(r[i].sender, HEX);
                dbg::print(F(" total="));
                dbg::print((uint32_t)r[i].total);
                dbg::print(F(" got="));
                dbg::println((uint32_t)r[i].got);
                r[i].active = false;
                busstat::noteRxOverflow(sb);
            }
        }

        // vA29.0 (M2 multi-frame fix F3): flow-control retry. A stream
        // that has received no consecutive frame yet gets a CTS re-send
        // at 50 ms and 100 ms after the previous FC, while the caller's
        // deadline still runs. This fires only for nextSn == 1 (no CF
        // seen); once any CF arrives, block-size FC handling below
        // owns further flow control, and this retry never fires again
        // for that stream. The deadline/N_Cr watchdog still governs —
        // a failed re-send does not end the stream.
        // Review B2: sendFlowControl() builds its frame from ep.txId
        // only, so one retry tick is ONE broadcast CTS, not one per
        // sender — sending 5 identical CTS frames for a 5-sender
        // 0904/090A would be an undefined ISO 15765-2 sequence. So:
        // collect eligible slots, send exactly one FC, then advance
        // fcAt/fcRetries on every eligible slot and log one line.
        // A failed send is already counted by sendCan() (noteTxFail
        // inside sendCan); do NOT count it again here (review N2).
        // A failed send still advances the retry budget and re-arms
        // the 50 ms timer, so it cannot re-fire on the next loop
        // iteration (that would be a tight TX-fail loop).
        if (v.autoFlowControl) {
            uint8_t elig[MAX_REASM];
            uint8_t nElig = 0;
            for (uint8_t i = 0; i < MAX_REASM; i++) {
                if (r[i].active && r[i].nextSn == 1 &&
                    r[i].fcRetries < 2 &&
                    (uint32_t)(millis() - r[i].fcAt) >= 50)
                    elig[nElig++] = i;
            }
            if (nElig > 0) {
                TxResult fcRes = sendFlowControl(ep, 0, v.maxBlockSize,
                                                 v.stMin, cfg);
                for (uint8_t k = 0; k < nElig; k++) {
                    r[elig[k]].fcRetries++;
                    r[elig[k]].fcAt = millis();
                }
                dbg::print(F("[isotp] FC retry (broadcast, streams="));
                dbg::print((uint32_t)nElig);
                if (fcRes != TxResult::OK)
                    dbg::print(F(" FAILED senders="));
                else
                    dbg::print(F(" senders="));
                for (uint8_t k = 0; k < nElig; k++) {
                    if (k > 0) dbg::print(F(" "));
                    dbg::print(r[elig[k]].sender, HEX);
                }
                dbg::println(F(""));
            }
        }

        CAN_FRAME f;
        if (!waitFrame(ep, f, 25, v)) continue;

        // Unified filter table (Phase 6): consulted here, not in the FC
        // wait path — transport control frames always pass THIS table.
        // (The vA17.0 RX-ID gate is a separate, earlier check inside
        // waitFrame() and does apply to FC waits on gated endpoints.)
        if (filtering) {
            uint32_t faddr = ao ? f.data.bytes[0] : busfilter::ADDR_ANY;
            busfilter::Bus fb = (ep.bus == &Can1) ? busfilter::Bus::CAN_BUS1
                                                  : busfilter::Bus::CAN_BUS0;
            if (!busfilter::accept(fb, busfilter::Proto::CANBUS, faddr, f.id,
                                   busfilter::Dir::RX,
                                   f.data.bytes, f.length)) {
                busstat::noteDropped(sb);
                continue;
            }
        }
        uint8_t pci = f.data.bytes[ao] >> 4;
        if (ao && f.data.bytes[0] != v.addrExt) continue;  // not our AE
        // vA34.0 (N15): lastActivity moves AFTER the AE check.
        // Stray-address-extension frames used to prolong the
        // collection window even though they were not ours.
        lastActivity = millis();
        if (pci == 0x0) {  // Single Frame
            uint8_t n = f.data.bytes[ao] & 0x0F;
            if (n == 0 || n > (uint8_t)(7 - ao) || nResp >= maxResp) continue;
            const uint8_t dataStart = (uint8_t)(ao + 1);
            if (f.length < dataStart || n > (uint8_t)(f.length - dataStart)) {
                busstat::noteDropped(sb);
                continue;  // declared DLC does not contain the SF payload
            }
            // vA13.0 (P1-1): 7F <svc> 78 is always a single frame (3 bytes).
            // Stash it and hold the request open for P2* instead of reporting
            // it as the final answer.
            bool is78 = (n >= 3 && n <= sizeof(holdData) &&
                         f.data.bytes[ao + 1] == 0x7F &&
                         f.data.bytes[ao + 3] == 0x78);
            if (is78 && n78 < MAX_78) {
                holding78 = true;
                holdSender = f.id;
                holdLen = n;
                for (uint8_t i = 0; i < n; i++)
                    holdData[i] = f.data.bytes[ao + 1 + i];
                n78++;
                deadline = millis() + v.p2StarMs;  // restart P2*
                lastActivity = millis();
                dbg::println(F("[isotp] NRC 0x78: holding for P2*"));
                continue;
            }
            // Cap exceeded on consecutive 0x78s: report this one as-is and
            // end the hold (no duplicate when the fallback flush runs).
            if (is78) holding78 = false;
            out[nResp].senderId = f.id;
            out[nResp].len = n;
            for (uint8_t i = 0; i < n; i++)
                out[nResp].data[i] = f.data.bytes[ao + 1 + i];
            nResp++;
            // A final response from the 0x78 sender ends the hold for it; the
            // stashed 0x78 is dropped (not reported as the answer).
            if (holding78 && f.id == holdSender) holding78 = false;
        } else if (pci == 0x1) {  // First Frame -> FC, open reassembly
            if (f.length < (uint8_t)(ao + 2)) {
                busstat::noteDropped(sb);
                continue;  // FF length field is truncated
            }
            uint16_t total = (uint16_t)(((f.data.bytes[ao] & 0x0F) << 8) |
                                        f.data.bytes[ao + 1]);
            if (total < (uint8_t)(8 - ao) || total > v.maxPayload) {
                // Oversize for our cap: tell the sender (OVFLW) when we own
                // FC generation, then ignore the stream.
                // vA29.0 diagnostics: log sender/total/cap so an Overflow
                // in the field is attributable (oversize vs slot-full).
                dbg::print(F("[isotp] FF oversize sender="));
                dbg::print(f.id, HEX);
                dbg::print(F(" total="));
                dbg::print((uint32_t)total);
                dbg::print(F(" cap="));
                dbg::println((uint32_t)v.maxPayload);
                if (v.autoFlowControl)
                    sendFlowControl(ep, 2, 0, 0, cfg);
                busstat::noteRxOverflow(sb);
                continue;
            }
            const uint8_t first = (total > (uint8_t)(6 - ao))
                                ? (uint8_t)(6 - ao) : (uint8_t)total;
            if (f.length < (uint8_t)(ao + 2 + first)) {
                busstat::noteDropped(sb);
                continue;  // FF does not contain its declared initial payload
            }
            // Find or allocate a slot for this sender.
            Reasm* slot = nullptr;
            for (uint8_t i = 0; i < MAX_REASM; i++) {
                if (r[i].active && r[i].sender == f.id) { slot = &r[i]; break; }
            }
            if (!slot) {
                for (uint8_t i = 0; i < MAX_REASM; i++) {
                    if (!r[i].active) { slot = &r[i]; break; }
                }
            }
            if (!slot) {
                // vA29.0 diagnostics: slot-full is a different failure
                // from oversize — log it as such (vA28.0: the Bolt's
                // 5th sender hit this with only 4 slots).
                dbg::print(F("[isotp] FF slot-full sender="));
                dbg::print(f.id, HEX);
                dbg::print(F(" total="));
                dbg::println((uint32_t)total);
                if (v.autoFlowControl)
                    sendFlowControl(ep, 2, 0, 0, cfg);
                busstat::noteRxOverflow(sb);
                continue;
            }
            // Review N9: a duplicate FF for an already-active slot
            // restarts the stream, but the retry budget is per-request,
            // not per-FF — do not reset fcRetries for a slot that was
            // already active (its fcAt still resets, because a fresh
            // first FC is about to be sent).
            bool slotWasActive = slot->active;
            slot->active = true; slot->sender = f.id;
            slot->total = total; slot->got = 0; slot->nextSn = 1;
            slot->lastCfAt = millis();
            slot->blkCount = 0;  // vA10.0: FC-per-block accounting restarts here
            slot->fcAt = millis();  // vA29.0 F3: FC-retry clock starts here
            if (!slotWasActive) slot->fcRetries = 0;
            slot->ext = (f.extended != 0);
            for (uint8_t i = 0; i < first; i++)
                slot->buf[i] = f.data.bytes[ao + 2 + i];
            slot->got = first;
            // vA29.0 diagnostics: the first-frame line is the anchor for
            // the whole stream — without it, a later NO DATA cannot be
            // tied to a sender or a length. ext=1 means a 29-bit
            // sender ID (magnitude alone is ambiguous in logs).
            dbg::print(F("[isotp] FF sender="));
            dbg::print(f.id, HEX);
            dbg::print(F(" ext="));
            dbg::print((uint32_t)f.extended);
            dbg::print(F(" total="));
            dbg::println((uint32_t)total);
            // Flow Control: advertise OUR block size / STmin (Phase 6;
            // defaults preserve the old CTS/BS=0/STmin=0 behavior).
            // vA29.0 diagnostics: log the FC result — a queued FC is
            // not proof it reached the wire, but a failed send here
            // is proof it did not, and that distinction was missing
            // from the vA28.0 field record. The failure is already
            // counted by sendCan(); do not count it again (review N2).
            if (v.autoFlowControl) {
                if (sendFlowControl(ep, 0, v.maxBlockSize, v.stMin, cfg) !=
                    TxResult::OK) {
                    dbg::print(F("[isotp] FC send FAILED sender="));
                    dbg::println(f.id, HEX);
                }
            }
        } else if (pci == 0x2) {  // Consecutive Frame
            Reasm* slot = nullptr;
            for (uint8_t i = 0; i < MAX_REASM; i++) {
                if (r[i].active && r[i].sender == f.id) { slot = &r[i]; break; }
            }
            if (!slot) continue;
            uint8_t sn = f.data.bytes[ao] & 0x0F;
            if (sn != slot->nextSn) {
                // vA29.0 diagnostics: log the expected vs seen sequence
                // number — a silent SN drop was previously
                // indistinguishable from a sender that never sent CFs.
                dbg::print(F("[isotp] CF SN error sender="));
                dbg::print(f.id, HEX);
                dbg::print(F(" expected="));
                dbg::print((uint32_t)slot->nextSn);
                dbg::print(F(" got="));
                dbg::println((uint32_t)sn);
                slot->active = false;  // SN error: drop the stream
                busstat::noteRxOverflow(sb);
                continue;
            }
            if (slot->got >= slot->total) {
                slot->active = false;
                busstat::noteRxOverflow(sb);
                continue;
            }
            uint16_t remaining = (uint16_t)(slot->total - slot->got);
            uint8_t chunk = (remaining > (uint16_t)(7 - ao))
                          ? (uint8_t)(7 - ao) : (uint8_t)remaining;
            if (f.length < (uint8_t)(ao + 1 + chunk)) {
                slot->active = false;  // truncated CF invalidates the stream
                busstat::noteDropped(sb);
                continue;
            }
            slot->nextSn = (uint8_t)((slot->nextSn + 1) & 0x0F);
            slot->lastCfAt = millis();
            for (uint8_t i = 0; i < chunk; i++)
                slot->buf[slot->got + i] = f.data.bytes[ao + 1 + i];
            slot->got += chunk;
            if (slot->got >= slot->total && nResp < maxResp) {
                // vA29.0 diagnostics: a completed multi-frame line, so
                // a successful VIN/calibration run is provable from the
                // SD log alone (sender, length, FC retries used).
                dbg::print(F("[isotp] CF complete sender="));
                dbg::print(slot->sender, HEX);
                dbg::print(F(" ext="));
                dbg::print((uint32_t)(slot->ext ? 1 : 0));
                dbg::print(F(" len="));
                dbg::print((uint32_t)slot->total);
                dbg::print(F(" fcRetries="));
                dbg::println((uint32_t)slot->fcRetries);
                out[nResp].senderId = slot->sender;
                out[nResp].len = slot->total;
                for (uint16_t i = 0; i < slot->total; i++)
                    out[nResp].data[i] = slot->buf[i];
                nResp++;
                slot->active = false;
                // vA13.0 (P1-1): a completed multi-frame final from the 0x78
                // sender ends the hold for it (0x78 itself never takes this
                // path — it is always a single frame).
                if (holding78 && slot->sender == holdSender) holding78 = false;
            } else if (v.autoFlowControl && v.maxBlockSize > 0 &&
                       slot->got < slot->total &&
                       ++slot->blkCount >= v.maxBlockSize) {
                // vA10.0 (A2-1): block complete, stream incomplete — the sender
                // is waiting for another Flow Control (ISO 15765-2). One FC was
                // sent after the First Frame; without this re-send, a
                // compliant sender stalls here forever.
                // vA12.0 (review): a failed re-FC reintroduces the stall, so
                // count it like any other TX refusal.
                if (sendFlowControl(ep, 0, v.maxBlockSize, v.stMin, cfg) !=
                    TxResult::OK)
                    busstat::noteTxFail(sb);
                slot->blkCount = 0;
            }
        }
        // 0x3 (FC) addressed to us mid-RX is ignored here; TX path handled it.
    }
    // vA29.0 diagnostics (F4, review B1): RX ring drops during the
    // RX window only — current counter minus the baseline captured
    // after TX, before the RX loop. A falling counter means the
    // controller was re-initialized during the request; log nothing
    // in that case (no negative delta). Drops of frames discarded by
    // the opening drain() are outside this window by construction.
    {
        uint32_t cur = ep.bus->getRxRingDrops();
        if (cur > ringDropsBase) {
            dbg::print(F("[isotp] RX ring drops during RX window: "));
            dbg::println(cur - ringDropsBase);
        }
    }
    // vA29.0 diagnostics (review N1): streams still open at RX exit
    // are the vA28.0 VIN signature (FF seen, CFs never arrived) — log
    // them with their retry count and the actual exit reason, so a
    // NO DATA after this call is attributable without a CAN capture.
    // "deadline" means the while-loop condition failed (deadline
    // passed); "quiet" means the quiet window closed the request with
    // responses already collected, which can legitimately strand a
    // slower sender — do not mislabel that as a deadline expiry.
    const char* exitReason = "deadline";
    if (nResp >= maxResp) exitReason = "maxResp";
    else if (cancelled(v)) exitReason = "cancelled";
    else if (!holding78 && nResp > 0 && quietMs > 0 &&
             (uint32_t)(millis() - lastActivity) >= quietMs)
        exitReason = "quiet";
    for (uint8_t i = 0; i < MAX_REASM; i++) {
        if (r[i].active) {
            dbg::print(F("[isotp] RX exit: open stream sender="));
            dbg::print(r[i].sender, HEX);
            dbg::print(F(" total="));
            dbg::print((uint32_t)r[i].total);
            dbg::print(F(" got="));
            dbg::print((uint32_t)r[i].got);
            dbg::print(F(" fcRetries="));
            dbg::print((uint32_t)r[i].fcRetries);
            dbg::print(F(" reason="));
            dbg::println(exitReason);
        }
    }
    // vA13.0 (P1-1): the 0x78 sender never produced a final response inside
    // P2* — report the stashed 0x78 (previous behavior, as fallback).
    if (holding78 && nResp < maxResp) {
        out[nResp].senderId = holdSender;
        out[nResp].len = holdLen;
        for (uint8_t i = 0; i < holdLen; i++) out[nResp].data[i] = holdData[i];
        nResp++;
    }
    return nResp;
}

} // namespace isotp
