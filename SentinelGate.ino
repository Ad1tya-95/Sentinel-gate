// ============================================================
//  SENTINELGATE.INO  —  main file
//  setup() and loop() only. Everything else is in:
//    config.h   — all pins, constants, Firebase settings
//    users.ino  — user database stored in ESP32 flash
//    tasks.ino  — all four FreeRTOS tasks
// ============================================================
//
//  LIBRARIES — install via Arduino IDE → Tools → Manage Libraries:
//    MFRC522              by GithubCommunity
//    Keypad               by Mark Stanley
//    Adafruit SSD1306     by Adafruit
//    Adafruit GFX Library by Adafruit
//    ESP32Servo           by Kevin Harrington
//    WiFiManager          by tzapu
//    Firebase ESP32 Client by Mobizt   ← FirebaseESP32.h
//    ArduinoOTA           built-in, no install needed
//
//  BOARD SETTINGS:
//    Board:            ESP32 Dev Module
//    Partition Scheme: Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)
//    Upload Speed:     921600
//
//  PIN CHANGES FROM ORIGINAL WIRING:
//    Buzzer:    GPIO 2  → GPIO 17  (GPIO2 is strapping pin)
//    Keypad R2: GPIO 12 → GPIO 16  (GPIO12 is strapping pin)
// ============================================================

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <ArduinoOTA.h>
#include <Wire.h>
#include <SPI.h>
#include <MFRC522.h>
#include <Keypad.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ESP32Servo.h>
#include <Preferences.h>
#include <Firebase_ESP_Client.h>
#include <addons/TokenHelper.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "config.h"

// ============================================================
//  KEYPAD
// ============================================================
const byte ROWS = 4;
const byte COLS = 4;
char hexaKeys[ROWS][COLS] = {
  {'1','2','3','A'},
  {'4','5','6','B'},
  {'7','8','9','C'},
  {'*','0','#','D'}
};
byte rowPins[ROWS] = {KR1, KR2, KR3, KR4};
byte colPins[COLS] = {KC1, KC2, KC3, KC4};
Keypad keypad = Keypad(makeKeymap(hexaKeys), rowPins, colPins, ROWS, COLS);

// ============================================================
//  GLOBAL OBJECTS
// ============================================================
MFRC522          rfid(RFID_SS_PIN, RFID_RST_PIN);
Adafruit_SSD1306 display(OLED_WIDTH, OLED_HEIGHT, &Wire, -1);
Servo            gateServo;


// Firebase objects
FirebaseData     fbdo;
FirebaseAuth     fbAuth;
FirebaseConfig   fbConfig;
bool             firebaseReady = false;

// FreeRTOS
QueueHandle_t     logQueue;
QueueHandle_t     displayQueue;
QueueHandle_t     firebaseQueue;
SemaphoreHandle_t wifiMutex;
SemaphoreHandle_t displayMutex;
SemaphoreHandle_t servoMutex;
SemaphoreHandle_t userDbMutex;

// User database
UserRecord        userDB[MAX_USERS];
int               userCount = 0;

// Shared state
volatile bool          motionActive          = false;
volatile bool          gateIsOpen            = false;
volatile bool          adminModeActive        = false;
volatile int           bruteForceCount        = 0;
volatile unsigned long bruteForceWindowStart  = 0;

// ============================================================
//  FIREBASE INIT
//  Legacy FirebaseESP32 library — simple begin(host, auth)
// ============================================================
void initFirebase() {
#if FIREBASE_ENABLED
  fbConfig.api_key = "";
  fbConfig.database_url = "https://" FIREBASE_HOST;
  fbConfig.signer.tokens.legacy_token = FIREBASE_AUTH;
  fbConfig.token_status_callback = tokenStatusCallback;

  Firebase.begin(&fbConfig, &fbAuth);
  Firebase.reconnectWiFi(true);
  fbdo.setResponseSize(4096);

  unsigned long start = millis();
  while (!Firebase.ready() && millis() - start < 8000) {
    delay(300);
  }
  firebaseReady = Firebase.ready();
  Serial.printf("[Firebase] %s\n", firebaseReady ? "Ready" : "Not ready — check credentials");
#endif
}

// ============================================================
//  SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n========================================");
  Serial.println("  SentinelGate — booting");
  Serial.println("========================================");

  // --- Pin modes ---
  pinMode(PIR_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, HIGH);

  // --- I2C + OLED ---
  Wire.begin(OLED_SDA, OLED_SCL);
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
    Serial.println("[ERROR] OLED not found — check SDA->21 SCL->22 VCC->3.3V GND->GND");
  } else {
    Serial.println("[OK] OLED ready");
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println("SentinelGate");
    display.println("Booting...");
    display.display();
  }

  // --- SPI + RFID ---
  SPI.begin();
  rfid.PCD_Init();
  byte ver = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  if (ver == 0x00 || ver == 0xFF) {
    Serial.println("[ERROR] RFID not found — check MOSI->23 MISO->19 SCK->18 SDA->5 RST->27");
  } else {
    Serial.printf("[OK] RFID ready (v%X)\n", ver);
  }

  // --- Servo ---
  gateServo.attach(SERVO_PIN);
  gateServo.write(0);
  Serial.println("[OK] Servo ready — 0 degrees (closed)");

  // --- Load users from flash ---
  loadUserDB();

  // --- FreeRTOS primitives ---
  logQueue     = xQueueCreate(LOG_QUEUE_SIZE,     sizeof(LogEntry));
  displayQueue = xQueueCreate(DISPLAY_QUEUE_SIZE, sizeof(DisplayMsg));
  firebaseQueue = xQueueCreate(20,                 sizeof(LogEntry));
  wifiMutex    = xSemaphoreCreateMutex();
  displayMutex = xSemaphoreCreateMutex();
  servoMutex   = xSemaphoreCreateMutex();
  userDbMutex  = xSemaphoreCreateMutex();
  Serial.println("[OK] FreeRTOS ready");

  // --- WiFiManager ---
  display.clearDisplay();
  display.setCursor(0, 0);
  display.println("Connecting WiFi...");
  display.println("");
  display.println("First boot? Join:");
  display.println("SentinelGate-Setup");
  display.display();

  Serial.println("[WiFi] Starting WiFiManager...");
  WiFiManager wm;
  wm.setConfigPortalTimeout(120);
  wm.setConnectTimeout(15);

  bool wifiOk = wm.autoConnect("SentinelGate-Setup");

  if (wifiOk) {
    Serial.printf("[WiFi] Connected — IP: %s\n", WiFi.localIP().toString().c_str());
    Serial.printf("[WiFi] Network: %s\n", WiFi.SSID().c_str());

    // Sync time via NTP
    configTime(NTP_GMT_OFFSET, NTP_DST_OFFSET, NTP_SERVER);
    delay(1500);
    struct tm ti;
    if (getLocalTime(&ti)) {
      char ts[30];
      strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &ti);
      Serial.printf("[NTP] Time synced: %s\n", ts);
    } else {
      Serial.println("[NTP] Waiting for sync...");
    }

    // Init Firebase
    initFirebase();

    display.clearDisplay();
    display.setCursor(0, 0);
    display.println("WiFi connected!");
    display.println(WiFi.localIP().toString().c_str());
    display.println(firebaseReady ? "Firebase: OK" : "Firebase: OFF");
    display.display();
    delay(2000);

  } else {
    Serial.println("[WiFi] Not connected — offline mode");
    display.clearDisplay();
    display.setCursor(0, 0);
    display.println("WiFi failed");
    display.println("Offline mode");
    display.display();
    delay(2000);
  }

  Serial.printf("[BOOT] Users in DB: %d\n", userCount);
  Serial.println("[BOOT] Press A on keypad = admin mode");

  // --- Launch FreeRTOS tasks ---
  xTaskCreatePinnedToCore(taskAuthentication, "Auth",    8192,  NULL, 3, NULL, 1);
  xTaskCreatePinnedToCore(taskLogging,        "Log",     8192,  NULL, 2, NULL, 0);
  xTaskCreatePinnedToCore(taskFirebase,       "Firebase",32768, NULL, 1, NULL, 1);
  xTaskCreatePinnedToCore(taskDisplay,        "Display", 4096,  NULL, 1, NULL, 0);
  xTaskCreatePinnedToCore(taskOTA,            "OTA",     4096,  NULL, 1, NULL, 0);

  Serial.println("[BOOT] All 4 tasks launched");
  Serial.println("========================================\n");

  // Boot beep
  digitalWrite(BUZZER_PIN, HIGH); delay(100);
  digitalWrite(BUZZER_PIN, LOW);  delay(80);
  digitalWrite(BUZZER_PIN, HIGH); delay(100);
  digitalWrite(BUZZER_PIN, LOW);
}

// ============================================================
//  LOOP — FreeRTOS handles everything
// ============================================================
void loop() {
  vTaskDelay(pdMS_TO_TICKS(10000));
}
