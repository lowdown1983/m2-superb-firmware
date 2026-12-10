#pragma once
// M2 multi-mode firmware — flash-page emulated EEPROM (Phase 12).
//
// The SAM3X8E has NO real EEPROM and the Arduino SAM core ships no EEPROM
// emulation. This module implements the honest equivalent: the LAST TWO
// flash pages (0x000FFC00 slot A, 0x000FFE00 slot B — IFLASH1, EFC1) hold
// one A/B pair of CRC-protected records. Saves go to the inactive slot;
// the active slot is the newest valid one. A power loss mid-save can only
// strand the inactive slot — the previous record stays valid.
//
// Backing store (documented, not hidden):
//  - 2 x 512-byte profile slots at the top of IFLASH1 (slot A 0x000FFC00,
//    slot B 0x000FFE00); each slot is programmed as two 256-byte physical
//    EFC1 pages (A: pages 1020/1021, B: pages 1022/1023).
//  - Writes use EEFC "Erase Page and Write Page" (EWP) with IRQs disabled
//    (the EFC stalls the bus while FRDY is low).
//  - Wear: Atmel rates the embedded flash program/erase endurance in the
//    low tens of thousands of cycles (INFERRED — datasheet figure not
//    re-verified in this phase). Mitigations: saves are EXPLICIT only
//    (`profile save`, never background), A/B means each save costs one
//    page cycle, and writes() exposes the cycle counter.
//  - Size limit: PROFILE_MAX (496 - header) bytes per record. Firmware
//    must stay below 0x000FFC00 (511 KiB) — see the current guard
//    output from scripts/check_flash_slots.py at build time for the
//    live size (vA35.0, vA27 Tier A N4 port: the hard-coded byte
//    count previously printed here went stale at vA23.0 and is no
//    longer carried in this comment; the guard, not this comment,
//    is the source of truth). NOTE: this comment change settles
//    nothing about the 256 KiB IFLASH0/IFLASH1 bank boundary or
//    whether writePhysPage must live in RAM while programming
//    IFLASH1 — that bench/datasheet question stays Tier B.
//  - The sim build (#ifndef SIM_M2 guard) stubs this out: host has no EFC.
//
// FLASH-WRITE GATE: this module is the ONLY M2 internal-flash writer, and
// it serves explicit `profile save` only. See docs/FLASH_WRITE_POLICY.md:
// no continuous / high-frequency / unbounded writes to internal flash —
// logs go to SD only.
// Evidence: VERIFIED = compiles. INFERRED = EFC sequence untested on
// silicon in this phase (no flash writes exercised on the M2 yet); every
// save does a read-back + CRC verify, so a bad write is detected loudly.

#include <Arduino.h>
#include <stdint.h>

namespace flashstore {

// Physical flash geometry (SAM3X8E datasheet; CMSIS IFLASH1_PAGE_SIZE).
// The EFC FARG page number counts THESE pages — not logical slots.
constexpr uint16_t PHYS_PAGE_BYTES = 256;
// Logical profile slot size = 2 physical pages. Kept at 512 bytes so the
// on-flash format (header + 496-byte payload) is unchanged.
constexpr uint16_t SLOT_BYTES = 512;
constexpr uint16_t HDR_BYTES = 16;
constexpr uint16_t PAYLOAD_MAX = SLOT_BYTES - HDR_BYTES;  // 496
constexpr uint32_t MAGIC = 0x50524653UL;  // 'PRFS'
constexpr uint16_t FORMAT_VERSION = 1;

// Slot header, 16 bytes, little-endian.
struct Header {
    uint32_t magic;    // MAGIC
    uint16_t version;  // FORMAT_VERSION
    uint16_t len;      // payload bytes used
    uint32_t counter;  // monotonic save counter (wear + newest-wins)
    uint32_t crc32;    // CRC32 over the payload bytes
};

// init(): read both slots, select the newest valid one. Returns true when
// at least one valid slot exists.
bool init();

// save(): write `len` payload bytes to the inactive slot, then read back
// and CRC-verify. Returns true on verified success. IRQs are masked during
// the EFC sequence (~ms). Explicit saves only — never called in the
// background.
bool save(const uint8_t* data, uint16_t len);

// load(): copy the active slot's payload into out (outCap must be >=
// payload len). Returns the payload length, or 0 when no valid slot.
uint16_t load(uint8_t* out, uint16_t outCap);

// valid(): a good slot is selected. writes(): total verified saves.
bool valid();
uint32_t writes();

// CRC32 (IEEE 802.3) — shared with the profile layer.
uint32_t crc32(const uint8_t* data, uint16_t len);

} // namespace flashstore
