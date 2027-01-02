# Hướng dẫn mang lên trường & Demo trên Laptop (SmartHotel IoT)

## 1. Chuẩn bị nhanh trên Laptop (chỉ làm 1 lần)

1. **Clone repo từ GitHub**:
   ```powershell
   git clone https://github.com/Thuantran520/IOT-Smarthome.git
   cd IOT-Smarthome
   ```
2. **Tạo file cấu hình cục bộ** (không commit lên GitHub):
   ```powershell
   Copy-Item include\secrets.h.example include\secrets.h
   ```
   *(Mở `include\secrets.h` điền tên Wi-Fi phát từ điện thoại hoặc Wi-Fi trường + IP của laptop).*
3. **Cài thư viện Python**:
   ```powershell
   pip install -r requirements.txt
   ```
4. **Cài & mở Mosquitto Broker (cổng `1883`) cho mạng LAN**:
   - Đảm bảo file `mosquitto.conf` có 2 dòng:
     ```text
     listener 1883 0.0.0.0
     allow_anonymous true
     ```
   - Mở tường lửa Windows cho cổng `1883` và `8080` (chạy PowerShell quyền Admin nếu bị chặn):
     ```powershell
     netsh advfirewall firewall add rule name="IoT MQTT 1883" dir=in action=allow protocol=TCP localport=1883
     netsh advfirewall firewall add rule name="IoT Web 8080" dir=in action=allow protocol=TCP localport=8080
     ```

## 2. Chạy hệ thống tại phòng bảo vệ / lớp học

1. **Xem IP hiện tại của Laptop**:
   ```powershell
   ipconfig
   ```
   *(Ghi lại dòng `IPv4 Address`, ví dụ `172.20.10.2` nếu phát 4G từ iPhone/Android).*
2. **Khởi động Mosquitto & Web Server**:
   ```powershell
   python web_dashboard\server.py
   ```
   Mở trình duyệt tại `http://localhost:8080` (điện thoại mở `http://<IP_LAPTOP>:8080`).
3. **Đổi Wi-Fi & IP Server trên ESP32-S3 (không cần nạp lại code!)**:
   - Nhấn giữ nút chính **`GPIO 5` đúng 3 giây** (nghe 1 tiếng bíp, LCD hiện `THA: SETUP WIFI`).
   - Dùng điện thoại kết nối vào Wi-Fi **`SmartHome-Setup`**, mở **`192.168.4.1`**.
   - Chọn Wi-Fi trường/hotspot, nhập **`IP Laptop`** vừa xem ở bước 1 → bấm **Lưu & Kết Nối**.
   - Mạch tự khởi động lại và báo **`Online`** trên Web Dashboard sau vài giây.

## 3. Kiểm tra nhanh trước khi chấm điểm
- Chưa đặt thẻ RFID (`1B066063`): LCD hiện `PHONG TRONG`, bấm 3 nút không lên đèn.
- Đặt thẻ `1B066063`: Phòng `P01` mở khóa, 3 nút (`GPIO 5, 14, 38`) bật/tắt tức thì 3 LED (`GPIO 39, 7, 6`).
- Chế độ `AUTO`: Che tay lên `LDR 5528` hoặc bấm **`Demo 18:30 (AUTO)`** → các đèn đã chọn tự sáng.
- Rút thẻ: Đếm ngược `10s` → tự ngắt điện, lưu vào SQLite và bấm **`📥 Xuất Excel (.xlsx)`** để đối chiếu.
