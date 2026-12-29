#pragma once

#include <Arduino.h>

// YD-ESP32-S3-N16R8 (16MB Flash, 8MB Octal PSRAM)
// Tranh GPIO 35, 36, 37 (Octal PSRAM), strapping (0, 3, 45, 46), USB CDC (19, 20)
// Khop 100% voi web_dashboard/wiring_breadboard.html

// Cam bien
constexpr int PIN_LDR_ADC     = 1;   // LDR 5528 + 10kOhm divider (ADC1_CH0 - an toan voi Wi-Fi)
constexpr int PIN_DHT11       = 4;   // DHT11 nhiet do & do am

// 3 Nut nhan tai cho (INPUT_PULLUP + chong doi debounce 50ms)
constexpr int PIN_BUTTON      = 5;   // Nut chinh (1x mau, 2x tat coi, 3x IP, 3s Portal, 7s Reset)
constexpr int PIN_BTN_LIGHT   = 14;  // Cong tac Den phong RGB (can dat the RFID de bat!)
constexpr int PIN_BTN_RELAY   = 38;  // Cong tac Quat/Tai Relay (can dat the RFID de bat!)

// Co cau chap hanh (3 bong LED don sac + tro 220Ohm)
constexpr int PIN_LED_1       = 7;   // Den 1: Den phong chinh (Nut GPIO 14 / AUTO / Web)
constexpr int PIN_LED_2       = 6;   // Den 2: Den phu / ban (Nut GPIO 38 / Web)
constexpr int PIN_LED_3       = 39;  // Den 3: Den hanh lang / ngu (Nut GPIO 5 / Web)
constexpr int PIN_LED_ROOM    = PIN_LED_1;
constexpr int PIN_RGB_R       = 15;  // RGB LED kenh Do (du phong)
constexpr int PIN_RGB_G       = 16;  // RGB LED kenh Xanh la (PWM)
constexpr int PIN_RGB_B       = 17;  // RGB LED kenh Xanh duong (PWM)
constexpr int PIN_BUZZER      = 18;  // Active Buzzer
constexpr int PIN_LED_STATUS  = 2;   // LED bao trang thai tren board

// Dau doc the tu RC522 (Hotel Keycard - CHI CAP 3.3V, TUYET DOI KHONG CAP 5V!)
constexpr int PIN_RFID_SS     = 10;  // SDA (SS)
constexpr int PIN_RFID_MOSI   = 11;
constexpr int PIN_RFID_SCK    = 12;
constexpr int PIN_RFID_MISO   = 13;
constexpr int PIN_RFID_RST    = 21;
constexpr unsigned long HOTEL_GRACE_MS = 10000; // Dem nguoc 10s sau khi rut the moi ngat dien

// Man hinh LCD 1602 I2C (tu do dia chi 0x27 / 0x3F)
constexpr int PIN_I2C_SDA     = 8;
constexpr int PIN_I2C_SCL     = 9;

// Hieu chuan sai so cam bien DHT11 (sai so nsx +/-2C; do thuc te phong 30.0C vs doc 31.7C)
constexpr float TEMP_OFFSET_C      = -1.7f;
constexpr float HUM_OFFSET_PCT     = 0.0f;

// Lich tu dong bat den theo gio thuc te Viet Nam (GMT+7) - Rubric 5.1.3 (nguong/lich)
constexpr long  NTP_GMT_OFFSET_SEC = 7 * 3600;
constexpr int   SCHEDULE_ON_HOUR   = 18;  // 18:00 tu dong bat den (neu o che do AUTO)
constexpr int   SCHEDULE_OFF_HOUR  = 6;   // 06:00 het khung gio toi

// Nguong dieu khien tu dong co VUNG TRE (Hysteresis) - Rubric 5.1.3
constexpr float TEMP_ALARM_ON_C    = 35.0f;  // Bat canh bao qua nhiet khi >= 35.0C
constexpr float TEMP_ALARM_OFF_C   = 33.0f;  // Tat canh bao khi <= 33.0C (vung tre 2.0C)
constexpr int   LDR_DARK_ON_PCT    = 35;     // Bat den RGB khi troi toi (< 35%)
constexpr int   LDR_BRIGHT_OFF_PCT = 50;     // Tat den RGB khi troi sang (> 50%, vung tre 15%)
constexpr unsigned long LIGHT_HOLD_MS = 8000; // Giu den sang 8s sau lan PIR cuoi

// Bo loc chong nhieu PIR & chong doi nut nhan
constexpr unsigned long BTN_DEBOUNCE_MS   = 15;  // 15ms phan hoi tuc thi van chong doi tot
constexpr unsigned long PIR_WARMUP_MS     = 10000;
constexpr unsigned long PIR_CONFIRM_MS    = 600;
constexpr unsigned long PIR_RELEASE_MS    = 1200;
constexpr unsigned long PIR_STUCK_MAX_MS  = 30000;

// Hang so thoi gian non-blocking (millis)
constexpr unsigned long WIFI_RETRY_MS     = 10000;
constexpr unsigned long MQTT_RETRY_MS     = 3000;
constexpr unsigned long DHT_READ_MS       = 2500; // 2.5s giam tu nong DHT11 & giam loi doc khi Wi-Fi ban
constexpr unsigned long LDR_READ_MS       = 200;
constexpr unsigned long PIR_READ_MS       = 100;
constexpr unsigned long LCD_UPDATE_MS     = 400;
constexpr unsigned long TELEMETRY_MS      = 1500;

// MQTT Topics (Smart Home)
constexpr const char* TOPIC_CMD       = "nhom_iot/smarthome/cmd";
constexpr const char* TOPIC_TELEMETRY = "nhom_iot/smarthome/telemetry";
