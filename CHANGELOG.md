# Changelog

All notable changes to this project will be documented in this file.

## v3.1 — 2026-05-27 (initial public release)

### Added
- Self-built WebSocket server (RFC 6455, port 81) for real-time status push
- HTTP Basic Auth on all web endpoints
- CSRF-token protection (synchronizer pattern, 256-bit, rotates per boot)
- IP whitelist (RFC 1918 local subnets + 169.254/16 link-local + loopback)
- Origin-header check on HTTP and WebSocket upgrade
- OTA password protection
- G-code blacklist (`M0`, `M1`, `M30`, `M48`, `M92`, `M111`, `M118`, `M201`, `M203`, `M204`, `M205`, `M226`, `M280`, `M500`, `M501`, `M502`, `M503`, `M851`, `M928`, `M999`, plus `G29 D`)
- Random fallback-AP password generated at boot (12-character base32, shown on splash + serial)
- Tabbed web UI mirroring the touch display (MAIN / TEMP / MOVE / FAN / INFO) with responsive layout
- `config.h.example` template + tracked `config.h` ready-to-edit with placeholder values
- Profile verification tags: `[BENCH-TESTED]` / `[BINARY-DERIVED]` / `[CONFIG-BASED]`
- `static_assert(PROFILE_COUNT)` for compile-time profile-array consistency
- Touch-mirror server aliases: `motors`, `homexy`, `homez`, `fanoff`, `autoreport`, `retract`, `prime`, plus parametric `e:N`, `b:N`, `feed:N`, `fan:N`, `flow:N`, `mv:axis:mm`

### Changed
- Web UI refresh: from `setTimeout(reload, 4000)` to WebSocket push (with HTTP-polling fallback at 4 s)
- Fallback-AP password no longer hardcoded — random base32 per boot
- Profile classification clarified (M300 was "~80% verified", now correctly tagged `[BINARY-DERIVED]`)
- Default `ACTIVE_PROFILE` is now `PROFILE_GENERIC_MARLIN` (auto-detect) instead of a specific board
- Watchdog `last_rx` no longer falsely reset by re-poll path — separate `last_watchdog` timer
- UART buffer 255 → 512 bytes (M115 capabilities output no longer truncated)
- `b_target` parser no longer misreads extruder-target into bed slot when `bi == -1`

### Security
- Layered defense: Basic-Auth + CSRF-token + IP-whitelist + Origin-check
- Defaults are restrictive: LAN-only, no remote, no anonymous access
- HTTPS / rate-limiting / per-user accounts deferred to future versions

### Hardware verified
- Geeetech A10 / GT2560 V4.0 (PURPLNOVA Lab, 2026)

### Binary-derived (from FW analysis — not bench-tested)
- Malyan M300, Malyan M200 / M320

### Config-based profile entries (from Marlin Configurations / community docs — untested)

In profile-array order:

- Creality Ender 3 / Pro
- Creality Ender 3 V2
- Creality CR-10 / CR-10S (⚠ 5 V — level shifter required)
- BTT SKR V1.3 / V1.4
- Anycubic i3 Mega / Mega-S (⚠ 5 V — level shifter required)
- Prusa MK2S / MK3 / MK3S
- MKS Robin Nano V1/V2/V3
- Anet A8 / A6 (⚠ 5 V — level shifter required)
- Artillery Sidewinder X1 / X2 / Genius
- Generic Marlin (auto-detect — `PROFILE_GENERIC_MARLIN`, default)

## v3 — internal, not publicly released

- Touch UI (5 tabs), 13 printer profiles, auto-baud-detect via M115
- HW-458 (ESP32-2432S028) port from the MalyanLink ESP8266 predecessor
