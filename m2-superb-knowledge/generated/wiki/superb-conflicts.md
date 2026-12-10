# SuperB resource conflicts & ownership invariants

The SuperB (ESP32-WROOM-32D on SCH-01012 R0) has no on-board USB: programming goes through the Bee socket UART (TXD/RXD on Bee pins 2/3) plus EN (Bee pin 5) and IO0 (Bee pin 7). Module pin 39 is the thermal/ground pad (P_GND), not a signal. Bee-socket ESP32 routing: IO0->Bee7, TXD0(GPIO1)->Bee2, RXD0(GPIO3)->Bee3, IO19(U0CTS)->Bee4, EN->Bee5, IO21->Bee6, IO15(MTDO)->Bee9, IO23->Bee11, IO22(U0RTS)->Bee12, IO14(MTMS)->Bee13, IO27->Bee14, IO26->Bee15, IO25->Bee16, IO2->Bee17, IO18->Bee18, IO33->Bee19, IO32->Bee20 (SCH-01012).

Strapping defaults: GPIO0 internal pull-up + SuperB R3 10K to 3.3V (HIGH); GPIO2 internal pull-down (LOW); GPIO12 internal pull-down (LOW); GPIO15 internal pull-up (HIGH); GPIO5 internal pull-up (HIGH).

## Conflicts

### SC1 — Boot strapping pins (GPIO0, GPIO2, GPIO5, GPIO12, GPIO15) [HIGH]

- Claimants: ESP32 ROM bootloader (boot-mode selection at reset); SuperB R3 10K pullup on GPIO0 (to 3.3V); Bee socket: GPIO0->Bee7, GPIO2->Bee17, GPIO15->Bee9; M2-side XBee DIO control on Bee pins 7/9/17
- Nature: Reset-time levels decide the boot mode: GPIO0 LOW at reset = ROM serial download bootloader; GPIO0 HIGH = normal SPI-flash boot. GPIO2 must be LOW or floating to enter the serial bootloader (HIGH at boot can select the wrong boot mode). GPIO12 (MTDI) selects flash voltage VDD_SDIO — default LOW = 3.3V; driven HIGH at boot = 1.8V flash, which brownouts the 3.3V flash on the WROOM-32D and may prevent flashing/booting. GPIO15 (MTDO) LOW at reset silences the ROM bootloader debug log on U0TXD. GPIO5 is SDIO-slave timing configuration (reconfigurable after boot). A Bee-side add-on pulling GPIO0 low at reset silently forces download boot (module will not run firmware until the pull is released and the module is reset again).
- Notes: M2-passthrough flashing relies on pulling Bee pin 7 (GPIO0) low at reset — see bee-link.yaml.
- GPIOs: 0, 2, 5, 12, 15
- Evidence: S-WEB-09:esptool 'Boot Mode Selection - ESP32': GPIO0 LOW at reset -> ROM serial download bootloader; GPIO2 must be LOW or floating for serial bootloader; GPIO12 HIGH at boot = 1.8V flash ('May prevent flashing and/or booting if 3.3V flash is used and this pin is pulled high, causing the flash to brownout') [VERIFIED]; S-WEB-10:ESP-WROOM-32 datasheet v1.9 §2.3 Strapping Pins; ESP32 datasheet boot-mode mapping: GPIO0 1/0 = SPI boot/download, GPIO2 0 required for download; GPIO15 LOW silences ROM log; GPIO5 SDIO-slave timing [VERIFIED]; S-SB-SCH:SCH-01012: GPIO0 -> XBee pin 7 with R3 10K pullup to 3.3V; GPIO2 -> XBee pin 17; GPIO15 -> XBee pin 9; GPIO12 test point T5 ONLY (not on XBee socket) [VERIFIED] [VERIFIED]

### SC2 — ADC2 (GPIO0, 2, 4, 12-15, 25-27) vs WiFi radio [HIGH]

- Claimants: WiFi / Bluetooth radio (uses the ADC2 module); App ADC2 reads on GPIO0, 2, 4, 12, 13, 14, 15, 25, 26, 27
- Nature: The ADC2 module is shared with the WiFi hardware: when WiFi is running, only one of them can hold the ADC2 preemption — adc2_get_raw() may block until WiFi stops, and vice versa. Touch channels share the same SAR hardware (TOUCH0-TOUCH9 = GPIO4, 0, 2, 15, 13, 12, 14, 27, 33, 32), so touch sensing is affected the same way. ADC1 (GPIO32-39) is unaffected. Additionally, ADC2 pins GPIO0/2/15 are strapping pins and 'cannot be used freely'. Note overlap with SC1 (GPIO0/2/12/15) and SC5 (GPIO12-15 JTAG).
- GPIOs: 0, 2, 4, 12, 13, 14, 15, 25, 26, 27
- Evidence: S-WEB-08:ESP-IDF v4.4 'ADC - ESP32' §ADC Channels: ADC1 = GPIO32-39; ADC2 = GPIO0, 2, 4, 12-15, 25-27. §ADC Limitations: 'Since the ADC2 module is also used by the Wi-Fi, only one of them could get the preemption when using together, which means the adc2_get_raw() may get blocked until Wi-Fi stops, and vice versa.' [VERIFIED]; S-WEB-08:ADC2 pins GPIO 0/2/15 are strapping pins and 'cannot be used freely' [VERIFIED]; S-WEB-10:Touch channels TOUCH0-TOUCH9 = GPIO4, 0, 2, 15, 13, 12, 14, 27, 33, 32 share the ADC2 SAR hardware [VERIFIED] [VERIFIED]

### SC3 — UART default pins vs Bee socket routing [MEDIUM]

- Claimants: M2<->SuperB Bee data link (needs a UART on Bee pins 2/3); ESP-AT stock firmware (AT command port on UART1, GPIO17/16; factory defaults); Integrated SPI flash (UART1 IO_MUX defaults land on flash pins)
- Nature: UART0 (U0TXD=GPIO1, U0RXD=GPIO3, + U0CTS=GPIO19, U0RTS=GPIO22) is the ONLY UART physically present on the Bee socket (TXD0->Bee2, RXD0->Bee3, U0CTS->Bee4, U0RTS->Bee12). UART1 IO_MUX defaults are U1RXD=GPIO9, U1TXD=GPIO10, U1RTS=GPIO11, U1CTS=GPIO6 — all four are SPI-flash pins, unusable on the WROOM-32D. UART2 defaults are U2RXD=GPIO16, U2TXD=GPIO17 (usable in principle, on test points T7/T8) with U2RTS=GPIO7, U2CTS=GPIO8 (flash pins). Any use of UART1/UART2 beyond the defaults must be routed through the GPIO matrix to free pins. CONSEQUENCE: if Macchina flashed the stock esp32-at build for WROOM-32 (command port = UART1 @115200 on GPIO17 TX / GPIO16 RX), AT commands are NOT reachable from the M2's Bee UART — the Bee socket carries only the AT log/boot UART0 traffic (open gap G-SB-02).
- GPIOs: 1, 3, 6, 9, 10, 11, 16, 17, 19, 22
- Evidence: S-WEB-10:ESP32 datasheet §2 Pin Definitions: UART0 U0TXD=GPIO1/U0RXD=GPIO3/U0CTS=GPIO19/U0RTS=GPIO22; UART1 U1RXD=GPIO9/U1TXD=GPIO10/U1RTS=GPIO11/U1CTS=GPIO6 (SPI-flash pins); UART2 U2RXD=GPIO16/U2TXD=GPIO17/U2RTS=GPIO7/U2CTS=GPIO8 [VERIFIED]; S-WEB-06:ESP-AT 'How to Set AT Port Pins' (ESP32): AT firmware uses UART0 (TX GPIO1, RX GPIO3) as the log port and UART1 as the AT command/response port [VERIFIED]; S-WEB-07:ESP32 AT factory defaults for WROOM-32: uart_port=1, uart_baudrate=115200, uart_tx_pin=17, uart_rx_pin=16, uart_cts_pin=15, uart_rts_pin=14 [VERIFIED]; S-SB-SCH:SCH-01012: only GPIO1/GPIO3 (+GPIO19/GPIO22) UART pins reach the Bee socket [VERIFIED] [VERIFIED]

### SC4 — SPI flash pins GPIO6-GPIO11 (reserved) [HIGH]

- Claimants: Integrated SPI flash on the WROOM-32D (SCK/CLK, SDO/SD0, SDI/SD1, SHD/SD2, SWP/SD3, SCS/CMD); VSPI (SPI3) IO_MUX defaults (GPIO5/18/19/21/22/23) — note GPIO6-11 are NOT among the routable set
- Nature: GPIO6 to GPIO11 are hardwired to the module's integrated SPI flash and are 'not recommended for other uses'. The ESP32 peripherals (MotorPWM/LEDPWM/UART/I2C/I2S/SPI/RMT) can be routed to any GPIO EXCEPT GPIO6-11. Touching these pins in firmware (output drive, pull changes) risks bricking the module; they do not reach the Bee socket, so the danger is firmware misconfiguration, not wiring.
- GPIOs: 6, 7, 8, 9, 10, 11
- Evidence: S-WEB-10:WROOM-32/32D datasheet Pin Definitions note: 'Pins SCK/CLK, SDO/SD0, SDI/SD1, SHD/SD2, SWP/SD3 and SCS/CMD, namely, GPIO6 to GPIO11 are connected to the integrated SPI flash ... and are not recommended for other uses.' Peripherals chapter: routable to 'any GPIO except GPIO6-11' [VERIFIED] [VERIFIED]

### SC5 — JTAG pins (GPIO12-15) shared with Bee socket pins 8/9/13 [LOW]

- Claimants: ESP32 JTAG debugger (MTDI/GPIO12=TDI, MTCK/GPIO13=TCK, MTMS/GPIO14=TMS, MTDO/GPIO15=TDO); Bee socket: IO13(MTCK)->Bee pin 8, IO14(MTMS)->Bee pin 13, IO15(MTDO)->Bee pin 9; ADC2 (GPIO12-15) and touch; strapping (GPIO12/15)
- Nature: The four JTAG pins overlap strapping (GPIO12/15), ADC2 (GPIO12-15), touch, and the Bee socket (GPIO13->Bee8, GPIO14->Bee13, GPIO15->Bee9; GPIO12 is on test point T5 only). While JTAG debugging is active, Bee pins 8/9/13 must not be driven by the M2 as XBee control lines. In normal (non-JTAG) use they are free GPIOs/ADC2/touch.
- GPIOs: 12, 13, 14, 15
- Evidence: S-WEB-11:ESP-IDF 'Tips and Quirks - ESP32' JTAG debugging: MTDO/GPIO15=TDO, MTDI/GPIO12=TDI, MTCK/GPIO13=TCK, MTMS/GPIO14=TMS ('Do not use JTAG pins for something else') [VERIFIED]; S-SB-SCH:SCH-01012: IO13->XBee pin 8, IO14->XBee pin 13, IO15->XBee pin 9; IO12 test point T5 ONLY [VERIFIED] [VERIFIED]

### SC6 — GPIO26 — DAC_2 vs LED D1 vs Bee pin 15 [LOW]

- Claimants: SuperB LED D1 (active-high, R1 68ohm to GND); ESP32 DAC_2 output; Bee socket pin 15 (IO26)
- Nature: GPIO26 (module pin 11) drives LED D1 via R1 68ohm to GND (active-high), is also ESP32 DAC_2, and reaches Bee pin 15. Using DAC_2 as an analog output also lights the LED and backdrives Bee pin 15; driving Bee pin 15 from the M2 side sinks current through the LED/R1 to GND.
- GPIOs: 26
- Evidence: S-SB-SCH:SCH-01012: net from module pin 11 (IO26) -> R1 68ohm -> D1 anode; D1 cathode -> GND; IO26 -> XBee pin 15 [VERIFIED]; S-WEB-10:DAC_1 = GPIO25, DAC_2 = GPIO26 [VERIFIED]; S-SB-DOC:blink example: 'Change the three instances of LED_BUILTIN to 26', digitalWrite(26, HIGH) // turn the LED on [VERIFIED] [VERIFIED]

### SC7 — GPIO25 — DAC_1 vs Bee pin 16 [LOW]

- Claimants: ESP32 DAC_1 output; Bee socket pin 16 (IO25)
- Nature: GPIO25 (module pin 10) is DAC_1 and reaches Bee pin 16. ADC2 member (see SC2) and touch-adjacent; no LED or strapping conflict.
- GPIOs: 25
- Evidence: S-WEB-10:DAC_1 = GPIO25 [VERIFIED]; S-SB-SCH:SCH-01012: IO25 -> XBee pin 16 [VERIFIED] [VERIFIED]

### SC8 — GPIO34-39 input-only (T1-T4, ADC1) [MEDIUM]

- Claimants: SuperB test points T1 (GPIO36), T2 (GPIO39), T3 (GPIO34), T4 (GPIO35); ADC1 (GPIO34/35/36/39 = ADC1_CH6/CH7/CH0/CH3)
- Nature: GPIO34, 35, 36, 39 are input-only: no digital output, no internal pull-ups/downs. On the SuperB they are test points T1-T4 and ADC1 inputs; they do not reach the Bee socket. Attempting pinMode(OUTPUT) or digitalWrite on these GPIOs silently does nothing.
- Notes: GPIO32/33 are included as claimants only insofar as they are often grouped with the ADC1/test-point pins; they ARE full I/O (unlike 34-39).
- GPIOs: 32, 33, 34, 35, 36, 39
- Evidence: S-WEB-10:ESP32 datasheet pin definitions: GPIO34-39 are input-only (no pull-ups/downs, no output) [VERIFIED]; S-SB-SCH:SCH-01012: T1=GPIO36, T2=GPIO39, T3=GPIO34, T4=GPIO35; none reach the XBee socket [VERIFIED] [VERIFIED]

## Invariants

### INV-SB-STRAP

- Rule: At reset, GPIO0 must be HIGH for SPI-flash boot (held by SuperB R3 10K pullup unless download boot is intended); GPIO2 must be LOW/floating; GPIO12 must be LOW (3.3V flash — never pull it HIGH at reset); GPIO15 LOW silences the ROM log on U0TXD. No Bee-side device may pull GPIO0 low at reset unless a download-boot/flashing procedure is in progress.
- Test: Before resetting the module for normal boot, assert Bee pin 7 (GPIO0) is undriven HIGH and no add-on drives it low.
- Evidence: S-WEB-09:esptool 'Boot Mode Selection - ESP32' [VERIFIED]; S-WEB-10:strapping pin definitions [VERIFIED]; S-SB-SCH:R3 10K pullup on GPIO0; Bee pin mapping [VERIFIED] [VERIFIED]

### INV-SB-ADC2

- Rule: While the WiFi/Bluetooth radio is active, analog sensing must use ADC1 (GPIO32-39) only. ADC2 reads (GPIO0, 2, 4, 12-15, 25-27) are blocked/arbitrated by the radio and may hang.
- Test: Any firmware analog read path asserts WiFi is stopped before calling adc2_get_raw(), or uses an ADC1 channel.
- Evidence: S-WEB-08:ESP-IDF v4.4 ADC Limitations: adc2_get_raw() may get blocked until Wi-Fi stops [VERIFIED] [VERIFIED]

### INV-SB-FLASH-PINS

- Rule: Firmware must NEVER configure GPIO6-11 as GPIO outputs or alter their pull state — they are the integrated SPI flash interface. Peripheral routing excludes GPIO6-11.
- Test: Pin-init review: no pinMode()/gpio_config() call targets GPIO6-11.
- Evidence: S-WEB-10:GPIO6-11 connected to integrated SPI flash, 'not recommended for other uses'; peripherals routable to 'any GPIO except GPIO6-11' [VERIFIED] [VERIFIED]

### INV-SB-UART0

- Rule: The M2<->SuperB Bee data link is UART0 (TXD0=GPIO1, RXD0=GPIO3) only. UART1/UART2 exist only if remapped through the GPIO matrix to free pins — their IO_MUX defaults collide with SPI flash (UART1) or reach test points only (UART2 GPIO16/17 = T7/T8).
- Test: SuperB firmware configures Serial on pins 1/3 (UART0); any second serial uses the GPIO matrix to non-flash, non-strapping pins.
- Evidence: S-WEB-10:UART0/1/2 default pin definitions [VERIFIED]; S-SB-SCH:Bee socket UART routing [VERIFIED] [VERIFIED]

_Generated by scripts/build.py — do not hand-edit._
