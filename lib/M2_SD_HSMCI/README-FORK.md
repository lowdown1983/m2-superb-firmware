# M2_SD_HSMCI — vendored fork

**Source:** `M2_SD_HSMCI` 0.0.1 from Macchina's `Software_And_libraries`
bundle (`M2/Arduino_SAM_Boards/sam/libraries/M2_SD_HSMCI`), copied
2026-10-15. The bundle's `.git` history was NOT copied.

**License:** MIT (see `LICENSE` — Copyright (c) 2016 Joao Diogo Falcao).
Compatible with this repo's MIT license.

**Why vendored (not registry):** no registry package provides the
Macchina M2 HSMCI SD driver. Per the hardening-gate patch policy
(Marcus, 2026-10-15): vendored fork, consistent with the due_can fork.

**Fork changes (vs upstream bundle copy):**
- vA4.0, adversarial-review blocker (Phase 1): `SD_HSMCI.h` M2 branch —
  `SD_MMC_0_CD_GPIO` 64 → 36 and `SD_MMC_0_CD_PIO_ID` ID_PIOA → ID_PIOC.
  The bundle read card-detect from Arduino 64 (SWC_M0, the SWCAN mode
  pin, driven OUTPUT by the SWCAN driver) instead of SD_SW (Arduino 36 /
  PC30). Mount failed whenever SWCAN left SLEEP. `PIN_HSMCI_CD` in the
  same header was already correct (PC30) but is never used by the code
  path; the live path is `SD_MMC_0_CD_GPIO` via `digitalRead` in
  `sd_mmc_select_slot()`.
- `SD_DEBUG` left `true` in `Arduino_Due_SD_HSMCI.h` — it enables
  `Debug()` prints to `SerialUSB` (USB console only, never the Bee
  link): `Init()` card details PLUS file-op failure messages on the
  Delete/Open/Write/Flush/Close paths. Revisit in Phase 2 if the
  chatter gets noisy.
- vA6.0 (runtime card-detect ignore): `sd_mmc.c` gains a
  `sd_mmc_ignore_cd_` flag + `sd_mmc_set_ignore_cd(bool)` /
  `sd_mmc_get_ignore_cd(void)` (declared in `sd_mmc.h`).
  `sd_mmc_select_slot()` skips the `digitalRead(CD)` check when the
  flag is true (treats the slot as present, including the normal
  NO_CARD → DEBOUNCE → INIT state walk). The `SD_MMC_0_CD_GPIO`
  define is NOT removed — ignore is a runtime setting owned by the
  `sdlog` wrapper (persisted "ignore CD"), so boards with a working
  SD_SW switch keep detection. Field evidence: Marcus's M2 has a
  broken SD_SW switch (pin 36 stuck HIGH); a CD-bypass M2RET build
  proved removing the CD check fixes file ops (CANBUS7.TXT MARK,
  59 MB car ride log).

**Known upstream behaviors the wrapper (`src/m2/sdlog.*`) works around:**
- `MassStorage::Init()` polls `sd_mmc_check()` up to ~5s with no card
  (plus a 3s delay on some error paths). The wrapper gates `Init()` on
  card-detect (SD_SW LOW) so it is never called with no card.
- `Init()` is the only mount entry point; there is no separate unmount.
  The wrapper treats "unmount" as: close any open file, drop the
  mounted flag. Re-mount = `Init()` again.
- `FileStore::Open(dir, name, write)` — write mode opens at position 0
  (overwrites); call `GoToEnd()` to append. `CreateNew` uses
  `FA_CREATE_ALWAYS` (truncate). (An earlier draft of this file said
  write mode appends — wrong; corrected per adversarial review.)

**Do NOT edit this directory without a CHANGELOG entry + commit.**
Upstream fixes, if any, get merged here with a dated note in this file.
