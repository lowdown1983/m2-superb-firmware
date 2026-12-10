#pragma once
// M2 multi-mode firmware — mode manager (Phase 1).
//
// Implements the acquire/release discipline from docs/RESOURCE_OWNERSHIP.md:
//   - entering a mode acquires its resources BEFORE enabling them;
//   - a mode switch ALWAYS quiesces the buses first (native CAN controllers
//     to init/off, SWCAN TH8056 to sleep, J1850 power rail off);
//   - exiting releases peripherals, IRQs, GPIO alternate functions, timers,
//     power controls and transports.
//
// Phase 1: only M2RET is implemented. Selecting any other mode prints a
// notice and the manager stays in the current mode.
//
// Phase 3: UDS + OBD2 implemented (mode_uds.h, mode_obd2.h). SuperB-initiated
// switching via the mm control channel (F1 7E, see mm_channel.h) — SET_MODE
// dispatches ONLY through requestMode() (safe-switch path).
//
// Mode selection inputs:
//   - physical Button1 (Arduino 22, active LOW): short press cycles to the
//     next IMPLEMENTED mode; long press (>1s) returns to M2RET.
//   - SerialUSB text console: "mode list", "mode <name>", "status", "help".
//   - mm channel (SuperB web GUI): SET_MODE / GET_STATUS / SET_CAN_BAUD /
//     SET_SWCAN_SPEED / SET_FEATURE.
//
// Evidence labels: VERIFIED = compiles / primary-source fact.
// INFERRED = hardware behavior not testable without a bench.

#include <Arduino.h>

namespace modes {

// VERIFIED (M2RET M2RET.h @ ad9d5af, enum GVRET_PROTOCOL; project scope
// agreed 2026-10-04): the ten implemented modes (was seven planned).
enum class Mode : uint8_t {
    M2RET = 0,
    ELM327,
    STN,
    UDS,
    MITM,
    OBD2,
    PROG,
    GATEWAY,  // Phase 10: CAN0 <-> SWCAN protocol translation
    SLCAN,    // Phase 12: Lawicel ASCII transport (CAN0, Bee UART)
    HARNESS,  // Phase 12: virtual ECU self-test (CAN0<->CAN1 loopback)
    COUNT
};

const char* modeName(Mode m);
bool modeFromName(const char* name, Mode& out);
// Which modes have an implementation behind them (Phase 5: all seven).
bool modeImplemented(Mode m);
// Phase 12: global accessor for modules that need staged settings
// (profiles). Set in ModeManager::begin(); null before that.
class ModeManager;
ModeManager* manager();

// vA11.0 (A3-1): vehicle supply voltage in mV, via the V_SENSE divider
// (12-bit ADC, 4.469 mV/LSB; INFERRED until per-unit calibration).
// Shared with the ELM ATRV handler; sim returns the 12600 mV test double.
void mmGetVoltageCb(uint16_t& mV);

class ModeManager {
public:
    void begin();          // sets up button GPIO, quiesces buses, enters M2RET
    void loop();           // pumps button, SerialUSB console, current mode loop
    bool requestMode(Mode target);  // safe switch; false if refused
    Mode current() const { return currentMode; }

    // mm control-channel ops (public for the C-style ops table; see
    // mm_channel.h). Applied-live vs staged is reported via `applied`.
    void mmGetStatus(uint8_t& mode, uint32_t& c0, uint32_t& c1,
                     uint32_t& sw, uint8_t& feat);
    uint8_t mmSetCanBaud(uint8_t bus, uint32_t baud, uint8_t& applied);
    uint8_t mmSetSwcanSpeed(uint32_t speed, uint8_t& applied);
    uint8_t mmSetFeature(uint8_t feat, uint8_t enable);

private:
    Mode currentMode = Mode::ELM327;  // 2026-10-08: ELM327 is the default boot
                                     // mode (was M2RET); auto-detects protocol
    Mode pendingMode = Mode::ELM327;  // vA19.0 (F1): deferred-switch target
    bool hasPending = false;          // vA19.0 (F1): pending switch queued
    bool inModeLoop = false;          // vA19.0 (F1): inside mode dispatch
    // Tier B (B4): pending mm auto-detect, same boundary rule as a
    // deferred switch. An mm autodet requested from inside a mode loop
    // must not quiesce/reacquire synchronously (that is the M19
    // quiesce-break); it is queued here and loop() runs it between
    // passes, after any pending switch. ST_OK from the mm callback
    // means "accepted" (queued or completed); completion/result is
    // visible via the autodet status poll, whose `done` flag is only
    // set by a scan that actually ran.
    bool pendingAutodet = false;
    bool pendingAutodetAllowTx = false;

    // vA19.0 (F1): deferred switch. A mode switch requested from inside a
    // mode loop (mm divert -> dispatch -> requestMode) must NOT run
    // switchTo() synchronously: the old mode's loop would keep running the
    // rest of that pass on buses the new mode now owns (quiesce break).
    // inModeLoop marks the mode dispatch window; a request inside it records
    // pendingMode/hasPending and returns accepted, and loop() applies the
    // pending switch at the next loop boundary, never inside a pass.

    void enterM2RET();
    void exitM2RET();
    void enterElm();
    void exitElm();
    void enterStn();
    void exitStn();
    void enterUds();
    void exitUds();
    void enterMitm();
    void exitMitm();
    void enterObd2();
    void exitObd2();
    void enterProg();
    void exitProg();
    void enterGateway();
    void exitGateway();
    void enterSlcan();    // Phase 12
    void exitSlcan();
    void enterHarness();  // Phase 12
    void exitHarness();

public:
    // Phase 12: explicit bus-takeover support for auto-detect (public:
    // called from the console/mm static callbacks). quiesceBuses is
    // idempotent; reacquire re-enters the current mode (grant resets,
    // same as a normal switch).
    void reacquire();
    void quiesceBuses();
    // Tier B (B4): mm auto-detect entry point. True = accepted (queued
    // when called from inside a mode loop, or ran to completion
    // otherwise); false = the scan itself refused (capgate/already
    // running). Console autodet does NOT use this — it keeps its
    // explicit synchronous path (console runs outside the mode loop).
    bool requestAutodet(bool allowTx);
    // Tier B (B4): drop a queued (not yet run) mm auto-detect, e.g.
    // from the console `autodetect cancel` path. A no-op when nothing
    // is queued; never cancels a scan already running.
    void cancelPendingAutodet();
    // Tier B (B2/B4): report the deferred-switch queue for the
    // CMD_GET_STATUS trailing byte (via Ops::getPending): hasPending
    // = 0/1, pendingMode = queued target's mode index (meaningful
    // only when hasPending is 1).
    void mmGetPending(uint8_t& hasPending, uint8_t& pendingMode);

private:
    void switchTo(Mode target);  // Phase 12: shared switch body

    // Bus settings (mm channel / web GUI). Applied live where safe.
    uint32_t can0BaudSet = 500000;   // VERIFIED M2RET default (M2RET.ino:131)
    uint32_t can1BaudSet = 500000;   // VERIFIED M2RET default (M2RET.ino:133)
    uint32_t swcanSpeedSet = 33333;  // VERIFIED M2RET default (M2RET.ino:139)
    uint8_t features = 0x03;         // FEAT_J1850 | FEAT_SWCAN (mm_channel.h)

    void pollButton();
    void pollSerialConsole();
    void handleConsoleLine(char* line);
#ifdef SIM_M2
    void consoleMmDefer(char* line);  // vA19.0 (F1) sim-only hook
#endif
    void printStatus();

    // Button state (Button1 = Arduino 22, active LOW).
    // INFERRED: INPUT_PULLUP is used so the pin is well-defined even if the
    // board's external pull-up were absent; Macchina's own passthrough sketch
    // uses plain INPUT and treats LOW as pressed, which implies a pull-up
    // exists on the board — INPUT_PULLUP is compatible with that.
    static constexpr uint8_t BUTTON_PIN = 22;  // VERIFIED: variant.h
    uint32_t buttonDownAt = 0;
    bool buttonWasDown = false;
    uint32_t lastDebounceAt = 0;
};

// ELM-mode bus primitives (Phase 2). begin(baud,255) avoids the
// transceiver-enable pin hazard (see mode_manager.cpp header); the per-bus
// begun flags track pin-safety for disable(). Phase 3: UDS/OBD2 also use
// CAN1, so the flags are per-controller — disable() is only ever called on
// a controller whose begin(...,255) already ran.
bool canBegin0(uint32_t baud);
void canEnd0();
bool canBegin1(uint32_t baud);
void canEnd1();

} // namespace modes
