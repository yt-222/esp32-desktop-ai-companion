#!/usr/bin/env python3
"""Compare ASR accuracy/latency at 16 kHz vs 8 kHz on captured user audio.

Uses the same Qwen/Qwen3-ASR-1.7B model the firmware uses, and reports upload
size, API latency and transcript for both sample rates.
"""
from __future__ import annotations

import argparse
import io
import time
import wave
from pathlib import Path

import requests

ROOT = Path(__file__).resolve().parents[1] / "_work"
KEY_FILE = ROOT / "secrets" / "siliconflow_key.txt"
BASE = "https://api.siliconflow.cn/v1"
MODEL = "Qwen/Qwen3-ASR-1.7B"


def downsample(data: bytes) -> bytes:
    out = bytearray()
    for i in range(0, len(data) - 3, 4):
        a = int.from_bytes(data[i:i + 2], "little", signed=True)
        b = int.from_bytes(data[i + 2:i + 4], "little", signed=True)
        out += int((a + b) / 2).to_bytes(2, "little", signed=True)
    return bytes(out)


def transcribe(key: str, pcm: bytes, rate: int) -> tuple[str, int, int]:
    buf = io.BytesIO()
    with wave.open(buf, "wb") as fh:
        fh.setnchannels(1)
        fh.setsampwidth(2)
        fh.setframerate(rate)
        fh.writeframes(pcm)
    payload = buf.getvalue()
    t0 = time.time()
    r = requests.post(
        BASE + "/audio/transcriptions",
        headers={"Authorization": "Bearer " + key},
        files={"file": ("a.wav", payload, "audio/wav")},
        data={"model": MODEL},
        timeout=60,
    )
    ms = int((time.time() - t0) * 1000)
    r.raise_for_status()
    return r.json().get("text", ""), ms, len(payload)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("wavs", nargs="+")
    args = ap.parse_args()
    key = KEY_FILE.read_text(encoding="utf-8-sig").strip()

    for path in args.wavs:
        with wave.open(path, "rb") as fh:
            rate = fh.getframerate()
            data = fh.readframes(fh.getnframes())
        print("\n==", Path(path).name, "%.2fs" % (len(data) / 2 / rate))
        t16, ms16, n16 = transcribe(key, data, rate)
        print("  16k %6d B %5d ms  %s" % (n16, ms16, t16))
        if rate >= 16000:
            d8 = downsample(data)
            t8, ms8, n8 = transcribe(key, d8, 8000)
            print("   8k %6d B %5d ms  %s" % (n8, ms8, t8))
            print("   same=%s" % (t16.strip() == t8.strip()))


if __name__ == "__main__":
    main()
