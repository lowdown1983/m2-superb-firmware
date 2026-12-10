#pragma once
// M2 SD logging — Phase 2 (vA5.0): system/debug .log to SD.
//
// Phase 1 (vA4.0) proved card-detect + mount + smoke test. Phase 2 adds
// the actual log writer: plain-text .log events, one file per
// mount/session, written for AI readability (the 10/10 outcome is: a
// problem occurs -> SD log -> an AI diagnoses from the log alone).
//
// This wrapper is the ONLY firmware code that touches the vendored
// M2_SD_HSMCI driver (lib/M2_SD_HSMCI).
//
// Design notes:
// - Card-detect: SD_SW = Arduino 36 / PC30, inserted = LOW (pack
//   VERIFIED). The wrapper sets INPUT_PULLUP on every cardPresent()
//   read — deliberate, not waste: driver Init() sets the pin INPUT, so
//   a configure-once flag would leave the pin without pullup after
//   mount. Both modes coexist on the pin; reads are unaffected.
//   The wrapper gates Init() on cardPresent() so Init() is never
//   called with no card (Init() polls up to ~5s with no card, plus a
//   3s delay on some error paths).
// - vA6.0 "ignore CD" setting: some M2s have a broken SD_SW switch
//   (field VERIFIED on Marcus's board: pin 36 stuck HIGH in all
//   scenarios; a CD-bypass M2RET build proved removing the CD check
//   fixes file ops — CANBUS7.TXT MARK, 59 MB car ride log). When
//   ignore-CD is on, cardPresent() returns true WITHOUT touching
//   pinMode, and the driver flag (sd_mmc_set_ignore_cd) skips the
//   CD check in sd_mmc_select_slot() — so mount/open/close never
//   consult the pin. The setting is persisted in Profile.reserved
//   bit 0 and toggled via console `sdlog ignore-cd` / web GUI /log.
//   Tradeoff: with ignore-CD on, card REMOVAL is NOT detected via
//   the pin (cardPresent() is always true). A pulled card is caught
//   only by a write/sync failure → halt (same halt rule as before).
//   Swap cards only idle / powered off.
// - vA6.0 mount retry: SD.Init() is intermittent on real hardware
//   (field: sometimes fails UNUSABLE at boot, succeeds on a manual
//   power-cycle retry — that manual retry is what was field-verified;
//   the automatic 3x retry here is INFERRED to fix the same flakiness,
//   pending field verification). mount() now retries Init() up to 3x
//   with ~100 ms gaps before reporting failure, instead of aborting
//   on the first UNUSABLE.
// - SD_SW debounce: edges act only after the raw pin is stable 50 ms.
//   Switch bounce would otherwise fire repeated insert edges, each
//   triggering a synchronous mount().
// - Init() blocking, worst case (S1): one Init() can block up to ~4s
//   (up to ~3s UNUSABLE delay in the driver + ~1s debounce/open
//   overhead), so a mount() with all 3 retries failing can stall the
//   main loop up to ~12s — e.g. with ignore-CD on and NO card present
//   (the driver then attempts a full init instead of failing fast on
//   CD). The stall is BOUNDED: one mount() per boot / per insert edge
//   / per explicit `sdlog mount` / `start`, plus the vA9.0 background
//   retry below — never every tick. tick() attempts mount on the
//   insert edge (one mount() per physical insert).
// - vA9.0 background mount retry (bounded backoff): the edge detector
//   misses two cases — (1) the boot edge fires while the card is still
//   powering up (Init loses the race); (2) a card inserted late with
//   ignore-CD on generates no edge. While unmounted (and not
//   explicitly unmounted), tick() retries mount() every 30 s, backing
//   off 60/120/240 s to every 8 min, until mounted. Cost accrues only
//   while unmounted. Explicit `sdlog unmount` disarms the retry
//   (auto-remounting a half-pulled card risks FAT corruption);
//   insert/remove edges and manual start()/mount re-arm it.
//   The edge handling runs even when capturing
//   is stopped: mounting is not logging, so `sdlog stop` does not
//   suppress the one Init() on insert. Console `sdlog unmount` is NOT
//   auto-remounted (no insert edge, retry disarmed) — remount via
//   `sdlog mount` / `start`.
// - Capturing is ON by default (always-on while powered). `stop()`
//   turns it off until `start()` or reboot. With no card, the logger
//   is dormant: events queue in RAM (bounded ring, see below) and
//   drain when a file opens.
// - Queue: 32 slots x 256 bytes (8KB RAM). Overwrite-oldest when full
//   (the ring keeps the MOST RECENT 32 lines — the ones that matter
//   for diagnosing a just-occurred problem); overwrites count as
//   drops, never silent. Lines are "[millis] <msg>\n", millis-since-boot
//   (no RTC on the M2 — boot-relative timestamps only, per scope).
//   Truncated lines end with "...\n" (never a silent mid-value cut).
// - event() is main-loop-only, NOT ISR-safe. That adds no new
//   constraint: dbg:: (the main event source, via debug.h) already
//   calls SerialUSB.print, which is not ISR-safe either.
// - Filenames: LOGnnnnn.LOG (8.3, no LFN issues), nnnnn = one past the
//   highest existing LOG file on the card, starting at 1. The number
//   is scanned ONCE per mount and cached (incremented per successful
//   open) — re-scanning on every open/rotation would run a full root
//   readdir each time. Rotation at 10 MB: close + open the next
//   number. No deletion in Phase 2 (keep-N pruning lands with
//   Phase 3's CAN volume, where card fill becomes a real concern).
// - Failed opens are NOT retried every tick: tick() gates open
//   attempts to one per second and gives up after 5 consecutive
//   failures, until card reinsert or console `sdlog start` / `mount`.
//   (Disk-full is the expected end-state of a Phase 2 card — without
//   this, a full card would starve CAN RX with a root scan + failed
//   open on every main-loop iteration.) Console `start()` bypasses
//   the backoff (explicit retry).
// - Mid-file write/sync failure HALTS logging (close file, drop
//   mounted, queue a halt event): the card may have been SWAPPED,
//   and the present pin cannot distinguish a swap from continuous
//   presence if tick missed the absent window — so the halt limits
//   further writes after the first failure (it cannot prevent a
//   first misdirected write: the halt triggers only once a Write /
//   Flush has already failed). Swap cards with the device idle or
//   powered off. Restart via card reinsert or console
//   `sdlog start` / `mount`.
// - The "SD log opened ..." header is written DIRECTLY to the new
//   file (bypasses the queue), so it is always the first line of its
//   file and never displaces a queued event. It carries no [millis]
//   prefix (file marker, not an event); correlate its time via the
//   surrounding lines.
// - Drain is bounded by count (32 lines) AND time (~5 ms per tick):
//   a single card-erase stall can block one Write (hardware property,
//   not preemptible), but the budget stops issuing further writes,
//   so a multi-write drain never starves the main loop (CAN RX
//   polling). A single erase stall can still block ~100 ms.
// - Sync: Flush() after every 32 lines or every 1 s (whichever first),
//   attempts rate-limited to one per second (incl. failures).
//   Power-loss tail is bounded to ~1 s of lines, not eliminated.
// - Open uses FA_OPEN_ALWAYS + GoToEnd() (append semantics): a fresh
//   number never truncates, and even a number collision appends
//   instead of overwriting. Fresh files are the normal case; the
//   GoToEnd() is the belt-and-braces for collisions.
// - Blocking transacts (kline/j1850/isotp, seconds-bounded) do NOT
//   pump tick(); the 32-line ring absorbs their dbg output. The
//   ELM monitor loop (unbounded) DOES pump tick() — see mode_elm.cpp.
// - Sim builds get a RAM-recorder stub: same API, same counters,
//   events queue but never reach a file (no SD hardware on host).
//   status() prints the same line labels so one test parses both.
//
// Evidence: VERIFIED = compiles. INFERRED = behavior on real hardware
// (card-detect polarity, Init() timing, FatFs behavior) until the
// bench/field test.

#include <Arduino.h>
#include <stdint.h>

// CAN_FRAME is defined by <can_common.h> (hardware build, via the
// vendored due_can fork) or by src/sim_shim/due_can.h (sim build).
// Forward-declared here so the tap signature needs neither header.
class CAN_FRAME;

namespace sdlog {

// Card-detect: true when a card is physically inserted (SD_SW LOW).
// With ignore-CD on (setIgnoreCd(true)), always true without touching
// the pin (broken-switch boards). See header notes.
bool cardPresent();

// Ignore-CD setting (vA6.0): when true, the wrapper AND the driver
// never consult the SD_SW pin. Persisted in Profile.reserved bit 0;
// applied on profile load. Default false (detect honored).
bool ignoreCd();
void setIgnoreCd(bool ignore);

// True after a successful mount() until unmount().
bool mounted();

// Mount the card (gated on cardPresent()). No-op true if already mounted.
// Returns false with no card, or if SD.Init() fails.
bool mount();

// Drop the mounted flag (closes any wrapper-held file first).
void unmount();

// Smoke test: mount if needed, write SDTEST.TXT, verify Length > 0,
// close. Returns true on success. Leaves the card mounted.
bool smokeTest();

// --- Phase 2: system/debug log ---

// Begin capturing: mount if needed + open a fresh LOGnnnnn.LOG.
// Idempotent true if already capturing with a file open. Returns false
// with no card, on mount failure, or on open failure.
bool start();

// Stop capturing: close the log file. Leaves the mounted flag alone
// (restart is cheap). Idempotent. Logging stays off until start().
void stop();

// True while capturing (default: true from boot — always-on).
bool capturing();

// Queue one log line. The "[millis] " prefix is added here. No-op
// when not capturing. Drops (overwrite-oldest + dropped counter) when
// the ring is full. Main-loop only, never from an ISR.
void event(const char* msg);

// Main-loop pump: insert/remove edges, mount-on-insert (edge-only, see
// header notes), open the log file, drain the queue, sync policy,
// rotation, close on removal. Call once per main loop.
void tick();

// Human-readable status on SerialUSB.
void status();

// Counters (never silent).
uint32_t mountAttempts();  // Init() calls (card present only)
uint32_t mountFailures();  // Init() returned false
uint32_t writeFailures();  // file open/write/flush failures
uint32_t eventsQueued();   // events ever queued
uint32_t eventsDropped();  // events lost to ring overwrite
uint32_t eventsWritten();  // events written to the log file
uint32_t bytesWritten();   // bytes written to the log file
uint32_t syncs();          // Flush() calls that succeeded
uint16_t pending();        // events currently in the ring

// Current log file name ("LOG00001.LOG"), or "" when no file is open.
const char* currentFile();

// --- Phase 3 (vA8.0): CAN frame capture to CRTD-on-SD ---
//
// Funnel hook. Called by the vendored due_can fork (bus 0 = CAN0,
// bus 1 = CAN1, on every successful RX pull / TX queue) and by
// swcan.cpp (bus 2 = SWCAN). Main-loop context only — never from an
// ISR. Does NO SD I/O: pushes one 20-byte entry into the binary ring
// when capturing; ~2 instructions (the capturing-flag check) when
// not. Never blocks.
//
// Design notes (vA8.0):
// - Tap placement is the funnel, not per call site: 12 RX + 19 TX
//   call sites across 8 files would be a larger blast radius and a
//   convention risk (every future site must remember the wrapper);
//   the funnel is structurally guaranteed to see ALL traffic.
//   The tap sees everything the RX-ID gating draft would filter
//   (gating filters in isotp::waitFrame(), ABOVE the funnel) —
//   deliberate: the log preserves the raw traffic that diagnoses
//   problems (e.g. the 18,597 broadcast-misparse overflows in the
//   vA6.0 LOG00002 are diagnosable because the raw broadcasts are in
//   the .CRD while the .log shows the counter climbing).
// - Ring: 1638 x 20 B = 32,760 B binary entries, overwrite-oldest
//   with a canDrops counter (never silent). Entry: { tsUs u32,
//   id u32, len u8, bus u8, flags u8, data[8] }; flags bit 0 = TX,
//   bit 1 = extended ID, bit 2 = RTR (stored, not rendered — CRTD
//   has no RTR marker; the CBC header notes that RTR frames appear
//   as 0-length data lines). Covers a 200 ms SD stall at the 8,000 fps
//   firmware-feed ceiling (INFERRED) or 100 ms at the 16,500 fps
//   absolute bus-saturation ceiling (INFERRED). Static RAM after
//   adding: ~25.5 + 8 + 32 = ~65.5 KB of 96 KB (INFERRED adequate;
//   the build confirms the linker agrees).
// - Formatting happens at DRAIN, not enqueue: the drain path renders
//   each entry to a CRTD text line (<sec>.<6digits> <bus> <R/T><11/29>
//   <id> <bytes...>) into a 64 B line buffer and issues chunked
//   f_writes. Bus map: 1=CAN0, 2=CAN1, 3=SWCAN (declared in the CBC
//   header comment written first on every file open).
// - Timestamps are micros()-since-boot extended to 64 bit by the
//   live-clock-driven WrapClock (tick() samples micros() every pass,
//   so the epoch can never miss a wrap even across idle gaps with
//   zero traffic; entries are placed against the current epoch).
//   The stamp is taken at funnel time (frame pulled from the due_can
//   ring / SWCAN getFrame), not at ISR mailbox time — lag equals
//   ring-drain latency (INFERRED sub-ms typical). TX stamp = queue
//   time, not bus arbitration time (INFERRED). Both facts are stated
//   in the CBC header so no reader mistakes the stamps for
//   wall-clock or wire time.
// - Files: CANnnnnn.CRD (8.3 — FatFs _USE_LFN is 0, so .CRTD is
//   illegal on-card; the CBC header notes the file IS CRTD text and
//   may be renamed to .crtd on the PC — SavvyCAN reads content).
//   Numbering = one past the highest existing CAN*.CRD, scanned once
//   per mount and cached; FA_OPEN_ALWAYS + GoToEnd() append
//   semantics (same as Phase 2 LOG files). Rotation at 10 MB.
// - keep-N pruning (N=10 -> 100 MB cap, FAT32-safe): on every new
//   file open, if more than 10 CAN*.CRD exist, delete the oldest
//   (counted in canPruned). The same N=10 pruning applies to
//   LOG*.LOG (Phase 2 deliberately did no deletion; CAN volume
//   makes card-fill a real concern now).
// - Drain budget per tick(): <=4 KB written OR ~5 ms, whichever
//   first. f_sync when 1 s has elapsed since the last sync OR >=256 KB
//   written since the last sync (power-loss tail bounded to ~1 s +
//   ~256 KB of frames — stated, not hidden). Drain order: LOG first,
//   then CRD, then sync each once (never interleaved mid-cluster).
// - Worst-case sustained SD throughput this implies: 8,000 fps x
//   52 B ~= 416 KB/s (INFERRED). Must be bench-measured on Marcus's
//   actual card before landing (>=1 MB/s required, 2.4x margin).
// - sdlog stop()/start() gate the LOG and CRD paths together — one
//   capturing switch, no split-brain. canTapNote() is a no-op when
//   not capturing. Note the switch is NOT card presence: with no
//   card inserted but capturing on, frames still queue into the ring
//   (flight-recorder pre-roll, drained when a card is inserted and a
//   file opens) — the ring churns and canDrops climbs. In `sdlog
//   status`, drops shown with "SD CAN file: none" are this cardless
//   pre-roll churn, not SD-stall loss (which only shows with a file
//   open).
// - Mid-file CAN write/sync failure halts under the existing halt
//   rule (both files closed, mounted dropped, halt event queued).
// - Sim builds get the same ring + counters + CRTD formatter as a
//   RAM model (same API/counters), plus SIM_M2-only console test
//   hooks (sdlog cannote/candump/candrain/canfiles/canrotsize/
//   canopen/canflood) — see the stub in sdlog.cpp. The sim shim's
//   due_can.h does NOT call the tap; hook placement is verified by
//   review, not sim.
void canTapNote(uint8_t bus, bool isTx, const CAN_FRAME* f,
                uint32_t tsUs);

// CAN counters (never silent).
uint32_t canFrames();   // frames ever pushed to the CAN ring
uint32_t canDrops();    // frames lost to ring overwrite (overwrite-oldest)
uint32_t canPruned();   // old CAN*.CRD / LOG*.LOG deleted by keep-N pruning
uint32_t canFiles();    // CAN files opened (boot-cumulative, like Phase 2 counters)
uint32_t canBytes();    // bytes written to CAN files (boot-cumulative)
uint16_t canPending();  // frames currently in the CAN ring

// Current CAN file name ("CAN00001.CRD"), or "" when none is open.
const char* currentCanFile();

// Pure helper shared by the hardware FatFs path and the SIM_M2 RAM
// model: how many of n existing series files to delete to keep keepN
// (the OLDEST are deleted; indices are ascending). The wiring
// (scan -> sort -> delete) differs per side; the keep rule is one.
inline uint16_t pruneDeleteCount(uint16_t n, uint8_t keepN)
{ return (n > keepN) ? (uint16_t)(n - keepN) : 0; }

// Number of series files kept on rotation (100 MB cap at 10 MB/file).
constexpr uint8_t kKeepN = 10;

#ifdef SIM_M2
// Sim-only test hooks (no SD hardware on host; implemented by the
// SIM_M2 stub in sdlog.cpp). Drive the CAN tap / RAM file model from
// the sim console (`sdlog cannote ...` etc.); used by
// sim/tests/test_sdlog_can.py. Hook placement in the vendored
// due_can fork is verified by review, not sim.
void canTestDump();                   // print CBC header + ring as CRTD (peek)
void canTestDrain();                  // drain ring into the RAM file model
void canTestList();                   // list RAM file names
void canTestOpen();                   // force a new simulated CAN file
void canTestRotSize(uint32_t bytes);  // sim-only rotation threshold
void canTestFlood(uint16_t n);        // push n synthetic frames
void evTestDump();                    // print queued event lines (peek)
#endif

} // namespace sdlog
