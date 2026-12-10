# Worker B — Online Research Findings (2026-10-05)

Method: `browser.search` + `browser.open` only. No browser navigation/login.
Retrieval date for all items: **2026-10-05**.
Evidence rules applied: official Macchina / Espressif / Digi docs = citable as VERIFIED-equivalent (new source IDs **S-WEB-01…S-WEB-12**); forum/community = reported-with-source only.

Registered new source IDs (proposed for the knowledge pack's source registry):

| ID | Source |
|---|---|
| S-WEB-01 | Macchina docs repo — `superb-docs` (github.com/macchina/docs): SuperB features, AT preload claim, 16 MB intent statement, SuperBx option |
| S-WEB-02 | Macchina docs repo — `superb-docs/hardware.md`: SuperB hardware + bootloader mode |
| S-WEB-03 | Macchina docs repo — `m2-docs/detailed-reference/12vio.md`: 12V IO current limits |
| S-WEB-04 | Macchina docs repo — `m2-docs/detailed-reference/power.md`: M2 power rails, +12V_SW/+5V_SW control |
| S-WEB-05 | Macchina docs repo — `m2-docs/m2.md`: M2 specification (1 A driver claim) |
| S-WEB-06 | Espressif ESP-AT User Guide — "How to Set AT Port Pins" (docs.espressif.com, release-v2.2.0.0_esp32) |
| S-WEB-07 | Espressif ESP-AT factory parameter table (`factory_param_data.csv` documentation; yaming116/esp-at mirror of esp-at docs) |
| S-WEB-08 | Espressif ESP-IDF Programming Guide v4.4 — "Analog to Digital Converter (ADC) - ESP32" (docs.espressif.com) |
| S-WEB-09 | Espressif esptool docs — "Boot Mode Selection - ESP32" (docs.espressif.com) |
| S-WEB-10 | Espressif ESP32-WROOM-32 / WROOM-32D+32U datasheets, Pin Definitions / Peripherals notes (Mouser-hosted official Espressif PDFs; ESP32 datasheet pin-def text via DigiKey HTML mirror) |
| S-WEB-11 | Espressif ESP-IDF Programming Guide — "Tips and Quirks - ESP32" JTAG debugging (docs.espressif.com) |
| S-WEB-12 | Digi official docs — BD (Baud Rate) command reference (docs.digi.com / digi.com) |
| S-WEB-13 | Macchina forum thread "SuperB ESP32: BLE + Wifi ==> crash due to partitions" (forum.macchina.cc, July 2020) — community, reported-with-source only |
| S-WEB-14 | Macchina `m2_12vio` library README (github.com/macchina/m2_12vio) — main fuse note; community-authored but official org |

---

## 1. G-SB-02 — Which UART does Macchina's preloaded AT firmware listen on?

**Verdict: NOT VERIFIED — no Macchina-published AT build config found.** What is verified is the default behavior of the upstream firmware Macchina points to, plus a physical consequence for the Bee socket.

Findings:

- Macchina's official SuperB docs state only: "SuperB will come preloaded with [AT Command code](https://github.com/espressif/esp32-at), allowing you to communicate with ESP32 over UART with any microcontroller using standard AT commands." (S-WEB-01, `https://github.com/macchina/docs/blob/HEAD/macchina-docs-ede4270/superb-docs/superb.md`). No baud, no UART number, no factory_param disclosed.
- Espressif's official ESP-AT doc (S-WEB-06, `https://docs.espressif.com/projects/esp-at/en/release-v2.2.0.0_esp32/Compile_and_Develop/How_to_set_AT_port_pin.html`, ESP32 Series section): the AT firmware uses **two** UARTs — log port on **UART0** (TX GPIO1, RX GPIO3 by default) and the **AT command/response port on UART1**, with pins taken from `factory_param_data.csv` (`uart_port`, `uart_tx_pin`, `uart_rx_pin`, `uart_cts_pin`, `uart_rts_pin`).
- The documented ESP32 AT default row for the WROOM-32 module (S-WEB-07): `PLATFORM_ESP32,WROOM-32,…,uart_port=1,…,uart_baudrate=115200,uart_tx_pin=17,uart_rx_pin=16,uart_cts_pin=15,uart_rts_pin=14` — i.e. **command port = UART1 @ 115200 on GPIO17 (TX) / GPIO16 (RX)**, flow control on GPIO14/15 if enabled.
- Physical consequence for the SuperB: the WROOM-32D datasheet pin definitions (S-WEB-10) place **RXD0/TXD0 on GPIO3/GPIO1** — these are the only UART pins routed to the Bee socket (pins 2/3). **GPIO16/17 are not broken out to the Bee socket.** Therefore, **if** Macchina flashed the stock `esp32-at` build for WROOM-32, AT commands are **not reachable from the M2's Bee UART** — the Bee socket would carry only the AT log/boot UART0 traffic.
- No Macchina forum post, docs page, or GitHub repo found that documents a custom AT build (e.g. command port moved to UART0). Searched: `macchina/docs` superb-docs, forum.macchina.cc, macchina GitHub org, onyx-m2-firmware (contains custom superb Arduino firmware, not AT build config).

**Follow-up recommended (for parent/root):** inspect the premade SuperB AT binary Macchina distributed (`~/workspace/user/files/Software_9_yvv8/` → SuperB/Onyx_Firmware — check for an AT .bin and `strings` it for `factory_param`/UART pin values), or ask on forum.macchina.cc. Do not record any AT-UART claim above UNVERIFIED.

---

## 2. G-SB-06 — SuperBx board schematic / design files

**Verdict: NO PUBLISHED SUPERBx SCHEMATIC OR DESIGN FILES FOUND.**

Findings:

- The Macchina docs repo `superb-docs/hardware.md` (S-WEB-02, `https://github.com/macchina/docs/blob/HEAD/macchina-docs-ede4270/superb-docs/hardware.md`) is the closest official "hardware" publication. It embeds a **rendered schematic image** `../.gitbook/assets/sch-01012_r0_schem_final-1.png` (i.e., a PNG of schematic **SCH-01012 R0** — the base SuperB board, "ESP32 Breakout") plus bootloader-mode instructions (EN/IO0). It is not CAD design files, and it is not SuperBx-specific.
- The SuperBx (ESP32-WROOM-32U, U.FL connector for external antenna) is documented in S-WEB-01 only as a **product option**: "This option uses the ESP32-WROOM-32U module, and allows you to connect your external antenna via U.FL connector… users need to provide their own antenna solution." There is a render image; no schematic, no BOM, no layout files.
- Searched: github.com/macchina org repos (found a0-hardware with schematics — A0 only, no SuperB hardware repo surfaced), macchina.cc, and general web for "SuperBx schematic" / "SCH-01012". The only SCH-01012 hit is the PNG inside the docs repo assets.

**Note for the pack:** the docs PNG (`sch-01012_r0_schem_final-1.png`) could be worth extracting from the macchina/docs git history as a visual cross-check for the SuperB pin map, but it is R0 and image-only — treat as secondary to the existing v1.1.0 PNG-verified mapping.

---

## 3. G-SB-08 — 16 MB SuperB variant: did Macchina ever ship/announce one?

**Verdict: STAYS (no 16 MB SuperB found as of 2026-10-05).** Searched: Macchina store/catalog pages, macchina/docs repo, forum.macchina.cc, macchina GitHub org.

Findings:

- Official Macchina docs (S-WEB-01) spec bullet: "Integrated **4 MB flash - we may upgrade this to 16 MB**". This is a statement of intent, not a shipped product.
- One data point that looks like 16 MB but isn't: forum.macchina.cc, July 2020 (S-WEB-13, `https://forum.macchina.cc/t/superb-esp32-ble-wifi-crash-due-to-partitions/1274`) — a user's esptool log shows "Auto-detected Flash size: 16MB". Reply from Colin (knowledgeable forum member): **"The SuperB uses an ESP32-WROOM-32D module. This module has 4MB of FLASH. Your text shows it autodetecting 16MB! That's not correct."** The user then confirmed the fix was forcing `--flash_size 4MB` (the 16 MB reading was a mis-detection artifact). Reported-with-source only, but consistent with the 4 MB hardware.
- No product listing, announcement, datasheet, or changelog for a 16 MB SuperB found anywhere.

---

## 4. G-C-08 — XBee factory default baud rate

**Verdict: CONFIRMED 9600 from official Digi documentation.**

- Digi BD (Baud Rate) command reference, XBee 3 802.15.4 (S-WEB-12): "Default: **3 (9600 baud)**" — `https://docs.digi.com/resources/documentation/digidocs/90002273/reference/r_cmd_bd.htm` (page footer: updated 24 Jun 2026).
- Same default (0x03 = 9600 b/s) on the Digi pages for XBee/XBee-PRO S2C DigiMesh (`https://docs.digi.com/resources/documentation/digidocs/90001506/reference/r_cmd_bd.htm`) and XBee 3 Cellular (`https://www.digi.com/resources/documentation/digidocs/90002258/reference/r_cmd_bd_cellular.htm`).
- Side note (unchanged): this concerns genuine Digi XBee modules; the **115200 Bee link stays a project decision** of this firmware, not a Digi default.

---

## 5. G-C-11 support + SuperB resource map inputs (Espressif official)

**(a) ADC2 unusable when WiFi is active — CONFIRMED (S-WEB-08).**
ESP-IDF Programming Guide release-v4.4, "Analog to Digital Converter (ADC) - ESP32", §ADC Channels: ADC1 = 8 channels on **GPIO32–39**; ADC2 = 10 channels on **GPIO0, 2, 4, 12–15, 25–27**. §ADC Limitations: "Since the ADC2 module is also used by the Wi-Fi, only one of them could get the preemption when using together, which means the `adc2_get_raw()` may get blocked until Wi-Fi stops, and vice versa." Also: ADC2 pins GPIO 0/2/15 are strapping pins and "cannot be used freely". URL: `https://docs.espressif.com/projects/esp-idf/en/release-v4.4/esp32/api-reference/peripherals/adc.html`.

**(b) Strapping pins + boot implications — CONFIRMED (S-WEB-10, S-WEB-09).**
ESP-WROOM-32 datasheet v1.9 §2.3 "Strapping Pins" (Espressif; content verified across mirrors) and the official esptool "Boot Mode Selection" page (`https://docs.espressif.com/projects/esptool/en/latest/esp32/advanced-topics/boot-mode-selection.html`): five strapping pins —
- **GPIO0** (internal pull-up): LOW at reset → ROM serial download bootloader; HIGH → normal SPI-flash boot.
- **GPIO2** (internal pull-down): must be LOW or floating to enter the serial bootloader; ignored in normal boot (HIGH at boot can select wrong boot mode — "Boot mode accidentally set to HSPI_FLASH_BOOT… Check GPIO2").
- **MTDI / GPIO12** (internal pull-down): selects flash voltage VDD_SDIO — default LOW = 3.3 V; driven HIGH at boot = 1.8 V flash ("May prevent flashing and/or booting if 3.3V flash is used and this pin is pulled high, causing the flash to brownout"). On WROOM-32D (3.3 V flash), GPIO12 must stay LOW at reset.
- **MTDO / GPIO15** (internal pull-up): LOW at reset silences the ROM bootloader debug log on U0TXD.
- **GPIO5** (internal pull-up): SDIO-slave timing configuration; firmware can reconfigure after boot.
Boot-mode mapping per datasheet: GPIO0 1/0 = SPI boot/download; GPIO2 0 required for download.

**(c) UART0/1/2 default pins — CONFIRMED (S-WEB-10).** ESP32 datasheet §2 Pin Definitions (Espressif content):
- UART0: **U0TXD = GPIO1, U0RXD = GPIO3** (+ U0CTS = GPIO19, U0RTS = GPIO22)
- UART1: **U1RXD = GPIO9, U1TXD = GPIO10, U1RTS = GPIO11, U1CTS = GPIO6** — all four are SPI-flash pins (below), so UART1's IO_MUX defaults are unusable on WROOM-32D; it must be routed via the GPIO matrix (which is exactly what ESP-AT does: UART1 → GPIO16/17, see G-SB-02).
- UART2: **U2RXD = GPIO16, U2TXD = GPIO17** (+ U2RTS = GPIO7, U2CTS = GPIO8 — flash pins).
Consequence for the resource map: **UART0 (GPIO1/3) is the only UART physically present on the Bee socket**; UART1/UART2 exist only if remapped through the GPIO matrix to free pins. Official WROOM-32D/32U datasheet: `https://www.mouser.li/datasheet/3/1574/1/esp32-wroom-32d_esp32-wroom-32u_datasheet_en.pdf` (Espressif doc v2.5, Mouser mirror).

**(d) SPI flash pins GPIO6–11 reserved — CONFIRMED (S-WEB-10).** WROOM-32/32D datasheet Pin Definitions note: "Pins SCK/CLK, SDO/SD0, SDI/SD1, SHD/SD2, SWP/SD3 and SCS/CMD, namely, **GPIO6 to GPIO11 are connected to the integrated SPI flash** integrated on [the module] and are **not recommended for other uses**." The Peripherals chapter adds: MotorPWM/LEDPWM/UART/I2C/I2S/SPI/RMT can be configured to **any GPIO except GPIO6–11**.

**(e) JTAG pins — CONFIRMED (S-WEB-11).** ESP-IDF "Tips and Quirks - ESP32" (JTAG debugging), docs.espressif.com: ESP32 JTAG uses **MTDO/GPIO15 = TDO, MTDI/GPIO12 = TDI, MTCK/GPIO13 = TCK, MTMS/GPIO14 = TMS** ("Do not use JTAG pins for something else"). URL: `https://docs.espressif.com/projects/esp-idf/en/release-v5.4/esp32/api-guides/jtag-debugging/tips-and-quirks.html`. Note: these four overlap strapping (GPIO12/15), ADC2 (GPIO12–15), touch, and (per the pack's Bee map) whatever Bee-socket GPIOs the SuperB schematic assigns — the pin-level overlap table lives in the pack's `pin-lookup.json`.

**(f) Other documented ESP32 peripheral conflicts relevant to the SuperB:**
- **DAC**: DAC_1 = GPIO25, DAC_2 = GPIO26 (S-WEB-10, datasheet pin defs).
- **GPIO34–39 are input-only** (no pull-ups/downs, no output) — standard ESP32 datasheet pin-def constraint; applies to any SuperB design using those module pins.
- **Touch** channels are the same pins as ADC2 (TOUCH0–TOUCH9 ↔ GPIO4, 0, 2, 15, 13, 12, 14, 27, 33, 32) — touch sensing and ADC2 share the SAR hardware (S-WEB-10).
- **GPIO16/17** are the ESP-AT default UART1 command-port pins (see G-SB-02) — a resource conflict if both stock AT assumptions and app UART use are considered.
- GPIO5/18/19/21/22/23 are the VSPI (SPI3) IO_MUX defaults (S-WEB-10) — relevant to the pack's Bee SPI0/SuperB-side mapping.

---

## 6. Bonus — Official Macchina M2 power specs

Found in the official macchina/docs repo (S-WEB-03/04/05):

- **12V IO drivers (12vio.md,** `https://github.com/macchina/docs/blob/HEAD/macchina-docs-ede4270/m2-docs/detailed-reference/12vio.md`): six driver channels — ch 1–3 HIGH-side (source to +12V), ch 4–6 LOW-side (sink to GND). "Each channel is capable of sourcing or sinking **around 1 amp of current at 12 volts before the protection fuses opens**… this is a MAXIMUM and depends ambient temperature, duty cycle, etc." Drawing max on all 6 simultaneously "would most likely exceed the limit of your car's OBD2 port fuse." There is a current-monitoring circuit (12V rail) intended to keep total draw under the car's OBD2 fuse.
- **M2 spec (m2.md):** "6 general purpose driver circuits, which can **source and sink up to 1 amp of current at 12 volts**."
- **Power rails (power.md,** `https://github.com/macchina/docs/blob/HEAD/macchina-docs-ede4270/m2-docs/detailed-reference/power.md`): M2 provides **5V @ 3 Amps and 3.3V @ 1 amp**. The **+12V_SW and +5V_SW** rails are switched by `J1850_9141_ON` (mapped pin `PS_J1850_9141`, SAM3X PB5 / pin 120 / Arduino pin 49): LOW = rails off, HIGH = rails on. (Consistent with the pack's M2 pin 49 record.)
- **Main fuse:** the macchina/m2_12vio library README (S-WEB-14, `https://github.com/macchina/m2_12vio`) notes the M2's main fuse **F1 2.6A** as the board-level overcurrent limit.
- **Not found:** a per-rail current rating specifically for the +12V_SW / +5V_SW load switches — the docs give the control signal but no amp number for those switches. Record as gap.

---

## Page-fetch failures / dead ends

- `browser.open` of a GitHub API-style repo listing was not attempted (URL-guessing rule); macchina org repo search was done via web search instead — no SuperB hardware repo surfaced.
- An `outlink_idx` follow from the ESP-AT page landed on an unrelated SDIO README (index mismatch); the needed factory-param defaults were recovered via the dedicated search instead (S-WEB-07).
- A `macchina.cc` catalog search for the 16 MB SuperB returned no product page; the only 16 MB mention anywhere is the docs "we may upgrade" line.
- No Macchina-authored statement of the preloaded AT firmware's UART/baud/factory_param was found anywhere; G-SB-02 remains open pending binary inspection or a Macchina forum answer.
