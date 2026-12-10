# Internal-Flash Write Policy (standing rule, 2026-10-15)

## Rule

No continuous, high-frequency, or unbounded writes to internal flash.
Logs, telemetry, counters, and ring buffers NEVER go to internal flash —
RAM or SD only.

## Warning

> WARNING — Do not save logs, telemetry, counters, or any
> continuously-updated data to internal flash (SAM3X EFC flash, ESP32
> flash). Internal flash has finite erase/write endurance (SAM3X:
> 30K cycles @ 25 °C / 10K @ 85 °C, datasheet Table 45-63). Log data
> goes to SD only. The only permitted internal-flash writes are rare,
> explicit, user-initiated settings (M2 `profile save`, SuperB NVS
> settings) and firmware updates (bossac / OTA).

## Permitted internal-flash writes

1. Rare, explicit, user-initiated settings:
   - M2 `profile save` — one A/B record via `flashstore` (2 EFC pages,
     CRC-verified). Console command only, never background.
   - SuperB NVS settings (`m2sb` namespace) — WiFi creds, AP password,
     auth salt/hash, OTA version/result, power thresholds. NVS
     wear-leveling applies. Settings only, never logs.
2. Firmware updates (bossac / OTA).

Anything else needs a new approval from Marcus.

Also permitted, as rare/event-driven SDK-internal writes distinct from
the prohibited continuous-logging class: ESP32 SDK-internal NVS writes
(WiFi persistence of STA/AP config on connect/config change, BT bonding
keys on pairing). These are not firmware-initiated logging; they happen
at most on connect/config/pairing events, not continuously.

## History

- 2026-10-15: the Phase 12 SuperB SPIFFS log sink was retired (see
  `docs/PHASE12_NOTES.md` and the CHANGELOG). The sink was inert — zero
  call sites for `logrec::record()` — so retirement lost no working
  logging. The M2 `logrec` RAM ring stays as the future SD feed.
- The 192 KB SPIFFS partition is left dormant (never mounted). No
  format/erase, no partition-table change. Reclaiming it is a separate,
  riskier change — out of scope.
- The F-07 open log-download surface (`/logs`, `/log_dl`) is gone with
  the sink; the F-07 "leave open" decision is moot for logs.

## Enforcement

Doc + code comments at the two flash-write gates (`flashstore.h`, the
SuperB NVS section). No runtime warning — noise with no enforcement
value. Review catches violations.
