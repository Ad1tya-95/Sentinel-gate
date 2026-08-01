# SentinelGate — IoT-Based Smart Access Control System

An ESP32-based access control system with RFID + keypad two-factor authentication, a servo-actuated gate, real-time cloud logging, brute-force detection, and a live web analytics dashboard.

Built for the Open Elective: IoT Applications course, 2nd year CSE — GITAM University (2025–26).

## Features

- **Two-factor authentication** — RFID card + numeric PIN via 4x4 keypad
- **FreeRTOS multitasking** — five tasks pinned across both ESP32 cores (authentication, event logging, Firebase sync, OLED display, OTA updates), synchronized with queues and mutexes rather than blocking `delay()` calls
- **Cloud logging** — every access event is pushed to Firebase Realtime Database
- **Live analytics dashboard** — web dashboard (`dashboard.html`, Chart.js) visualizing access events, denials, and system status
- **Brute-force protection** — automatic lockout after repeated failed attempts within a rolling time window
- **OTA firmware updates** — reflash over Wi-Fi without a USB cable
- **OLED status display** — live gate/system status on a 128x64 SSD1306 screen
- **Offline fallback** — runs standalone if Wi-Fi/Firebase is unavailable

## Hardware

| Component | Notes |
|---|---|
| ESP32 Dev Module | main controller |
| MFRC522 RFID reader | card authentication |
| 4x4 matrix keypad | PIN entry |
| SG90 servo | gate actuator |
| SSD1306 OLED (128x64, I2C) | status display |
| Buzzer | audio feedback |
| PIR sensor | motion trigger (HC-SR501) |

Full pin mapping is in `config.h`.

## Software / Libraries

- Arduino core for ESP32
- `MFRC522` (GithubCommunity)
- `Keypad` (Mark Stanley)
- `Adafruit SSD1306` + `Adafruit GFX`
- `ESP32Servo`
- `WiFiManager` (tzapu)
- `Firebase ESP32 Client` (Mobizt)
- `ArduinoOTA` (built-in)
- FreeRTOS (built-in with ESP32 core)

## Setup

1. Install the libraries above via Arduino IDE → Tools → Manage Libraries.
2. Board settings: **ESP32 Dev Module**, Partition Scheme: *Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)*, Upload Speed: `921600`.
3. Copy `secrets.h.example` → `secrets.h` and fill in your own Firebase Realtime Database URL and database secret. `secrets.h` is gitignored and will not be committed.
4. Wire the hardware per `config.h` pin definitions.
5. Flash `SentinelGate.ino` to the ESP32.
6. On first boot, connect to the `SentinelGate-Setup` Wi-Fi access point to configure your home Wi-Fi via WiFiManager.
7. Open `dashboard.html` in a browser (pointed at your Firebase project) to view live access logs.

> **Security note:** an earlier version of this project had the Firebase database secret hardcoded directly in `config.h`. It has since been moved to a gitignored `secrets.h` and the original key was rotated. If you fork this, generate your own Firebase credentials — never commit `secrets.h`.

## Project Structure

```
SentinelGate.ino     — setup() and loop(), task creation
config.h             — pin definitions, constants, structs, event types
secrets.h.example    — template for Firebase credentials (copy to secrets.h)
tasks.ino            — the 5 FreeRTOS tasks (auth, logging, firebase sync, display, OTA)
users.ino            — user database stored in ESP32 flash (Preferences)
dashboard.html        — web dashboard for live access logs
```

## Contributors

Makham Aditya Sai, Vyshnavi Pastam

## Status / Known Limitations

- Admin PIN and OTA password are static defaults in `config.h` — rotate these for anything beyond a demo/prototype.
- No rate limiting on the Firebase Realtime Database rules themselves (auth is handled app-side, not via DB rules).
