#include <Arduino.h>
#include <SPI.h>
#include "mode_manager.h"
#ifndef SIM_M2
#include <watchdog.h>
#include "sdlog.h"
#endif

// M2 multi-mode firmware — Phase 1.
//
// RESOURCE OWNERSHIP: peripheral claims live in the mode manager and the
// per-mode files (see docs/RESOURCE_OWNERSHIP.md). main() claims nothing
// itself beyond the two serial ports.
// HARDWARE RULE (verified, immutable): the M2<->SuperB Bee link is `Serial`
// (XBEE_RX=PA8/Arduino 0, XBEE_TX=PA9/Arduino 1) at 115200 bps. This rate is
// NOT configurable — do not parameterize it.

static modes::ModeManager modeManager;

#ifndef SIM_M2
// vA30.0 watchdog, reviewer fix F1/F7: WDT_MR is write-once (libsam
// wdt.c: "can be written only once. Only a processor reset resets
// it"), so the Arduino core's default watchdogSetup() — which writes
// WDT_MR to DISABLE the watchdog before setup() — would consume the
// one write and silently ignore a later enable. Defining
// watchdogSetup() here overrides that weak default, so the enable
// below is the first and only WDT_MR write, and it runs before
// setup(), so a hang inside setup() itself also recovers.
// watchdogEnable(16000) clamps to the 12-bit counter: 4095 ticks at
// 256 Hz = ~16.0 s, the chip maximum, with WDD = WDV (full-period
// restart window, no early-restart fault). The readback flag makes a
// silent no-op impossible to miss: setup() prints it loudly.
static bool g_wdArmed = false;

void watchdogSetup()
{
    watchdogEnable(16000);
    uint32_t mr = WDT->WDT_MR;
    g_wdArmed = ((mr & WDT_MR_WDRSTEN) != 0) &&
                ((mr & WDT_MR_WDDIS) == 0);
}
#endif

void setup()
{
    // vA30.0 watchdog: capture the reset cause FIRST, before anything
    // can read RSTC_SR for another reason. SAM3X datasheet RSTC_SR
    // RSTTYP: 0 general, 1 backup, 2 watchdog, 3 software, 4 user;
    // reading RSTC_SR does not clear RSTTYP. The RSTTYP=2 value is
    // datasheet-derived, not in-tree-verified: bench proof (a
    // deliberate watchdog reset must produce RSTTYP 2) is still owed.
    bool wdRestart = false;
#ifndef SIM_M2
    wdRestart = (((RSTC->RSTC_SR & RSTC_SR_RSTTYP_Msk) >>
                  RSTC_SR_RSTTYP_Pos) == 2);
#endif

    // Bee UART to the SuperB. 115200 is immutable — see comment above.
    // (No wait-for-serial: on the SAM3X, Serial is a hardware UART that is
    // always active once begun.)
    Serial.begin(115200);

    // USB debug / control console (mode commands). The GVRET data plane
    // lives on Serial (Bee); the human console lives here.
    SerialUSB.begin(115200);

    // SPI for the SWCAN MCP2515 (TH8056). The MCP2515 library's
    // SPI.transfer() blocks forever on an uninitialized peripheral, so this
    // MUST run before modeManager.begin() -> swcanEnter() -> setupSW().
    // (The library sets clock/mode per-transaction; begin() enables the HW.)
    SPI.begin();

    // Audit fix F-1 (2026-10-08): the SAM3X ADC defaults to 10-bit, but
    // mmGetVoltageCb() scales V_SENSE for 12-bit (4.469 mV/LSB). Without
    // this, a 12.6 V battery reads ~3.1 V and the SuperB sleep/wake manager
    // permanently misreads engine state. analogRead()'s only call site is
    // the voltage callback, so 12-bit globally is safe.
    analogReadResolution(12);

    // Give the native-USB host time to enumerate before anything prints:
    // on reset the port drops and re-enumerates (~1 s), and prints issued
    // before that are lost. A fixed pause only delays boot; unlike
    // while(!SerialUSB) it can never hang on OBD2 power with no USB host.
    delay(1500);

    modeManager.begin();

#ifndef SIM_M2
    // The watchdog was already armed by watchdogSetup() before
    // setup(), so setup() itself (1.5 s USB pause + mode begin, well
    // under 16 s) is covered, and a hang in begin() cannot dodge it.
    // Report the readback loudly: an unarmed watchdog must never
    // look like protection. The device keeps running unprotected in
    // that case (same as before the watchdog existed); the loud log
    // is what stops it shipping unnoticed.
    if (g_wdArmed) {
        SerialUSB.println(F("[watchdog] armed, ~16 s"));
    } else {
        SerialUSB.println(F("[watchdog] ARM FAILED (WDT_MR readback)"));
        sdlog::event("boot: watchdog arm FAILED");
    }
    if (wdRestart) {
        SerialUSB.println(
            F("[watchdog] previous reset was a watchdog reset"));
        // sdlog::event() only QUEUES into a 32-slot ring; the line
        // lands in the file only if the card mounts and a file opens
        // before the queue overwrites it. On OBD2 power with no USB
        // host the SerialUSB line above is discarded harmlessly.
        sdlog::event("boot: watchdog restart");
    }
#endif
}

void loop()
{
    modeManager.loop();
#ifndef SIM_M2
    // vA30.0 watchdog: the main kick point. The invariant is per
    // PROGRESS, not per loop pass: a few long jobs legitimately do
    // not return to this line for >16 s, so they kick at their own
    // progress points — monitor() each loop iteration, discover()
    // each completed ECU, OBD2 sweep() each completed PID, SD
    // mount() each completed Init() attempt, HARNESS runSuite() each
    // completed test. Each of those points is reached only after a
    // bounded job completed (a bounded wait returned), so a kick
    // there proves the job is progressing; a hang inside any one
    // bounded job never reaches the kick and still resets in ~16 s
    // plus that job's bound. No blind wait, transport, or helper
    // kicks the watchdog.
    watchdogReset();
#endif
}
