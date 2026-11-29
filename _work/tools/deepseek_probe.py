"""Probe the DeepSeek API: key validity, model list, and round-trip latency."""
import json
import os
import time
import urllib.error
import urllib.request

BASE = "https://api.deepseek.com"
KEY_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "secrets", "deepseek_key.txt")


def load_key():
    with open(KEY_FILE, "r", encoding="utf-8-sig") as fh:
        return fh.read().strip()


def get(url, key, timeout=30):
    request = urllib.request.Request(url, headers={"Authorization": "Bearer " + key})
    started = time.time()
    with urllib.request.urlopen(request, timeout=timeout) as response:
        body = response.read().decode("utf-8")
    return body, int((time.time() - started) * 1000)


def post(url, key, payload, timeout=60):
    request = urllib.request.Request(
        url, data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json", "Authorization": "Bearer " + key},
        method="POST")
    started = time.time()
    with urllib.request.urlopen(request, timeout=timeout) as response:
        body = json.loads(response.read().decode("utf-8"))
    return body, int((time.time() - started) * 1000)


def main():
    key = load_key()
    print("key: %s...%s (%d chars)" % (key[:6], key[-4:], len(key)))

    try:
        body, ms = get(BASE + "/models", key)
        models = [m.get("id") for m in json.loads(body).get("data", [])]
        print("GET /models -> 200 in %d ms: %s" % (ms, models))
    except urllib.error.HTTPError as exc:
        print("GET /models -> %d: %s" % (exc.code, exc.read().decode("utf-8", "replace")[:200]))
    except Exception as exc:  # noqa: BLE001
        print("GET /models failed: %s: %s" % (type(exc).__name__, exc))

    for model in ("deepseek-chat", "deepseek-reasoner"):
        try:
            body, ms = post(BASE + "/chat/completions", key, {
                "model": model,
                "messages": [
                    {"role": "system", "content": "你是桌面语音陪伴机器人小诺，用中文口语回答，1 句话说重点。"},
                    {"role": "user", "content": "你好，你是谁？"},
                ],
                "max_tokens": 60,
                "temperature": 0.7,
            })
            reply = body["choices"][0]["message"]["content"].strip()
            usage = body.get("usage", {})
            print("%s -> %d ms | %r | tokens=%s" % (model, ms, reply, usage))
        except urllib.error.HTTPError as exc:
            print("%s -> HTTP %d: %s" % (model, exc.code, exc.read().decode("utf-8", "replace")[:200]))
        except Exception as exc:  # noqa: BLE001
            print("%s failed: %s: %s" % (model, type(exc).__name__, exc))


if __name__ == "__main__":
    main()
