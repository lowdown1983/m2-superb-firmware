#pragma once
// M2 multi-mode firmware — SuperB<->M2 link logging (D9, vA18.0).
//
// The mm control channel (mm_channel.cpp) is the SuperB's only window
// into the M2, and before D9 it left no trace in the SD flight recorder:
// a SuperB reporting "M2 unreachable" while the M2 happily served ELM
// traffic could not be discriminated after the fact (field, 2026-10-22).
// linklog records the channel's behaviour through the existing dbg::
// diagnostic-event system (always-on SD mirror), at three GUI-selectable
// levels (persisted in Profile.reserved bits 1-2, see profiles.h):
//
//   L1 Health only:      first-frame line; quiet transition (>=150 s
//                        without a valid frame, ~5 missed SuperB voltage
//                        polls) + recovery line; 10-minute summary;
//                        anomaly FIRST-occurrence lines.
//   L2 Events + health:  L1 + one line per dispatched command with its
//                        reply status, EXCEPT CMD_GET_VOLTAGE (the
//                        ~30 s heartbeat would flood the log) and
//                        CMD_LINK_EVENT (L3); anomaly lines rate-limited
//                        to 1/s per kind. SHIPPING DEFAULT.
//   L3 Full trace:       L2 + CMD_GET_VOLTAGE lines, CMD_LINK_EVENT
//                        lines, anomaly lines uncapped. Supervised
//                        troubleshooting only.
//
// Instrumentation points (mm_channel.cpp): noteFrame() at dispatch()
// entry, noteReply() inside sendReply() (the single reply choke point),
// noteBadXor()/noteBadLen() in feedByte()'s drop branches,
// noteUnknownCmd() in dispatch()'s default case. tick() is pumped from
// ModeManager::loop() and the ELM monitor loop (ATMA never returns).
//
// Evidence: VERIFIED = sim (sim/tests/test_linklog.py). INFERRED =
// hardware timing behaviour (quiet/summary cadence on a real drive).

#include <Arduino.h>
#include <stdint.h>

namespace linklog {

// Link-log level (1..3). Default 2 until profiles::init() applies a
// stored value.
uint8_t level();
// Set the level live. Logs a change line via dbg:: when the level
// actually changes; source is a short tag ("mm", "console", "boot",
// "profile", "persist") naming who asked. The "boot" line fires from
// profiles::init(), before sdlog capture starts, so it is USB-only —
// the applied level itself shows in every summary line (lvl=).
void setLevel(uint8_t lvl, const char* source);

// A complete, checksum-valid mm frame reached dispatch() (cmd = its
// command byte). Counts as link activity at every level.
void noteFrame(uint8_t cmd);
// A reply is being sent (sendReply hook). cmd = request command byte
// (reply opcode with the 0x80 bit stripped), status = reply payload[1]
// (0xFF when the reply carries no status byte).
void noteReply(uint8_t cmd, uint8_t status);
// feedByte() dropped a frame: checksum mismatch / invalid LEN byte.
void noteBadXor();
void noteBadLen();
// dispatch() default case: valid frame, unknown command byte.
void noteUnknownCmd(uint8_t cmd);
// CMD_LINK_EVENT received: SuperB reports a client-link transition
// (kind 1 = Bluetooth, 2 = TCP:23; state 0 = down, 1 = up). Counts as
// link activity at every level; the line itself is L3.
void noteLinkEvent(uint8_t kind, uint8_t state);

// Quiet/recovery transitions + the 10-minute summary. Call every loop.
void tick(uint32_t nowMs);

// Emit the L1 summary line via dbg:: immediately (console/test hook).
void printSummary();

struct Stats {
    uint32_t framesOk;
    uint32_t statusPolls;
    uint32_t voltPolls;
    uint32_t badXor;
    uint32_t badLen;
    uint32_t unknownCmd;
    uint32_t linkEvents;
    uint32_t lastFrameMs;
    uint8_t lastCmd;
    bool seenFirst;
};
void getStats(Stats& out);

// "GET_STATUS" etc. for a command byte; "CMD_xx" when unlisted.
const char* cmdName(uint8_t cmd);
// "OK" / "ERR" / "UNKNOWN_CMD" / "BAD_ARG" / "ST_n".
const char* statusName(uint8_t st);

} // namespace linklog
