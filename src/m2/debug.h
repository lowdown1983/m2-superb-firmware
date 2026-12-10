#pragma once
// Unified bus-level debug logging for all M2 modes (2026-10-08).
//
// One flag, one console command (`debug on` / `debug off`), usable from every
// mode. When enabled, modes log their bus activity to the USB console:
//   - ELM/STN: AT commands in, protocol detect steps, OBD TX/RX, NO DATA
//   - M2RET:   mode entry/exit, bus error counters
//   - UDS:     service TX, response RX, ISO-TP events
//   - OBD2:    poller activity (PID, response/no-response)
//   - MITM:    rule matches (stats; per-frame is too verbose by default)
//   - PROG:    programming steps (already verbose; gated here too)
//
// Use: plug USB into a laptop, `pio device monitor -e m2`, `debug on`.
// The flag is runtime-toggled; no reflash needed to enable/disable.
//
// SD MIRROR (vA5.0, SD logging Phase 2): every dbg:: line is ALSO queued
// to the SD log via sdlog::event() — INDEPENDENT of the USB `enabled`
// flag. In the car there is no USB console, so gating the SD mirror on
// `debug on` would leave the flight recorder empty exactly when it
// matters. The USB view stays gated; the SD record is always-on.
//
// Line assembly: print() fragments accumulate in ONE global buffer
// (defined in debug.cpp), so SD matches USB exactly even if a line's
// prints ever span translation units; println() terminates the line
// and queues it. hexBytes() is a complete line on its own: it flushes
// any pending fragment first, then queues its line. Buffer cap is 256
// chars (same as the sdlog slot); over-long lines truncate with a
// "..." marker at EACH layer (here and in sdlog::event()), so a cut
// line is never mistaken for whole.
//
// sdlog::event() never calls dbg::, so the mirror cannot recurse.

#include <Arduino.h>
#include <string.h>
#include <stdio.h>
#include "sdlog.h"

namespace dbg {

extern bool enabled;  // set via `debug on` / `debug off` console command

// Single global fragment buffer (defined in debug.cpp). One buffer, not
// per-TU: SD and USB stay in lockstep for every caller.
extern char lineBuf_[256];
extern uint8_t lineLen_;

inline void sdAppend(const char* s)
{
    if (s == nullptr) return;
    while (*s != '\0' && lineLen_ < sizeof(lineBuf_) - 1) {
        lineBuf_[lineLen_++] = *s++;
    }
    if (*s != '\0') {
        // Truncated: mark it so a cut line is never mistaken for whole.
        if (lineLen_ >= 3) {
            lineBuf_[lineLen_ - 3] = '.';
            lineBuf_[lineLen_ - 2] = '.';
            lineBuf_[lineLen_ - 1] = '.';
        }
    }
    lineBuf_[lineLen_] = '\0';
}

inline void sdAppendFsh(const __FlashStringHelper* msg)
{
    // F() strings are directly addressable on SAM3X (unified address
    // space) and in the sim (F() is a plain cast) — a plain copy works
    // on both, no pgmspace needed. Append in chunks so a >159-char
    // F-string still gets the "..." marker from sdAppend instead of
    // silently losing its tail in a one-shot copy.
    const char* p = (const char*)msg;
    while (*p != '\0') {
        char tmp[65];
        strncpy(tmp, p, 64);
        tmp[64] = '\0';
        size_t n = strlen(tmp);
        if (n == 0) break;
        sdAppend(tmp);
        p += n;
        if (n < 64) break;
    }
}

inline void sdAppendNum(uint32_t v, int base)
{
    char tmp[40];
    if (base == HEX) snprintf(tmp, sizeof(tmp), "%lX", (unsigned long)v);
    else if (base == OCT) snprintf(tmp, sizeof(tmp), "%lo", (unsigned long)v);
    else if (base == BIN) {
        // Minimal binary, no leading zeros (matches SerialUSB.print).
        if (v == 0) snprintf(tmp, sizeof(tmp), "0");
        else {
            char rev[33];
            uint8_t n = 0;
            while (v != 0) { rev[n++] = (v & 1) ? '1' : '0'; v >>= 1; }
            uint8_t o = 0;
            while (n > 0) tmp[o++] = rev[--n];
            tmp[o] = '\0';
        }
    }
    else snprintf(tmp, sizeof(tmp), "%lu", (unsigned long)v);
    sdAppend(tmp);
}

inline void sdEndLine()
{
    sdlog::event(lineBuf_);
    lineLen_ = 0;
    lineBuf_[0] = '\0';
}

inline void print(const __FlashStringHelper* msg) {
    if (enabled) SerialUSB.print(msg);
    sdAppendFsh(msg);
}
inline void println(const __FlashStringHelper* msg) {
    if (enabled) SerialUSB.println(msg);
    sdAppendFsh(msg);
    sdEndLine();
}
inline void print(const char* msg) {
    if (enabled) SerialUSB.print(msg);
    sdAppend(msg);
}
inline void println(const char* msg) {
    if (enabled) SerialUSB.println(msg);
    sdAppend(msg);
    sdEndLine();
}
inline void print(uint32_t v, int base = DEC) {
    if (enabled) SerialUSB.print(v, base);
    sdAppendNum(v, base);
}
inline void println(uint32_t v, int base = DEC) {
    if (enabled) SerialUSB.println(v, base);
    sdAppendNum(v, base);
    sdEndLine();
}

// Hex dump helper: "TX 7DF: 02 01 00"
inline void hexBytes(const __FlashStringHelper* tag, uint32_t id,
                     const uint8_t* d, uint8_t n) {
    // A pending fragment from an unterminated print() belongs to an
    // earlier line: flush it first so this line never jumps ahead of
    // it on the SD side. (On USB the fragment already went out
    // unterminated, so USB still shows the merge — pre-existing
    // behavior for a case that does not occur in current callers.)
    if (lineLen_ > 0) sdEndLine();
    // USB: exact old byte stream (incremental, NO cap — long dumps
    // print in full, as before).
    if (enabled) {
        SerialUSB.print(tag);
        SerialUSB.print(F(" "));
        SerialUSB.print(id, HEX);
        SerialUSB.print(F(":"));
        for (uint8_t i = 0; i < n; i++) {
            SerialUSB.print(F(" "));
            if (d[i] < 0x10) SerialUSB.print(F("0"));
            SerialUSB.print(d[i], HEX);
        }
        SerialUSB.println();
    }
    // SD: build a capped line with a truncation marker. Long dumps
    // (e.g. 80-byte K-line RX ~240 chars) truncate here with "...";
    // the full dump stays on USB. sdlog::event() adds its own marker
    // if the "[millis] " prefix truncates further.
    char line[256];
    strncpy(line, (const char*)tag, sizeof(line) - 1);
    line[sizeof(line) - 1] = '\0';
    size_t pos = strlen(line);
    bool truncated = false;
    auto append = [&](const char* s) {
        while (*s != '\0') {
            if (pos >= sizeof(line) - 1) { truncated = true; break; }
            line[pos++] = *s++;
        }
        line[pos] = '\0';
    };
    char num[16];
    snprintf(num, sizeof(num), " %lX:", (unsigned long)id);
    append(num);
    for (uint8_t i = 0; i < n && !truncated; i++) {
        snprintf(num, sizeof(num), " %02X", d[i]);
        append(num);
    }
    if (truncated && pos >= 3) {
        line[pos - 3] = '.';
        line[pos - 2] = '.';
        line[pos - 1] = '.';
    }
    sdlog::event(line);
}

} // namespace dbg
