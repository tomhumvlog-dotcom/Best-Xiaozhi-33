# Image Description API

Dịch vụ FastAPI nhận ảnh qua HTTP, gửi ảnh đến model vision trên Groq hoặc
Ollama và trả về mô tả ngắn gọn bằng tiếng Việt về nội dung ảnh.

## Yêu cầu

- Python 3.10+
- Chọn một backend vision: Groq hoặc Ollama.
- Với Groq, cần API key trong biến môi trường `GROQ_API_KEY`.
- Với Ollama, cần chạy Ollama và tải model vision, mặc định
  `qwen3-vl:2b-instruct`.

## Chạy ứng dụng

```powershell
py -m venv .venv
.\.venv\Scripts\Activate.ps1
pip install -r requirements.txt
uvicorn app.main:app --host 127.0.0.1 --port 8000
```

Chọn backend bằng `MODEL_PROVIDER=groq` hoặc `MODEL_PROVIDER=ollama`
(mặc định `groq`). Với Groq, đặt `GROQ_API_KEY`; model mặc định là
`qwen/qwen3.8-27b`, có thể đổi bằng `GROQ_MODEL`. Với Ollama, có thể cấu hình
`OLLAMA_URL` (mặc định `http://127.0.0.1:11434`) và `OLLAMA_MODEL` (mặc định
`qwen3-vl:2b-instruct`). Cả hai timeout mặc định là 300 giây.

Ví dụ PowerShell chọn backend:

```powershell
# Groq
$env:MODEL_PROVIDER = "groq"
$env:GROQ_API_KEY = "your-groq-api-key"

# Hoặc Ollama
$env:MODEL_PROVIDER = "ollama"
ollama pull qwen3-vl:2b-instruct
```

## API

- `GET /health`: kiểm tra tiến trình API.
- `GET /health/model`: kiểm tra backend và model đang được chọn.
- `GET /health/groq`, `GET /health/ollama`: kiểm tra từng backend riêng.
- `POST /api/detect`: nhận multipart form với trường `image`. Hỗ trợ JPEG, PNG,
  WebP; dung lượng tối đa 10 MB.
- `POST /api/tts`: tạo file âm thanh `.ogg` (Opus 16kHz mono) cho loa XiaoZhi.
- `GET /api/lan-ip`: trả về IP LAN của máy chạy API.
- `GET /docs`: giao diện Swagger để thử API.

## Bảo mật tùy chọn (Khuyên dùng khi chạy `--host 0.0.0.0`)

- `VLM_API_KEY`: nếu đặt giá trị, `/api/detect` và `/api/tts` sẽ yêu cầu header `X-API-Key`.
- `ALLOWED_ORIGINS`: danh sách origin CORS phân tách bằng dấu phẩy (mặc định chỉ cho phép `localhost:1420`, `127.0.0.1:8000`, `null`).

Ví dụ gọi API:

```powershell
curl.exe -X POST "http://127.0.0.1:8000/api/detect" `
  -F "image=@C:\path\to\photo.jpg"
```

Ví dụ kết quả:

```json
{
  "description": "Một chiếc cốc màu trắng đặt trên bàn."
}
```

## Chạy kiểm thử

```powershell
pip install -r requirements-dev.txt
pytest
```
