# due_can — vendored fork

**Upstream:** `collin80/due_can@2.1.6` (registry), copied verbatim from
`.pio/libdeps/m2/due_can/` on 2026-10-18. `can_common` is NOT vendored —
it stays a registry dependency (`collin80/can_common@0.4.0`); this fork
only needs its header.

**Why vendored:** gate decision D (2026-10-10) mandates a vendored fork
for any functional change to the CAN driver, consistent with the
`M2_SD_HSMCI` CD_GPIO fork (see `lib/M2_SD_HSMCI/README-FORK.md`).

## Fork changes (functional deltas vs upstream 2.1.6)

### #1 — CRTD tap hook (SD logging Phase 3, vA8.0)

- `due_can.h`: new `uint8_t m_busIdx` member on `CANRaw` (1 = CAN0,
  2 = CAN1 — 1-based, matching the documented CRTD bus map 1=CAN0,
  2=CAN1, 3=SWCAN), plus a forward declaration of
  `sdlog::canTapNote(uint8_t bus, bool isTx, const CAN_FRAME* f,
  uint32_t tsUs)` — implemented in `src/m2/sdlog.cpp` (hardware) and
  its `SIM_M2` stub. The fork never implements the tap; it only calls
  it. The sim shim (`src/sim_shim/due_can.h`) deliberately does NOT
  call the tap — hook placement is verified by review, not sim.
- `due_can.cpp` `CANRaw::init()`: sets
  `m_busIdx = (m_pCan == CAN0) ? 1 : 2`. `init()` is the funnel:
  `CAN_COMMON::begin()` / `beginAutoSpeed()` both dispatch through it,
  and `m_pCan` is already fixed by the constructor, so every begin
  path lands the right bus index. (The memo said "begin()"; `CANRaw`
  has no `begin()` — `CAN_COMMON::begin()` is concrete and dispatches
  to the virtual `init()`. VERIFIED against `can_common.cpp`.)
- `due_can.cpp` `CANRaw::get_rx_buff()`: after a successful pull
  (result != 0), one call
  `sdlog::canTapNote(m_busIdx, false, &msg, micros())` — placed AFTER
  `irqRelease()`, so the tap runs in main-loop context, never with
  the CAN IRQ masked.
- `due_can.cpp` both `CANRaw::sendFrame()` overloads: after a
  successful queue (`result == true`, i.e. written to a mailbox or
  queued to the TX ring), one call
  `sdlog::canTapNote(m_busIdx, true, &txFrame, micros())` — likewise
  after `irqRelease()`. The stamp is queue time, not bus arbitration
  time (INFERRED; noted in the CRTD file header).

**Cost when not capturing:** the tap is a single capturing-flag check
inside `sdlog::canTapNote()`, then returns. No SD I/O happens on the
tap path — all file I/O is in `sdlog::tick()`'s drain, same as Phase
2's design. Note the flag is the *capturing* switch (`sdlog
stop()`/`start()`), not card presence: with no card inserted but
capturing on, frames still queue into the 32 KB ring (flight-recorder
pre-roll; drained when a card is inserted and a file opens), and the
ring churns with `canDrops` climbing. In `sdlog status`, drops with
"SD CAN file: none" are this cardless pre-roll churn — not SD-stall
loss, which only shows with a file open.

**Rejected alternative:** `setGeneralCallback()` — a registered
callback DIVERTS the frame (it is not enqueued to the RX ring,
`due_can.cpp:1419`), which would silently break every mode's polling.
VERIFIED against upstream source.

## Sequencing note (memo §2b)

The tap is this fork's ONLY functional change. The unapproved SJW
timing change (change-plan item 2) lands later as a separate change on
this same fork, under the normal one-change / flash-test rule — Phase 3
does not wait for it.
