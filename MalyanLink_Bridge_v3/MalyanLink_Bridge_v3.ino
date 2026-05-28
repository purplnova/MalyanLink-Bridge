/**
 * ============================================================
 * MalyanLink Bridge v3
 * Hardware:  HW-458 (ESP32-2432S028) — ILI9341 + XPT2046
 * Developer: PURPLNOVA
 * ============================================================
 *
 * QUICK START:
 *   1. Copy config.h.example to config.h
 *   2. Fill in WIFI_SSID / WIFI_PASSWORD / WEB_PASSWORD / OTA_PASSWORD
 *   3. (Optional) Open profiles.h and change ACTIVE_PROFILE — default is
 *      PROFILE_GENERIC_MARLIN which auto-detects baud + capabilities via M115
 *   4. Flash — done
 *
 * WIRING — Geeetech A10 / GT2560 V4.0:
 *   HW-458 Serial Header    GT2560 back (right of display connector)
 *   TX (IO27)          →    MC-RX
 *   RX (IO22)          →    MC-TX
 *   GND                →    PGND1
 *   VIN                →    NOT connected
 *
 * WIRING — Creality Ender 3 (4.2.2 board):
 *   TX (IO27)          →    WiFi header TX
 *   RX (IO22)          →    WiFi header RX
 *   GND                →    GND
 *
 * ⚠️ Some boards (CR-10, Anet A8, Anycubic i3 Mega) use 5V logic.
 *    Use a level shifter for those! See profiles.h uart_voltage field.
 *
 * ARDUINO IDE:
 *   Board:            ESP32 Dev Module
 *   Partition Scheme: Default 4MB with spiffs
 *   CPU Frequency:    240MHz
 *   Upload Speed:     921600
 *
 * LIBRARIES:
 *   TFT_eSPI (Bodmer)
 *   XPT2046_Touchscreen (Paul Stoffregen)
 * ============================================================
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>
#include <ArduinoOTA.h>
#include <esp_random.h>
#include "mbedtls/sha1.h"
#include "mbedtls/base64.h"
#include "profiles.h"
#include "config.h"
#include "websocket_types.h"

// ============================================================
// AUTH HELPER
// ============================================================
#define REQUIRE_AUTH() \
  if (!server.authenticate(WEB_USER, WEB_PASSWORD)) { \
    return server.requestAuthentication(); \
  }

// ============================================================
// LAN GUARD
// ============================================================
// Allow only RFC 1918 private subnets unless ALLOW_NON_LAN=1 in config.h.
// Network-layer check — runs BEFORE auth so a remote attacker can't even
// probe for valid credentials.
inline bool isLocalSubnet(IPAddress ip) {
  if (ALLOW_NON_LAN) return true;
  if (ip[0] == 10) return true;                                  // 10/8
  if (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) return true;   // 172.16/12
  if (ip[0] == 192 && ip[1] == 168) return true;                 // 192.168/16
  if (ip[0] == 169 && ip[1] == 254) return true;                 // 169.254/16 link-local (APIPA)
  if (ip[0] == 127) return true;                                 // loopback
  return false;
}

#define REQUIRE_LAN() \
  if (!isLocalSubnet(server.client().remoteIP())) { \
    return server.send(403, "text/plain", "Local LAN only"); \
  }

// ============================================================
// ORIGIN GUARD (CSRF / CSWSH protection)
// ============================================================
// Permissive: if no Origin header (curl, native clients) → allow.
// If Origin present but not in ALLOWED_ORIGINS (config.h) → block.
// Browsers always send Origin on fetch/XHR/form-POST → CSRF attacks blocked.
inline bool isAllowedOrigin(const String& origin) {
  if (origin.length() == 0) return true;  // no header → not a browser request

  // Check 1: static allowlist from config.h (mDNS/hostname-based)
  String allowed = ALLOWED_ORIGINS;
  int start = 0;
  while (start < (int)allowed.length()) {
    int end = allowed.indexOf(',', start);
    if (end < 0) end = allowed.length();
    String item = allowed.substring(start, end);
    item.trim();
    if (item == origin) return true;
    start = end + 1;
  }

  // Check 2: same-origin against our own IP (handles DHCP-assigned addresses)
  String our_ip_origin = "http://" + WiFi.localIP().toString();
  if (origin == our_ip_origin) return true;
  // Check 3: same-origin against AP-mode IP (so the setup-AP web UI works)
  String our_ap_origin = "http://" + WiFi.softAPIP().toString();
  if (origin == our_ap_origin) return true;

  return false;
}

#define REQUIRE_ORIGIN() \
  if (!isAllowedOrigin(server.header("Origin"))) { \
    return server.send(403, "text/plain", "Cross-origin blocked"); \
  }

// ============================================================
// CSRF TOKEN (synchronizer pattern, in-memory, rotates per boot)
// ============================================================
// The web UI fetches csrf_token from <meta name="csrf-token"> on load,
// then sends it back as X-CSRF-Token on every fetch. Cross-origin pages
// can't read our meta tag (same-origin policy), so they can't forge requests.
#define REQUIRE_CSRF() \
  if (server.header("X-CSRF-Token") != csrf_token) { \
    return server.send(403, "text/plain", "CSRF token mismatch"); \
  }

// ============================================================
// KONFIGURATION
// ============================================================
const char* HOSTNAME      = "malyanlink";

// Printer UART pins on HW-458
#define PRINTER_TX  27
#define PRINTER_RX  22

// Touch pins HW-458 (XPT2046 on HSPI)
#define XPT_CS   33
#define XPT_IRQ  36
#define XPT_CLK  25
#define XPT_MISO 39
#define XPT_MOSI 32

// Touch calibration — adjust from INFO tab raw values if needed
#define TOUCH_X_MIN  300
#define TOUCH_X_MAX 3800
#define TOUCH_Y_MIN  300
#define TOUCH_Y_MAX 3800

#define DISPLAY_UPD_MS 800

// ============================================================
// FARBEN
// ============================================================
#define C_BG     0x0208
#define C_PANEL  0x0C41
#define C_ACCENT 0xC7E0
#define C_WHITE  0xFFFF
#define C_GRAY   0x8410
#define C_DGRAY  0x2104
#define C_RED    0xF800
#define C_ORANGE 0xFC60
#define C_BLUE   0x045F
#define C_GREEN  0x07E0
#define C_YELLOW 0xFFE0

// ============================================================
// OBJEKTE
// ============================================================
TFT_eSPI tft = TFT_eSPI();
SPIClass touchSPI(HSPI);
XPT2046_Touchscreen ts(XPT_CS, XPT_IRQ);
WebServer server(80);

// Active profile — set in profiles.h
const PrinterProfile* profile = &ACTIVE_PROFILE;

// ============================================================
// DRUCKER STATE
// ============================================================
struct PrinterState {
  float e_temp    = 0;
  float e_target  = 0;
  float b_temp    = 0;
  float b_target  = 0;
  int   progress  = 0;
  bool  printing  = false;
  bool  online    = false;
  float x_pos     = 0;
  float y_pos     = 0;
  float z_pos     = 0;
  int   fan_speed = 0;
  int   feed_rate = 100;
  bool  autoreport_active = false;
  String status_msg = "CONNECTING";
} ps;

// ============================================================
// SCREENS
// ============================================================
enum Screen { SCR_MAIN, SCR_TEMP, SCR_MOVE, SCR_FAN, SCR_INFO };
Screen current_screen = SCR_MAIN;

unsigned long last_poll      = 0;
unsigned long last_draw      = 0;
unsigned long last_rx        = 0;
bool          full_redraw    = true;
String        uart_buf       = "";
String        wifi_ip        = "---";
String        ap_password    = "";  // generated on boot if STA fails
String        csrf_token     = "";  // 64-hex-char token, rotated each boot

// ============================================================
// WEBSOCKET STATE (port 81, self-built RFC 6455 server)
// (types + constants live in websocket_types.h so that Arduino's
//  auto-prototype generator knows WSClient at the top of the file.)
// ============================================================
WiFiServer    ws_server(WS_PORT);
WSClient      ws_clients[WS_MAX_CLIENTS];
uint32_t      active_baud    = 0;

// Touch state
bool     touch_down     = false;
bool     touch_consumed = false;
uint16_t touch_x = 0, touch_y = 0;
uint16_t touch_raw_x = 0, touch_raw_y = 0;

// ============================================================
// BAUD AUTO-DETECTION
// ============================================================
bool detect_baud() {
  Serial.println("[BAUD] Auto-detecting...");
  for (uint8_t i = 0; i < BAUD_CANDIDATE_COUNT; i++) {
    uint32_t b = BAUD_CANDIDATES[i];
    Serial.printf("[BAUD] Trying %d...\n", b);
    Serial1.end();
    delay(50);
    Serial1.begin(b, SERIAL_8N1, PRINTER_RX, PRINTER_TX);
    delay(100);
    Serial1.println("M115");
    unsigned long t = millis();
    while (millis() - t < 600) {
      if (Serial1.available()) {
        String line = Serial1.readStringUntil('\n');
        line.trim();
        if (line.indexOf("FIRMWARE") != -1 || line.indexOf("ok") != -1 ||
            line.indexOf("T:") != -1 || line.indexOf("Cap:") != -1) {
          active_baud = b;
          Serial.printf("[BAUD] Found: %d\n", b);
          return true;
        }
      }
      yield();
    }
  }
  Serial.println("[BAUD] Auto-detect failed — defaulting to 115200");
  active_baud = 115200;
  Serial1.begin(115200, SERIAL_8N1, PRINTER_RX, PRINTER_TX);
  return false;
}

// ============================================================
// UART / MARLIN PROTOKOLL
// ============================================================
void marlin_send(const char* cmd) {
  Serial1.println(cmd);
  Serial.printf("[TX] %s\n", cmd);
}

void marlin_sendf(const char* fmt, ...) {
  char buf[64];
  va_list a; va_start(a, fmt); vsnprintf(buf, sizeof(buf), fmt, a); va_end(a);
  marlin_send(buf);
}

// Malyan protocol wrapper
void malyan_send(const char* cmd) {
  Serial1.println(cmd);
  Serial.printf("[TX-MALYAN] %s\n", cmd);
}

// Marlin 1.1.x / 2.x parser
// ok T:185.0 /200.0 B:55.0 /60.0 @:127 B@:0
void parse_marlin(const String& line) {
  if (line.length() == 0) return;
  last_rx = millis();

  if (line.startsWith("ok") || line.indexOf("T:") != -1) {
    ps.online = true;

    int ti = line.indexOf("T:");
    if (ti != -1) ps.e_temp = line.substring(ti + 2).toFloat();
    int tsi = line.indexOf(" /", ti);
    if (tsi != -1) ps.e_target = line.substring(tsi + 2).toFloat();

    int bi = line.indexOf("B:");
    if (bi != -1) ps.b_temp = line.substring(bi + 2).toFloat();
    int bsi = (bi != -1) ? line.indexOf(" /", bi) : -1;
    if (bsi != -1) ps.b_target = line.substring(bsi + 2).toFloat();

    ps.status_msg = ps.printing ? "PRINTING" : "IDLE";
  }

  // M114 position
  if (line.indexOf("X:") != -1 && line.indexOf("Y:") != -1) {
    int xi = line.indexOf("X:"); if (xi != -1) ps.x_pos = line.substring(xi + 2).toFloat();
    int yi = line.indexOf("Y:"); if (yi != -1) ps.y_pos = line.substring(yi + 2).toFloat();
    int zi = line.indexOf("Z:"); if (zi != -1) ps.z_pos = line.substring(zi + 2).toFloat();
  }

  // M115 capabilities — enable autoreport if supported
  if (line.indexOf("Cap:AUTOREPORT_TEMP:1") != -1) {
    if (!ps.autoreport_active) {
      marlin_send("M155 S3");
      ps.autoreport_active = true;
      Serial.println("[CAP] AUTOREPORT_TEMP enabled via M155 S3");
    }
  }
}

// Malyan protocol parser
// T185/190P50/50I  (idle)
// T185/190P50/50/75P  (printing at 75%)
void parse_malyan(const String& line) {
  if (line.length() < 3) return;
  last_rx = millis();

  if (line.startsWith("T")) {
    ps.online = true;
    // T<e_cur>/<e_tgt>P<b_cur>/<b_tgt>[/<progress>]<status>
    int slash1 = line.indexOf('/');
    int P = line.indexOf('P');
    if (slash1 != -1) ps.e_temp = line.substring(1, slash1).toFloat();
    if (slash1 != -1 && P != -1) ps.e_target = line.substring(slash1 + 1, P).toFloat();

    if (P != -1) {
      int slash2 = line.indexOf('/', P);
      int slash3 = line.indexOf('/', slash2 + 1);
      if (slash2 != -1) ps.b_temp = line.substring(P + 1, slash2).toFloat();
      if (slash3 != -1) {
        ps.b_target = line.substring(slash2 + 1, slash3).toFloat();
        // Progress
        String rest = line.substring(slash3 + 1);
        ps.progress = rest.toInt();
        ps.printing = line.endsWith("P");
      } else {
        ps.b_target = line.substring(slash2 + 1).toFloat();
      }
    }

    char status = line.charAt(line.length() - 1);
    if (status == 'I') { ps.printing = false; ps.status_msg = "IDLE"; }
    else if (status == 'P') { ps.printing = true; ps.status_msg = "PRINTING"; }
    else if (status == 'S') ps.status_msg = "STANDBY";
  }
}

void uart_process() {
  while (Serial1.available()) {
    char c = Serial1.read();
    if (c == '\n') {
      uart_buf.trim();
      if (uart_buf.length() > 0) {
        Serial.printf("[RX] %s\n", uart_buf.c_str());
        if (profile->is_delta || strcmp(profile->id, "malyan_m300") == 0 ||
            strcmp(profile->id, "malyan_m200") == 0) {
          parse_malyan(uart_buf);
        } else {
          parse_marlin(uart_buf);
        }
      }
      uart_buf = "";
    } else if (uart_buf.length() < 512) {
      // 512 fits M115 capabilities output even on chatty Marlin builds.
      uart_buf += c;
    }
  }
}

// ============================================================
// DRUCKER KOMMANDOS — Profil-agnostisch
// ============================================================
void cmd_poll() {
  if (profile->is_delta || strncmp(profile->id, "malyan", 6) == 0) {
    malyan_send("{S:I}");
  } else {
    if (!ps.autoreport_active) marlin_send("M105");
  }
}

void cmd_home_all() {
  if (strncmp(profile->id, "malyan", 6) == 0) malyan_send("{P:H}");
  else { marlin_send("G28"); ps.status_msg = "HOMING..."; }
}

void cmd_set_e(int t) {
  if (strncmp(profile->id, "malyan", 6) == 0) {
    char buf[16]; snprintf(buf, sizeof(buf), "{C:T0%03d}", t);
    malyan_send(buf);
  } else {
    marlin_sendf("M104 S%d", t);
  }
  ps.e_target = t;
}

void cmd_set_b(int t) {
  if (strncmp(profile->id, "malyan", 6) == 0) {
    char buf[16]; snprintf(buf, sizeof(buf), "{C:P0%02d}", t);
    malyan_send(buf);
  } else {
    marlin_sendf("M140 S%d", t);
  }
  ps.b_target = t;
}

void cmd_set_fan(int s)  { if (strncmp(profile->id, "malyan", 6) != 0) marlin_sendf("M106 S%d", s); ps.fan_speed = s; }
void cmd_fan_off()       { if (strncmp(profile->id, "malyan", 6) != 0) marlin_send("M107"); ps.fan_speed = 0; }
void cmd_set_feed(int f) { marlin_sendf("M220 S%d", f); ps.feed_rate = f; }
void cmd_get_pos()       { marlin_send("M114"); }
void cmd_motors_off()    { marlin_send("M84"); }

void cmd_cancel() {
  if (strncmp(profile->id, "malyan", 6) == 0) {
    malyan_send("{P:X}");
  } else {
    marlin_send("M104 S0"); marlin_send("M140 S0");
    marlin_send("M107");    marlin_send("M84");
  }
  ps.printing = false; ps.progress = 0;
  ps.e_target = 0; ps.b_target = 0; ps.fan_speed = 0;
  ps.status_msg = "CANCELLED";
}

void cmd_estop() {
  if (strncmp(profile->id, "malyan", 6) == 0) malyan_send("{P:X}");
  else marlin_send("M112");
  ps.status_msg = "E-STOP!";
}

void cmd_pause() {
  if (strncmp(profile->id, "malyan", 6) == 0) malyan_send("{P:H}");
  else marlin_send("M600");
  ps.status_msg = "PAUSED";
}

void cmd_resume() {
  if (strncmp(profile->id, "malyan", 6) == 0) malyan_send("{P:P}");
  ps.status_msg = "PRINTING";
}

void cmd_move(char ax, float mm) {
  marlin_send("G91");
  marlin_sendf("G1 %c%.2f F3000", ax, mm);
  marlin_send("G90");
}

// Profile-based material presets
void preset_pla()  { cmd_set_e(profile->pla_e);  cmd_set_b(profile->pla_b);  if (profile->pla_b  > 0) cmd_set_fan(255); }
void preset_petg() { cmd_set_e(profile->petg_e); cmd_set_b(profile->petg_b); if (profile->petg_b > 0) cmd_set_fan(128); }
void preset_abs()  { cmd_set_e(profile->abs_e);  cmd_set_b(profile->abs_b);  cmd_fan_off(); }
void preset_off()  { cmd_set_e(0); cmd_set_b(0); cmd_fan_off(); }

// ============================================================
// TOUCH
// ============================================================
void touch_update() {
  if (ts.tirqTouched() && ts.touched()) {
    TS_Point p = ts.getPoint();
    touch_raw_x = p.x; touch_raw_y = p.y;
    uint16_t mx = constrain(map(p.x, TOUCH_X_MIN, TOUCH_X_MAX, 0, 239), 0, 239);
    uint16_t my = constrain(map(p.y, TOUCH_Y_MIN, TOUCH_Y_MAX, 0, 319), 0, 319);
    if (!touch_down) {
      touch_x = mx; touch_y = my;
      touch_down = true; touch_consumed = false;
      Serial.printf("[TOUCH] x=%d y=%d\n", mx, my);
    }
  } else {
    touch_down = false;
  }
}

bool hit(int x, int y, int w, int h) {
  if (!touch_down || touch_consumed) return false;
  if (touch_x >= x && touch_x <= x+w && touch_y >= y && touch_y <= y+h) {
    touch_consumed = true; return true;
  }
  return false;
}

// ============================================================
// DRAW HELPERS
// ============================================================
void draw_header(const char* title) {
  tft.fillRect(0, 0, 240, 26, C_PANEL);
  tft.setTextColor(C_ACCENT); tft.setTextDatum(ML_DATUM); tft.setTextSize(1);
  tft.drawString("MALYANLINK", 6, 13);
  tft.setTextColor(C_WHITE); tft.setTextDatum(MC_DATUM);
  tft.drawString(title, 120, 13);
  tft.fillCircle(228, 13, 5, ps.online ? C_ACCENT : C_RED);
}

bool btn(int x, int y, int w, int h, const char* lbl,
         uint16_t bg=C_PANEL, uint16_t fg=C_WHITE, uint16_t border=0x2945) {
  bool tapped = hit(x, y, w, h);
  tft.fillRoundRect(x, y, w, h, 4, tapped ? fg : bg);
  tft.drawRoundRect(x, y, w, h, 4, border);
  tft.setTextColor(tapped ? bg : fg);
  tft.setTextDatum(MC_DATUM); tft.setTextSize(1);
  tft.drawString(lbl, x+w/2, y+h/2);
  return tapped;
}

bool btn_a(int x,int y,int w,int h,const char* l) { return btn(x,y,w,h,l,C_ACCENT,C_BG,C_ACCENT); }
bool btn_r(int x,int y,int w,int h,const char* l) { return btn(x,y,w,h,l,0x2000,C_RED,C_RED); }

void draw_bar(int x,int y,int w,int h,float cur,float max_v,uint16_t col) {
  tft.drawRect(x,y,w,h,C_DGRAY); tft.fillRect(x+1,y+1,w-2,h-2,C_DGRAY);
  if (max_v > 0) { int f=constrain((int)(cur/max_v*(w-2)),0,w-2); if(f>0) tft.fillRect(x+1,y+1,f,h-2,col); }
}

void draw_nav() {
  const char* labels[] = {"MAIN","TEMP","MOVE","FAN","INFO"};
  Screen screens[] = {SCR_MAIN,SCR_TEMP,SCR_MOVE,SCR_FAN,SCR_INFO};
  for (int i = 0; i < 5; i++) {
    bool active = current_screen == screens[i];
    int x = i * 48;
    tft.fillRect(x, 300, 47, 20, active ? C_ACCENT : C_PANEL);
    tft.drawRect(x, 300, 47, 20, active ? C_ACCENT : C_DGRAY);
    tft.setTextColor(active ? C_BG : C_GRAY);
    tft.setTextDatum(MC_DATUM); tft.setTextSize(1);
    tft.drawString(labels[i], x+23, 310);
    if (hit(x, 300, 47, 20) && !active) { current_screen = screens[i]; full_redraw = true; }
  }
}

// ============================================================
// SCREENS
// ============================================================
void draw_main() {
  tft.fillScreen(C_BG);
  draw_header("STATUS");
  char buf[32];

  // Extruder
  tft.fillRoundRect(4,32,114,72,4,C_PANEL);
  tft.setTextColor(C_GRAY); tft.setTextDatum(ML_DATUM); tft.setTextSize(1);
  tft.drawString("HOTEND", 10, 44);
  snprintf(buf,sizeof(buf),"%.0f",ps.e_temp);
  tft.setTextColor(C_ACCENT); tft.setTextSize(2); tft.drawString(buf,10,62);
  tft.setTextSize(1); tft.setTextColor(C_GRAY);
  snprintf(buf,sizeof(buf),"/%.0fC",ps.e_target); tft.drawString(buf,56,62);
  draw_bar(8,84,106,8,ps.e_temp,ps.e_target>0?ps.e_target:280,C_ORANGE);

  // Bett (skip for delta)
  tft.fillRoundRect(122,32,114,72,4,C_PANEL);
  tft.setTextColor(C_GRAY); tft.drawString(profile->is_delta?"DELTA":"BED",128,44);
  snprintf(buf,sizeof(buf),"%.0f",ps.b_temp);
  tft.setTextColor(profile->is_delta?C_GRAY:C_ACCENT); tft.setTextSize(2);
  tft.drawString(profile->is_delta?"---":buf,128,62);
  if (!profile->is_delta) {
    tft.setTextSize(1); tft.setTextColor(C_GRAY);
    snprintf(buf,sizeof(buf),"/%.0fC",ps.b_target); tft.drawString(buf,174,62);
    draw_bar(126,84,106,8,ps.b_temp,ps.b_target>0?ps.b_target:120,C_RED);
  }

  // Progress
  tft.fillRoundRect(4,110,232,36,4,C_PANEL);
  tft.setTextColor(C_GRAY); tft.setTextDatum(ML_DATUM); tft.drawString("PROGRESS",10,122);
  snprintf(buf,sizeof(buf),"%d%%",ps.progress);
  tft.setTextColor(C_WHITE); tft.setTextDatum(MR_DATUM); tft.drawString(buf,232,122);
  tft.fillRect(8,130,224,10,C_DGRAY);
  int pw=(ps.progress*224)/100; if(pw>0) tft.fillRect(8,130,pw,10,C_ACCENT);

  // Status + profile
  tft.setTextColor(ps.online?C_ACCENT:C_RED); tft.setTextDatum(ML_DATUM);
  tft.drawString(ps.status_msg.c_str(),8,155);
  tft.setTextColor(C_DGRAY); tft.setTextDatum(MR_DATUM);
  tft.drawString(profile->id,232,155);

  // Buttons
  if (btn(4,  168,74,34,"HOME"))     cmd_home_all();
  if (btn(83, 168,74,34,"PAUSE"))    cmd_pause();
  if (btn_r(162,168,74,34,"ESTOP"))  cmd_estop();
  if (btn_r(4,  208,114,34,"CANCEL")) cmd_cancel();
  if (btn(122, 208,114,34,"MOTORS")) cmd_motors_off();

  draw_nav();
}

void draw_temp() {
  tft.fillScreen(C_BG);
  draw_header("TEMPERATURE");
  char buf[40];

  tft.fillRoundRect(4,32,232,52,4,C_PANEL);
  snprintf(buf,sizeof(buf),"E: %.0f / %.0f C",ps.e_temp,ps.e_target);
  tft.setTextColor(C_ORANGE); tft.setTextDatum(ML_DATUM); tft.setTextSize(1);
  tft.drawString(buf,12,50);
  if (!profile->is_delta) {
    snprintf(buf,sizeof(buf),"B: %.0f / %.0f C",ps.b_temp,ps.b_target);
    tft.setTextColor(C_RED); tft.drawString(buf,12,70);
  }

  tft.setTextColor(C_GRAY); tft.drawString("MATERIAL PRESETS",8,98);
  if (btn_a(4,  106,54,36,"PLA"))  preset_pla();
  if (btn_a(62, 106,54,36,"PETG")) preset_petg();
  if (btn_a(120,106,54,36,"ABS"))  preset_abs();
  if (btn_r(178,106,54,36,"OFF"))  preset_off();

  // Profile-specific presets shown in small text
  snprintf(buf,sizeof(buf),"PLA %d/%d  PETG %d/%d  ABS %d/%d",
    profile->pla_e,profile->pla_b,profile->petg_e,profile->petg_b,profile->abs_e,profile->abs_b);
  tft.setTextColor(C_DGRAY); tft.setTextDatum(MC_DATUM); tft.drawString(buf,120,152);

  tft.setTextColor(C_GRAY); tft.setTextDatum(ML_DATUM); tft.drawString("HOTEND",8,164);
  if (btn(4,  172,54,30,"150C")) cmd_set_e(150);
  if (btn(62, 172,54,30,"185C")) cmd_set_e(185);
  if (btn(120,172,54,30,"200C")) cmd_set_e(200);
  if (btn_r(178,172,54,30,"OFF")) cmd_set_e(0);

  if (!profile->is_delta) {
    tft.setTextColor(C_GRAY); tft.drawString("BED",8,212);
    if (btn(4,  220,54,30,"40C"))  cmd_set_b(40);
    if (btn(62, 220,54,30,"60C"))  cmd_set_b(60);
    if (btn(120,220,54,30,"100C")) cmd_set_b(100);
    if (btn_r(178,220,54,30,"OFF")) cmd_set_b(0);
  }

  if (btn_r(4,260,232,30,"ALL OFF")) preset_off();

  draw_nav();
}

void draw_move() {
  tft.fillScreen(C_BG);
  draw_header(profile->is_delta ? "MOVE (DELTA)" : "MOVE / JOG");
  char buf[40];

  snprintf(buf,sizeof(buf),"X:%.1f  Y:%.1f  Z:%.1f",ps.x_pos,ps.y_pos,ps.z_pos);
  tft.fillRoundRect(4,32,232,24,4,C_PANEL);
  tft.setTextColor(C_ACCENT); tft.setTextDatum(MC_DATUM); tft.setTextSize(1);
  tft.drawString(buf,120,44);

  tft.setTextColor(C_GRAY); tft.setTextDatum(ML_DATUM); tft.drawString("X",8,70);
  if (btn(4,  78,54,32,"X-10")) cmd_move('X',-10);
  if (btn(62, 78,54,32,"X-1"))  cmd_move('X',-1);
  if (btn(120,78,54,32,"X+1"))  cmd_move('X', 1);
  if (btn(178,78,54,32,"X+10")) cmd_move('X', 10);

  tft.setTextColor(C_GRAY); tft.drawString("Y",8,120);
  if (btn(4,  128,54,32,"Y-10")) cmd_move('Y',-10);
  if (btn(62, 128,54,32,"Y-1"))  cmd_move('Y',-1);
  if (btn(120,128,54,32,"Y+1"))  cmd_move('Y', 1);
  if (btn(178,128,54,32,"Y+10")) cmd_move('Y', 10);

  tft.setTextColor(C_GRAY); tft.drawString("Z",8,170);
  if (btn(4,  178,54,32,"Z-1"))  cmd_move('Z',-1);
  if (btn(62, 178,54,32,"Z-.1")) cmd_move('Z',-0.1);
  if (btn(120,178,54,32,"Z+.1")) cmd_move('Z', 0.1);
  if (btn(178,178,54,32,"Z+1"))  cmd_move('Z', 1);

  if (btn(4,  218,74,30,"HOME XY"))  { marlin_send("G28 X Y"); }
  if (btn(83, 218,74,30,"HOME Z"))   { marlin_send("G28 Z"); }
  if (btn(162,218,74,30,"UPDATE"))   cmd_get_pos();

  tft.setTextColor(C_GRAY);
  snprintf(buf,sizeof(buf),"FEED: %d%%",ps.feed_rate); tft.drawString(buf,8,258);
  if (btn(4,  264,54,24,"50%"))  cmd_set_feed(50);
  if (btn(62, 264,54,24,"100%")) cmd_set_feed(100);
  if (btn(120,264,54,24,"150%")) cmd_set_feed(150);
  if (btn(178,264,54,24,"200%")) cmd_set_feed(200);

  draw_nav();
}

void draw_fan() {
  tft.fillScreen(C_BG);
  draw_header("FAN / FLOW");
  char buf[40];

  if (profile->is_delta) {
    tft.setTextColor(C_GRAY); tft.setTextDatum(MC_DATUM); tft.setTextSize(1);
    tft.drawString("Fan control not available", 120, 160);
    tft.drawString("for Malyan delta profile", 120, 176);
    draw_nav(); return;
  }

  int fan_pct = (ps.fan_speed*100)/255;
  snprintf(buf,sizeof(buf),"FAN: %d%%  (%d/255)",fan_pct,ps.fan_speed);
  tft.fillRoundRect(4,32,232,24,4,C_PANEL);
  tft.setTextColor(C_ACCENT); tft.setTextDatum(MC_DATUM); tft.setTextSize(1);
  tft.drawString(buf,120,44);
  draw_bar(8,62,224,14,ps.fan_speed,255,C_BLUE);

  tft.setTextColor(C_GRAY); tft.setTextDatum(ML_DATUM); tft.drawString("FAN SPEED",8,88);
  if (btn_r(4,  96,44,34,"OFF"))  cmd_fan_off();
  if (btn(52,  96,44,34,"25%"))  cmd_set_fan(64);
  if (btn(100, 96,44,34,"50%"))  cmd_set_fan(128);
  if (btn(148, 96,44,34,"75%"))  cmd_set_fan(192);
  if (btn_a(196,96,40,34,"MAX")) cmd_set_fan(255);

  tft.setTextColor(C_GRAY); tft.drawString("FLOW RATE",8,142);
  if (btn(4,  150,54,30,"75%"))  marlin_send("M221 S75");
  if (btn(62, 150,54,30,"100%")) marlin_send("M221 S100");
  if (btn(120,150,54,30,"110%")) marlin_send("M221 S110");
  if (btn(178,150,54,30,"125%")) marlin_send("M221 S125");

  tft.setTextColor(C_GRAY); tft.drawString("EXTRUDER (cold)",8,192);
  if (btn(4,  200,112,30,"RETRACT 5mm")) {
    marlin_send("M302 P1"); marlin_send("G91"); marlin_send("G1 E-5 F300"); marlin_send("G90");
  }
  if (btn(120,200,116,30,"PRIME 5mm")) {
    marlin_send("M302 P1"); marlin_send("G91"); marlin_send("G1 E5 F300"); marlin_send("G90");
  }

  tft.setTextColor(C_GRAY); tft.drawString("EEPROM",8,242);
  if (btn(4,  250,112,28,"SAVE M500"))    marlin_send("M500");
  if (btn(120,250,116,28,"LOAD M501"))    marlin_send("M501");

  draw_nav();
}

void draw_info() {
  tft.fillScreen(C_BG);
  draw_header("INFO / DIAG");
  char buf[48];

  // Profile info
  tft.fillRoundRect(4,32,232,44,4,C_PANEL);
  tft.setTextColor(C_ACCENT); tft.setTextDatum(ML_DATUM); tft.setTextSize(1);
  tft.drawString(profile->name,10,44);
  tft.setTextColor(C_GRAY);
  snprintf(buf,sizeof(buf),"%s  %lu baud  %.1fV TTL",profile->board,active_baud,profile->uart_voltage);
  tft.drawString(buf,10,60);
  tft.drawString(profile->uart_label,10,72);

  // WiFi
  tft.fillRoundRect(4,82,232,44,4,C_PANEL);
  tft.setTextColor(C_WHITE); tft.drawString(wifi_ip.c_str(),10,94);
  snprintf(buf,sizeof(buf),"RSSI: %d dBm",WiFi.RSSI());
  tft.setTextColor(C_GRAY); tft.drawString(buf,10,110);
  tft.drawString("http://malyanlink.local  /update /status",10,122);

  // State
  tft.fillRoundRect(4,132,232,44,4,C_PANEL);
  snprintf(buf,sizeof(buf),"E:%.1f/%.1f  B:%.1f/%.1f",ps.e_temp,ps.e_target,ps.b_temp,ps.b_target);
  tft.setTextColor(C_WHITE); tft.drawString(buf,10,144);
  snprintf(buf,sizeof(buf),"X:%.1f Y:%.1f Z:%.1f  FAN:%d%%",ps.x_pos,ps.y_pos,ps.z_pos,(ps.fan_speed*100)/255);
  tft.drawString(buf,10,158);
  tft.setTextColor(ps.online?C_GREEN:C_RED);
  tft.drawString(ps.online?(ps.autoreport_active?"ONLINE (AUTOREPORT)":"ONLINE"):"OFFLINE",10,172);

  // Touch debug
  snprintf(buf,sizeof(buf),"TOUCH RAW: %d / %d  MAP: %d / %d",touch_raw_x,touch_raw_y,touch_x,touch_y);
  tft.setTextColor(C_DGRAY); tft.drawString(buf,8,186);

  // Diag buttons
  if (btn(4,  196,74,28,"M105"))  { marlin_send("M105"); }
  if (btn(83, 196,74,28,"M114"))  cmd_get_pos();
  if (btn(162,196,74,28,"M115"))  marlin_send("M115");
  if (btn(4,  230,74,28,"M119"))  marlin_send("M119");
  if (btn(83, 230,74,28,"M503"))  marlin_send("M503");
  if (btn(162,230,74,28,"M155"))  { marlin_send("M155 S3"); ps.autoreport_active=true; }
  if (btn_r(4,264,232,24,"EMERGENCY STOP")) cmd_estop();

  draw_nav();
}

// ============================================================
// WEB SERVER
// ============================================================
void web_root() {
  REQUIRE_LAN();
  REQUIRE_AUTH();
  // 384 — snprintf'd card HTML grows to ~210 chars (HOTEND/BED/PROGRESS/INFO state).
  // 128 silently truncated the closing </div> tags and broke the grid layout on MAIN.
  char buf[384];
  String h = "<!DOCTYPE html><html><head><meta charset=UTF-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<meta name=csrf-token content='";
  h += csrf_token;
  h += "'><title>MalyanLink</title><style>"
    "*,*::before,*::after{box-sizing:border-box}"
    "html,body{width:100%;max-width:100%;overflow-x:hidden}"
    "body{background:#04040a;color:#fff;font-family:monospace;padding:clamp(8px,3vw,16px);margin:0}"
    "@media(min-width:768px){body{max-width:560px;margin:0 auto}}"
    "h1{color:#c8ff00;letter-spacing:.2em;font-size:clamp(.9rem,3vw,1rem);margin:0 0 2px}"
    ".sub{color:#444;font-size:clamp(.55rem,2vw,.65rem);letter-spacing:.15em;margin-bottom:12px}"
    ".st{text-align:center;font-size:clamp(.7rem,2.2vw,.8rem);margin-bottom:12px;letter-spacing:.15em}"
    ".dot-on{color:#c8ff00}.dot-off{color:#f33}"
    "nav.tabs{display:grid;grid-template-columns:repeat(5,1fr);gap:4px;margin-bottom:12px;width:100%}"
    "nav.tabs button{padding:10px 2px;font-size:clamp(.6rem,2.2vw,.75rem);border:1px solid #222;background:#0d0d1a;color:#888;border-radius:4px;cursor:pointer;font-family:monospace;width:100%;min-width:0}"
    "nav.tabs button.active{color:#c8ff00;border-color:#c8ff00;background:#1a1a2e}"
    "section.tab{display:none;width:100%}"
    "section.tab.active{display:block}"
    ".card{background:#0d0d1a;border-radius:6px;padding:12px;border:1px solid #1a1a2e;min-width:0}"
    ".big{font-size:clamp(1.6rem,7vw,2.1rem);color:#c8ff00;font-weight:bold;line-height:1}"
    ".lbl{color:#555;font-size:clamp(.6rem,2.2vw,.7rem)}"
    ".gray{color:#888;font-size:clamp(.65rem,2.2vw,.75rem)}"
    ".g2{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-bottom:10px;width:100%}"
    ".g3{display:grid;grid-template-columns:repeat(3,1fr);gap:6px;margin-bottom:10px;width:100%}"
    ".g4{display:grid;grid-template-columns:repeat(4,1fr);gap:6px;margin-bottom:10px;width:100%}"
    ".g5{display:grid;grid-template-columns:repeat(5,1fr);gap:6px;margin-bottom:10px;width:100%}"
    ".g2>*,.g3>*,.g4>*,.g5>*{min-width:0}"
    ".bar{height:6px;background:#111;border-radius:2px;margin-top:6px}"
    ".fill{height:6px;border-radius:2px;transition:width .4s}"
    "button{background:#0d0d1a;color:#c8ff00;border:1px solid #333;border-radius:4px;padding:14px 4px;font-family:monospace;font-size:clamp(.7rem,2.4vw,.8rem);cursor:pointer;width:100%;min-width:0;min-height:46px}"
    "button:active{background:#c8ff00;color:#04040a}"
    "button.r{color:#f33;border-color:#500}"
    "button.g{color:#888;border-color:#222}"
    "button.a{background:#c8ff00;color:#04040a;border-color:#c8ff00}"
    ".prog{background:#0d0d1a;border-radius:6px;padding:12px;border:1px solid #1a1a2e;margin-bottom:10px;width:100%}"
    ".proghdr{display:flex;justify-content:space-between;color:#555;font-size:clamp(.6rem,2.2vw,.7rem)}"
    ".shdr{color:#888;font-size:clamp(.6rem,2.2vw,.7rem);letter-spacing:.1em;margin:12px 0 6px}"
    "</style></head><body>"
    "<h1>MALYANLINK</h1>";

  h += "<div class=sub>" + String(profile->name) + " · " + String(profile->board) + " · " + String(active_baud) + " baud</div>";

  h += "<div class=st><span id=status-dot class=";
  h += ps.online ? "dot-on" : "dot-off";
  h += ">●</span> <span id=status-msg>";
  h += ps.status_msg.c_str();
  h += "</span></div>";

  // Tab navigation (mirrors the 5 tabs on the touch display)
  h += "<nav class=tabs>"
       "<button data-tab=main class=active>MAIN</button>"
       "<button data-tab=temp>TEMP</button>"
       "<button data-tab=move>MOVE</button>"
       "<button data-tab=fan>FAN</button>"
       "<button data-tab=info>INFO</button>"
       "</nav>";

  int ep = ps.e_target>0?constrain((int)(ps.e_temp/ps.e_target*100),0,100):0;
  int bp = ps.b_target>0?constrain((int)(ps.b_temp/ps.b_target*100),0,100):0;

  // ===== MAIN tab =====
  h += "<section id=tab-main class='tab active'>";
  h += "<div class=g2>";
  snprintf(buf,sizeof(buf),"<div class=card><div class=lbl>HOTEND</div><div class=big id=e-temp>%d°</div><div class=lbl id=e-target>/ %d°C</div><div class=bar><div id=e-bar class=fill style='width:%d%%;background:#f80'></div></div></div>",(int)ps.e_temp,(int)ps.e_target,ep);
  h += buf;
  if (!profile->is_delta) {
    snprintf(buf,sizeof(buf),"<div class=card><div class=lbl>BED</div><div class=big id=b-temp>%d°</div><div class=lbl id=b-target>/ %d°C</div><div class=bar><div id=b-bar class=fill style='width:%d%%;background:#f00'></div></div></div>",(int)ps.b_temp,(int)ps.b_target,bp);
    h += buf;
  } else {
    h += "<div class=card><div class=lbl>BED</div><div class=big style='color:#555'>---</div><div class=lbl>DELTA</div></div>";
  }
  h += "</div>";
  snprintf(buf,sizeof(buf),"<div class=prog><div class=proghdr><span>PROGRESS</span><span id=prog-pct>%d%%</span></div><div class=bar style='margin-top:8px'><div id=prog-bar class=fill style='width:%d%%;background:#c8ff00'></div></div></div>",ps.progress,ps.progress);
  h += buf;
  h += "<div class=g3>"
       "<button onclick=\"c('home')\">HOME</button>"
       "<button onclick=\"c('pause')\">PAUSE</button>"
       "<button class=r onclick=\"c('estop')\">E-STOP</button>"
       "</div>";
  h += "<div class=g2>"
       "<button class=r onclick=\"c('cancel')\">CANCEL</button>"
       "<button onclick=\"c('motors')\">MOTORS OFF</button>"
       "</div>";
  snprintf(buf,sizeof(buf),"<div class=lbl id=pos-line>X:%.1f Y:%.1f Z:%.1f · FAN:%d%% · FEED:%d%%</div>",
    ps.x_pos,ps.y_pos,ps.z_pos,(ps.fan_speed*100)/255,ps.feed_rate);
  h += buf;
  h += "</section>";

  // ===== TEMP tab =====
  h += "<section id=tab-temp class=tab>";
  h += "<div class=card>";
  snprintf(buf,sizeof(buf),"<div id=e-d-temp style='color:#f80'>E: %d / %d C</div>",(int)ps.e_temp,(int)ps.e_target);
  h += buf;
  if (!profile->is_delta) {
    snprintf(buf,sizeof(buf),"<div id=b-d-temp style='color:#f00;margin-top:4px'>B: %d / %d C</div>",(int)ps.b_temp,(int)ps.b_target);
    h += buf;
  }
  h += "</div>";
  h += "<div class=shdr>MATERIAL PRESETS</div><div class=g4>"
       "<button class=a onclick=\"c('pla')\">PLA</button>"
       "<button class=a onclick=\"c('petg')\">PETG</button>"
       "<button class=a onclick=\"c('abs')\">ABS</button>"
       "<button class=r onclick=\"c('off')\">OFF</button>"
       "</div>";
  snprintf(buf,sizeof(buf),"<div class=lbl style='text-align:center;margin-bottom:10px'>PLA %d/%d · PETG %d/%d · ABS %d/%d</div>",
    profile->pla_e,profile->pla_b,profile->petg_e,profile->petg_b,profile->abs_e,profile->abs_b);
  h += buf;
  h += "<div class=shdr>HOTEND</div><div class=g4>"
       "<button onclick=\"c('e:150')\">150C</button>"
       "<button onclick=\"c('e:185')\">185C</button>"
       "<button onclick=\"c('e:200')\">200C</button>"
       "<button class=r onclick=\"c('e:0')\">OFF</button>"
       "</div>";
  if (!profile->is_delta) {
    h += "<div class=shdr>BED</div><div class=g4>"
         "<button onclick=\"c('b:40')\">40C</button>"
         "<button onclick=\"c('b:60')\">60C</button>"
         "<button onclick=\"c('b:100')\">100C</button>"
         "<button class=r onclick=\"c('b:0')\">OFF</button>"
         "</div>";
  }
  h += "<button class=r onclick=\"c('off')\" style='margin-top:8px'>ALL OFF</button>";
  h += "</section>";

  // ===== MOVE tab =====
  h += "<section id=tab-move class=tab>";
  snprintf(buf,sizeof(buf),"<div class=card style='text-align:center;color:#c8ff00' id=move-pos>X:%.1f  Y:%.1f  Z:%.1f</div>",ps.x_pos,ps.y_pos,ps.z_pos);
  h += buf;
  h += "<div class=shdr>X</div><div class=g4>"
       "<button onclick=\"c('mv:X:-10')\">X-10</button>"
       "<button onclick=\"c('mv:X:-1')\">X-1</button>"
       "<button onclick=\"c('mv:X:1')\">X+1</button>"
       "<button onclick=\"c('mv:X:10')\">X+10</button>"
       "</div>"
       "<div class=shdr>Y</div><div class=g4>"
       "<button onclick=\"c('mv:Y:-10')\">Y-10</button>"
       "<button onclick=\"c('mv:Y:-1')\">Y-1</button>"
       "<button onclick=\"c('mv:Y:1')\">Y+1</button>"
       "<button onclick=\"c('mv:Y:10')\">Y+10</button>"
       "</div>"
       "<div class=shdr>Z</div><div class=g4>"
       "<button onclick=\"c('mv:Z:-1')\">Z-1</button>"
       "<button onclick=\"c('mv:Z:-0.1')\">Z-.1</button>"
       "<button onclick=\"c('mv:Z:0.1')\">Z+.1</button>"
       "<button onclick=\"c('mv:Z:1')\">Z+1</button>"
       "</div>"
       "<div class=g3>"
       "<button onclick=\"c('homexy')\">HOME XY</button>"
       "<button onclick=\"c('homez')\">HOME Z</button>"
       "<button onclick=\"c('pos')\">UPDATE</button>"
       "</div>";
  snprintf(buf,sizeof(buf),"<div class=shdr id=move-feed>FEED: %d%%</div>",ps.feed_rate);
  h += buf;
  h += "<div class=g4>"
       "<button onclick=\"c('feed:50')\">50%</button>"
       "<button onclick=\"c('feed:100')\">100%</button>"
       "<button onclick=\"c('feed:150')\">150%</button>"
       "<button onclick=\"c('feed:200')\">200%</button>"
       "</div>";
  h += "</section>";

  // ===== FAN tab =====
  h += "<section id=tab-fan class=tab>";
  if (profile->is_delta) {
    h += "<div class=card style='text-align:center;color:#888'>Fan control not available<br>for Malyan delta profile</div>";
  } else {
    int fan_pct = (ps.fan_speed*100)/255;
    snprintf(buf,sizeof(buf),"<div class=card><div id=fan-display style='text-align:center;color:#c8ff00'>FAN: %d%% (%d/255)</div><div class=bar style='margin-top:8px'><div id=fan-bar class=fill style='width:%d%%;background:#39f'></div></div></div>",fan_pct,ps.fan_speed,fan_pct);
    h += buf;
    h += "<div class=shdr>FAN SPEED</div><div class=g5>"
         "<button class=r onclick=\"c('fanoff')\">OFF</button>"
         "<button onclick=\"c('fan:64')\">25%</button>"
         "<button onclick=\"c('fan:128')\">50%</button>"
         "<button onclick=\"c('fan:192')\">75%</button>"
         "<button class=a onclick=\"c('fan:255')\">MAX</button>"
         "</div>"
         "<div class=shdr>FLOW RATE</div><div class=g4>"
         "<button onclick=\"c('flow:75')\">75%</button>"
         "<button onclick=\"c('flow:100')\">100%</button>"
         "<button onclick=\"c('flow:110')\">110%</button>"
         "<button onclick=\"c('flow:125')\">125%</button>"
         "</div>"
         "<div class=shdr>EXTRUDER (cold-allowed)</div><div class=g2>"
         "<button onclick=\"c('retract')\">RETRACT 5mm</button>"
         "<button onclick=\"c('prime')\">PRIME 5mm</button>"
         "</div>";
  }
  h += "</section>";

  // ===== INFO tab =====
  h += "<section id=tab-info class=tab>";
  h += "<div class=card>";
  snprintf(buf,sizeof(buf),"<div style='color:#c8ff00'>%s</div><div class=lbl style='margin-top:4px'>%s · %lu baud · %.1fV TTL</div><div class=lbl>%s</div>",
    profile->name, profile->board, active_baud, profile->uart_voltage, profile->uart_label);
  h += buf;
  h += "</div>";
  h += "<div class=card style='margin-top:8px'>";
  snprintf(buf,sizeof(buf),"<div>%s</div><div class=lbl style='margin-top:4px'>RSSI: %d dBm</div><div class=lbl>http://malyanlink.local</div>",
    wifi_ip.c_str(), (int)WiFi.RSSI());
  h += buf;
  h += "</div>";
  snprintf(buf,sizeof(buf),"<div class=card style='margin-top:8px'><div id=info-state>E:%.1f/%.1f B:%.1f/%.1f</div><div id=info-pos class=lbl style='margin-top:4px'>X:%.1f Y:%.1f Z:%.1f FAN:%d%%</div></div>",
    ps.e_temp, ps.e_target, ps.b_temp, ps.b_target,
    ps.x_pos, ps.y_pos, ps.z_pos, (ps.fan_speed*100)/255);
  h += buf;
  h += "<div class=shdr>DIAG</div><div class=g3>"
       "<button onclick=\"c('M105')\">M105</button>"
       "<button onclick=\"c('pos')\">M114</button>"
       "<button onclick=\"c('M115')\">M115</button>"
       "</div>"
       "<div class=g2>"
       "<button onclick=\"c('M119')\">M119</button>"
       "<button class=a onclick=\"c('autoreport')\">M155 AUTO</button>"
       "</div>"
       "<button class=r onclick=\"c('estop')\" style='margin-top:8px'>EMERGENCY STOP</button>";
  h += "</section>";

  h += "<script>"
       "const _m=document.querySelector('meta[name=csrf-token]');"
       "const csrf=_m?_m.content:'';"
       "function c(x){if(!csrf)return;fetch('/cmd?c='+encodeURIComponent(x),{headers:{'X-CSRF-Token':csrf}})}"
       "document.querySelectorAll('nav.tabs button').forEach(b=>{"
         "b.addEventListener('click',()=>{"
           "document.querySelectorAll('nav.tabs button').forEach(x=>x.classList.remove('active'));"
           "document.querySelectorAll('section.tab').forEach(x=>x.classList.remove('active'));"
           "b.classList.add('active');"
           "const tg=document.getElementById('tab-'+b.dataset.tab);if(tg)tg.classList.add('active');"
         "});"
       "});"
       "function $(id){return document.getElementById(id)}"
       "function setTxt(id,t){const e=$(id);if(e)e.textContent=t}"
       "function setW(id,p){const e=$(id);if(e)e.style.width=p+'%'}"
       "function applyStatus(s){try{"
         "$('status-dot').className=s.online?'dot-on':'dot-off';"
         "setTxt('status-msg',s.msg||'');"
         "setTxt('e-temp',Math.round(s.e)+'\\u00b0');"
         "setTxt('e-target','/ '+Math.round(s.et)+'\\u00b0C');"
         "setW('e-bar',s.et>0?Math.max(0,Math.min(100,Math.round(s.e/s.et*100))):0);"
         "if($('b-temp')){"
           "setTxt('b-temp',Math.round(s.b)+'\\u00b0');"
           "setTxt('b-target','/ '+Math.round(s.bt)+'\\u00b0C');"
           "setW('b-bar',s.bt>0?Math.max(0,Math.min(100,Math.round(s.b/s.bt*100))):0);"
         "}"
         "setTxt('prog-pct',s.prog+'%');"
         "setW('prog-bar',s.prog);"
         "setTxt('pos-line','X:'+(+s.x||0).toFixed(1)+' Y:'+(+s.y||0).toFixed(1)+' Z:'+(+s.z||0).toFixed(1)+' \\u00b7 FAN:'+Math.round(s.fan*100/255)+'% \\u00b7 FEED:'+s.feed+'%');"
         "setTxt('e-d-temp','E: '+Math.round(s.e)+' / '+Math.round(s.et)+' C');"
         "setTxt('b-d-temp','B: '+Math.round(s.b)+' / '+Math.round(s.bt)+' C');"
         "setTxt('move-pos','X:'+(+s.x||0).toFixed(1)+'  Y:'+(+s.y||0).toFixed(1)+'  Z:'+(+s.z||0).toFixed(1));"
         "setTxt('move-feed','FEED: '+s.feed+'%');"
         "const fpct=Math.round(s.fan*100/255);"
         "setTxt('fan-display','FAN: '+fpct+'% ('+s.fan+'/255)');"
         "setW('fan-bar',fpct);"
         "setTxt('info-state','E:'+(+s.e||0).toFixed(1)+'/'+(+s.et||0).toFixed(1)+' B:'+(+s.b||0).toFixed(1)+'/'+(+s.bt||0).toFixed(1));"
         "setTxt('info-pos','X:'+(+s.x||0).toFixed(1)+' Y:'+(+s.y||0).toFixed(1)+' Z:'+(+s.z||0).toFixed(1)+' FAN:'+fpct+'%');"
       "}catch(_){}}"
       "let ws=null,wsHealthy=false,wsBackoff=3000;"
       "function startWs(){"
         "if(!csrf)return;"
         "const host=location.host.split(':')[0];"
         "ws=new WebSocket('ws://'+host+':81/?token='+csrf);"
         "ws.onopen=()=>{wsHealthy=true;wsBackoff=3000};"
         "ws.onmessage=(e)=>{try{applyStatus(JSON.parse(e.data))}catch(_){}};"
         "ws.onclose=()=>{wsHealthy=false;setTimeout(startWs,wsBackoff);wsBackoff=Math.min(wsBackoff*2,30000)};"
         "ws.onerror=()=>{};"
       "}"
       "startWs();"
       "setInterval(()=>{"
         "if(!wsHealthy&&csrf){"
           "fetch('/status',{headers:{'X-CSRF-Token':csrf}}).then(r=>r.json()).then(applyStatus).catch(()=>{})"
         "}"
       "},4000);"
       "</script>";
  h += "</body></html>";
  server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
  server.send(200,"text/html",h);
}

void web_cmd() {
  REQUIRE_LAN();
  REQUIRE_ORIGIN();
  REQUIRE_CSRF();
  REQUIRE_AUTH();
  if (!server.hasArg("c")) { server.send(400,"text/plain","missing"); return; }
  String c = server.arg("c");
  if      (c=="home")   cmd_home_all();
  else if (c=="pos")    cmd_get_pos();
  else if (c=="estop")  cmd_estop();
  else if (c=="cancel") cmd_cancel();
  else if (c=="pause")  cmd_pause();
  else if (c=="resume") cmd_resume();
  else if (c=="pla")    preset_pla();
  else if (c=="petg")   preset_petg();
  else if (c=="abs")    preset_abs();
  else if (c=="off")    preset_off();
  // Touch-mirror aliases (used by the tabbed web UI)
  else if (c=="motors")     cmd_motors_off();
  else if (c=="homexy")     marlin_send("G28 X Y");
  else if (c=="homez")      marlin_send("G28 Z");
  else if (c=="fanoff")     cmd_fan_off();
  else if (c=="autoreport") { marlin_send("M155 S3"); ps.autoreport_active = true; }
  else if (c=="retract")    { marlin_send("M302 P1"); marlin_send("G91"); marlin_send("G1 E-5 F300"); marlin_send("G90"); }
  else if (c=="prime")      { marlin_send("M302 P1"); marlin_send("G91"); marlin_send("G1 E5 F300"); marlin_send("G90"); }
  // Parametric aliases (format: prefix:value)
  else if (c.startsWith("e:"))    cmd_set_e(c.substring(2).toInt());
  else if (c.startsWith("b:"))    cmd_set_b(c.substring(2).toInt());
  else if (c.startsWith("feed:")) cmd_set_feed(c.substring(5).toInt());
  else if (c.startsWith("fan:"))  cmd_set_fan(c.substring(4).toInt());
  else if (c.startsWith("flow:")) { String fc = "M221 S" + c.substring(5); marlin_send(fc.c_str()); }
  else if (c.startsWith("mv:"))   {
    // Format: mv:X:-10 or mv:Z:0.1
    int colon = c.indexOf(':', 3);
    if (colon > 0) {
      char ax = c.charAt(3);
      float mm = c.substring(colon + 1).toFloat();
      cmd_move(ax, mm);
    }
  }
  else {
    // Length limit: prevent DoS via huge requests
    if (c.length() > 100) {
      return server.send(414, "text/plain", "command too long");
    }
    // G-code blacklist (config.h: EXPERT_GCODE=1 to bypass)
    if (!EXPERT_GCODE) {
      // Normalize: trim whitespace, uppercase — prevents " m502" / "m502" bypass
      String cn = c;
      cn.trim();
      cn.toUpperCase();
      // Token-match (exact, or followed by space/tab) — prevents "M00" matching "M0"
      const char* TOKEN_BLOCK[] = {
        "M0",      // Unconditional stop
        "M1",      // Unconditional stop (synonym)
        "M30",     // Delete SD file
        "M48",     // Probe accuracy test (moves probe)
        "M92",     // Steps/mm overwrite
        "M111",    // Debug level
        "M118",    // Echo / log injection
        "M201",    // Acceleration overwrite
        "M203",    // Max feedrate overwrite
        "M204",    // Default acceleration overwrite
        "M205",    // Jerk overwrite
        "M226",    // Wait for pin state
        "M280",    // Direct servo control
        "M500",    // Save settings to EEPROM
        "M501",    // Read settings (info leak)
        "M502",    // Factory reset EEPROM
        "M503",    // Report settings (info leak)
        "M851",    // Z-offset overwrite
        "M928",    // Start logging
        "M999",    // Restart printer
        nullptr
      };
      for (int i = 0; TOKEN_BLOCK[i]; i++) {
        String tag = TOKEN_BLOCK[i];
        if (cn == tag || cn.startsWith(tag + " ") || cn.startsWith(tag + "\t")) {
          return server.send(403, "text/plain", "blocked");
        }
      }
      // Prefix-match for argument-specific blocks
      if (cn.startsWith("G29 D")) {
        return server.send(403, "text/plain", "blocked");
      }
    }
    // Raw G-Code passthrough
    if (strncmp(profile->id, "malyan", 6) == 0) malyan_send(c.c_str());
    else marlin_send(c.c_str());
  }
  server.send(200,"text/plain","ok");
}

void web_status() {
  REQUIRE_LAN();
  REQUIRE_AUTH();
  server.send(200, "application/json", build_status_json());
}

void web_update() {
  REQUIRE_LAN();
  REQUIRE_ORIGIN();
  REQUIRE_AUTH();
  server.send(200,"text/html",
    "<html><body style='background:#04040a;color:#c8ff00;font-family:monospace;padding:20px'>"
    "<h2>MALYANLINK OTA</h2>"
    "<form method=POST action=/ota_flash enctype=multipart/form-data>"
    "<input type=file name=firmware accept=.bin><br><br>"
    "<input type=submit value='FLASH' style='background:#c8ff00;color:#04040a;border:none;padding:10px 24px;font-family:monospace;cursor:pointer'>"
    "</form></body></html>");
}

// ============================================================
// AP PASSWORD HELPER
// ============================================================
String generateRandomPassword(int len) {
  // Crockford base32 minus ambiguous chars (no 0/O, 1/I/L, U)
  const char* alpha = "23456789ABCDEFGHJKMNPQRSTVWXYZ";
  String result = "";
  result.reserve(len);
  for (int i = 0; i < len; i++) {
    result += alpha[esp_random() % 30];
  }
  return result;
}

String generateCsrfToken() {
  // 32 bytes of hardware RNG → 64 hex chars (256 bits of entropy).
  String t = "";
  t.reserve(64);
  for (int i = 0; i < 32; i++) {
    char hex[3];
    snprintf(hex, sizeof(hex), "%02x", esp_random() & 0xff);
    t += hex;
  }
  return t;
}

// ============================================================
// WEBSOCKET HELPERS
// ============================================================
// RFC 6455 Sec-WebSocket-Accept = base64(SHA1(client-key + magic GUID))
String wsAcceptKey(const String& clientKey) {
  String combined = clientKey + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  unsigned char sha[20];
  mbedtls_sha1((const unsigned char*)combined.c_str(), combined.length(), sha);
  unsigned char b64[40];
  size_t outlen = 0;
  int r = mbedtls_base64_encode(b64, sizeof(b64), &outlen, sha, 20);
  if (r != 0 || outlen == 0) return String();
  b64[outlen] = '\0';
  return String((char*)b64);
}

// Wait until `n` bytes are available on the client socket, or the deadline expires.
// Returns true on success, false on timeout / disconnect — caller should close on false.
bool ws_wait_for_bytes(WSClient& wc, int n, unsigned long deadline) {
  while ((int)wc.client.available() < n) {
    if (millis() > deadline) return false;
    if (!wc.client.connected()) return false;
    delay(1);
  }
  return true;
}

// HTTP-upgrade handshake. Reads + validates the request, replies 101 or error,
// and on success registers the client in ws_clients[]. Returns true on accept.
// Security stack: LAN → CSRF token (URL param) → Origin. No HTTP-Basic-Auth
// because browsers can't set auth headers on `new WebSocket()`; the CSRF token
// is the capability proof — only authenticated HTTP clients have read the meta tag.
bool ws_try_handshake(WiFiClient& client) {
  // LAN-Layer
  if (!isLocalSubnet(client.remoteIP())) {
    client.print("HTTP/1.1 403 Forbidden\r\n\r\n"); client.stop(); return false;
  }

  // Request-Line: GET /?token=<csrf> HTTP/1.1
  String reqLine = client.readStringUntil('\n'); reqLine.trim();
  if (!reqLine.startsWith("GET ")) {
    client.print("HTTP/1.1 400 Bad Request\r\n\r\n"); client.stop(); return false;
  }
  String urlToken = "";
  // Match `?token=` or `&token=` only — avoids false hits like `?mytoken=` or
  // `?other=token=foo&token=real` accidentally picking the literal `token=foo`.
  int t = reqLine.indexOf("?token=");
  if (t < 0) t = reqLine.indexOf("&token=");
  if (t >= 0) {
    t += 7;  // skip "?token=" or "&token="
    int e = reqLine.indexOf(' ', t);
    if (e < 0) e = reqLine.length();
    int amp = reqLine.indexOf('&', t);
    if (amp >= 0 && amp < e) e = amp;
    urlToken = reqLine.substring(t, e);
  }

  // Headers
  String key = "", origin = "";
  bool hasUpgrade = false, hasConnUpg = false, ver13 = false;
  while (client.connected()) {
    String line = client.readStringUntil('\n'); line.trim();
    if (line.length() == 0) break;
    String lo = line; lo.toLowerCase();
    if      (lo.startsWith("sec-websocket-key:"))     { key = line.substring(line.indexOf(':')+1); key.trim(); }
    else if (lo.startsWith("origin:"))                 { origin = line.substring(line.indexOf(':')+1); origin.trim(); }
    else if (lo.startsWith("upgrade:")        && lo.indexOf("websocket") >= 0) hasUpgrade = true;
    else if (lo.startsWith("connection:")     && lo.indexOf("upgrade")   >= 0) hasConnUpg = true;
    else if (lo.startsWith("sec-websocket-version:")) {
      String v = line.substring(line.indexOf(':')+1); v.trim();
      if (v == "13") ver13 = true;
    }
  }

  if (!hasUpgrade || !hasConnUpg || !ver13 || key.length() == 0) {
    client.print("HTTP/1.1 400 Bad Request\r\n\r\n"); client.stop(); return false;
  }
  if (urlToken != csrf_token) {
    client.print("HTTP/1.1 403 Forbidden\r\n\r\nCSRF token mismatch"); client.stop(); return false;
  }
  if (!isAllowedOrigin(origin)) {
    client.print("HTTP/1.1 403 Forbidden\r\n\r\nCross-origin blocked"); client.stop(); return false;
  }

  // Find empty slot
  int slot = -1;
  for (int i = 0; i < WS_MAX_CLIENTS; i++) if (!ws_clients[i].active) { slot = i; break; }
  if (slot < 0) {
    client.print("HTTP/1.1 503 Service Unavailable\r\n\r\nMax WS clients"); client.stop(); return false;
  }

  // 101 Switching Protocols
  String accept = wsAcceptKey(key);
  if (accept.length() == 0) {
    client.print("HTTP/1.1 500 Internal Server Error\r\n\r\n"); client.stop(); return false;
  }
  client.print("HTTP/1.1 101 Switching Protocols\r\n");
  client.print("Upgrade: websocket\r\n");
  client.print("Connection: Upgrade\r\n");
  client.print("Sec-WebSocket-Accept: "); client.print(accept); client.print("\r\n\r\n");

  ws_clients[slot].client    = client;
  ws_clients[slot].client.setNoDelay(true);  // server.setNoDelay doesn't propagate to accepted clients
  ws_clients[slot].active    = true;
  ws_clients[slot].last_seen = millis();
  ws_clients[slot].last_ping = millis();
  Serial.printf("[WS] client %d connected from %s\n", slot, client.remoteIP().toString().c_str());
  return true;
}

void ws_check_new_clients() {
  WiFiClient newClient = ws_server.available();
  if (newClient) {
    newClient.setTimeout(500);  // bounded header reads — prevents slow-loris DoS
    ws_try_handshake(newClient);
  }
}

// Shared JSON builder — used by both /status HTTP endpoint and WS broadcast.
String build_status_json() {
  char buf[384];
  snprintf(buf, sizeof(buf),
    "{\"profile\":\"%s\",\"baud\":%lu,"
    "\"e\":%.1f,\"et\":%.1f,\"b\":%.1f,\"bt\":%.1f,"
    "\"prog\":%d,\"printing\":%s,\"online\":%s,"
    "\"x\":%.2f,\"y\":%.2f,\"z\":%.2f,\"fan\":%d,\"feed\":%d,"
    "\"msg\":\"%s\"}",
    profile->id, active_baud,
    ps.e_temp, ps.e_target, ps.b_temp, ps.b_target,
    ps.progress, ps.printing ? "true" : "false", ps.online ? "true" : "false",
    ps.x_pos, ps.y_pos, ps.z_pos, ps.fan_speed, ps.feed_rate,
    ps.status_msg.c_str());
  return String(buf);
}

// ============================================================
// WEBSOCKET FRAME I/O (RFC 6455)
// ============================================================
// Server→Client text frame. No mask (RFC: server frames MUST NOT be masked).
// Payload limit 65535 — status JSON is ~250 bytes so 16-bit length is plenty.
void ws_send_text(WSClient& wc, const String& text) {
  if (!wc.active || !wc.client.connected()) return;
  size_t len = text.length();
  uint8_t hdr[4];
  size_t hdrLen;
  hdr[0] = 0x81;  // FIN | opcode 0x1 (text)
  if (len < 126) {
    hdr[1] = (uint8_t)len;
    hdrLen = 2;
  } else if (len < 65536) {
    hdr[1] = 126;
    hdr[2] = (len >> 8) & 0xff;
    hdr[3] = len & 0xff;
    hdrLen = 4;
  } else {
    return;  // unreachable for our payloads
  }
  wc.client.write(hdr, hdrLen);
  wc.client.write((const uint8_t*)text.c_str(), len);
}

// Pong response — echoes ping payload per RFC.
void ws_pong(WSClient& wc, const uint8_t* payload, uint8_t len) {
  if (!wc.client.connected()) return;
  uint8_t hdr[2] = { 0x8A, (uint8_t)len };  // FIN | opcode 0xA (pong)
  wc.client.write(hdr, 2);
  if (len > 0 && payload) wc.client.write(payload, len);
}

// Ping — no payload, heartbeat-only.
void ws_ping(WSClient& wc) {
  if (!wc.client.connected()) return;
  uint8_t hdr[2] = { 0x89, 0x00 };  // FIN | opcode 0x9 (ping)
  wc.client.write(hdr, 2);
  wc.last_ping = millis();
}

// Close-frame with status 1000 (normal) + tcp close + slot release.
void ws_close(WSClient& wc) {
  if (wc.client.connected()) {
    uint8_t close[4] = { 0x88, 0x02, 0x03, 0xE8 };  // FIN | opcode 0x8 | 2-byte payload | 1000
    wc.client.write(close, 4);
    wc.client.stop();
  }
  wc.active = false;
}

// Broadcast a text payload to every active client.
void ws_broadcast(const String& json) {
  for (int i = 0; i < WS_MAX_CLIENTS; i++) {
    if (ws_clients[i].active) ws_send_text(ws_clients[i], json);
  }
}

// Read one frame from the client. Client→Server frames are ALWAYS masked.
// Frames > 1 KB are rejected (DoS-protection — status JSON is ~250 bytes).
void ws_handle_client(WSClient& wc) {
  if (!wc.active) return;
  if (!wc.client.connected()) { ws_close(wc); return; }
  if (!wc.client.available()) {
    if (millis() - wc.last_seen > WS_TIMEOUT_MS) {
      Serial.println("[WS] client timeout, closing");
      ws_close(wc);
    }
    return;
  }
  if (wc.client.available() < 2) return;

  // Time budget: 500 ms total per frame. Bounded waits prevent the loop from
  // hanging on a slow / dead peer (and tripping the ESP32 task watchdog).
  unsigned long deadline = millis() + 500;

  uint8_t b0 = wc.client.read();
  uint8_t b1 = wc.client.read();
  uint8_t opcode = b0 & 0x0F;
  bool masked    = b1 & 0x80;
  uint32_t len   = b1 & 0x7F;

  if (len == 126) {
    if (!ws_wait_for_bytes(wc, 2, deadline)) { ws_close(wc); return; }
    len = ((uint32_t)wc.client.read() << 8) | wc.client.read();
  } else if (len == 127) {
    Serial.println("[WS] 64-bit length unsupported, closing");
    ws_close(wc); return;
  }
  if (len > 1024) {
    Serial.println("[WS] frame too large, closing");
    ws_close(wc); return;
  }

  uint8_t mask[4] = { 0 };
  if (masked) {
    if (!ws_wait_for_bytes(wc, 4, deadline)) { ws_close(wc); return; }
    for (int i = 0; i < 4; i++) mask[i] = wc.client.read();
  }

  uint8_t payload[1024];
  for (uint32_t i = 0; i < len; i++) {
    if (!ws_wait_for_bytes(wc, 1, deadline)) { ws_close(wc); return; }
    payload[i] = wc.client.read();
    if (masked) payload[i] ^= mask[i % 4];
  }
  wc.last_seen = millis();

  switch (opcode) {
    case 0x1:  // Text — no client→server commands in v3.1 (v3.2+ could route to web_cmd)
      Serial.println("[WS] text frame from client ignored (v3.1)");
      break;
    case 0x8:  // Close
      ws_close(wc);
      break;
    case 0x9:  // Ping → respond with Pong
      ws_pong(wc, payload, (uint8_t)len);
      break;
    case 0xA:  // Pong (heartbeat ack) — last_seen already updated
      break;
    default:
      ws_close(wc);
      break;
  }
}

// Main loop tick — accept connections, handle each client, ping idle ones,
// broadcast status to all every 500 ms.
void ws_loop() {
  ws_check_new_clients();

  // Throttle resets only on real broadcast so a new client gets an update fast.
  bool anyActive = false;
  for (int i = 0; i < WS_MAX_CLIENTS; i++) if (ws_clients[i].active) { anyActive = true; break; }

  static unsigned long last_broadcast = 0;
  if (anyActive && millis() - last_broadcast > 500) {
    ws_broadcast(build_status_json());
    last_broadcast = millis();
  }

  for (int i = 0; i < WS_MAX_CLIENTS; i++) {
    if (!ws_clients[i].active) continue;
    ws_handle_client(ws_clients[i]);
    if (ws_clients[i].active && millis() - ws_clients[i].last_ping > WS_PING_INTERVAL_MS) {
      ws_ping(ws_clients[i]);
    }
  }
}

// ============================================================
// SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  Serial.printf("\n[MALYANLINK v3.1] Profile: %s\n", profile->name);

  // Display
  tft.init();
  tft.setRotation(0);
  tft.fillScreen(C_BG);

  // Touch
  touchSPI.begin(XPT_CLK, XPT_MISO, XPT_MOSI, XPT_CS);
  ts.begin(touchSPI);
  ts.setRotation(0);

  // Splash
  tft.setTextColor(C_ACCENT); tft.setTextDatum(MC_DATUM); tft.setTextSize(2);
  tft.drawString("MALYANLINK", 120, 90);
  tft.setTextSize(1); tft.setTextColor(C_GRAY);
  tft.drawString("BRIDGE v3.1  PURPLNOVA", 120, 116);
  tft.setTextColor(C_WHITE);
  tft.drawString(profile->name, 120, 136);
  tft.setTextColor(C_GRAY);
  tft.drawString("Detecting printer...", 120, 158);

  // UART — use profile baud or auto-detect
  if (profile->baud > 0) {
    Serial1.begin(profile->baud, SERIAL_8N1, PRINTER_RX, PRINTER_TX);
    active_baud = profile->baud;
    Serial.printf("[UART] Profile baud: %lu\n", active_baud);
  } else {
    detect_baud();
  }

  tft.setTextColor(C_ACCENT);
  char baudstr[32]; snprintf(baudstr,sizeof(baudstr),"%lu baud detected",active_baud);
  tft.drawString(baudstr, 120, 174);
  tft.setTextColor(C_GRAY);
  tft.drawString("WiFi connecting...", 120, 192);

  // WiFi
  WiFi.setHostname(HOSTNAME);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  int att = 0;
  while (WiFi.status() != WL_CONNECTED && att < 30) { delay(500); att++; }

  if (WiFi.status() == WL_CONNECTED) {
    wifi_ip = WiFi.localIP().toString();
    tft.setTextColor(C_ACCENT); tft.drawString(wifi_ip.c_str(), 120, 208);
    Serial.println("[WiFi] " + wifi_ip);
  } else {
    ap_password = generateRandomPassword(12);
    WiFi.softAP("MalyanLink-Setup", ap_password.c_str());
    wifi_ip = WiFi.softAPIP().toString();
    // Show AP credentials on splash — user needs to read these to connect
    tft.setTextColor(C_ACCENT);
    char appwbuf[28];
    snprintf(appwbuf, sizeof(appwbuf), "AP PW: %s", ap_password.c_str());
    tft.drawString(appwbuf, 120, 236);
    Serial.printf("[AP] SSID=MalyanLink-Setup  PW=%s\n", ap_password.c_str());
    tft.setTextColor(C_YELLOW); tft.drawString("AP: MalyanLink", 120, 208);
    tft.setTextColor(C_GRAY);   tft.drawString(wifi_ip.c_str(), 120, 222);
  }
  delay(1000);

  // Web routes
  // Generate CSRF token (rotates per boot — old browser sessions lose access on restart)
  csrf_token = generateCsrfToken();

  server.on("/",       HTTP_GET, web_root);
  server.on("/cmd",    HTTP_GET, web_cmd);
  server.on("/status", HTTP_GET, web_status);
  server.on("/update", HTTP_GET, web_update);
  // Tell WebServer to expose extra headers (arduino-esp32 strips unknown by default).
  // `static` because collectHeaders stores the pointer, not a copy — stack array
  // would dangle after setup() returns.
  static const char* trackedHeaders[] = { "Origin", "X-CSRF-Token" };
  server.collectHeaders(trackedHeaders, 2);
  server.begin();

  // WebSocket server on separate port (RFC 6455, self-built — Block 2.2/2.3 fill in
  // the upgrade handler, frame I/O, and loop integration).
  ws_server.begin();
  ws_server.setNoDelay(true);
  Serial.printf("[WS] listening on port %d\n", WS_PORT);

  // OTA
  ArduinoOTA.setHostname(HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.begin();

  // Initial M115 to detect capabilities
  delay(300);
  marlin_send("M115");
  delay(300);
  cmd_poll();

  ps.status_msg = "IDLE";
  full_redraw = true;
  Serial.printf("[MALYANLINK] Ready — http://%s\n", wifi_ip.c_str());
}

// ============================================================
// LOOP
// ============================================================
void loop() {
  server.handleClient();
  ArduinoOTA.handle();
  uart_process();
  touch_update();
  ws_loop();

  // Watchdog: if no RX for 10s, re-send M115.
  // Do NOT touch last_rx here — that would falsely "reset" the offline
  // timer even when the printer never replied. Use a separate timer to
  // throttle the re-send so we don't spam M115 every loop iteration.
  static unsigned long last_watchdog = 0;
  if (millis() - last_rx > 10000 && last_rx > 0 && millis() - last_watchdog > 10000) {
    ps.online = false;
    ps.autoreport_active = false;
    ps.status_msg = "CONNECTING";
    marlin_send("M115");
    last_watchdog = millis();
  }

  // Fallback poll if autoreport not active
  if (!ps.autoreport_active && millis() - last_poll > 3000) {
    cmd_poll();
    last_poll = millis();
  }

  // Display update
  if (millis() - last_draw > DISPLAY_UPD_MS || full_redraw) {
    switch (current_screen) {
      case SCR_MAIN: draw_main(); break;
      case SCR_TEMP: draw_temp(); break;
      case SCR_MOVE: draw_move(); break;
      case SCR_FAN:  draw_fan();  break;
      case SCR_INFO: draw_info(); break;
    }
    full_redraw = false;
    last_draw = millis();
  }
}
