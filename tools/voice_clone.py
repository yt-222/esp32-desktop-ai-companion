"""Clone a voice on SiliconFlow (CosyVoice2 zero-shot) and try it out.

SiliconFlow accepts an 8-30 s clean reference clip plus its exact transcript,
then returns a custom voice id usable as `voice` in /audio/speech.

Usage:
  python tools/voice_clone.py list
  python tools/voice_clone.py upload --wav ref.wav --text "参考音频里说的原话" --name xiaonuo
  python tools/voice_clone.py say --voice xiaonuo --text "测试一句话" --out out.wav

The reference audio must be the *only* voice, no music, no clipping, and the
transcript must match word for word -- otherwise the clone sounds wrong.
"""

import argparse
import io
import json
import os
import sys
import wave

import requests

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEY_PATH = os.path.join(ROOT, "_work", "secrets", "siliconflow_key.txt")
BASE = "https://api.siliconflow.cn/v1"
MODEL = "FunAudioLLM/CosyVoice2-0.5B"


def key():
    with io.open(KEY_PATH, encoding="utf-8-sig") as fh:
        return fh.read().strip()


def headers():
    return {"Authorization": "Bearer " + key()}


def cmd_list(_args):
    resp = requests.get(BASE + "/audio/voice/list", headers=headers(), timeout=30)
    print(resp.status_code, resp.text)
    return 0


def wav_info(path):
    with wave.open(path, "rb") as wf:
        return wf.getnchannels(), wf.getframerate(), wf.getsampwidth(), wf.getnframes()


def cmd_upload(args):
    ch, rate, width, frames = wav_info(args.wav)
    print("reference: %d ch, %d Hz, %d-bit, %.2f s" % (ch, rate, width * 8, frames / float(rate)))
    if ch != 1:
        print("WARN: reference should be mono")
    if frames / float(rate) > 30:
        print("ERROR: CosyVoice2 reference must be shorter than 30 s")
        return 2
    with open(args.wav, "rb") as fh:
        files = {"file": (os.path.basename(args.wav), fh, "audio/wav")}
        data = {"model": MODEL, "customName": args.name, "text": args.text}
        resp = requests.post(BASE + "/uploads/audio/voice", headers=headers(),
                             data=data, files=files, timeout=120)
    print(resp.status_code, resp.text)
    return 0 if resp.status_code == 200 else 1


def cmd_say(args):
    voice = args.voice
    if ":" not in voice:
        voice = "speech:" + voice
    body = {
        "model": MODEL,
        "input": args.text,
        "voice": voice,
        "response_format": "wav",
        "sample_rate": 16000,
        "speed": args.speed,
    }
    resp = requests.post(BASE + "/audio/speech", headers=headers(), json=body, timeout=120)
    if resp.status_code != 200:
        print(resp.status_code, resp.text)
        return 1
    with open(args.out, "wb") as fh:
        fh.write(resp.content)
    print("wrote %s (%d bytes)" % (args.out, len(resp.content)))
    return 0


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("list").set_defaults(func=cmd_list)
    up = sub.add_parser("upload")
    up.add_argument("--wav", required=True)
    up.add_argument("--text", required=True)
    up.add_argument("--name", required=True)
    up.set_defaults(func=cmd_upload)
    say = sub.add_parser("say")
    say.add_argument("--voice", required=True)
    say.add_argument("--text", required=True)
    say.add_argument("--out", required=True)
    say.add_argument("--speed", type=float, default=1.0)
    say.set_defaults(func=cmd_say)
    args = ap.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
