# Nhật ký sử dụng AI tạo sinh (AI Declaration Log — Học phần 076275)

- **Đề tài**: SmartHotel IoT — Hệ thống Quản lý và Điều khiển Phòng Khách sạn Thông minh bằng Thẻ từ RFID (ESP32-S3)
- **Nhóm**: 4T (Lớp `23BITV01` — NTTU NIIE)
- **Thành viên**:
  1. Trần Phan Minh Thuận (`2311553791`)
  2. Phạm Văn Thư (`2311553334`)
  3. Phạm Thanh Tài (`2311553867`)
  4. Phạm Thị Ngọc Trâm (`2311559516`)

## Bảng khai báo chi tiết việc sử dụng AI

| STT | Giai đoạn | Nội dung hỗ trợ từ AI | Phần sinh viên tự kiểm tra & chỉnh sửa |
|---|---|---|---|
| 1 | Phân tích & Thiết kế | Gợi ý kiến trúc 3 tầng IoT, mô hình miền, mô hình thông tin và sơ đồ Mermaid (`docs/SO_DO_UML_DRAWIO.md`). | Nhóm tự hiệu chỉnh chân GPIO thực tế cho board `YD-ESP32-S3-N16R8`, vẽ lại sơ đồ trên draw.io và KiCad (`kicad/SmartHotel_ESP32S3.kicad_sch`). |
| 2 | Firmware ESP32-S3 | Hỗ trợ khung chương trình non-blocking (`millis()`), bộ lọc trung vị + EMA cho DHT11/LDR, Captive Portal Wi-Fi và giao thức MQTT JSON. | Nhóm tự đo thực nghiệm sai số DHT11 (`-1.7°C`), hiệu chuẩn LDR 5528, đấu nối phần cứng thật trên breadboard và nạp kiểm thử qua cổng `COM4`. |
| 3 | Backend & Web Dashboard | Hỗ trợ viết server Python (`HTTP + SSE + SQLite`), API xuất file Excel 2 sheet (`.xlsx`), Telegram Bot HTML và giao diện nền trắng cho máy chiếu. | Nhóm tự kiểm thử end-to-end check-in/check-out thẻ RFID (`1B066063`), gán mã phòng (`P.101`) và xuất file Excel đối chiếu thực tế. |
| 4 | Tài liệu & Báo cáo | Hỗ trợ rà soát cấu trúc báo cáo theo mẫu `ES_IoT_076275` và chuẩn hóa thuật ngữ học thuật. | Nhóm tự viết bổ sung số liệu đo thực tế, hình ảnh mạch thật, bảng phân công % đóng góp và chịu trách nhiệm toàn bộ nội dung bảo vệ. |

> **Cam kết liêm chính học thuật**: Nhóm không sử dụng AI để tạo số liệu đo hoặc kết quả kiểm thử giả, không đưa mật khẩu/API token vào công cụ AI và nắm vững toàn bộ mã nguồn để trả lời phản biện cá nhân.
