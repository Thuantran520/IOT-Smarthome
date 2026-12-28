# Tổng hợp sơ đồ UML / Mermaid dán trực tiếp vào draw.io (Nhóm 4T - 076275)

## Cách dán vào draw.io
1. Mở [https://app.diagrams.net](https://app.diagrams.net) (hoặc app draw.io).
2. Chọn menu **Arrange → Insert → Advanced → Mermaid...**
3. Copy **nội dung bên trong** từng khung ```` ```mermaid ```` dưới đây, dán vào hộp thoại rồi nhấn **Insert**.
4. Chỉnh lại vị trí/màu sắc theo ý muốn → **File → Export as → PNG (300% Zoom)** rồi chèn vào Word.

---

## 1. Hình 2.1 - Lưu đồ quy trình vận hành hệ thống

```mermaid
flowchart TD
    A(["Khởi động ESP32-S3: NVS, LCD, Wi-Fi, NTP"]) --> B["Đọc cảm biến non-blocking: DHT11 2.5s, LDR 250ms, PIR 20ms"]
    B --> C{"Lỗi cảm biến? (DHT lỗi 3 lần hoặc PIR kẹt 30s)"}
    C -- "Có" --> E["Báo lỗi lên LCD, Web và Telegram (cooldown 60s)"]
    E --> D
    C -- "Không" --> D{"Chế độ hoạt động?"}
    D -- "AUTO" --> F["Lịch NTP 18:00-06:00 hoặc LDR tối kết hợp PIR; Quá nhiệt 35C/33C"]
    D -- "MANUAL" --> G["Nút GPIO 5 (1x/2x/3x/3s/7s) hoặc lệnh MQTT từ Web/Telegram"]
    F --> H["Cập nhật RGB PWM, Buzzer, LCD 1602 và Publish MQTT"]
    G --> H
    H --> B
```

---

## 2. Hình 2.2 - Kiến trúc tổng thể 3 tầng

```mermaid
flowchart LR
    subgraph EDGE["TẦNG THIẾT BỊ (EDGE)"]
        ESP["YD-ESP32-S3-N16R8\nNon-blocking millis, NVS, NTP"]
        SEN["Cảm biến\nDHT11 GPIO4 | LDR GPIO1 | PIR GPIO14"]
        ACT["Chấp hành & Hiển thị\nRGB 15-17 | Buzzer 18 | BTN 5 | LCD 8-9"]
        SEN --> ESP
        ESP --> ACT
    end

    subgraph NET["TẦNG MẠNG / BROKER"]
        MQ["Eclipse Mosquitto v2.1.4\nMQTT Broker (TCP :1883)"]
        NTP["NTP Server\npool.ntp.org (GMT+7)"]
    end

    subgraph APP["TẦNG ỨNG DỤNG"]
        SRV["Python server.py\nHTTP + SSE (:8080)"]
        DB[("SQLite\nsmarthome.db")]
        WEB["Web Dashboard PWA\nPC & Điện thoại (LAN)"]
        TG["Telegram Bot API\nHTML Alert & Commands"]
        SRV --> DB
        SRV --> WEB
        SRV --> TG
    end

    ESP -- "telemetry (JSON)" --> MQ
    MQ -- "cmd (JSON)" --> ESP
    NTP -. "Đồng bộ giờ" .-> ESP
    MQ <--> SRV
```

---

## 3. Hình 2.3 - Mô hình miền (Domain Model)

```mermaid
flowchart TB
    PE["Thực thể vật lý\nKhông gian phòng (nhiệt, ẩm, sáng, người)"]
    VE["Thực thể ảo\nRoomState & AutoRule"]
    USR["Người dùng\nWeb PWA | Telegram | Nút GPIO 5"]
    IO["Cảm biến & Chấp hành\nDHT11, LDR 5528, PIR, RGB, Buzzer, LCD"]
    DEV["Thiết bị (Device)\nYD-ESP32-S3-N16R8 (Wi-Fi / SoftAP)"]
    SVC["Dịch vụ (Service)\nMQTT, HTTP/SSE, Telegram Bot"]
    RES[("Tài nguyên (Resource)\nFlash NVS & SQLite smarthome.db")]

    PE -- "được mô tả bởi" --> VE
    USR -- "tương tác" --> VE
    PE --- IO
    IO -- "gắn với" --> DEV
    DEV -- "cập nhật" --> VE
    DEV -- "cung cấp" --> SVC
    SVC -- "phục vụ" --> USR
    DEV -- "lưu cấu hình" --> RES
    SVC -- "lưu lịch sử" --> RES
```

---

## 4. Hình 2.4 - Mô hình thông tin (Information Model - Class Diagram)

```mermaid
classDiagram
    class RoomState {
        +float temp_c
        +float hum_pct
        +bool dht_ok
        +int ldr_raw
        +int ldr_pct
        +bool is_dark
        +bool pir_motion
        +bool pir_stuck
        +bool light_on
        +uint8 r, g, b
        +string mode
        +bool armed
        +bool alarm_heat
        +bool alarm_pir
        +int rssi
        +uint32 uptime_s
    }

    class AutoRule {
        +bool sched_enabled
        +uint8 on_h, on_m
        +uint8 off_h, off_m
        +uint8 ldr_dark
        +uint8 ldr_bright
        +uint16 ldr_dk_raw
        +uint16 ldr_br_raw
        +bool auto_need_pir
    }

    class TelemetryRecord {
        +int id PK
        +int ts
        +string time_label
        +float temp_c
        +float hum_pct
        +int ldr_pct
        +int pir_motion
        +int light_on
        +int alarm
    }

    RoomState --> AutoRule : áp dụng ngưỡng
    RoomState --> TelemetryRecord : lưu mỗi 4s (tối đa 1000 dòng)
```

---

## 5. Hình 3.3 - Lưu đồ vòng lặp chính Firmware (`src/main.cpp`)

```mermaid
flowchart TD
    S(["setup(): Serial, GPIO, LEDC, LCD, NVS, Wi-Fi, MQTT 640B"]) --> L1["handleSerial() & updateButton(now)"]
    L1 --> P{"portalActive?"}
    P -- "Đúng" --> P1["dnsServer.processNextRequest()\nportalServer.handleClient() - 192.168.4.1"]
    P1 --> L1
    P -- "Sai" --> N1["updateWiFi(now), updateMqtt(now), mqttClient.loop()"]
    N1 --> S1["updateDht(2.5s), updateLdr(250ms), updatePir(20ms)"]
    S1 --> A1["updateActuators(now) & updateLcd(now)"]
    A1 --> T{"Đủ 2 giây?"}
    T -- "Đúng" --> PUB["publishTelemetry() (JSON) & in Serial"]
    T -- "Sai" --> L1
    PUB --> L1
```

---

## 6. (Tùy chọn bổ sung) Sơ đồ tuần tự điều khiển từ Web App

```mermaid
sequenceDiagram
    actor U as Người dùng (Web PWA)
    participant S as Python server.py
    participant M as Mosquitto (:1883)
    participant E as ESP32-S3

    U->>S: POST /api/cmd (JSON)
    S-->>U: SSE force=true (cập nhật lạc quan ngay)
    S->>M: Publish nhom_iot/smarthome/cmd
    M->>E: Chuyển tiếp lệnh
    E->>E: updateActuators() tức thì
    E->>M: Publish telemetry xác nhận
    M->>S: Chuyển tiếp telemetry
    S-->>U: SSE đồng bộ trạng thái thật
```

---

## 7. Dữ liệu thật để vẽ Hình 4.1 trong Excel / Google Sheets

draw.io / Mermaid không chuyên vẽ biểu đồ số liệu đo thực tế, nên bạn copy 2 bảng ngắn này dán vào Excel → **Insert → Chart** sẽ đẹp và chuẩn học thuật hơn:

### Bảng A - Biến thiên DHT11 trên `COM4` (22/12/2026)

| Thời điểm | Nhiệt độ (C) | Độ ẩm DHT11 (%) | Độ ẩm phòng thực tế (%) |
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
