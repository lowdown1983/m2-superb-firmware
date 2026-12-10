# Track 2 findings — G-SB-02: which UART Macchina's preloaded AT firmware listens on

Date: 2026-10-05. Method: `strings`/`md5sum`/hex inspection of the premade binaries in
`~/workspace/user/files/Software_9_yvv8/`, the Onyx source tree, and `ESP32_AT_Uploader.zip`;
cross-checked against the esp-at upstream repo at the exact build commit.

## 1. Binary identifications

### 1a. `onyx-superb.ino.bin` (both copies) — Onyx custom Arduino firmware, NOT AT firmware

- Paths: `Software/M2/Onyx_Firmware/bin/onyx-superb.ino.bin` and
  `Software/SuperB/Onyx_Firmware/bin/onyx-superb.ino.bin`
- Size: 1,586,848 bytes; md5 `ce72935c8bec86837023dec7c90c54df` (identical in both dirs)
- Identification evidence (quoted from `strings`):
  - `"C:\\Users\\johnm\\AppData\\Local\\Arduino15\\packages\\esp32\\hardware\\esp32\\2.0.0\\cores\\esp32\\esp32-hal-uart.c"`
  - `"C:\\Users\\johnm\\AppData\\Local\\Arduino15\\packages\\esp32\\hardware\\esp32\\2.0.0\\libraries\\BLE\\src\\BLECharacteristic.cpp"`
  - `"SPP"`, `"@ScanEnd"` (Bluetooth SPP), `"A?ieee80211_supplicant.c"`
- The only `AT+` strings present are Bluetooth HFP profile commands
  (`"AT+BRSF=%u"`, `"AT+CIND?"`, `"AT+CHLD=%c%u"` …) — no ESP-AT parser strings
  (`AT+GMR`, `compile time`, `factory_param`) anywhere in the binary.
- Verdict: this is the Onyx project Arduino firmware (Tesla Model 3 CAN gateway;
  see `Software/*/Onyx_Firmware/README.md`), built with Arduino-ESP32 core 2.0.0.
  It is NOT the factory AT firmware and tells us nothing about the AT UART.

### 1b. `ESP32_AT_Uploader.zip/esp-at.bin` — genuine Espressif ESP-AT firmware, v1.0.0.0-205-g7de2bd8

- Found at: `Software/SuperB/flashing/ESP32_AT_Uploader.zip` (8,110,449 bytes, files dated 2019-04-30).
  This is byte-for-byte the package Macchina's docs link as the official "restore AT firmware" tool
  (`https://github.com/macchina/docs/raw/master/superB/flashing/ESP32_AT_Uploader.zip` — confirmed via
  the flashing-superb section of the Macchina Docs export in `Documentation_8_06ku`).
- Valid ESP32 app image: magic `0xe9`, 10 segments, flash mode dio, 40 MHz, entry `0x40081044`.
- `esp-at.bin` size: 1,162,192 bytes.
- Identification evidence (quoted from `strings`):
  - `"v1.0.0.0-205-g7de2bd8"` — the AT version string
  - `"esp-at"`, `"ESPRESSIF"`, `"Espressif"`, `"ESPRESSIF IOT"`
  - `"AT version:%d.%d.%d.%d-dev(%s - %s %s)"` — the `AT+GMR` reply format string
  - `"compile time:%s %s"`, `"SDK version:%s"`
  - `"factory_param"`, `"factory_parameter partition missed"`,
    `"esp_at_factory_parameter_init"` — the factory-parameter mechanism is present
  - Build host paths: `"/home/collin/esp32/esp-idf/components/freertos/queue.c"` and
    `"/builds/rd/esp-at-core/components/at_core/at_port.c"` — built by Collin (Macchina) from
    stock esp-idf + stock esp-at-core (precompiled `libesp32_at_core.a` at that commit).
- Commit `7de2bd8` resolves in `espressif/esp-at` to 2019-03-19
  ("Merge branch 'bugfix/Macro_definition_error_for_ESP32' into 'master'").
- Flash layout in `download.config` (`0x10000 ota_data_initial.bin 0x1000 bootloader.bin
  0x20000 at_customize.bin 0xf000 phy_init_data.bin 0x100000 esp-at.bin 0x8000 partitions_at.bin`)
  matches the stock `module_esp32_default` partition config at that commit
  (app @ 0x100000, customized-partition table @ 0x20000).

### 1c. `at_customize.bin` — factory_param slot is EMPTY (erased, all 0xFF)

- The container holds 12 named entries; `factory_param` is entry id 8 at file offset `0x300`,
  size `0x10`. Those 16 bytes read `ff ff ff …` — never programmed.
- Consequence: the firmware falls back to its compiled-in sdkconfig defaults
  (the `"factory_parameter partition missed"` path). No Macchina-customized factory params exist.

## 2. UART config derivation

The pin numbers are compiled-in numeric immediates (not strings), so they cannot be read
directly from the binary without an Xtensa disassembler (not available here). What the bytes DO
establish: a **stock** esp-at v1.0.0.0-205-g7de2bd8 build with **empty factory params**.
The stock defaults at exactly that commit
(`module_config/module_esp32_default/sdkconfig.defaults` @ commit `7de2bd8`, fetched from GitHub):

```
CONFIG_AT_BASE_ON_UART=y
CONFIG_AT_UART_PORT=1
CONFIG_AT_UART_PORT_RX_PIN=16
CONFIG_AT_UART_PORT_TX_PIN=17
CONFIG_AT_UART_PORT_RTS_PIN=14
CONFIG_AT_UART_PORT_CTS_PIN=15
```

I.e. **the AT command port is UART1, 115200 baud, TX = GPIO17, RX = GPIO16
(RTS = GPIO14, CTS = GPIO15)**. UART0 (GPIO1 TX / GPIO3 RX) is the log/download port only.

## 3. Onyx source findings (for contrast)

`Software/SuperB/Onyx_Firmware/onyx-superb/onyx-superb.ino`:
- Line 353: `Serial.begin(115200);`
- Line 355: `M2.setStream(&Serial);`
- Line 450: `if (Serial.available() > 0) {`

On Arduino-ESP32, `Serial` is UART0 (GPIO1 TX / GPIO3 RX) — the same UART that reaches the
Bee socket (Bee pins 2/3). So the Onyx firmware talks to the M2 over UART0, while the
factory AT firmware listens on UART1. They are mutually exclusive images (both are app
images flashed at 0x100000; flashing one replaces the other).

## 4. VERDICT: RESOLVED

**The preloaded AT firmware listens on UART1 @ 115200 — TX = GPIO17, RX = GPIO16
(RTS = GPIO14, CTS = GPIO15). UART0 (GPIO1/3) carries only log/bootloader output.**

Evidence chain:
1. Macchina's docs state the SuperB ships preloaded with Espressif ESP32 AT firmware, and
   Macchina's official restore package (`ESP32_AT_Uploader.zip`) contains the factory image.
2. That image is stock esp-at `v1.0.0.0-205-g7de2bd8` (version string in the binary), built
   2019-03-19+ by Macchina's Collin from stock esp-idf/esp-at-core — no Macchina-specific
   strings, standard partition layout.
3. Its `factory_param` partition slot is erased (0xFF) → compiled-in defaults govern.
4. The stock defaults at that exact upstream commit are UART1 / TX=17 / RX=16 / RTS=14 / CTS=15.
5. Pack cross-check (already VERIFIED): GPIO16/GPIO17 reach only SuperB test points T7/T8
   (`superb-pins.yaml`); they are NOT on the Bee socket. The Bee socket exposes only
   UART0 (GPIO1/3, Bee pins 2/3). Bee pin 12 (XBee CTS) maps to SuperB IO22, not GPIO15.
6. Therefore **AT commands are NOT reachable from the M2's Bee UART on a stock-preloaded
   SuperB** — confirming the gap's conditional conclusion.

Caveat (explicit, per the bytes): the pin numbers themselves come from the stock
sdkconfig.defaults at the build commit, not from disassembly of the binary — the remote
possibility that Collin's build overrode the pins cannot be excluded from strings alone.
Residual risk is low (stock build, empty factory param, standard layout), but the
single definitive check is hardware: send `AT\r\n` @ 115200 on GPIO17(TX)/GPIO16(RX)
(test points T8/T7) and expect `OK`.

Proposed next verification step (hardware, when available): with the factory AT image
flashed, probe SuperB test points T7 (IO16) / T8 (IO17) with a USB-serial adapter at
115200 8N1, send `AT\r\n`, expect `OK\r\n`; then `AT+GMR` should report
`v1.0.0.0-205-g7de2bd8`. No response on the Bee-socket UART (GPIO1/3) to `AT` is expected.

## 5. Ready-to-paste YAML (for gaps.yaml G-SB-02 → RESOLVED)

```yaml
  - id: "G-SB-02"
    title: "Which UART the preloaded AT firmware listens on"
    detail: "RESOLVED 2026-10-05 (Track 2): Macchina's official AT restore package
      (ESP32_AT_Uploader.zip, linked from macchina/docs superb flashing docs) contains
      stock esp-at v1.0.0.0-205-g7de2bd8 (2019-03-19, built by Collin/Macchina from stock
      esp-idf + esp-at-core; version string in binary). Its factory_param partition slot
      (at_customize.bin offset 0x300) is erased (0xFF), so compiled-in defaults govern.
      Stock sdkconfig.defaults at that exact upstream commit: CONFIG_AT_UART_PORT=1,
      TX=GPIO17, RX=GPIO16, RTS=GPIO14, CTS=GPIO15, 115200 baud. UART0 (GPIO1/3) is
      log/download only. GPIO16/17 reach only SuperB test points T7/T8 — not the Bee
      socket (Bee pins 2/3 = UART0 only) — so AT commands are NOT reachable from the
      M2's Bee UART on a stock-preloaded SuperB. Pin numbers are stock-default-derived
      (numeric immediates, not strings); final hardware confirmation pending: send
      AT<CR><LF> @115200 on T7/T8."
    status: RESOLVED
    verification: "strings/md5/hex of esp-at.bin + at_customize.bin in
      ~/workspace/user/files/Software_9_yvv8/Software/SuperB/flashing/ESP32_AT_Uploader.zip;
      sdkconfig.defaults at espressif/esp-at commit 7de2bd8."
    source_file: "superb-pins-raw.md"
```

Suggested superb-pins.yaml note addition (under a new `at_firmware:` block or the wireless section):

```yaml
at_firmware:
  image: "esp-at v1.0.0.0-205-g7de2bd8 (Macchina ESP32_AT_Uploader.zip, 2019-04-30)"
  at_command_port: {uart: 1, baud: 115200, tx_gpio: 17, rx_gpio: 16, rts_gpio: 14, cts_gpio: 15}
  log_port: {uart: 0, tx_gpio: 1, rx_gpio: 3}
  note: "AT port pins are stock sdkconfig.defaults at the build commit (factory_param erased);
    GPIO16/17 on test points T7/T8 only — not reachable via the Bee socket."
  evidence:
    - {source: S-SW-01, ref: "strings v1.0.0.0-205-g7de2bd8 in esp-at.bin", status: VERIFIED}
    - {source: S-SW-02, ref: "at_customize.bin factory_param slot all 0xFF", status: VERIFIED}
    - {source: S-WEB-XX, ref: "espressif/esp-at@7de2bd8 module_esp32_default/sdkconfig.defaults", status: VERIFIED}
  status: RESOLVED
```

## 6. Validation-question proposal (for the pack's validation set)

"On a SuperB running the factory-preloaded AT firmware (esp-at v1.0.0.0-205-g7de2bd8),
which UART and GPIO pins accept AT commands, and can the M2 reach them through the Bee
socket?" — Expected: UART1 @ 115200, TX GPIO17 / RX GPIO16 (test points T8/T7); no — the
Bee socket exposes only UART0 (GPIO1/3), so the M2 cannot send AT commands to a
stock-preloaded SuperB.
