// M2 multi-mode firmware — status LED implementation (vA2.0).
// See leds.h for the scheme.
//
// Heartbeat is a 1 Hz square wave. Activity LEDs light for one blip window
// whenever the bus's TX+RX frame total changes (sustained traffic looks
// solid on, which is the expected behavior for an activity LED). The
// fault LED lights on any new bus-off / error-warning transition and
// self-clears 2 s after the last transition, so it never goes stale.

#include "leds.h"
#include "busstat.h"

namespace leds {
namespace {

constexpr uint32_t HEARTBEAT_HALF_PERIOD_MS = 500; // 1 Hz, 50% duty
constexpr uint32_t ACTIVITY_BLIP_MS = 50;         // visible blip per frame burst
constexpr uint32_t FAULT_HOLD_MS = 2000;          // red stays on 2 s past last fault

// The three buses with activity LEDs, in PIN order.
const busstat::Bus kBuses[3] = {busstat::Bus::CAN_BUS0, busstat::Bus::CAN_BUS1,
                                busstat::Bus::SWCAN};
const uint8_t kActivityPins[3] = {PIN_CAN0, PIN_CAN1, PIN_SWCAN};

uint32_t lastHeartbeatToggle = 0;
bool heartbeatOn = false;

// Last-seen activity totals (txFrames + rxFrames) per bus.
uint32_t lastActivity[3] = {0, 0, 0};
uint32_t activityOnSince[3] = {0, 0, 0};

// Last-seen fault total (busOff + errWarn across the three CAN buses).
uint32_t lastFaults = 0;
uint32_t lastFaultAt = 0; // time of the most recent new fault transition

inline void setLed(uint8_t pin, bool on) {
    // Active-LOW: ON = LOW.
    digitalWrite(pin, on ? LOW : HIGH);
}

uint32_t activityTotal(busstat::Bus b) {
    const auto& s = busstat::get(b);
    return s.txFrames + s.rxFrames;
}

uint32_t faultTotal() {
    uint32_t total = 0;
    for (int i = 0; i < 3; ++i) {
        const auto& s = busstat::get(kBuses[i]);
        total += s.busOff + s.errWarn;
    }
    return total;
}

} // namespace

void begin() {
    const uint8_t pins[5] = {PIN_FAULT, PIN_CAN0, PIN_CAN1, PIN_SWCAN, PIN_HEARTBEAT};
    for (int i = 0; i < 5; ++i) {
        // Write HIGH (off) BEFORE pinMode(OUTPUT): the SAM3X output latch
        // defaults LOW, so pinMode-first would flash every LED for a
        // sub-microsecond blip at boot.
        digitalWrite(pins[i], HIGH);
        pinMode(pins[i], OUTPUT);
    }
    reseed();
    lastHeartbeatToggle = 0;
    heartbeatOn = false;
    lastFaultAt = 0;
}

void reseed() {
    // Seed the last-seen counters so boot (or a stats reset) doesn't
    // flash spurious blips. Does not touch the LED outputs or the fault
    // hold timer — a fault LED already lit finishes its 2 s hold.
    for (int i = 0; i < 3; ++i) lastActivity[i] = activityTotal(kBuses[i]);
    lastFaults = faultTotal();
}

void tick(uint32_t nowMs) {
    // Heartbeat: 1 Hz square wave.
    if (nowMs - lastHeartbeatToggle >= HEARTBEAT_HALF_PERIOD_MS) {
        lastHeartbeatToggle = nowMs;
        heartbeatOn = !heartbeatOn;
        setLed(PIN_HEARTBEAT, heartbeatOn);
    }

    // Activity: any counter change lights the bus LED for one blip window.
    for (int i = 0; i < 3; ++i) {
        uint32_t total = activityTotal(kBuses[i]);
        if (total != lastActivity[i]) {
            lastActivity[i] = total;
            activityOnSince[i] = nowMs;
            setLed(kActivityPins[i], true);
        } else if (nowMs - activityOnSince[i] >= ACTIVITY_BLIP_MS) {
            setLed(kActivityPins[i], false);
        }
    }

    // Fault: a new bus-off / error-warning transition lights red; it
    // self-clears 2 s after the last transition (no stale red).
    uint32_t faults = faultTotal();
    if (faults != lastFaults) {
        lastFaults = faults;
        lastFaultAt = nowMs;
        setLed(PIN_FAULT, true);
    } else if (nowMs - lastFaultAt >= FAULT_HOLD_MS) {
        setLed(PIN_FAULT, false);
    }
}

} // namespace leds
