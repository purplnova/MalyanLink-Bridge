/**
 * ============================================================
 * MalyanLink Bridge — profiles.h
 * Printer Profile Database
 * Developer: PURPLNOVA
 * ============================================================
 *
 * Sources:
 *   - MarlinFirmware/Configurations (github.com/MarlinFirmware/Configurations)
 *   - bigtreetech/BIGTREETECH-SKR-mini-E3
 *   - knutwurst/Marlin-2-0-x-Anycubic-i3-MEGA-S
 *   - Hardware verified: Geeetech A10 / GT2560 V4.0 (PURPLNOVA Lab, 2026)
 *   - Community research: OctoPrint forums, RepRap wiki, BTT docs
 *
 * HOW TO USE:
 *   Set ACTIVE_PROFILE to one of the profile names below.
 *   Or leave as PROFILE_AUTO for baud-rate auto-detection.
 *
 * ADDING A NEW PROFILE:
 *   1. Run M115 via Arduino IDE Serial Monitor on your printer
 *   2. Note BAUDRATE, MACHINE_TYPE, capabilities
 *   3. Run M503 for material presets and steps/mm
 *   4. Add a new entry below and submit a PR or email nira.wav@gmail.com
 *
 * VERIFICATION TAGS:
 *   [BENCH-TESTED]    Flashed and run against physical hardware
 *   [BINARY-DERIVED]  Derived from original firmware binary analysis;
 *                     pinout from hardware documentation
 *   [CONFIG-BASED]    From Marlin Configurations / community sources;
 *                     plausible but not verified
 *
 * Always verify on your specific board revision. Marlin printers
 * vary between firmware versions, board revisions, and host-port
 * wiring. UART voltage (3.3 V vs 5 V) must be checked — a level
 * shifter is mandatory for 5 V boards.
 * ============================================================
 */

#pragma once

// ============================================================
// PROFILE STRUCT
// ============================================================
struct PrinterProfile {
  const char* id;              // Short identifier
  const char* name;            // Human-readable name
  const char* board;           // Mainboard
  uint32_t    baud;            // UART baud rate
  const char* uart_label;      // Header label on PCB
  float       uart_voltage;    // 3.3 or 5.0
  bool        autoreport_temp; // AUTOREPORT_TEMP capability
  bool        has_progress;    // PROGRESS capability
  bool        has_eeprom;      // EEPROM capability
  bool        is_delta;        // Delta kinematics
  // Material presets (E=extruder, B=bed) — from M145 or defaults
  int pla_e; int pla_b;
  int petg_e; int petg_b;
  int abs_e;  int abs_b;
  // Notes
  const char* notes;
};

// ============================================================
// PROFILES
// ============================================================

// ── MARLIN PROFILES ──────────────────────────────────────────

// [1] GEEETECH A10 / GT2560 V4.0 — [BENCH-TESTED]
// Source: M115 + M503 output, PURPLNOVA Lab 2026
// UART: MC-TX / MC-RX / PGND1 on board back, right of display connector
// Voltage: 3.3V TTL confirmed — no level shifter needed
const PrinterProfile PROFILE_GEEETECH_A10 = {
  "geeetech_a10",
  "Geeetech A10",
  "GT2560 V4.0",
  250000,
  "MC-TX / MC-RX / PGND1",
  3.3f,
  true,   // AUTOREPORT_TEMP:1 — use M155 S3
  false,  // PROGRESS:0
  true,   // EEPROM:1
  false,
  215, 55,   // PLA  — from M145 S0
  235, 70,   // PETG
  240, 90,   // ABS  — from M145 S1
  "Steps: X80.30 Y80.30 Z400.00 E93.00. PID E: P25.22 I2.68 D59.39. PID B: P182.46 I35.92 D231.70."
};

// [2] CREALITY ENDER 3 / ENDER 3 PRO — [CONFIG-BASED] · Stock Board V1 (8-bit)
// Source: MarlinFirmware/Configurations CrealityV1
// UART: TFT header / WiFi header (varies by board revision)
// Note: Stock 8-bit board (ATmega1284P) uses 115200
// 4.2.2 board (32-bit) also 115200 on WiFi header
const PrinterProfile PROFILE_ENDER3 = {
  "ender3",
  "Creality Ender 3 / 3 Pro",
  "Creality V1 / V4.2.2",
  115200,
  "WiFi / TFT header",
  3.3f,
  false,  // Stock Marlin 1.x — no AUTOREPORT
  false,
  true,
  false,
  200, 60,
  235, 70,
  240, 100,
  "Stock 8-bit: 115200. 4.2.2 32-bit: also 115200. WiFi header near USB port on V4.2.2."
};

// [3] CREALITY ENDER 3 V2 — [CONFIG-BASED] · BTT SKR Mini E3 V2/V3 upgrade or stock 4.2.2
// Source: BTT official configs, community verified
// UART: TFT header at 250000 on BTT boards
const PrinterProfile PROFILE_ENDER3_V2_BTT = {
  "ender3v2_btt",
  "Ender 3 V2 (BTT SKR Mini E3)",
  "BTT SKR Mini E3 V2.0 / V3.0",
  250000,
  "TFT header (PA9/PA10)",
  3.3f,
  true,   // Marlin 2.x with AUTOREPORT
  false,
  true,
  false,
  200, 60,
  235, 70,
  240, 100,
  "BTT SKR Mini E3 V2: SERIAL_PORT 2 for WiFi header. TFT header runs at 250000. 3.3V logic confirmed."
};

// [4] CREALITY CR-10 / CR-10S — [CONFIG-BASED] · 5V UART, level shifter required
// Source: MarlinFirmware/Configurations, community
// UART: AUX-1 on RAMPS-based boards
const PrinterProfile PROFILE_CR10 = {
  "cr10",
  "Creality CR-10 / CR-10S",
  "RAMPS 1.4 / MK8 / Creality custom",
  115200,
  "AUX-1 (pins 2+3)",
  5.0f,   // ⚠️ 5V on RAMPS AUX-1 — use level shifter!
  false,
  false,
  true,
  false,
  200, 60,
  235, 70,
  240, 100,
  "⚠️ RAMPS AUX-1 is 5V — requires 5V→3.3V level shifter before connecting HW-458."
};

// [5] BTT SKR V1.3 / V1.4 — [CONFIG-BASED] · LPC1768/LPC1769
// Source: BTT docs, community
// UART: dedicated WiFi/BT header, 3.3V
const PrinterProfile PROFILE_BTT_SKR = {
  "btt_skr",
  "BTT SKR V1.3 / V1.4",
  "BTT SKR V1.3 / V1.4 (LPC176x)",
  250000,
  "WIFI / BT header",
  3.3f,
  true,
  false,
  true,
  false,
  200, 60,
  235, 70,
  240, 100,
  "WiFi header clearly labeled on board. 3.3V TTL. SERIAL_PORT_3 in Marlin config."
};

// [6] ANYCUBIC i3 MEGA / MEGA-S — [CONFIG-BASED] · 5V UART, level shifter required
// Source: knutwurst/Marlin-2-0-x-Anycubic-i3-MEGA-S, community OctoPrint forums
// ⚠️ IMPORTANT: Stock baud is 115200 on USB, but WiFi UART header runs 500000!
// Stock board: Trigorilla (ATmega2560 based), 5V logic
const PrinterProfile PROFILE_ANYCUBIC_I3_MEGA = {
  "anycubic_i3mega",
  "Anycubic i3 Mega / Mega-S",
  "Trigorilla (ATmega2560)",
  500000,  // WiFi UART = 500000, NOT 115200!
  "WiFi header (labeled on board)",
  5.0f,    // ⚠️ 5V board — level shifter required!
  false,   // Stock Marlin 1.x
  false,
  true,
  false,
  200, 60,
  235, 70,
  240, 100,
  "⚠️ TWO issues: (1) WiFi UART baud is 500000 not 115200. (2) Board is 5V — level shifter required."
};

// [7] PRUSA MK2S / MK3 / MK3S — [CONFIG-BASED]
// Source: Prusa Research firmware, community
// UART: EINSY header / dedicated connector
// Prusa uses custom Marlin fork — most standard G-codes work
const PrinterProfile PROFILE_PRUSA_MK3 = {
  "prusa_mk3",
  "Prusa MK2S / MK3 / MK3S",
  "EINSY Rambo / Mini Rambo",
  115200,
  "UART header near EINSY slot",
  3.3f,
  false,  // Prusa fork — AUTOREPORT not standard
  false,
  true,
  false,
  215, 60,
  240, 85,
  255, 100,
  "Prusa custom Marlin fork. Standard G-codes work. Some M-codes differ. Test thoroughly."
};

// [8] MKS ROBIN NANO V1/V2/V3 — [CONFIG-BASED]
// Source: MKS docs, community
// UART: MT-TX / MT-RX header, 3.3V
const PrinterProfile PROFILE_MKS_ROBIN_NANO = {
  "mks_robin_nano",
  "MKS Robin Nano V1/V2/V3",
  "MKS Robin Nano",
  250000,
  "MT-TX / MT-RX",
  3.3f,
  true,   // Marlin 2.x on V3
  false,
  true,
  false,
  200, 60,
  235, 70,
  240, 100,
  "V1/V2: may use older Marlin. V3: full Marlin 2.x, AUTOREPORT confirmed."
};

// [9] ANET A8 / A6 — [CONFIG-BASED] · 5V UART, level shifter required
// Source: MarlinFirmware/Configurations Anet examples
// Board: Anet V1.0 (ATmega1284P), 5V
// ⚠️ Very old board, 5V logic, limited UART header
const PrinterProfile PROFILE_ANET_A8 = {
  "anet_a8",
  "Anet A8 / A6",
  "Anet V1.0 (ATmega1284P)",
  115200,
  "AUX port / check silkscreen",
  5.0f,   // ⚠️ 5V
  false,
  false,
  true,
  false,
  200, 60,
  235, 70,
  240, 100,
  "⚠️ 5V board — level shifter required. Old 8-bit board, limited capabilities."
};

// [10] ARTILLERY SIDEWINDER X1 / X2 / GENIUS — [CONFIG-BASED]
// Source: Artillery community docs
// UART: WiFi header on board, 3.3V
const PrinterProfile PROFILE_ARTILLERY = {
  "artillery_sidewinder",
  "Artillery Sidewinder X1/X2 / Genius",
  "MKS Robin Nano (Artillery variant)",
  250000,
  "WiFi header",
  3.3f,
  true,
  false,
  true,
  false,
  200, 60,
  235, 75,
  245, 100,
  "Artillery uses MKS Robin Nano variant. WiFi header present and confirmed 3.3V."
};

// ── MALYAN PROFILES ──────────────────────────────────────────

// [11] MALYAN M300 — [BINARY-DERIVED] · from M300 stock FW reverse-engineering
// Source: Firmware binary dump + reverse engineering, PURPLNOVA 2024
// Board: ESP8266EX UI board with ILI9488 display
// Protocol: Custom JSON-like wrapper (NOT standard G-Code)
// Note: Delta printer — kinematics differ from cartesian
// Note: ~80% functionality verified on 2019 hardware/firmware combo
//       Other revisions may have different protocol variants
const PrinterProfile PROFILE_MALYAN_M300 = {
  "malyan_m300",
  "Malyan M300 (Delta, 2019)",
  "Malyan ESP8266EX UI Board",
  115200,
  "UART header (CH341 flash port)",
  3.3f,
  false,  // Custom protocol — no standard AUTOREPORT
  false,
  false,
  true,   // IS DELTA
  190, 0,    // PLA (delta, no heated bed on M300)
  230, 0,    // PETG
  240, 0,    // ABS
  "~80% verified on 2019 binary. Delta printer, no bed. Custom {C:} {J:} {P:} {RC:} protocol."
};

// [12] MALYAN M200 / M320 — [BINARY-DERIVED] · M300 family, not bench-tested
// Source: Assumed same protocol family as M300, not confirmed
const PrinterProfile PROFILE_MALYAN_M200 = {
  "malyan_m200",
  "Malyan M200 / M320",
  "Malyan ESP8266EX",
  115200,
  "UART header",
  3.3f,
  false,
  false,
  false,
  false,
  200, 60,
  235, 70,
  240, 100,
  "⚠️ UNVERIFIED — protocol assumed similar to M300 but not confirmed. Send firmware dump!"
};

// ── GENERIC FALLBACK ─────────────────────────────────────────

// [13] GENERIC MARLIN — auto-detect fallback (baud=0 triggers detect_baud())
// Used when no specific profile matches or after baud-scan
const PrinterProfile PROFILE_GENERIC_MARLIN = {
  "generic_marlin",
  "Generic Marlin Printer",
  "Unknown",
  0,      // 0 = auto-detect
  "check board silkscreen for WIFI/BT/AUX header",
  3.3f,
  false,  // unknown — will enable after M115 response
  false,
  false,
  false,
  200, 60,
  235, 70,
  240, 100,
  "Auto-detect mode. Tries 250000 → 115200 → 500000. Run M115 to verify capabilities."
};

// ============================================================
// BAUD AUTO-DETECTION ORDER
// Covers 99%+ of all Marlin printers
// ============================================================
const uint32_t BAUD_CANDIDATES[] = { 250000, 115200, 500000, 57600 };
const uint8_t  BAUD_CANDIDATE_COUNT = 4;

// ============================================================
// PROFILE REGISTRY
// ============================================================
const PrinterProfile* ALL_PROFILES[] = {
  &PROFILE_GEEETECH_A10,
  &PROFILE_ENDER3,
  &PROFILE_ENDER3_V2_BTT,
  &PROFILE_CR10,
  &PROFILE_BTT_SKR,
  &PROFILE_ANYCUBIC_I3_MEGA,
  &PROFILE_PRUSA_MK3,
  &PROFILE_MKS_ROBIN_NANO,
  &PROFILE_ANET_A8,
  &PROFILE_ARTILLERY,
  &PROFILE_MALYAN_M300,
  &PROFILE_MALYAN_M200,
  &PROFILE_GENERIC_MARLIN
};
const uint8_t PROFILE_COUNT = 13;
static_assert(sizeof(ALL_PROFILES) / sizeof(ALL_PROFILES[0]) == PROFILE_COUNT,
              "PROFILE_COUNT must match ALL_PROFILES length");

// ============================================================
// ACTIVE PROFILE — change this to match your printer
// ============================================================
// Options: PROFILE_GEEETECH_A10, PROFILE_ENDER3, PROFILE_ENDER3_V2_BTT,
//          PROFILE_CR10, PROFILE_BTT_SKR, PROFILE_ANYCUBIC_I3_MEGA,
//          PROFILE_PRUSA_MK3, PROFILE_MKS_ROBIN_NANO, PROFILE_ANET_A8,
//          PROFILE_ARTILLERY, PROFILE_MALYAN_M300, PROFILE_MALYAN_M200,
//          PROFILE_GENERIC_MARLIN (auto-detect)
#define ACTIVE_PROFILE PROFILE_GENERIC_MARLIN
