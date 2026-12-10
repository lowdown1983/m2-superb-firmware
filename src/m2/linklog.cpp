// M2 multi-mode firmware — SuperB<->M2 link logging (D9, vA18.0).
// See linklog.h for the level contract. All state is plain file-scope
// statics (C++11-safe; no aggregate-init traps — vA17.0 lesson).

#include "linklog.h"
#include "mm_channel.h"  // mm::CMD_* / ST_* constants
#include "debug.h"       // dbg:: always-on SD mirror
#include <stdio.h>
#include <string.h>

namespace linklog {
namespace {

uint8_t lvl_ = 2;  // shipping default until profiles::init() applies more

uint32_t framesOk_ = 0;
uint32_t statusPolls_ = 0;
uint32_t voltPolls_ = 0;
uint32_t badXor_ = 0;
uint32_t badLen_ = 0;
uint32_t unknownCmd_ = 0;
uint32_t linkEvents_ = 0;
uint32_t lastFrameMs_ = 0;
uint8_t lastCmd_ = 0;
bool seenFirst_ = false;

// Quiet tracking: quiet_ is set by tick() once the silence hits
// kQuietMs; frameAtQuietMs_ snapshots lastFrameMs_ at that moment so a
// later tick can tell a NEW frame arrived and measure the silence.
bool quiet_ = false;
uint32_t frameAtQuietMs_ = 0;

uint32_t lastSummaryMs_ = 0;
bool summaryArmed_ = false;

constexpr uint32_t kQuietMs = 150000;     // ~5 missed SuperB volt polls
constexpr uint32_t kSummaryMs = 600000;   // 10 min

// Anomaly kinds for first-occurrence / rate-limit bookkeeping.
enum : uint8_t { ANOM_XOR = 0, ANOM_LEN = 1, ANOM_UNKNOWN = 2, ANOM_N = 3 };
bool anomSeen_[ANOM_N] = {};
uint32_t anomLineMs_[ANOM_N] = {};

// Emit an anomaly line subject to the level rules: first occurrence at
// any level >= 1, uncapped at L3, 1/s per kind at L2, silent at L1
// after the first. emit() builds the line via dbg:: fragments.
template <typename F> void anomalyLine(uint8_t kind, F emit)
{
    uint32_t now = millis();
    if (!anomSeen_[kind]) {
        anomSeen_[kind] = true;
        anomLineMs_[kind] = now;
        emit();
        return;
    }
    if (lvl_ >= 3) { emit(); return; }
    if (lvl_ == 2 && (uint32_t)(now - anomLineMs_[kind]) >= 1000) {
        anomLineMs_[kind] = now;
        emit();
    }
}

} // namespace

const char* cmdName(uint8_t cmd)
{
    switch (cmd) {
        case mm::CMD_SET_MODE: return "SET_MODE";
        case mm::CMD_GET_STATUS: return "GET_STATUS";
        case mm::CMD_SET_CAN_BAUD: return "SET_CAN_BAUD";
        case mm::CMD_SET_SWCAN_SPEED: return "SET_SWCAN_SPEED";
        case mm::CMD_SET_FEATURE: return "SET_FEATURE";
        case mm::CMD_UDS_TX: return "UDS_TX";
        case mm::CMD_UDS_CFG: return "UDS_CFG";
        case mm::CMD_OBD2_CFG: return "OBD2_CFG";
        case mm::CMD_OBD2_CTL: return "OBD2_CTL";
        case mm::CMD_UDS_STATUS: return "UDS_STATUS";
        case mm::CMD_OBD2_STATUS: return "OBD2_STATUS";
        case mm::CMD_MITM_RULE_ADD: return "MITM_RULE_ADD";
        case mm::CMD_MITM_RULE_DEL: return "MITM_RULE_DEL";
        case mm::CMD_MITM_RULE_LIST: return "MITM_RULE_LIST";
        case mm::CMD_MITM_STATS: return "MITM_STATS";
        case mm::CMD_MITM_CFG: return "MITM_CFG";
        case mm::CMD_PROG_CFG: return "PROG_CFG";
        case mm::CMD_PROG_TX: return "PROG_TX";
        case mm::CMD_PROG_DATA: return "PROG_DATA";
        case mm::CMD_PROG_DONE: return "PROG_DONE";
        case mm::CMD_PROG_STATUS: return "PROG_STATUS";
        case mm::CMD_PROG_ABORT: return "PROG_ABORT";
        case mm::CMD_PROG_ARM: return "PROG_ARM";
        case mm::CMD_PROG_DL: return "PROG_DL";
        case mm::CMD_PROG_VERIFY: return "PROG_VERIFY";
        case mm::CMD_TXSCHED_ADD: return "TXSCHED_ADD";
        case mm::CMD_TXSCHED_DEL: return "TXSCHED_DEL";
        case mm::CMD_TXSCHED_LIST: return "TXSCHED_LIST";
        case mm::CMD_TXSCHED_CTL: return "TXSCHED_CTL";
        case mm::CMD_FILTER_ADD: return "FILTER_ADD";
        case mm::CMD_FILTER_DEL: return "FILTER_DEL";
        case mm::CMD_FILTER_LIST: return "FILTER_LIST";
        case mm::CMD_BUS_STATS: return "BUS_STATS";
        case mm::CMD_ISOTP_CFG: return "ISOTP_CFG";
        case mm::CMD_KLINE_STATUS: return "KLINE_STATUS";
        case mm::CMD_KLINE_INIT: return "KLINE_INIT";
        case mm::CMD_DISCOVER_START: return "DISCOVER_START";
        case mm::CMD_DISCOVER_STATUS: return "DISCOVER_STATUS";
        case mm::CMD_DISCOVER_LIST: return "DISCOVER_LIST";
        case mm::CMD_CAP_GRANT: return "CAP_GRANT";
        case mm::CMD_GW_MAP_ADD: return "GW_MAP_ADD";
        case mm::CMD_GW_MAP_DEL: return "GW_MAP_DEL";
        case mm::CMD_GW_MAP_LIST: return "GW_MAP_LIST";
        case mm::CMD_GW_STATS: return "GW_STATS";
        case mm::CMD_GW_CFG: return "GW_CFG";
        case mm::CMD_GET_VOLTAGE: return "GET_VOLTAGE";
        case mm::CMD_LOG_POLL: return "LOG_POLL";
        case mm::CMD_LOG_CTL: return "LOG_CTL";
        case mm::CMD_PROFILE_SAVE: return "PROFILE_SAVE";
        case mm::CMD_PROFILE_LOAD: return "PROFILE_LOAD";
        case mm::CMD_PROFILE_INFO: return "PROFILE_INFO";
        case mm::CMD_AUTODET_START: return "AUTODET_START";
        case mm::CMD_AUTODET_STATUS: return "AUTODET_STATUS";
        case mm::CMD_HARNESS_RUN: return "HARNESS_RUN";
        case mm::CMD_HARNESS_STATUS: return "HARNESS_STATUS";
        case mm::CMD_DBC_INFO: return "DBC_INFO";
        case mm::CMD_DBC_DECODE: return "DBC_DECODE";
        case mm::CMD_ELM_CFG: return "ELM_CFG";
        case mm::CMD_SDLOG_CFG: return "SDLOG_CFG";
        case mm::CMD_SDLOG_PERSIST: return "SDLOG_PERSIST";
        case mm::CMD_LINK_EVENT: return "LINK_EVENT";
        default: break;
    }
    static char unk[8];
    snprintf(unk, sizeof(unk), "CMD_%02X", cmd);
    return unk;
}

const char* statusName(uint8_t st)
{
    switch (st) {
        case mm::ST_OK: return "OK";
        case mm::ST_ERR: return "ERR";
        case mm::ST_UNKNOWN_CMD: return "UNKNOWN_CMD";
        case mm::ST_BAD_ARG: return "BAD_ARG";
        default: break;
    }
    static char unk[8];
    snprintf(unk, sizeof(unk), "ST_%u", (unsigned)st);
    return unk;
}

uint8_t level() { return lvl_; }

void setLevel(uint8_t lvl, const char* source)
{
    if (lvl < 1 || lvl > 3) return;
    if (lvl == lvl_) return;  // no change: no line (avoids double-logging
                              // when a caller pre-applies then persists)
    uint8_t old = lvl_;
    lvl_ = lvl;
    dbg::print(F("[link] level "));
    dbg::print((uint32_t)old);
    dbg::print(F(" -> "));
    dbg::print((uint32_t)lvl);
    dbg::print(F(" ("));
    dbg::print(source ? source : "?");
    dbg::println(F(")"));
}

void noteFrame(uint8_t cmd)
{
    framesOk_++;
    lastCmd_ = cmd;
    lastFrameMs_ = millis();
    if (cmd == mm::CMD_GET_STATUS) statusPolls_++;
    else if (cmd == mm::CMD_GET_VOLTAGE) voltPolls_++;
    if (!seenFirst_) {
        seenFirst_ = true;
        if (lvl_ >= 1) {
            dbg::print(F("[link] link up: first mm frame ("));
            dbg::print(cmdName(cmd));
            dbg::println(F(")"));
        }
    }
}

void noteReply(uint8_t cmd, uint8_t status)
{
    // CMD_LINK_EVENT: counted + logged (L3) in noteLinkEvent, not here.
    if (cmd == mm::CMD_LINK_EVENT) return;
    // CMD_GET_VOLTAGE is the ~30 s SuperB heartbeat: L3 only, or the
    // default level would drown real events (diminishing returns).
    if (cmd == mm::CMD_GET_VOLTAGE && lvl_ < 3) return;
    if (lvl_ < 2) return;
    dbg::print(F("[link] mm "));
    dbg::print(cmdName(cmd));
    dbg::print(F(" -> "));
    dbg::println(statusName(status));
}

void noteBadXor()
{
    badXor_++;
    anomalyLine(ANOM_XOR, [] {
        dbg::print(F("[link] anomaly: bad XOR frame dropped (count "));
        dbg::print(badXor_);
        dbg::println(F(")"));
    });
}

void noteBadLen()
{
    badLen_++;
    anomalyLine(ANOM_LEN, [] {
        dbg::print(F("[link] anomaly: bad LEN frame dropped (count "));
        dbg::print(badLen_);
        dbg::println(F(")"));
    });
}

void noteUnknownCmd(uint8_t cmd)
{
    unknownCmd_++;
    anomalyLine(ANOM_UNKNOWN, [cmd] {
        dbg::print(F("[link] anomaly: unknown cmd 0x"));
        dbg::print((uint32_t)cmd, HEX);
        dbg::print(F(" (count "));
        dbg::print(unknownCmd_);
        dbg::println(F(")"));
    });
}

void noteLinkEvent(uint8_t kind, uint8_t state)
{
    linkEvents_++;
    if (lvl_ < 3) return;
    dbg::print(F("[link] link event: "));
    dbg::print(kind == 1 ? F("BT") : F("TCP"));
    dbg::println(state ? F(" connected") : F(" disconnected"));
}

void printSummary()
{
    dbg::print(F("[link] summary lvl="));
    dbg::print((uint32_t)lvl_);
    dbg::print(F(" frames="));
    dbg::print(framesOk_);
    dbg::print(F(" status="));
    dbg::print(statusPolls_);
    dbg::print(F(" volt="));
    dbg::print(voltPolls_);
    dbg::print(F(" badXor="));
    dbg::print(badXor_);
    dbg::print(F(" badLen="));
    dbg::print(badLen_);
    dbg::print(F(" unknown="));
    dbg::print(unknownCmd_);
    dbg::print(F(" events="));
    dbg::print(linkEvents_);
    if (seenFirst_) {
        dbg::print(F(" last="));
        dbg::print(cmdName(lastCmd_));
        dbg::print(F(" idle="));
        dbg::print((uint32_t)((millis() - lastFrameMs_) / 1000));
        dbg::println(F("s"));
    } else {
        dbg::println(F(" last=NONE"));
    }
}

void tick(uint32_t nowMs)
{
    if (!summaryArmed_) {
        summaryArmed_ = true;
        lastSummaryMs_ = nowMs;
    }
    if (seenFirst_) {
        if (!quiet_ && (uint32_t)(nowMs - lastFrameMs_) >= kQuietMs) {
            quiet_ = true;
            frameAtQuietMs_ = lastFrameMs_;
            if (lvl_ >= 1) {
                dbg::print(F("[link] link quiet: no mm frame for "));
                dbg::print((uint32_t)(kQuietMs / 1000));
                dbg::print(F(" s (last "));
                dbg::print(cmdName(lastCmd_));
                dbg::println(F(")"));
            }
        } else if (quiet_ && lastFrameMs_ != frameAtQuietMs_) {
            // A frame arrived while quiet: report the silence length.
            quiet_ = false;
            if (lvl_ >= 1) {
                dbg::print(F("[link] link back after "));
                dbg::print((uint32_t)((lastFrameMs_ - frameAtQuietMs_) / 1000));
                dbg::println(F(" s quiet"));
            }
        }
    }
    if ((uint32_t)(nowMs - lastSummaryMs_) >= kSummaryMs) {
        lastSummaryMs_ = nowMs;
        if (lvl_ >= 1) printSummary();
    }
}

void getStats(Stats& out)
{
    out.framesOk = framesOk_;
    out.statusPolls = statusPolls_;
    out.voltPolls = voltPolls_;
    out.badXor = badXor_;
    out.badLen = badLen_;
    out.unknownCmd = unknownCmd_;
    out.linkEvents = linkEvents_;
    out.lastFrameMs = lastFrameMs_;
    out.lastCmd = lastCmd_;
    out.seenFirst = seenFirst_;
}

} // namespace linklog
