# MalyanLink Bridge

An ESP32-based WiFi + touch-display bridge for 3D printers running Marlin firmware.
The successor to MalyanLink (ESP8266, passive 9-bit SPI sniffing), generalized to UART —
drop-in upgrade for old printers, no firmware patch required.

> ⚠ **Early development.** Bench-tested on a single printer (Geeetech A10 / GT2560 V4.0).
> All other entries in the profile database are derived from firmware analysis or Marlin
> configurations and are **not** verified against physical hardware. Expect rough edges.
> Bug reports and verified-on-X confirmations welcome.

## Why this exists

OctoPrint runs on a Raspberry Pi, needs a microSD, runs Linux, takes 30 s to boot. Overkill
for users who just want to start a print and walk away. The MalyanLink Bridge is a single
ESP32 board that boots in ~2 s, never needs an OS update, and costs less than the Pi's case.

## Hardware

| | |
|---|---|
| **Board** | ESP32-2432S028 ("CYD" / HW-458, ~€10) |
| **Display** | ILI9341 240×320 with XPT2046 resistive touch |
| **Connection** | UART (RX/TX/GND + 5 V) from the printer's host port |

Other ESP32 + display combinations require a custom `User_Setup.h` for TFT_eSPI.

## Features

- **Tabbed touch UI** (MAIN / TEMP / MOVE / FAN / INFO) for printing without phone or PC
- **Tabbed web UI** mirroring the touch screen, accessible at `http://malyanlink.local`
- **Real-time status push** via WebSocket (port 81, self-built RFC 6455), with HTTP polling fallback
- **Auto-baud-detect** via M115 handshake
- **Profile database** with 13 entries — material presets, UART voltage, board-specific quirks
- **Auth-protected by default:** HTTP Basic Auth + CSRF token + IP whitelist + Origin check
- **OTA updates** via Arduino IDE (password-protected, port 3232)
- **Bidirectional control** — pause / resume / preheat / G-code commands from the UI

## Compatibility

The bridge connects to any printer running Marlin firmware with an exposed UART header
(which is most of them). Profile entries are tagged by verification level:

### ✅ Bench-tested
| Profile | Mainboard | Notes |
|---|---|---|
| Geeetech A10 | GT2560 V4.0 | 3.3 V UART, MC-TX / MC-RX / PGND1 |

### 🔬 Binary-derived (from original FW analysis — not bench-tested)
| Profile | Mainboard | Notes |
|---|---|---|
| Malyan M300 | Malyan ESP8266EX UI board | Delta, custom protocol |
| Malyan M200 / M320 | Malyan ESP8266EX | M300 family |

### 📖 Config-based (from Marlin Configurations / community docs — untested)
| Profile | Mainboard | Notes |
|---|---|---|
| Creality Ender 3 / Pro | Creality V1 / V4.2.2 | 3.3 V |
| Creality Ender 3 V2 | BTT SKR Mini E3 V2/V3 or stock 4.2.2 | 3.3 V |
| Creality CR-10 / CR-10S | RAMPS 1.4 / MK8 | ⚠ 5 V — level shifter required |
| BTT SKR V1.3 / V1.4 | LPC1768 / LPC1769 | 3.3 V |
| Anycubic i3 Mega / Mega-S | Trigorilla (ATmega2560) | ⚠ 5 V — level shifter required |
| Prusa MK2S / MK3 / MK3S | EINSY / Mini Rambo | 3.3 V |
| MKS Robin Nano V1/V2/V3 | MKS Robin Nano | 3.3 V |
| Anet A8 / A6 | Anet V1.0 | ⚠ 5 V — level shifter required |
| Artillery Sidewinder X1 / X2 / Genius | MKS Robin Nano (Artillery) | 3.3 V |
| Generic Marlin | unknown | auto-detect fallback (default `ACTIVE_PROFILE`) |

> **Always verify on your specific board revision.** Marlin printers vary between firmware
> versions, board revisions, and host-port wiring. UART voltage (3.3 V vs 5 V) must be
> checked — a level shifter is mandatory for 5 V boards.

## Build

### Arduino IDE settings
| | |
|---|---|
| Board | ESP32 Dev Module |
| Partition Scheme | Default 4 MB with spiffs |
| CPU Frequency | 240 MHz |
| Upload Speed | 921600 |

### Libraries
- [TFT_eSPI](https://github.com/Bodmer/TFT_eSPI) (Bodmer)
- [XPT2046_Touchscreen](https://github.com/PaulStoffregen/XPT2046_Touchscreen) (Paul Stoffregen)

WebSocket, SHA-1, base64, and the hardware RNG are part of the ESP32 core — no extra library needed.

### Steps
1. Install both libraries above
2. Copy this repo's `MalyanLink_Bridge_v3/User_Setup.h` over the one in your TFT_eSPI library folder.
   **Back up the existing `User_Setup.h` first** if you have other TFT_eSPI projects — overwriting it changes their pin map.
3. Open `MalyanLink_Bridge_v3.ino` in Arduino IDE
4. Open `config.h` (already in the sketch folder with placeholder values) and edit:
   - `WIFI_SSID` / `WIFI_PASSWORD` (your network)
   - `WEB_USER` / `WEB_PASSWORD` (web UI login)
   - `OTA_PASSWORD` (Arduino IDE network upload)
   `config.h.example` is kept as a clean reference if you ever want to reset.
5. Open `profiles.h`. The default `ACTIVE_PROFILE` is `PROFILE_GENERIC_MARLIN` (auto-detect baud + capabilities via M115). Change it to a specific entry like `PROFILE_ENDER3` if you want to skip the detection probe.
6. Flash

> ⚠ **If you fork this repo:** `config.h` is tracked by git. Before pushing your fork to a public remote, make sure no real credentials are in `config.h`. Either reset it from `config.h.example`, or add `MalyanLink_Bridge_v3/config.h` to your own `.gitignore`.

## Security

The bridge is designed for trusted LAN use. Defense layers per endpoint:

| Layer | `/` (root) | `/cmd` | `/status` | `/update` |
|---|:---:|:---:|:---:|:---:|
| IP whitelist (RFC 1918 + link-local + loopback) | ✓ | ✓ | ✓ | ✓ |
| HTTP Basic Auth | ✓ | ✓ | ✓ | ✓ |
| Origin header check | | ✓ | | ✓ |
| CSRF token (`X-CSRF-Token` header) | | ✓ | | |
| G-code blacklist | | ✓ | | |

The WebSocket upgrade on port 81 requires the CSRF token as a URL parameter, validates the Origin header, and runs the same LAN-only check.

- **CSRF token:** 256-bit hex, rotated per boot, embedded as `<meta name="csrf-token">` in the page (same-origin policy keeps it from cross-site scripts).
- **AP fallback:** if STA WiFi fails to connect, the bridge starts an AP `MalyanLink-Setup` with a random 12-character password generated at boot, shown on both the splash screen and the serial console.
- **G-code blacklist:** factory reset, EEPROM operations, debug-mode overrides, mechanics-overwriting commands. Set `EXPERT_GCODE=1` in `config.h` to bypass.

**Deferred to future versions:** HTTPS/TLS, rate-limiting, per-user accounts. Run on a trusted network until those land.

## Adding a printer profile

1. Connect the printer via USB and run `M115` in Arduino IDE's Serial Monitor
2. Note `BAUDRATE`, `MACHINE_TYPE`, and the capabilities
3. Run `M503` for material presets and steps/mm
4. Add a new entry to `profiles.h` following the existing pattern
5. Tag it correctly:
   - `[BENCH-TESTED]` — after physical verification
   - `[BINARY-DERIVED]` — extracted from stock firmware
   - `[CONFIG-BASED]` — from Marlin Configurations or community docs

Pull requests welcome.

## License

[MIT](LICENSE).

---

Part of [PURPLNOVA](https://purplnova.ddnsfree.com/) · Built in Braunschweig, Germany

[Deutsche Version: README.de.md](README.de.md)
