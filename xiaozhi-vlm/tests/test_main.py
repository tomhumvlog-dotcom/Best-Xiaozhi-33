import asyncio
import base64
from io import BytesIO
from types import SimpleNamespace

import httpx
import pytest
from fastapi import HTTPException
from fastapi.testclient import TestClient
from groq import RateLimitError
from PIL import Image

from app import main


client = TestClient(main.app)


def make_png() -> bytes:
    image = Image.new("RGB", (4, 4), color="white")
    output = BytesIO()
    image.save(output, format="PNG")
    return output.getvalue()


def test_health():
    response = client.get("/health")

    assert response.status_code == 200
    assert response.json() == {"status": "ok"}


def test_detect_rejects_non_image():
    response = client.post(
        "/api/detect",
        files={"image": ("notes.txt", b"not an image", "text/plain")},
    )

    assert response.status_code == 415


def test_detect_rejects_corrupt_image():
    response = client.post(
        "/api/detect",
        files={"image": ("broken.png", b"not a png", "image/png")},
    )

    assert response.status_code == 400


def test_detect_returns_model_response(monkeypatch):
    async def fake_call_model(
        image_data: bytes, media_type: str
    ) -> main.ImageDescriptionResponse:
        assert image_data == make_png()
        assert media_type == "image/png"
        return main.ImageDescriptionResponse(description="A cup on a table.")

    monkeypatch.setattr(main, "_call_model", fake_call_model)
    response = client.post(
        "/api/detect",
        files={"image": ("photo.png", make_png(), "image/png")},
    )

    assert response.status_code == 200
    assert response.json() == {"description": "A cup on a table."}


def test_call_groq_sends_image_and_returns_description(monkeypatch):
    image_data = make_png()
    captured = {}
    response_content = "A small white image."

    class FakeGroqClient:
        def __init__(self, **kwargs):
            captured["client"] = kwargs

        async def __aenter__(self):
            return self

        async def __aexit__(self, exc_type, exc_value, traceback):
            return exc_type is None and exc_value is None and traceback is None

        class chat:
            class completions:
                @staticmethod
                async def create(**kwargs):
                    captured["request"] = kwargs
                    return SimpleNamespace(
                        choices=[
                            SimpleNamespace(
                                message=SimpleNamespace(content=response_content)
                            )
                        ]
                    )

    monkeypatch.setenv("GROQ_API_KEY", "test-key")
    monkeypatch.setattr(main, "MODEL_PROVIDER", "groq")
    monkeypatch.setattr(main, "AsyncGroq", FakeGroqClient)

    response = client.post(
        "/api/detect",
        files={"image": ("photo.png", image_data, "image/png")},
    )

    assert response.status_code == 200
    assert response.json() == {"description": response_content}
    assert captured["client"] == {
        "api_key": "test-key",
        "timeout": main.GROQ_TIMEOUT_SECONDS,
    }
    assert captured["request"]["model"] == main.GROQ_MODEL
    assert captured["request"]["reasoning_effort"] == "none"
    assert captured["request"]["max_completion_tokens"] == 64
    assert "response_format" not in captured["request"]
    assert "bằng tiếng Việt" in captured["request"]["messages"][0]["content"][0]["text"]
    content = captured["request"]["messages"][0]["content"]
    assert content[1]["image_url"]["url"] == (
        f"data:image/png;base64,{base64.b64encode(image_data).decode('ascii')}"
    )


def test_call_groq_preserves_rate_limit_status(monkeypatch):
    body = {"error": {"message": "Output token limit reached."}}
    request = httpx.Request("POST", "https://api.groq.com/openai/v1/chat/completions")
    response = httpx.Response(429, request=request, json=body)
    rate_limit_error = RateLimitError(
        "Rate limit exceeded",
        response=response,
        body=body,
    )

    class FakeCompletions:
        async def create(self, **kwargs):
            raise rate_limit_error

    class FakeGroqClient:
        chat = SimpleNamespace(completions=FakeCompletions())

        async def __aenter__(self):
            return self

        async def __aexit__(self, exc_type, exc_value, traceback):
            return exc_type is None and exc_value is None and traceback is None

    monkeypatch.setattr(main, "_create_groq_client", FakeGroqClient)

    with pytest.raises(HTTPException) as exc_info:
        asyncio.run(main._call_groq(make_png(), "image/png"))

    assert exc_info.value.status_code == 429
    assert "Output token limit reached." in exc_info.value.detail


def test_groq_health_checks_model_availability(monkeypatch):
    class FakeGroqClient:
        def __init__(self, **kwargs):
            assert kwargs == {
                "api_key": "test-key",
                "timeout": main.GROQ_TIMEOUT_SECONDS,
            }

        async def __aenter__(self):
            return self

        async def __aexit__(self, exc_type, exc_value, traceback):
            return exc_type is None and exc_value is None and traceback is None

        class models:
            @staticmethod
            async def list():
                return SimpleNamespace(
                    data=[SimpleNamespace(id=main.GROQ_MODEL)]
                )

    monkeypatch.setenv("GROQ_API_KEY", "test-key")
    monkeypatch.setattr(main, "MODEL_PROVIDER", "groq")
    monkeypatch.setattr(main, "AsyncGroq", FakeGroqClient)

    response = client.get("/health/groq")

    assert response.status_code == 200
    assert response.json() == {"status": "ok", "model": main.GROQ_MODEL}


def test_detect_uses_ollama_when_selected(monkeypatch):
    async def fake_call_ollama(image_data: bytes) -> main.ImageDescriptionResponse:
        assert image_data == make_png()
        return main.ImageDescriptionResponse(description="A clear blue sky.")

    monkeypatch.setattr(main, "MODEL_PROVIDER", "ollama")
    monkeypatch.setattr(main, "_call_ollama", fake_call_ollama)

    response = client.post(
        "/api/detect",
        files={"image": ("photo.png", make_png(), "image/png")},
    )

    assert response.status_code == 200
    assert response.json() == {"description": "A clear blue sky."}


def test_call_ollama_returns_plain_text_description(monkeypatch):
    captured = {}

    class FakeResponse:
        def raise_for_status(self):
            return None

        def json(self):
            return {"message": {"content": " A red car on a street. "}}

    class FakeAsyncClient:
        def __init__(self, **kwargs):
            captured["timeout"] = kwargs["timeout"]

        async def __aenter__(self):
            return self

        async def __aexit__(self, exc_type, exc_value, traceback):
            return exc_type is None and exc_value is None and traceback is None

        async def post(self, url, json):
            captured["url"] = url
            captured["payload"] = json
            return FakeResponse()

    monkeypatch.setattr(main.httpx, "AsyncClient", FakeAsyncClient)

    result = asyncio.run(main._call_ollama(make_png()))

    assert result.description == "A red car on a street."
    assert captured["payload"]["model"] == main.OLLAMA_MODEL
    assert captured["payload"]["think"] is False
    assert "format" not in captured["payload"]
    assert "bằng tiếng Việt" in captured["payload"]["messages"][0]["content"]


def test_call_ollama_reports_truncated_thinking(monkeypatch):
    class FakeResponse:
        def raise_for_status(self):
            return None

        def json(self):
            return {
                "message": {"content": "", "thinking": "reasoning trace"},
                "done_reason": "length",
            }

    class FakeAsyncClient:
        def __init__(self, **kwargs):
            pass

        async def __aenter__(self):
            return self

        async def __aexit__(self, exc_type, exc_value, traceback):
            return exc_type is None and exc_value is None and traceback is None

        async def post(self, url, json):
            return FakeResponse()

    monkeypatch.setattr(main.httpx, "AsyncClient", FakeAsyncClient)

    with pytest.raises(HTTPException) as exc_info:
        asyncio.run(main._call_ollama(make_png()))

    assert exc_info.value.status_code == 502
    assert "qwen3-vl:2b-instruct" in exc_info.value.detail


def test_model_health_uses_selected_ollama(monkeypatch):
    async def fake_ollama_health() -> dict[str, str]:
        return {"status": "ok", "model": main.OLLAMA_MODEL}

    monkeypatch.setattr(main, "MODEL_PROVIDER", "ollama")
    monkeypatch.setattr(main, "_ollama_health", fake_ollama_health)

    response = client.get("/health/model")

    assert response.status_code == 200
    assert response.json() == {"status": "ok", "model": main.OLLAMA_MODEL}


def test_detect_enforces_api_key_when_configured(monkeypatch):
    monkeypatch.setenv("VLM_API_KEY", "secret-123")

    missing = client.post(
        "/api/detect",
        files={"image": ("photo.png", make_png(), "image/png")},
    )
    assert missing.status_code == 401

    wrong = client.post(
        "/api/detect",
        headers={"X-API-Key": "wrong"},
        files={"image": ("photo.png", make_png(), "image/png")},
    )
    assert wrong.status_code == 401

    async def fake_call_model(
        image_data: bytes, media_type: str
    ) -> main.ImageDescriptionResponse:
        return main.ImageDescriptionResponse(description="OK")

    monkeypatch.setattr(main, "_call_model", fake_call_model)
    ok = client.post(
        "/api/detect",
        headers={"X-API-Key": "secret-123"},
        files={"image": ("photo.png", make_png(), "image/png")},
    )
    assert ok.status_code == 200
    assert ok.json() == {"description": "OK"}
