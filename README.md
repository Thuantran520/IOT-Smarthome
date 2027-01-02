# SmartHotel IoT — Quản lý & Tự động hóa Phòng Khách sạn bằng Thẻ từ RFID (ESP32-S3 • 076275)

Hệ thống **Quản lý & Điều khiển Phòng Khách sạn Thông minh (SmartHotel IoT)** chạy trên **YD-ESP32-S3-N16R8** với khóa phòng thẻ từ **RC522 RFID**, cảm biến môi trường (`DHT11`, `LDR 5528`), 3 đèn LED độc lập (`GPIO 7/6/39`), điều khiển đa chế độ (`AUTO` chọn 3 đèn theo ngưỡng sáng/lịch **NTP GMT+7** / `MANUAL`), gán **Mã phòng & Tên thẻ**, lịch sử ra/vào **SQLite + xuất Excel (`.xlsx`)**, và cảnh báo **Telegram Bot**.

## 1. Phần cứng & Sơ đồ chân (`YD-ESP32-S3-N16R8`)

Mở trực tiếp [web_dashboard/wiring_breadboard.html](web_dashboard/wiring_breadboard.html) bằng trình duyệt để xem sơ đồ cắm dây breadboard tương tác.

| Linh kiện | Số lượng | Chân nối | GPIO / Nguồn ESP32-S3 |
|---|---:|---|---|
| **YD-ESP32-S3-N16R8** *(Vi điều khiển)* | `1` | Board trung tâm | Cấp nguồn USB / `3V3`, `GND` |
| **RC522 RFID** *(thẻ từ khách sạn)* | `1` | `SDA/SCK/MOSI/MISO/RST` | `GPIO 10 / 12 / 11 / 13 / 21` (`3V3`, `GND`) |
| **DHT11** *(nhiệt độ, độ ẩm)* | `1` | `DATA` | `GPIO 4` (`3V3`, `GND`) |
| **LDR 5528** *(quang trở + 1 điện trở phân áp)* | `1` | `node` | `GPIO 1` (`ADC1_CH0`) |
| **Đèn LED đơn sắc** *(+ 3 điện trở `220Ω`)* | `3` | `Đèn 1 / Đèn 2 / Đèn 3` | `GPIO 7 / 6 / 39` (`GND`) |
| **Active Buzzer** *(còi báo)* | `1` | `+` | `GPIO 18` |
| **Nút nhấn tại chỗ** *(debounce `15ms`)* | `3` | `Chính / Đèn 1 / Đèn 2` | `GPIO 5 / 14 / 38` (`INPUT_PULLUP`, `GND`) |
| **LCD 1602 I2C** *(màn hình)* | `1` | `SDA / SCL` | `GPIO 8 / 9` *(nguồn `5V` ngoài chung `GND`)* |

> **Lưu ý:** Board `YD-ESP32-S3-N16R8` tránh các chân `35–37` (Octal PSRAM), `19–20` (USB CDC) và `0/3/45/46` (strapping).

## 2. Cấu trúc thư mục

```text
├── include/
│   ├── config.h              # Cấu hình chân GPIO, ngưỡng hysteresis, lịch & MQTT topics
│   └── secrets.h.example     # Mẫu cấu hình Wi-Fi / MQTT (sao chép thành secrets.h)
├── src/
│   └── main.cpp              # Firmware ESP32-S3 non-blocking (millis, NTP, NVS, LCD, MQTT)
├── web_dashboard/
│   ├── server.py             # Server HTTP + SSE + SQLite + Telegram + MQTT
│   ├── index.html            # Giao diện Web App Smart Home & biểu đồ lịch sử
│   ├── wiring_breadboard.html# Sơ đồ cắm dây breadboard tương tác
│   └── telegram_config.example.json
├── platformio.ini            # Cấu hình PlatformIO (qio_opi, 16MB Flash, 8MB OPI PSRAM)
└── WIRING_GUIDE.md
```

## 3. Hướng dẫn clone về laptop & chạy tiếp

### Bước 1: Tạo file cấu hình bí mật (không commit lên Git)
```powershell
Copy-Item include\secrets.h.example include\secrets.h
Copy-Item web_dashboard\telegram_config.example.json web_dashboard\telegram_config.json
```
Mở `include/secrets.h` và điền:
- `WIFI_SSID`, `WIFI_PASS` (Wi-Fi **2.4GHz**)
- `MQTT_HOST` (IP laptop đang chạy Mosquitto broker)

### Bước 2: Biên dịch & nạp firmware bằng PlatformIO
```powershell
pio run -t upload -t monitor
```
*(Lệnh Serial hỗ trợ: `setup`/`ap` bật Wi-Fi Captive Portal `SmartHome-Setup`, `wifi` đổi mạng Wi-Fi, `mqtt <IP>` đổi IP broker, `scanmqtt` quét broker cổng `1883`, `info` xem trạng thái, `beep` test còi, `sim18` giả lập 18:30, `simoff` về giờ thật NTP, `auto` / `arm` / `disarm`.)*

### Cấu hình Wi-Fi & MQTT nhanh trên điện thoại (`SmartHome-Setup`)
Không cần nạp lại code khi đổi mạng (VD: mang lên trường):
1. **Nhấn giữ nút `GPIO 5` trong 3 giây** (hoặc gõ `setup` trên Serial Monitor) — còi báo 1 tiếng bíp và LCD hiện `THA: SETUP WIFI`.
2. Dùng điện thoại kết nối Wi-Fi **`SmartHome-Setup`** (không mật khẩu).
3. Trình duyệt tự mở trang cấu hình `http://192.168.4.1` → chọn Wi-Fi **2.4GHz**, nhập mật khẩu & **IP laptop (MQTT Broker)** → bấm **Lưu & Khởi động lại**.

### Bước 3: Chạy Mosquitto MQTT & Web Dashboard
Đảm bảo **Mosquitto** đang chạy trên cổng `1883`, cài thư viện `paho-mqtt` nếu laptop chưa có:
```powershell
pip install paho-mqtt
python web_dashboard/server.py
```
Mở trình duyệt: **http://localhost:8080**

*(Nếu chạy Mosquitto trên máy khác, đặt biến môi trường `MQTT_BROKER` trước khi chạy `server.py`.)*

## 4. Tính năng chính (SmartHotel IoT)
- **Non-blocking `millis()`**, tự kết nối lại Wi-Fi & MQTT, phát hiện và báo lỗi cảm biến (`DHT11`, thẻ lạ `RC522`).
- **Khóa phòng Khách sạn RFID (`RC522`)**: Chưa đặt thẻ hợp lệ → khóa toàn bộ 3 đèn & 3 nút bấm; rút thẻ → đếm ngược `10 giây` rồi tự ngắt điện.
- **2 chế độ `AUTO` / `MANUAL`:**
  - `AUTO`: lịch bật/tắt theo **NTP (GMT+7)** + ngưỡng ánh sáng **hysteresis** + tùy chọn từng đèn (`Đèn 1 / Đèn 2 / Đèn 3`) lưu bền vững trong **Flash NVS**.
  - `MANUAL`: **3 nút nhấn tại chỗ (`debounce 15ms`)** điều khiển độc lập 3 LED (`GPIO 7, 6, 39`) và đồng bộ 2 chiều qua Web App.
- **Cơ sở dữ liệu SQLite & Xuất Excel (`.xlsx`)**: Lưu lịch sử cảm biến (`telemetry`), ánh xạ thẻ sang **Mã phòng & Tên thẻ (`rfid_cards`)**, lịch sử **Check-in / Check-out (`rfid_logs`)** và xuất báo cáo Excel 2 sheet.
- **Cảnh báo Telegram Bot** (HTML + lệnh `/status`, `/lighton`...) và **Captive Portal `SmartHome-Setup` (`192.168.4.1`)** (xem thêm `LAPTOP_DEMO_GUIDE.md`).
- **Bảo mật:** toàn bộ thông tin nhạy cảm (`secrets.h`, `telegram_config.json`, `smarthome.db`) được chặn bởi `.gitignore`.

## 5. Tài liệu & Giấy phép thư viện
- `PubSubClient` (MIT), `ArduinoJson` (MIT), `DHT sensor library` (MIT), `Adafruit Unified Sensor` (Apache-2.0), `LiquidCrystal_I2C` (MIT), `MFRC522` (Unlicense), `paho-mqtt` (EPL/EDL).

## 6. Nhóm thực hiện
- **Nhóm 4T** — Lớp `23BITV01` | Học phần `076275` (NTTU – NIIE)
- Thành viên GitHub: `@Thuantran520`, `@PhamVanThu0602`, `@thanhtai1811`, `@nchamcutii`
