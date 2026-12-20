# XiaoZhi Remote App

Ứng dụng desktop Tauri 2 + React + TypeScript để điều khiển robot XiaoZhi qua MQTT. Giao diện và các lệnh điều khiển dựa trên `xiaozhi_remote_app.html`.

## Yêu cầu

- Node.js 22.12 trở lên và npm
- Rust/Cargo 1.92 trở lên
- Trên Windows: Visual Studio C++ Build Tools và WebView2 Runtime

## Chạy ứng dụng

```powershell
npm install
npm run desktop
```

Tạo bản desktop đã đóng gói:

```powershell
npm run desktop:build
```

Chỉ chạy giao diện trong trình duyệt:

```powershell
npm run dev
```

## Kết nối robot

Mở **Cài đặt MQTT**, chọn broker WebSocket hoặc nhập URL broker riêng, sau đó nhập Topic Prefix của robot (ví dụ `xiaozhi/a1b2c3`). Username và password là tùy chọn. Cấu hình được lưu trong hồ sơ ứng dụng; cũng có thể nhập prefix trực tiếp ở thanh kết nối nhanh.

Ứng dụng hỗ trợ điều khiển chassis, trạng thái thiết bị, âm lượng, chat, cảm xúc OLED, phát nhạc, lịch nhắc nhở, Wi-Fi đã lưu và log MQTT. Kho nhạc GitHub được tải khi ứng dụng khởi động.
