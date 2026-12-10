// M2 multi-mode firmware — flash-page emulated EEPROM (Phase 12).
// See flashstore.h for the backing-store documentation.

#include "flashstore.h"
#include "debug.h"

#ifndef SIM_M2
#include <sam.h>  // EFC1, IFLASH1_ADDR, EEFC_FCR_* (CMSIS-Atmel)
#endif

namespace flashstore {
namespace {

#ifndef SIM_M2
// Last two 512-byte slots of IFLASH1 (EFC1 manages 0x000C0000-0x000FFFFF).
// 2026-10-13 FIX (CRITICAL audit finding): the SAM3X8E has 256-byte
// physical flash pages (CMSIS IFLASH1_PAGE_SIZE), not 512. The old code
// divided by 512, producing EFC page numbers 510/511 — which target
// 0x000DFE00/0x000DFF00, NOT the slot addresses. Each 512-byte slot is
// now programmed as two 256-byte physical pages with correct FARG values.
constexpr uint32_t SLOT_A_ADDR = IFLASH1_ADDR + IFLASH1_SIZE - 2 * SLOT_BYTES;
constexpr uint32_t SLOT_B_ADDR = IFLASH1_ADDR + IFLASH1_SIZE - 1 * SLOT_BYTES;
// EFC1-relative FIRST physical page number for each slot (FARG counts
// 256-byte pages from IFLASH1_ADDR).
constexpr uint16_t SLOT_A_FIRST_PAGE =
    (uint16_t)((SLOT_A_ADDR - IFLASH1_ADDR) / PHYS_PAGE_BYTES);  // 1020
constexpr uint16_t SLOT_B_FIRST_PAGE =
    (uint16_t)((SLOT_B_ADDR - IFLASH1_ADDR) / PHYS_PAGE_BYTES);  // 1022
// Compile-time geometry guards: fail the build if the assumptions break.
static_assert(IFLASH1_PAGE_SIZE == PHYS_PAGE_BYTES,
              "SAM3X8E flash page size changed — update flashstore geometry");
static_assert(SLOT_BYTES % PHYS_PAGE_BYTES == 0,
              "profile slot must be a whole number of physical pages");
static_assert((SLOT_A_ADDR - IFLASH1_ADDR) % PHYS_PAGE_BYTES == 0,
              "slot A must start on a physical page boundary");
static_assert((SLOT_B_ADDR - IFLASH1_ADDR) % PHYS_PAGE_BYTES == 0,
              "slot B must start on a physical page boundary");
#endif

int8_t activeSlot = -1;   // 0 = A, 1 = B, -1 = none valid
uint32_t saveCounter = 0;
// 2026-10-13 (review): 4-byte aligned — writePhysPage() casts this to
// uint32_t* for EFC latch writes; unaligned 32-bit access is UB in C++
// (works on Cortex-M3 by default, HardFaults if UNALIGN_TRP is enabled).
alignas(4) uint8_t pageBuf[SLOT_BYTES];

#ifndef SIM_M2
void readPage(uint32_t addr, uint8_t* out)
{
    const volatile uint8_t* p = (const volatile uint8_t*)addr;
    for (uint16_t i = 0; i < SLOT_BYTES; i++) out[i] = p[i];
}

// Erase + write ONE 256-byte physical page from src256. IRQs masked: the
// EFC stalls the bus while FRDY is low, and an interrupt vector fetch
// mid-sequence would wedge. Latch the page with 32-bit writes, then EWP.
//
// Tier B (B7, M27): the FRDY wait is BOUNDED. The old code spun
// forever with IRQs masked: a wedged EFC (FRDY never sets) hard-hung
// the device with no SysTick and no watchdog recovery until power
// cycle. The bound counts loop iterations, not time — SysTick is
// masked, so millis() cannot advance here. 1,000,000 iterations is
// orders of magnitude beyond a normal page program at 84 MHz, while
// still returning control. On expiry the code re-enables IRQs first
// (never return with IRQs masked), reports loudly including the FSR
// error bits (FCMDE = command error, FLOCKE = lock error), and
// returns false — save() then leaves activeSlot unchanged, exactly
// as it does for a read-back verify failure. A timed-out EFC may
// still be busy; that is unrecoverable from here, but a loud failure
// with IRQs live beats a silent masked hang. Never test this path by
// writing to a live device's code pages.
bool writePhysPage(uint32_t addr, uint16_t efcPage, const uint8_t* src256)
{
    __disable_irq();
    volatile uint32_t* p = (volatile uint32_t*)addr;
    const uint32_t* src = (const uint32_t*)src256;
    for (uint16_t i = 0; i < PHYS_PAGE_BYTES / 4; i++) p[i] = src[i];
    // NOTE: the Arduino SAM core's CMSIS names the command field
    // EEFC_FCR_FCMD(value) (0x3 = Erase Page and Write Page); the
    // EEFC_FCR_FCMD_EWP named constant only exists in the standalone
    // framework-cmsis-atmel headers.
    EFC1->EEFC_FCR = EEFC_FCR_FKEY(0x5A) | EEFC_FCR_FARG(efcPage) |
                     EEFC_FCR_FCMD(0x3);
    uint32_t waited = 0;
    while (!(EFC1->EEFC_FSR & EEFC_FSR_FRDY)) {
        if (++waited >= 1000000UL) {
            uint32_t fsr = EFC1->EEFC_FSR;
            __enable_irq();
            dbg::print(F("[flashstore] EFC FRDY TIMEOUT page "));
            dbg::print((uint32_t)efcPage);
            dbg::print(F(" FSR=0x"));
            dbg::print(fsr, HEX);
            if (fsr & EEFC_FSR_FCMDE) dbg::print(F(" FCMDE"));
            if (fsr & EEFC_FSR_FLOCKE) dbg::print(F(" FLOCKE"));
            dbg::println(F(" (activeSlot unchanged)"));
            SerialUSB.print(F("[flashstore] EFC FRDY TIMEOUT page "));
            SerialUSB.print((uint32_t)efcPage);
            SerialUSB.println(F(" — profile NOT saved, old slot still active."));
            return false;
        }
    }
    __enable_irq();
    // Read-back verify.
    const volatile uint32_t* rp = (const volatile uint32_t*)addr;
    for (uint16_t i = 0; i < PHYS_PAGE_BYTES / 4; i++) {
        if (rp[i] != src[i]) return false;
    }
    return true;
}

// Erase + write one 512-byte slot as two physical pages.
// vA32.0 (vA27 Tier A M15 port): header page LAST. The header
// (counter + CRC) lives in the first physical page; the old order
// wrote it first, so a second-page failure on a payload of 240
// bytes or fewer left a "failed" save whose newer-counter header
// became the active record after reboot. Writing the second page
// first means any failure leaves the slot invalid or
// stale-but-older, never a failed record that wins.
bool writeSlot(uint32_t slotAddr, uint16_t firstPage)
{
    if (!writePhysPage(slotAddr + PHYS_PAGE_BYTES, firstPage + 1,
                       pageBuf + PHYS_PAGE_BYTES)) return false;
    if (!writePhysPage(slotAddr, firstPage, pageBuf)) return false;
    return true;
}
#endif

bool headerOk(const uint8_t* page, Header& h)
{
    h.magic = (uint32_t)page[0] | ((uint32_t)page[1] << 8) |
              ((uint32_t)page[2] << 16) | ((uint32_t)page[3] << 24);
    h.version = (uint16_t)page[4] | ((uint16_t)page[5] << 8);
    h.len = (uint16_t)page[6] | ((uint16_t)page[7] << 8);
    h.counter = (uint32_t)page[8] | ((uint32_t)page[9] << 8) |
                ((uint32_t)page[10] << 16) | ((uint32_t)page[11] << 24);
    h.crc32 = (uint32_t)page[12] | ((uint32_t)page[13] << 8) |
              ((uint32_t)page[14] << 16) | ((uint32_t)page[15] << 24);
    if (h.magic != MAGIC || h.version != FORMAT_VERSION) return false;
    if (h.len > PAYLOAD_MAX) return false;
    return crc32(page + HDR_BYTES, h.len) == h.crc32;
}

} // namespace (anonymous)

uint32_t crc32(const uint8_t* data, uint16_t len)
{
    uint32_t crc = 0xFFFFFFFFUL;
    for (uint16_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8; b++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320UL : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFUL;
}

bool init()
{
#ifdef SIM_M2
    activeSlot = -1;
    return false;  // host has no EFC; profiles stay RAM-only in sim
#else
    uint8_t pa[SLOT_BYTES], pb[SLOT_BYTES];
    readPage(SLOT_A_ADDR, pa);
    readPage(SLOT_B_ADDR, pb);
    Header ha, hb;
    bool oka = headerOk(pa, ha);
    bool okb = headerOk(pb, hb);
    if (oka && okb) {
        activeSlot = (hb.counter > ha.counter) ? 1 : 0;
        saveCounter = (hb.counter > ha.counter) ? hb.counter : ha.counter;
    } else if (oka) {
        activeSlot = 0;
        saveCounter = ha.counter;
    } else if (okb) {
        activeSlot = 1;
        saveCounter = hb.counter;
    } else {
        activeSlot = -1;
        saveCounter = 0;
    }
    return activeSlot >= 0;
#endif
}

bool save(const uint8_t* data, uint16_t len)
{
    if (!data || len == 0 || len > PAYLOAD_MAX) return false;
#ifdef SIM_M2
    return false;
#else
    // Write to the INACTIVE slot; it becomes active only after verify.
    int8_t target = (activeSlot == 0) ? 1 : 0;
    uint32_t addr = (target == 0) ? SLOT_A_ADDR : SLOT_B_ADDR;
    uint16_t firstPage = (target == 0) ? SLOT_A_FIRST_PAGE : SLOT_B_FIRST_PAGE;
    saveCounter++;

    for (uint16_t i = 0; i < SLOT_BYTES; i++) pageBuf[i] = 0xFF;
    pageBuf[0] = (uint8_t)(MAGIC & 0xFF);
    pageBuf[1] = (uint8_t)((MAGIC >> 8) & 0xFF);
    pageBuf[2] = (uint8_t)((MAGIC >> 16) & 0xFF);
    pageBuf[3] = (uint8_t)((MAGIC >> 24) & 0xFF);
    pageBuf[4] = (uint8_t)(FORMAT_VERSION & 0xFF);
    pageBuf[5] = (uint8_t)((FORMAT_VERSION >> 8) & 0xFF);
    pageBuf[6] = (uint8_t)(len & 0xFF);
    pageBuf[7] = (uint8_t)((len >> 8) & 0xFF);
    pageBuf[8] = (uint8_t)(saveCounter & 0xFF);
    pageBuf[9] = (uint8_t)((saveCounter >> 8) & 0xFF);
    pageBuf[10] = (uint8_t)((saveCounter >> 16) & 0xFF);
    pageBuf[11] = (uint8_t)((saveCounter >> 24) & 0xFF);
    uint32_t crc = crc32(data, len);
    pageBuf[12] = (uint8_t)(crc & 0xFF);
    pageBuf[13] = (uint8_t)((crc >> 8) & 0xFF);
    pageBuf[14] = (uint8_t)((crc >> 16) & 0xFF);
    pageBuf[15] = (uint8_t)((crc >> 24) & 0xFF);
    for (uint16_t i = 0; i < len; i++) pageBuf[HDR_BYTES + i] = data[i];

    if (!writeSlot(addr, firstPage)) {
        dbg::println(F("[flashstore] save: EFC write/verify FAILED"));
        return false;
    }
    // Re-read the header through the normal path before trusting it.
    uint8_t verify[SLOT_BYTES];
    readPage(addr, verify);
    Header h;
    if (!headerOk(verify, h)) {
        dbg::println(F("[flashstore] save: post-write CRC FAILED"));
        return false;
    }
    activeSlot = target;
    return true;
#endif
}

uint16_t load(uint8_t* out, uint16_t outCap)
{
    if (activeSlot < 0 || !out) return 0;
#ifdef SIM_M2
    return 0;
#else
    uint32_t addr = (activeSlot == 0) ? SLOT_A_ADDR : SLOT_B_ADDR;
    uint8_t page[SLOT_BYTES];
    readPage(addr, page);
    Header h;
    if (!headerOk(page, h)) return 0;
    if (h.len > outCap) return 0;
    for (uint16_t i = 0; i < h.len; i++) out[i] = page[HDR_BYTES + i];
    return h.len;
#endif
}

bool valid() { return activeSlot >= 0; }
uint32_t writes() { return saveCounter; }

} // namespace flashstore
