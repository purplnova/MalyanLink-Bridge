// websocket_types.h — types and constants referenced in function signatures.
// Must live in a header (not the .ino) because Arduino's auto-prototype
// generator inserts forward declarations BEFORE any code in the .ino —
// otherwise WSClient is unknown when the prototypes for ws_send_text() etc.
// are generated.
#pragma once

#include <WiFi.h>

#define WS_PORT              81
#define WS_MAX_CLIENTS        4
#define WS_PING_INTERVAL_MS   15000UL
#define WS_TIMEOUT_MS         30000UL

struct WSClient {
  WiFiClient    client;
  bool          active     = false;
  unsigned long last_seen  = 0;
  unsigned long last_ping  = 0;
};
