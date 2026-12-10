// M2 SD logging — Phase 2 (vA5.0): system/debug .log to SD.
//                  Phase 3 (vA8.0): CAN frame capture to CRTD-on-SD.
// See sdlog.h for the design notes.

#include "sdlog.h"
#include <string.h>
#include <stdio.h>

#ifndef FW_GIT_SHA
#define FW_GIT_SHA "unknown"
#endif
#ifndef FW_VERSION
#define FW_VERSION "unknown"
#endif

#ifdef SIM_M2
#include "due_can.h"   // sim shim: CAN_FRAME layout identical to can_common
#else
#include <due_can.h>   // vendored fork (lib/due_can): declares sdlog::canTapNote
#include <Arduino_Due_SD_HSMCI.h>  // vendored SD driver (lib/M2_SD_HSMCI)
#include <watchdog.h>
#endif

namespace sdlog {

// ---- Phase 3 shared: binary CAN ring entry + CRTD formatting ----
// Pure logic, identical in the hardware and SIM_M2 builds. The ring
// push is shared via canRingPush(); the drain destination (FatFs vs
// the sim RAM model) differs per branch below.

struct CanEntry {
    uint32_t tsUs;   // micros() at funnel time (32-bit; wrap-extended at drain)
    uint32_t id;
    uint8_t len;     // 0..8
    uint8_t bus;     // 1=CAN0, 2=CAN1, 3=SWCAN
    uint8_t flags;   // bit0 = TX, bit1 = extended ID, bit2 = RTR
    uint8_t data[8];
};
static_assert(sizeof(CanEntry) == 20, "CanEntry must stay 20 bytes");

constexpr uint8_t kCanFlagTx = 0x01;
constexpr uint8_t kCanFlagExt = 0x02;
constexpr uint8_t kCanFlagRtr = 0x04;  // remote-transmission-request frame
constexpr uint16_t kCanSlots = 1638;  // 1638 x 20 B = 32,760 B

// Render one CRTD line:
//   "<sec>.<usec:06> <bus> <R/T><11/29> <ID> [byte byte ...]\n"
// e.g. "4294.967295 3 R29 1FFFFFFF FF FF FF FF FF FF FF FF\n".
// ts64 = micros()-since-boot extended to 64 bit (wrap handled by the
// caller). Returns the line length excluding the NUL. buf must be
// >= 64 bytes (worst case is ~56 + margin).
size_t formatCrtdLine(char* buf, size_t bufLen, const CanEntry& e,
                       uint64_t ts64)
{
    uint32_t sec = (uint32_t)(ts64 / 1000000ULL);
    uint32_t usec = (uint32_t)(ts64 % 1000000ULL);
    bool tx = (e.flags & kCanFlagTx) != 0;
    bool ext = (e.flags & kCanFlagExt) != 0;
    int n;
    if (ext) {
        n = snprintf(buf, bufLen, "%lu.%06lu %u %c29 %08lX",
                     (unsigned long)sec, (unsigned long)usec,
                     (unsigned)e.bus, tx ? 'T' : 'R',
                     (unsigned long)(e.id & 0x1FFFFFFFUL));
    } else {
        n = snprintf(buf, bufLen, "%lu.%06lu %u %c11 %03lX",
                     (unsigned long)sec, (unsigned long)usec,
                     (unsigned)e.bus, tx ? 'T' : 'R',
                     (unsigned long)(e.id & 0x7FFUL));
    }
    if (n <= 0) { if (bufLen > 0) buf[0] = '\0'; return 0; }
    for (uint8_t i = 0; i < e.len && (size_t)n < bufLen - 4; i++) {
        int m = snprintf(buf + n, bufLen - (size_t)n, " %02X", e.data[i]);
        if (m <= 0) break;
        n += m;
    }
    if ((size_t)n < bufLen - 1) { buf[n++] = '\n'; buf[n] = '\0'; }
    return (size_t)n;
}

// CBC header comment written first on every CAN file open (and
// printed first by the sim `sdlog candump` peek). States the bus map
// and the timestamp basis explicitly so no reader mistakes the stamps
// for wall-clock or wire time. Returns bytes excluding the NUL,
// clamped to bufLen - 1 (the header must never over-read the buffer
// even if a long FW_VERSION/FW_GIT_SHA ever pushes it past kCbcHdrLen).
constexpr size_t kCbcHdrLen = 768;
size_t formatCbcHeader(char* buf, size_t bufLen)
{
    int n = snprintf(buf, bufLen,
        "# CRTD capture: M2-SuperB %s %s\n"
        "# CBC bus map: 1=CAN0 2=CAN1 3=SWCAN; R=RX T=TX; 11/29 = ID bit length\n"
        "# timestamps = seconds since boot (micros(), 64-bit wrap-extended); "
        "RX stamp = funnel-drain time (not ISR mailbox time); "
        "TX stamp = sendFrame() queue time (not bus arbitration time)\n"
        "# format: <sec>.<usec:06> <bus> <R|T><11|29> <ID hex> [data bytes hex...]; "
        "file is CRTD text - rename to .crtd for SavvyCAN\n"
        "# note: RTR frames appear as 0-length data lines (RTR bit is stored "
        "in the entry flags but not rendered - CRTD has no RTR marker)\n",
        FW_VERSION, FW_GIT_SHA);
    if (n <= 0) { if (bufLen > 0) buf[0] = '\0'; return 0; }
    size_t w = (size_t)n;
    return (w < bufLen) ? w : bufLen - 1;
}

// Shared ring push: overwrite-oldest with a drop counter (never
// silent). Main-loop context only. ~2 instructions when not
// capturing (the flag check) — the anti-goal "no wasted cycles"
// holds on the tap path.
inline void canRingPush(CanEntry* ring, uint16_t& head, uint16_t& count,
                        uint32_t& frames, uint32_t& drops,
                        uint8_t bus, bool isTx, const CAN_FRAME* f,
                        uint32_t tsUs, bool capturing)
{
    if (!capturing || f == nullptr) return;
    CanEntry& e = ring[head];
    e.tsUs = tsUs;
    e.id = f->id;
    e.len = (f->length > 8) ? 8 : f->length;
    e.bus = bus;
    e.flags = (uint8_t)((isTx ? kCanFlagTx : 0) |
                        (f->extended ? kCanFlagExt : 0) |
                        (f->rtr ? kCanFlagRtr : 0));
    memcpy(e.data, f->data.bytes, e.len);
    head = (uint16_t)((head + 1) % kCanSlots);
    frames++;
    if (count < kCanSlots) {
        count++;
    } else {
        drops++;  // overwrite oldest (ring keeps most recent)
    }
}

// Drain-side micros() wrap extension, driven by the LIVE clock —
// deliberately NOT chained on entry stamps. The entry-chained form
// ("at most one wrap can occur between consecutive entries") is
// false across idle gaps: after a silent gap spanning >=2 wraps
// (zero CAN traffic for >~143 min), one extend() call advances the
// epoch by only one wrap, so every later timestamp is silently
// understated by whole 71.6-min wraps. The live clock fixes it:
// tick() samples micros() every main-loop pass, so the epoch can
// never miss a wrap, and each entry is placed against the current
// epoch — pulled back one wrap only if it would otherwise land more
// than half a wrap period in the future (i.e. it was stamped just
// before a wrap the sampler hadn't seen yet; belt-and-suspenders,
// since the drain samples too). Residual limit (fundamental to
// 32-bit stamps, not this code): an entry older than one full wrap
// period still sitting in the ring is ambiguous — unreachable in
// practice (needs <0.38 fps sustained for 71.6 min without the ring
// overwriting it).
struct WrapClock {
    uint32_t lastRaw = 0;
    uint64_t epoch = 0;
    bool have = false;
    // Call with the live clock as often as practical (tick() does it
    // every pass). Never misses a wrap, even with zero traffic.
    void sample(uint32_t now) {
        if (have && now < lastRaw) epoch += 0x100000000ULL;
        lastRaw = now;
        have = true;
    }
    // Extend a 32-bit entry stamp to 64 bit against the current epoch.
    uint64_t extend(uint32_t tsUs, uint32_t now) {
        sample(now);
        uint64_t t = epoch | tsUs;
        uint64_t now64 = epoch | now;
        if (t > now64 && (t - now64) > 0x80000000ULL) t -= 0x100000000ULL;
        return t;
    }
};

#ifdef SIM_M2

// Sim stub: no SD hardware on the host build. Same API, same counters;
// events queue in RAM but never reach a file. status() prints the same
// line labels as the hardware build so one test parses both.
//
// Phase 3 (vA8.0): same binary CAN ring + CRTD formatter as hardware,
// draining into a RAM file model (names, byte counts, rotation,
// keep-N pruning) so sim/tests/test_sdlog_can.py can pin the
// ring/format/drain/prune contract. The FatFs wiring (scan, f_write,
// f_sync) is hardware-only and review-verified. SIM_M2-only console
// test hooks (declared in sdlog.h) drive the tap directly:
//   sdlog cannote <bus 1..3> <r|t> <idHex> <ext 0|1> <len 0..8> <dataHex>
//   sdlog canflood <n>        push n synthetic frames (fast ring-fill)
//   sdlog candump             print CBC header + ring as CRTD (peek, non-consuming)
//   sdlog candrain            drain ring into the RAM file model
//   sdlog canfiles            list RAM file names
//   sdlog canopen             force a new simulated CAN file (numbering + prune)
//   sdlog evdump              print queued event lines (peek, non-consuming)
//   sdlog canrotsize <bytes>  sim-only rotation threshold (default 10 MB)

namespace {

constexpr uint8_t kQueueSlots = 32;
constexpr uint16_t kLineLen = 256;  // incl. NUL

char slots_[kQueueSlots][kLineLen];
uint8_t head_ = 0;   // next write slot
uint8_t count_ = 0;  // buffered lines
bool capturing_ = true;

uint32_t eventsQueued_ = 0;
uint32_t eventsDropped_ = 0;

// vA6.0: ignore-CD flag (RAM mirror of the hardware behavior; no SD
// hardware on host, so mount() still returns false).
bool ignoreCd_ = false;

// ---- Phase 3 stub state ----
CanEntry canRing_[kCanSlots];
uint16_t canHead_ = 0;   // next write slot
uint16_t canCount_ = 0;  // buffered frames
uint32_t canFrames_ = 0;
uint32_t canDrops_ = 0;
uint32_t canPruned_ = 0;
uint32_t canBytes_ = 0;       // bytes "written" to RAM files (this session)
uint32_t canFilesOpened_ = 0;
WrapClock drainWrap_;          // persistent across drains, like hardware

// RAM "card": CAN file names oldest-first; rotation threshold is
// sim-only and adjustable (default = the hardware 10 MB).
char simCanFiles_[32][13];
uint8_t simCanFileCount_ = 0;
char simCanCur_[13] = "";      // "" = no file open
uint32_t simCanCurBytes_ = 0;
uint32_t simRotBytes_ = 10UL * 1024UL * 1024UL;

void simCanOpen()
{
    // numbering: one past the highest existing in the RAM model
    // (mirrors the hardware "scan once per mount, cache" rule; the
    // RAM scan is free so it runs per open here)
    uint32_t mx = 0;
    for (uint8_t i = 0; i < simCanFileCount_; i++) {
        uint32_t v = (uint32_t)atoi(simCanFiles_[i] + 3);  // "CAN%05d.CRD"
        if (v > mx) mx = v;
    }
    if (simCanFileCount_ >= 32) return;  // RAM model cap (unreachable in tests)
    snprintf(simCanCur_, sizeof(simCanCur_), "CAN%05lu.CRD",
             (unsigned long)(mx + 1));
    snprintf(simCanFiles_[simCanFileCount_++], sizeof(simCanFiles_[0]), "%s", simCanCur_);
    canFilesOpened_++;
    // CBC header goes "to the file" first (mirrors hardware), counted
    // in bytes like any other write.
    char hdr[kCbcHdrLen];
    size_t hlen = formatCbcHeader(hdr, sizeof(hdr));
    simCanCurBytes_ = (uint32_t)hlen;
    canBytes_ += (uint32_t)hlen;
    // keep-N pruning on the RAM model (same rule as hardware
    // pruneSeries: delete oldest beyond kKeepN).
    uint16_t del = pruneDeleteCount(simCanFileCount_, kKeepN);
    for (uint16_t i = 0; i < del; i++) {
        for (uint8_t j = 0; j + 1 < simCanFileCount_; j++)
            snprintf(simCanFiles_[j], sizeof(simCanFiles_[0]), "%s", simCanFiles_[j + 1]);
        simCanFileCount_--;
        canPruned_++;
    }
}

} // namespace

bool cardPresent() { return ignoreCd_; }
bool ignoreCd() { return ignoreCd_; }
void setIgnoreCd(bool ignore) { ignoreCd_ = ignore; }
bool mounted() { return false; }
bool mount() { return false; }
void unmount() {}
bool smokeTest() { return false; }

bool start() { capturing_ = true; return false; }  // no card on host
void stop() { capturing_ = false; }
bool capturing() { return capturing_; }

void event(const char* msg)
{
    if (!capturing_ || msg == nullptr) return;
    char* dst = slots_[head_];
    // Stored lines carry their own "\n" terminator (drain writes the
    // stored string verbatim). If snprintf truncates, mark it so a cut
    // line is never mistaken for whole.
    int needed = snprintf(dst, kLineLen, "[%lu] %s\n",
                          (unsigned long)millis(), msg);
    if (needed >= (int)kLineLen) {
        dst[kLineLen - 5] = '.';
        dst[kLineLen - 4] = '.';
        dst[kLineLen - 3] = '.';
        dst[kLineLen - 2] = '\n';
        dst[kLineLen - 1] = '\0';
    }
    head_ = (uint8_t)((head_ + 1) % kQueueSlots);
    eventsQueued_++;
    if (count_ < kQueueSlots) {
        count_++;
    } else {
        eventsDropped_++;  // overwrite oldest
    }
}

void tick() {}  // no card, no file on host (CAN drain is explicit: `sdlog candrain`)

void canTapNote(uint8_t bus, bool isTx, const CAN_FRAME* f, uint32_t tsUs)
{
    canRingPush(canRing_, canHead_, canCount_, canFrames_, canDrops_,
                bus, isTx, f, tsUs, capturing_);
}

// --- SIM_M2-only test hooks (see sdlog.h) ---

void canTestDump()
{
    // Peek: CBC header + ring oldest->newest as CRTD, non-consuming.
    // The wrap extender is LOCAL here (a peek must not disturb the
    // drain's persistent epoch state).
    char hdr[kCbcHdrLen];
    size_t hlen = formatCbcHeader(hdr, sizeof(hdr));
    SerialUSB.write((const uint8_t*)hdr, hlen);
    WrapClock w;
    char line[64];
    for (uint16_t i = 0; i < canCount_; i++) {
        uint16_t slot =
            (uint16_t)((canHead_ + kCanSlots - canCount_ + i) % kCanSlots);
        size_t n = formatCrtdLine(line, sizeof(line), canRing_[slot],
                                  w.extend(canRing_[slot].tsUs, micros()));
        SerialUSB.write((const uint8_t*)line, n);
    }
}

void evTestDump()
{
    // Peek: event queue oldest->newest, one line each, non-consuming
    // (D-F1: lets sim tests assert the SD-bound dbg:: lines with
    // `debug off` — the always-on SD mirror is the property under
    // test, not the gated USB view).
    for (uint8_t i = 0; i < count_; i++) {
        uint8_t slot = (uint8_t)((head_ + kQueueSlots - count_ + i) % kQueueSlots);
        SerialUSB.println(slots_[slot]);
    }
}

void canTestDrain()
{
    // Drain the ring into the RAM file model (mirrors the hardware
    // drainCanRing: format at drain, rotation at the threshold).
    // Content is discarded; the model counts bytes only.
    if (simCanCur_[0] == '\0') simCanOpen();
    if (simCanCur_[0] == '\0') return;  // model cap hit (unreachable)
    char line[64];
    while (canCount_ > 0) {
        uint16_t tail =
            (uint16_t)((canHead_ + kCanSlots - canCount_) % kCanSlots);
        size_t n = formatCrtdLine(line, sizeof(line), canRing_[tail],
                                  drainWrap_.extend(canRing_[tail].tsUs,
                                                    micros()));
        (void)n;
        simCanCurBytes_ += (uint32_t)n;
        canBytes_ += (uint32_t)n;
        canCount_--;
        // Rotate while over the threshold. The 32-file RAM model cap
        // can make simCanOpen() a no-op — break instead of spinning.
        while (simCanCurBytes_ >= simRotBytes_) {
            simCanOpen();
            if (simCanCur_[0] == '\0') break;
        }
    }
}

void canTestList()
{
    for (uint8_t i = 0; i < simCanFileCount_; i++) {
        SerialUSB.print(F("CANFILE "));
        SerialUSB.println(simCanFiles_[i]);
    }
    SerialUSB.print(F("CANFILE count="));
    SerialUSB.println(simCanFileCount_);
}

void canTestOpen()
{
    simCanOpen();
}

void canTestRotSize(uint32_t bytes)
{
    if (bytes >= 64) simRotBytes_ = bytes;  // degenerate sizes rejected
}

void canTestFlood(uint16_t n)
{
    // Push n synthetic frames (deterministic IDs) for fast ring-fill /
    // drop-count tests. Honors the capturing gate like canTapNote.
    CAN_FRAME f;
    for (uint16_t i = 0; i < n; i++) {
        f.id = 0x100 + (uint32_t)(i & 0x7FF);
        f.extended = 0;
        f.length = 8;
        for (uint8_t b = 0; b < 8; b++) f.data.bytes[b] = (uint8_t)(i + b);
        f.rtr = 0;
        canRingPush(canRing_, canHead_, canCount_, canFrames_, canDrops_,
                    1, (i & 1) != 0, &f, micros(), capturing_);
    }
}

void status()
{
    SerialUSB.print(F("SD card: "));
    SerialUSB.println(cardPresent() ? F("present") : F("absent"));
    SerialUSB.print(F("SD ignore CD: "));
    SerialUSB.println(ignoreCd_ ? F("on") : F("off"));
    SerialUSB.println(F("SD mounted: no"));
    SerialUSB.println(F("SD mount attempts/failures: 0/0"));
    SerialUSB.println(F("SD write failures: 0"));
    SerialUSB.print(F("SD logging: "));
    SerialUSB.println(capturing_ ? F("on") : F("off"));
    SerialUSB.println(F("SD log file: none"));
    SerialUSB.print(F("SD events: queued="));
    SerialUSB.print(eventsQueued_);
    SerialUSB.print(F(" dropped="));
    SerialUSB.print(eventsDropped_);
    SerialUSB.println(F(" written=0 bytes=0 syncs=0 openStreak=0"));
    SerialUSB.print(F("SD events pending: "));
    SerialUSB.println(count_);
    // vA8.0: same CAN line labels as the hardware build.
    SerialUSB.print(F("SD CAN: frames="));
    SerialUSB.print(canFrames_);
    SerialUSB.print(F(" dropped="));
    SerialUSB.print(canDrops_);
    SerialUSB.print(F(" pruned="));
    SerialUSB.print(canPruned_);
    SerialUSB.print(F(" files="));
    SerialUSB.print(canFilesOpened_);
    SerialUSB.print(F(" bytes="));
    SerialUSB.println(canBytes_);
    SerialUSB.print(F("SD CAN file: "));
    if (simCanCur_[0] != '\0') SerialUSB.println(simCanCur_);
    else SerialUSB.println(F("none"));
    SerialUSB.print(F("SD CAN pending: "));
    SerialUSB.println(canCount_);
}

uint32_t mountAttempts() { return 0; }
uint32_t mountFailures() { return 0; }
uint32_t writeFailures() { return 0; }
uint32_t eventsQueued() { return eventsQueued_; }
uint32_t eventsDropped() { return eventsDropped_; }
uint32_t eventsWritten() { return 0; }
uint32_t bytesWritten() { return 0; }
uint32_t syncs() { return 0; }
uint16_t pending() { return count_; }
const char* currentFile() { return ""; }

uint32_t canFrames() { return canFrames_; }
uint32_t canDrops() { return canDrops_; }
uint32_t canPruned() { return canPruned_; }
uint32_t canFiles() { return canFilesOpened_; }
uint32_t canBytes() { return canBytes_; }
uint16_t canPending() { return canCount_; }
const char* currentCanFile() { return simCanCur_; }

#else // real hardware

namespace {

constexpr uint8_t kSdSwPin = 36;  // SD_SW, PC30, inserted = LOW
constexpr char kTestFile[] = "SDTEST.TXT";

constexpr uint8_t kQueueSlots = 32;
constexpr uint16_t kLineLen = 256;  // incl. NUL (8KB ring)
constexpr uint32_t kMaxFileBytes = 10UL * 1024UL * 1024UL;  // 10 MB rotation
constexpr uint8_t kSyncLines = 32;
constexpr uint32_t kSyncIntervalMs = 1000;
constexpr uint8_t kDrainPerTick = 32;
constexpr uint32_t kDrainBudgetMs = 5;  // time budget per tick (see drain)
constexpr uint32_t kMaxLogIndex = 99999;  // LOGnnnnn.LOG / CANnnnnn.CRD, 5 digits
constexpr uint32_t kDebounceMs = 50;  // SD_SW switch-bounce guard
constexpr uint32_t kOpenRetryMs = 1000;  // failed-open backoff
constexpr uint8_t kMaxOpenRetries = 5;  // then stop until reinsert/console

// vA8.0 (SD Phase 3): CAN drain budget per tick() — <=4 KB written OR
// ~5 ms, whichever first (same time-box philosophy as the LOG drain,
// rescaled for CAN volume). f_sync when 1 s elapsed since the last
// sync OR >=256 KB written since the last sync.
constexpr uint32_t kCanDrainBytes = 4096;
constexpr uint32_t kCanDrainMs = 5;
constexpr uint32_t kCanSyncBytes = 256UL * 1024UL;

bool mounted_ = false;
uint32_t mountAttempts_ = 0;
uint32_t mountFailures_ = 0;
uint32_t writeFailures_ = 0;

// vA6.0: ignore-CD flag. When true, cardPresent() returns true without
// touching pinMode, and the driver skips its CD check
// (sd_mmc_set_ignore_cd). Persisted in Profile.reserved bit 0.
bool ignoreCd_ = false;

// vA6.0: mount retry (flaky Init: UNUSABLE sometimes, retry succeeds).
constexpr uint8_t kMountRetries = 3;
constexpr uint32_t kMountRetryGapMs = 100;

bool capturing_ = true;  // always-on from boot
FileStore logFile_;
bool logOpen_ = false;
char fileName_[13] = "";  // 8.3 + NUL
uint32_t fileIndex_ = 0;
uint32_t fileBytes_ = 0;  // bytes written to the current file
uint32_t lastSyncMs_ = 0;
uint32_t lastFlushAttemptMs_ = 0;
uint32_t linesSinceSync_ = 0;

// LOG-number cache: scanned once per mount, incremented on each
// successful open. Re-scanning on every open/rotation would run a full
// root readdir each time (see openLogFile).
uint32_t nextLogIndex_ = 0;
bool nextIndexValid_ = false;

// Failed-open backoff (B2): open attempts are gated to one per second
// and give up after kMaxOpenRetries consecutive failures, until card
// reinsert or console `sdlog start` / `sdlog mount`.
uint32_t lastOpenAttemptMs_ = 0;
uint8_t openFailStreak_ = 0;

char slots_[kQueueSlots][kLineLen];
uint8_t head_ = 0;   // next write slot
uint8_t count_ = 0;  // buffered lines

uint32_t eventsQueued_ = 0;
uint32_t eventsDropped_ = 0;
uint32_t eventsWritten_ = 0;
uint32_t bytesWritten_ = 0;
uint32_t syncs_ = 0;

bool lastCardPresent_ = false;  // debounced state
bool lastRawPresent_ = false;   // raw pin, for debounce
uint32_t lastRawChangeMs_ = 0;

// ---- vA9.0: bounded background mount retry ----
// The edge detector misses two cases: (1) the boot edge fires while
// the SD card is still powering up (Init loses the race — 3 tries x
// 100 ms is not always enough); (2) a card inserted late with
// ignore-CD on generates no edge at all. Retry the mount on a
// backoff (30 s, 60 s, 120 s, 240 s, then every 8 min) until mounted.
// Cost only accrues while unmounted: one ~3 s worst-case Init block
// per gap. Explicit unmount() DISARMS the retry (documented contract:
// remount via `sdlog mount`/`start` — auto-remounting a half-pulled
// card would risk FAT corruption); insert/remove edges and manual
// start()/mount re-arm it.
constexpr uint32_t kMountBgGapMs = 30000;     // base retry gap
// Backoff: 30 s, 60 s, 120 s, 240 s, then every 8 min (shift capped
// at 4 below, so no overflow and no separate cap constant needed).
uint8_t mountBgFails_ = 0;        // consecutive bg failures (backoff)
uint32_t lastMountBgMs_ = 0;       // last bg mount attempt
bool mountBgArmed_ = true;        // cleared by explicit unmount()

// ---- vA8.0 (SD Phase 3): CAN frame capture ----

CanEntry canRing_[kCanSlots];  // 1638 x 20 B = 32,760 B
uint16_t canHead_ = 0;   // next write slot
uint16_t canCount_ = 0;  // buffered frames

uint32_t canFrames_ = 0;       // frames ever pushed to the CAN ring
uint32_t canDrops_ = 0;        // frames lost to ring overwrite (never silent)
uint32_t canPruned_ = 0;       // old CAN*.CRD / LOG*.LOG deleted by keep-N
uint32_t canBytes_ = 0;        // bytes written to CAN files (this session)
uint32_t canFilesOpened_ = 0;  // CAN files opened (this session)

FileStore canFile_;
bool canOpen_ = false;
char canFileName_[13] = "";  // 8.3 + NUL
uint32_t canFileIndex_ = 0;   // index of the open CAN file (never pruned)
uint32_t canFileBytes_ = 0;   // bytes written to the current CAN file
uint32_t canBytesSinceSync_ = 0;
uint32_t lastCanSyncMs_ = 0;
uint32_t lastCanFlushAttemptMs_ = 0;

// CAN-number cache: same once-per-mount rule as the LOG numbers.
uint32_t nextCanIndex_ = 0;
bool nextCanIndexValid_ = false;

// CAN open-failure backoff: independent streak from the LOG path,
// sharing the 1/s open gate, so a sick path on one file can't wedge
// the other's backoff.
uint8_t canOpenStreak_ = 0;

// Drain-side micros() wrap extension (persistent across ticks: a
// 32-bit wrap can span drain calls).
WrapClock canDrainWrap_;

void closeCanFile(bool flush)
{
    if (!canOpen_) return;
    // flush=false on the removal / failure paths: flushing to a gone
    // or dead card is futile I/O that only inflates writeFailures_.
    if (flush && !canFile_.Flush()) writeFailures_++;
    canFile_.Close();
    canOpen_ = false;
    canFileName_[0] = '\0';
    canFileIndex_ = 0;
}

void closeLogFile(bool flush)
{
    if (!logOpen_) return;
    // flush=false on the removal / failure paths: flushing to a gone
    // or dead card is futile I/O that only inflates writeFailures_.
    if (flush && !logFile_.Flush()) writeFailures_++;
    logFile_.Close();
    logOpen_ = false;
    fileName_[0] = '\0';
    fileIndex_ = 0;
}

// Halt logging after a mid-file write/sync failure: the card may have
// been swapped (see sdlog.h — the present pin cannot distinguish a
// swap from continuous presence if tick missed the absent window), so
// limit further writes to a possibly-stale volume. The halt triggers
// only after a failure, so it cannot prevent a first misdirected
// write. The halt event queues and is written to the next file after
// re-mount. Restart via card reinsert or console
// `sdlog start` / `sdlog mount`.
void haltLogging(const char* reason)
{
    closeLogFile(false);
    closeCanFile(false);  // vA8.0: the halt covers both files
    mounted_ = false;
    nextIndexValid_ = false;
    nextCanIndexValid_ = false;
    openFailStreak_ = 0;
    canOpenStreak_ = 0;
    event(reason);
}

// Scan the root for <prefix>nnnnn<ext> files (e.g. "LOG"+".LOG",
// "CAN"+".CRD"), collecting indices into out[] (cap entries).
// Returns the number collected (may hit the cap).
//
// Driver quirk (B1): the vendored driver's FindFirst/FindNext only
// copy the entry name into FileInfo.fileName when fileName[0] == 0
// (Arduino_Due_SD_HSMCI.cpp), and with _USE_LFN 0 FatFs never fills
// the LFN buffer — so without zero-init + a reset before every
// FindNext, the scan reads uninitialized/stale names. The reset below
// works around the driver without touching the vendored fork.
uint16_t scanSeries(const char* prefix, const char* ext,
                    uint32_t* out, uint16_t cap)
{
    uint16_t n = 0;
    FileInfo fi{};
    if (!SD.FindFirst("/", fi)) return 0;
    size_t pl = strlen(prefix);
    size_t el = strlen(ext);
    for (;;) {
        if (!fi.isDirectory && n < cap) {
            const char* nm = fi.fileName;
            if (strlen(nm) == pl + 5 + el && memcmp(nm, prefix, pl) == 0 &&
                memcmp(nm + pl + 5, ext, el) == 0) {
                bool digits = true;
                for (uint8_t i = 0; i < 5; i++)
                    if (nm[pl + i] < '0' || nm[pl + i] > '9') digits = false;
                if (digits) out[n++] = (uint32_t)atoi(nm + pl);
            }
        }
        fi.fileName[0] = '\0';  // B1: force FindNext to refresh the name
        if (!SD.FindNext(fi)) break;
    }
    return n;
}

uint32_t scanMaxIndex(const char* prefix, const char* ext)
{
    uint32_t idx[64];
    uint16_t n = scanSeries(prefix, ext, idx, 64);
    uint32_t mx = 0;
    for (uint16_t i = 0; i < n; i++)
        if (idx[i] > mx) mx = idx[i];
    return mx;
}

// keep-N pruning (vA8.0): delete the oldest files of a series so at
// most kKeepN remain. protectIdx (the just-opened file) is never
// deleted — belt-and-braces, since numbering makes it the newest
// anyway. Deletions count into canPruned_ (never silent); a failed
// delete counts into writeFailures_.
void pruneSeries(const char* prefix, const char* ext, uint32_t protectIdx)
{
    uint32_t idx[64];
    uint16_t n = scanSeries(prefix, ext, idx, 64);
    uint16_t del = pruneDeleteCount(n, kKeepN);
    if (del == 0) return;
    // insertion sort ascending (n <= 64, tiny)
    for (uint16_t i = 1; i < n; i++) {
        uint32_t v = idx[i];
        uint16_t j = i;
        while (j > 0 && idx[j - 1] > v) { idx[j] = idx[j - 1]; j--; }
        idx[j] = v;
    }
    char name[13];
    for (uint16_t i = 0; i < del; i++) {
        if (idx[i] == protectIdx) continue;
        snprintf(name, sizeof(name), "%s%05lu%s", prefix,
                 (unsigned long)idx[i], ext);
        if (SD.Delete("/", name)) canPruned_++;
        else writeFailures_++;
    }
}

void noteOpenFailure()
{
    openFailStreak_++;
    // One visible line per failure streak (not per retry) so the gap
    // is recorded without spamming the queue.
    if (openFailStreak_ == 1) event("SD log open failed");
}

void canNoteOpenFailure()
{
    canOpenStreak_++;
    // One visible line per failure streak (not per retry).
    if (canOpenStreak_ == 1) event("SD CAN open failed");
}

bool openLogFile()
{
    if (logOpen_) return true;
    if (!mounted_) return false;
    lastOpenAttemptMs_ = millis();
    if (!nextIndexValid_) {
        nextLogIndex_ = scanMaxIndex("LOG", ".LOG") + 1;
        nextIndexValid_ = true;
    }
    uint32_t idx = nextLogIndex_;
    if (idx > kMaxLogIndex) {
        // 99999 sessions: effectively unreachable. Fail loudly rather
        // than wrapping and appending to an ancient file.
        writeFailures_++;
        noteOpenFailure();
        return false;
    }
    snprintf(fileName_, sizeof(fileName_), "LOG%05lu.LOG",
             (unsigned long)idx);
    if (!logFile_.Open("/", fileName_, true)) {
        writeFailures_++;
        fileName_[0] = '\0';
        noteOpenFailure();
        return false;
    }
    // Open() is FA_OPEN_ALWAYS (pointer at 0 on an existing file):
    // GoToEnd() gives append semantics so even a number collision can
    // never overwrite. Fresh files are the normal case; this is the
    // belt-and-braces for collisions.
    logFile_.GoToEnd();
    fileBytes_ = logFile_.Position();
    logOpen_ = true;
    fileIndex_ = idx;
    nextLogIndex_ = idx + 1;  // advance only on success (no gaps)
    linesSinceSync_ = 0;
    lastSyncMs_ = millis();
    lastFlushAttemptMs_ = millis();
    openFailStreak_ = 0;
    // Header goes DIRECTLY to the new file (bypasses the queue), so it
    // is always the first line of its file and never displaces a
    // queued event on open-with-full-ring (S7).
    char hdr[160];
    snprintf(hdr, sizeof(hdr), "SD log opened %s (M2-SuperB %s %s)\n",
             fileName_, FW_VERSION, FW_GIT_SHA);
    size_t hlen = strlen(hdr);
    if (!logFile_.Write(hdr, (unsigned int)hlen)) {
        writeFailures_++;
        haltLogging("SD write failed, logging halted - reinsert card or sdlog start");
        return false;
    }
    fileBytes_ += (uint32_t)hlen;
    bytesWritten_ += (uint32_t)hlen;
    eventsWritten_++;
    // vA8.0: keep-N pruning applies to LOG*.LOG too (Phase 2 did no
    // deletion; CAN volume makes card-fill a real concern now).
    pruneSeries("LOG", ".LOG", fileIndex_);
    return true;
}

bool openCanFile()
{
    if (canOpen_) return true;
    if (!mounted_) return false;
    if (!nextCanIndexValid_) {
        nextCanIndex_ = scanMaxIndex("CAN", ".CRD") + 1;
        nextCanIndexValid_ = true;
    }
    uint32_t idx = nextCanIndex_;
    if (idx > kMaxLogIndex) {
        // 99999 sessions: effectively unreachable. Fail loudly rather
        // than wrapping and appending to an ancient file.
        writeFailures_++;
        canNoteOpenFailure();
        return false;
    }
    // 8.3 (FatFs _USE_LFN is 0): CANnnnnn.CRD. The file IS CRTD text
    // (see the CBC header); rename to .crtd on the PC for SavvyCAN.
    snprintf(canFileName_, sizeof(canFileName_), "CAN%05lu.CRD",
             (unsigned long)idx);
    if (!canFile_.Open("/", canFileName_, true)) {
        writeFailures_++;
        canFileName_[0] = '\0';
        canNoteOpenFailure();
        return false;
    }
    // FA_OPEN_ALWAYS + GoToEnd(): append semantics, same
    // belt-and-braces as the LOG path.
    canFile_.GoToEnd();
    canFileBytes_ = canFile_.Position();
    canOpen_ = true;
    canFileIndex_ = idx;
    nextCanIndex_ = idx + 1;  // advance only on success (no gaps)
    canBytesSinceSync_ = 0;
    lastCanSyncMs_ = millis();
    lastCanFlushAttemptMs_ = millis();
    canOpenStreak_ = 0;
    canFilesOpened_++;
    // CBC header goes DIRECTLY to the new file (bypasses the ring),
    // so it is always first and never displaces a queued frame.
    char hdr[kCbcHdrLen];
    size_t hlen = formatCbcHeader(hdr, sizeof(hdr));
    if (!canFile_.Write(hdr, (unsigned int)hlen)) {
        writeFailures_++;
        haltLogging("SD CAN write failed, logging halted - reinsert card or sdlog start");
        return false;
    }
    canFileBytes_ += (uint32_t)hlen;
    canBytes_ += (uint32_t)hlen;
    // keep-N pruning (vA8.0): cap the series at kKeepN files (100 MB
    // at 10 MB/file, FAT32-safe).
    pruneSeries("CAN", ".CRD", canFileIndex_);
    return true;
}

void drainQueue()
{
    if (!logOpen_) return;
    // Bounded by count AND time: a single card-erase stall can block
    // one Write for ~100 ms (hardware property, not preemptible), but
    // the budget stops us ISSUING more writes past ~5 ms, so a
    // multi-write drain never starves the main loop (CAN RX polling).
    // A single erase stall can still block ~100 ms.
    uint32_t drainStart = millis();
    uint8_t drained = 0;
    while (count_ > 0 && drained < kDrainPerTick &&
           (millis() - drainStart) < kDrainBudgetMs) {
        uint8_t tail = (uint8_t)((head_ + kQueueSlots - count_) % kQueueSlots);
        const char* line = slots_[tail];
        size_t len = strlen(line);
        if (!logFile_.Write(line, (unsigned int)len)) {
            writeFailures_++;
            haltLogging("SD write failed, logging halted - reinsert card or sdlog start");
            break;  // line stays queued (unless the ring was full, in
                    // which case the halt event overwrote this oldest
                    // line itself — counted as a drop); written to the
                    // next file after re-mount
        }
        count_--;
        eventsWritten_++;
        bytesWritten_ += (uint32_t)len;
        fileBytes_ += (uint32_t)len;
        linesSinceSync_++;
        drained++;
        if (fileBytes_ >= kMaxFileBytes) {
            closeLogFile(true);  // card present: flush the tail
            if (!openLogFile()) break;  // remaining lines stay queued
        }
    }
}

void drainCanRing()
{
    if (!canOpen_) return;
    // Bounded by bytes AND time: same philosophy as drainQueue,
    // rescaled for CAN volume (<=4 KB or ~5 ms per tick). Formatting
    // happens HERE (not at enqueue), so the per-frame tap cost stays
    // at the ring push.
    uint32_t drainStart = millis();
    uint32_t written = 0;
    char line[64];
    while (canCount_ > 0 && written < kCanDrainBytes &&
           (millis() - drainStart) < kCanDrainMs) {
        uint16_t tail =
            (uint16_t)((canHead_ + kCanSlots - canCount_) % kCanSlots);
        const CanEntry& e = canRing_[tail];
        size_t n = formatCrtdLine(line, sizeof(line), e,
                                  canDrainWrap_.extend(e.tsUs, micros()));
        if (!canFile_.Write(line, (unsigned int)n)) {
            writeFailures_++;
            haltLogging("SD CAN write failed, logging halted - reinsert card or sdlog start");
            break;  // frame stays queued; written to the next file
                    // after re-mount
        }
        canCount_--;
        canBytes_ += (uint32_t)n;
        canFileBytes_ += (uint32_t)n;
        canBytesSinceSync_ += (uint32_t)n;
        written += (uint32_t)n;
        if (canFileBytes_ >= kMaxFileBytes) {
            closeCanFile(true);  // card present: flush the tail
            if (!openCanFile()) break;  // remaining frames stay queued
        }
    }
}

void maybeSync()
{
    // LOG sync (Phase 2 policy, unchanged).
    if (logOpen_ && linesSinceSync_ > 0) {
        bool due = (linesSinceSync_ >= kSyncLines) ||
                   ((millis() - lastSyncMs_) >= kSyncIntervalMs);
        if (due && (millis() - lastFlushAttemptMs_) >= kSyncIntervalMs) {
            // Rate-limit attempts (incl. failures): a persistently
            // failing Flush is retried at most once per second, not
            // every tick.
            lastFlushAttemptMs_ = millis();
            if (!logFile_.Flush()) {
                writeFailures_++;
                haltLogging("SD sync failed, logging halted - reinsert card or sdlog start");
                return;
            }
            syncs_++;
            linesSinceSync_ = 0;
            lastSyncMs_ = millis();
        }
    }
    // CAN sync (vA8.0): f_sync when 1 s has elapsed since the last
    // sync OR >=256 KB written since the last sync. Power-loss tail
    // is therefore bounded to ~1 s + ~256 KB of frames — stated, not
    // hidden. Synced AFTER the LOG file (never interleaved
    // mid-cluster).
    if (canOpen_ && canBytesSinceSync_ > 0) {
        bool due = (canBytesSinceSync_ >= kCanSyncBytes) ||
                   ((millis() - lastCanSyncMs_) >= kSyncIntervalMs);
        if (due && (millis() - lastCanFlushAttemptMs_) >= kSyncIntervalMs) {
            lastCanFlushAttemptMs_ = millis();
            if (!canFile_.Flush()) {
                writeFailures_++;
                haltLogging("SD CAN sync failed, logging halted - reinsert card or sdlog start");
                return;
            }
            syncs_++;
            canBytesSinceSync_ = 0;
            lastCanSyncMs_ = millis();
        }
    }
}

} // namespace

void canTapNote(uint8_t bus, bool isTx, const CAN_FRAME* f, uint32_t tsUs)
{
    canRingPush(canRing_, canHead_, canCount_, canFrames_, canDrops_,
                bus, isTx, f, tsUs, capturing_);
}

bool cardPresent()
{
    // vA6.0: ignore-CD — never touch pinMode (the pin may be stuck
    // HIGH on a broken-switch board); treat as present.
    if (ignoreCd_) return true;
    pinMode(kSdSwPin, INPUT_PULLUP);
    return digitalRead(kSdSwPin) == LOW;
}

bool ignoreCd() { return ignoreCd_; }

void setIgnoreCd(bool ignore)
{
    ignoreCd_ = ignore;
    // Mirror into the driver so sd_mmc_select_slot() skips its CD
    // check on every file op (not just the wrapper's gate).
    sd_mmc_set_ignore_cd(ignore);
}

bool mounted() { return mounted_; }

bool mount()
{
    if (mounted_ && !cardPresent()) {
        // Card removed/swapped since mount: the FatFs state (mounted
        // volume, cached FAT) belongs to the OLD card. Writing with it
        // could corrupt the new card. Close the files without flushing
        // to the gone card, drop the flag; a later insert edge
        // re-mounts fresh.
        closeLogFile(false);
        closeCanFile(false);
        mounted_ = false;
        nextIndexValid_ = false;
        nextCanIndexValid_ = false;
    }
    if (mounted_) {
        // Explicit retry signal: a console `sdlog mount` resets the
        // open-failure streaks even when already mounted, so tick()
        // resumes opening after giving up at 5 (S-NEW1).
        openFailStreak_ = 0;
        canOpenStreak_ = 0;
        lastOpenAttemptMs_ = 0;
        return true;
    }
    if (!cardPresent()) return false;  // dormant, not a failure
    // vA6.0: retry Init() (flaky: UNUSABLE at boot, succeeds on retry).
    // Each Init() call counts as one attempt / one failure so the
    // status counters stay per-Init() (a mount that succeeds on the
    // 3rd try shows attempts=3, failures=2).
    for (uint8_t attempt = 0; attempt < kMountRetries; attempt++) {
        mountAttempts_++;
        if (SD.Init()) {
            mounted_ = true;
            // Fresh mount = fresh chance: rescan file numbers, reset
            // the open-failure streaks so tick() resumes opening
            // promptly.
            nextIndexValid_ = false;
            nextCanIndexValid_ = false;
            openFailStreak_ = 0;
            canOpenStreak_ = 0;
            lastOpenAttemptMs_ = 0;
            return true;
        }
        mountFailures_++;
#ifndef SIM_M2
        // vA30.0 watchdog fix F3: one Init() is bounded (driver
        // aborts after ~5 s no-card, ~3 s bad-card), but 3 attempts
        // is ~15.2 s with ignore-CD + no card — inside one loop pass
        // that is already past the 16 s timer once the rest of the
        // pass is counted. A completed Init() attempt is genuine
        // progress (the bounded driver call returned); a wedged
        // Init() never returns here, so this kick cannot mask it.
        // This preserves the vA6.0 3-attempt flaky-card retry.
        watchdogReset();
#endif
        if (attempt + 1 < kMountRetries) delay(kMountRetryGapMs);
    }
    return false;
}

void unmount()
{
    // Flush iff the card is still there (see closeLogFile). tick()
    // will NOT auto-remount a still-present card after a console
    // unmount (no insert edge) — remount via `sdlog mount` / `start`.
    // vA9.0: the background mount retry is disarmed too (auto-remount
    // would defeat the explicit unmount); edge/manual re-arms it.
    closeLogFile(cardPresent());
    closeCanFile(cardPresent());
    mounted_ = false;
    mountBgArmed_ = false;
    nextIndexValid_ = false;
    nextCanIndexValid_ = false;
    openFailStreak_ = 0;
    canOpenStreak_ = 0;
}

bool smokeTest()
{
    // Re-validate before operating: the card may have been removed or
    // swapped since mount() (see mount() — FatFs state is per-card).
    if (!cardPresent()) {
        unmount();
        return false;
    }
    if (!mounted() && !mount()) return false;
    // Fresh file each run: delete the stale one, ignore the result
    // (it won't exist on the first run).
    SD.Delete("/", kTestFile);
    FileStore f;
    if (!f.Open("/", kTestFile, true)) {
        writeFailures_++;
        return false;
    }
    const char msg[] = "M2 SD smoke test vA5.0\n";
    bool ok = f.Write(msg, (unsigned int)(sizeof(msg) - 1));
    if (ok) ok = f.Flush();
    unsigned long len = ok ? f.Length() : 0;
    f.Close();
    if (!ok || len == 0) {
        writeFailures_++;
        return false;
    }
    return true;
}

bool start()
{
    // Enabling capturing even when this returns false is deliberate:
    // events queue in RAM and drain when a file opens (card inserted
    // + tick mounts + opens). False only means "no file open yet".
    // Explicit retry: bypasses tick()'s open backoff.
    // vA9.0: manual start re-arms the background mount retry.
    mountBgArmed_ = true;
    mountBgFails_ = 0;
    capturing_ = true;
    if (!cardPresent()) return false;
    if (!mounted_ && !mount()) return false;
    if (!logOpen_ && !openLogFile()) return false;
    // vA8.0: the CAN file opens alongside the LOG file — one capturing
    // switch for both paths, no split-brain. A CAN open failure is
    // counted inside openCanFile() but does not change the return:
    // the LOG contract ("ERR no log file open") is unchanged, and
    // tick()'s backoff retries the CAN open.
    if (!canOpen_) openCanFile();
    return true;
}

void stop()
{
    // Flush iff the card is still there (a removed card gets no
    // futile flush — see closeLogFile). vA8.0: stop() gates the LOG
    // and CRD paths together.
    closeLogFile(cardPresent());
    closeCanFile(cardPresent());
    capturing_ = false;
}

bool capturing() { return capturing_; }

void event(const char* msg)
{
    if (!capturing_ || msg == nullptr) return;
    char* dst = slots_[head_];
    // Stored lines carry their own "\n" terminator (drain writes the
    // stored string verbatim). If snprintf truncates, mark it so a cut
    // line is never mistaken for whole.
    int needed = snprintf(dst, kLineLen, "[%lu] %s\n",
                          (unsigned long)millis(), msg);
    if (needed >= (int)kLineLen) {
        dst[kLineLen - 5] = '.';
        dst[kLineLen - 4] = '.';
        dst[kLineLen - 3] = '.';
        dst[kLineLen - 2] = '\n';
        dst[kLineLen - 1] = '\0';
    }
    head_ = (uint8_t)((head_ + 1) % kQueueSlots);
    eventsQueued_++;
    if (count_ < kQueueSlots) {
        count_++;
    } else {
        eventsDropped_++;  // overwrite oldest (ring keeps most recent)
    }
}

void tick()
{
    // vA8.0: keep the CAN timestamp epoch on the live clock every
    // pass — the epoch can never miss a 32-bit micros() wrap, even
    // across idle gaps with zero traffic (see WrapClock). Runs even
    // when not capturing: the epoch is clock state, not log state.
    canDrainWrap_.sample(micros());
    // SD_SW debounce: require the raw pin stable for kDebounceMs
    // before acting on an edge. Switch bounce would otherwise fire
    // repeated insert edges, each triggering a synchronous mount()
    // (SD.Init() can block ~3 s on a bad card).
    bool raw = cardPresent();
    if (raw != lastRawPresent_) {
        lastRawPresent_ = raw;
        lastRawChangeMs_ = millis();
    } else if (raw != lastCardPresent_ &&
               (millis() - lastRawChangeMs_) >= kDebounceMs) {
        lastCardPresent_ = raw;
        // vA9.0: any edge re-arms the background mount retry.
        mountBgArmed_ = true;
        mountBgFails_ = 0;
        if (!raw) {
            // Removal: close without flushing to the gone card, drop
            // the mounted flag — FatFs state belongs to the removed
            // card. The removal event queues and is written to the
            // NEXT file when a card reappears.
            closeLogFile(false);
            closeCanFile(false);
            mounted_ = false;
            nextIndexValid_ = false;
            nextCanIndexValid_ = false;
            openFailStreak_ = 0;
            canOpenStreak_ = 0;
            event("SD card removed");
        } else {
            // Insertion edge: exactly ONE mount attempt per insert
            // (Init() can block ~3 s on a bad card — accepted per the
            // auto-mount decision, bounded to one attempt per insert).
            // A failed mount is retried by the vA9.0 background retry
            // below (bounded backoff), plus console `sdlog mount` or
            // re-inserting the card.
            // NOTE: this edge handling runs even when capturing is
            // stopped — mounting is not logging, so `sdlog stop` does
            // not suppress the one Init() on insert.
            event("SD card inserted");
            openFailStreak_ = 0;
            canOpenStreak_ = 0;
            lastOpenAttemptMs_ = 0;  // fresh chance, immediate attempt
            lastMountBgMs_ = millis();  // vA9.0: bg schedule starts here
            if (!mounted_) mount();
        }
    }
    // vA9.0: bounded background mount retry (see state decl above).
    // Mounting is not logging: runs even when capturing is stopped.
    if (mountBgArmed_ && !mounted_ && cardPresent()) {
        uint32_t shift = mountBgFails_ < 4 ? mountBgFails_ : 4;
        uint32_t gap = kMountBgGapMs << shift;  // 30/60/120/240/480 s
        if ((millis() - lastMountBgMs_) >= gap) {
            lastMountBgMs_ = millis();
            if (mount()) {
                mountBgFails_ = 0;
                // Files open via the 1/s open logic below (mount()
                // reset lastOpenAttemptMs_).
            } else {
                mountBgFails_++;
            }
        }
    }
    if (!capturing_) return;
    // Failed opens are NOT retried every tick (B2): gate to one
    // attempt per second. LOG and CAN keep independent streaks sharing
    // the gate, so a sick path on one file can't wedge the other's
    // backoff. Give up per file after kMaxOpenRetries consecutive
    // failures until card reinsert or console `sdlog start` / `mount`.
    if (lastCardPresent_ && mounted_ &&
        (millis() - lastOpenAttemptMs_) >= kOpenRetryMs) {
        if (!logOpen_ && openFailStreak_ < kMaxOpenRetries) openLogFile();
        if (!canOpen_ && canOpenStreak_ < kMaxOpenRetries) {
            lastOpenAttemptMs_ = millis();
            openCanFile();
        }
    }
    // vA8.0: drain LOG first, then CRD, then sync each once (never
    // interleaved mid-cluster).
    if (logOpen_) drainQueue();
    if (canOpen_) drainCanRing();
    if (logOpen_ || canOpen_) maybeSync();
}

void status()
{
    SerialUSB.print(F("SD card: "));
    SerialUSB.println(cardPresent() ? F("present") : F("absent"));
    SerialUSB.print(F("SD ignore CD: "));
    SerialUSB.println(ignoreCd_ ? F("on") : F("off"));
    SerialUSB.print(F("SD mounted: "));
    SerialUSB.println(mounted_ ? F("yes") : F("no"));
    SerialUSB.print(F("SD mount attempts/failures: "));
    SerialUSB.print(mountAttempts_);
    SerialUSB.print(F("/"));
    SerialUSB.println(mountFailures_);
    SerialUSB.print(F("SD write failures: "));
    SerialUSB.println(writeFailures_);
    SerialUSB.print(F("SD logging: "));
    SerialUSB.println(capturing_ ? F("on") : F("off"));
    SerialUSB.print(F("SD log file: "));
    if (logOpen_) SerialUSB.println(fileName_);
    else SerialUSB.println(F("none"));
    SerialUSB.print(F("SD events: queued="));
    SerialUSB.print(eventsQueued_);
    SerialUSB.print(F(" dropped="));
    SerialUSB.print(eventsDropped_);
    SerialUSB.print(F(" written="));
    SerialUSB.print(eventsWritten_);
    SerialUSB.print(F(" bytes="));
    SerialUSB.print(bytesWritten_);
    SerialUSB.print(F(" syncs="));
    SerialUSB.print(syncs_);
    SerialUSB.print(F(" openStreak="));
    SerialUSB.println(openFailStreak_);
    SerialUSB.print(F("SD events pending: "));
    SerialUSB.println(count_);
    // vA8.0: CAN capture counters (same line labels as the sim stub).
    SerialUSB.print(F("SD CAN: frames="));
    SerialUSB.print(canFrames_);
    SerialUSB.print(F(" dropped="));
    SerialUSB.print(canDrops_);
    SerialUSB.print(F(" pruned="));
    SerialUSB.print(canPruned_);
    SerialUSB.print(F(" files="));
    SerialUSB.print(canFilesOpened_);
    SerialUSB.print(F(" bytes="));
    SerialUSB.println(canBytes_);
    SerialUSB.print(F("SD CAN file: "));
    if (canOpen_) SerialUSB.println(canFileName_);
    else SerialUSB.println(F("none"));
    SerialUSB.print(F("SD CAN pending: "));
    SerialUSB.println(canCount_);
}

uint32_t mountAttempts() { return mountAttempts_; }
uint32_t mountFailures() { return mountFailures_; }
uint32_t writeFailures() { return writeFailures_; }
uint32_t eventsQueued() { return eventsQueued_; }
uint32_t eventsDropped() { return eventsDropped_; }
uint32_t eventsWritten() { return eventsWritten_; }
uint32_t bytesWritten() { return bytesWritten_; }
uint32_t syncs() { return syncs_; }
uint16_t pending() { return count_; }
const char* currentFile() { return fileName_; }

uint32_t canFrames() { return canFrames_; }
uint32_t canDrops() { return canDrops_; }
uint32_t canPruned() { return canPruned_; }
uint32_t canFiles() { return canFilesOpened_; }
uint32_t canBytes() { return canBytes_; }
uint16_t canPending() { return canCount_; }
const char* currentCanFile() { return canFileName_; }

#endif // SIM_M2

} // namespace sdlog
