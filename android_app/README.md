# XiaoZhi Remote (Android App)

Ứng dụng Android Native (Kotlin + Jetpack Compose) điều khiển từ xa robot XiaoZhi qua **MQTT Broker** (điều khiển mọi nơi qua Internet/4G/Wi-Fi, tương thích hoàn toàn với `remote_mqtt_client.cc` trên ESP32 và `web/remote_control.html`).

## Chức năng chính
- **Kết nối MQTT từ xa**: Hỗ trợ `ssl://broker.emqx.io:8883` (TLS), `tcp://broker.emqx.io:1883`, `wss://broker.emqx.io:8084/mqtt`, `ws://...`, HiveMQ hoặc Broker riêng (có lưu cấu hình tự động kết nối lại).
- **Telemetry thời gian thực**: Trạng thái robot, % pin / cắm nguồn, IP nội bộ, khoảng cách vật cản (HC-SR04), thời gian hoạt động & RAM trống.
- **Tab Điều khiển**:
  - Chế độ **D-Pad** (Tiến, Lùi, Trái, Phải, Dừng, Lắc lư, Quay 360°) với tùy chọn thời lượng (`0.3s`–`5s`).
  - Chế độ **Joystick cảm ứng** kéo để lái liên tục, thả ra tự dừng.
  - Bật/tắt đèn, bấm còi, đánh thức Mic, dừng phát âm thanh, cập nhật trạng thái, thanh trượt âm lượng nhanh.
- **Tab Chat & Mắt**: Xem lịch sử hội thoại, gửi tin nhắn text để XiaoZhi trả lời, đổi chế độ OLED (`Sinh động` / `Mặc định`), đổi 8 cảm xúc.
- **Tab Âm thanh**: Chỉnh âm lượng loa, phát nhạc OGG/Opus từ URL hoặc chọn trực tiếp từ kho nhạc GitHub `tomhumvlog-dotcom/xiaozhi-music`.
- **Tab Lịch biểu**: Tải danh sách, thêm nhắc nhở với Date/Time Picker (`YYYY-MM-DD HH:MM`), chọn lặp (`once` / `daily` / `weekly`), xóa lịch.
- **Tab Hệ thống**: Xem danh sách Wi-Fi đã lưu trên mạch, khởi động lại XiaoZhi từ xa, xem nhật ký MQTT debug trực tiếp.

## Cách mở và chạy trên Android Studio
1. Mở **Android Studio** -> **File -> Open...** -> chọn thư mục `d:\xiaozhi2\android_app`.
2. Chờ Android Studio tự đồng bộ Gradle (lần đầu cần có Internet để tải thư viện Compose, OkHttp, Eclipse Paho MQTT).
3. Kết nối điện thoại Android (bật USB Debugging) hoặc mở máy ảo Emulator (điện thoại thật hoặc emulator đều có Internet để kết nối MQTT Broker).
4. Nhấn **Run (▶)** để cài đặt app lên máy.
5. Mở app -> nhập **Topic Prefix** của mạch ESP32 (ví dụ `xiaozhi/a1b2c3`, xem trong Web UI cục bộ của XiaoZhi ở tab *MQTT Từ xa* hoặc Serial log) -> nhấn **Kết nối**.
