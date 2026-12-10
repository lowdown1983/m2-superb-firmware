// M2 multi-mode firmware — PROG (programming) mode implementation (Phase 5).
// See mode_prog.h for the contract and docs/SAFETY_REVIEW.md for the safety
// case this file implements. Service semantics per ISO 14229-1 (public
// standard — cited, never invented); transport per ISO 15765-2 via isotp.h.
// Anything not testable without a bench is INFERRED.

#include "mode_prog.h"
#include "mode_manager.h"  // modes::canBegin0/1, canEnd0/1
#include "mode_mitm.h"     // mitm::suspendRules() (called by the manager)
#include "mode_gateway.h"  // gateway::suspend() (Tier B B6 console-arm hook)
#include "mode_uds.h"      // uds::nrcText() (shared NRC table)
#include "mm_channel.h"    // mm::ST_* codes, mm::Divert/divertByte
#include "isotp.h"
#include "xfer.h"          // Phase 9: shared 0x34/0x36/0x37 download engine
#include "debug.h"         // D3: diagnostic events -> SD log
#ifndef SIM_M2
#include <watchdog.h>
#endif
#include <due_can.h>

namespace prog {

namespace {

// ---- config (staged; survives mode switches) ----
uint8_t busSel = 0;
uint32_t baud = 500000;
uint32_t txId = 0x7E0;
uint32_t rxId = 0x7E8;
bool configured = false;   // set ONLY by explicit bus/baud/tx/rx (interlock c)

// ---- interlock state ----
bool armed = false;
uint32_t armedAt = 0;
bool powerOk = false;      // user attestation: stable 12V+ (NOT a measurement)
constexpr uint32_t ARM_MS = 120000;  // INFERRED: long enough for a flash seq

// ---- runtime ----
bool active = false;
bool busUp = false;
uint8_t session = 0x01;
uint8_t state = ST_IDLE;
uint8_t seedLevel = 0;     // last 0x27 requestSeed level (for sendKey level+1)

// Phase 9: download streaming state lives in the shared xfer module now
// (no image buffering — one chunk at a time). PROG's interlocks
// (armed, powerOk, configured) stay here, untouched.
xfer::State dl;
// vA28.0 (M20): snapshot of the finalized TX CRC32 at finalize time.
// doDone()'s xfer::finish() resets dl (including dl.txCrc32) after
// the CRC compare, so a later doVerify() in ST_DONE would compute
// finalTx = 0 and report MISMATCH on a good flash. doVerify() uses
// this snapshot in ST_DONE and the live accumulator otherwise.
uint32_t doneTxCrc = 0;
bool tpOn = false;         // tester-present auto-enabled in session
uint32_t lastTp = 0;
// vA32.0 (vA27 Tier A M21 port, interim): STREAM_DONE stall bound.
// PROVISIONAL value — it must exceed any legitimate human
// CRC-computation delay, and a human must confirm 300 s (see
// CHANGELOG). Once per episode: the flag resets whenever the
// state leaves STREAM_DONE, so a new transfer warns again.
bool stallWarned = false;
constexpr uint32_t STREAM_DONE_STALL_MS = 300000;  // PROVISIONAL, confirm
uint8_t mitmSuspended = 0;

constexpr uint32_t TP_MS = 2000;        // INFERRED tester-present interval
constexpr uint8_t PROG_CHUNK_MAX = xfer::CHUNK_MAX;  // fits the 48-byte mm frame cap

mm::Divert divert;

// Phase 9: CRC helpers moved to xfer (crc16, crc32feed, crcInit).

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
    if (*e != '\0' || v > 0xFFFFFFFFUL) return false;
    out = (uint32_t)v;
    return true;
}
void printHex2(uint8_t b)
{
    const char* H = "0123456789ABCDEF";
    SerialUSB.write((uint8_t)H[(b >> 4) & 0xF]);
    SerialUSB.write((uint8_t)H[b & 0xF]);
}
void printHexBytes(const uint8_t* d, uint8_t n)
{
    for (uint8_t i = 0; i < n; i++) {
        if (i) SerialUSB.write(' ');
        printHex2(d[i]);
    }
}
void printHex32(uint32_t v)
{
    printHex2((uint8_t)((v >> 24) & 0xFF));
    printHex2((uint8_t)((v >> 16) & 0xFF));
    printHex2((uint8_t)((v >> 8) & 0xFF));
    printHex2((uint8_t)(v & 0xFF));
}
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
    ep.extended = false;  // Phase 5: 11-bit only (same scope as UDS Phase 3)
    ep.txId = txId;
    ep.rxAnyId = rxId;
    return ep;
}

const char* stateName(uint8_t s)
{
    switch (s) {
        case ST_IDLE: return "IDLE";
        case ST_SESSION: return "SESSION";
        case ST_UNLOCKED: return "UNLOCKED";
        case ST_ERASED: return "ERASED";
        case ST_DOWNLOADING: return "DOWNLOADING";
        case ST_STREAM_DONE: return "STREAM_DONE";
        case ST_DONE: return "DONE";
        case ST_ABORTED: return "ABORTED";
        case ST_ERROR: return "ERROR";
        default: return "?";
    }
}

// ---- interlock gates ----
bool needActive()
{
    if (!active) {
        SerialUSB.println(F("PROG mode is not active. Switch to 'prog' mode first."));
        dbg::println(F("[prog] refused: not active"));
        return false;
    }
    return true;
}
bool needArmed()
{
    if (!armed || (uint32_t)(millis() - armedAt) >= ARM_MS) {
        armed = false;
        SerialUSB.println(F("Not armed. Run `prog arm` first (arming lasts 120 s)."));
        dbg::println(F("[prog] refused: not armed"));
        return false;
    }
    return true;
}
bool needPower()
{
    if (!powerOk) {
        SerialUSB.println(F("No power attestation. Run `prog power ok` to confirm"));
        SerialUSB.println(F("a stable 12V+ supply (see docs/SAFETY_REVIEW.md §4)."));
        dbg::println(F("[prog] refused: power not attested"));
        return false;
    }
    return true;
}
bool needConfigured()
{
    if (!configured) {
        SerialUSB.println(F("Addressing not configured. Set bus/tx/rx explicitly first."));
        dbg::println(F("[prog] refused: addressing not configured"));
        return false;
    }
    return true;
}

// Send one service, get one response. Returns true on positive response.
// respLen = response length; negative responses are reported, not hidden.
bool txService(const uint8_t* svc, uint8_t svcLen,
               uint8_t* resp, uint8_t respCap, uint8_t& respLen,
               uint16_t timeoutMs = 1000)
{
    respLen = 0;
    if (!busAcquire()) return false;
    isotp::Endpoint ep = endpoint();
    if (!isotp::request(ep, svc, svcLen, resp, respCap, respLen, timeoutMs)) {
        SerialUSB.println(F("NO DATA (timeout)"));
        dbg::print(F("[prog] TX svc=0x"));
        dbg::print((uint32_t)svc[0], HEX);
        dbg::print(F(" NO DATA (timeout "));
        dbg::print((uint32_t)timeoutMs);
        dbg::println(F(" ms)"));
        return false;
    }
    if (respLen >= 3 && resp[0] == 0x7F) {
        SerialUSB.print(F("NEGATIVE: "));
        SerialUSB.print(uds::nrcText(resp[2]));
        SerialUSB.print(F(" (NRC 0x"));
        printHex2(resp[2]);
        SerialUSB.println(')');
        dbg::print(F("[prog] NEGATIVE svc=0x"));
        dbg::print((uint32_t)svc[0], HEX);
        dbg::print(F(" NRC 0x"));
        dbg::print((uint32_t)resp[2], HEX);
        dbg::print(F(" ("));
        dbg::print(uds::nrcText(resp[2]));
        dbg::println(F(")"));
        return false;
    }
    if (respLen >= 1 && resp[0] == (uint8_t)(svc[0] + 0x40)) return true;
    SerialUSB.print(F("UNEXPECTED response SID 0x"));
    printHex2(resp[0]);
    SerialUSB.println();
    dbg::print(F("[prog] UNEXPECTED response SID 0x"));
    dbg::print((uint32_t)resp[0], HEX);
    dbg::print(F(" (svc=0x"));
    dbg::print((uint32_t)svc[0], HEX);
    dbg::println(F(")"));
    return false;
}

// Phase 9: xfer Io callbacks (PROG transport).
bool progTransferData(void* ctx, uint8_t blockSeq,
                     const uint8_t* data, uint8_t len,
                     uint8_t* resp, uint8_t respCap, uint8_t& respLen)
{
    (void)ctx;
    // ISO 14229-1 TransferData: [0x36, blockSequenceCounter, data...].
    uint8_t req[2 + xfer::CHUNK_MAX];
    req[0] = 0x36; req[1] = blockSeq;
    for (uint8_t i = 0; i < len; i++) req[2 + i] = data[i];
    uint8_t r[16]; uint8_t rl = 0;
    // ECU flash-write per block can be slow — long timeout (INFERRED).
    if (!txService(req, (uint8_t)(2 + len), r, sizeof(r), rl, 5000))
        return false;
    uint8_t n = (rl <= respCap) ? rl : respCap;
    for (uint8_t i = 0; i < n; i++) resp[i] = r[i];
    respLen = n;
    return true;
}
bool progTransferExit(void* ctx)
{
    (void)ctx;
    const uint8_t t37[1] = { 0x37 };
    uint8_t r[16]; uint8_t rl = 0;
    if (!busUp) return false;
    isotp::Endpoint ep = endpoint();
    if (!isotp::request(ep, t37, 1, r, sizeof(r), rl, 500)) return false;
    return rl >= 1 && r[0] == 0x77;
}
void progNote(void* ctx, const char* msg)
{
    (void)ctx;
    SerialUSB.print(F("[prog] "));
    SerialUSB.println(msg);
    dbg::print(F("[prog] "));
    dbg::println(msg);
}
xfer::Io progXferIo()
{
    xfer::Io io;
    io.ctx = nullptr;
    io.transferData = progTransferData;
    io.transferExit = progTransferExit;
    io.note = progNote;
    return io;
}

void abortTransfer(const char* reason, bool userAbort)
{
    const uint8_t priorState = state;
    // Phase 9: the shared engine does the best-effort 0x37 + state clear;
    // PROG clears its own arm/session state here (interlocks intact).
    if (state == ST_DOWNLOADING || state == ST_STREAM_DONE) {
        xfer::Io io = progXferIo();
        xfer::abort(dl, io, reason);
    }
    state = userAbort ? ST_ABORTED : ST_ERROR;
    armed = false; tpOn = false;
    // vA32.0 (vA27 Tier A M20 port, interim warning only): aborting
    // from STREAM_DONE sends 0x37 via the shared engine above, with
    // no CRC comparison — so this "discard" may finalize the transfer
    // from the ECU's point of view. Say so loudly; do NOT gate abort
    // on armed (SAFETY_REVIEW §3(a): abort stays always available).
    // A true discard primitive (e.g. stop tester-present and let the
    // session time out without 0x37) is still owed as Tier B.
    if (priorState == ST_STREAM_DONE) {
        SerialUSB.println(F("WARNING: abort from STREAM_DONE sent 0x37 (best-effort) — the ECU may treat this transfer as COMPLETE."));
        SerialUSB.println(F("This is NOT a verified finalize and NOT a discard: CRC was never compared."));
        dbg::println(F("[prog] abort from STREAM_DONE: 0x37 sent (best-effort), NOT a verified finalize, NOT a discard, CRC never compared"));
    }
    SerialUSB.println(F("Transfer state cleared and disarmed. See docs/SAFETY_REVIEW.md §5."));
    dbg::print(F("[prog] abort: "));
    dbg::print(reason);
    dbg::print(userAbort ? F(" (user), state was ") : F(" (error), state was "));
    dbg::print(stateName(priorState));
    dbg::println(F(", state cleared, disarmed"));
}

// ---- service flows ----

bool doSession()
{
    const uint8_t req[2] = { 0x10, 0x02 };  // programmingSession
    uint8_t r[16]; uint8_t rl = 0;
    SerialUSB.println(F("TX: 10 02 (DiagnosticSessionControl/programmingSession)"));
    if (!txService(req, 2, r, sizeof(r), rl)) return false;
    session = 0x02;
    state = ST_SESSION;
    tpOn = true; lastTp = 0;  // keep the session alive during the sequence
    SerialUSB.println(F("Positive: programming session active."));
    dbg::println(F("[prog] session 0x02 positive: programming session active"));
    return true;
}

bool doSeed(uint8_t level, bool fromConsole)
{
    const uint8_t req[2] = { 0x27, level };
    uint8_t r[128]; uint8_t rl = 0;
    if (fromConsole) { SerialUSB.print(F("TX: 27 ")); printHex2(level); SerialUSB.println(); }
    if (!txService(req, 2, r, sizeof(r), rl)) return false;
    // Positive: [0x67, level, seed...] (ISO 14229-1). The seed is shown;
    // NO key algorithm exists here — the user supplies the key.
    seedLevel = level;
    SerialUSB.print(F("Seed (level 0x"));
    printHex2(level);
    SerialUSB.print(F("): "));
    if (rl > 2) printHexBytes(r + 2, (uint8_t)(rl - 2));
    else SerialUSB.print(F("(none — zero-length seed)"));
    SerialUSB.println();
    SerialUSB.println(F("Compute the key with your own tooling and send it via `prog key`."));
    // Level only — seed bytes are never logged (D3 redaction rule).
    dbg::print(F("[prog] seed received, level 0x"));
    dbg::print((uint32_t)level, HEX);
    dbg::println(F(" (seed bytes not logged)"));
    return true;
}

bool doKey(const uint8_t* key, uint8_t keyLen)
{
    uint8_t req[2 + 64];
    if (keyLen == 0 || keyLen > 64) {
        SerialUSB.println(F("Empty or oversized key."));
        return false;
    }
    req[0] = 0x27; req[1] = (uint8_t)(seedLevel + 1);
    for (uint8_t i = 0; i < keyLen; i++) req[2 + i] = key[i];
    uint8_t r[16]; uint8_t rl = 0;
    SerialUSB.println(F("TX: 27 <key> (sendKey — user-supplied, never computed here)"));
    if (!txService(req, (uint8_t)(2 + keyLen), r, sizeof(r), rl)) return false;
    state = ST_UNLOCKED;
    SerialUSB.println(F("Positive: security unlocked."));
    dbg::println(F("[prog] sendKey positive: security unlocked (key not logged)"));
    return true;
}

bool doErase(uint16_t routineId)
{
    // ISO 14229-1 RoutineControl: [0x31, 0x01=startRoutine, routineId BE16].
    const uint8_t req[4] = { 0x31, 0x01,
        (uint8_t)(routineId >> 8), (uint8_t)(routineId & 0xFF) };
    uint8_t r[16]; uint8_t rl = 0;
    SerialUSB.print(F("TX: 31 01 "));
    printHex2(req[2]); SerialUSB.write(' '); printHex2(req[3]);
    SerialUSB.println(F(" (startRoutine)"));
    // Erase can take seconds — long timeout (INFERRED).
    if (!txService(req, 4, r, sizeof(r), rl, 30000)) return false;
    state = ST_ERASED;
    SerialUSB.println(F("Positive: erase routine completed."));
    dbg::print(F("[prog] erase routine 0x"));
    dbg::print((uint32_t)routineId, HEX);
    dbg::println(F(" positive: completed"));
    return true;
}

bool doDownload(uint32_t addr, uint32_t len, uint8_t alfid)
{
    // ISO 14229-1 RequestDownload:
    // [0x34, dataFormatIdentifier, addressAndLengthFormatIdentifier,
    //  memoryAddress[], memorySize[]].
    // alfid: low nibble = address byte count, high nibble = size byte count.
    uint8_t aLen = (uint8_t)(alfid & 0x0F);
    uint8_t sLen = (uint8_t)((alfid >> 4) & 0x0F);
    if (aLen == 0 || aLen > 4 || sLen == 0 || sLen > 4) {
        SerialUSB.println(F("Bad alfid (nibbles must be 1..4)."));
        dbg::println(F("[prog] download rejected: bad alfid"));
        return false;
    }
    uint8_t req[3 + 8];
    req[0] = 0x34; req[1] = 0x00; req[2] = alfid;  // dfi 0x00 = uncompressed/unencrypted
    for (uint8_t i = 0; i < aLen; i++)
        req[3 + i] = (uint8_t)((addr >> (8 * (aLen - 1 - i))) & 0xFF);
    for (uint8_t i = 0; i < sLen; i++)
        req[3 + aLen + i] = (uint8_t)((len >> (8 * (sLen - 1 - i))) & 0xFF);
    uint8_t reqLen = (uint8_t)(3 + aLen + sLen);
    uint8_t r[16]; uint8_t rl = 0;
    SerialUSB.print(F("TX: "));
    printHexBytes(req, reqLen);
    SerialUSB.println(F(" (RequestDownload)"));
    if (!txService(req, reqLen, r, sizeof(r), rl)) return false;
    // Positive: [0x74, lengthFormatIdentifier, maxNumberOfBlockLength...].
    // Phase 9: parsed into a local; the shared engine stores it (dl.maxBlockLen).
    uint32_t maxBlock = 0;
    if (rl >= 2) {
        uint8_t mbLen = (uint8_t)((r[1] >> 4) & 0x0F);
        for (uint8_t i = 0; i < mbLen && (uint8_t)(2 + i) < rl; i++)
            maxBlock = (maxBlock << 8) | r[2 + i];
    }
    SerialUSB.print(F("Positive: download accepted. ECU max block length: "));
    if (maxBlock) {
        SerialUSB.print(maxBlock);
        if (maxBlock < (uint32_t)(PROG_CHUNK_MAX + 2))
            SerialUSB.print(F("  WARNING: smaller than our 43-byte 0x36 blocks!"));
    } else SerialUSB.print(F("(not reported)"));
    SerialUSB.println();
    dbg::print(F("[prog] download accepted, ECU max block "));
    dbg::println(maxBlock);
    // Phase 9: open the shared download engine.
    // F-03-01: the 0x34-declared length is now the engine's invariant.
    if (!xfer::open(dl, len, maxBlock, millis())) {
        SerialUSB.println(F("Download rejected: zero declared length."));
        dbg::println(F("[prog] download rejected: zero declared length"));
        return false;
    }
    state = ST_DOWNLOADING;
    SerialUSB.println(F("Send image chunks now (web /prog upload, or mm channel)."));
    return true;
}

// One download chunk -> one 0x36 TransferData, immediately (streaming).
// Phase 9: the shared xfer engine does the work; PROG maps the result
// onto its state machine and keeps its interlocks. Returns mm ST_*.
uint8_t feedChunk(uint16_t seq, uint8_t flags, const uint8_t* data, uint8_t len,
                  uint16_t crc, uint16_t& ackSeq)
{
    ackSeq = seq;
    if (state != ST_DOWNLOADING) {
        SerialUSB.println(F("[prog] chunk rejected: not in DOWNLOADING state."));
        dbg::println(F("[prog] chunk rejected: not in DOWNLOADING state"));
        return mm::ST_ERR;
    }
    // Tier B B3: re-check arm AND power on EVERY chunk. The old code
    // checked only state, so a 120 s arm could expire mid-upload
    // (large image, slow chunks) and flashing continued to
    // ST_STREAM_DONE — by then the bytes were already in the ECU
    // and mmDone refusing only blocked 0x37, not the written blocks.
    // On expiry, abortTransfer() sends the best-effort 0x37 via the
    // shared engine and clears state (policy: abort, not finish the
    // block). A normal fast upload (arm live, power attested) is
    // unaffected. Note: prog::feedChunk is called only from mmData,
    // so this re-check is mm-path-only; the console upload path
    // does not go through here.
    if (!armed || (uint32_t)(millis() - armedAt) >= ARM_MS || !powerOk) {
        abortTransfer("arm expired or power not attested during download",
                      false);
        return mm::ST_ERR;
    }
    xfer::Io io = progXferIo();
    uint8_t rc = xfer::feedChunk(dl, io, seq, flags, data, len, crc, ackSeq);
    if (rc == 0) {
        if (dl.streamDone) {
            state = ST_STREAM_DONE;
            SerialUSB.println(F("Run `prog done` / finalize to compare CRCs."));
        }
        return mm::ST_OK;
    }
    // Shared engine already aborted (best-effort 0x37 sent).
    state = ST_ERROR;
    armed = false; tpOn = false;
    SerialUSB.println(F("Transfer state cleared and disarmed. See docs/SAFETY_REVIEW.md §5."));
    return (rc == 1) ? mm::ST_BAD_ARG : mm::ST_ERR;
}

bool doDone(uint32_t fileCrc32)
{
    if (state != ST_STREAM_DONE) {
        SerialUSB.println(F("No complete stream to finalize (need LAST chunk first)."));
        return false;
    }
    uint32_t finalCrc = dl.txCrc32 ^ 0xFFFFFFFFUL;
    // vA28.0 (M20): snapshot BEFORE finish() resets dl (see above).
    doneTxCrc = finalCrc;
    SerialUSB.print(F("TX CRC32: 0x")); printHex32(finalCrc);
    SerialUSB.print(F("  file CRC32: 0x")); printHex32(fileCrc32);
    SerialUSB.println();
    dbg::print(F("[prog] done: TX CRC32 0x"));
    dbg::print(finalCrc, HEX);
    dbg::print(F(" file CRC32 0x"));
    dbg::print(fileCrc32, HEX);
    dbg::println(finalCrc == fileCrc32 ? F(" MATCH") : F(" MISMATCH"));
    // Phase 9: shared finalize (CRC compare + 0x37).
    xfer::Io io = progXferIo();
    if (!xfer::finish(dl, io, fileCrc32)) {
        state = ST_ERROR;
        armed = false; tpOn = false;
        SerialUSB.println(F("Transfer state cleared and disarmed. See docs/SAFETY_REVIEW.md §5."));
        return false;
    }
    state = ST_DONE;
    armed = false; tpOn = false;
    SerialUSB.println(F("Positive: transfer complete and verified. Disarmed."));
    return true;
}

bool doVerify(uint32_t addr, uint32_t len, uint8_t alfid,
                uint32_t* rxCrcOut, uint8_t* matchOut)
{
    // Optional read-back: 0x23 ReadMemoryByAddress over the flashed region,
    // CRC32 of the read-back vs the transmitted CRC32. Availability is
    // INFERRED — not all ECUs support 0x23 in programming session.
    if (state != ST_DONE && state != ST_STREAM_DONE) {
        SerialUSB.println(F("Nothing to verify against (no completed download)."));
        return false;
    }
    uint8_t aLen = (uint8_t)(alfid & 0x0F);
    uint8_t sLen = (uint8_t)((alfid >> 4) & 0x0F);
    if (aLen == 0 || aLen > 4 || sLen == 0 || sLen > 4) {
        SerialUSB.println(F("Bad alfid (nibbles must be 1..4)."));
        return false;
    }
    uint32_t rxCrc = 0xFFFFFFFFUL;
    uint32_t remaining = len;
    uint32_t cur = addr;
    constexpr uint16_t READ_SZ = 128;  // per-read chunk (INFERRED sane size)
    SerialUSB.println(F("Read-back verify (0x23)..."));
    while (remaining > 0) {
        uint16_t want = (remaining > READ_SZ) ? READ_SZ : (uint16_t)remaining;
        uint8_t req[3 + 8];
        req[0] = 0x23; req[1] = alfid;
        for (uint8_t i = 0; i < aLen; i++)
            req[2 + i] = (uint8_t)((cur >> (8 * (aLen - 1 - i))) & 0xFF);
        // size field width = sLen bytes; encode `want`
        for (uint8_t i = 0; i < sLen; i++)
            req[2 + aLen + i] = (uint8_t)(((uint32_t)want >> (8 * (sLen - 1 - i))) & 0xFF);
        uint8_t reqLen = (uint8_t)(2 + aLen + sLen);
        uint8_t r[160]; uint8_t rl = 0;
        if (!txService(req, reqLen, r, sizeof(r), rl, 2000)) {
            SerialUSB.println(F("Verify aborted: ECU did not answer 0x23."));
            dbg::println(F("[prog] verify aborted: ECU did not answer 0x23"));
            SerialUSB.println(F("(0x23 availability is INFERRED — the ECU may not support it.)"));
            return false;
        }
        // Positive: [0x63, data...]. r[0] already checked == 0x63 by txService.
        uint8_t got = (uint8_t)(rl - 1);
        rxCrc = xfer::crc32feed(rxCrc, r + 1, got);
        cur += got;
        if (got == 0 || (uint32_t)got > remaining) break;  // avoid infinite loop
        remaining -= got;
#ifndef SIM_M2
        // vA30.0 R4: each chunk's txService() is bounded by its
        // 2,000 ms deadline, so a completed chunk is progress, but
        // a large verify is many chunks and would false-reset
        // without this kick — during a flash-related operation,
        // the worst place for a surprise reset. A hang inside one
        // chunk never reaches it.
        watchdogReset();
#endif
        if (got < want) break;  // ECU gave less than asked; stop
    }
    uint32_t finalRx = rxCrc ^ 0xFFFFFFFFUL;
    // vA28.0 (M20): in ST_DONE the live accumulator is gone (console
    // doDone's finish() reset it), so use the finalize-time snapshot
    // — set by doDone() or, for the mm path, by mmDone(). In
    // ST_STREAM_DONE the live accumulator is still the right source.
    uint32_t finalTx = (state == ST_DONE) ? doneTxCrc
                                          : (dl.txCrc32 ^ 0xFFFFFFFFUL);
    SerialUSB.print(F("Read-back CRC32: 0x")); printHex32(finalRx);
    SerialUSB.print(F("  transmitted CRC32: 0x")); printHex32(finalTx);
    SerialUSB.println();
    dbg::print(F("[prog] verify CRC32 read-back 0x"));
    dbg::print(finalRx, HEX);
    dbg::print(F(" transmitted 0x"));
    dbg::print(finalTx, HEX);
    dbg::println(finalRx == finalTx ? F(" MATCH") : F(" MISMATCH"));
    if (finalRx == finalTx) {
        SerialUSB.println(F("VERIFY: MATCH — ECU content equals transmitted image."));
        if (rxCrcOut) *rxCrcOut = finalRx;
        if (matchOut) *matchOut = 1;
        return true;
    }
    SerialUSB.println(F("VERIFY: MISMATCH — do NOT trust this flash."));
    if (rxCrcOut) *rxCrcOut = finalRx;
    if (matchOut) *matchOut = 0;
    return false;
}

bool doReset()
{
    const uint8_t req[2] = { 0x11, 0x01 };  // hardReset
    uint8_t r[16]; uint8_t rl = 0;
    SerialUSB.println(F("TX: 11 01 (ECUReset/hardReset)"));
    if (!txService(req, 2, r, sizeof(r), rl)) return false;
    session = 0x01; state = ST_IDLE; tpOn = false; armed = false;
    SerialUSB.println(F("Positive: ECU reset. Session back to default; disarmed."));
    dbg::println(F("[prog] ECU reset positive: session default, disarmed"));
    return true;
}

void printStatus()
{
    SerialUSB.print(F("PROG state: ")); SerialUSB.println(stateName(state));
    SerialUSB.print(F("  session: 0x")); printHex2(session);
    SerialUSB.print(F("  bus: CAN")); SerialUSB.print(busSel);
    SerialUSB.print(F(" @ ")); SerialUSB.print(baud);
    SerialUSB.print(F("  TX 0x")); SerialUSB.print(String(txId, HEX));
    SerialUSB.print(F(" RX 0x")); SerialUSB.print(String(rxId, HEX));
    SerialUSB.print(F("  configured: ")); SerialUSB.println(configured ? F("yes") : F("NO"));
    SerialUSB.print(F("  armed: "));
    if (armed && (uint32_t)(millis() - armedAt) < ARM_MS) SerialUSB.println(F("yes"));
    else SerialUSB.println(F("no"));
    SerialUSB.print(F("  power attested: ")); SerialUSB.println(powerOk ? F("yes") : F("NO"));
    SerialUSB.print(F("  tester-present: ")); SerialUSB.println(tpOn ? F("on") : F("off"));
    SerialUSB.print(F("  bytes sent: ")); SerialUSB.print(dl.bytesRx);
    SerialUSB.print(F("  chunks: ")); SerialUSB.print(dl.chunksRx);
    SerialUSB.print(F("  ECU max block: "));
    SerialUSB.println(dl.maxBlockLen ? String(dl.maxBlockLen) : F("(unknown)"));
    SerialUSB.print(F("  TX CRC32: 0x")); printHex32(dl.txCrc32 ^ 0xFFFFFFFFUL); SerialUSB.println();
    SerialUSB.print(F("  MITM rules suspended on arm: ")); SerialUSB.println(mitmSuspended);
}

void printHelp()
{
    SerialUSB.println(F("PROG console (config any time; bus commands need 'prog' mode):"));
    SerialUSB.println(F("  prog status | prog bus 0|1 | prog baud <n> | prog tx <hex> | prog rx <hex>"));
    SerialUSB.println(F("  prog arm | prog power ok"));
    SerialUSB.println(F("  prog session | prog seed <lvl> | prog key <hex...>  (key=user-supplied)"));
    SerialUSB.println(F("  prog erase <ridHex> | prog download <addrHex> <lenHex> [alfidHex]"));
    SerialUSB.println(F("  prog verify <addrHex> <lenHex> [alfidHex] | prog done <fileCrc32Hex>"));
    SerialUSB.println(F("  prog reset | prog abort"));
    SerialUSB.println(F("Destructive steps need `prog arm` (+ power attestation for erase/download)."));
    SerialUSB.println(F("READ docs/SAFETY_REVIEW.md BEFORE flashing anything."));
}

} // namespace (anonymous)

// vA35.0 (N38): the count the status page reports is the most
// recent ARM's suspend count. begin()'s argument is legacy
// (enterProg passes 0); the arm paths call this setter.
void setMitmSuspended(uint8_t n)
{
    mitmSuspended = n;
}

void begin(uint8_t suspended)
{
    active = true;
    busUp = false;      // lazy: first command acquires (ownership rule)
    session = 0x01;
    state = ST_IDLE;
    configured = false; // interlock (c): must be set explicitly each entry
    armed = false;
    powerOk = false;    // attestation does NOT survive a mode switch
    seedLevel = 0;
    xfer::reset(dl);  // Phase 9: shared download engine state
    doneTxCrc = 0;  // vA28.0 (M20): no finalized transfer on entry
    stallWarned = false;  // vA32.0 (M21): fresh episode per entry
    tpOn = false;
    mitmSuspended = suspended;
    divert.sawF1 = false; divert.sawF1At = 0; divert.binActive = false;
    xfer::crcInit();
    SerialUSB.println(F("PROG mode: UDS flashing over CAN ISO-TP (11-bit)."));
    SerialUSB.println(F("READ docs/SAFETY_REVIEW.md before use. Nothing is armed."));
    dbg::print(F("[prog] enter (MITM rules suspended="));
    dbg::print((uint32_t)suspended);
    dbg::println(F(")"));
    if (suspended > 0) {
        SerialUSB.print(F("[prog] MITM rule table auto-suspended: "));
        SerialUSB.print(suspended);
        SerialUSB.println(F(" rule(s) cleared. They are NOT restored on exit —"));
        SerialUSB.println(F("re-add them deliberately via `mitm rule add` / the /mitm page."));
    }
}

// vA32.0 (vA27 Tier A N35 port): see mode_prog.h. SESSION/IDLE/DONE
// are not transfers in flight — autodet during those states is fine.
bool isTransferActive()
{
    return active && (state == ST_DOWNLOADING || state == ST_STREAM_DONE);
}

void loop()
{
    // mm control-channel divert on Serial (chunk upload + supervision).
    while (Serial.available() > 0) {
        uint8_t b = (uint8_t)Serial.read();
        mm::divertByte(divert, b);
    }
    if (!active) return;
    uint32_t now = millis();
    // Tester-present keepalive while a non-default session is up.
    if (tpOn && busUp && session != 0x01 &&
        (uint32_t)(now - lastTp) >= TP_MS) {
        // vA10.0 (A2-3): 0x80 = suppressPosRspMsgIndicationBit (ISO 14229-1),
        // same fix as mode_uds.cpp.
        const uint8_t tp[2] = { 0x3E, 0x80 };
        isotp::Endpoint ep = endpoint();
        uint8_t r[8]; uint8_t rl = 0;
        isotp::request(ep, tp, 2, r, sizeof(r), rl, 500);
        lastTp = now;
    }
    // Chunk watchdog: a stalled upload must not leave the ECU hanging.
    // Phase 9: shared engine watchdog; PROG clears its own state after.
    if (state == ST_DOWNLOADING) {
        xfer::Io io = progXferIo();
        if (xfer::watchdog(dl, io, now)) {
            state = ST_ERROR;
            armed = false; tpOn = false;
            SerialUSB.println(F("Transfer state cleared and disarmed. See docs/SAFETY_REVIEW.md §5."));
        }
    }
    // vA32.0 (M21, interim): a complete-but-unfinalized STREAM_DONE
    // transfer used to sit forever with tester-present holding the
    // ECU session open, because the chunk watchdog fires only while
    // DOWNLOADING. On stall, stop the keepalive and disarm — but
    // PRESERVE the stream state and send NO 0x37, so re-arm +
    // `prog done` can still finalize. A naive abort here would
    // trigger M20 (0x37 finalizing a "discard"). The vA30 watchdog
    // does not supersede this: the main loop is alive and kicking
    // during a stall, so no reset fires.
    if (state == ST_STREAM_DONE) {
        if (!stallWarned &&
            (uint32_t)(now - dl.lastChunkAt) >= STREAM_DONE_STALL_MS) {
            stallWarned = true;
            tpOn = false;
            armed = false;
            SerialUSB.println(F("WARNING: STREAM_DONE stall — tester-present STOPPED after 300 s (PROVISIONAL bound)."));
            SerialUSB.println(F("Transfer NOT finalized, NO 0x37 sent, stream state PRESERVED."));
            SerialUSB.println(F("Re-arm and run `prog done` to finalize, or abort deliberately."));
            dbg::println(F("[prog] STREAM_DONE stall: keepalive stopped, state preserved, no 0x37"));
        }
    } else {
        stallWarned = false;
    }
}

void exit()
{
    if (state == ST_DOWNLOADING || state == ST_STREAM_DONE)
        abortTransfer("mode exit during transfer", true);
    busRelease();   // idempotent; manager's quiesceBuses() follows
    active = false;
    armed = false;
    tpOn = false;
    // Tier A (N1): reset runtime state in exit, matching begin(), so
    // mmStatus between exit and the next entry does not report a stale
    // session, transfer state, configured interlock, power attestation,
    // or seed level. Applied after abortTransfer (which may set
    // ST_ABORTED) so the post-exit status is the begin-state, IDLE.
    // Bus/baud/tx/rx values themselves are staged config and are
    // intentionally left alone; `configured` (the interlock flag) is
    // reset, and must be set explicitly again on the next entry.
    session = 0x01;
    state = ST_IDLE;
    configured = false;
    powerOk = false;
    seedLevel = 0;
    doneTxCrc = 0;  // vA28.0 (M20): snapshot dies with the session
    dbg::println(F("[prog] exit"));
}

void console(char* line)
{
    while (*line == ' ') line++;
    if (*line == '\0') { printHelp(); return; }

    char* save = nullptr;
    char* tok = strtok_r(line, " \t", &save);
    if (!tok) { printHelp(); return; }

    if (strcasecmp(tok, "status") == 0) { printStatus(); return; }
    if (strcasecmp(tok, "help") == 0) { printHelp(); return; }

    if (strcasecmp(tok, "bus") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        if (a && (a[0] == '0' || a[0] == '1') && a[1] == '\0') {
            uint8_t nb = (uint8_t)(a[0] - '0');
            if (nb != busSel) { busSel = nb; busRelease(); }
            configured = true;
            SerialUSB.print(F("PROG bus: CAN")); SerialUSB.println(busSel);
        } else SerialUSB.println(F("usage: prog bus 0|1"));
        return;
    }
    if (strcasecmp(tok, "baud") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        uint32_t b = a ? (uint32_t)strtoul(a, nullptr, 10) : 0;
        if (validBaud(b)) {
            if (b != baud) { baud = b; busRelease(); }
            configured = true;
            SerialUSB.print(F("PROG baud: ")); SerialUSB.println(baud);
        } else SerialUSB.println(F("usage: prog baud <100000|125000|250000|500000|800000|1000000>"));
        return;
    }
    if (strcasecmp(tok, "tx") == 0 || strcasecmp(tok, "rx") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        uint32_t v = 0;
        if (a && hexU32(a, v) && v <= 0x7FF) {
            if (tok[0] == 't' || tok[0] == 'T') txId = v; else rxId = v;
            configured = true;
            SerialUSB.print(tok); SerialUSB.print(F(" ID: 0x"));
            SerialUSB.println(String(v, HEX));
        } else SerialUSB.println(F("usage: prog tx|rx <hex, 11-bit>"));
        return;
    }
    if (strcasecmp(tok, "arm") == 0) {
        if (!needActive()) return;
        armed = true; armedAt = millis();
        // Tier B (B6): PROG suspend is deferred to arming, not entry —
        // same hook as the mm arm path (mmProgArmCb). Both suspends
        // are idempotent, so a console arm after an mm arm clears
        // nothing new. Entering PROG and leaving without arming
        // leaves both tables intact.
        setMitmSuspended(mitm::suspendRules());  // vA35.0 (N38): record the arm's count for prog status
        gateway::suspend();
        SerialUSB.println(F("Armed for 120 s. Destructive steps will now run."));
        dbg::println(F("[prog] armed (120 s window)"));
        return;
    }
    if (strcasecmp(tok, "power") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        if (a && strcasecmp(a, "ok") == 0) {
            powerOk = true;
            dbg::println(F("[prog] power attested (user attestation, not measured)"));
            SerialUSB.println(F("Power attested: stable 12V+ confirmed (user attestation,"));
            SerialUSB.println(F("NOT a measurement — see docs/SAFETY_REVIEW.md §4)."));
        } else SerialUSB.println(F("usage: prog power ok"));
        return;
    }
    if (strcasecmp(tok, "abort") == 0) {
        if (!needActive()) return;
        abortTransfer("user abort", true);
        return;
    }
    // ---- bus-touching commands below ----
    if (strcasecmp(tok, "session") == 0) {
        if (!needActive() || !needConfigured()) return;
        doSession();
        return;
    }
    if (strcasecmp(tok, "seed") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        uint8_t lvl = 0;
        if (!needActive() || !needConfigured() || !a || !hexByte(a, lvl)) {
            SerialUSB.println(F("usage: prog seed <levelHex>"));
            return;
        }
        doSeed(lvl, true);
        return;
    }
    if (strcasecmp(tok, "key") == 0) {
        if (!needActive() || !needConfigured() || !needArmed()) return;
        uint8_t key[64]; uint8_t n = 0; uint8_t b = 0;
        for (char* a = strtok_r(nullptr, " \t", &save);
             a && n < sizeof(key);
             a = strtok_r(nullptr, " \t", &save)) {
            if (!hexByte(a, b)) { SerialUSB.println(F("Bad hex byte.")); return; }
            key[n++] = b;
        }
        // vA28.0 (N34): the loop stops at 64 bytes, so a longer key
        // used to be silently truncated and the truncated key sent
        // (fail-safe in direction — the ECU rejects it — but with no
        // signal until the unlock fails). Any token left over after
        // a full buffer means the input was over-long: refuse with
        // nothing sent. (If the loop ended on end-of-input, the
        // extra strtok_r below returns null and nothing changes.)
        if (strtok_r(nullptr, " \t", &save) != nullptr) {
            SerialUSB.println(F("key too long (max 64 bytes), nothing sent."));
            return;
        }
        if (n == 0) { SerialUSB.println(F("usage: prog key <hex...>")); return; }
        doKey(key, n);
        return;
    }
    if (strcasecmp(tok, "erase") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        uint32_t rid = 0;
        if (!needActive() || !needConfigured() || !needArmed() || !needPower() ||
            !a || !hexU32(a, rid) || rid > 0xFFFF) {
            SerialUSB.println(F("usage: prog erase <routineIdHex>"));
            return;
        }
        doErase((uint16_t)rid);
        return;
    }
    if (strcasecmp(tok, "download") == 0) {
        char* aA = strtok_r(nullptr, " \t", &save);
        char* aL = strtok_r(nullptr, " \t", &save);
        char* aF = strtok_r(nullptr, " \t", &save);
        uint32_t addr = 0, len = 0; uint8_t alfid = 0x44;
        uint8_t f = 0;
        if (!needActive() || !needConfigured() || !needArmed() || !needPower() ||
            !aA || !hexU32(aA, addr) || !aL || !hexU32(aL, len) || len == 0 ||
            (aF && !hexByte(aF, f))) {
            SerialUSB.println(F("usage: prog download <addrHex> <lenHex> [alfidHex]"));
            return;
        }
        if (aF) alfid = f;
        doDownload(addr, len, alfid);
        return;
    }
    if (strcasecmp(tok, "verify") == 0) {
        char* aA = strtok_r(nullptr, " \t", &save);
        char* aL = strtok_r(nullptr, " \t", &save);
        char* aF = strtok_r(nullptr, " \t", &save);
        uint32_t addr = 0, len = 0; uint8_t alfid = 0x44;
        uint8_t f = 0;
        if (!needActive() || !needConfigured() ||
            !aA || !hexU32(aA, addr) || !aL || !hexU32(aL, len) || len == 0 ||
            (aF && !hexByte(aF, f))) {
            SerialUSB.println(F("usage: prog verify <addrHex> <lenHex> [alfidHex]"));
            return;
        }
        if (aF) alfid = f;
        doVerify(addr, len, alfid, nullptr, nullptr);
        return;
    }
    if (strcasecmp(tok, "done") == 0) {
        char* a = strtok_r(nullptr, " \t", &save);
        uint32_t fcrc = 0;
        if (!needActive() || !needArmed() || !a || !hexU32(a, fcrc)) {
            SerialUSB.println(F("usage: prog done <fileCrc32Hex>"));
            return;
        }
        doDone(fcrc);
        return;
    }
    if (strcasecmp(tok, "reset") == 0) {
        if (!needActive() || !needArmed()) return;
        doReset();
        return;
    }
    printHelp();
}

// ---- mm-channel ops ----

uint8_t mmCfg(uint8_t bus, uint32_t baudIn, uint32_t txIdIn, uint32_t rxIdIn)
{
    if (bus > 1 || !validBaud(baudIn) || txIdIn > 0x7FF || rxIdIn > 0x7FF)
        return mm::ST_BAD_ARG;
    bool busChanged = (bus != busSel) || (baudIn != baud);
    busSel = bus; baud = baudIn; txId = txIdIn; rxId = rxIdIn;
    configured = true;   // explicit selection (interlock c)
    if (busChanged) busRelease();  // re-acquire lazily
    return mm::ST_OK;
}

uint8_t mmTx(const uint8_t* svc, uint8_t svcLen,
             uint8_t* resp, uint8_t* respLen, uint8_t* nResp)
{
    *nResp = 0; *respLen = 0;
    if (!active) return mm::ST_ERR;   // PROG_TX only valid in PROG mode
    if (svcLen == 0 || svcLen > 12) return mm::ST_BAD_ARG;
    // Defense in depth (SAFETY_REVIEW.md §3): destructive services require a
    // live arm even on this raw path. The web wizard always arms first
    // (progArmWeb) and the console enforces arm in console(), so legitimate
    // flows are unaffected — this closes the hole where a future caller
    // forgets to arm. Same pattern does NOT apply to CMD_UDS_TX (diagnostics
    // only); PROG mode can brick an ECU, so it gets the stronger rule.
    // vA31.0 (vA27 Tier A M16 port, console parity): the mm path used
    // to gate only the destructive set below, so 0x10 session control,
    // 0x27 security access and 0x23 read-memory went out with no
    // configured/armed check while the console path gated them.
    // (a) Every service now requires `configured` (console-parity with
    // `prog session` / `prog seed`). (b) A 0x27 sendKey (svcLen >= 3:
    // subfunction + at least one key byte) requires a live arm
    // (console-parity with `prog key`); a bare 2-byte seed request
    // stays arm-free, matching console `prog seed`. Deliberately NOT
    // done here: moving 0x10/0x27 into the full destructive set
    // (configured+armed+power) — that needs a separate decision
    // (Tier B remainder: should session entry itself require arm?).
    if (!configured) {
        dbg::println(F("[prog] mmTx refused: not configured"));
        return mm::ST_ERR;
    }
    if (svcLen >= 1 && svc[0] == 0x27 && svcLen >= 3) {
        if (!armed || (uint32_t)(millis() - armedAt) >= ARM_MS) {
            armed = false;
            dbg::println(F("[prog] mmTx refused: sendKey not armed"));
            return mm::ST_ERR;
        }
    }
    if (svcLen >= 1) {
        switch (svc[0]) {
            case 0x11: case 0x14: case 0x28: case 0x2E:
            case 0x2F: case 0x31: case 0x34: case 0x36:
            case 0x37: case 0x85: case 0x86:
                // Tier B B3 review (N3): the residual services that
                // change ECU state (0x14 clear DTCs, 0x28 comm
                // control, 0x85/0x86 DTC setting/event, 0x2F
                // actuator control) previously fell through the
                // default branch unarmed. They now require the same
                // configured + armed + power interlock. Read-only /
                // session services (0x10, 0x19, 0x22, 0x27, 0x3E)
                // stay in the default branch.
                // Tier B B3: the `configured` interlock (explicit
                // bus/baud/tx/rx via mmCfg) now applies to the mm raw
                // path too, matching mmDownload's interlock set
                // (active + configured + armed + power). A web client
                // that arms + attests power without ever setting
                // addressing can no longer reach the default 7E0/7E8
                // through this path.
                if (!configured) {
                    dbg::println(F("[prog] mmTx refused: not configured"));
                    return mm::ST_ERR;
                }
                // F3 (2026-10-08): destructive services require a live arm
                // AND power attestation. mmArm() latches powerOk only when
                // powerOkIn is true, so arming without attestation leaves
                // powerOk=false and these services are refused here.
                if (!armed || !powerOk ||
                    (uint32_t)(millis() - armedAt) >= ARM_MS) {
                    armed = false; powerOk = false;
                    return mm::ST_ERR;  // not armed/attested: refuse
                }
                break;
            default: break;
        }
    }
    // vA31.0 (M16): the gating above is now the M2-side rule — every
    // service needs configured, 0x27 sendKey needs a live arm, and the
    // destructive set needs configured+armed+power. The web wizard
    // confirms per step on top of this; it does not replace it.
    uint8_t r[64]; uint8_t rl = 0;
    if (!busAcquire()) return mm::ST_ERR;
    isotp::Endpoint ep = endpoint();
    if (!isotp::request(ep, svc, svcLen, r, sizeof(r), rl, 1000))
        return mm::ST_OK;  // transport done; nResp=0 reports "no data"
    *nResp = 1;
    uint8_t n = (rl <= 64) ? rl : 64;
    for (uint8_t i = 0; i < n; i++) resp[i] = r[i];
    *respLen = n;
    // Session tracking mirrors uds::transact.
    if (svcLen >= 2 && svc[0] == 0x10 && rl >= 1 && r[0] == 0x50) {
        session = svc[1];
        if (session != 0x01) { state = ST_SESSION; tpOn = true; lastTp = 0; }
    }
    return mm::ST_OK;
}

uint8_t mmData(uint16_t seq, uint8_t flags, const uint8_t* data, uint8_t len,
               uint16_t crc, uint16_t& ackSeq)
{
    if (!active) return mm::ST_ERR;
    if (len > PROG_CHUNK_MAX) return mm::ST_BAD_ARG;
    return feedChunk(seq, flags, data, len, crc, ackSeq);
}

uint8_t mmDone(uint32_t fileCrc32, uint32_t& txCrc, uint8_t& match)
{
    txCrc = dl.txCrc32 ^ 0xFFFFFFFFUL;
    match = 0;
    if (!active) return mm::ST_ERR;
    if (!armed || (uint32_t)(millis() - armedAt) >= ARM_MS) {
        armed = false;
        return mm::ST_ERR;  // finalize is destructive: needs arm
    }
    if (state != ST_STREAM_DONE) return mm::ST_ERR;
    if (txCrc != fileCrc32) {
        abortTransfer("end-to-end CRC32 MISMATCH — image rejected, NOT finalized", false);
        return mm::ST_ERR;
    }
    const uint8_t req[1] = { 0x37 };
    uint8_t r[16]; uint8_t rl = 0;
    if (!txService(req, 1, r, sizeof(r), rl)) {
        abortTransfer("0x37 RequestTransferExit failed", false);
        return mm::ST_ERR;
    }
    // vA28.0 (M20, DEVIATION — see report): mmDone is the second
    // producer of ST_DONE, and doVerify() in ST_DONE reads the
    // snapshot, not the live accumulator. Without this line a
    // verify after an mm finalize would read the begin()-reset
    // snapshot (0) and report MISMATCH on a good flash — a
    // regression of a path the sketch states must stay unchanged.
    // This snapshots the already-computed txCrc; it changes no
    // mmDone control flow, return, or bus traffic.
    doneTxCrc = txCrc;
    state = ST_DONE;
    armed = false; tpOn = false;
    match = 1;
    return mm::ST_OK;
}

uint8_t mmDownload(uint32_t addr, uint32_t len, uint8_t alfid)
{
    if (!active) return mm::ST_ERR;
    if (!configured) return mm::ST_ERR;
    if (!armed || (uint32_t)(millis() - armedAt) >= ARM_MS) {
        armed = false;
        return mm::ST_ERR;
    }
    if (!powerOk) return mm::ST_ERR;
    if (len == 0) return mm::ST_BAD_ARG;
    return doDownload(addr, len, alfid) ? mm::ST_OK : mm::ST_ERR;
}

uint8_t mmVerify(uint32_t addr, uint32_t len, uint8_t alfid,
                 uint8_t& match, uint32_t& rxCrc)
{
    match = 0; rxCrc = 0;
    if (!active) return mm::ST_ERR;
    if (!configured) return mm::ST_ERR;
    if (len == 0) return mm::ST_BAD_ARG;
    return doVerify(addr, len, alfid, &rxCrc, &match) ? mm::ST_OK : mm::ST_ERR;
}

void mmAbort()
{
    if (!active) return;
    abortTransfer("mm-channel abort", true);
}

uint8_t mmArm(uint8_t powerOkIn, uint8_t& armedOut)
{
    armedOut = 0;
    if (!active) return mm::ST_ERR;
    if (powerOkIn) powerOk = true;
    armed = true; armedAt = millis();
    armedOut = 1;
    return mm::ST_OK;
}

void mmStatus(uint8_t* out)
{
    out[0] = state;
    out[1] = session;
    out[2] = busSel;
    out[3] = (uint8_t)(baud & 0xFF); out[4] = (uint8_t)((baud >> 8) & 0xFF);
    out[5] = (uint8_t)((baud >> 16) & 0xFF); out[6] = (uint8_t)((baud >> 24) & 0xFF);
    out[7] = (uint8_t)(txId & 0xFF); out[8] = (uint8_t)((txId >> 8) & 0xFF);
    out[9] = (uint8_t)((txId >> 16) & 0xFF); out[10] = (uint8_t)((txId >> 24) & 0xFF);
    out[11] = (uint8_t)(rxId & 0xFF); out[12] = (uint8_t)((rxId >> 8) & 0xFF);
    out[13] = (uint8_t)((rxId >> 16) & 0xFF); out[14] = (uint8_t)((rxId >> 24) & 0xFF);
    out[15] = configured ? 1 : 0;
    out[16] = powerOk ? 1 : 0;
    out[17] = (armed && (uint32_t)(millis() - armedAt) < ARM_MS) ? 1 : 0;
    out[18] = (uint8_t)(dl.bytesRx & 0xFF); out[19] = (uint8_t)((dl.bytesRx >> 8) & 0xFF);
    out[20] = (uint8_t)((dl.bytesRx >> 16) & 0xFF); out[21] = (uint8_t)((dl.bytesRx >> 24) & 0xFF);
    out[22] = (uint8_t)(dl.chunksRx & 0xFF); out[23] = (uint8_t)((dl.chunksRx >> 8) & 0xFF);
    uint32_t tc = dl.txCrc32 ^ 0xFFFFFFFFUL;
    out[24] = (uint8_t)(tc & 0xFF); out[25] = (uint8_t)((tc >> 8) & 0xFF);
    out[26] = (uint8_t)((tc >> 16) & 0xFF); out[27] = (uint8_t)((tc >> 24) & 0xFF);
    out[28] = mitmSuspended;
}

} // namespace prog
