// M2 multi-mode firmware — SWCAN hardened driver implementation (Phase 8).
// See swcan.h for the hardware truth, resource claims, and the INFERRED banner.

#include "swcan.h"
#include "busfilter.h"  // Phase 6: unified filter model on the RX path
#include "busstat.h"    // Phase 6: per-bus stats (SWCAN = bus 4)
#include "debug.h"
#include "sdlog.h"      // vA8.0 (SD Phase 3): CRTD tap on the SWCAN funnel
#include <MCP2515_sw_can.h>
#ifndef SIM_M2
#include <MCP2515_defs.h>  // register addresses + MODE_* constants (vendored lib).
                           // Guarded: no shim provides this on the host sim,
                           // and every use below is already in non-SIM branches
                           // (reviewer M4).
#endif

namespace swcan {

namespace {

// The vendored Macchina object. Constructed once; the MCP2515 constructor
// does pinMode(CS, OUTPUT) + pinMode(INT, INPUT) (VERIFIED MCP2515.cpp),
// which satisfies the pack rule for SWC_INT (pin 67 = INPUT + PIO IRQ).
SWcan hw(SPI0_CS3, SWC_INT);

bool isAcquired = false;
Mode curMode = Mode::SLEEP;
uint32_t curSpeed = 33333;
bool wantListenOnly = false;
// vA23.0 F3: MCP2515 controller mode last programmed by this driver
// (false = NORMAL, true = LISTEN). Init() leaves the controller in
// NORMAL, so this is reset to false after every Init (acquire,
// recover) and on release (controller asleep). applyListenOnly()
// consults it so a re-assert of the mode already in force skips the
// vendored Mode() call entirely — no 10 ms detach window for no
// effect (the ELM monitor used to pay one on every entry and exit).
bool curListenOnlyApplied = false;

// Tier A N18: poll() health-failure counter, moved to file scope from a
// function-static so acquire()/release() can reset it. A session must
// not inherit pre-release bad reads (2 pre-release bad reads used to
// make the next session's recover trigger faster).
uint8_t pollBadReads = 0;

#ifndef SIM_M2
// Tier A M23/M24/M25: SWCAN TX accounting, bypassing the vendored
// MCP2515::sendFrame() return value (which is undefined behaviour —
// the vendored function falls off the end with no return, and its
// EnqueueTX software queue can never accept a frame, audit M23/M24).
// Status() is public in the vendored header and its TXREQ bits are the
// same free-buffer signal EnqueueTX itself uses:
//   Status bit 0x04 = TXB0 TXREQ, 0x10 = TXB1 TXREQ, 0x40 = TXB2 TXREQ
//   (a set bit means that buffer is busy transmitting).
constexpr uint8_t TXREQ_MASK = 0x54;
// Bounded swcan-side TX queue (M24). Frames land here only when the
// direct HW attempt did not load a buffer (all 3 busy, or the
// refused-with-free-slot case in M25). Drained from poll() when
// Status() shows a free buffer. Never drained in listen-only mode.
constexpr uint8_t TXQ_LEN = 8;
CAN_FRAME txQueue[TXQ_LEN];
uint8_t txqHead = 0, txqTail = 0, txqCount = 0;
// Tier A M25 detector. The vendored `running` flag is PRIVATE, so
// swcan cannot read it — but a refused direct attempt WITH a free HW
// slot is its public observable: EnqueueTX refuses despite a free slot
// only when running==0 (set by intHandler on ERRIF/MERRF) or on SPI
// failure. sendFrame() sets this flag; poll() recovers on it.
bool txRefusedWithFreeSlot = false;

uint8_t freeTxBuffer(uint8_t status)
{
    if ((status & 0x04) == 0) return TXB0;
    if ((status & 0x10) == 0) return TXB1;
    if ((status & 0x40) == 0) return TXB2;
    return 0;  // no free buffer
}

uint8_t txreqBit(uint8_t buffer)
{
    if (buffer == TXB0) return 0x04;
    if (buffer == TXB1) return 0x10;
    if (buffer == TXB2) return 0x40;
    return 0;
}

void txqDropAllCounted()
{
    while (txqCount > 0) {
        txqHead = (uint8_t)((txqHead + 1) % TXQ_LEN);
        txqCount--;
        busstat::noteTxFail(busstat::Bus::SWCAN);
    }
}
#endif  // SIM_M2
#ifdef SIM_M2
bool simFailNext = false;  // one-shot acquire refusal (test hook, see swcan.h)
bool simReleaseNext = false;  // one-shot mid-session release (R3 hook, see swcan.h)
#endif

// EFLG bits (MCP2515 datasheet §REGISTER 9-1; behavior INFERRED here).
constexpr uint8_t EFLG_TXBO  = 0x80;  // bus-off
constexpr uint8_t EFLG_TXEP  = 0x40;  // TX error-passive
constexpr uint8_t EFLG_RXEP  = 0x20;  // RX error-passive
constexpr uint8_t EFLG_TXWAR = 0x10;
constexpr uint8_t EFLG_RXWAR = 0x08;
constexpr uint8_t EFLG_EWARN = 0x04;
constexpr uint8_t EFLG_RX1OVR = 0x02;
constexpr uint8_t EFLG_RX0OVR = 0x01;

// CANCTRL bits (MCP2515 datasheet §REGISTER 9-3). ABAT aborts all pending
// TX buffers — the vendored macchina/MCP2515@0.3.1 exposes no Abort API,
// so W-5 sets the bit directly (CANCTRL address via MCP2515_defs.h).
constexpr uint8_t CANCTRL_ABAT = 0x10;

// TH8056 mode pins (pack VERIFIED): M0 = pin 64, M1 = pin 65.
//   sleep      = M0 LOW,  M1 LOW
//   high-speed = M0 HIGH, M1 LOW
//   HV wake-up = M0 LOW,  M1 HIGH
//   normal     = M0 HIGH, M1 HIGH
void driveModePins(Mode m)
{
    pinMode(SWC_M0, OUTPUT);
    pinMode(SWC_M1, OUTPUT);
    switch (m) {
        case Mode::SLEEP:     digitalWrite(SWC_M0, LOW);  digitalWrite(SWC_M1, LOW);  break;
        case Mode::HIGHSPEED: digitalWrite(SWC_M0, HIGH); digitalWrite(SWC_M1, LOW);  break;
        case Mode::HV_WAKEUP: digitalWrite(SWC_M0, LOW);  digitalWrite(SWC_M1, HIGH); break;
        case Mode::NORMAL:    digitalWrite(SWC_M0, HIGH); digitalWrite(SWC_M1, HIGH); break;
    }
}

// Datasheet settling waits (TH8056 §2.5 AC table, pack VERIFIED):
//   Sleep -> Normal <= 50 ms; Normal <-> High-speed/HVWU <= 30 ms;
//   Standby -> Sleep 100-500 ms.
// The ->SLEEP wait uses the VERIFIED Standby->Sleep minimum (100 ms):
// the closest pack value for our direct Normal->Sleep transition (the
// exact mapping is INFERRED — the 4-mode table has no separate standby).
// Safe direction: never shorter than the VERIFIED minimum.
void settleFor(Mode from, Mode to)
{
    if (from == to) return;
    if (from == Mode::SLEEP) delay(50);       // Sleep -> Normal <= 50 ms
    else if (to == Mode::SLEEP) delay(100);   // Standby -> Sleep 100-500 ms (VERIFIED min)
    else delay(30);                            // Normal <-> High-speed/HVWU <= 30 ms
}

void isrTrampoline() { hw.intHandler(); }

#ifndef SIM_M2
// vA23.0 F3: drain pending MCP2515 RX buffers while the ISR is
// detached. hw.intHandler() reads CANINTF and moves both RX buffers
// into the software queue, which de-asserts INT. Calling it while
// detached is safe: no ISR can preempt it (it IS the ISR body), and
// no other ISR in the firmware performs SPI. This is what closes the
// missed-edge stall: a FALLING edge that arrives while the interrupt
// is detached may never refire intHandler after reattach, leaving
// INT low with full buffers and getFrame() permanently deaf. Draining
// before reattach clears that state, so later frames produce fresh
// falling edges. Residual (INFERRED, bench-owed): a frame arriving in
// the final few-instruction attach window can still be missed; the
// second drain below bounds that window to microseconds, it does not
// eliminate it, and sim cannot test any of this (no PIO, no INT line).
void drainIfIntLow()
{
    if (digitalRead(SWC_INT) == LOW) hw.intHandler();
}

// Reattach after a delay-carrying call whose caller detached the ISR:
// drain first, attach, and if INT is still low (a frame arrived in
// the attach window), detach/drain/attach once more.
void reattachSwcInt()
{
    drainIfIntLow();
    attachInterrupt(SWC_INT, isrTrampoline, FALLING);
    if (digitalRead(SWC_INT) == LOW) {
        detachInterrupt(SWC_INT);
        drainIfIntLow();
        attachInterrupt(SWC_INT, isrTrampoline, FALLING);
    }
}
#endif

// SPI ARBITER (Phase 8, reviewer M2): the vendored MCP2515 lib performs
// multi-transfer SPI sequences with NO interrupt guards, and the PIOC16 ISR
// runs hw.intHandler() — which itself does SPI (Read CANINTF, Write,
// ReadBuffer...). If the ISR preempts a main-loop transaction mid-sequence,
// bytes interleave: corrupted EFLG/TEC reads (phantom bus-off, spurious
// recover()), or worse, a corrupted TX buffer loaded onto the vehicle bus.
// The arbiter that RESOURCE_OWNERSHIP.md Phase-1 checklist item 4
// requires is therefore TWO rules, not one (vA23.0 E0 — see below):
//   (a) Delay-free SPI calls (Read/Write/Status/frame queue ops) may be
//       wrapped in noInterrupts()/interrupts().
//   (b) Delay-carrying vendored calls (anything that reaches
//       MCP2515::Mode(), i.e. Init(), setListenOnlyMode(), SetRXFilter(),
//       SetRXMask(), Mode() itself) must NEVER be wrapped in
//       noInterrupts(). Mode() calls delay(10), and on SAM3X delay()
//       advances only in SysTick_Handler (framework-arduino-sam
//       wiring.c: delay() loops on GetTickCount(), which
//       SysTick_Handler increments) — while noInterrupts() is
//       __disable_irq(), which blocks that handler, so delay() never
//       returns and interrupts() is never reached: a frozen loop.
//       That was the 2026-10-25 Gateway-enter hang (last log
//       "[swcan] acquire @ 33333", loop dead until power cycle):
//       acquire() held noInterrupts() across Init(), and Init()
//       -> _init() -> Mode(MODE_NORMAL) -> delay(10) froze.
//       For delay-carrying calls the guard is detachInterrupt(SWC_INT)
//       instead: it stops intHandler() from preempting SPI while
//       SysTick keeps running, so delay() advances. Where the ISR is
//       not attached yet (acquire(), recover() after its detach) no
//       guard is needed at all — no intHandler() can fire.
// The ISR side needs no guard: it already runs with interrupts
// disabled, and no other ISR in the firmware performs SPI.
// vA23.0 F3 (detach windows): detachInterrupt is NOT a drop-in for
// noInterrupts for edge-triggered delivery. A ~10 ms Mode() delay
// spans about three 33.33 kbps frames against two MCP2515 RX buffers,
// and a FALLING edge arriving while detached may never refire the
// ISR, leaving INT low with full buffers (getFrame() deaf until
// release/re-acquire). Two mitigations, both in this file: (1) never
// pay the window when nothing changes — applyListenOnly() skips the
// Mode() call when the controller is already in the desired mode
// (tracked in curListenOnlyApplied), which removes the redundant
// monitor entry/exit windows; (2) after every delay-carrying call,
// drain pending buffers while still detached, then reattach, and
// drain once more if INT is still low (reattachSwcInt()). The
// remaining risk — a frame arriving in the final few-instruction
// attach window — is INFERRED and bench-owed: sim has no PIO/INT
// line and cannot prove frame delivery across a monitor start/stop
// on a busy SWCAN bus.
// NOTE: the pre-vA23.0 comment claiming "delay() inside guarded
// sections is safe on SAM3X" was wrong for delay() (micros() reads
// the free-running SysTick counter, but delay() uses the
// interrupt-incremented tick count) and is corrected here.

#ifndef SIM_M2
// Health check: CANSTAT should read a sane mode value, never 0xFF
// (0xFF = MISO pulled high = SPI dead / chip absent).
// PRECONDITION: the caller must ensure the SWC_INT ISR cannot preempt
// this read (ISR not attached yet, or detached by the caller) — it is
// a delay-free register read, so noInterrupts() is also safe, but
// this helper must NOT guard itself when called from a delay-carrying
// sequence (see the arbiter note above).
bool healthOk()
{
    uint8_t cs = hw.Read(CANSTAT);
    return cs != 0xFF;
}
#endif

void applyListenOnly()
{
#ifndef SIM_M2
    // vA23.0 E0: delay-safe guard (see arbiter note). setListenOnlyMode()
    // calls Mode(), which delay()s 10 ms — a noInterrupts() guard here
    // deadlocked exactly like acquire() did. Detach the ISR instead;
    // reattach only if it was attached (isAcquired true). In acquire()
    // isAcquired is still false, so nothing is detached or reattached
    // and acquire() attaches the ISR itself below. In recover()
    // isAcquired is true but the ISR was already detached by recover(),
    // so the detach is a no-op and the reattach is harmless (recover()
    // attaches the same trampoline again afterwards).
    // vA23.0 F3: skip the Mode() call entirely when the controller is
    // already in the desired mode (curListenOnlyApplied). The ELM
    // monitor re-asserted listen-only on every entry and exit even
    // though busActivate already set it, paying a ~10 ms detach window
    // (about three 33.33 kbps frames against two RX buffers) per
    // session edge for no effect. Skipping also means no detach at
    // all on that path, so no reattach is needed either.
    bool wasAcquired = isAcquired;
    if (curListenOnlyApplied != wantListenOnly) {
        if (wasAcquired) detachInterrupt(SWC_INT);
        hw.setListenOnlyMode(wantListenOnly);
        // vA23.0 R4: do NOT trust setListenOnlyMode() blindly — it
        // returns void and discards vendored Mode()'s result, so a
        // transient LISTEN-transition failure used to be latched as
        // applied and the F3 skip then removed the retry, leaving a
        // whole monitor session ACKing. Verify via a CANSTAT OPMOD
        // readback instead: OPMOD is CANSTAT bits 7:5 (vendored
        // MCP2515_defs.h: MODE_LISTEN 0x60, MODE_NORMAL 0x00, mask
        // 0xE0 — the same mapping Mode() itself checks, except Mode()
        // compares (data & mode)==mode, which is vacuous for
        // NORMAL 0x00; the masked compare here is meaningful for
        // both directions). The read is delay-free and runs while
        // the ISR is detached (or not yet attached in acquire()),
        // so it cannot deadlock. On mismatch the tracker stays at
        // its old value, so the next applyListenOnly() call retries
        // the transition instead of latching a lie; a dead chip
        // (CANSTAT 0xFF) mismatches both modes and retries per call,
        // which is bounded (one Mode() attempt per caller call, never
        // a loop here).
        uint8_t cs = hw.Read(CANSTAT);
        uint8_t wantMode = wantListenOnly ? MODE_LISTEN : MODE_NORMAL;
        if ((cs & 0xE0) == wantMode) {
            curListenOnlyApplied = wantListenOnly;
        } else {
            dbg::print(F("[swcan] listen-only readback MISMATCH: CANSTAT=0x"));
            dbg::print((uint32_t)cs, HEX);
            dbg::print(F(" want="));
            dbg::println(wantListenOnly ? F("LISTEN") : F("NORMAL"));
        }
        if (wasAcquired) reattachSwcInt();
    }
#else
    (void)0;  // no listen-only on the host shim (INFERRED stand-in)
#endif
    dbg::print(F("[swcan] listen-only "));
    dbg::println(wantListenOnly ? F("ON") : F("off"));
}

} // namespace

bool acquire(uint32_t speed)
{
    if (isAcquired) return false;
    // vA23.0 F4: speed 0 is NOT a speed and never means auto-baud
    // here. The vendored Init(0) loops candidates 5..995 kbps with a
    // 500 ms dwell each (up to ~100 s of blocked loop) — a hang in
    // all but name. No legitimate caller passes 0 as a sentinel
    // (M2RET replaces 0 with 33333 before acquiring; Gateway mmCfg
    // and the web UI whitelist speeds; mode-manager speeds are
    // whitelisted too), so reject promptly with false.
    if (speed == 0) {
        dbg::println(F("[swcan] acquire refused: speed 0 (no auto-baud)"));
        return false;
    }
    // Tier A N18/M24: a new session starts with a clean health counter
    // and an empty TX queue (release() already counted any pending
    // frames as failed, so this reset drops nothing silently).
    pollBadReads = 0;
#ifndef SIM_M2
    txqHead = txqTail = txqCount = 0;
    txRefusedWithFreeSlot = false;
#endif
    dbg::print(F("[swcan] acquire @ "));
    dbg::println(speed);
#ifndef SIM_M2
    // MCP2515 init (16 MHz crystal, VERIFIED M2RET.ino:139 via setupSW).
    // Init() returns the baud on success, 0 on failure.
    // vA23.0 E0: deliberately UNGUARDED (see arbiter note). The SWC_INT
    // ISR is not attached yet at this point — attachInterrupt() happens
    // below, after a successful init — so no intHandler() can preempt
    // this Init, and a noInterrupts() guard would deadlock in
    // Mode()'s delay(10) (the 2026-10-25 Gateway-enter hang). Init()
    // itself contains no unbounded wait: _init() is a fixed register
    // sequence plus one bounded Mode() delay, so a failed chip returns
    // 0 / 0xFF here promptly and acquire() returns false — it never
    // hangs the loop. Callers (ELM busActivate, Gateway begin) turn
    // that false into NO DATA / a warning, not a dead mode.
    // (The "no unbounded wait" claim holds for speed > 0 only;
    // speed 0 is rejected above, before Init can auto-baud.)
    int initRes = hw.Init(speed, 16);
    bool healthy = (initRes != 0) && healthOk();
    if (!healthy) {
        dbg::println(F("[swcan] MCP2515 init/health FAILED"));
        return false;
    }
#else
    if (simFailNext) {
        // SIM test hook: refuse exactly once, then clear, so a test
        // can prove the failure path (NO DATA, no hang) without a
        // hardware fault. The shim's setupSW() never fails on its own.
        simFailNext = false;
        dbg::println(F("[swcan] SIM failnext: acquire refused"));
        return false;
    }
    // vA23.0 F8: clear the shim queue on acquire, matching hardware
    // Init() resetting the MCP2515 RX buffers. Pre-acquire injections
    // no longer falsely survive into the first monitor drain.
    hw.clearQueue();
    hw.setupSW(speed);  // shim records the speed (INFERRED stand-in)
#endif
    curSpeed = speed;
    // Listen-only BEFORE the transceiver wakes: the MCP2515 leaves Init()
    // in MODE_NORMAL, so applying it here — while the TH8056 is still
    // asleep — is the only way the controller never sees the live bus in
    // normal mode. Same ordering as recover() below. No-op for
    // non-passive callers (wantListenOnly=false -> MODE_NORMAL, already).
    // vA23.0 F3: Init() just left the controller in NORMAL, so reset
    // the applied-mode tracker before applying — a stale true from a
    // previous session must not make this acquire skip the LISTEN call.
    curListenOnlyApplied = false;
    applyListenOnly();
    // TH8056 to NORMAL with the Sleep->Normal settle. driveModePins is
    // GPIO-only, so this is safe even if the SPI init above were skipped.
    driveModePins(Mode::NORMAL);
    settleFor(Mode::SLEEP, Mode::NORMAL);
    curMode = Mode::NORMAL;
    // vA23.0 R2: drain BEFORE the first attach. The TH8056 has been
    // NORMAL for the whole 50 ms settle above, so a frame may
    // already be sitting in an MCP2515 RX buffer with INT low; a
    // plain attach would then wait forever for a falling edge that
    // already happened. drainIfIntLow() is safe here (ISR not yet
    // attached) and does NOT discard frames: intHandler() moves
    // them into the vendored 8-frame software ring (EnqueueRX via
    // handleFrameDispatch), which GetRXFrame() reads — and
    // swcan::getFrame() reads that same ring once isAcquired is
    // set below. (Ring caveat, pre-existing: beyond 8 pending
    // frames the vendored ring overwrites the oldest.) SIM guard:
    // drainIfIntLow() exists only on hardware (no PIO/INT in sim).
#ifndef SIM_M2
    drainIfIntLow();
#endif
    attachInterrupt(SWC_INT, isrTrampoline, FALLING);
    isAcquired = true;
    busstat::setPresent(busstat::Bus::SWCAN, true);
    dbg::println(F("[swcan] acquired, TH8056 NORMAL"));
    return true;
}

void release()
{
    // INT first (ownership rule: IRQ before transceiver), then sleep.
    detachInterrupt(SWC_INT);
#ifndef SIM_M2
    // Card quiesce rule: sleep the MCP2515 — not just the TH8056 — when the
    // controller was initialized. ABAT first so no queued TX buffer can
    // fire on a later wake (same pattern as W-5).
    // vA23.0 E0: deliberately UNGUARDED (see arbiter note). The ISR was
    // already detached at the top of release(), so no intHandler() can
    // preempt this sequence — and a noInterrupts() guard would deadlock
    // in Mode(MODE_SLEEP)'s delay(10). Skipped when never acquired:
    // the GPIO fallback below covers it.
    if (isAcquired) {
        hw.Write(CANCTRL, (uint8_t)(hw.Read(CANCTRL) | CANCTRL_ABAT));
        hw.Mode(MODE_SLEEP);
    }
#endif
    Mode was = curMode;
    driveModePins(Mode::SLEEP);  // GPIO-only: safe even if never acquired
    // Reviewer M3: the sleep transition gets its settle wait too, so a
    // release->acquire cycle can't re-drive NORMAL mid-transition.
    settleFor(was, Mode::SLEEP);
    curMode = Mode::SLEEP;
    // vA23.0 F3: the controller is asleep now, so the applied-mode
    // tracker must not survive into the next acquire (whose Init
    // leaves the controller in NORMAL — see acquire()).
    curListenOnlyApplied = false;
    // Tier A N18/M24: release ends the session — reset the health
    // counter, and count any still-queued TX frames as failed rather
    // than letting them leak into a later session (the HW buffers are
    // aborted above, so queued frames can no longer transmit either).
#ifndef SIM_M2
    txqDropAllCounted();
#endif
    pollBadReads = 0;
    if (isAcquired) {
        isAcquired = false;
        dbg::println(F("[swcan] released, TH8056 SLEEP"));
    }
    busstat::setPresent(busstat::Bus::SWCAN, false);
}

bool acquired() { return isAcquired; }

#ifdef SIM_M2
void simInjectFrame(const CAN_FRAME& frame) { hw.injectFrame(frame); }
void simFailNextAcquire() { simFailNext = true; }
void simReleaseNextPoll() { simReleaseNext = true; }
#endif
Mode mode() { return curMode; }
uint32_t speed() { return curSpeed; }

bool setMode(Mode m)
{
    if (!isAcquired) return false;
    if (m == curMode) return true;
    // HV_WAKEUP is entered via waitWake() (it needs the wake poll); direct
    // setMode(HV_WAKEUP) is allowed but the caller owns wake detection.
    driveModePins(m);
    settleFor(curMode, m);
    dbg::print(F("[swcan] TH8056 mode -> "));
    dbg::println((uint32_t)m);
    curMode = m;
    return true;
}

bool reconfigure(uint32_t speed)
{
    // vA23.0 F4: speed 0 is rejected without touching the bus — it
    // must not stage a poisoned speed for a later acquire, and it
    // must not release a live bus for an auto-baud that can never
    // be what the caller asked for. Callers keep their old speed.
    if (speed == 0) {
        dbg::println(F("[swcan] reconfigure refused: speed 0 (no auto-baud)"));
        return false;
    }
    if (!isAcquired) { curSpeed = speed; return true; }  // staged for later
    // Reviewer M1: SavvyCAN re-sends SET_EXT_BUSES on every connect, usually
    // with the same speed — skip the release/acquire cycle when nothing
    // changed (the caller still applies listen-only separately).
    if (speed == curSpeed) return true;
    dbg::print(F("[swcan] reconfigure @ "));
    dbg::println(speed);
    release();
    return acquire(speed);
}

bool waitWake(uint32_t timeoutMs)
{
    if (!isAcquired) return false;
    driveModePins(Mode::HV_WAKEUP);
    settleFor(curMode, Mode::HV_WAKEUP);
    curMode = Mode::HV_WAKEUP;
    dbg::println(F("[swcan] HV wake-up armed, waiting for bus activity"));
    // The tWUF 10-70 us filter is in TH8056 hardware; we poll the INT pin
    // (the MCP2515 INT fires on wake in HVWU). INFERRED until a real wake.
    uint32_t t0 = millis();
    while ((uint32_t)(millis() - t0) < timeoutMs) {
        if (digitalRead(SWC_INT) == LOW) {
            dbg::println(F("[swcan] wake detected -> NORMAL"));
            setMode(Mode::NORMAL);
            return true;
        }
    }
    dbg::println(F("[swcan] wake wait timed out"));
    setMode(Mode::NORMAL);
    return false;
}

void setListenOnly(bool lo)
{
    wantListenOnly = lo;
    if (isAcquired) applyListenOnly();
}

bool listenOnly() { return wantListenOnly; }

bool sendFrame(CAN_FRAME& frame)
{
    if (!isAcquired) { busstat::noteTxFail(busstat::Bus::SWCAN); return false; }
#ifdef SIM_M2
    // Sim shim: sendFrame() returns a real bool (loopback queue), so
    // the hardware TXREQ dance below does not apply — the shim has no
    // Status()/LoadBuffer() API at all.
    noInterrupts();  // SPI ARBITER
    bool ok = hw.sendFrame(frame);
    interrupts();
    if (ok) busstat::noteTx(busstat::Bus::SWCAN, frame.length);
    else {
        busstat::noteTxFail(busstat::Bus::SWCAN);
        dbg::print(F("[swcan] TX refused, id="));
        dbg::println(frame.id, HEX);
    }
    // vA8.0 (SD Phase 3): CRTD tap on the SWCAN TX funnel (bus 3).
    // Ring push only — no SD I/O here.
    if (ok) sdlog::canTapNote(3, true, &frame, micros());
    return ok;
#else
    // Tier A M23: NEVER trust the vendored sendFrame() return value —
    // MCP2515::sendFrame() falls off the end with no return (UB), so
    // the old code counted garbage as TX success/failure. Do NOT
    // bracket the vendored call with Status() reads either (review
    // B1): EnqueueTX re-reads Status() internally, so a buffer that
    // completes on the wire during the call can be reloaded by that
    // same call, leaving the TXREQ mask unchanged — the frame was
    // loaded, but the proof shows "no transition", and the frame
    // would then be queued a second time (double-send). Instead,
    // load directly like drainTxQueue(): pick the first free buffer
    // ourselves, LoadBuffer + SendBuffer it, and check THAT buffer's
    // TXREQ bit. That check is sound: a free buffer cannot complete
    // on the wire, and the ISR loader is masked by noInterrupts().
    // Tier A M25: a listen-only session must never transmit — refuse
    // outright instead of letting the vendored path count a suppressed
    // load as success.
    if (wantListenOnly) {
        busstat::noteTxFail(busstat::Bus::SWCAN);
        dbg::println(F("[swcan] TX refused: listen-only session"));
        return false;
    }
    noInterrupts();  // SPI ARBITER
    uint8_t buf = freeTxBuffer(hw.Status());
    bool loaded = false;
    if (buf != 0) {
        hw.LoadBuffer(buf, &frame);
        hw.SendBuffer(buf);
        loaded = (hw.Status() & txreqBit(buf)) != 0;
    }
    interrupts();
    if (loaded) {
        busstat::noteTx(busstat::Bus::SWCAN, frame.length);
        // vA8.0 (SD Phase 3): CRTD tap on the SWCAN TX funnel (bus 3).
        // Ring push only — no SD I/O here.
        sdlog::canTapNote(3, true, &frame, micros());
        return true;
    }
    // Direct load did not happen. Distinguish the two cases:
    //  - all 3 HW buffers busy (buf == 0): normal burst backpressure
    //    — the frame goes to the bounded swcan queue (M24).
    //  - a free slot existed yet nothing loaded: the direct load
    //    refused for a reason other than "all busy" — in the vendored
    //    code that is running==0 (private; set by intHandler on
    //    ERRIF/MERRF) or SPI failure. Flag it for poll() (M25); the
    //    frame still goes to the queue below so a successful
    //    recover() can drain it, and a failed recover() releases
    //    (queue counted as failed).
    if (buf != 0 && !txRefusedWithFreeSlot) {
        dbg::println(F("[swcan] TX refused with free slot (ERRIF/MERRF or SPI fault) -> poll() will recover"));
        txRefusedWithFreeSlot = true;
    }
    // Tier A M24: bounded queue in place of the vendored dead queue.
    // Accepted-for-later: noteTx/CRTD are DEFERRED to the drain step
    // that actually loads the HW buffer, so busstat never counts a
    // merely-queued frame as sent. Only a full queue is a refusal.
    if (txqCount >= TXQ_LEN) {
        busstat::noteTxFail(busstat::Bus::SWCAN);
        dbg::print(F("[swcan] TX queue full, frame dropped, id="));
        dbg::println(frame.id, HEX);
        return false;
    }
    txQueue[txqTail] = frame;
    txqTail = (uint8_t)((txqTail + 1) % TXQ_LEN);
    txqCount++;
    return true;
#endif
}

#ifndef SIM_M2
// Tier A M24: drain the swcan TX queue into free HW buffers. Called
// from poll() (main loop only, never the ISR). One frame per free HW
// buffer, at most 3 per poll, so a burst never blocks the loop. A load
// is verified the same way as sendFrame() (that buffer's TXREQ bit
// set after RTS); a refused load pops the frame and counts it failed
// rather than head-of-line-blocking the queue forever. Never drains
// in a listen-only session. No double-send: a frame is popped only
// after its load attempt, and the vendored intHandler TX branches
// drain only the (empty) vendored ring, never this queue.
static void drainTxQueue()
{
    if (txqCount == 0 || wantListenOnly) return;
    for (uint8_t i = 0; i < 3 && txqCount > 0; i++) {
        CAN_FRAME f = txQueue[txqHead];
        noInterrupts();  // SPI ARBITER (delay-free SPI only)
        uint8_t buf = freeTxBuffer(hw.Status());
        bool loaded = false;
        if (buf != 0) {
            hw.LoadBuffer(buf, &f);
            hw.SendBuffer(buf);
            loaded = (hw.Status() & txreqBit(buf)) != 0;
        }
        interrupts();
        if (buf == 0) break;  // all HW buffers busy: retry next poll
        txqHead = (uint8_t)((txqHead + 1) % TXQ_LEN);
        txqCount--;
        if (loaded) {
            busstat::noteTx(busstat::Bus::SWCAN, f.length);
            sdlog::canTapNote(3, true, &f, micros());
        } else {
            busstat::noteTxFail(busstat::Bus::SWCAN);
            dbg::print(F("[swcan] TX queue drain refused, frame dropped, id="));
            dbg::println(f.id, HEX);
        }
    }
}
#endif  // SIM_M2

bool getFrame(CAN_FRAME& frame, uint32_t* tsUs, bool bypassFilter)
{
    if (!isAcquired) return false;
    noInterrupts();  // SPI ARBITER
    bool got = hw.GetRXFrame(frame);
    interrupts();
    if (!got) return false;
    uint32_t ts = micros();  // drain-time stamp (INFERRED precision)
    if (tsUs) *tsUs = ts;
    // Phase 6 pattern: the unified filter table gates RX when non-empty.
    // vA23.0 F7: the ELM/STN SWCAN monitor passes bypassFilter=true
    // (CAN-monitor parity — Can0.read() has no such gate, and the
    // monitor has its own ATCRA/ST filters). Tier A M12: the gateway
    // now also passes bypassFilter=true — its own mapping table is
    // its filter, and gating only the SWCAN leg of a bridge with a
    // mode-persistent table silently dropped one direction. M2RET and
    // the ISO-TP paths keep the gate (bypassFilter=false), so a stale
    // table entry from another mode can no longer make a Stage-1
    // Bolt field test show zero SWCAN frames with no indication.
    // Bypassing does NOT clear the table: other modes keep their
    // filters intact.
    if (!bypassFilter && busfilter::count() > 0) {
        if (!busfilter::accept(busfilter::Bus::SWCAN, busfilter::Proto::SWCAN,
                               busfilter::ADDR_ANY, frame.id,
                               busfilter::Dir::RX,
                               frame.data.bytes, frame.length)) {
            busstat::noteDropped(busstat::Bus::SWCAN);
            return false;
        }
    }
    busstat::noteRx(busstat::Bus::SWCAN, frame.length);
    // vA8.0 (SD Phase 3): CRTD tap on the SWCAN RX funnel (bus 3),
    // reusing the micros() stamp taken above. Placed after the
    // filter gate so filtered-out frames are not logged (the tap
    // sees what the mode sees). Ring push only — no SD I/O here.
    sdlog::canTapNote(3, false, &frame, ts);
    return true;
}

void poll()
{
    if (!isAcquired) return;
#ifdef SIM_M2
    // vA23.0 R3 test hook: a one-shot mid-session release through
    // the real release() path, standing in for a hardware
    // recover() failure (which the sim cannot produce — no
    // registers, no bus-off). The monitor's acquired() check
    // after this poll() is the real hardware path.
    if (simReleaseNext) {
        simReleaseNext = false;
        release();
    }
    return;  // no registers on the host sim
#else
    // Health: unreadable registers 3 polls in a row -> recover().
    // 0xFF on MISO = SPI dead / chip absent (INFERRED heuristic).
    // Tier A N18: badReads is now the file-scope pollBadReads (reset
    // by acquire()/release()), not a function-static that survived
    // across sessions.
    // SPI ARBITER: the register reads are one guarded sequence.
    // CANINTF is read too (delay-free): it is the M25 secondary
    // signal — the primary is sendFrame()'s txRefusedWithFreeSlot
    // flag, because intHandler normally consumes CANINTF (clearing
    // ERRIF/MERRF) before poll() can see it.
    noInterrupts();
    uint8_t eflg = hw.Read(EFLG);
    uint8_t tec = hw.Read(TEC);
    uint8_t canintf = hw.Read(CANINTF);
    interrupts();
    if (eflg == 0xFF && tec == 0xFF) {
        if (++pollBadReads >= 3) {
            pollBadReads = 0;
            dbg::println(F("[swcan] registers unreadable -> recover()"));
            recover();
        }
        return;
    }
    pollBadReads = 0;
    // Tier A M25: the vendored intHandler sets its private `running`
    // flag to 0 on ERRIF/MERRF and never recovers it — TX then dies
    // silently while RX continues. swcan cannot read `running`
    // (private), so recover on its public observables instead: a
    // CANINTF ERRIF/MERRF flag still visible here, or sendFrame()'s
    // refused-with-free-slot flag. The snapshot above (eflg/tec/
    // canintf) is stale after a Reset+Init, so return after recover
    // and let the next poll re-evaluate fresh state; a failed recover
    // releases the bus (safe state), and poll() then no-ops.
    if (txRefusedWithFreeSlot || (canintf & (ERRIF | MERRF)) != 0) {
        txRefusedWithFreeSlot = false;
        dbg::println(F("[swcan] TX error state (ERRIF/MERRF or refused-with-free-slot) -> recover()"));
        recover();
        return;
    }
    // Bus-off: EFLG.TXBO. The MCP2515 auto-recovers after 128x11 recessive
    // bits per its datasheet; we count it, log it, and re-request normal
    // mode to make sure we come back in the mode we expect.
    if (eflg & EFLG_TXBO) {
        busstat::noteBusOff(busstat::Bus::SWCAN);
        dbg::print(F("[swcan] BUS-OFF (TEC="));
        dbg::print((uint32_t)tec);
        dbg::println(F("), re-requesting NORMAL"));
        // vA23.0 E0: delay-safe guard (see arbiter note). Mode() delays
        // 10 ms, so noInterrupts() here would deadlock; detach the ISR
        // (it is attached during normal polling) and reattach after.
        // W-5: clear stale error flags and abort any queued TX *before*
        // re-requesting NORMAL — otherwise a bus-off caused by a flooding
        // txsched slot would resume transmitting the stale queue the
        // moment the controller recovers (128x11 recessive bits later).
        detachInterrupt(SWC_INT);
        hw.Write(EFLG, 0x00);
        hw.Write(CANCTRL, (uint8_t)(hw.Read(CANCTRL) | CANCTRL_ABAT));
        hw.Mode(MODE_NORMAL);
        // vA23.0 F2: Mode(NORMAL) above just undid listen-only. A
        // monitor session must stay listen-only (never ACK, never
        // transmit) for its whole life, so re-apply the desired mode
        // now, before reattaching. applyListenOnly() reattaches
        // with a drain only when it changed mode; when
        // wantListenOnly is false it skips entirely, so a plain
        // attach here used to be the sole reattach with no drain
        // (vA23.0 R1) — a frame arriving in the detach window could
        // leave INT low with full buffers and no new falling edge,
        // deafening Gateway/M2RET normal-mode sessions. Use
        // reattachSwcInt() for BOTH want cases: when the mode
        // changed it re-drains (harmless — INT should already be
        // high), and when it did not change it is the drain the
        // plain attach lacked. NOTE: poll() is a no-op in sim, so
        // sim cannot catch a regression here — this path is
        // hardware-only until a bench bus-off test exists.
        curListenOnlyApplied = false;
        applyListenOnly();
        reattachSwcInt();
    } else if (eflg & (EFLG_TXWAR | EFLG_RXWAR | EFLG_EWARN)) {
        dbg::print(F("[swcan] error-warning, EFLG="));
        dbg::println((uint32_t)eflg, HEX);
    }
    if (eflg & (EFLG_RX0OVR | EFLG_RX1OVR)) {
        busstat::noteRxOverflow(busstat::Bus::SWCAN);
        dbg::println(F("[swcan] MCP2515 RX buffer overrun"));
    }
    // Tier A M24: drain the bounded TX queue into any free HW buffer.
    // (No-op when the queue is empty or the session is listen-only.)
    drainTxQueue();
#endif
}

bool recover()
{
    dbg::println(F("[swcan] recover: Reset + re-init"));
#ifdef SIM_M2
    return true;  // nothing to recover on the host shim
#else
    detachInterrupt(SWC_INT);
    // SPI ARBITER: Reset() is delay-free, so its noInterrupts() guard
    // is safe. The Init() below is deliberately UNGUARDED (vA23.0 E0,
    // see arbiter note): the ISR is already detached, so nothing can
    // preempt it, and a guard would deadlock in Mode()'s delay(10).
    noInterrupts();
    hw.Reset();
    interrupts();
    delay(10);
    int initRes = hw.Init(curSpeed, 16);
    bool healthy = (initRes != 0) && healthOk();
    if (!healthy) {
        // vA23.0 F6: never leave a dead bus reported as acquired.
        // Before this fix recover() returned false with the ISR
        // detached, isAcquired still true, and the MCP2515 possibly
        // in NORMAL — and poll() ignored the return — so an ELM
        // monitor session went silently deaf while `swcan status`
        // still reported acquired=1. Release now: TH8056 to sleep,
        // MCP2515 to sleep (bounded, ignored result), presence
        // cleared. The console `swcan recover` command still prints
        // FAILED (it reports the return value), and a later acquire
        // can retry cleanly because isAcquired is false again.
        dbg::println(F("[swcan] recover FAILED -> releasing bus (safe state)"));
        release();
        return false;
    }
    // Init() leaves the controller in NORMAL; reset the applied-mode
    // tracker so applyListenOnly() below cannot skip a needed LISTEN
    // call on a stale true (same rule as acquire(), F3).
    curListenOnlyApplied = false;
    applyListenOnly();
    // Re-apply the TH8056 mode we were in (default NORMAL).
    Mode m = curMode;
    driveModePins(m);
    settleFor(Mode::SLEEP, m);
    // vA23.0 R2: same first-attach drain as acquire() — the bus
    // was live during the settle, so INT may already be low with
    // frames buffered. applyListenOnly() above may already have
    // drained+reattached when it changed mode, but a drain here
    // is still correct (INT high -> no-op) and covers the
    // no-change case. Drained frames queue in the vendored ring
    // for getFrame(), they are not discarded (see acquire()).
    drainIfIntLow();
    attachInterrupt(SWC_INT, isrTrampoline, FALLING);
    dbg::println(F("[swcan] recover OK"));
    return true;
#endif
}

void setHwFilter(uint8_t filter, uint32_t id, bool ext)
{
#ifndef SIM_M2
    // vA23.0 E0: delay-safe guard (see arbiter note). SetRXFilter()
    // calls Mode() twice (CONFIG then back), each delaying 10 ms — a
    // noInterrupts() guard here was the same latent deadlock as
    // acquire(). No caller sets HW filters yet; this fixes the trap
    // before one does.
    bool wasAcquired = isAcquired;
    if (wasAcquired) detachInterrupt(SWC_INT);
    hw.SetRXFilter(filter, id, ext);
    // vA23.0 F3: drain before reattach (see reattachSwcInt) — the
    // two Mode() calls inside SetRXFilter span ~20 ms. SetRXFilter
    // restores the previous controller mode (CANSTAT top bits), so
    // curListenOnlyApplied is unchanged by this call.
    if (wasAcquired) reattachSwcInt();
    dbg::print(F("[swcan] hw filter "));
    dbg::println((uint32_t)filter);
#else
    (void)filter; (void)id; (void)ext;
#endif
}

void setHwMask(uint8_t mask, uint32_t maskVal)
{
#ifndef SIM_M2
    // vA23.0 E0: same delay-safe guard as setHwFilter() — SetRXMask()
    // also calls Mode() twice.
    bool wasAcquired = isAcquired;
    if (wasAcquired) detachInterrupt(SWC_INT);
    hw.SetRXMask(mask, maskVal);
    // vA23.0 F3: drain before reattach, as in setHwFilter().
    if (wasAcquired) reattachSwcInt();
#else
    (void)mask; (void)maskVal;
#endif
}

void hsEnter()
{
    if (!isAcquired) return;
    setMode(Mode::HIGHSPEED);
}

void hsExit()
{
    if (!isAcquired) return;
    setMode(Mode::NORMAL);
}

} // namespace swcan
