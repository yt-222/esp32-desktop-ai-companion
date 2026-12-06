"""Audition the SiliconFlow TTS voices on one Chinese sentence.

Writes one wav per voice into _work/captures/voice-audition/ and prints the
status, latency, F0/rate stats so the most natural voice can be picked.
"""

import json
import pathlib
import sys
import time
import wave

import numpy as np
import requests

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from voice_compare import f0_track, segments  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[1]
KEY = (ROOT / "_work" / "secrets" / "siliconflow_key.txt").read_text(encoding="utf-8-sig").strip()
BASE = "https://api.siliconflow.cn/v1"
MODEL = "FunAudioLLM/CosyVoice2-0.5B"
TEXT = "我刚从外面回来，今天天气真好，适合出去走走，你想一起吗？"
VOICES = ["anna", "bella", "claire", "diana", "alex", "david", "emily", "hannah", "luna"]


def synth(voice):
    payload = {
        "model": MODEL,
        "input": TEXT,
        "voice": f"{MODEL}:{voice}",
        "response_format": "wav",
        "sample_rate": 16000,
        "speed": 1.0,
        "stream": False,
    }
    t0 = time.time()
    r = requests.post(f"{BASE}/audio/speech", json=payload, timeout=60,
                      headers={"Authorization": f"Bearer {KEY}",
                               "Content-Type": "application/json"})
    ms = (time.time() - t0) * 1000
    return r, ms


def stats(path):
    with wave.open(str(path), "rb") as w:
        rate = w.getframerate()
        x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float32)
    segs = segments(x, rate)
    speech = sum(b - a for a, b in segs)
    f0 = f0_track(x, rate)
    rms = np.sqrt(np.mean(x ** 2))
    return dict(dur=len(x) / rate, speech=speech, f0=float(f0.mean()) if len(f0) else 0,
                f0_std=float(f0.std()) if len(f0) else 0,
                rms=float(20 * np.log10(max(rms, 1) / 32768)))


if __name__ == "__main__":
    out = ROOT / "_work" / "captures" / "voice-audition"
    out.mkdir(parents=True, exist_ok=True)
    for v in VOICES:
        try:
            r, ms = synth(v)
        except Exception as e:  # noqa: BLE001
            print(f"{v:8s} request failed: {e}")
            continue
        if r.status_code != 200:
            body = r.text[:120].replace("\n", " ")
            print(f"{v:8s} HTTP {r.status_code} {body}")
            continue
        p = out / f"tts-{v}.wav"
        p.write_bytes(r.content)
        s = stats(p)
        print(f"{v:8s} {ms:6.0f} ms | {len(r.content):6d} B | {s['dur']:.2f} s | "
              f"speech {s['speech']:.2f} s | F0 {s['f0']:.0f}±{s['f0_std']:.0f} Hz | "
              f"{s['rms']:.1f} dBFS")
