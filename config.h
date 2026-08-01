#pragma once

// ============================================================
//  CONFIG.H — change ALL your settings here, nowhere else
// ============================================================

// ---- FIREBASE -----------------------------------------------
// Credentials live in secrets.h, which is gitignored and never
// committed. Copy secrets.h.example -> secrets.h and fill in
// your own Firebase project's values before building.
#include "secrets.h"

// Path in database where logs are stored
#define FIREBASE_LOG_PATH  "/logs"

// Set to true once HOST and AUTH are filled in correctly
#define FIREBASE_ENABLED  true

// ---- PIN DEFINITIONS ----------------------------------------
#define PIR_PIN       34   // HC-SR501 OUT
#define SERVO_PIN     4    // SG90 yellow wire
#define BUZZER_PIN    17   // buzzer I/O  (moved from GPIO2)
#define RFID_SS_PIN   5    // RFID SDA/SS
#define RFID_RST_PIN  27   // RFID RST
#define OLED_SDA      21   // OLED SDA
#define OLED_SCL      22   // OLED SCL

// Keypad rows (top → bottom)
#define KR1  13    // row 1: 1 2 3 A
#define KR2  16    // row 2: 4 5 6 B  (moved from GPIO12)
#define KR3  14    // row 3: 7 8 9 C
#define KR4  26    // row 4: * 0 # D

// Keypad cols (left → right)
#define KC1  25    // col 1: 1 4 7 *
#define KC2  33    // col 2: 2 5 8 0
#define KC3  32    // col 3: 3 6 9 #
#define KC4  15    // col 4: A B C D

// ---- OLED ---------------------------------------------------
#define OLED_WIDTH   128
#define OLED_HEIGHT  64
#define OLED_ADDR    0x3C

// ---- OTA ----------------------------------------------------
#define OTA_HOSTNAME  "SentinelGate"
#define OTA_PASSWORD  "sentinel123"

// ---- TIMEZONE — IST = UTC+5:30 = 19800s --------------------
#define NTP_SERVER      "pool.ntp.org"
#define NTP_GMT_OFFSET  19800
#define NTP_DST_OFFSET  0

// ---- SECURITY -----------------------------------------------
#define ADMIN_PIN        "9999"
#define MAX_USERS        20
#define MAX_PIN_LENGTH   6
#define PIN_ATTEMPTS     3

// ---- TIMING (milliseconds) ----------------------------------
#define SESSION_TIMEOUT_MS      15000
#define PIN_ENTRY_TIMEOUT_MS    15000
#define SUSPICIOUS_TIMEOUT_MS   10000
#define GATE_OPEN_DURATION_MS   5000

// ---- BRUTE FORCE --------------------------------------------
#define BRUTE_FORCE_WINDOW_MS   60000
#define BRUTE_FORCE_THRESHOLD   5

// ---- FREERTOS -----------------------------------------------
#define LOG_QUEUE_SIZE      20
#define DISPLAY_QUEUE_SIZE  10

// ---- EVENT TYPES --------------------------------------------
enum EventType {
  EVT_MOTION_DETECTED,
  EVT_RFID_VALID,
  EVT_RFID_INVALID,
  EVT_PIN_VALID,
  EVT_PIN_INVALID,
  EVT_ACCESS_GRANTED,
  EVT_ACCESS_DENIED,
  EVT_BRUTE_FORCE,
  EVT_SUSPICIOUS_ACTIVITY,
  EVT_GATE_OPEN,
  EVT_GATE_CLOSE,
  EVT_SYSTEM_BOOT,
  EVT_USER_ADDED,
  EVT_USER_DELETED,
  EVT_OTA_START,
  EVT_OTA_COMPLETE
};

// ---- STRUCTS ------------------------------------------------
struct LogEntry {
  EventType type;
  char      uid[20];
  char      timestamp[30];
  char      extra[64];
};

struct DisplayMsg {
  char     line1[22];
  char     line2[22];
  char     line3[22];
  uint32_t durationMs;
};

struct UserRecord {
  char uid[20];
  char pin[MAX_PIN_LENGTH + 1];
  char name[20];
};
