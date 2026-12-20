# XiaoZhi Remote (Android App)

Ứng dụng Android Native (Kotlin + Jetpack Compose) điều khiển từ xa robot XiaoZhi qua **MQTT Broker** (đồng bộ contract với `docs/remote-mqtt-protocol.md`, `xiaozhi-web/xiaozhi_remote_app.html` và `xiaozhi-desktop/`).

## Chức năng chính
- **Hỗ trợ cả 2 chế độ Broker**:
  - **EMQX Cloud Serverless** (`ssl://<deployment>.emqxsl.com:8883` + Username/Password + ACL — **khuyên dùng**, miễn phí, không cần VPS).
  - **EMQX Public** (`ssl://broker.emqx.io:8883` / `wss://broker.emqx.io:8084/mqtt`) kèm **Prefix ngẫu nhiên** và **Auth Token / PIN lệnh**.
  - *(Không dùng HiveMQ Cloud Serverless do ngừng hoạt động ngày 31/12/2026.)*
- **Đồng bộ Config Share JSON**: nhấn *Copy JSON* / *Nhập JSON* để dùng chung cấu hình với ESP32 Local Web UI, `xiaozhi-web` và `xiaozhi-desktop` (không lưu mật khẩu/token nếu không bật tùy chọn ghi nhớ).
- **Telemetry thời gian thực**: Trạng thái robot, % pin / cắm nguồn, IP nội bộ + SSID Wi-Fi, **Đèn (Nhấp nháy / Tắt)**, thời gian hoạt động & RAM trống. *(Đã bỏ cảm biến siêu âm HY-SRF05 và LED xi nhan.)*
- **Tab Điều khiển**: D-Pad + Joystick cảm ứng, **đèn nhấp nháy** (chọn chu kỳ `250ms` / `500ms` / `1000ms`), còi, đánh thức Mic, dừng tiếng, âm lượng nhanh.
- **Tab Chat & Mắt**: Lịch sử hội thoại, gửi text, chế độ OLED (`Sinh động` / `Mặc định`), 8 cảm xúc.
- **Tab Âm thanh**: Âm lượng loa, phát OGG/Opus từ URL hoặc kho nhạc GitHub `tomhumvlog-dotcom/xiaozhi-music`.
- **Tab Lịch biểu**: Tải, thêm (`YYYY-MM-DD HH:MM`, `once` / `daily` / `weekly`), xóa lịch nhắc.
- **Tab Hệ thống & Wi-Fi**: Quét Wi-Fi (`wifi_scan`), xem/chọn/xóa mạng đã lưu (`wifi_list`/`wifi_select`/`wifi_delete`), thêm Wi-Fi mới (`wifi_add`), mở hotspot AP cấu hình & **chế độ Offline** (`http://192.168.4.1:8080`), khởi động lại, log MQTT debug.

## Cách mở và chạy trên Android Studio
1. Mở **Android Studio** -> **File -> Open...** -> chọn thư mục `xiaozhi-app`.
2. Chờ Gradle đồng bộ (lần đầu cần Internet).
3. Kết nối điện thoại Android hoặc Emulator và nhấn **Run (▶)**.
4. Vào biểu tượng Cài đặt (⚙) -> nhập cấu hình EMQX Cloud Serverless hoặc dán **Config Share JSON** -> nhấn **Lưu & Kết nối**.

> Lưu ý bảo mật: `network_security_config.xml` đã tắt cleartext mặc định (`cleartextTrafficPermitted="false"`). Khi chỉ dùng `ssl://8883` hoặc `wss://8084` mọi kết nối đều được mã hóa TLS.
