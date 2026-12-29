// AI-assisted: Antigravity, 2026-12-21; đã kiểm chứng: biên dịch PlatformIO & nạp mạch thực tế ESP32-S3-N16R8
// Smart Home / HomeKit Controller - YD-ESP32-S3-N16R8 (Hoc phan 076275)
// Non-blocking millis() | Hysteresis | Button Debounce | Sensor Error Handling | Wi-Fi/MQTT Auto-Reconnect

#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <MFRC522.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <time.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <LiquidCrystal_I2C.h>

#include "secrets.h"
#include "config.h"

DHT dht(PIN_DHT11, DHT11);
MFRC522 mfrc522(PIN_RFID_SS, PIN_RFID_RST);
LiquidCrystal_I2C* lcd = nullptr;
bool lcdOk = false;
bool rfidOk = false;

WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
Preferences prefs;
WebServer portalServer(80);
DNSServer dnsServer;

bool portalActive = false;
unsigned long btnHoldStartAt = 0;
bool btnHoldTriggered = false;
unsigned long portalRestartAt = 0;

String wifiSsid = WIFI_SSID;
String wifiPass = WIFI_PASS;
String mqttHost = MQTT_HOST;
#ifndef PORTAL_AP_PASS
#define PORTAL_AP_PASS "SmartHome2026"
#endif

// Chong DoS / flood lenh MQTT (toi da 10 lenh / 1000ms)
unsigned long mqttCmdWindowAt = 0;
uint8_t mqttCmdCount          = 0;

// Trang thai he thong
String currentMode = "auto";  // "auto" | "manual"
bool armed         = true;    // Tu dong bao ve khi o che do AUTO!

// Trang thai cam bien
float tempC        = 0.0f;
float humPct       = 0.0f;
bool  dhtOk        = false;
int   ldrRaw       = 0;
int   ldrPct       = 0;       // 0% = rat toi, 100% = rat sang
bool  pirMotion    = false;
bool  pirStuck     = false;
String pirState    = "warmup";

// Trang thai co cau chap hanh
bool    lightOn       = false;  // Den 1 (GPIO 7)
bool    relayOn       = false;  // Den 2 (GPIO 6)
bool    led3On        = false;  // Den 3 (GPIO 39)
bool    manualRelay   = false;
bool    manualLed3    = false;
bool    isDarkState   = false; // Trang thai co hysteresis cho LDR

// Smart Hotel Keycard (RC522 + 5V Relay) - mac dinh BAT bao mat khoa bang the tu!
bool    hotelMode     = true;   // true: Phai dat the RFID moi duoc bam nut / dieu khien den quat
String  roomState     = "vacant"; // "vacant" | "occupied" | "grace" | "denied"
String  savedUid1     = "";
String  savedUid2     = "";
String  lastCardUid   = "";
String  rfidEvent     = "";     // "checkin" | "checkout" | "denied" | "learned"
bool    cardPresent   = false;
bool    rfidLearnMode = false;
int     graceLeftS    = 0;
unsigned long lastCardSeenAt  = 0;
unsigned long graceStartedAt  = 0;
unsigned long deniedUntil     = 0;
unsigned long lastRfidReadAt  = 0;
unsigned long lastEventSentAt = 0;
unsigned long lockFlashUntil  = 0;
bool    overheatAlarm = false; // Trang thai co hysteresis cho DHT11
bool    intrusionAlarm = false;
bool    buzzerOn      = false;
bool    manualBuzzer  = false;
uint8_t rgbR = 255, rgbG = 220, rgbB = 180;
uint8_t btnCycleIdx   = 0; // 0:AUTO, 1:DO, 2:XANH LA, 3:XANH DUONG, 4:TAT
const char* colorName = "AM AP";

// Dong ho thuc te NTP (GMT+7) & lich bat/tat den tu dong luu trong NVS
bool    ntpSynced      = false;
bool    schedEnabled   = true;
uint8_t schedOnHour    = SCHEDULE_ON_HOUR;
uint8_t schedOnMin     = 0;
uint8_t schedOffHour   = SCHEDULE_OFF_HOUR;
uint8_t schedOffMin    = 0;
uint8_t ldrDarkPct     = LDR_DARK_ON_PCT;
uint8_t ldrBrightPct   = LDR_BRIGHT_OFF_PCT;
uint16_t ldrDarkRaw    = 4095;    // Moc raw khi TOI (0%), hieu chuan luu NVS (ho tro man hinh PC)
uint16_t ldrBrightRaw  = 0;       // Moc raw khi SANG (100%), hieu chuan luu NVS
bool    autoNeedPir    = true;    // true: Toi + Co nguoi | false: Chi can Toi la bat den ngay
bool    autoLed1       = true;    // Tu dong bat Den 1 (GPIO 7) khi troi toi
bool    autoLed2       = false;   // Tu dong bat Den 2 (GPIO 6) khi troi toi
bool    autoLed3       = false;   // Tu dong bat Den 3 (GPIO 39) khi troi toi
bool    isNightSched   = false;
int8_t  simHour        = -1;      // -1 = dung gio that NTP, >=0 = gia lap gio de demo (vd: 18)
int     curHour        = 0;
int     curMin         = 0;
String  timeStr        = "--:--";
String  autoReason     = "OFF";

void saveSchedulePrefs() {
  prefs.begin("sched-cfg", false);
  prefs.putBool("en", schedEnabled);
  prefs.putUChar("on_h", schedOnHour);
  prefs.putUChar("on_m", schedOnMin);
  prefs.putUChar("off_h", schedOffHour);
  prefs.putUChar("off_m", schedOffMin);
  prefs.putUChar("ldr_dk", ldrDarkPct);
  prefs.putUChar("ldr_br", ldrBrightPct);
  prefs.putUShort("dk_raw", ldrDarkRaw);
  prefs.putUShort("br_raw", ldrBrightRaw);
  prefs.putBool("need_pir", autoNeedPir);
  prefs.putBool("auto_l1", autoLed1);
  prefs.putBool("auto_l2", autoLed2);
  prefs.putBool("auto_l3", autoLed3);
  prefs.end();
}

void loadSchedulePrefs() {
  prefs.begin("sched-cfg", true);
  schedEnabled = prefs.getBool("en", true);
  schedOnHour  = prefs.getUChar("on_h", SCHEDULE_ON_HOUR);
  schedOnMin   = prefs.getUChar("on_m", 0);
  schedOffHour = prefs.getUChar("off_h", SCHEDULE_OFF_HOUR);
  schedOffMin  = prefs.getUChar("off_m", 0);
  ldrDarkPct   = prefs.getUChar("ldr_dk", LDR_DARK_ON_PCT);
  ldrBrightPct = prefs.getUChar("ldr_br", LDR_BRIGHT_OFF_PCT);
  ldrDarkRaw   = prefs.getUShort("dk_raw", 4095);
  ldrBrightRaw = prefs.getUShort("br_raw", 0);
  autoNeedPir  = prefs.getBool("need_pir", true);
  autoLed1     = prefs.getBool("auto_l1", true);
  autoLed2     = prefs.getBool("auto_l2", false);
  autoLed3     = prefs.getBool("auto_l3", false);
  prefs.end();
}

void saveRfidPrefs() {
  prefs.begin("rfid-cfg", false);
  prefs.putBool("hotel", hotelMode);
  prefs.putString("uid1", savedUid1);
  prefs.putString("uid2", savedUid2);
  prefs.end();
}

void loadRfidPrefs() {
  prefs.begin("rfid-cfg", true);
  hotelMode = prefs.getBool("hotel", true);
  savedUid1 = prefs.getString("uid1", "");
  savedUid2 = prefs.getString("uid2", "");
  prefs.end();
}

void applyRelay(bool on) {
  digitalWrite(PIN_LED_1, lightOn ? HIGH : LOW);
  digitalWrite(PIN_LED_2, on ? HIGH : LOW);
  digitalWrite(PIN_LED_3, led3On ? HIGH : LOW);
}

void initRfid() {
  SPI.begin(PIN_RFID_SCK, PIN_RFID_MISO, PIN_RFID_MOSI, PIN_RFID_SS);
  mfrc522.PCD_Init();
  delay(20);
  byte v = mfrc522.PCD_ReadRegister(mfrc522.VersionReg);
  if (v == 0x00 || v == 0xFF) {
    rfidOk = false;
    Serial.println("[RFID] Chua thay RC522 (kiem tra 3V3, GND, SS=10, MOSI=11, SCK=12, MISO=13, RST=21). Tiep tuc khong RFID.");
  } else {
    rfidOk = true;
    Serial.printf("[RFID] Da phat hien MFRC522 (ver=0x%02X) | HotelMode=%d | UID1='%s' | UID2='%s'\n",
                  v, hotelMode, savedUid1.c_str(), savedUid2.c_str());
  }
}

String readUidHex(const MFRC522::Uid& uid) {
  String s = "";
  for (byte i = 0; i < uid.size; i++) {
    if (uid.uidByte[i] < 0x10) s += "0";
    s += String(uid.uidByte[i], HEX);
  }
  s.toUpperCase();
  return s;
}

bool isAuthorizedUid(const String& uid) {
  if (!uid.length()) return false;
  return (uid == savedUid1) || (uid == savedUid2);
}

void applyRgb(bool on, uint8_t r, uint8_t g, uint8_t b);
void setBuzzerPin(bool on);
void triggerShortBeep(unsigned long durationMs);
void publishTelemetry();

void updateRfid(unsigned long now) {
  if (!rfidOk) return;
  if (now - lastRfidReadAt < 100) return;
  lastRfidReadAt = now;

  // Kiem tra co the dang dat tren RC522 khong (ke ca the van giu yen)
  bool found = false;
  String uid = "";
  byte atqa[2];
  byte atqaSize = sizeof(atqa);
  MFRC522::StatusCode st = mfrc522.PICC_WakeupA(atqa, &atqaSize);
  if (st == MFRC522::STATUS_OK || st == MFRC522::STATUS_COLLISION) {
    if (mfrc522.PICC_ReadCardSerial()) {
      uid = readUidHex(mfrc522.uid);
      found = uid.length() > 0;
      mfrc522.PICC_HaltA();
    }
  }

  if (found) {
    lastCardUid = uid;
    // Che do hoc the moi -> luu vao NVS
    if (rfidLearnMode) {
      rfidLearnMode = false;
      if (savedUid1 == uid || savedUid2 == uid) {
        Serial.printf("[RFID-LEARN] The %s da duoc luu truoc do!\n", uid.c_str());
      } else if (!savedUid1.length()) {
        savedUid1 = uid;
      } else {
        savedUid2 = uid;
      }
      saveRfidPrefs();
      rfidEvent = "learned";
      lastEventSentAt = now;
      triggerShortBeep(140);
      Serial.printf("[RFID-LEARN] Da luu the %s vao NVS! (UID1=%s, UID2=%s)\n",
                    uid.c_str(), savedUid1.c_str(), savedUid2.c_str());
      if (mqttClient.connected()) publishTelemetry();
      return;
    }

    if (isAuthorizedUid(uid)) {
      lastCardSeenAt = now;
      bool wasInactive = !cardPresent || roomState == "vacant" || roomState == "grace";
      cardPresent = true;
      graceStartedAt = 0;
      graceLeftS = 0;
      if (roomState != "occupied") {
        roomState = "occupied";
        if (hotelMode && wasInactive) {
          if (currentMode == "auto") {
            manualRelay = false;
            manualLed3 = false;
          } else {
            relayOn = true;
            lightOn = true;
            led3On = true;
            manualRelay = true;
            manualLed3 = true;
          }
          armed = false;
          rgbR = 255; rgbG = 220; rgbB = 180;
          colorName = "AM AP";
          rfidEvent = "checkin";
          lastEventSentAt = now;
          triggerShortBeep(100);
          Serial.printf("[HOTEL] CHECK-IN the %s -> CAP DIEN PHONG (Relay=ON, Light=ON)\n", uid.c_str());
          if (mqttClient.connected()) publishTelemetry();
        }
      }
    } else if (now >= deniedUntil) {
      deniedUntil = now + 2000;
      rfidEvent = "denied";
      lastEventSentAt = now;
      triggerShortBeep(180);
      lockFlashUntil = now + 1000;
      Serial.printf("[HOTEL] TU CHOI THE LA: %s -> KHONG CAP DIEN!\n", uid.c_str());
      if (mqttClient.connected()) publishTelemetry();
    }
  } else {
    // Khong thay the -> xu ly rut the dem nguoc 10 giay (Grace Period)
    if (hotelMode && cardPresent && (now - lastCardSeenAt >= 800)) {
      if (graceStartedAt == 0) {
        graceStartedAt = now;
        roomState = "grace";
        Serial.println("[HOTEL] Da rut the! Bat dau dem nguoc 10s truoc khi ngat dien...");
      }
      unsigned long elapsed = now - graceStartedAt;
      if (elapsed >= HOTEL_GRACE_MS) {
        cardPresent = false;
        graceStartedAt = 0;
        graceLeftS = 0;
        roomState = "vacant";
        relayOn = false;
        manualRelay = false;
        lightOn = false;
        led3On = false;
        manualLed3 = false;
        armed = true;
        rfidEvent = "checkout";
        lastEventSentAt = now;
        triggerShortBeep(180);
        Serial.println("[HOTEL] CHECK-OUT! Het 10s -> NGAT RELAY & TAT DEN TIET KIEM DIEN!");
        if (mqttClient.connected()) publishTelemetry();
      } else {
        graceLeftS = (int)((HOTEL_GRACE_MS - elapsed + 999) / 1000);
      }
    }
  }

  // Tu xoa co su kien sau 4s de Web/Telegram khong lap lai
  if (rfidEvent.length() && (now - lastEventSentAt >= 4000)) {
    rfidEvent = "";
  }
}

// Bo dem non-blocking (millis)
unsigned long lastWiFiAttempt  = 0;
unsigned long lastMqttAttempt  = 0;
unsigned long lastDhtReadAt    = 0;
unsigned long lastLdrReadAt    = 0;
unsigned long lastLdrBlankAt   = 0;
unsigned long lastPirReadAt    = 0;
unsigned long lastLcdUpdateAt  = 0;
unsigned long lastLcdScrollAt  = 0;
unsigned long lastTelemetryAt  = 0;
unsigned long lastMotionAt     = 0;
unsigned long lastBeepToggleAt = 0;
unsigned long lastLedToggleAt  = 0;
unsigned long lastErrBeepAt    = 0;
unsigned long beepOnceUntil    = 0;

unsigned long pirHighSince     = 0;
unsigned long pirLowSince      = 0;
uint8_t dhtFailStreak          = 0;
float   smoothedTempC          = 0.0f;
float   smoothedHumPct         = 0.0f;
float   dhtTempHist[5]         = {0, 0, 0, 0, 0};
float   dhtHumHist[5]          = {0, 0, 0, 0, 0};
uint8_t dhtHistIdx             = 0;
uint8_t dhtHistCount           = 0;
float   smoothedLdrPct         = 0.0f;
bool    ldrInitialized         = false;
int     ldrRawHist[5]          = {0, 0, 0, 0, 0};
uint8_t ldrHistIdx             = 0;
uint8_t ldrHistCount           = 0;
int     ldrLastSpread          = 0;
size_t  lcdScrollIdx           = 0;

// Chong doi 3 nut nhan (debounce 50ms)
bool btnLastRaw       = HIGH;
bool btnStableState   = HIGH;
unsigned long btnChangedAt = 0;
uint8_t btnClickCount      = 0;
unsigned long btnLastClickAt = 0;
bool btnPortalWarned       = false;
bool btnResetWarned        = false;
unsigned long showNetInfoUntil = 0;

bool btnLightLastRaw       = HIGH;
bool btnLightStable        = HIGH;
unsigned long btnLightChangedAt = 0;
bool btnRelayLastRaw       = HIGH;
bool btnRelayStable        = HIGH;
unsigned long btnRelayChangedAt = 0;

bool isRoomUnlocked() {
  return !hotelMode || cardPresent;
}

void denyLockedAction(const char* src) {
  lockFlashUntil = millis() + 1000;
  rfidEvent = "locked";
  lastEventSentAt = millis();
  triggerShortBeep(120); // Non-blocking, khong delay() trong loop()!
  Serial.printf("[LOCK] Tu choi thao tac (%s) vi CHUA DAT THE RFID!\n", src);
  if (mqttClient.connected()) publishTelemetry();
}

bool wasWifiConnected = false;
bool beepState        = false;
bool statusLedState   = false;
String serialBuf      = "";

// ------------------ RGB & BUZZER HELPERS ------------------
void factoryResetAndRestart();

void applyRgb(bool on, uint8_t r, uint8_t g, uint8_t b) {
  ledcWrite(PIN_RGB_R, on ? r : 0);
  ledcWrite(PIN_RGB_G, on ? g : 0);
  ledcWrite(PIN_RGB_B, on ? b : 0);
}

void setBuzzerPin(bool on) {
  digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
}

void triggerShortBeep(unsigned long durationMs) {
  unsigned long until = millis() + durationMs;
  if (until > beepOnceUntil) beepOnceUntil = until;
}

// ------------------ I2C LCD AUTO-DETECT ------------------
uint8_t scanLcdAddress() {
  uint8_t candidates[2] = {0x27, 0x3F};
  for (uint8_t i = 0; i < 2; i++) {
    Wire.beginTransmission(candidates[i]);
    if (Wire.endTransmission() == 0) return candidates[i];
  }
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) return addr;
  }
  return 0;
}

void initLcd() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  uint8_t addr = scanLcdAddress();
  if (addr == 0) {
    lcdOk = false;
    Serial.println("[LCD] Khong tim thay LCD I2C (kiem tra SDA=8, SCL=9, VCC/GND). Tiep tuc khong LCD.");
    return;
  }
  lcd = new LiquidCrystal_I2C(addr, 16, 2);
  lcd->init();
  lcd->backlight();
  lcd->clear();
  lcd->setCursor(0, 0);
  lcd->print("SmartHome ESP32");
  lcd->setCursor(0, 1);
  lcd->print("Dang khoi dong..");
  lcdOk = true;
  Serial.printf("[LCD] Da phat hien LCD 1602 I2C tai dia chi 0x%02X -> OK!\n", addr);
}

void updateLcd(unsigned long now) {
  if (!lcdOk || !lcd) return;

  // Khi bam 3 lan nut GPIO 5: hien dia chi IP ket noi remote trong 6 giay
  if (now < showNetInfoUntil) {
    if (now - lastLcdUpdateAt >= 300) {
      lastLcdUpdateAt = now;
      char l1[17], l2[17];
      if (WiFi.status() == WL_CONNECTED) {
        snprintf(l1, sizeof(l1), "E:%-14s", WiFi.localIP().toString().c_str());
      } else {
        snprintf(l1, sizeof(l1), "WiFi: CHUA NOI! ");
      }
      snprintf(l2, sizeof(l2), "W:%-14s", mqttHost.c_str());
      lcd->setCursor(0, 0);
      lcd->print(l1);
      lcd->setCursor(0, 1);
      lcd->print(l2);
    }
    return;
  }

  // Uu tien hien trang thai dem nguoc rut the khach san (Hotel Keycard)
  if (hotelMode && roomState == "grace") {
    if (now - lastLcdUpdateAt >= 250) {
      lastLcdUpdateAt = now;
      char l2[17];
      snprintf(l2, sizeof(l2), "Con %2d giay...  ", graceLeftS);
      lcd->setCursor(0, 0);
      lcd->print("RUT THE! TAT SAU");
      lcd->setCursor(0, 1);
      lcd->print(l2);
    }
    return;
  }
  if (hotelMode && rfidLearnMode) {
    if (now - lastLcdUpdateAt >= 300) {
      lastLcdUpdateAt = now;
      lcd->setCursor(0, 0);
      lcd->print("HOC THE RFID MOI");
      lcd->setCursor(0, 1);
      lcd->print("Quet the vao... ");
    }
    return;
  }
  if (hotelMode && now < lockFlashUntil) {
    if (now - lastLcdUpdateAt >= 200) {
      lastLcdUpdateAt = now;
      lcd->setCursor(0, 0);
      lcd->print("  DA KHOA NUT!  ");
      lcd->setCursor(0, 1);
      lcd->print("Can dat the RFID");
    }
    return;
  }
  if (hotelMode && roomState == "vacant") {
    if (now - lastLcdUpdateAt >= 500) {
      lastLcdUpdateAt = now;
      lcd->setCursor(0, 0);
      lcd->print("  PHONG TRONG   ");
      lcd->setCursor(0, 1);
      lcd->print("Dat the de bat! ");
    }
    return;
  }

  // Dong 1: Co dinh, ro rang, de doc (cap nhat moi 500ms)
  if (now - lastLcdUpdateAt >= LCD_UPDATE_MS) {
    lastLcdUpdateAt = now;
    char line1[17];
    if (dhtOk) {
      snprintf(line1, sizeof(line1), "T:%4.1fC  H:%2.0f%%  ", tempC, humPct);
    } else {
      snprintf(line1, sizeof(line1), "DHT11: DANG DOC ");
    }
    lcd->setCursor(0, 0);
    lcd->print(line1);
  }

  // Dong 2: Chay chu cham muot (850ms/buoc) de khong bi bong mo tren LCD 1602!
  if (now - lastLcdScrollAt >= 850) {
    lastLcdScrollAt = now;
    char msg[112];
    if (overheatAlarm) {
      snprintf(msg, sizeof(msg), "CANH BAO: QUA NHIET %.1fC!    ", tempC);
    } else if (intrusionAlarm) {
      snprintf(msg, sizeof(msg), "CANH BAO: PHAT HIEN XAM NHAP!    ");
    } else {
      const char* lightLvl = (ldrPct < 35) ? "TOI" : ((ldrPct <= 65) ? "VUA" : "SANG");
      snprintf(msg, sizeof(msg),
               "%s | %s | Mau:%s | Sang:%d%%(%s) | PIR:%s | Den:%s    ",
               (currentMode == "auto") ? "TU DONG" : "THU CONG",
               timeStr.c_str(),
               colorName,
               ldrPct,
               lightLvl,
               pirMotion ? "CO" : "0",
               lightOn ? "BAT" : "TAT");
    }
    size_t len = strlen(msg);
    if (lcdScrollIdx >= len) lcdScrollIdx = 0;
    char window[17];
    for (int i = 0; i < 16; i++) {
      window[i] = msg[(lcdScrollIdx + i) % len];
    }
    window[16] = '\0';
    lcd->setCursor(0, 1);
    lcd->print(window);
    lcdScrollIdx = (lcdScrollIdx + 1) % len;
  }
}

// ------------------ SERIAL INTERACTIVE WIFI SETUP ------------------
String readSerialLineTimeout(unsigned long timeoutMs = 60000) {
  String line = "";
  unsigned long start = millis();
  while (millis() - start < timeoutMs) {
    while (Serial.available()) {
      char c = (char)Serial.read();
      if (c == '\r') continue;
      if (c == '\n') { line.trim(); return line; }
      line += c;
    }
    delay(10);
  }
  line.trim();
  return line;
}

void runInteractiveWifiSetup() {
  Serial.println("\n[WiFi] Dang quet Wi-Fi 2.4GHz...");
  WiFi.disconnect(true);
  WiFi.mode(WIFI_STA);
  int n = WiFi.scanNetworks();
  if (n <= 0) { Serial.println("[WiFi] Khong thay mang nao."); return; }
  for (int i = 0; i < n; i++) {
    Serial.printf("[%d] %s (%ld dBm)\n", i, WiFi.SSID(i).c_str(), (long)WiFi.RSSI(i));
  }
  Serial.print("Chon so thu tu (hoac 'c' huy): ");
  String s = readSerialLineTimeout();
  if (!s.length() || s.equalsIgnoreCase("c")) { WiFi.scanDelete(); return; }
  int idx = s.toInt();
  if (idx < 0 || idx >= n) { WiFi.scanDelete(); return; }
  String chosen = WiFi.SSID(idx);
  WiFi.scanDelete();
  Serial.printf("Mat khau cho '%s': ", chosen.c_str());
  String pw = readSerialLineTimeout();
  wifiSsid = chosen;
  wifiPass = pw;
  prefs.begin("wifi-cfg", false);
  prefs.putString("ssid", wifiSsid);
  prefs.putString("pass", wifiPass);
  prefs.end();
  Serial.print("IP MQTT Broker moi (Enter de giu nguyen '" + mqttHost + "'): ");
  String mHost = readSerialLineTimeout(30000);
  if (mHost.length() >= 7) {
    mqttHost = mHost;
    prefs.begin("wifi-cfg", false);
    prefs.putString("mqtt", mqttHost);
    prefs.end();
    mqttClient.disconnect();
    mqttClient.setServer(mqttHost.c_str(), MQTT_PORT);
    lastMqttAttempt = 0;
    Serial.printf("[MQTT] Da luu Broker -> %s:%d\n", mqttHost.c_str(), MQTT_PORT);
  }
  WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
  lastWiFiAttempt = millis();
  wasWifiConnected = false;
}

void scanMqttBroker() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[MQTT-SCAN] Chua ket noi Wi-Fi!");
    return;
  }
  IPAddress local = WiFi.localIP();
  Serial.printf("[MQTT-SCAN] Dang quet cong %d tren dai %d.%d.%d.x ...\n",
                MQTT_PORT, local[0], local[1], local[2]);
  WiFiClient probe;
  for (int i = 1; i <= 254; i++) {
    if (i == local[3]) continue;
    IPAddress target(local[0], local[1], local[2], i);
    if (probe.connect(target, MQTT_PORT, 60)) {
      probe.stop();
      mqttHost = target.toString();
      prefs.begin("wifi-cfg", false);
      prefs.putString("mqtt", mqttHost);
      prefs.end();
      mqttClient.disconnect();
      mqttClient.setServer(mqttHost.c_str(), MQTT_PORT);
      lastMqttAttempt = 0;
      Serial.printf("[MQTT-SCAN] TIM THAY BROKER: %s:%d -> Da luu NVS & dang ket noi!\n",
                    mqttHost.c_str(), MQTT_PORT);
      return;
    }
  }
  Serial.println("[MQTT-SCAN] Khong tim thay broker nao. Hay dam bao Mosquitto dang chay & mo port 1883.");
}

void startSetupPortal();
void stopSetupPortal();

String cachedWifiOpts = "";

void refreshPortalScan() {
  int n = WiFi.scanNetworks(false, false);
  cachedWifiOpts = "";
  for (int i = 0; i < n && i < 15; i++) {
    String ss = WiFi.SSID(i);
    if (!ss.length()) continue;
    String esc = ss;
    esc.replace("&", "&amp;");
    esc.replace("<", "&lt;");
    esc.replace(">", "&gt;");
    esc.replace("'", "");
    esc.replace("\"", "");
    cachedWifiOpts += "<button type='button' class='w' onclick=\"document.getElementById('s').value='" + esc + "'\">";
    cachedWifiOpts += esc + " <span>" + String((long)WiFi.RSSI(i)) + " dBm</span></button>";
  }
  WiFi.scanDelete();
  if (!cachedWifiOpts.length()) {
    cachedWifiOpts = "<p style='color:#94a3b8;font-size:13px'>Khong thay Wi-Fi 2.4GHz. Bam Quet lai.</p>";
  }
}

void handlePortalRoot() {
  String html =
    "<!DOCTYPE html><html lang='vi'><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>SmartHome Setup</title>"
    "<style>body{background:#090d16;color:#f1f5f9;font-family:sans-serif;padding:16px;margin:0}"
    ".c{max-width:420px;margin:0 auto;background:#131a29;border:1px solid #243147;border-radius:16px;padding:18px}"
    "h2{margin:0 0 6px;color:#22d3ee}p{margin:0 0 12px;color:#94a3b8;font-size:13px}"
    "label{display:block;font-size:12px;color:#94a3b8;margin:10px 0 4px}"
    "input{width:100%;box-sizing:border-box;padding:11px;border-radius:10px;border:1px solid #334155;background:#0b101b;color:#fff;font-size:15px}"
    ".w{width:100%;display:flex;justify-content:space-between;background:#1a2336;color:#e2e8f0;border:1px solid #2c3a54;border-radius:10px;padding:10px;margin:5px 0;font-size:14px;cursor:pointer}"
    ".w span{color:#38bdf8;font-size:12px}"
    ".btn{width:100%;padding:12px;border:none;border-radius:12px;background:#06b6d4;color:#052028;font-weight:700;font-size:15px;margin-top:14px;cursor:pointer}"
    ".btn2{background:#1f2937;color:#cbd5e1;margin-top:8px}</style></head><body><div class='c'>"
    "<h2>SmartHome Wi-Fi Setup</h2><p>Chon mang 2.4GHz va nhap IP may tinh chay Mosquitto</p>"
    + cachedWifiOpts +
    "<form method='POST' action='/save'>"
    "<label>Ten Wi-Fi (SSID)</label><input id='s' name='ssid' value='" + wifiSsid + "' required>"
    "<label>Mat khau Wi-Fi</label><input name='pass' type='password' placeholder='De trong neu mang mo'>"
    "<label>IP MQTT Broker (Laptop / PC)</label><input name='mqtt' value='" + mqttHost + "' required>"
    "<button class='btn' type='submit'>Luu &amp; Ket Noi</button></form>"
    "<button class='btn btn2' onclick=\"location.href='/rescan'\">Quet lai Wi-Fi</button>"
    "<button class='btn btn2' onclick=\"location.href='/exit'\">Thoat Setup</button>"
    "</div></body></html>";
  portalServer.sendHeader("Cache-Control", "no-store");
  portalServer.send(200, "text/html; charset=utf-8", html);
}

void handlePortalSave() {
  String ns = portalServer.arg("ssid");
  String np = portalServer.arg("pass");
  String nm = portalServer.arg("mqtt");
  ns.trim();
  nm.trim();
  if (ns.length() > 0) {
    wifiSsid = ns;
    wifiPass = np;
    if (nm.length() >= 7) mqttHost = nm;
    prefs.begin("wifi-cfg", false);
    prefs.putString("ssid", wifiSsid);
    prefs.putString("pass", wifiPass);
    prefs.putString("mqtt", mqttHost);
    prefs.end();
    Serial.printf("[PORTAL] Da luu WiFi='%s' | MQTT='%s' -> Khoi dong lai...\n", wifiSsid.c_str(), mqttHost.c_str());
  }
  portalServer.send(200, "text/html; charset=utf-8",
    "<!DOCTYPE html><html><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<body style='background:#090d16;color:#6ee7b7;font-family:sans-serif;text-align:center;padding:40px'>"
    "<h2>Da luu cau hinh!</h2><p style='color:#cbd5e1'>ESP32-S3 dang khoi dong lai va ket noi vao <b>" + wifiSsid + "</b>.</p></body></html>");
  portalRestartAt = millis() + 1200;
}

void startSetupPortal() {
  if (portalActive) return;
  portalActive = true;
  portalRestartAt = 0;
  mqttClient.disconnect();

  // Quet Wi-Fi 1 lan TRUOC khi phat AP -> trang 192.168.4.1 mo tuc thi, khong treo!
  WiFi.disconnect(false, false);
  WiFi.mode(WIFI_STA);
  delay(80);
  refreshPortalScan();

  IPAddress apIP(192, 168, 4, 1);
  IPAddress netMask(255, 255, 255, 0);
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(apIP, apIP, netMask); // Co dinh 192.168.4.1
  WiFi.softAP("SmartHome-Setup", PORTAL_AP_PASS); // Bao ve bang WPA2-PSK
  delay(100);
  dnsServer.start(53, "*", apIP);

  portalServer.on("/", HTTP_GET, handlePortalRoot);
  portalServer.on("/rescan", HTTP_GET, []() {
    refreshPortalScan();
    portalServer.sendHeader("Location", "http://192.168.4.1/", true);
    portalServer.send(302, "text/plain", "");
  });
  portalServer.on("/save", HTTP_POST, handlePortalSave);
  portalServer.on("/exit", HTTP_GET, []() {
    portalServer.send(200, "text/plain", "Dang thoat setup...");
    stopSetupPortal();
  });
  // Redirect nhanh moi probe OS (iOS/Android) ve http://192.168.4.1/ thay vi quet Wi-Fi lai
  portalServer.onNotFound([]() {
    portalServer.sendHeader("Location", "http://192.168.4.1/", true);
    portalServer.send(302, "text/plain", "");
  });
  portalServer.begin();

  triggerShortBeep(180);
  if (lcdOk && lcd) {
    lcd->clear();
    lcd->setCursor(0, 0);
    lcd->print("AP:SmartHome-Set");
    lcd->setCursor(0, 1);
    lcd->print(PORTAL_AP_PASS);
  }
  Serial.printf("[PORTAL] Bat che do cai dat (WPA2)! Wi-Fi='SmartHome-Setup' | Pass='%s' -> http://%s\n",
                PORTAL_AP_PASS, WiFi.softAPIP().toString().c_str());
}

void stopSetupPortal() {
  if (!portalActive) return;
  portalActive = false;
  dnsServer.stop();
  portalServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
  lastWiFiAttempt = millis();
  wasWifiConnected = false;
  Serial.println("[PORTAL] Da tat che do setup -> quay lai che do binh thuong.");
}

void handleSerial() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      serialBuf.trim();
      if (serialBuf.equalsIgnoreCase("wifi") || serialBuf.equalsIgnoreCase("w")) {
        runInteractiveWifiSetup();
      } else if (serialBuf.equalsIgnoreCase("setup") || serialBuf.equalsIgnoreCase("ap")) {
        startSetupPortal();
      } else if (serialBuf.equalsIgnoreCase("scanmqtt")) {
        scanMqttBroker();
      } else if (serialBuf.startsWith("mqtt ") || serialBuf.startsWith("MQTT ")) {
        String ip = serialBuf.substring(5);
        ip.trim();
        if (ip.length() >= 7) {
          mqttHost = ip;
          prefs.begin("wifi-cfg", false);
          prefs.putString("mqtt", mqttHost);
          prefs.end();
          mqttClient.disconnect();
          mqttClient.setServer(mqttHost.c_str(), MQTT_PORT);
          lastMqttAttempt = 0;
          Serial.printf("[MQTT] Da doi & luu NVS -> %s:%d\n", mqttHost.c_str(), MQTT_PORT);
        }
      } else if (serialBuf.equalsIgnoreCase("caldark")) {
        ldrDarkRaw = (uint16_t)constrain(ldrRaw, 0, 4095);
        saveSchedulePrefs();
        triggerShortBeep(80);
        Serial.printf("[LDR-CAL] Da luu moc TOI (0%%): raw=%u\n", ldrDarkRaw);
      } else if (serialBuf.equalsIgnoreCase("calbright")) {
        ldrBrightRaw = (uint16_t)constrain(ldrRaw, 0, 4095);
        saveSchedulePrefs();
        triggerShortBeep(80);
        Serial.printf("[LDR-CAL] Da luu moc SANG (100%%): raw=%u\n", ldrBrightRaw);
      } else if (serialBuf.equalsIgnoreCase("rfidlearn")) {
        rfidLearnMode = true;
        Serial.println("[RFID-LEARN] Hay quet the tu / tag xanh vao dau doc RC522...");
      } else if (serialBuf.equalsIgnoreCase("rfidclear")) {
        savedUid1 = ""; savedUid2 = ""; saveRfidPrefs();
        Serial.println("[RFID] Da xoa toan bo the da luu!");
      } else if (serialBuf.equalsIgnoreCase("hotel")) {
        hotelMode = !hotelMode;
        saveRfidPrefs();
        Serial.printf("[HOTEL] Che do The tu khach san: %s\n", hotelMode ? "BAT" : "TAT");
      } else if (serialBuf.equalsIgnoreCase("relay")) {
        manualRelay = !manualRelay;
        relayOn = manualRelay;
        applyRelay(relayOn);
        Serial.printf("[LED-PHU] Trang thai LED don sac (GPIO %d): %s\n", PIN_LED_ROOM, relayOn ? "ON" : "OFF");
      } else if (serialBuf.equalsIgnoreCase("factoryreset")) {
        factoryResetAndRestart();
      } else if (serialBuf.equalsIgnoreCase("calreset")) {
        ldrDarkRaw = 4095; ldrBrightRaw = 0;
        saveSchedulePrefs();
        Serial.println("[LDR-CAL] Da reset hieu chuan ve mac dinh (TOI=4095, SANG=0)");
      } else if (serialBuf.equalsIgnoreCase("info")) {
        Serial.printf("[INFO] %s | Mode=%s | Sched=%s | MQTT=%s | T=%.1fC H=%.0f%% (ok=%d) | LDR=%d%% (raw=%d spread=%d dk=%u br=%u) | PIR=%s | Light=%d (%s)\n",
                      timeStr.c_str(), currentMode.c_str(), isNightSched ? "TOI(18-06)" : "NGAY",
                      mqttHost.c_str(), tempC, humPct, dhtOk, ldrPct, ldrRaw, ldrLastSpread, ldrDarkRaw, ldrBrightRaw, pirState.c_str(), lightOn, autoReason.c_str());
      } else if (serialBuf.equalsIgnoreCase("beep")) {
        triggerShortBeep(400);
        Serial.println("[BUZZER] Test bip 400ms!");
      } else if (serialBuf.equalsIgnoreCase("auto")) {
        currentMode = "auto"; btnCycleIdx = 0; armed = true; manualBuzzer = false;
        colorName = "AM AP"; rgbR = 255; rgbG = 220; rgbB = 180;
        Serial.println("[MODE] Chuyen ve TU DONG (AUTO + ARMED=1)");
      } else if (serialBuf.equalsIgnoreCase("arm")) {
        armed = true; Serial.println("[SEC] ARMED = 1");
      } else if (serialBuf.equalsIgnoreCase("disarm")) {
        armed = false; Serial.println("[SEC] ARMED = 0");
      } else if (serialBuf.equalsIgnoreCase("sim18")) {
        simHour = 18;
        Serial.println("[TIME] Da gia lap gio 18:30 (demo bat den tu dong theo lich!)");
      } else if (serialBuf.equalsIgnoreCase("simoff") || serialBuf.equalsIgnoreCase("time")) {
        if (serialBuf.equalsIgnoreCase("simoff")) simHour = -1;
        Serial.printf("[TIME] Gio=%s | NTP=%d | Sim=%d | KhungToi=%d\n",
                      timeStr.c_str(), ntpSynced, (int)simHour, isNightSched);
      }
      serialBuf = "";
    } else {
      serialBuf += c;
    }
  }
}

// ------------------ SENSORS (NON-BLOCKING + BO LOC ON DINH) ------------------
void updateDht(unsigned long now) {
  if (now - lastDhtReadAt < DHT_READ_MS) return;
  lastDhtReadAt = now;
  float t = dht.readTemperature();
  float h = dht.readHumidity();

  if (isnan(t) || isnan(h) || t < -10.0f || t > 80.0f || h < 0.0f || h > 100.0f) {
    if (dhtFailStreak < 10) dhtFailStreak++;
    // Chi bao loi khi hong >= 3 lan lien tiep (tranh nhap nhay ERR do ngat Wi-Fi!)
    if (dhtFailStreak >= 3) {
      dhtOk = false;
      Serial.println("[DHT11] LOI DOC CAM BIEN (3 lan lien tiep) - kiem tra DATA=GPIO 4, 3V3, GND!");
    }
    return;
  }

  // Ap dung he so hieu chuan thuc te (doi chieu nhiet ke phong 30.0C)
  t += TEMP_OFFSET_C;
  h = constrain(h + HUM_OFFSET_PCT, 0.0f, 100.0f);

  dhtFailStreak = 0;

  // Bo loc TRUNG VI 5 mau lien tiep -> loai bo gai nhieu dot ngot nhung van bam sat bien thien that
  dhtTempHist[dhtHistIdx] = t;
  dhtHumHist[dhtHistIdx]  = h;
  dhtHistIdx = (dhtHistIdx + 1) % 5;
  if (dhtHistCount < 5) dhtHistCount++;

  float tMedBuf[5], hMedBuf[5];
  for (uint8_t i = 0; i < dhtHistCount; i++) {
    tMedBuf[i] = dhtTempHist[i];
    hMedBuf[i] = dhtHumHist[i];
  }
  for (uint8_t i = 0; i + 1 < dhtHistCount; i++) {
    for (uint8_t j = i + 1; j < dhtHistCount; j++) {
      if (tMedBuf[j] < tMedBuf[i]) { float tmp = tMedBuf[i]; tMedBuf[i] = tMedBuf[j]; tMedBuf[j] = tmp; }
      if (hMedBuf[j] < hMedBuf[i]) { float tmp = hMedBuf[i]; hMedBuf[i] = hMedBuf[j]; hMedBuf[j] = tmp; }
    }
  }
  float tMed = tMedBuf[dhtHistCount / 2];
  float hMed = hMedBuf[dhtHistCount / 2];

  if (!dhtOk) {
    smoothedTempC = tMed;
    smoothedHumPct = hMed;
    tempC = tMed;
    humPct = hMed;
    dhtOk = true;
  } else {
    // Lam muot EMA nhe (alpha=0.12) tren tin hieu trung vi
    smoothedTempC  = 0.88f * smoothedTempC  + 0.12f * tMed;
    smoothedHumPct = 0.88f * smoothedHumPct + 0.12f * hMed;
    // Deadband chong nhay so le: chi doi so hien thi khi lech >= 0.3C / >= 2% RH
    if (fabsf(smoothedTempC - tempC) >= 0.3f) tempC = smoothedTempC;
    if (fabsf(smoothedHumPct - humPct) >= 2.0f) humPct = roundf(smoothedHumPct);
  }

  // Vung tre (Hysteresis) canh bao qua nhiet
  if (tempC >= TEMP_ALARM_ON_C) overheatAlarm = true;
  else if (tempC <= TEMP_ALARM_OFF_C) overheatAlarm = false;
}

void updateLdr(unsigned long now) {
  if (now - lastLdrReadAt < LDR_READ_MS) return;
  lastLdrReadAt = now;

  // Lay 12 mau ADC gian cach 1ms (loai bo gai nhieu Wi-Fi & nhap nhay den 50Hz)
  // Khong tat den RGB khi doc de tranh nhap nhay thay bang mat thuong (da co hieu chuan 2 diem NVS)
  int samples[12];
  for (int i = 0; i < 12; i++) {
    samples[i] = analogRead(PIN_LDR_ADC);
    if (i < 11) delay(1);
  }
  // Sap xep -> bo 3 mau thap nhat & 3 mau cao nhat (trimmed mean 6 mau giua)
  for (int i = 0; i < 11; i++) {
    for (int j = i + 1; j < 12; j++) {
      if (samples[j] < samples[i]) { int tmp = samples[i]; samples[i] = samples[j]; samples[j] = tmp; }
    }
  }
  ldrLastSpread = samples[11] - samples[0];
  long sum = 0;
  for (int i = 3; i < 9; i++) sum += samples[i];
  int burstRaw = (int)(sum / 6);

  // Bo loc TRUNG VI (Median 5 lan do lien tiep) -> triet tieu gai nhay dot ngot 0 <-> 4095!
  ldrRawHist[ldrHistIdx] = burstRaw;
  ldrHistIdx = (ldrHistIdx + 1) % 5;
  if (ldrHistCount < 5) ldrHistCount++;
  int medBuf[5];
  for (uint8_t i = 0; i < ldrHistCount; i++) medBuf[i] = ldrRawHist[i];
  for (uint8_t i = 0; i + 1 < ldrHistCount; i++) {
    for (uint8_t j = i + 1; j < ldrHistCount; j++) {
      if (medBuf[j] < medBuf[i]) { int tmp = medBuf[i]; medBuf[i] = medBuf[j]; medBuf[j] = tmp; }
    }
  }
  ldrRaw = medBuf[ldrHistCount / 2];

  // Hieu chuan 2 diem luu NVS (ho tro ca chieu sang->raw giam lan raw tang)
  float rawPct = 0.0f;
  int span = (int)ldrBrightRaw - (int)ldrDarkRaw;
  if (abs(span) >= 50) {
    rawPct = ((float)(ldrRaw - (int)ldrDarkRaw) * 100.0f) / (float)span;
    rawPct = constrain(rawPct, 0.0f, 100.0f);
  } else {
    rawPct = (float)map(constrain(ldrRaw, 0, 4095), 0, 4095, 100, 0);
  }

  // Lam muot EMA + deadband >= 2% moi doi so hien thi
  if (!ldrInitialized) {
    smoothedLdrPct = rawPct;
    ldrInitialized = true;
  } else {
    smoothedLdrPct = 0.80f * smoothedLdrPct + 0.20f * rawPct;
  }
  int newPct = (int)roundf(smoothedLdrPct);
  if (abs(newPct - ldrPct) >= 2 || ldrPct == 0) ldrPct = newPct;

  // Vung tre (Hysteresis) muc sang (tinh chinh duoc tu Web App, luu NVS!)
  if (ldrPct <= ldrDarkPct) isDarkState = true;
  else if (ldrPct >= ldrBrightPct) isDarkState = false;
}

void updatePir(unsigned long now) {
  // Da loai bo cam bien PIR (GPIO 14 chuyen sang nut cong tac Den phong)
  (void)now;
  pirMotion = false;
  pirStuck = false;
  pirState = "disabled";
}

void factoryResetAndRestart() {
  Serial.println("[RESET] Dang xoa toan bo cau hinh NVS (Wi-Fi, MQTT, lich, LDR)...");
  prefs.begin("wifi-cfg", false);
  prefs.clear();
  prefs.end();
  prefs.begin("sched-cfg", false);
  prefs.clear();
  prefs.end();
  if (lcdOk && lcd) {
    lcd->clear();
    lcd->setCursor(0, 0);
    lcd->print("FACTORY RESET!");
    lcd->setCursor(0, 1);
    lcd->print("Dang khoi dong..");
  }
  for (int i = 0; i < 3; i++) {
    digitalWrite(PIN_LED_1, HIGH);
    digitalWrite(PIN_LED_2, HIGH);
    digitalWrite(PIN_LED_3, HIGH);
    setBuzzerPin(true);
    delay(90);
    digitalWrite(PIN_LED_1, LOW);
    digitalWrite(PIN_LED_2, LOW);
    digitalWrite(PIN_LED_3, LOW);
    setBuzzerPin(false);
    delay(90);
  }
  Serial.println("[RESET] Da reset ve mac dinh! Khoi dong lai...");
  delay(200);
  ESP.restart();
}

void updateButton(unsigned long now) {
  bool raw = digitalRead(PIN_BUTTON);
  if (raw != btnLastRaw) {
    btnLastRaw = raw;
    btnChangedAt = now;
  }

  unsigned long reqDebounce = (btnStableState == LOW && (now - btnHoldStartAt >= 500)) ? 60 : BTN_DEBOUNCE_MS;
  if ((now - btnChangedAt >= reqDebounce) && (raw != btnStableState)) {
    btnStableState = raw;
    if (btnStableState == LOW) {
      btnHoldStartAt = now;
      btnHoldTriggered = false;
      btnPortalWarned = false;
      btnResetWarned = false;
    } else {
      unsigned long holdMs = now - btnHoldStartAt;
      if (holdMs >= 7000) {
        factoryResetAndRestart();
        return;
      } else if (holdMs >= 3000) {
        btnClickCount = 0;
        if (portalActive) {
          Serial.println("[BTN] Dang o trong Setup Portal -> Thoat & khoi dong lai!");
          triggerShortBeep(120);
          delay(150);
          ESP.restart();
        } else {
          startSetupPortal();
        }
        return;
      } else if (!btnHoldTriggered) {
        // Nhan ngan -> phan hoi tuc thi (0ms cho!) cho 1-click, van ho tro 2-click / 3-click trong 250ms
        if (now - btnLastClickAt > 250) btnClickCount = 0;
        btnClickCount++;
        btnLastClickAt = now;

        if (btnClickCount == 1) {
          if (!isRoomUnlocked()) {
            denyLockedAction("BTN_MAIN_1X");
          } else {
            manualLed3 = !manualLed3;
            led3On = manualLed3;
            digitalWrite(PIN_LED_3, led3On ? HIGH : LOW);
            triggerShortBeep(45);
            Serial.printf("[BTN-1x] Den 3 (GPIO %d) -> %s\n", PIN_LED_3, led3On ? "BAT" : "TAT");
            if (mqttClient.connected()) publishTelemetry();
          }
        } else if (btnClickCount == 2) {
          // Hoan tac lan 1 neu vua dao Den 3, thuc hien 2-click (ARMED/Buzzer)
          if (isRoomUnlocked()) {
            manualLed3 = !manualLed3;
            led3On = manualLed3;
            digitalWrite(PIN_LED_3, led3On ? HIGH : LOW);
          }
          if (manualBuzzer || intrusionAlarm) {
            manualBuzzer = false;
            armed = false;
            triggerShortBeep(90);
            Serial.println("[BTN-2x] Da tat coi bao dong & tam tat ARMED!");
          } else {
            armed = !armed;
            triggerShortBeep(90);
            Serial.printf("[BTN-2x] Chuyen trang thai Chong trom: ARMED=%d\n", armed);
          }
          lcdScrollIdx = 0;
          if (mqttClient.connected()) publishTelemetry();
        } else if (btnClickCount >= 3) {
          btnClickCount = 0;
          showNetInfoUntil = now + 6000; // Hien IP remote tren LCD trong 6 giay
          lastLcdUpdateAt = 0;
          triggerShortBeep(120);
          if (WiFi.status() == WL_CONNECTED) {
            Serial.printf("[BTN-3x] WiFi='%s' | ESP-IP=%s | Web/MQTT=http://%s:8080 | RSSI=%ld dBm\n",
                          wifiSsid.c_str(), WiFi.localIP().toString().c_str(), mqttHost.c_str(), (long)WiFi.RSSI());
          } else {
            Serial.printf("[BTN-3x] WiFi CHUA KET NOI ('%s') | MQTT=%s | Giu 3s de mo SmartHome-Setup!\n",
                          wifiSsid.c_str(), mqttHost.c_str());
          }
        }
      }
    }
  }

  // Phan hoi bip & den khi dang nhan giu de nguoi dung biet dung moc 3s / 7s
  if (btnStableState == LOW) {
    unsigned long holdMs = now - btnHoldStartAt;
    if (holdMs >= 3000 && !btnPortalWarned) {
      btnPortalWarned = true;
      btnHoldTriggered = true;
      triggerShortBeep(90);
      if (lcdOk && lcd) {
        lcd->clear();
        lcd->setCursor(0, 0);
        lcd->print("THA: SETUP WIFI");
        lcd->setCursor(0, 1);
        lcd->print("GIU 7s: RESET!");
      }
      Serial.println("[BTN] Moc 3s: THA TAY de mo/thoat SmartHome-Setup | GIU THEM toi 7s de Factory Reset!");
    }
    if (holdMs >= 7000 && !btnResetWarned) {
      btnResetWarned = true;
      factoryResetAndRestart();
    }
  }

  // Nut 2: Cong tac Den phong RGB (GPIO 14) - KHONG CO THE -> KHONG LEN!
  bool rawL = digitalRead(PIN_BTN_LIGHT);
  if (rawL != btnLightLastRaw) { btnLightLastRaw = rawL; btnLightChangedAt = now; }
  if ((now - btnLightChangedAt >= BTN_DEBOUNCE_MS) && (rawL != btnLightStable)) {
    btnLightStable = rawL;
    if (btnLightStable == LOW) {
      if (!isRoomUnlocked()) {
        denyLockedAction("BTN_LIGHT");
      } else {
        currentMode = "manual";
        lightOn = !lightOn;
        digitalWrite(PIN_LED_1, lightOn ? HIGH : LOW);
        triggerShortBeep(45);
        Serial.printf("[BTN-LIGHT] Den 1 (GPIO %d) -> %s\n", PIN_LED_1, lightOn ? "BAT" : "TAT");
        if (mqttClient.connected()) publishTelemetry();
      }
    }
  }

  // Nut 3: Cong tac Quat/Tai Relay (GPIO 38) - KHONG CO THE -> KHONG LEN!
  bool rawR = digitalRead(PIN_BTN_RELAY);
  if (rawR != btnRelayLastRaw) { btnRelayLastRaw = rawR; btnRelayChangedAt = now; }
  if ((now - btnRelayChangedAt >= BTN_DEBOUNCE_MS) && (rawR != btnRelayStable)) {
    btnRelayStable = rawR;
    if (btnRelayStable == LOW) {
      if (!isRoomUnlocked()) {
        denyLockedAction("BTN_RELAY");
      } else {
        manualRelay = !manualRelay;
        relayOn = manualRelay;
        digitalWrite(PIN_LED_2, relayOn ? HIGH : LOW);
        triggerShortBeep(45);
        Serial.printf("[BTN-RELAY] Den 2 (GPIO %d) -> %s\n", PIN_LED_2, relayOn ? "BAT" : "TAT");
        if (mqttClient.connected()) publishTelemetry();
      }
    }
  }
}

void updateTimeSchedule() {
  bool hasTime = false;
  if (simHour >= 0) {
    curHour = simHour;
    curMin = 30;
    char buf[8];
    snprintf(buf, sizeof(buf), "%02d:%02d*", curHour, curMin);
    timeStr = buf;
    hasTime = true;
  } else {
    static unsigned long lastNtpCheckAt = 0;
    static bool lastHasTime = false;
    unsigned long now = millis();
    if (now - lastNtpCheckAt >= 1000) {
      lastNtpCheckAt = now;
      struct tm ti;
      if (getLocalTime(&ti, 0)) {
        ntpSynced = true;
        curHour = ti.tm_hour;
        curMin = ti.tm_min;
        char buf[8];
        snprintf(buf, sizeof(buf), "%02d:%02d", curHour, curMin);
        timeStr = buf;
        lastHasTime = true;
      } else {
        ntpSynced = false;
        timeStr = "--:--";
        lastHasTime = false;
      }
    }
    hasTime = lastHasTime;
  }

  if (!hasTime || !schedEnabled) {
    isNightSched = false;
    return;
  }

  int curT = curHour * 60 + curMin;
  int onT  = schedOnHour * 60 + schedOnMin;
  int offT = schedOffHour * 60 + schedOffMin;
  if (onT < offT) {
    isNightSched = (curT >= onT && curT < offT);
  } else if (onT > offT) {
    isNightSched = (curT >= onT || curT < offT);
  } else {
    isNightSched = false;
  }
}

void updateActuators(unsigned long now) {
  updateTimeSchedule();
  intrusionAlarm = armed && pirMotion;

  if (hotelMode && !cardPresent && roomState == "vacant") {
    // Phong trong (chua co the) -> tat sạch cả 3 bóng LED
    relayOn = false;
    lightOn = false;
    led3On = false;
    armed = false;
    autoReason = "PHONG_TRONG";
  } else if (currentMode == "auto") {
    bool autoTrigger = (isNightSched || isDarkState);
    if (isNightSched) {
      autoReason = "LICH_GIO";
    } else if (isDarkState) {
      autoReason = "LDR_TOI";
    } else {
      autoReason = "OFF";
    }
    lightOn = autoTrigger && autoLed1;
    relayOn = manualRelay || overheatAlarm || (autoTrigger && autoLed2);
    led3On  = manualLed3 || (autoTrigger && autoLed3);
  } else {
    autoReason = "MANUAL";
    relayOn = manualRelay || overheatAlarm;
    led3On = manualLed3;
  }

  // Dieu khien 3 bong LED don sac (GPIO 7, 6, 39)
  if (overheatAlarm || intrusionAlarm) {
    if (now - lastLedToggleAt >= 200) {
      lastLedToggleAt = now;
      statusLedState = !statusLedState;
    }
    digitalWrite(PIN_LED_1, statusLedState ? HIGH : LOW);
    digitalWrite(PIN_LED_2, statusLedState ? HIGH : LOW);
    digitalWrite(PIN_LED_3, statusLedState ? HIGH : LOW);
  } else {
    digitalWrite(PIN_LED_1, lightOn ? HIGH : LOW);
    digitalWrite(PIN_LED_2, relayOn ? HIGH : LOW);
    digitalWrite(PIN_LED_3, led3On ? HIGH : LOW);
  }

  // Dieu khien Active Buzzer (khong chan - millis())
  bool sensorError = (dhtFailStreak >= 3) || pirStuck;
  if (sensorError && (currentMode == "auto") && (now - lastErrBeepAt >= 5000)) {
    lastErrBeepAt = now;
    triggerShortBeep(180); // Bip bao loi cam bien moi 5s (gon nhe, khong keu lien tuc)
  }

  bool shortBeepActive = (now < beepOnceUntil);
  bool needAlarmBeep = overheatAlarm || intrusionAlarm || manualBuzzer;
  buzzerOn = needAlarmBeep || shortBeepActive;

  if (shortBeepActive || manualBuzzer) {
    setBuzzerPin(true);
  } else if (overheatAlarm || intrusionAlarm) {
    if (now - lastBeepToggleAt >= 250) {
      lastBeepToggleAt = now;
      beepState = !beepState;
    }
    setBuzzerPin(beepState);
  } else {
    setBuzzerPin(false);
  }

  // LED bao trang thai tren board ESP32-S3
  digitalWrite(PIN_LED_STATUS, (currentMode == "auto") ? (lightOn ? HIGH : LOW) : HIGH);
}

// ------------------ WIFI & MQTT ------------------
void publishTelemetry() {
  JsonDocument doc;
  doc["mode"]        = currentMode;
  doc["armed"]       = armed;
  doc["temp_c"]      = dhtOk ? (round(tempC * 10.0f) / 10.0f) : -99.0f;
  doc["hum_pct"]     = dhtOk ? (round(humPct * 10.0f) / 10.0f) : -1.0f;
  doc["dht_ok"]      = dhtOk;
  doc["ldr_raw"]     = ldrRaw;
  doc["ldr_pct"]     = ldrPct;
  doc["is_dark"]     = isDarkState;
  doc["pir_motion"]  = pirMotion;
  doc["pir_state"]   = pirState;
  doc["pir_stuck"]   = pirStuck;
  doc["light_on"]    = lightOn;
  doc["relay_on"]    = relayOn;
  doc["led3_on"]     = led3On;
  doc["hotel_mode"]  = hotelMode;
  doc["room_state"]  = roomState;
  doc["rfid_ok"]     = rfidOk;
  doc["rfid_learn"]  = rfidLearnMode;
  doc["card_present"] = cardPresent;
  doc["grace_s"]     = graceLeftS;
  doc["rfid_uid"]    = lastCardUid;
  doc["uid1"]        = savedUid1;
  doc["uid2"]        = savedUid2;
  doc["rfid_event"]  = rfidEvent;
  doc["r"]           = rgbR;
  doc["g"]           = rgbG;
  doc["b"]           = rgbB;
  doc["buzzer"]      = buzzerOn;
  doc["alarm_heat"]  = overheatAlarm;
  doc["alarm_pir"]   = intrusionAlarm;
  doc["time_str"]      = timeStr;
  doc["night_sched"]   = isNightSched;
  doc["auto_reason"]   = autoReason;
  doc["sched_enabled"] = schedEnabled;
  doc["on_h"]          = schedOnHour;
  doc["on_m"]          = schedOnMin;
  doc["off_h"]         = schedOffHour;
  doc["off_m"]         = schedOffMin;
  doc["ldr_dark"]      = ldrDarkPct;
  doc["ldr_bright"]    = ldrBrightPct;
  doc["ldr_dk_raw"]    = ldrDarkRaw;
  doc["ldr_br_raw"]    = ldrBrightRaw;
  doc["auto_need_pir"] = autoNeedPir;
  doc["auto_led1"]     = autoLed1;
  doc["auto_led2"]     = autoLed2;
  doc["auto_led3"]     = autoLed3;
  doc["rssi"]          = (WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : 0;
  doc["uptime_s"]      = millis() / 1000;

  char payload[960];
  size_t len = serializeJson(doc, payload, sizeof(payload));
  if (len >= sizeof(payload)) {
    Serial.printf("[MQTT] Payload truncated (%u >= %u)\n", (unsigned)len, (unsigned)sizeof(payload));
    return;
  }
  if (!mqttClient.publish(TOPIC_TELEMETRY, payload, len)) {
    Serial.printf("[MQTT] Publish FAIL (len=%u, buf=%u)\n", (unsigned)len, (unsigned)mqttClient.getBufferSize());
  }
}

void handleMqttMsg(char* topic, byte* payload, unsigned int length) {
  if (strcmp(topic, TOPIC_CMD) != 0) return;

  // Bao ve DoS / flood: chan goi qua lon & gioi han <= 10 lenh / giay
  if (length == 0 || length > 384) {
    Serial.printf("[SEC] Tu choi goi MQTT kich thuoc bat thuong (%uB)\n", length);
    return;
  }
  unsigned long now = millis();
  if (now - mqttCmdWindowAt >= 1000) {
    mqttCmdWindowAt = now;
    mqttCmdCount = 0;
  }
  mqttCmdCount++;
  if (mqttCmdCount > 10) {
    Serial.println("[SEC] Rate-limit MQTT: vuot 10 lenh/giay, bo qua lenh!");
    return;
  }

  JsonDocument doc;
  if (deserializeJson(doc, payload, length) != DeserializationError::Ok) {
    Serial.println("[SEC] Tu choi payload JSON loi dinh dang!");
    return;
  }

  if (doc["mode"].is<const char*>()) {
    String m = doc["mode"].as<const char*>();
    if (m == "auto" || m == "manual") currentMode = m;
  }
  if (doc["armed"].is<bool>()) armed = doc["armed"].as<bool>();
  if (doc["light_on"].is<bool>()) {
    if (!isRoomUnlocked()) {
      denyLockedAction("APP_LIGHT");
    } else {
      currentMode = "manual";
      lightOn = doc["light_on"].as<bool>();
    }
  }
  if (doc["relay_on"].is<bool>()) {
    if (!isRoomUnlocked()) {
      manualRelay = false;
      denyLockedAction("APP_LED2");
    } else {
      manualRelay = doc["relay_on"].as<bool>();
      relayOn = manualRelay;
    }
  }
  if (doc["led3_on"].is<bool>()) {
    if (!isRoomUnlocked()) {
      manualLed3 = false;
      denyLockedAction("APP_LED3");
    } else {
      manualLed3 = doc["led3_on"].as<bool>();
      led3On = manualLed3;
    }
  }
  if (doc["hotel_mode"].is<bool>()) {
    hotelMode = doc["hotel_mode"].as<bool>();
    if (!hotelMode) {
      roomState = "occupied";
      graceStartedAt = 0;
      graceLeftS = 0;
    } else if (!cardPresent) {
      roomState = "vacant";
      relayOn = false;
      lightOn = false;
      armed = true;
    }
    saveRfidPrefs();
    triggerShortBeep(80);
    Serial.printf("[HOTEL] Che do The tu: %s\n", hotelMode ? "BAT" : "TAT");
  }
  if (doc["rfid_learn"].is<bool>()) {
    rfidLearnMode = doc["rfid_learn"].as<bool>();
    Serial.printf("[RFID] Che do hoc the: %s\n", rfidLearnMode ? "BAT" : "TAT");
  }
  if (doc["rfid_clear"].is<bool>() && doc["rfid_clear"].as<bool>()) {
    savedUid1 = ""; savedUid2 = ""; saveRfidPrefs();
    Serial.println("[RFID] Da xoa danh sach the da luu!");
  }
  if (doc["rfid_add"].is<const char*>()) {
    String u = String(doc["rfid_add"].as<const char*>());
    u.trim(); u.toUpperCase();
    if (u.length() >= 4 && u.length() <= 16) {
      if (savedUid1 != u && savedUid2 != u) {
        if (!savedUid1.length()) savedUid1 = u;
        else savedUid2 = u;
        saveRfidPrefs();
      }
      lastCardUid = u;
      rfidEvent = "learned";
      lastEventSentAt = millis();
      triggerShortBeep(90);
      Serial.printf("[RFID-ADD] Da tao/cap quyen the %s (UID1=%s, UID2=%s)\n",
                    u.c_str(), savedUid1.c_str(), savedUid2.c_str());
    }
  }
  if (doc["rfid_remove"].is<const char*>()) {
    String u = String(doc["rfid_remove"].as<const char*>());
    u.trim(); u.toUpperCase();
    if (savedUid1 == u) savedUid1 = "";
    if (savedUid2 == u) savedUid2 = "";
    saveRfidPrefs();
    Serial.printf("[RFID-DEL] Da go quyen the %s (UID1=%s, UID2=%s)\n",
                  u.c_str(), savedUid1.c_str(), savedUid2.c_str());
  }
  if (doc["r"].is<int>()) rgbR = constrain(doc["r"].as<int>(), 0, 255);
  if (doc["g"].is<int>()) rgbG = constrain(doc["g"].as<int>(), 0, 255);
  if (doc["b"].is<int>()) rgbB = constrain(doc["b"].as<int>(), 0, 255);
  if (doc["buzzer"].is<bool>()) {
    bool bz = doc["buzzer"].as<bool>();
    manualBuzzer = bz;
    // Khi bam TAT COI luc dang bao dong PIR -> tat ca chong trom tam thoi de im ngay!
    if (!bz && intrusionAlarm) {
      armed = false;
    }
  }

  bool schedChanged = false;
  if (doc["sched_enabled"].is<bool>()) { schedEnabled = doc["sched_enabled"].as<bool>(); schedChanged = true; }
  if (doc["on_h"].is<int>())  { schedOnHour  = (uint8_t)constrain(doc["on_h"].as<int>(), 0, 23); schedChanged = true; }
  if (doc["on_m"].is<int>())  { schedOnMin   = (uint8_t)constrain(doc["on_m"].as<int>(), 0, 59); schedChanged = true; }
  if (doc["off_h"].is<int>()) { schedOffHour = (uint8_t)constrain(doc["off_h"].as<int>(), 0, 23); schedChanged = true; }
  if (doc["off_m"].is<int>())  { schedOffMin  = (uint8_t)constrain(doc["off_m"].as<int>(), 0, 59); schedChanged = true; }
  if (doc["ldr_dark"].is<int>()) { ldrDarkPct = (uint8_t)constrain(doc["ldr_dark"].as<int>(), 5, 90); schedChanged = true; }
  if (doc["ldr_bright"].is<int>()) { ldrBrightPct = (uint8_t)constrain(doc["ldr_bright"].as<int>(), 10, 98); schedChanged = true; }
  if (ldrBrightPct < ldrDarkPct + 5) ldrBrightPct = (uint8_t)min(98, ldrDarkPct + 5);
  if (doc["auto_need_pir"].is<bool>()) { autoNeedPir = doc["auto_need_pir"].as<bool>(); schedChanged = true; }
  if (doc["auto_led1"].is<bool>())     { autoLed1    = doc["auto_led1"].as<bool>();     schedChanged = true; }
  if (doc["auto_led2"].is<bool>())     { autoLed2    = doc["auto_led2"].as<bool>();     schedChanged = true; }
  if (doc["auto_led3"].is<bool>())     { autoLed3    = doc["auto_led3"].as<bool>();     schedChanged = true; }
  if (doc["ldr_cal"].is<const char*>()) {
    String cal = doc["ldr_cal"].as<const char*>();
    if (cal == "dark") {
      ldrDarkRaw = (uint16_t)constrain(ldrRaw, 0, 4095);
      ldrInitialized = false;
      schedChanged = true;
      Serial.printf("[LDR-CAL] MQTT luu moc TOI (0%%): raw=%u\n", ldrDarkRaw);
    } else if (cal == "bright") {
      ldrBrightRaw = (uint16_t)constrain(ldrRaw, 0, 4095);
      ldrInitialized = false;
      schedChanged = true;
      Serial.printf("[LDR-CAL] MQTT luu moc SANG (100%%): raw=%u\n", ldrBrightRaw);
    } else if (cal == "reset") {
      ldrDarkRaw = 4095;
      ldrBrightRaw = 0;
      ldrInitialized = false;
      schedChanged = true;
      Serial.println("[LDR-CAL] MQTT reset hieu chuan ve (4095 / 0)");
    }
  }
  if (doc["sim_hour"].is<int>()) { simHour = (int8_t)constrain(doc["sim_hour"].as<int>(), -1, 23); }
  if (schedChanged) {
    saveSchedulePrefs();
    triggerShortBeep(70);
    Serial.printf("[SCHED] Da luu NVS: en=%d | %02u:%02u->%02u:%02u | LDR<=%u%%/>=%u%% | needPIR=%d\n",
                  schedEnabled, schedOnHour, schedOnMin, schedOffHour, schedOffMin, ldrDarkPct, ldrBrightPct, autoNeedPir);
  }

  Serial.printf("[CMD] mode=%s | armed=%d | light=%d | RGB=(%u,%u,%u) | buz=%d\n",
                currentMode.c_str(), armed, lightOn, rgbR, rgbG, rgbB, manualBuzzer);
  // Cap nhat ngay co cau chap hanh TRUOC khi gui telemetry xac nhan -> Web App dong bo tuc thi!
  updateActuators(millis());
  publishTelemetry();
}

void updateWiFi(unsigned long now) {
  if (WiFi.status() == WL_CONNECTED) {
    if (!wasWifiConnected) {
      wasWifiConnected = true;
      configTime(NTP_GMT_OFFSET_SEC, 0, "pool.ntp.org", "time.nist.gov");
      Serial.printf("[WiFi] Ket noi '%s' | IP: %s | RSSI: %ld dBm | Dang dong bo NTP GMT+7...\n",
                    wifiSsid.c_str(), WiFi.localIP().toString().c_str(), (long)WiFi.RSSI());
    }
    return;
  }
  wasWifiConnected = false;
  if (now - lastWiFiAttempt >= WIFI_RETRY_MS) {
    lastWiFiAttempt = now;
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
    Serial.printf("[WiFi] Dang ket noi '%s'... (go 'wifi' de doi mang)\n", wifiSsid.c_str());
  }
}

void updateMqtt(unsigned long now) {
  if (WiFi.status() != WL_CONNECTED || mqttClient.connected()) return;
  if (now - lastMqttAttempt >= MQTT_RETRY_MS) {
    lastMqttAttempt = now;
    String cid = "smarthome-s3-" + String((uint32_t)ESP.getEfuseMac(), HEX);
#ifdef MQTT_USER
    bool ok = mqttClient.connect(cid.c_str(), MQTT_USER, MQTT_PASS);
#else
    bool ok = mqttClient.connect(cid.c_str());
#endif
    if (ok) {
      mqttClient.subscribe(TOPIC_CMD);
      Serial.printf("[MQTT] Connected (%s), sub: %s\n", cid.c_str(), TOPIC_CMD);
      publishTelemetry();
    } else {
      Serial.printf("[MQTT] Connect failed (rc=%d)\n", mqttClient.state());
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(800);

  pinMode(PIN_LED_STATUS, OUTPUT);
  pinMode(PIN_LED_1, OUTPUT);
  pinMode(PIN_LED_2, OUTPUT);
  pinMode(PIN_LED_3, OUTPUT);
  digitalWrite(PIN_LED_1, LOW);
  digitalWrite(PIN_LED_2, LOW);
  digitalWrite(PIN_LED_3, LOW);
  pinMode(PIN_BUZZER, OUTPUT);
  setBuzzerPin(false);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  pinMode(PIN_BTN_LIGHT, INPUT_PULLUP);
  pinMode(PIN_BTN_RELAY, INPUT_PULLUP);
  pinMode(PIN_LDR_ADC, INPUT);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_LDR_ADC, ADC_11db);

  ledcAttach(PIN_RGB_R, 5000, 8);
  ledcAttach(PIN_RGB_G, 5000, 8);
  ledcAttach(PIN_RGB_B, 5000, 8);

  // Bip nhanh 3 lan + nhay ca 3 den (GPIO 7, 6, 39) de test bong ngay khi khoi dong!
  for (int i = 0; i < 3; i++) {
    digitalWrite(PIN_LED_1, HIGH); digitalWrite(PIN_LED_2, HIGH); digitalWrite(PIN_LED_3, HIGH);
    setBuzzerPin(true);
    delay(70);
    digitalWrite(PIN_LED_1, LOW); digitalWrite(PIN_LED_2, LOW); digitalWrite(PIN_LED_3, LOW);
    setBuzzerPin(false);
    delay(70);
  }

  dht.begin();
  initLcd();
  loadSchedulePrefs();
  loadRfidPrefs();
  initRfid();

  prefs.begin("wifi-cfg", true);
  String s = prefs.getString("ssid", "");
  String p = prefs.getString("pass", "");
  String m = prefs.getString("mqtt", "");
  prefs.end();
  if (s.length()) { wifiSsid = s; wifiPass = p; }
  if (m.length()) { mqttHost = m; }

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
  lastWiFiAttempt = millis();

  mqttClient.setServer(mqttHost.c_str(), MQTT_PORT);
  mqttClient.setBufferSize(1024); // Du cho JSON telemetry + Hotel Keycard RFID + hieu chuan LDR + auto_led1/2/3
  mqttClient.setSocketTimeout(1);
  mqttClient.setCallback(handleMqttMsg);

  Serial.printf("[BOOT] Smart Home san sang! MQTT=%s:%d | Lenh: 'wifi', 'scanmqtt', 'mqtt <IP>', 'info', 'beep'\n",
                mqttHost.c_str(), MQTT_PORT);
}

void loop() {
  unsigned long now = millis();
  handleSerial();
  updateButton(now);

  if (portalActive) {
    dnsServer.processNextRequest();
    portalServer.handleClient();
    // Chop xanh duong bao hieu dang o che do cai dat Wi-Fi
    if (now - lastLedToggleAt >= 300) {
      lastLedToggleAt = now;
      statusLedState = !statusLedState;
      applyRgb(statusLedState, 0, 120, 255);
    }
    if (portalRestartAt > 0 && now >= portalRestartAt) {
      ESP.restart();
    }
    return;
  }

  updateWiFi(now);
  updateMqtt(now);
  mqttClient.loop();

  updateDht(now);
  updateLdr(now);
  updatePir(now);
  updateRfid(now);
  updateActuators(now);
  updateLcd(now);

  if (now - lastTelemetryAt >= TELEMETRY_MS) {
    lastTelemetryAt = now;
    Serial.printf("[SMARTHOME] %s | T=%.1fC H=%.0f%% (ok=%d) | LDR=%d%% raw=%d (%s) | PIR=%s | Light=%d | Buz=%d\n",
                  currentMode.c_str(), tempC, humPct, dhtOk, ldrPct, ldrRaw,
                  isDarkState ? "TOI" : "SANG", pirState.c_str(), lightOn, buzzerOn);
    if (mqttClient.connected()) publishTelemetry();
  }
}
