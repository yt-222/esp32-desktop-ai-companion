"""Probe SiliconFlow TTS voices: which names are valid, and how they sound.

Writes one wav per valid voice plus a summary table (F0 mean/std, speech
rate, loudness) so we can compare against the reference video's voice.
"""

import io
import json
import os
import struct
import sys
import time
import wave

import numpy as np
import requests

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEY_PATH = os.path.join(ROOT, "_work", "secrets", "siliconflow_key.txt")
BASE = "https://api.siliconflow.cn/v1"
MODEL = "FunAudioLLM/CosyVoice2-0.5B"
OUT = os.path.join(os.environ.get("TEMP", "."), "voice-probe")

TEXT = (
    "小诺同学，今天天气不错呀，要不要一起出去走走？"
    "我刚刚看到一个特别有意思的事情，想讲给你听。"
)

CANDIDATES = [
    "anna", "bella", "claire", "diana", "alex", "david",
    "emily", "hannah", "luna", "stella", "sarah", "mia",
    "coco", "xiaoxiao", "yunxi", "zhiyan", "中文女", "中文男",
]


def key():
    with io.open(KEY_PATH, encoding="utf-8-sig") as fh:
        return fh.read().strip()


def synth(voice, out_path):
    body = {
        "model": MODEL,
        "input": TEXT,
        "voice": "%s:%s" % (MODEL, voice),
        "response_format": "wav",
        "sample_rate": 16000,
    }
    t0 = time.time()
    resp = requests.post(
        BASE + "/audio/speech",
        headers={"Authorization": "Bearer " + key()},
        json=body,
        timeout=60,
    )
    first = time.time() - t0
    if resp.status_code != 200:
        return None, first, resp.text[:120]
    with open(out_path, "wb") as fh:
        fh.write(resp.content)
    return first, time.time() - t0 - first, None


def stats(path):
    with wave.open(path, "rb") as wf:
        rate = wf.getframerate()
        data = np.frombuffer(wf.readframes(wf.getnframes()), dtype=np.int16)
    x = data.astype(np.float32) / 32768.0
    peak = float(np.max(np.abs(x))) if x.size else 0.0
    rms = float(np.sqrt(np.mean(x * x))) if x.size else 0.0

    # 20 ms frames: voiced ratio + crude F0 by autocorrelation on voiced frames
    n = int(rate * 0.02)
    f0s = []
    voiced = 0
    total = 0
    for start in range(0, len(x) - n, n):
        frame = x[start:start + n]
        total += 1
        if float(np.sqrt(np.mean(frame * frame))) < 0.01:
            continue
        voiced += 1
        if len(f0s) > 400:
            continue
        corr = np.correlate(frame, frame, mode="full")[n - 1:]
        lo, hi = int(rate / 400), int(rate / 70)
        if hi >= len(corr):
            continue
        seg = corr[lo:hi]
        if seg.size == 0:
            continue
        lag = lo + int(np.argmax(seg))
        if corr[lag] > 0.3 * corr[0]:
            f0s.append(rate / lag)
    f0 = np.array(f0s) if f0s else np.array([0.0])
    return {
        "dur": len(x) / float(rate),
        "peak_db": 20 * np.log10(peak) if peak > 0 else -99,
        "rms_db": 20 * np.log10(rms) if rms > 0 else -99,
        "f0_mean": float(np.mean(f0)),
        "f0_std": float(np.std(f0)),
        "voiced_ratio": voiced / max(total, 1),
    }


def main():
    os.makedirs(OUT, exist_ok=True)
    rows = []
    for voice in CANDIDATES:
        path = os.path.join(OUT, "v-%s.wav" % voice)
        first, rest, err = synth(voice, path)
        if err:
            print("%-10s INVALID %s" % (voice, err.replace("\n", " ")[:80]))
            continue
        st = stats(path)
        rows.append((voice, first, st))
        print(
            "%-10s ok  first=%.2fs  dur=%.2fs  rms=%.1fdB  f0=%.0f+-%.0f  voiced=%.2f"
            % (voice, first, st["dur"], st["rms_db"], st["f0_mean"], st["f0_std"], st["voiced_ratio"])
        )

    print("\nValid voices: %d" % len(rows))
    with open(os.path.join(OUT, "table.json"), "w", encoding="utf-8") as fh:
        json.dump([(v, f, s) for v, f, s in rows], fh, ensure_ascii=False, indent=1, default=float)


if __name__ == "__main__":
    main()
