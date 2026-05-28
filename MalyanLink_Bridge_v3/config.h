// config.h — local configuration. Edit this file with your values.
//
// ⚠ This file IS tracked by git in this repo (for convenience — flashing
// works out of the box once you fill in your WiFi creds). Before pushing
// a fork, make sure no real credentials are in it. Use `config.h.example`
// as your "clean" reference if you want to reset.
#pragma once

// === WiFi ===
#define WIFI_SSID      "YOUR_SSID"
#define WIFI_PASSWORD  "YOUR_PASSWORD"

// === Web UI authentication ===
#define WEB_USER       "admin"
#define WEB_PASSWORD   "change-me-strong-pw"

// === OTA firmware updates ===
#define OTA_PASSWORD   "change-me-different-pw"

// === CSRF protection (Origin allowlist) ===
// Comma-separated. The web UI sends Origin matching one of these on every
// browser fetch; cross-site pages are blocked. Default hostname is "malyanlink".
#define ALLOWED_ORIGINS "http://malyanlink.local,http://malyanlink"

// === IP whitelist (LAN-only by default) ===
// 0 = only RFC 1918 private subnets (10/8, 172.16/12, 192.168/16),
//     169.254/16 link-local (APIPA), and 127.0.0.0/8 loopback. Default.
// 1 = allow any client IP. Only set this if you really know what you're doing.
#define ALLOW_NON_LAN  0

// === Expert mode (used by G-code blacklist) ===
// 0 = G-code blacklist active (default). 1 = bypass blacklist.
#define EXPERT_GCODE   0
