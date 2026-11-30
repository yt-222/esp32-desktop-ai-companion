#!/usr/bin/env python3
"""Probe the SiliconFlow cloud endpoints with the same shapes the firmware uses.

Checks, in order:
  1. GET  /models                  -> is the key alive, which models exist
  2. POST /audio/transcriptions    -> same multipart layout as cloud_asr()
  3. POST /chat/completions        -> same JSON layout as cloud_chat()
  4. POST /audio/speech            -> same JSON layout as cloud_tts() (pcm 16 kHz)

The key is read from _work/secrets/siliconflow_key.txt and never printed.
"""
from __future__ import annotations

import argparse
import io
import json
import struct
import sys
import time
import wave
from pathlib import Path

import requests

ROOT = Path(__file__).resolve().parents[1] / "_work"
KEY_FILE = ROOT / "secrets" / "siliconflow_key.txt"
BASE = "https://api.siliconflow.cn/v1"

ASR_MODEL = "FunAudioLLM/SenseVoiceSmall"
TTS_MODEL = "FunAudioLLM/CosyVoice2-0.5B"
TTS_VOICE = "FunAudioLLM/CosyVoice2-0.5B:alex"


def load_key() -> str:
    key = KEY_FILE.read_text(encoding="utf-8-sig").strip()
    if not key:
        raise SystemExit(f"empty key file: {KEY_FILE}")
    return key


def pcm_to_wav(pcm: bytes, path: Path, rate: int = 16000) -> int:
    with wave.open(str(path), "wb") as fh:
        fh.setnchannels(1)
        fh.setsampwidth(2)
        fh.setframerate(rate)
        fh.writeframes(pcm)
    return len(pcm) // 2


def read_wav(path: Path) -> tuple[bytes, int, int]:
    with wave.open(str(path), "rb") as fh:
        frames = fh.getnframes()
        rate = fh.getframerate()
        channels = fh.getnchannels()
        width = fh.getsampwidth()
        data = fh.readframes(frames)
    return data, rate, width * 8 * channels


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--wav", default=str(ROOT / "captures" / "tts-test-16k.wav"))
    ap.add_argument("--llm", default="Qwen/Qwen3-8B")
    ap.add_argument("--skip-list", action="store_true")
    args = ap.parse_args()

    key = load_key()
    headers = {"Authorization": f"Bearer {key}"}
    session = requests.Session()
    session.headers.update(headers)

    if not args.skip_list:
        t0 = time.time()
        r = session.get(f"{BASE}/models", timeout=30)
        dt = (time.time() - t0) * 1000
        print(f"[1] GET /models -> {r.status_code} in {dt:.0f} ms")
        if r.status_code == 200:
            ids = [m.get("id", "?") for m in r.json().get("data", [])]
            print(f"    {len(ids)} models")
            for want in ("SenseVoice", "CosyVoice", "Qwen3", "GLM", "DeepSeek"):
                hits = [i for i in ids if want.lower() in i.lower()]
                if hits:
                    print(f"    {want}: {', '.join(hits[:6])}")
            Path(ROOT / "captures" / "sf-models.json").write_text(
                json.dumps(ids, ensure_ascii=False, indent=1), encoding="utf-8")
        else:
            print("    body:", r.text[:300])

    pcm, rate, bits = read_wav(Path(args.wav))
    print(f"[2] ASR source {args.wav}: {rate} Hz {bits} bit, {len(pcm)} PCM bytes")
    t0 = time.time()
    r = session.post(
        f"{BASE}/audio/transcriptions",
        files={"file": ("speech.wav", Path(args.wav).read_bytes(), "audio/wav")},
        data={"model": ASR_MODEL},
        timeout=120,
    )
    dt = (time.time() - t0) * 1000
    print(f"    POST /audio/transcriptions -> {r.status_code} in {dt:.0f} ms")
    print("    body:", r.text[:300])
    heard = r.json().get("text", "") if r.status_code == 200 else ""

    if heard:
        body = {
            "model": args.llm,
            "messages": [
                {"role": "system",
                 "content": "你是桌面语音陪伴机器人“小诺”，住在用户桌上。用中文口语回答，"
                            "像朋友聊天，1-2 句话说重点，不要列条目、不要客套、不要卖萌过头。"},
                {"role": "user", "content": heard},
            ],
            "max_tokens": 160,
            "temperature": 0.7,
        }
        t0 = time.time()
        r = session.post(f"{BASE}/chat/completions", json=body, timeout=120)
        dt = (time.time() - t0) * 1000
        print(f"[3] POST /chat/completions ({args.llm}) -> {r.status_code} in {dt:.0f} ms")
        reply = ""
        if r.status_code == 200:
            data = r.json()
            reply = data["choices"][0]["message"]["content"]
            usage = data.get("usage", {})
            print(f"    usage: {usage}")
            print(f"    reply: {reply}")
        else:
            print("    body:", r.text[:300])

        if reply:
            body = {
                "model": TTS_MODEL,
                "input": reply,
                "voice": TTS_VOICE,
                "response_format": "pcm",
                "sample_rate": 16000,
                "stream": True,
            }
            t0 = time.time()
            r = session.post(f"{BASE}/audio/speech", json=body, timeout=120,
                             stream=True)
            dt = (time.time() - t0) * 1000
            print(f"[4] POST /audio/speech -> {r.status_code} in {dt:.0f} ms "
                  f"ctype={r.headers.get('Content-Type')}")
            if r.status_code == 200:
                chunks = []
                first = None
                for chunk in r.iter_content(chunk_size=1024):
                    if not chunk:
                        continue
                    if first is None:
                        first = time.time() - t0
                    chunks.append(chunk)
                pcm_out = b"".join(chunks)
                out = Path(ROOT / "captures" / "sf-reply-16k.wav")
                frames = pcm_to_wav(pcm_out, out)
                print(f"    bytes={len(pcm_out)} frames={frames} "
                      f"dur={frames / 16000:.2f} s first_chunk={first * 1000:.0f} ms")
                print(f"    saved: {out}")
            else:
                print("    body:", r.text[:300])
    return 0


if __name__ == "__main__":
    sys.exit(main())
