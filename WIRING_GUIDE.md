# Hướng Dẫn Đấu Nối Phần Cứng & Chạy Hệ Thống (YD-ESP32-S3-N16R8)

Tài liệu hướng dẫn lắp ráp an toàn cho **YD-ESP32-S3-N16R8** kết hợp với **RFID MFRC522**, **Siêu âm HC-SR04**, **Cảm biến chuyển động PIR HW-416A** và **Webcam PC**.

---

## 1. Bảng Chân Đấu Nối An Toàn

> [!CAUTION]
> - **MFRC522 chỉ dùng nguồn `3V3`**, tuyệt đối **không** cắm vào `5V` / `VBUS` (sẽ hỏng chip RC522).
> - **Chân `ECHO` của HC-SR04 xuất mức `5V`**, bắt buộc qua **mạch cầu phân áp** xuống `~3.3V` trước khi nối vào `GPIO 7`.
> - Tránh tuyệt đối `GPIO 35, 36, 37` (Octal PSRAM), `GPIO 0, 3, 45, 46` (strapping pins) và `GPIO 19, 20` (USB CDC).

| Module | Chân Module | Nối vào ESP32-S3 | Ghi chú |
| :--- | :--- | :--- | :--- |
| **RFID MFRC522** | `3.3V` | `3V3` | Nguồn 3.3V |
| | `GND` | `GND` | Nối chung GND |
| | `RST` | `GPIO 9` | Reset SPI |
| | `SDA (SS)` | `GPIO 10` | Chip Select SPI |
| | `MOSI` | `GPIO 11` | SPI MOSI |
| | `SCK` | `GPIO 12` | SPI Clock |
| | `MISO` | `GPIO 13` | SPI MISO |
| **Siêu âm HC-SR04** | `VCC` | `5V` | Nguồn 5V |
| | `GND` | `GND` | Nối chung GND |
| | `TRIG` | `GPIO 6` | Output 3.3V từ ESP32-S3 |
| | `ECHO` | `GPIO 7` | **Qua cầu phân áp `1kΩ / 2kΩ`** |
| **PIR HW-416A** | `VCC` | `5V` (hoặc `3V3`) | Nguồn cấp |
| | `GND` | `GND` | Nối chung GND |
| | `OUT` | `GPIO 14` | Tín hiệu 3.3V sẵn |
| **LED Trạng thái** | Tích hợp | `GPIO 2` | Nháy 500ms (`auto`), sáng giữ (`manual`) |

---

## 2. Mạch Cầu Phân Áp Bảo Vệ Chân `ECHO` (5V → 3.3V)

Công thức chia áp:

$$V_{\text{out}} = 5\text{V} \times \frac{R_2}{R_1 + R_2} = 5\text{V} \times \frac{2\,\text{k}\Omega}{1\,\text{k}\Omega + 2\,\text{k}\Omega} \approx 3.33\text{V}$$

```text
HC-SR04 [ECHO (5V)] ────[ R1 = 1kΩ ]────┬────▶ ESP32-S3 [GPIO 7] (~3.3V an toàn)
                                        │
                                   [ R2 = 2kΩ ]
                                        │
                                       GND (nối chung)
```

- **Nếu chỉ có điện trở `1kΩ`**: Mắc nối tiếp **2 con `1kΩ`** để tạo thành `R2 = 2kΩ`.
- **Nếu dùng biến trở (`10kΩ`)**: Chân 1 nối `ECHO (5V)`, chân 3 nối `GND`, xoay núm và đo đồng hồ VOM giữa chân giữa và `GND` sao cho đạt **`3.2V – 3.3V`** rồi mới cắm chân giữa vào `GPIO 7`.

---

## 3. Sơ Đồ Đấu Nối Tổng Thể

```text
                       ┌─────────────────────────┐
                       │   YD-ESP32-S3-N16R8     │
[MFRC522 (RFID)]       │                         │       [HC-SR04 (Siêu âm)]
  3.3V ───────────────▶│ 3V3                 5V  │◀───── VCC (5V)
  GND  ───────────────▶│ GND                 GND │◀───── GND
  RST  ───────────────▶│ GPIO 9           GPIO 6 │◀───── TRIG
  SDA  ───────────────▶│ GPIO 10          GPIO 7 │◀──┬──[1kΩ]── ECHO
  MOSI ───────────────▶│ GPIO 11                 │   └──[2kΩ]── GND
  SCK  ───────────────▶│ GPIO 12                 │
  MISO ───────────────▶│ GPIO 13                 │       [PIR HW-416A]
                       │                 5V/3V3  │◀───── VCC
                       │                  GPIO14 │◀───── OUT (3.3V)
                       │                     GND │◀───── GND
                       └─────────────────────────┘
```

---

## 4. Chỉnh Biến Trở Trên HW-416A & Quy Tắc An Toàn

1. **Chỉnh 2 biến trở trên module PIR HW-416A**:
   - **`Tx` (Time Delay)**: Vặn hết cỡ **ngược chiều kim đồng hồ** để thời gian giữ mức `HIGH` ngắn nhất (~2–3 giây), giúp phát hiện chuyển động phản hồi nhanh.
   - **`Sx` (Sensitivity)**: Để ở mức giữa (~50%) để tránh bắt nhiễu quá xa.
2. **Quy tắc an toàn trước khi cấp nguồn**:
   - Luôn **rút cáp USB** khỏi mạch trước khi cắm/rút dây trên breadboard.
   - Đảm bảo **nối chung `GND`** giữa ESP32-S3 và toàn bộ 3 module cảm biến.
   - Kiểm tra lại đường `3V3` và `5V` không bị chạm chập sang `GND` rồi mới cắm cáp USB.

---

## 5. Lệnh Nạp Firmware & Chạy Hệ Thống

1. **Nạp firmware lên ESP32-S3 và xem Serial Monitor**:
   ```powershell
   pio run -t upload
   pio device monitor
   ```
   *(Kiểm tra dòng `[RFID] MFRC522 Firmware Version: 0x92 (OK)` và `[SENSOR] Dist: ... | PIR: ...`)*

2. **Chạy hệ thống Camera LPR + Mô phỏng Bãi Xe 3D trên PC**:
   ```powershell
   python vision_tracker/parking_3d_sim.py
   ```
   *(Hoặc bản Dashboard nhận diện biển số: `python vision_tracker/parking_lpr.py`)*

---

## 6. Sơ Đồ Khối Nhận Diện Khuôn Mặt & Đào Tạo Whitelist

Sơ đồ dưới đây mô tả đúng luồng xử lý trong `vision_tracker/motion_monitor.py` gồm **Pha 1 (Đăng ký 5 góc mặt vào Whitelist)** và **Pha 2 (Nhận diện & Bỏ phiếu theo thời gian thực)**:

```mermaid
flowchart TD
    A["Webcam Frame (640x480)"] --> B["Bộ lọc điểm ảnh & ánh sáng<br/>(Denoise, Bright/Contrast, CLAHE, Sharpen)"]
    B --> C["YuNet (FaceDetectorYN)<br/>Phát hiện mặt & 5 điểm mốc"]

    subgraph P1 ["Pha 1: Đào tạo / Đăng ký Whitelist (Phím '1' hoặc 'w')"]
        C --> D["Thu thập 5 góc mặt<br/>(ENROLL_SAMPLES = 5, mỗi 0.28s)"]
        D --> E["SFace: alignCrop() + feature()<br/>Trích xuất 5 vector 128-D"]
        E --> F[("Lưu vào face_db.json<br/>role = WHITELIST")]
    end

    subgraph P2 ["Pha 2: Nhận diện & Chống trộm thời gian thực"]
        B --> G["YOLOv8n (person) + ByteTrack<br/>Bám nguyên người & cấp Person #ID"]
        C --> H["Ghép khuôn mặt vào Person #ID"]
        G --> H
        H --> I["SFace: So khớp Cosine (FR_COSINE >= 0.36)<br/>với các mẫu trong face_db.json"]
        F -.-> I
        I --> J["Temporal Voting (8 frames)<br/>Ổn định danh tính"]
        J --> K{"Phân loại"}
        K -- "WHITELIST" --> L["An toàn (Xanh lá)<br/>Không báo động"]
        K -- "UNKNOWN / BLACKLIST" --> M{"Kiểm tra điều kiện báo động<br/>PIR + HC-SR04 <= 45cm / Vùng Cấm"}
        M -- "Vi phạm khi ARMED" --> N["SECURITY ALARM!<br/>Lưu ảnh + CSV + MQTT mode='alarm'"]
        M -- "Ngoài vùng & an toàn" --> O["Theo dõi Pan-Tilt + 3D Digital Twin"]
    end
```

### 6.1. Cơ Sở Toán Học & Chỉ Số Điểm Mốc 3D (Dùng cho Báo Cáo)

1. **Các điểm mốc giải phẫu chuẩn (`MediaPipe Canonical 3D Face Model` — 478 điểm)**:
   - Trục dọc: Trán (`#10`), Sống mũi (`#168`), Chóp mũi (`#1`), Cằm (`#152`).
   - Trục ngang: Khóe mắt ngoài (`#33`, `#263`), Gò má (`#234`, `#454`), Xương hàm (`#172`, `#397`), Khóe miệng (`#61`, `#291`).

2. **Vector tỷ lệ xương mặt 3D (6 chiều, bất biến theo khoảng cách camera)**:
   $$\mathbf{g} = \left[ \frac{d_{\text{eye}}}{W_{\text{face}}},\; \frac{L_{\text{nose}}}{H_{\text{face}}},\; \frac{W_{\text{mouth}}}{d_{\text{eye}}},\; \frac{W_{\text{jaw}}}{W_{\text{face}}},\; \frac{W_{\text{face}}}{H_{\text{face}}},\; \Delta z \right]$$

3. **Kiểm tra độ nổi khối 3D chống giả mạo (`3D Liveness`)**:
   $$\Delta z = \frac{z_{234} + z_{454}}{2} - z_{1}$$
   - Mặt người thật (`LIVE 3D`): $\Delta z \ge 0.055$. Nếu $\Delta z < 0.055$ (ảnh phẳng/điện thoại) → cảnh báo `2D SPOOF!`.

4. **Công thức điểm so khớp tổng hợp (`SFace 128-D` + `3D Geometry 6-D`)**:
   $$\text{Score} = 0.75 \cdot \cos(\mathbf{f}_{\text{SFace}}, \mathbf{f}_{\text{DB}}) + 0.25 \cdot \cos(\mathbf{g}_{\text{3D}}, \mathbf{g}_{\text{DB}}) \ge 0.36$$
