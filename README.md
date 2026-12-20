# XiaoZhi Robot – Hướng dẫn cài đặt & chạy dự án

Firmware **XiaoZhi (ESP-IDF, C/C++)** cho board **`bread-compact-wifi`** (ESP32-S3) cùng bộ phần mềm điều khiển từ xa qua MQTT: **Web**, **Desktop**, **Android** và **API Vision/TTS**.

> Dự án phát triển từ [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) (xem `LICENSE`). Quy tắc đóng góp cho firmware nằm ở [AGENTS.md](AGENTS.md).

## 1. Tổng quan

| Thành phần | Thư mục | Công nghệ | Vai trò |
|---|---|---|---|
| Firmware | `main/`, `main/boards/bread-compact-wifi/` | ESP-IDF ≥ 6.0.1 (khuyến nghị 6.1) | Trợ lý giọng nói + điều khiển xe/đèn/OLED + MQTT |
| Web Dashboard | `xiaozhi-web/` | 1 file HTML | Điều khiển từ trình duyệt |
| Desktop | `xiaozhi-desktop/` | Tauri 2 + React + TypeScript | Điều khiển trên Windows/macOS/Linux |
| Android | `xiaozhi-app/` | Kotlin + Jetpack Compose | Điều khiển trên điện thoại |
| Vision & TTS API | `xiaozhi-vlm/` | FastAPI (Python) | Mô tả ảnh webcam (Groq/Ollama), tạo giọng đọc `.ogg` |
| Đặc tả giao thức | `docs/remote-mqtt-protocol.md` | – | Topic, lệnh, ACL, Config Share JSON |

```mermaid
flowchart LR
    ESP["ESP32-S3<br/>bread-compact-wifi"] <-->|"MQTTS 8883"| BROKER["MQTT Broker<br/>(EMQX Cloud Serverless)"]
    WEB["Web"] <-->|"WSS 8084"| BROKER
    DESK["Desktop"] <-->|"WSS 8084"| BROKER
    APP["Android"] <-->|"MQTTS 8883"| BROKER
    WEB -.->|HTTP| VLM["xiaozhi-vlm (PC)"]
    DESK -.->|HTTP| VLM
```

## 2. Yêu cầu

| Công cụ | Dùng cho | Phiên bản |
|---|---|---|
| ESP-IDF | Build/flash firmware | ≥ 6.0.1 (khuyến nghị 6.1; **không** hỗ trợ IDF 5.x) |
| Python | `scripts/build.py`, `xiaozhi-vlm` | ≥ 3.10 |
| Node.js + npm | `xiaozhi-desktop` | Node ≥ 22.12 |
| Rust/Cargo | Đóng gói Desktop (Tauri) | ≥ 1.92; Windows cần *VS C++ Build Tools* + *WebView2* |
| Android Studio | `xiaozhi-app` | JDK 17, Android SDK 35 |
| ffmpeg | Tạo TTS `.ogg` trong `xiaozhi-vlm` | Có trong `PATH` |

## 3. Phần cứng `bread-compact-wifi`

| Chức năng | GPIO |
|---|---|
| Mic I2S (WS / SCK / DIN) | 4 / 5 / 6 |
| Loa I2S (DOUT / BCLK / LRCK) | 7 / 15 / 16 |
| OLED I2C (SDA / SCL) | 41 / 42 |
| LED trạng thái | 48 |
| Nút BOOT / Touch / Vol+ / Vol- | 0 / 47 / 40 / 39 |
| Đèn nhấp nháy | 18 |
| Động cơ L298N (M1 IN1, IN2, M2 IN1, IN2) | 8, 9, 10, 11 |

Biến thể OLED (chọn khi build): `bread-compact-wifi` (SSD1306 128x32), `bread-compact-wifi-128x64`, `bread-compact-wifi-sh1106-128x64`.

## 4. Build & nạp firmware

```powershell
# 1. Kích hoạt môi trường ESP-IDF (đường dẫn tuỳ máy)
. C:\esp\v6.1\esp-idf\export.ps1        # Linux/macOS: source ~/esp/esp-idf/export.sh
idf.py --version

# 2. Xem danh sách board / biến thể
python scripts/build.py --list-boards

# 3. Build
python scripts/build.py bread-compact-wifi --name bread-compact-wifi

# 4. Nạp & xem log (đổi COM3 cho đúng cổng)
idf.py -p COM3 flash monitor
```

Kiểm thử phía host (không cần phần cứng):

```powershell
python -m unittest discover -s scripts/tests -v
```

> Lưu ý: `scripts/build.py` thay đổi `sdkconfig` và thư mục `build/` cục bộ (đã được `.gitignore`).

## 5. Thiết lập lần đầu trên thiết bị

1. **Kết nối Wi-Fi**: nếu chưa lưu mạng nào, thiết bị tự phát hotspot `Xiaozhi-XXXX` → kết nối bằng điện thoại, mở trang cấu hình (cổng 80) và chọn Wi-Fi.
2. **Đổi mạng khác / khi mất mạng**:
   - Quá **60 giây** không kết nối được → tự phát lại hotspot.
   - Giữ nút **BOOT 5 giây** (hoặc bấm BOOT lúc đang khởi động) để vào lại chế độ chọn Wi-Fi.
   - Từ xa: lệnh MQTT `wifi_config_mode`, hoặc nút *Mở AP / Offline* trong các app.
3. **Chế độ Offline**: khi ở chế độ hotspot, bảng điều khiển cục bộ chạy tại `http://192.168.4.1:8080` (lái xe, đèn, cảm xúc OLED) – không cần Internet. Trợ lý giọng nói, phát nhạc GitHub và điều khiển MQTT cần có mạng.
4. **Cấu hình MQTT**: khi đã có mạng, mở `http://<IP-thiết-bị>/` → mục **MQTT Từ xa** → chọn preset, nhập Host/Port/Username/Password, **Topic Prefix** (nhấn *Ngẫu nhiên*), tuỳ chọn **Auth Token**, rồi *Lưu & Kết nối lại*. Nhấn **Copy Config JSON** để dán vào Web/Desktop/Android.

## 6. Thiết lập MQTT Broker (không cần VPS)

### Cách A – EMQX Cloud Serverless (khuyên dùng, miễn phí)
1. Tạo deployment *Serverless* trên EMQX Cloud, lấy hostname dạng `xxxxxxxx.emqxsl.com`.
2. Tạo 2 tài khoản trong *Authentication*: `dev_xiaozhi` (cho ESP32) và `ctrl_user` (cho Web/Desktop/Android).
3. Thêm ACL theo mẫu trong [docs/remote-mqtt-protocol.md](docs/remote-mqtt-protocol.md) (thay `<prefix>` bằng prefix của bạn).
4. ESP32: `Host = xxxxxxxx.emqxsl.com`, `Port = 8883`, bật TLS. Web/Desktop: `wss://xxxxxxxx.emqxsl.com:8084/mqtt`. Android: `ssl://xxxxxxxx.emqxsl.com:8883`.

> Không dùng HiveMQ Cloud Serverless: dịch vụ ngừng hoạt động ngày 31/12/2026.

### Cách B – Public broker (dự phòng nhanh)
Dùng `broker.emqx.io` (TLS `8883` / WSS `8084`) **bắt buộc kèm**: prefix ngẫu nhiên (`xz/<12 hex>`) và **Auth Token** giống nhau trên thiết bị và mọi app. Không dùng cổng `1883` không mã hoá ngoài mục đích debug.

## 7. Chạy các ứng dụng điều khiển

### 7.1 Web Dashboard
Mở trực tiếp `xiaozhi-web/xiaozhi_remote_app.html`, hoặc phục vụ qua HTTP để dùng được webcam:

```powershell
cd xiaozhi-web
python -m http.server 8000 --bind 127.0.0.1   # mở http://127.0.0.1:8000/xiaozhi_remote_app.html
```
Vào ⚙ → nhập Broker URL, Prefix (hoặc *Nhập JSON*) → *Lưu & Kết nối*.

### 7.2 Desktop (Tauri)
```powershell
cd xiaozhi-desktop
npm install
npm run desktop          # chạy app desktop (dev)
npm run desktop:build    # đóng gói bản cài đặt
npm run dev              # chỉ chạy giao diện trên trình duyệt (http://localhost:1420)
npm run lint; npm run build
```

### 7.3 Android
1. Mở thư mục `xiaozhi-app/` bằng **Android Studio** và chờ Gradle sync.
2. Chạy trên thiết bị/emulator (▶), hoặc dùng `gradle assembleDebug` nếu đã cài Gradle.
3. ⚙ → nhập cấu hình broker hoặc dán *Config Share JSON* → *Lưu & Kết nối*.

### 7.4 Vision & TTS API (tuỳ chọn)
```powershell
cd xiaozhi-vlm
py -m venv .venv
.\.venv\Scripts\Activate.ps1
pip install -r requirements.txt
Copy-Item .env.example .env         # rồi điền GROQ_API_KEY (hoặc dùng Ollama)
uvicorn app.main:app --host 127.0.0.1 --port 8000
```
- Muốn ESP32 tải file TTS qua LAN: chạy với `--host 0.0.0.0`, đặt `VLM_API_KEY` và nhập cùng giá trị vào ô *X-API-Key* của Web/Desktop.
- Dùng Ollama: `MODEL_PROVIDER=ollama` và `ollama pull qwen3-vl:2b-instruct`.
- Kiểm thử: `pip install -r requirements-dev.txt; pytest`.

Biến môi trường chính (`xiaozhi-vlm/.env`):

| Biến | Ý nghĩa |
|---|---|
| `MODEL_PROVIDER` | `groq` hoặc `ollama` |
| `GROQ_API_KEY`, `GROQ_MODEL` | Khoá & model Groq |
| `OLLAMA_URL`, `OLLAMA_MODEL` | Địa chỉ & model Ollama |
| `VLM_API_KEY` | Nếu đặt, `/api/detect` và `/api/tts` yêu cầu header `X-API-Key` |
| `ALLOWED_ORIGINS` | Danh sách origin CORS, phân tách bằng dấu phẩy |

## 8. Lệnh điều khiển & lệnh MCP thoại

Danh sách đầy đủ lệnh MQTT (`chassis`, `light`, `volume`, `chat_text`, `play`, `schedule_*`, `wifi_*`, `reboot`…) và schema `state`/`ack` xem ở [docs/remote-mqtt-protocol.md](docs/remote-mqtt-protocol.md). Đèn (`light` / `self.lamp.turn_on`) **nhấp nháy** khi bật, chu kỳ mặc định 500 ms (`blink_ms`: 100–5000).

## 9. Bảo mật – không đẩy khoá lên git

- Khoá API/mật khẩu chỉ đặt trong `xiaozhi-vlm/.env` (đã được `.gitignore`); chỉ commit `.env.example`.
- `.gitignore` đã chặn `.env*`, `*.pem`, `*.key`, `*.jks`/`*.keystore`, `local.properties`, `google-services.json`, file cấu hình export (`xiaozhi-config*.json`)…
- Web/Desktop/Android **không lưu** mật khẩu/token nếu không bật *Lưu mật khẩu trên máy này*. Config Share JSON không chứa mật khẩu.
- Nếu lỡ commit khoá: **thu hồi/đổi khoá ngay** rồi mới xoá khỏi lịch sử git.
- Kiểm tra trước khi push: `git status` và `git diff --cached`.

## 10. Xử lý sự cố

| Hiện tượng | Cách xử lý |
|---|---|
| App báo `Robot: Offline` | Kiểm tra prefix, broker, ACL; xem log MQTT ở tab Hệ thống |
| Lệnh bị từ chối `Unauthorized` | Auth Token ở app phải trùng token trên thiết bị |
| Webcam/Vision lỗi CORS | Thêm origin vào `ALLOWED_ORIGINS` (Desktop đóng gói dùng `http://tauri.localhost`) |
| ESP32 không phát được TTS | Dùng IP LAN (nút *Dò IP*), chạy uvicorn `--host 0.0.0.0` |
| Mất Wi-Fi | Giữ BOOT 5 giây hoặc chờ 60 giây để vào hotspot cấu hình |
| `idf.py` không tìm thấy | Chạy lại `export.ps1`/`export.sh` của ESP-IDF ≥ 6.0.1 |

## 11. Tài liệu liên quan

- Thêm board mới: [docs/custom-board.md](docs/custom-board.md)
- Âm thanh: [main/audio/README.md](main/audio/README.md)
- Giao thức: [docs/websocket.md](docs/websocket.md), [docs/mqtt-udp.md](docs/mqtt-udp.md), [docs/mcp-protocol.md](docs/mcp-protocol.md)
- Quy ước code: [docs/code_style.md](docs/code_style.md)
