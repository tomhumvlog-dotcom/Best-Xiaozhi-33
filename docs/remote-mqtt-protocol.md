# XiaoZhi Remote MQTT Protocol & Sync Spec

Tài liệu nguồn duy nhất (single source of truth) để đồng bộ giữa:
- Firmware ESP32-S3 (`main/boards/bread-compact-wifi/`, `main/web_server.cc`)
- Web Dashboard (`xiaozhi-web/xiaozhi_remote_app.html`)
- Desktop App (`xiaozhi-desktop/`)
- Android App (`xiaozhi-app/`)
- Vision & TTS API (`xiaozhi-vlm/`)

---

## 1. Kiến trúc Broker (Hỗ trợ cả 2 chế độ)

### Chế độ A — EMQX Cloud Serverless (Khuyên dùng, 0đ, không cần VPS)
- Miễn phí 1 triệu session-minutes/tháng (~23 thiết bị online 24/7) + 1 GB egress/tháng.
- Bật sẵn TLS 1.2/1.3 (port `8883`) và WSS (`8084/mqtt`), hỗ trợ Username/Password & ACL theo topic.
- **Lưu ý**: Không dùng *HiveMQ Cloud Serverless* vì dịch vụ này ngừng hoạt động ngày **31/12/2026**.

#### Mẫu ACL Rules cho EMQX Cloud Serverless
Thay `<prefix>` bằng topic prefix riêng (ví dụ `xz/9f3c7a12b4e8`):

```text
# Tài khoản thiết bị ESP32 (username: dev_xiaozhi)
allow { action = subscribe, topic = "<prefix>/cmd" }
allow { action = subscribe, topic = "<prefix>/vision/response" }
allow { action = publish,   topic = "<prefix>/status" }
allow { action = publish,   topic = "<prefix>/state" }
allow { action = publish,   topic = "<prefix>/ack" }
allow { action = publish,   topic = "<prefix>/vision/request" }

# Tài khoản điều khiển Web/Desktop/Android (username: ctrl_user)
allow { action = publish,   topic = "<prefix>/cmd" }
allow { action = publish,   topic = "<prefix>/vision/response" }
allow { action = subscribe, topic = "<prefix>/status" }
allow { action = subscribe, topic = "<prefix>/state" }
allow { action = subscribe, topic = "<prefix>/ack" }
allow { action = subscribe, topic = "<prefix>/vision/request" }

deny all
```

### Chế độ B — Public Broker (Fallback nhanh, không cần đăng ký)
- EMQX Public: `broker.emqx.io` (MQTTS `8883`, WSS `8084/mqtt`, TCP `1883` không mã hóa — chỉ dùng debug).
- **Khuyến nghị bảo mật bắt buộc nếu dùng Public Broker**:
  1. Dùng `prefix` ngẫu nhiên dài (ví dụ `xz/<12-hex-random>`), **không** dùng `xiaozhi/<mac6>`.
  2. Bật TLS (`8883` / `8084`).
  3. Đặt **`auth_token` (PIN/Token ứng dụng)** trên ESP32 và nhập cùng token trên Web/Desktop/Android. Khi `auth_token` được đặt, mọi lệnh trên `<prefix>/cmd` thiếu hoặc sai `"token"` đều bị từ chối.

---

## 2. Quy ước Topic & Client ID

| Client | `clientId` convention | Giao thức khuyên dùng |
|---|---|---|
| ESP32-S3 | `xiaozhi-esp32-<mac6>` (hoặc tùy chỉnh trong NVS) | `mqtts://<host>:8883` |
| Web (`xiaozhi-web`) | `xiaozhi-web-<rand6>` | `wss://<host>:8084/mqtt` |
| Desktop (`xiaozhi-desktop`) | `xiaozhi-desktop-<rand6>` | `wss://<host>:8084/mqtt` |
| Android (`xiaozhi-app`) | `xiaozhi-android-<uuid8>` | `ssl://<host>:8883` (hoặc `wss://`) |

| Topic | Hướng | QoS | Retain | Nội dung |
|---|---|---|---|---|
| `<prefix>/cmd` | Controller → ESP32 | 0 / 1 | 0 | Lệnh JSON `{ "id", "cmd", "token?", ... }` |
| `<prefix>/ack` | ESP32 → Controller | 0 | 0 | Phản hồi `{ "id", "cmd", "status": "ok"\|"error", "message?", "data?" }` |
| `<prefix>/state` | ESP32 → Controller | 0 | 0 | Telemetry định kỳ (10s) + ngay khi đổi volume/light/display_mode |
| `<prefix>/status` | ESP32 → Controller (LWT) | 1 | 1 | `"online"` hoặc `"offline"` |
| `<prefix>/vision/request` | ESP32 → Web/Desktop | 0 / 1 | 0 | `{ "id", "question" }` |
| `<prefix>/vision/response` | Web/Desktop → ESP32 | 0 / 1 | 0 | `{ "id", "status": "ok"\|"error", "result": { "description", "objects" }, "error?" }` |

---

## 3. Telemetry Schema (`<prefix>/state`)

```json
{
  "online": true,
  "state": "idle",
  "state_vi": "Sẵn sàng (Nghỉ)",
  "volume": 60,
  "battery": -1,
  "charging": false,
  "discharging": false,
  "free_ram": 182400,
  "uptime": 3620,
  "ip": "192.168.1.50",
  "display_mode": "animated",
  "light_on": true,
  "light_blink_ms": 500,
  "wifi_ssid": "MyHomeWiFi",
  "auth_required": false
}
```

> Lưu ý: Board `bread-compact-wifi` đã **bỏ** cảm biến siêu âm HY-SRF05 và LED xi nhan; trường `distance_cm` không còn được phát hoặc hiển thị trên UI.

---

## 4. Danh sách Lệnh (`<prefix>/cmd`)

Tất cả lệnh có thể đính kèm `"token": "<auth_token>"` (bắt buộc khi ESP32 cấu hình `auth_token`).

| `cmd` | Tham số | Mô tả |
|---|---|---|
| `ping` / `get_state` / `get_info` / `state` | — | Trả telemetry hiện tại qua `state` & `ack.data` |
| `chassis` | `action`: `forward\|backward\|left\|right\|wiggle\|turn_around\|stop`, `duration_ms`: `100..10000` | Điều khiển L298N (không còn xi nhan, không bị chặn bởi siêu âm) |
| `move` | `x`: `-100..100`, `y`: `-100..100`, `duration_ms` | Lái bằng joystick |
| `light` | `on`: bool, `blink_ms?`: `100..5000` (mặc định `500`) | Bật = **nhấp nháy** `LAMP_GPIO`; tắt = mức `0` |
| `horn` | — | Phát âm thanh còi |
| `volume` | `volume`: `0..100` | Đặt âm lượng loa |
| `chat_toggle` / `wake` | — | Bật/tắt nghe mic |
| `chat_text` | `text`: string (≤ 512 ký tự) | Gửi câu hỏi text trực tiếp |
| `chat_history` | — | Trả mảng `[{role, content}]` |
| `play` / `play_audio` | `url`: `http(s)://...` (≤ 512 ký tự) | Phát audio OGG/Opus |
| `stop_audio` | — | Dừng phát audio |
| `emotion` | `emotion`: `neutral\|happy\|sad\|angry\|sleepy\|loving\|surprised\|thinking` | Đổi biểu cảm OLED |
| `display_mode` | `mode`: `default\|animated`, `interval_ms`: `500..30000` | Đổi chế độ mắt OLED |
| `schedule_list` | — | Lấy danh sách lịch nhắc (tối đa 12 mục) |
| `schedule_add` | `title`, `time` (`YYYY-MM-DD HH:MM`), `repeat` (`once\|daily\|weekly`) | Thêm lịch nhắc |
| `schedule_delete` | `schedule_id` (hoặc `sched_id`/`target_id`/`id`) | Xóa lịch theo ID |
| `schedule_set` | `items`: array | Ghi đè toàn bộ lịch |
| `wifi_list` | — | Trả `[{ index, ssid }]` |
| `wifi_scan` | — | Quét Wi-Fi xung quanh, trả `[{ ssid, rssi }]` |
| `wifi_add` | `ssid`, `password` | Lưu Wi-Fi mới vào `SsidManager` |
| `wifi_select` | `index` hoặc `ssid` | Đặt mạng làm ưu tiên số 1 (`SetDefaultSsid`) và khởi động lại / kết nối lại |
| `wifi_delete` | `index` hoặc `ssid` | Xóa mạng đã lưu (`RemoveSsid`) |
| `wifi_config_mode` | — | Đưa ESP32 vào chế độ phát AP cấu hình / điều khiển offline |
| `reboot` | — | Khởi động lại ESP32 |

---

## 5. Config Share JSON (v1) — Đồng bộ nhanh giữa 4 thành phần

Không khuyến khích đưa mật khẩu thật vào file/QR khi chia sẻ công khai.

```json
{
  "version": 1,
  "name": "XiaoZhi Home",
  "broker_host": "xxxxxxxx.emqxsl.com",
  "mqtt_port": 8883,
  "ws_url": "wss://xxxxxxxx.emqxsl.com:8084/mqtt",
  "prefix": "xz/9f3c7a12b4e8",
  "username": "ctrl_user",
  "use_tls": true,
  "auth_token": ""
}
```

- **Android** đọc `broker_host` + `mqtt_port` + `use_tls` (tạo `ssl://host:port` / `tcp://host:port`) hoặc `ws_url`.
- **Web / Desktop** ưu tiên `ws_url` (nếu thiếu sẽ suy ra `wss://<broker_host>:8084/mqtt` hoặc `ws://<broker_host>:8083/mqtt`).

---

## 6. Chế độ Offline AP & Reset Wi-Fi

- Khi **không lưu Wi-Fi** hoặc **mất kết nối Wi-Fi quá 60 giây** (`CONNECT_TIMEOUT_SEC`), `WifiBoard` tự chuyển sang phát AP `Xiaozhi-XXXX`.
- Người dùng có thể **reset/vào lại chế độ chọn Wi-Fi** bất cứ lúc nào bằng cách:
  1. Bấm nút `BOOT` ngay lúc đang khởi động.
  2. Nhấn giữ nút `BOOT` **5 giây** khi đang chạy (hỗ trợ cả trạng thái `Connecting`, `Activating`, `FatalError`).
  3. Gửi lệnh `wifi_config_mode` qua MQTT hoặc nhấn nút **"Mở AP cấu hình Wi-Fi"** trên Local Web UI.
- **Tránh xung đột cổng 80**: Khi vào `WifiConfigModeEnter`, `WebServer` dừng phục vụ trên cổng 80 (để Captive Portal của `WifiManager` dùng cổng 80). **Chế độ Offline AP điều khiển cục bộ** chạy `WebServer` trên cổng **`8080`** (`http://192.168.4.1:8080`) khi ở AP mode — vẫn lái xe, bật/tắt đèn nhấp nháy, đổi cảm xúc OLED và đổi Wi-Fi mà không cần Internet!
