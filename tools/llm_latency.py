#!/usr/bin/env python3
"""Measure chat latency for candidate LLM models on SiliconFlow.

Voice needs a short reply fast: we care about total time for a one-sentence
question, not throughput. Thinking models (Qwen3 by default) burn hundreds of
reasoning tokens, so `enable_thinking: false` is tested too.
"""
from __future__ import annotations

import json
import time
from pathlib import Path

import requests

ROOT = Path(__file__).resolve().parents[1] / "_work"
KEY = (ROOT / "secrets" / "siliconflow_key.txt").read_text(encoding="utf-8-sig").strip()
BASE = "https://api.siliconflow.cn/v1"

SYSTEM = ("你是桌面语音陪伴机器人“小诺”，住在用户桌上。用中文口语回答，"
          "像朋友聊天，1-2 句话说重点，不要列条目、不要客套、不要卖萌过头、不要用表情符号。")
USER = "小诺，今天天气有点冷，我该穿什么？"

CANDIDATES = [
    "Qwen/Qwen3-8B",
    "Qwen/Qwen3.5-9B",
    "zai-org/GLM-5.3-Flash",
    "deepseek-ai/DeepSeek-V4-Flash",
]


def run(model: str, enable_thinking: bool | None) -> dict:
    body = {
        "model": model,
        "messages": [{"role": "system", "content": SYSTEM},
                     {"role": "user", "content": USER}],
        "max_tokens": 120,
        "temperature": 0.6,
    }
    if enable_thinking is not None:
        body["enable_thinking"] = enable_thinking
    t0 = time.time()
    try:
        r = requests.post(f"{BASE}/chat/completions", json=body, timeout=90,
                          headers={"Authorization": f"Bearer {KEY}"})
    except Exception as exc:  # noqa: BLE001
        return {"model": model, "thinking": enable_thinking, "ok": False,
                "err": str(exc), "ms": (time.time() - t0) * 1000}
    ms = (time.time() - t0) * 1000
    out = {"model": model, "thinking": enable_thinking, "ok": r.status_code == 200,
           "ms": ms, "status": r.status_code}
    if r.status_code == 200:
        data = r.json()
        msg = data["choices"][0]["message"]
        out["text"] = (msg.get("content") or "").strip()
        out["reasoning"] = msg.get("reasoning_content") or ""
        out["usage"] = data.get("usage", {})
    else:
        out["err"] = r.text[:200]
    return out


def main() -> None:
    rows = []
    for model in CANDIDATES:
        for thinking in (False, None):
            row = run(model, thinking)
            rows.append(row)
            tag = "thinking=off" if thinking is False else "default"
            if row["ok"]:
                print(f"{model:36s} {tag:12s} {row['ms']:7.0f} ms  "
                      f"reasoning={len(row.get('reasoning', ''))} chars  "
                      f"| {row.get('text', '')[:60]}")
            else:
                print(f"{model:36s} {tag:12s} {row['ms']:7.0f} ms  "
                      f"FAILED {row.get('status')} {str(row.get('err'))[:120]}")
    out = ROOT / "captures" / "llm-latency.json"
    out.write_text(json.dumps(rows, ensure_ascii=False, indent=1), encoding="utf-8")
    print("saved:", out)


if __name__ == "__main__":
    main()
