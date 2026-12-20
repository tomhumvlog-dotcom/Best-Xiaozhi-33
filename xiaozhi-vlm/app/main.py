import asyncio
import base64
import hmac
import os
import re
import shutil
import socket
import tempfile
import uuid
from io import BytesIO
from pathlib import Path
from typing import Annotated

import httpx
from fastapi import FastAPI, File, HTTPException, Request, UploadFile
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import FileResponse
from groq import APIConnectionError, APIStatusError, APITimeoutError, AsyncGroq
from PIL import Image, UnidentifiedImageError
from pydantic import BaseModel


MODEL_PROVIDER = os.getenv("MODEL_PROVIDER", "groq").strip().lower()
OLLAMA_URL = os.getenv("OLLAMA_URL", "http://127.0.0.1:11434").rstrip("/")
OLLAMA_MODEL = os.getenv("OLLAMA_MODEL", "qwen3-vl:2b-instruct")
OLLAMA_TIMEOUT_SECONDS = float(os.getenv("OLLAMA_TIMEOUT_SECONDS", "300"))
GROQ_MODEL = os.getenv("GROQ_MODEL", "qwen/qwen3.8-27b")
GROQ_TIMEOUT_SECONDS = float(os.getenv("GROQ_TIMEOUT_SECONDS", "300"))
TTS_VOICE = os.getenv("TTS_VOICE", "vi-VN-HoaiMyNeural")
ALLOWED_ORIGINS = [
    origin.strip()
    for origin in os.getenv(
        "ALLOWED_ORIGINS",
        "http://127.0.0.1:1420,http://localhost:1420,http://127.0.0.1:8000,http://localhost:8000,"
        "http://tauri.localhost,https://tauri.localhost,tauri://localhost,null",
    ).split(",")
    if origin.strip()
]
TTS_MAX_TEXT_CHARS = 500
TTS_AUDIO_DIR = Path(tempfile.gettempdir()) / "xiaozhi_vl_audio"
TTS_AUDIO_DIR.mkdir(parents=True, exist_ok=True)
TTS_MAX_CACHED_FILES = 30
AUDIO_ID_PATTERN = re.compile(r"^[a-f0-9]{16}$")
MAX_IMAGE_BYTES = 10 * 1024 * 1024
MAX_IMAGE_PIXELS = 25_000_000
ALLOWED_IMAGE_FORMATS = {"JPEG", "PNG", "WEBP"}
IMAGE_MEDIA_TYPES = {"JPEG": "image/jpeg", "PNG": "image/png", "WEBP": "image/webp"}
IMAGE_DESCRIPTION_PROMPT = (
    "Hãy mô tả bức ảnh bằng tiếng Việt trong một câu ngắn, tối đa 25 từ. "
    "Chỉ nêu nội dung chính nhìn thấy rõ. Không liệt kê hay phân tích từng vật thể, "
    "không thêm nhận xét hoặc định dạng."
)


class ImageDescriptionResponse(BaseModel):
    description: str


class TtsRequest(BaseModel):
    text: str
    voice: str | None = None


class TtsResponse(BaseModel):
    id: str
    filename: str
    path: str
    url: str


app = FastAPI(
    title="Image Description API",
    description="Generate concise image descriptions using Groq or Ollama vision models.",
    version="1.0.0",
)

app.add_middleware(
    CORSMiddleware,
    allow_origins=ALLOWED_ORIGINS,
    allow_credentials=False,
    allow_methods=["GET", "POST", "OPTIONS"],
    allow_headers=["Content-Type", "X-API-Key"],
)


def _require_api_key(request: Request) -> None:
    expected = os.getenv("VLM_API_KEY", "").strip()
    if not expected:
        return
    provided = request.headers.get("X-API-Key", "")
    if not hmac.compare_digest(provided, expected):
        raise HTTPException(status_code=401, detail="Invalid or missing X-API-Key header")


def _validate_image(data: bytes, content_type: str | None) -> str:
    if not data:
        raise HTTPException(status_code=400, detail="Uploaded image is empty")
    if content_type and not content_type.startswith("image/"):
        raise HTTPException(status_code=415, detail="Upload must be an image")

    try:
        with Image.open(BytesIO(data)) as image:
            if image.format not in ALLOWED_IMAGE_FORMATS:
                raise HTTPException(
                    status_code=415,
                    detail="Supported image formats are JPEG, PNG, and WebP",
                )
            if image.width * image.height > MAX_IMAGE_PIXELS:
                raise HTTPException(status_code=413, detail="Image dimensions are too large")
            media_type = IMAGE_MEDIA_TYPES[image.format]
            image.verify()
    except UnidentifiedImageError as exc:
        raise HTTPException(status_code=400, detail="Uploaded file is not a valid image") from exc
    except OSError as exc:
        raise HTTPException(status_code=400, detail="Uploaded image is invalid or corrupted") from exc
    except Image.DecompressionBombError as exc:
        raise HTTPException(status_code=413, detail="Image dimensions are too large") from exc

    return media_type


def _create_groq_client() -> AsyncGroq:
    api_key = os.getenv("GROQ_API_KEY")
    if not api_key or not api_key.strip():
        raise HTTPException(status_code=503, detail="GROQ_API_KEY is not configured")
    return AsyncGroq(api_key=api_key, timeout=GROQ_TIMEOUT_SECONDS)


def _configured_provider() -> str:
    if MODEL_PROVIDER not in {"groq", "ollama"}:
        raise HTTPException(
            status_code=500,
            detail="MODEL_PROVIDER must be either 'groq' or 'ollama'",
        )
    return MODEL_PROVIDER


def _description_response(content: object, provider: str) -> ImageDescriptionResponse:
    if not isinstance(content, str) or not content.strip():
        raise HTTPException(
            status_code=502,
            detail=f"{provider} returned an empty image description",
        )
    return ImageDescriptionResponse(description=content.strip())


async def _call_groq(image_data: bytes, media_type: str) -> ImageDescriptionResponse:
    try:
        async with _create_groq_client() as client:
            completion = await client.chat.completions.create(
                model=GROQ_MODEL,
                messages=[
                    {
                        "role": "user",
                        "content": [
                            {"type": "text", "text": IMAGE_DESCRIPTION_PROMPT},
                            {
                                "type": "image_url",
                                "image_url": {
                                    "url": (
                                        f"data:{media_type};base64,"
                                        f"{base64.b64encode(image_data).decode('ascii')}"
                                    )
                                },
                            },
                        ],
                    }
                ],
                temperature=0,
                reasoning_effort="none",
                max_completion_tokens=64,
            )
    except APITimeoutError as exc:
        raise HTTPException(status_code=504, detail="Groq request timed out") from exc
    except APIConnectionError as exc:
        raise HTTPException(status_code=503, detail="Could not connect to Groq") from exc
    except APIStatusError as exc:
        detail = "Groq rejected the request"
        if isinstance(exc.body, dict):
            error = exc.body.get("error")
            if isinstance(error, dict):
                message = error.get("message")
                if isinstance(message, str) and message:
                    detail = message[:500]
        raise HTTPException(
            status_code=429 if exc.status_code == 429 else 502,
            detail=f"Groq returned HTTP {exc.status_code}: {detail}",
        ) from exc

    try:
        content = completion.choices[0].message.content
        return _description_response(content, "Groq")
    except (AttributeError, IndexError, TypeError) as exc:
        raise HTTPException(
            status_code=502,
            detail="Groq returned an invalid image-description response",
        ) from exc


async def _call_ollama(image_data: bytes) -> ImageDescriptionResponse:
    payload = {
        "model": OLLAMA_MODEL,
        "stream": False,
        "think": False,
        "messages": [
            {
                "role": "user",
                "content": IMAGE_DESCRIPTION_PROMPT,
                "images": [base64.b64encode(image_data).decode("ascii")],
            }
        ],
        "options": {"temperature": 0, "num_predict": 80},
    }

    try:
        async with httpx.AsyncClient(timeout=OLLAMA_TIMEOUT_SECONDS) as client:
            response = await client.post(f"{OLLAMA_URL}/api/chat", json=payload)
            response.raise_for_status()
    except httpx.TimeoutException as exc:
        raise HTTPException(status_code=504, detail="Ollama request timed out") from exc
    except httpx.RequestError as exc:
        raise HTTPException(
            status_code=503,
            detail=f"Could not connect to Ollama at {OLLAMA_URL}",
        ) from exc
    except httpx.HTTPStatusError as exc:
        raise HTTPException(
            status_code=502,
            detail=f"Ollama returned HTTP {exc.response.status_code}",
        ) from exc

    try:
        payload = response.json()
        if not isinstance(payload, dict) or not isinstance(payload.get("message"), dict):
            raise ValueError("Ollama returned an invalid response")
        message = payload["message"]
        content = message.get("content")
        if (
            not isinstance(content, str) or not content.strip()
        ) and payload.get("done_reason") == "length" and message.get("thinking"):
            raise HTTPException(
                status_code=502,
                detail=(
                    "Ollama reached its output limit while reasoning. "
                    "Use an instruct model such as 'qwen3-vl:2b-instruct'."
                ),
            )
        return _description_response(content, "Ollama")
    except (KeyError, TypeError, ValueError) as exc:
        raise HTTPException(
            status_code=502,
            detail="Ollama returned an invalid image-description response",
        ) from exc


async def _call_model(image_data: bytes, media_type: str) -> ImageDescriptionResponse:
    provider = _configured_provider()
    if provider == "groq":
        return await _call_groq(image_data, media_type)
    return await _call_ollama(image_data)


@app.get("/health")
async def health() -> dict[str, str]:
    return {"status": "ok"}


async def _groq_health() -> dict[str, str]:
    try:
        async with _create_groq_client() as client:
            response = await client.models.list()
    except APITimeoutError as exc:
        raise HTTPException(status_code=504, detail="Groq health check timed out") from exc
    except APIConnectionError as exc:
        raise HTTPException(status_code=503, detail="Could not connect to Groq") from exc
    except APIStatusError as exc:
        raise HTTPException(
            status_code=502,
            detail=f"Groq returned HTTP {exc.status_code}",
        ) from exc

    available_models = {model.id for model in response.data}
    if GROQ_MODEL not in available_models:
        raise HTTPException(
            status_code=503,
            detail=f"Model '{GROQ_MODEL}' is not available in Groq",
        )
    return {"status": "ok", "model": GROQ_MODEL}


async def _ollama_health() -> dict[str, str]:
    try:
        async with httpx.AsyncClient(timeout=5) as client:
            response = await client.get(f"{OLLAMA_URL}/api/tags")
            response.raise_for_status()
            payload = response.json()
    except httpx.TimeoutException as exc:
        raise HTTPException(status_code=504, detail="Ollama health check timed out") from exc
    except httpx.RequestError as exc:
        raise HTTPException(
            status_code=503,
            detail=f"Could not connect to Ollama at {OLLAMA_URL}",
        ) from exc
    except (httpx.HTTPStatusError, ValueError) as exc:
        raise HTTPException(status_code=502, detail="Ollama health check failed") from exc

    if not isinstance(payload, dict) or not isinstance(payload.get("models"), list):
        raise HTTPException(status_code=502, detail="Ollama returned an invalid health response")

    available_models = {
        model_name
        for model in payload["models"]
        if isinstance(model, dict)
        for model_name in (model.get("name"), model.get("model"))
        if isinstance(model_name, str)
    }
    if OLLAMA_MODEL not in available_models:
        raise HTTPException(
            status_code=503,
            detail=f"Model '{OLLAMA_MODEL}' is not available in Ollama",
        )
    return {"status": "ok", "model": OLLAMA_MODEL}


@app.get("/health/groq")
async def groq_health() -> dict[str, str]:
    return await _groq_health()


@app.get("/health/ollama")
async def ollama_health() -> dict[str, str]:
    return await _ollama_health()


@app.get("/health/model")
async def model_health() -> dict[str, str]:
    if _configured_provider() == "groq":
        return await _groq_health()
    return await _ollama_health()


@app.post("/api/detect", response_model=ImageDescriptionResponse)
async def describe_image(
    request: Request,
    image: Annotated[UploadFile, File(description="JPEG, PNG, or WebP image")],
) -> ImageDescriptionResponse:
    _require_api_key(request)
    image_data = await image.read(MAX_IMAGE_BYTES + 1)
    if len(image_data) > MAX_IMAGE_BYTES:
        raise HTTPException(status_code=413, detail="Image must be 10 MB or smaller")

    media_type = _validate_image(image_data, image.content_type)
    return await _call_model(image_data, media_type)


def _detect_lan_ip() -> str:
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.connect(("8.8.8.8", 80))
            return sock.getsockname()[0]
    except OSError:
        return "127.0.0.1"


def _cleanup_old_audio() -> None:
    files = sorted(
        TTS_AUDIO_DIR.glob("*.ogg"),
        key=lambda p: p.stat().st_mtime,
        reverse=True,
    )
    for old_file in files[TTS_MAX_CACHED_FILES:]:
        try:
            old_file.unlink(missing_ok=True)
        except OSError:
            pass


@app.get("/api/lan-ip")
async def lan_ip() -> dict[str, str]:
    return {"ip": _detect_lan_ip()}


@app.post("/api/tts", response_model=TtsResponse)
async def text_to_speech(body: TtsRequest, request: Request) -> TtsResponse:
    _require_api_key(request)
    text = body.text.strip()
    if not text:
        raise HTTPException(status_code=400, detail="TTS text is empty")
    if len(text) > TTS_MAX_TEXT_CHARS:
        raise HTTPException(
            status_code=400,
            detail=f"TTS text must be {TTS_MAX_TEXT_CHARS} characters or shorter",
        )

    ffmpeg_bin = shutil.which("ffmpeg")
    if not ffmpeg_bin:
        raise HTTPException(status_code=503, detail="ffmpeg is not installed on the server")

    voice = (body.voice or TTS_VOICE).strip() or TTS_VOICE
    audio_id = uuid.uuid4().hex[:16]
    mp3_path = TTS_AUDIO_DIR / f"{audio_id}.mp3"
    ogg_path = TTS_AUDIO_DIR / f"{audio_id}.ogg"

    def _generate_gtts(tts_text: str, out_path: Path) -> None:
        from gtts import gTTS

        gTTS(text=tts_text, lang="vi").save(str(out_path))

    try:
        generated = False
        edge_error: Exception | None = None

        if voice.lower() != "gtts":
            try:
                import edge_tts

                communicate = edge_tts.Communicate(text=text, voice=voice)
                await communicate.save(str(mp3_path))
                if mp3_path.exists() and mp3_path.stat().st_size > 0:
                    generated = True
            except Exception as exc:
                edge_error = exc
                mp3_path.unlink(missing_ok=True)

        if not generated:
            try:
                await asyncio.to_thread(_generate_gtts, text, mp3_path)
                generated = mp3_path.exists() and mp3_path.stat().st_size > 0
            except Exception as gtts_exc:
                detail = f"gTTS failed: {gtts_exc}"
                if edge_error is not None:
                    detail = f"edge-tts failed ({edge_error}); {detail}"
                raise HTTPException(status_code=502, detail=detail) from gtts_exc

        if not generated:
            raise HTTPException(status_code=502, detail="TTS produced an empty audio file")

        process = await asyncio.create_subprocess_exec(
            ffmpeg_bin,
            "-y",
            "-i",
            str(mp3_path),
            "-vn",
            "-c:a",
            "libopus",
            "-ar",
            "16000",
            "-ac",
            "1",
            "-b:a",
            "32k",
            "-application",
            "voip",
            str(ogg_path),
            stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.PIPE,
        )
        _, stderr = await process.communicate()
        if process.returncode != 0 or not ogg_path.exists():
            raise HTTPException(
                status_code=502,
                detail=f"ffmpeg conversion failed: {stderr.decode('utf-8', errors='ignore')[:200]}",
            )
    except HTTPException:
        ogg_path.unlink(missing_ok=True)
        raise
    except Exception as exc:
        ogg_path.unlink(missing_ok=True)
        raise HTTPException(status_code=502, detail=f"TTS generation failed: {exc}") from exc
    finally:
        mp3_path.unlink(missing_ok=True)

    _cleanup_old_audio()
    filename = f"{audio_id}.ogg"
    audio_path = f"/api/audio/{filename}"
    base_url = str(request.base_url).rstrip("/")
    return TtsResponse(id=audio_id, filename=filename, path=audio_path, url=f"{base_url}{audio_path}")


@app.get("/api/audio/{audio_id}.ogg")
async def get_tts_audio(audio_id: str) -> FileResponse:
    if not AUDIO_ID_PATTERN.match(audio_id):
        raise HTTPException(status_code=400, detail="Invalid audio id")
    ogg_path = TTS_AUDIO_DIR / f"{audio_id}.ogg"
    if not ogg_path.exists():
        raise HTTPException(status_code=404, detail="Audio file not found")
    return FileResponse(path=ogg_path, media_type="audio/ogg", filename=f"{audio_id}.ogg")
