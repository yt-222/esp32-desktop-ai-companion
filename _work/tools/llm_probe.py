#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Zero-risk LLM endpoint probe (any OpenAI-compatible provider).

Reads provider settings from _work/secrets/llm.json (same file pipeline.py
uses), then:
  1) GET  {base_url}/models           -> what this key may call
  2) POST {base_url}/chat/completions with a tiny request (max_tokens=8)
     for a few candidate ids only (default: ids containing "flash")

Never prints the API key.

Usage:
    python llm_probe.py              # use llm.json
    python llm_probe.py --filter qwen3
    python llm_probe.py --model qwen3.5-flash --no-list
"""
import argparse
import json
import os
import sys
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.abspath(os.path.join(HERE, ".."))
SECRETS = os.path.join(WORK, "secrets")
CONFIG_FILE = os.path.join(SECRETS, "llm.json")


def load_config():
    cfg = {
        "provider": "zhipu",
        "base_url": "https://open.bigmodel.cn/api/paas/v4",
        "model": "glm-4.7-flash",
        "key_file": "llm_key.txt",
    }
    if os.path.exists(CONFIG_FILE):
        with open(CONFIG_FILE, "r", encoding="utf-8-sig") as fh:
            cfg.update(json.load(fh))
    cfg["key_path"] = os.path.join(SECRETS, cfg.get("key_file") or "llm_key.txt")
    return cfg


def mask(key):
    if len(key) <= 12:
        return "*" * len(key)
    return key[:6] + "*" * (len(key) - 10) + key[-4:]


def call(base, path, key, payload=None, timeout=40):
    url = base.rstrip("/") + path
    data = json.dumps(payload).encode("utf-8") if payload is not None else None
    headers = {"Authorization": "Bearer " + key, "Content-Type": "application/json"}
    req = urllib.request.Request(url, data=data, headers=headers,
                                 method="POST" if data else "GET")
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return resp.status, resp.read().decode("utf-8", "replace")
    except urllib.error.HTTPError as exc:
        return exc.code, exc.read().decode("utf-8", "replace")
    except Exception as exc:  # noqa: BLE001
        return None, repr(exc)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--filter", default="flash", help="substring to pick candidate models")
    ap.add_argument("--model", action="append", default=[], help="test this model id (repeatable)")
    ap.add_argument("--no-list", action="store_true", help="skip GET /models")
    ap.add_argument("--max-models", type=int, default=4, help="how many candidates to probe")
    args = ap.parse_args()

    cfg = load_config()
    if not os.path.exists(cfg["key_path"]):
        print("KEY FILE MISSING:", cfg["key_path"])
        print("Create it first (one line: the API key).")
        return 2
    with open(cfg["key_path"], "r", encoding="utf-8-sig") as fh:
        key = fh.read().strip()
    if not key:
        print("KEY FILE EMPTY:", cfg["key_path"])
        return 2

    base = cfg["base_url"]
    print("provider = %s" % cfg.get("provider"))
    print("base_url = %s" % base)
    print("key      = %s (len %d)" % (mask(key), len(key)))
    print("default model = %s" % cfg.get("model"))

    candidates = list(args.model)
    if not args.no_list:
        print("\n=== GET /models ===")
        status, body = call(base, "/models", key)
        print("status =", status)
        print(body[:1200])
        if status == 200:
            try:
                data = json.loads(body)
                ids = [m.get("id", "") for m in data.get("data", [])]
                print("\nids (%d): %s" % (len(ids), ", ".join(ids[:40])))
                picked = [i for i in ids if args.filter.lower() in i.lower()]
                print("matching %r: %s" % (args.filter, picked))
                candidates += picked
            except Exception as exc:  # noqa: BLE001
                print("parse error:", exc)

    # de-dup, keep order, cap
    seen, ordered = set(), []
    for model in candidates:
        if model and model not in seen:
            seen.add(model)
            ordered.append(model)
    ordered = ordered[: args.max_models] or [cfg.get("model")]

    print("\n=== tiny chat probes (max_tokens=8) ===")
    results = []
    for model in ordered:
        payload = {
            "model": model,
            "messages": [{"role": "user", "content": "你好"}],
            "max_tokens": 8,
            "temperature": 0.1,
        }
        status, resp = call(base, "/chat/completions", key, payload, timeout=60)
        print("\nmodel=%-24s status=%s\n  %s" % (model, status, resp.replace("\n", " ")[:300]))
        usage = None
        if status == 200:
            try:
                usage = json.loads(resp).get("usage")
            except Exception:  # noqa: BLE001
                pass
        results.append({"model": model, "status": status, "usage": usage})

    print("\n=== summary ===")
    for item in results:
        print("%-24s status=%-5s usage=%s" % (item["model"], item["status"], item["usage"]))
    usable = [r["model"] for r in results if r["status"] == 200]
    print("\nusable:", usable or "NONE")
    if usable:
        print("next: set \"model\" in llm.json to one of the above.")
    return 0 if usable else 1


if __name__ == "__main__":
    sys.exit(main())
