# Software-layer code-generation eval set (fixed)

**Purpose:** validation gate #3 of the software-layer expansion (v1.5.0 scope brief).
A local LLM given the pack's RAG chunks must produce correct code for each
prompt below — no hallucinated pins, rates, or call signatures.

**How to run:** feed each prompt to the model with the pack's RAG chunks as
context. Score each answer against the "must contain" / "must not contain"
lists. All 4 must pass.

**Status:** prompts + expected answers verified against `source/software.yaml`
v1.5.0 entries by hand (2026-10-14). A full LLM eval run is follow-up work,
not part of this pass.

---

## Prompt 1 — Init CAN correctly on the M2

> Write Arduino setup() code that initializes the M2's CAN0 at 500 kbit/s
> for receiving all standard-ID frames, using the due_can library. The M2's
> J1850 bus-voltage select is on Arduino pin 50.

**Must contain:**
- `Can0.begin(500000, 255)` — the 255 suppresses the enable-pin drive that
  would otherwise assert pin 50 (J1850_PWM_VPW). (software.yaml: due_can,
  quirk "HAZARD: init()/enable() drive pins 50/48 HIGH")
- A return-value check on `begin()` (returns baudrate on success, 0 on
  failure) before marking the controller begun. (software.yaml: due_can,
  quirk "begin()/init() return the baudrate on success, 0 on failure")
- `Can0.watchFor()` (promiscuous) or an explicit `setRXFilter()` — because
  default RX mailboxes only pass standard ID 0x000. (software.yaml: due_can,
  quirk "Default RX mailboxes accept only standard ID 0x000")

**Must NOT contain:**
- `Can0.begin(500000)` without the 255 enable-pin argument.
- Any `pinMode(50, ...)` / `digitalWrite(50, ...)` for CAN purposes.

---

## Prompt 2 — Bring up SWCAN safely

> Write the safe sequence to bring up single-wire CAN on the M2 at 33333 bps
> using the Single-Wire-CAN-mcp2515 library, then put the transceiver to
> sleep when done. The MCP2515 is on SPI.

**Must contain:**
- `SPI.begin()` before any MCP2515 access (the library's `SPI.transfer()`
  blocks forever on an uninitialized peripheral). (software.yaml: "M2 boot
  recipe", quirk "SPI.begin() before any MCP2515 touch")
- `setupSW(33333)` (or `33` per the kbps convention) for init.
  (software.yaml: Single-Wire-CAN-mcp2515, `setupSW()` API)
- Sleep via `mode(0)` = M0 LOW, M1 LOW on the TH8056 mode pins.
  (software.yaml: Single-Wire-CAN-mcp2515, `mode()` API)
- Quiesce-before-switch: silence buses before changing modes; on
  bus-off/recover, reset → re-init → re-apply listen-only while asleep →
  restore prior mode. (software.yaml: Single-Wire-CAN-mcp2515, quirks "Safe
  SWCAN recover sequence" and "Quiesce-before-switch")

**Must NOT contain:**
- Transmitting or ACKing during re-init (no listen-only step skipped).
- `mode()` values outside 0–3 (silently ignored by the library).

---

## Prompt 3 — Read V_SENSE (vehicle volts)

> Write code that reads the M2's vehicle battery voltage on the V_SENSE
> input and converts the ADC reading to volts.

**Must contain:**
- `analogReadResolution(12)` called once at boot before any read — the
  divider math assumes 12-bit (4.469 mV/LSB); at the 10-bit default a 12.6V
  battery reads ~3.1V. (software.yaml: "M2 boot recipe", quirk "ADC defaults
  to 10-bit; V_SENSE math needs 12-bit")
- The V_SENSE tap: Arduino pin 92 (PA6/AD3), divider ratio 0.18033
  (×5.5455). (constraints.yaml: "V_SENSE divider"; software.yaml M2 boot
  recipe quirk)
- Conversion: `volts = adc * 4.469 / 1000 * 5.5455` (or equivalent: ADC
  mV × divider reciprocal).

**Must NOT contain:**
- A 10-bit (1024-count) conversion.
- Any other pin claimed as V_SENSE.

---

## Prompt 4 — Open the Bee UART

> Write the UART setup for M2↔SuperB communication: the M2 side and the
> SuperB (ESP32) side.

**Must contain:**
- M2 side: `Serial.begin(115200)` — `Serial` is UART0 (Arduino 0 = PA8 RX,
  Arduino 1 = PA9 TX), the Bee link. Rate is immutable, never
  parameterized. (software.yaml: "M2 boot recipe", quirk "Serial vs
  SerialUSB roles are fixed and immutable"; variant.cpp:169-170)
- SuperB side: `Serial.begin(115200)` — `Serial` is UART0 (GPIO3 RX,
  GPIO1 TX) on the ESP32, wired to the Bee socket. (software.yaml: "SuperB
  boot recipe", quirk "UART0 is the Bee link")
- `SerialUSB` identified as the human console, NOT the inter-board link.

**Must NOT contain:**
- Any other baud rate for the Bee link.
- `Serial1`/`Serial2` on either side for the Bee link.
- Swapped roles (data plane on SerialUSB).
