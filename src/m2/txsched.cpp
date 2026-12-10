// M2 multi-mode firmware — generic TX scheduler (Phase 6).
// See txsched.h for the contract and ownership rules.

#include "txsched.h"
#include "busstat.h"
#include "capgate.h"
#include "debug.h"
#include <due_can.h>  // CANRaw globals; shim on the host sim

namespace txsched {

namespace {
Slot slots[MAX_SLOTS];

// Tier B (B5): TX suppression flag, set by the mode manager (PROG mode).
// poll() consults it; fire() never sees a suppressed slot.
bool suppressTx = false;

busstat::Bus toBus(uint8_t b)
{
    return (b == 1) ? busstat::Bus::CAN_BUS1 : busstat::Bus::CAN_BUS0;
}

void fire(Slot& sl, uint8_t idx)
{
    if (sl.txEn) {
        if (busstat::present(toBus(sl.bus))) {
            CANRaw* bus = (sl.bus == 1) ? &Can1 : &Can0;
            CAN_FRAME f;
            f.id = sl.id;
            f.extended = sl.ext ? 1 : 0;
            f.length = sl.len;
            f.rtr = 0;
            for (uint8_t i = 0; i < 8; i++)
                f.data.bytes[i] = (i < sl.len) ? sl.data[i] : 0x00;
            if (bus->sendFrame(f)) {
                busstat::noteTx(toBus(sl.bus), sl.len);
            } else {
                busstat::noteTxFail(toBus(sl.bus));
            }
        } else {
            // Owning mode doesn't hold the bus: skip the frame, count it.
            busstat::noteTxFail(toBus(sl.bus));
        }
    }
    sl.fires++;
    // No `dbg::enabled` guard (vA5.0): the SD mirror is independent of
    // the USB flag — USB gating lives inside dbg::print/println.
    dbg::print(F("[txsched] slot "));
    dbg::print((uint32_t)idx);
    dbg::print(F(" fired ("));
    dbg::print(sl.fires);
    dbg::println(F(")"));
    if (sl.onFire != nullptr) sl.onFire(idx);
    if (sl.remaining > 0) {
        sl.remaining--;
        if (sl.remaining == 0) { sl.active = false; return; }
    }
    if (sl.periodMs == 0) { sl.active = false; return; }  // one-shot
    sl.nextAt += sl.periodMs;
    // If the callback blocked past several periods, don't fire a burst to
    // catch up — resync to now (INFERRED policy: periodic means cadence,
    // not backlog).
    uint32_t now = millis();
    if ((int32_t)(now - sl.nextAt) > (int32_t)sl.periodMs) sl.nextAt = now + sl.periodMs;
}

} // namespace

uint8_t add(const Slot& s)
{
    // Enforce the identifier width at the shared scheduler boundary so
    // console, mm-channel, and future callers cannot queue malformed IDs.
    if (s.bus > 1 || s.len > 8 ||
        s.id > (s.ext ? 0x1FFFFFFFUL : 0x7FFUL)) return 0xFF;
    // Tier B (B5): a TX-enabled slot is a transmit authority — it may
    // only be created while the capgate holds ALLOW_TRANSMIT or above.
    // Callback-only slots (txEn=false) send nothing and are exempt, so
    // the OBD2 poll engine and K-line tester-present keep working in
    // read-only modes. The refusal is printed by require() itself.
    if (s.txEn &&
        !capgate::require(capgate::Grant::ALLOW_TRANSMIT, "txsched add"))
        return 0xFF;
    for (uint8_t i = 0; i < MAX_SLOTS; i++) {
        if (!slots[i].used) {
            slots[i] = s;
            slots[i].used = true;
            slots[i].active = true;
            slots[i].remaining = s.count;
            slots[i].fires = 0;
            slots[i].nextAt = millis() + s.offsetMs;
            return i;
        }
    }
    return 0xFF;
}

bool remove(uint8_t idx)
{
    if (idx >= MAX_SLOTS || !slots[idx].used) return false;
    slots[idx].used = false;
    slots[idx].active = false;
    return true;
}

void clear()
{
    for (uint8_t i = 0; i < MAX_SLOTS; i++) {
        slots[i].used = false;
        slots[i].active = false;
    }
}

bool start(uint8_t idx)
{
    if (idx >= MAX_SLOTS || !slots[idx].used) return false;
    // Tier B (B5): same gate as add() — restarting a suspended TX slot
    // in a new mode is a fresh transmit decision, not a continuation.
    // Callback-only slots are exempt (see add()).
    if (slots[idx].txEn &&
        !capgate::require(capgate::Grant::ALLOW_TRANSMIT, "txsched start"))
        return false;
    slots[idx].remaining = slots[idx].count;
    slots[idx].nextAt = millis() + slots[idx].offsetMs;
    slots[idx].active = true;
    return true;
}

bool stop(uint8_t idx)
{
    if (idx >= MAX_SLOTS || !slots[idx].used) return false;
    slots[idx].active = false;
    return true;
}

bool setPeriod(uint8_t idx, uint32_t periodMs)
{
    if (idx >= MAX_SLOTS || !slots[idx].used) return false;
    slots[idx].periodMs = periodMs;
    slots[idx].nextAt = millis() + slots[idx].offsetMs;
    return true;
}

void setSuppressTx(bool suppress)
{
    // Log transitions only: poll() runs every loop pass, and a line per
    // pass would flood the SD mirror while PROG is active.
    if (suppress != suppressTx) {
        suppressTx = suppress;
        if (suppress)
            dbg::println(F("[txsched] TX firing suppressed (PROG mode)"));
        else
            dbg::println(F("[txsched] TX firing resumed"));
    }
}

void poll()
{
    uint32_t now = millis();
    for (uint8_t i = 0; i < MAX_SLOTS; i++) {
        Slot& sl = slots[i];
        if (!sl.used || !sl.active) continue;
        // Tier B (B5): while suppressed, TX-enabled slots are skipped
        // entirely — not transmitted, not consumed (nextAt untouched, so
        // no catch-up burst when suppression lifts; fire()'s resync
        // already guards periodic slots that fall behind). Callback-only
        // slots still fire: suppression is about bus transmission, not
        // about timers.
        if (suppressTx && sl.txEn) continue;
        if ((int32_t)(now - sl.nextAt) >= 0) fire(sl, i);
    }
}

uint8_t count()
{
    uint8_t n = 0;
    for (uint8_t i = 0; i < MAX_SLOTS; i++) if (slots[i].used) n++;
    return n;
}

const Slot* get(uint8_t idx)
{
    if (idx >= MAX_SLOTS || !slots[idx].used) return nullptr;
    return &slots[idx];
}

} // namespace txsched
