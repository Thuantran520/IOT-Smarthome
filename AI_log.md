# Nhật ký sử dụng AI tạo sinh (AI Declaration Log — Học phần 076275)

- **Đề tài**: SmartHotel IoT — Hệ thống Quản lý và Điều khiển Phòng Khách sạn Thông minh bằng Thẻ từ RFID (ESP32-S3)
- **Nhóm**: 4T (Lớp `23BITV01` — NTTU NIIE)
- **Thành viên**: Trần Phan Minh Thuận (`2311553791`), Phạm Văn Thư (`2311553334`), Phạm Thanh Tài (`2311553867`), Phạm Thị Ngọc Trâm (`2311559516`)

## Bảng khai báo sử dụng công cụ AI (Tối đa Mức 3)

| STT | Giai đoạn | Mức | Nội dung tham khảo từ AI | Phần sinh viên tự thực hiện & kiểm chứng |
|---|---|---|---|---|
| 1 | Firmware ESP32-S3 | 3 | Gợi ý khung cú pháp non-blocking (`millis()`), bộ lọc cảm biến và cấu trúc gói tin JSON MQTT. | Nhóm tự hiệu chỉnh chân GPIO thật, đo thực nghiệm sai số DHT11 (`-1.7°C`), hiệu chuẩn LDR 5528, lắp mạch và nạp kiểm thử qua `COM4`. |
| 2 | Backend & Web | 3 | Tham khảo khung xử lý HTTP/SSE, truy vấn SQLite và cấu trúc xuất tệp OpenXML (`.xlsx`). | Nhóm tự thiết kế giao diện máy chiếu, ánh xạ mã phòng, kiểm thử check-in/check-out thẻ `1B066063` và đối chiếu file Excel. |

> **Tỷ lệ tham khảo**: Khoảng `15%` phần khung cú pháp mẫu; toàn bộ thiết kế, lắp mạch, đo đạc số liệu và nội dung báo cáo do nhóm tự thực hiện.
