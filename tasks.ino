// ============================================================
//  TASKS.INO — all four FreeRTOS tasks + shared helpers
//  Firebase: uses legacy FirebaseESP32 library (FirebaseESP32.h)
//  API: Firebase.pushJSON(fbdo, path, json)
// ============================================================

extern MFRC522           rfid;
extern Adafruit_SSD1306  display;
extern Servo             gateServo;
extern QueueHandle_t     logQueue;
extern QueueHandle_t     displayQueue;
extern SemaphoreHandle_t wifiMutex;
extern SemaphoreHandle_t displayMutex;
extern SemaphoreHandle_t servoMutex;
extern volatile bool     motionActive;
extern volatile bool     gateIsOpen;
extern volatile bool     adminModeActive;
extern volatile int      bruteForceCount;
extern volatile unsigned long bruteForceWindowStart;
extern int               userCount;
extern UserRecord        userDB[];
extern FirebaseData    fbdo;
extern FirebaseAuth    fbAuth;
extern FirebaseConfig  fbConfig;
extern bool            firebaseReady;
extern QueueHandle_t firebaseQueue;

// ============================================================
//  HELPERS
// ============================================================

void getTimestamp(char* buf, size_t len) {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    snprintf(buf, len, "1970-01-01T00:00:00");
    return;
  }
  strftime(buf, len, "%Y-%m-%dT%H:%M:%S", &timeinfo);
}

const char* eventTypeStr(EventType t) {
  switch (t) {
    case EVT_MOTION_DETECTED:     return "MOTION_DETECTED";
    case EVT_RFID_VALID:          return "RFID_VALID";
    case EVT_RFID_INVALID:        return "RFID_INVALID";
    case EVT_PIN_VALID:           return "PIN_VALID";
    case EVT_PIN_INVALID:         return "PIN_INVALID";
    case EVT_ACCESS_GRANTED:      return "ACCESS_GRANTED";
    case EVT_ACCESS_DENIED:       return "ACCESS_DENIED";
    case EVT_BRUTE_FORCE:         return "BRUTE_FORCE_ALERT";
    case EVT_SUSPICIOUS_ACTIVITY: return "SUSPICIOUS_ACTIVITY";
    case EVT_GATE_OPEN:           return "GATE_OPEN";
    case EVT_GATE_CLOSE:          return "GATE_CLOSE";
    case EVT_SYSTEM_BOOT:         return "SYSTEM_BOOT";
    case EVT_USER_ADDED:          return "USER_ADDED";
    case EVT_USER_DELETED:        return "USER_DELETED";
    case EVT_OTA_START:           return "OTA_START";
    case EVT_OTA_COMPLETE:        return "OTA_COMPLETE";
    default:                      return "UNKNOWN";
  }
}

void pushLog(EventType type, const char* uid = "", const char* extra = "") {
  LogEntry entry;
  entry.type = type;
  strlcpy(entry.uid,   uid,   sizeof(entry.uid));
  strlcpy(entry.extra, extra, sizeof(entry.extra));
  getTimestamp(entry.timestamp, sizeof(entry.timestamp));
  if (xQueueSend(logQueue, &entry, pdMS_TO_TICKS(100)) != pdTRUE) {
    Serial.println("[WARN] Log queue full, dropped");
  }
}

void pushDisplay(const char* l1, const char* l2, const char* l3, uint32_t dur = 2000) {
  DisplayMsg msg;
  strlcpy(msg.line1, l1, sizeof(msg.line1));
  strlcpy(msg.line2, l2, sizeof(msg.line2));
  strlcpy(msg.line3, l3, sizeof(msg.line3));
  msg.durationMs = dur;
  xQueueSend(displayQueue, &msg, pdMS_TO_TICKS(50));
}

void uidToString(MFRC522::Uid* uid, char* buf) {
  buf[0] = '\0';
  for (byte i = 0; i < uid->size; i++) {
    char hex[3];
    sprintf(hex, "%02X", uid->uidByte[i]);
    strcat(buf, hex);
  }
}

// HIGH = ON, LOW = OFF for GPIO17 buzzer
// If buzzer beeps when it should be silent, swap HIGH/LOW here
void buzzerSet(bool on) {
  digitalWrite(BUZZER_PIN, on ? HIGH : LOW);
}

void buzzerBeep(int times, int onMs, int offMs) {
  for (int i = 0; i < times; i++) {
    buzzerSet(true);
    vTaskDelay(pdMS_TO_TICKS(onMs));
    buzzerSet(false);
    if (i < times - 1) vTaskDelay(pdMS_TO_TICKS(offMs));
  }
}

void trackFailedAttempt(const char* uid = "") {
  unsigned long now = millis();
  if (now - bruteForceWindowStart > BRUTE_FORCE_WINDOW_MS) {
    bruteForceWindowStart = now;
    bruteForceCount = 0;
  }
  bruteForceCount++;
  Serial.printf("[SECURITY] Failed: %d/%d\n", bruteForceCount, BRUTE_FORCE_THRESHOLD);
  if (bruteForceCount >= BRUTE_FORCE_THRESHOLD) {
    pushLog(EVT_BRUTE_FORCE, uid, "Threshold exceeded");
    pushDisplay("!! BRUTE FORCE !!", "ALERT SENT", "", 5000);
    buzzerBeep(10, 100, 50);
    bruteForceCount = 0;
  }
}

void openGate(const char* uid) {
  if (xSemaphoreTake(servoMutex, pdMS_TO_TICKS(500)) == pdTRUE) {
    gateIsOpen = true;
    gateServo.write(90);
    pushLog(EVT_GATE_OPEN, uid);
    pushDisplay("ACCESS GRANTED", "Gate Open", uid, 0);
    buzzerBeep(1, 300, 0);
    Serial.println("[GATE] Open — 90 degrees");
    xSemaphoreGive(servoMutex);

    vTaskDelay(pdMS_TO_TICKS(GATE_OPEN_DURATION_MS));

    if (xSemaphoreTake(servoMutex, pdMS_TO_TICKS(500)) == pdTRUE) {
      gateServo.write(0);
      gateIsOpen = false;
      pushLog(EVT_GATE_CLOSE, uid);
      pushDisplay("Gate Closed", "", "", 2000);
      Serial.println("[GATE] Closed — 0 degrees");
      xSemaphoreGive(servoMutex);
    }
  }
}

bool readPin(char* pinBuf, int maxLen, uint32_t timeoutMs) {
  int idx = 0;
  memset(pinBuf, 0, maxLen);
  unsigned long start = millis();
  pushDisplay("Enter PIN:", "", "# confirm  * cancel", 0);
  while (millis() - start < timeoutMs) {
    char key = keypad.getKey();
    if (key) {
      if (key == '#') { pinBuf[idx] = '\0'; return true; }
      if (key == '*') return false;
      if (idx < maxLen - 1) {
        pinBuf[idx++] = key;
        char mask[22] = "";
        for (int i = 0; i < idx; i++) strcat(mask, "*");
        pushDisplay("Enter PIN:", mask, "# confirm  * cancel", 0);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
  return false;
}

bool waitForRFID(char* uidOut, uint32_t timeoutMs) {
  unsigned long start = millis();
  while (millis() - start < timeoutMs) {
    if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
      uidToString(&rfid.uid, uidOut);
      rfid.PICC_HaltA();
      rfid.PCD_StopCrypto1();
      return true;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  return false;
}

// ============================================================
//  ADMIN MODE
// ============================================================
void handleAdminMode() {
  adminModeActive = true;
  Serial.println("[ADMIN] Entered");
  pushDisplay("ADMIN MODE", "Enter admin PIN", "then press #", 0);

  char entered[MAX_PIN_LENGTH + 1];
  if (!readPin(entered, sizeof(entered), 15000)) {
    adminModeActive = false;
    pushDisplay("Cancelled", "", "", 1500);
    return;
  }
  if (strcmp(entered, ADMIN_PIN) != 0) {
    pushDisplay("Wrong admin PIN", "", "", 2000);
    buzzerBeep(3, 200, 100);
    trackFailedAttempt("ADMIN");
    adminModeActive = false;
    return;
  }

  buzzerBeep(2, 100, 60);
  pushDisplay("Admin access OK", "1=Add  2=Delete", "3=List   *=Exit", 0);
  Serial.println("[ADMIN] Granted. 1=Add 2=Del 3=List *=Exit");

  unsigned long timeout = millis();
  while (millis() - timeout < 60000) {
    char key = keypad.getKey();
    if (!key) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }

    if (key == '1') {
      pushDisplay("Scan new card", "Hold to reader", "now...", 0);
      char newUid[20];
      if (!waitForRFID(newUid, 15000)) {
        pushDisplay("No card found", "Timed out", "", 2000); continue;
      }
      Serial.printf("[ADMIN] Scanned: %s\n", newUid);
      if (findUser(newUid)) {
        pushDisplay("Card exists", "Will update PIN", newUid, 2000);
      } else {
        pushDisplay("Card scanned:", newUid, "Now enter PIN", 1500);
      }
      char newPin[MAX_PIN_LENGTH + 1], confirmPin[MAX_PIN_LENGTH + 1];
      if (!readPin(newPin, sizeof(newPin), 20000)) {
        pushDisplay("Cancelled", "", "", 1500); continue;
      }
      pushDisplay("Confirm PIN:", "", "Same PIN then #", 0);
      if (!readPin(confirmPin, sizeof(confirmPin), 20000)) {
        pushDisplay("Cancelled", "", "", 1500); continue;
      }
      if (strcmp(newPin, confirmPin) != 0) {
        pushDisplay("PINs dont match", "Try again", "", 2500);
        buzzerBeep(2, 200, 100); continue;
      }
      char autoName[20];
      snprintf(autoName, sizeof(autoName), "User_%d", userCount + 1);
      if (addUser(newUid, newPin, autoName)) {
        pushLog(EVT_USER_ADDED, newUid, autoName);
        pushDisplay("User Added!", autoName, newUid, 3000);
        buzzerBeep(2, 150, 60);
      } else {
        pushDisplay("DB Full!", "Max 20 users", "", 2000);
      }
      timeout = millis();
    }

    else if (key == '2') {
      pushDisplay("Delete user", "Scan card", "to remove", 0);
      char delUid[20];
      if (!waitForRFID(delUid, 15000)) {
        pushDisplay("No card", "", "", 1500); continue;
      }
      const UserRecord* u = findUser(delUid);
      if (!u) { pushDisplay("Not registered", "", "", 2000); continue; }
      char uname[20];
      strlcpy(uname, u->name, sizeof(uname));
      char confirmMsg[22];
      snprintf(confirmMsg, sizeof(confirmMsg), "Delete %s?", uname);
      pushDisplay(confirmMsg, "# = yes", "* = cancel", 0);
      unsigned long cs = millis();
      bool confirmed = false;
      while (millis() - cs < 10000) {
        char c = keypad.getKey();
        if (c == '#') { confirmed = true; break; }
        if (c == '*') break;
        vTaskDelay(pdMS_TO_TICKS(100));
      }
      if (confirmed && deleteUser(delUid)) {
        pushLog(EVT_USER_DELETED, delUid, uname);
        pushDisplay("Deleted", uname, "", 2000);
        buzzerBeep(1, 300, 0);
      } else {
        pushDisplay("Cancelled", "", "", 1500);
      }
      timeout = millis();
    }

    else if (key == '3') {
      Serial.printf("[ADMIN] Users: %d/%d\n", userCount, MAX_USERS);
      if (userCount == 0) {
        pushDisplay("No users yet", "Add one first", "", 2000);
      } else {
        for (int i = 0; i < userCount; i++) {
          char l1[22];
          snprintf(l1, sizeof(l1), "%d/%d: %s", i+1, userCount, userDB[i].name);
          pushDisplay(l1, userDB[i].uid, "", 2500);
          Serial.printf("  [%d] %-12s UID=%s\n", i+1, userDB[i].name, userDB[i].uid);
          vTaskDelay(pdMS_TO_TICKS(2600));
        }
      }
      pushDisplay("1=Add  2=Delete", "3=List  *=Exit", "", 0);
      timeout = millis();
    }

    else if (key == '*') break;
  }

  adminModeActive = false;
  pushDisplay("Admin exited", "Monitoring...", "", 2000);
  Serial.println("[ADMIN] Exited");
}

// ============================================================
//  TASK 1: Authentication — Core 1, priority 3
// ============================================================
void taskAuthentication(void* pvParams) {
  char uidStr[20];
  char pinBuf[MAX_PIN_LENGTH + 1];
  Serial.println("[TASK] Auth started — Core 1");

  while (true) {
    char key = keypad.getKey();
    if (key == 'A') {
      handleAdminMode();
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }

    if (digitalRead(PIR_PIN) == HIGH) {
      motionActive = true;
      pushLog(EVT_MOTION_DETECTED);
      pushDisplay("Motion Detected", "Present RFID", "Card to reader", 0);
      Serial.println("[AUTH] Motion detected");

      unsigned long sessionStart = millis();
      bool rfidReceived = false;

      while (millis() - sessionStart < SESSION_TIMEOUT_MS) {
        char k = keypad.getKey();
        if (k == 'A') { handleAdminMode(); break; }

        if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
          uidToString(&rfid.uid, uidStr);
          rfid.PICC_HaltA();
          rfid.PCD_StopCrypto1();
          rfidReceived = true;
          Serial.printf("[AUTH] Card: %s\n", uidStr);

          const UserRecord* user = findUser(uidStr);

          if (!user) {
            pushLog(EVT_RFID_INVALID, uidStr, "Unknown card");
            pushDisplay("!! INTRUDER !!", "Unknown card", uidStr, 4000);
            buzzerBeep(5, 300, 100);
            trackFailedAttempt(uidStr);
            pushLog(EVT_ACCESS_DENIED, uidStr, "Invalid RFID");
            Serial.printf("[AUTH] INTRUDER: %s\n", uidStr);
            break;
          }

          pushLog(EVT_RFID_VALID, uidStr, user->name);
          pushDisplay("Card accepted", user->name, "Enter PIN...", 1500);
          buzzerBeep(1, 100, 0);
          Serial.printf("[AUTH] Valid: %s\n", user->name);

          bool accessGranted = false;
          for (int attempt = 1; attempt <= PIN_ATTEMPTS; attempt++) {
            Serial.printf("[AUTH] PIN attempt %d/%d\n", attempt, PIN_ATTEMPTS);
            bool confirmed = readPin(pinBuf, sizeof(pinBuf), PIN_ENTRY_TIMEOUT_MS);

            if (!confirmed) {
              pushDisplay("PIN cancelled", "", "", 2000);
              Serial.println("[AUTH] PIN cancelled");
              break;
            }

            if (strcmp(pinBuf, user->pin) == 0) {
              pushLog(EVT_PIN_VALID,      uidStr, user->name);
              pushLog(EVT_ACCESS_GRANTED, uidStr, user->name);
              accessGranted = true;
              Serial.printf("[AUTH] GRANTED: %s\n", user->name);
              break;
            } else {
              pushLog(EVT_PIN_INVALID, uidStr, "Wrong PIN");
              trackFailedAttempt(uidStr);
              Serial.printf("[AUTH] Wrong PIN — %s attempt %d\n", user->name, attempt);
              if (attempt < PIN_ATTEMPTS) {
                char msg[22];
                snprintf(msg, sizeof(msg), "%d attempt(s) left", PIN_ATTEMPTS - attempt);
                pushDisplay("Wrong PIN!", msg, "Try again", 2000);
                buzzerBeep(2, 200, 100);
              }
            }
          }

          if (accessGranted) {
            openGate(uidStr);
          } else {
            pushLog(EVT_ACCESS_DENIED, uidStr, "All PIN attempts failed");
            pushDisplay("!! INTRUDER !!", "Access Denied", user->name, 5000);
            buzzerBeep(6, 400, 100);
            Serial.printf("[AUTH] DENIED: %s\n", user->name);
          }
          break;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
      }

      if (!rfidReceived && motionActive &&
          millis() - sessionStart >= SUSPICIOUS_TIMEOUT_MS) {
        pushLog(EVT_SUSPICIOUS_ACTIVITY, "", "Motion, no RFID");
        pushDisplay("SUSPICIOUS", "Motion no input", "Logged", 3000);
        buzzerBeep(3, 150, 150);
        Serial.println("[AUTH] Suspicious activity logged");
      }

      motionActive = false;
    }
    vTaskDelay(pdMS_TO_TICKS(150));
  }
}

// ============================================================
//  TASK 2: Logging — Core 0, priority 2
//  Serial always. Firebase via legacy FirebaseESP32 library.
//  Uses Firebase.pushJSON() which auto-generates unique keys.
// ============================================================
void taskLogging(void* pvParams) {
  LogEntry entry;
  Serial.println("[TASK] Log started — Core 0");

  while (true) {
    if (xQueueReceive(logQueue, &entry, pdMS_TO_TICKS(500)) == pdTRUE) {

      // Always print to Serial
      Serial.printf("[LOG] %s | %-24s | UID:%-12s | %s\n",
        entry.timestamp,
        eventTypeStr(entry.type),
        strlen(entry.uid)   ? entry.uid   : "-",
        strlen(entry.extra) ? entry.extra : "-");

#if FIREBASE_ENABLED
      // Forward to Firebase task — non-blocking
      xQueueSend(firebaseQueue, &entry, pdMS_TO_TICKS(0));
#endif
    }
  }
}

// ============================================================
//  TASK 3: Display — Core 0, priority 1
// ============================================================
void taskDisplay(void* pvParams) {
  DisplayMsg msg, current;
  strlcpy(current.line1, "SentinelGate",  sizeof(current.line1));
  strlcpy(current.line2, "Ready",         sizeof(current.line2));
  strlcpy(current.line3, "Press A=Admin", sizeof(current.line3));
  current.durationMs = 0;
  Serial.println("[TASK] Display started — Core 0");

  while (true) {
    if (xQueueReceive(displayQueue, &msg, pdMS_TO_TICKS(100)) == pdTRUE) {
      memcpy(&current, &msg, sizeof(DisplayMsg));
    }

    if (xSemaphoreTake(displayMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      display.clearDisplay();

      // White header bar
      display.fillRect(0, 0, 128, 13, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK);
      display.setTextSize(1);
      display.setCursor(2, 3);
      display.print("SentinelGate");
      if (adminModeActive) {
        display.setCursor(74, 3);
        display.print("[ADMIN]");
      } else if (WiFi.status() == WL_CONNECTED) {
        display.setCursor(98, 3);
        display.print("WiFi");
      }

      // Body
      display.setTextColor(SSD1306_WHITE);
      display.setTextSize(1);
      display.setCursor(0, 17); display.print(current.line1);
      display.setCursor(0, 30); display.print(current.line2);
      display.setCursor(0, 43); display.print(current.line3);

      // Footer — time right, user count left
      struct tm ti;
      if (getLocalTime(&ti)) {
        char ts[10];
        strftime(ts, sizeof(ts), "%H:%M:%S", &ti);
        display.setCursor(78, 56);
        display.print(ts);
      }
      char uc[8];
      snprintf(uc, sizeof(uc), "U:%d", userCount);
      display.setCursor(0, 56);
      display.print(uc);

      display.display();
      xSemaphoreGive(displayMutex);
    }

    if (current.durationMs > 0) {
      vTaskDelay(pdMS_TO_TICKS(current.durationMs));
      strlcpy(current.line1, adminModeActive ? "ADMIN MODE"    : "Monitoring...", sizeof(current.line1));
      strlcpy(current.line2, motionActive    ? "Motion active" : "No motion",     sizeof(current.line2));
      strlcpy(current.line3, "Press A=Admin", sizeof(current.line3));
      current.durationMs = 0;
    } else {
      vTaskDelay(pdMS_TO_TICKS(500));
    }
  }
}

void taskFirebase(void* pvParams) {
  Serial.println("[TASK] Firebase started — Core 1");
  vTaskDelay(pdMS_TO_TICKS(8000)); // wait for WiFi + NTP to fully settle

  LogEntry entry;
  while (true) {
    // Call Firebase.loop() regularly — required by this library version

    if (xQueueReceive(firebaseQueue, &entry, pdMS_TO_TICKS(100)) == pdTRUE) {
      if (!firebaseReady || WiFi.status() != WL_CONNECTED) {
        Serial.println("[Firebase] Skipped — not ready");
        continue;
      }

      FirebaseJson json;
      json.set("event",     eventTypeStr(entry.type));
      json.set("uid",       entry.uid);
      json.set("timestamp", entry.timestamp);
      json.set("extra",     entry.extra);

      if (Firebase.RTDB.pushJSON(&fbdo, FIREBASE_LOG_PATH, &json)) {
        Serial.printf("[Firebase] Sent: %s\n", eventTypeStr(entry.type));
      } else {
        Serial.printf("[Firebase] Failed: %s\n", fbdo.errorReason().c_str());
      }

      // Yield after each send
      vTaskDelay(pdMS_TO_TICKS(200));
    }
  }
}
// ============================================================
//  TASK 4: OTA — Core 0, priority 1
// ============================================================
void taskOTA(void* pvParams) {
  ArduinoOTA.setHostname(OTA_HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() {
    pushLog(EVT_OTA_START, "", "Firmware update");
    pushDisplay("OTA UPDATE", "Do not power off", "Updating...", 0);
    Serial.println("[OTA] Starting");
  });
  ArduinoOTA.onEnd([]() {
    Serial.println("[OTA] Done — restarting");
    pushDisplay("OTA Done", "Restarting...", "", 2000);
  });
  ArduinoOTA.onProgress([](unsigned int p, unsigned int t) {
    Serial.printf("[OTA] %u%%\r", p / (t / 100));
  });
  ArduinoOTA.onError([](ota_error_t e) {
    Serial.printf("[OTA] Error[%u]\n", e);
    pushDisplay("OTA Error!", "", "", 3000);
  });
  ArduinoOTA.begin();
  Serial.printf("[OTA] Ready — hostname: %s\n", OTA_HOSTNAME);

  while (true) {
    ArduinoOTA.handle();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
