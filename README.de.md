# MalyanLink Bridge

WiFi- und Touch-Display-Bridge auf ESP32-Basis für 3D-Drucker mit Marlin-Firmware.
Nachfolger des MalyanLink (ESP8266, passives 9-Bit-SPI-Sniffing), verallgemeinert auf UART —
Drop-in-Upgrade für alte Drucker ohne Firmware-Patch.

> ⚠ **Frühe Entwicklung.** Bench-getestet auf einem einzigen Drucker (Geeetech A10 / GT2560 V4.0).
> Alle anderen Einträge in der Profil-Datenbank stammen aus Firmware-Analyse oder Marlin-Configs
> und sind **nicht** gegen reale Hardware verifiziert. Rough Edges sind zu erwarten.
> Bug-Reports und „Verified on X"-Bestätigungen willkommen.

## Warum

OctoPrint läuft auf einem Raspberry Pi, braucht eine microSD, läuft Linux, bootet 30 s.
Overkill für User, die einfach einen Druck starten und weggehen wollen. Die MalyanLink Bridge ist
ein einzelnes ESP32-Board, bootet in ~2 s, braucht nie ein OS-Update und kostet weniger als das
Pi-Gehäuse.

## Hardware

| | |
|---|---|
| **Board** | ESP32-2432S028 („CYD" / HW-458, ~10 €) |
| **Display** | ILI9341 240×320 mit XPT2046-Resistivtouch |
| **Verbindung** | UART (RX/TX/GND + 5 V) vom Host-Port des Druckers |

Andere ESP32-Display-Kombinationen benötigen eine eigene `User_Setup.h` für TFT_eSPI.

## Features

- **Touch-UI mit 5 Tabs** (MAIN / TEMP / MOVE / FAN / INFO) — Drucken ohne Handy oder PC daneben
- **Web-UI mit gleichen 5 Tabs**, erreichbar unter `http://malyanlink.local`
- **Realtime-Status-Push** via WebSocket (Port 81, selbstgebaut nach RFC 6455), mit HTTP-Polling-Fallback
- **Auto-Baud-Erkennung** via M115-Handshake
- **Profil-Datenbank** mit 13 Einträgen — Material-Presets, UART-Spannung, Board-spezifische Eigenheiten
- **Auth-geschützt by default:** HTTP Basic Auth + CSRF-Token + IP-Whitelist + Origin-Check
- **OTA-Updates** via Arduino IDE (passwortgeschützt, Port 3232)
- **Bidirektional** — Pause / Resume / Vorheizen / G-Code-Kommandos aus der UI

## Kompatibilität

Die Bridge funktioniert mit jedem Drucker, der Marlin-Firmware und einen freigeführten UART-Header hat
(also fast alle). Profil-Einträge sind nach Verifikations-Stufe getaggt:

### ✅ Bench-getestet
| Profil | Mainboard | Notes |
|---|---|---|
| Geeetech A10 | GT2560 V4.0 | 3.3 V UART, MC-TX / MC-RX / PGND1 |

### 🔬 Binary-derived (aus Original-FW-Analyse — nicht bench-getestet)
| Profil | Mainboard | Notes |
|---|---|---|
| Malyan M300 | Malyan ESP8266EX UI-Board | Delta, eigenes Protokoll |
| Malyan M200 / M320 | Malyan ESP8266EX | M300-Familie |

### 📖 Config-basiert (aus Marlin-Configurations / Community-Doku — ungetestet)
| Profil | Mainboard | Notes |
|---|---|---|
| Creality Ender 3 / Pro | Creality V1 / V4.2.2 | 3.3 V |
| Creality Ender 3 V2 | BTT SKR Mini E3 V2/V3 oder stock 4.2.2 | 3.3 V |
| Creality CR-10 / CR-10S | RAMPS 1.4 / MK8 | ⚠ 5 V — Level-Shifter pflicht |
| BTT SKR V1.3 / V1.4 | LPC1768 / LPC1769 | 3.3 V |
| Anycubic i3 Mega / Mega-S | Trigorilla (ATmega2560) | ⚠ 5 V — Level-Shifter pflicht |
| Prusa MK2S / MK3 / MK3S | EINSY / Mini Rambo | 3.3 V |
| MKS Robin Nano V1/V2/V3 | MKS Robin Nano | 3.3 V |
| Anet A8 / A6 | Anet V1.0 | ⚠ 5 V — Level-Shifter pflicht |
| Artillery Sidewinder X1 / X2 / Genius | MKS Robin Nano (Artillery) | 3.3 V |
| Generic Marlin | unbekannt | Auto-Detect-Fallback (Default `ACTIVE_PROFILE`) |

> **Immer auf deiner konkreten Board-Revision verifizieren.** Marlin-Drucker variieren zwischen
> Firmware-Versionen, Board-Revisionen und Host-Port-Verkabelung. UART-Spannung (3.3 V vs 5 V) muss
> geprüft werden — bei 5-V-Boards ist ein Level-Shifter pflicht.

## Build

### Arduino-IDE-Einstellungen
| | |
|---|---|
| Board | ESP32 Dev Module |
| Partition Scheme | Default 4 MB with spiffs |
| CPU Frequency | 240 MHz |
| Upload Speed | 921600 |

### Libraries
- [TFT_eSPI](https://github.com/Bodmer/TFT_eSPI) (Bodmer)
- [XPT2046_Touchscreen](https://github.com/PaulStoffregen/XPT2046_Touchscreen) (Paul Stoffregen)

WebSocket, SHA-1, base64 und der Hardware-RNG sind Teil des ESP32-Cores — keine extra Library nötig.

### Schritte
1. Beide Libraries oben installieren
2. `MalyanLink_Bridge_v3/User_Setup.h` aus diesem Repo über die `User_Setup.h` im TFT_eSPI-Library-Ordner kopieren.
   **Vorher die existierende `User_Setup.h` sichern**, falls du andere TFT_eSPI-Projekte hast — sonst werden deren Pin-Mappings überschrieben.
3. `MalyanLink_Bridge_v3.ino` in Arduino IDE öffnen
4. `config.h` öffnen (liegt mit Platzhalter-Werten im Sketch-Ordner) und editieren:
   - `WIFI_SSID` / `WIFI_PASSWORD` (dein Netzwerk)
   - `WEB_USER` / `WEB_PASSWORD` (Web-UI-Login)
   - `OTA_PASSWORD` (Arduino-IDE-Network-Upload)
   `config.h.example` bleibt als saubere Referenz, falls du `config.h` mal zurücksetzen willst.
5. `profiles.h` öffnen. Default `ACTIVE_PROFILE` ist `PROFILE_GENERIC_MARLIN` (Auto-Detect von Baud + Capabilities via M115). Auf einen spezifischen Eintrag wie `PROFILE_ENDER3` ändern, wenn du die Detection-Probe überspringen willst.
6. Flashen

> ⚠ **Falls du das Repo forkst:** `config.h` ist von Git getrackt. Bevor du deinen Fork auf ein Public-Remote pusht, stelle sicher dass keine echten Credentials in `config.h` stehen. Entweder aus `config.h.example` zurücksetzen oder `MalyanLink_Bridge_v3/config.h` in deine eigene `.gitignore` aufnehmen.

## Sicherheit

Die Bridge ist für vertrauenswürdige LANs gemacht. Schutz-Layer pro Endpoint:

| Layer | `/` (Root) | `/cmd` | `/status` | `/update` |
|---|:---:|:---:|:---:|:---:|
| IP-Whitelist (RFC 1918 + link-local + loopback) | ✓ | ✓ | ✓ | ✓ |
| HTTP Basic Auth | ✓ | ✓ | ✓ | ✓ |
| Origin-Header-Check | | ✓ | | ✓ |
| CSRF-Token (`X-CSRF-Token`-Header) | | ✓ | | |
| G-Code-Blacklist | | ✓ | | |

Der WebSocket-Upgrade auf Port 81 verlangt das CSRF-Token als URL-Parameter, validiert den Origin-Header und macht denselben LAN-Check.

- **CSRF-Token:** 256-Bit-Hex, rotiert pro Boot, als `<meta name="csrf-token">` in der Seite eingebettet (Same-Origin-Policy verhindert dass Cross-Site-Scripts ihn lesen).
- **AP-Fallback:** wenn STA-WiFi nicht connectet, startet die Bridge einen AP `MalyanLink-Setup` mit zufälligem 12-Zeichen-Passwort, das pro Boot generiert und auf Splash-Screen + Serial-Console angezeigt wird.
- **G-Code-Blacklist:** Factory-Reset, EEPROM-Operationen, Debug-Mode-Overrides, Mechanik-überschreibende Kommandos. `EXPERT_GCODE=1` in `config.h` umgeht die Liste.

**Verschoben auf spätere Versionen:** HTTPS/TLS, Rate-Limiting, Per-User-Accounts. Bis dahin: in vertrauenswürdigem Netz betreiben.

## Drucker-Profil hinzufügen

1. Drucker per USB anschließen und in Arduino IDEs Serial Monitor `M115` ausführen
2. `BAUDRATE`, `MACHINE_TYPE` und Capabilities notieren
3. `M503` ausführen für Material-Presets und Steps/mm
4. Neuen Eintrag in `profiles.h` nach dem bestehenden Pattern hinzufügen
5. Richtig taggen:
   - `[BENCH-TESTED]` — nach physikalischer Verifikation
   - `[BINARY-DERIVED]` — aus Stock-Firmware extrahiert
   - `[CONFIG-BASED]` — aus Marlin-Configurations oder Community-Doku

Pull-Requests willkommen.

## Lizenz

[MIT](LICENSE).

---

Teil von [PURPLNOVA](https://purplnova.ddnsfree.com/) · Gebaut in Braunschweig

[English version: README.md](README.md)
