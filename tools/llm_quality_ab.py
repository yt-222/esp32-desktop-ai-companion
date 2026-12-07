"""Compare chat models on a realistic multi-turn conversation.

The board sends the last few turns back to the model, so the test does the same:
a fixed persona prompt, a growing history, and six user utterances that a person
would actually say to a desktop companion. Output is printed side by side so the
answers can be judged, not just timed.
"""

import io
import json
import os
import sys
import time
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEY_FILE = os.path.join(ROOT, "_work", "secrets", "siliconflow_key.txt")
BASE = "https://api.siliconflow.cn/v1/chat/completions"

SYSTEM = (
    "你是桌面语音陪伴机器人“小诺”，住在用户桌上，是个话不多但很机灵的小伙伴。"
    "用中文口语回答，像朋友聊天：一两句话说清重点，一般 20-50 个字，"
    "对方想多聊时可以多说两句。不要列条目、不要客套、不要复述对方的话。"
    "你没有联网，查不到实时信息（天气、新闻、比分、股价等），被问到时直接说"
    "“我连不上网，看不到这个”，不要猜、不要编。"
    "如果没听清或问题不完整，就用一句话问回去，不要瞎猜着答。"
    "每次回答最前面必须加一个情绪标签，从 happy/sad/angry/shy/surprise/"
    "think/thanks/ask/neutral 里选一个，写成 <happy> 这种形式，标签不会被读出来。"
    "例如：<happy>那你今晚想吃点什么？"
)

TURNS = [
    "今天好累啊，上了一天班",
    "你说我该不该换个工作",
    "再讲个笑话吧",
    "你叫什么名字",
    "明天要下雨吗",
    "我有点睡不着",
]

MODELS = [
    "Qwen/Qwen3-8B",
    "Qwen/Qwen3.5-9B",
    "zai-org/GLM-5.3-Flash",
]


def load_key():
    with io.open(KEY_FILE, encoding="utf-8-sig") as f:
        return f.read().strip()


def ask(key, model, history, text, max_tokens=200):
    messages = [{"role": "system", "content": SYSTEM}]
    messages.extend(history)
    messages.append({"role": "user", "content": text})
    body = json.dumps({
        "model": model,
        "messages": messages,
        "max_tokens": max_tokens,
        "temperature": 0.7,
        "enable_thinking": False,
        "stream": False,
    }).encode("utf-8")
    req = urllib.request.Request(BASE, data=body, method="POST")
    req.add_header("Content-Type", "application/json")
    req.add_header("Authorization", "Bearer " + key)
    started = time.time()
    with urllib.request.urlopen(req, timeout=30) as resp:
        payload = json.loads(resp.read().decode("utf-8"))
    elapsed = (time.time() - started) * 1000
    return payload["choices"][0]["message"]["content"].strip(), elapsed


def main():
    key = load_key()
    for model in MODELS:
        history = []
        print("=" * 78)
        print(model)
        print("=" * 78)
        for text in TURNS:
            try:
                reply, ms = ask(key, model, history, text)
            except Exception as exc:  # noqa: BLE001 - surface the API error verbatim
                print(f"  user: {text}\n  ERROR: {exc}\n")
                continue
            print(f"  user: {text}")
            print(f"  小诺: {reply}   ({ms:.0f} ms)")
            history.append({"role": "user", "content": text})
            history.append({"role": "assistant", "content": reply})
            if len(history) > 8:
                history = history[-8:]
        print()


if __name__ == "__main__":
    sys.exit(main())
