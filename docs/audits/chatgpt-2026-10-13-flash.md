# ChatGPT Audit — 2026-10-13 (flash geometry)

**Audited tree:** `m2-superb-firmware-complete-20261013-c67e31a.zip`
**SHA-256:** `24b92933890d439d2560063fc8d67dae4a72c54b28b46eb8237a26b801003536`

## Headline: CRITICAL — M2 flash page geometry mismatch (VERIFIED)

`src/m2/flashstore.h` declared `PAGE_BYTES = 512` and computed EFC page
numbers by dividing by 512. The SAM3X8E has 256-byte flash pages
(CMSIS `IFLASH1_PAGE_SIZE = 256`, verified in
`framework-arduino-sam/system/CMSIS/Device/ATMEL/sam3xa/include/sam3x8e.h`).

The old code computed page 510/511 for slots at 0x000FFC00/0x000FFE00.
Those EFC page arguments target 0x000DFE00/0x000DFF00 — not the slots.
An EFC Erase Page command to the wrong page is potentially destructive;
the save would also fail read-back verification.

## Verification notes (Cortana, 2026-10-13)

- CMSIS confirms: `IFLASH1_PAGE_SIZE = 256`, `IFLASH1_NB_OF_PAGES = 1024`,
  `IFLASH1_SIZE = 0x40000`, `IFLASH1_ADDR = 0x000C0000`.
- Correct pages: slot A (0x000FFC00) = pages 1020-1021;
  slot B (0x000FFE00) = pages 1022-1023.
- **Do NOT flash any build with the old geometry if profile saves are used.**

## Fix applied

`src/m2/flashstore.h` / `src/m2/flashstore.cpp`: separated
`PHYS_PAGE_BYTES = 256` from `SLOT_BYTES = 512`. Each slot is now
programmed as two physical pages with correct FARG values (1020/1021,
1022/1023). Added compile-time `static_assert` geometry guards.
On-flash format unchanged (header + 496-byte payload).

## Other audit observations (no action)

- Bee UART, SuperB GPIO, M2 ADC: reviewed, no defects filed.
- CAN timing: corrected 8-TQ SJW row confirmed present; tests pass.
- SWCAN recovery: source-reviewed (sim does not model SPI/transceiver).
- J1850 PWM windows marked INFERRED — needs logic-analyzer validation.
- Sim test stall (`test_vehicle_mf.py::test_mf_bs0_vin_send_all` in combined
  runs, passes standalone): test-process/socket isolation, not firmware.
