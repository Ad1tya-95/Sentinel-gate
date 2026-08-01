// ============================================================
//  USERS.INO — user database stored in ESP32 NVS flash
//  Survives reboots and firmware updates.
// ============================================================

extern UserRecord        userDB[];
extern int               userCount;
extern SemaphoreHandle_t userDbMutex;

void saveUserDB() {
  Preferences prefs;
  prefs.begin("users", false);
  prefs.putInt("count", userCount);
  for (int i = 0; i < userCount; i++) {
    char key[8];
    snprintf(key, sizeof(key), "u%d", i);
    prefs.putBytes(key, &userDB[i], sizeof(UserRecord));
  }
  prefs.end();
  Serial.printf("[DB] Saved %d users\n", userCount);
}

void loadUserDB() {
  Preferences prefs;
  prefs.begin("users", true);
  userCount = prefs.getInt("count", 0);
  if (userCount < 0 || userCount > MAX_USERS) userCount = 0;
  for (int i = 0; i < userCount; i++) {
    char key[8];
    snprintf(key, sizeof(key), "u%d", i);
    prefs.getBytes(key, &userDB[i], sizeof(UserRecord));
  }
  prefs.end();
  Serial.printf("[DB] Loaded %d users from flash\n", userCount);
}

bool addUser(const char* uid, const char* pin, const char* name) {
  if (xSemaphoreTake(userDbMutex, pdMS_TO_TICKS(1000)) != pdTRUE) return false;
  for (int i = 0; i < userCount; i++) {
    if (strcmp(userDB[i].uid, uid) == 0) {
      strlcpy(userDB[i].pin,  pin,  sizeof(userDB[i].pin));
      strlcpy(userDB[i].name, name, sizeof(userDB[i].name));
      saveUserDB();
      xSemaphoreGive(userDbMutex);
      Serial.printf("[DB] Updated: %s\n", name);
      return true;
    }
  }
  if (userCount >= MAX_USERS) {
    xSemaphoreGive(userDbMutex);
    Serial.println("[DB] ERROR: full");
    return false;
  }
  strlcpy(userDB[userCount].uid,  uid,  sizeof(userDB[userCount].uid));
  strlcpy(userDB[userCount].pin,  pin,  sizeof(userDB[userCount].pin));
  strlcpy(userDB[userCount].name, name, sizeof(userDB[userCount].name));
  userCount++;
  saveUserDB();
  xSemaphoreGive(userDbMutex);
  Serial.printf("[DB] Added: %s  UID=%s\n", name, uid);
  return true;
}

bool deleteUser(const char* uid) {
  if (xSemaphoreTake(userDbMutex, pdMS_TO_TICKS(1000)) != pdTRUE) return false;
  for (int i = 0; i < userCount; i++) {
    if (strcmp(userDB[i].uid, uid) == 0) {
      for (int j = i; j < userCount - 1; j++) userDB[j] = userDB[j + 1];
      userCount--;
      saveUserDB();
      xSemaphoreGive(userDbMutex);
      Serial.printf("[DB] Deleted UID=%s\n", uid);
      return true;
    }
  }
  xSemaphoreGive(userDbMutex);
  return false;
}

const UserRecord* findUser(const char* uid) {
  for (int i = 0; i < userCount; i++) {
    if (strcmp(userDB[i].uid, uid) == 0) return &userDB[i];
  }
  return nullptr;
}
