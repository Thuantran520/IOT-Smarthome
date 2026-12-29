# Tổng hợp sơ đồ UML / Mermaid dán trực tiếp vào draw.io — SmartHotel IoT (Nhóm 4T - 076275)

## Cách dán vào draw.io
1. Mở [https://app.diagrams.net](https://app.diagrams.net) (hoặc app draw.io).
2. Chọn menu **Arrange → Insert → Advanced → Mermaid...**
3. Copy **nội dung bên trong** từng khung ```` ```mermaid ```` dưới đây, dán vào hộp thoại rồi nhấn **Insert**.
4. Chỉnh lại vị trí/màu sắc theo ý muốn → **File → Export as → PNG (300% Zoom)** rồi chèn vào Word.

---

## 1. Hình 2.1 - Lưu đồ quy trình vận hành hệ thống SmartHotel IoT

```mermaid
flowchart TD
    A(["Khởi động ESP32-S3: NVS, RC522, LCD, Wi-Fi, NTP"]) --> B["Đọc cảm biến non-blocking: RC522 100ms, LDR 200ms, DHT11 2s"]
    B --> C{"Đặt thẻ RFID hợp lệ?"}
    C -- "Không (Phòng trống)" --> C1["Khóa 3 đèn & nút bấm; hết 10s đếm ngược ngắt điện"]
    C -- "Thẻ lạ" --> C2["Báo DENIED lên LCD, còi bíp, Web & Telegram"]
    C -- "Có (Đã mở khóa)" --> D{"Chế độ hoạt động?"}
    D -- "AUTO" --> F["Lịch NTP 18:00-06:00 hoặc LDR tối: bật các đèn đã chọn (Đèn 1/2/3)"]
    D -- "MANUAL" --> G["3 Nút nhấn GPIO 5/14/38 (15ms) hoặc lệnh MQTT từ Web/Telegram"]
    F --> H["Cập nhật 3 LED (7/6/39), Buzzer 18, LCD 1602 & Publish MQTT"]
    G --> H
    C1 --> H
    C2 --> H
    H --> B
```

---

## 2. Hình 2.2 - Kiến trúc tổng thể 3 tầng (SmartHotel IoT)

```mermaid
flowchart LR
    subgraph EDGE["TẦNG THIẾT BỊ (EDGE)"]
        ESP["YD-ESP32-S3-N16R8\nNon-blocking millis, NVS, NTP"]
        SEN["Cảm biến & Định danh\nRC522 SPI | DHT11 GPIO4 | LDR GPIO1"]
        ACT["Chấp hành & Tương tác\n3 LED (7/6/39) | 3 Nút (5/14/38) | Buzzer 18 | LCD 8-9"]
        SEN --> ESP
        ESP --> ACT
    end

    subgraph NET["TẦNG MẠNG / BROKER"]
        MQ["Eclipse Mosquitto\nMQTT Broker (TCP :1883)"]
        NTP["NTP Server\npool.ntp.org (GMT+7)"]
    end

    subgraph APP["TẦNG ỨNG DỤNG"]
        SRV["Python server.py\nHTTP + SSE (:8080) + Excel (.xlsx)"]
        DB[("SQLite smarthome.db\ntelemetry, rfid_logs, rfid_cards, security_events")]
        WEB["Web Dashboard (Projector Light UI)\nPC & Điện thoại (LAN)"]
        TG["Telegram Bot API\nHTML Alert & Commands"]
        SRV --> DB
        SRV --> WEB
        SRV --> TG
    end

    ESP -- "telemetry (JSON 960B)" --> MQ
    MQ -- "cmd (JSON)" --> ESP
    NTP -. "Đồng bộ giờ" .-> ESP
    MQ <--> SRV
```

---

## 3. Hình 2.3 - Mô hình miền (Domain Model)

```mermaid
flowchart TB
    PE["Thực thể vật lý\nPhòng khách sạn (nhiệt, ẩm, sáng, thẻ từ phòng)"]
    VE["Thực thể ảo\nHotelRoomState & AutoLightRule"]
    USR["Người dùng\nQuản lý/Lễ tân (Web, Excel) | Khách (Thẻ RFID, 3 Nút nhấn)"]
    IO["Cảm biến & Chấp hành\nRC522 RFID, DHT11, LDR 5528, 3 LED, Buzzer, LCD"]
    DEV["Thiết bị (Device)\nYD-ESP32-S3-N16R8 (Wi-Fi / Captive Portal)"]
    SVC["Dịch vụ (Service)\nMQTT, HTTP/SSE, SQLite, Excel .xlsx, Telegram"]
    RES[("Tài nguyên (Resource)\nFlash NVS & SQLite smarthome.db")]

    PE -- "được mô tả bởi" --> VE
    USR -- "tương tác" --> VE
    PE --- IO
    IO -- "gắn với" --> DEV
    DEV -- "cập nhật" --> VE
    DEV -- "cung cấp" --> SVC
    SVC -- "phục vụ" --> USR
    DEV -- "lưu cấu hình" --> RES
    SVC -- "lưu lịch sử & mã phòng" --> RES
```

---

## 4. Hình 2.4 - Mô hình thông tin (Information Model - Class Diagram)

```mermaid
classDiagram
    class HotelRoomState {
        +float temp_c
        +float hum_pct
        +bool dht_ok
        +int ldr_raw
        +int ldr_pct
        +bool is_dark
        +bool hotel_mode
        +bool card_present
        +string room_state
        +string rfid_uid
        +string uid1, uid2
        +bool light_on
        +bool relay_on
        +bool led3_on
        +string mode
        +bool alarm_heat
        +int rssi
    }

    class AutoLightRule {
        +bool sched_enabled
        +uint8 on_h, on_m
        +uint8 off_h, off_m
        +uint8 ldr_dark
        +uint8 ldr_bright
        +bool auto_led1
        +bool auto_led2
        +bool auto_led3
    }

    class RfidCardMap {
        +string uid PK
        +string room_code
        +string card_name
        +string updated_at
    }

    class RfidLogRecord {
        +int id PK
        +string date_str
        +string time_str
        +string event_type
        +string uid
        +string room_code
        +string card_name
        +int duration_s
        +float temp_c
        +int ldr_pct
    }

    HotelRoomState --> AutoLightRule : áp dụng ngưỡng & chọn 3 LED
    RfidCardMap --> RfidLogRecord : gán mã phòng & tên thẻ
```

---

## 5. Hình 3.3 - Lưu đồ vòng lặp chính Firmware (`src/main.cpp`)

```mermaid
flowchart TD
    S(["setup(): Serial, 3 LED, 3 BTN, RC522, LCD, NVS, Wi-Fi, MQTT 1024B"]) --> L1["handleSerial() & updateButton(now) - 15ms/60ms"]
    L1 --> P{"portalActive?"}
    P -- "Đúng" --> P1["dnsServer.processNextRequest()\nportalServer.handleClient() - 192.168.4.1"]
    P1 --> L1
    P -- "Sai" --> N1["updateWiFi(now), updateMqtt(now), mqttClient.loop()"]
    N1 --> S1["updateDht(2s), updateLdr(200ms), updateRfid(100ms)"]
    S1 --> A1["updateActuators(now) & updateLcd(400ms)"]
    A1 --> T{"Đủ 1.5 giây?"}
    T -- "Đúng" --> PUB["publishTelemetry() (JSON) & in Serial"]
    T -- "Sai" --> L1
    PUB --> L1
```

---

## 6. Sơ đồ tuần tự Check-in RFID, Điều khiển & Xuất Excel

```mermaid
sequenceDiagram
    actor G as Khách / Quản lý
    participant E as ESP32-S3 (RC522 + 3 LED)
    participant M as Mosquitto (:1883)
    participant S as Python server.py
    participant W as Web Projector UI

    G->>E: Đặt thẻ RFID (1B066063) lên RC522
    E->>E: Mở khóa phòng & kiểm tra AUTO/MANUAL
    E->>M: Publish telemetry (rfid_event="checkin", uid)
    M->>S: Nhận telemetry
    S->>S: Tra cứu mã phòng (rfid_cards) & lưu rfid_logs
    S-->>W: SSE (0.08s) cập nhật bảng lịch sử
    G->>W: Bấm Xuất Excel (.xlsx)
    W->>S: GET /api/rfid-export.xlsx
    S-->>W: Trả về file .xlsx (2 Sheet: Chi tiết + Thống kê)
```

---

## 7. Dữ liệu thật để vẽ Hình 4.1 trong Excel / Google Sheets

### Bảng A - Biến thiên DHT11 trên `COM4`

| Thời điểm | Nhiệt độ (°C) | Độ ẩm DHT11 (%) | Độ ẩm phòng thực tế (%) |
|---|---:|---:|---:|
| 23:05 | 30.7 | 69 | 49 |
| 23:14 | 28.8 | 60 | 49 |
| 23:17 | 30.9 | 28 | 49 |

### Bảng B - Giá trị ADC cảm biến ánh sáng LDR 5528 (thang 4095)

| Chỉ số | Giá trị |
|---|---:|
| Độ trải mẫu spread (sau lọc) | 42 |
| raw khi chiếu sáng | 1076 |
| raw khi che tối | 4089 |
