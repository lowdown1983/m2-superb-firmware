#pragma once
// M2 multi-mode firmware — status LEDs (vA2.0, per Marcus 2026-10-14).
//
// Scheme (Marcus's choice, "heartbeat + activity + fault"):
//   DS6 green  (pin 18) — 1 Hz heartbeat: firmware alive.
//   DS3 yellow (pin 15) — CAN0 activity blip.
//   DS4 yellow (pin 16) — CAN1 activity blip.
//   DS5 yellow (pin 17) — SWCAN activity blip.
//   DS2 red    (pin 14) — fault: bus-off / error-warning.
// DS7 RGB is left free (its blue channel shares TC2_CH6 with J1850 RX).
//
// All five are active-LOW (cathode switched, S-PNG-LED). The module reads
// busstat counters only — no driver is touched, so every mode gets LEDs
// for free. Timing uses unsigned millis() subtraction (wraparound-safe).
//
// Evidence: VERIFIED = compiles. Pin assignments VERIFIED against the
// knowledge pack (S-VARH / S-VARCPP / S-DOCS / S-PNG-LED). Blink/hold
// timings INFERRED (no bench tuning); field verification = watch the LEDs.

#include <Arduino.h>
#include <stdint.h>

namespace leds {

// Arduino pin numbers (M2 variant: DS2..DS6).
constexpr uint8_t PIN_FAULT = 14;     // DS2 red
constexpr uint8_t PIN_CAN0 = 15;      // DS3 yellow
constexpr uint8_t PIN_CAN1 = 16;      // DS4 yellow
constexpr uint8_t PIN_SWCAN = 17;     // DS5 yellow
constexpr uint8_t PIN_HEARTBEAT = 18; // DS6 green

void begin();              // configure pins, all LEDs off
void tick(uint32_t nowMs); // call once per main loop
void reseed();             // re-sync last-seen counters (call after
                           // busstat::resetAll() so a stats reset doesn't
                           // flash the fault LED as a spurious transition)

} // namespace leds
