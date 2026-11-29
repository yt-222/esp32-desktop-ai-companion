"""Companion voice pipeline: WAV -> text (Whisper) -> reply (LLM) -> WAV (SAPI TTS).

Stage 2 of the desktop companion project. Everything runs on the PC:

    ASR   faster-whisper "small" int8, local model in F:\\dsh-cache\\models
    LLM   any OpenAI-compatible chat/completions endpoint (default: Zhipu)
    TTS   Windows SAPI zh-CN voice (Microsoft Huihui), 16 kHz/mono/16-bit

Provider settings live in _work/secrets/llm.json (never hard-coded, never
logged). Without a key the LLM step is skipped and a canned reply is used, so
the ASR and TTS halves can still be tested.

CLI:
    python pipeline.py --wav input.wav [--out reply.wav] [--no-llm]
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.abspath(os.path.join(HERE, ".."))
SECRETS = os.path.join(WORK, "secrets")
CONFIG_FILE = os.path.join(SECRETS, "llm.json")

MODEL_DIR = r"F:\dsh-cache\models\faster-whisper-small"

DEFAULT_CONFIG = {
    "provider": "zhipu",
    "base_url": "https://open.bigmodel.cn/api/paas/v4",
    "model": "glm-4.7-flash",
    "key_file": "llm_key.txt",
}

SYSTEM_PROMPT = (
    "你是桌面语音陪伴机器人“小诺”，个子小小的，住在用户桌上。"
    "用中文口语回答，像朋友聊天，1-2 句话说重点，不要列条目、不要客套、不要卖萌过头。"
    "听不清或者内容不完整时，就自然地问一句让对方再说一遍。"
)

_model = None


def load_config():
    """Merge _work/secrets/llm.json over the defaults; env can override model."""
    cfg = dict(DEFAULT_CONFIG)
    if os.path.exists(CONFIG_FILE):
        with open(CONFIG_FILE, "r", encoding="utf-8-sig") as fh:
            cfg.update(json.load(fh))
    cfg["model"] = os.environ.get("COMPANION_LLM_MODEL", cfg["model"])
    if os.environ.get("COMPANION_LLM_BASE"):
        cfg["base_url"] = os.environ["COMPANION_LLM_BASE"]
    cfg["key_path"] = os.path.join(SECRETS, cfg.get("key_file") or "llm_key.txt")
    cfg["system_prompt"] = cfg.get("system_prompt") or SYSTEM_PROMPT
    return cfg


def load_key(cfg=None):
    cfg = cfg or load_config()
    path = cfg["key_path"]
    if not os.path.exists(path):
        return None
    with open(path, "r", encoding="utf-8-sig") as fh:
        key = fh.read().strip()
    return key or None


def transcribe(wav_path):
    """Return (text, info dict)."""
    global _model
    from faster_whisper import WhisperModel

    if _model is None:
        _model = WhisperModel(MODEL_DIR, device="cpu", compute_type="int8")
    started = time.time()
    segments, info = _model.transcribe(
        wav_path, language="zh", beam_size=5, vad_filter=True,
        condition_on_previous_text=False,
    )
    text = "".join(seg.text for seg in segments).strip()
    return text, {
        "duration": round(info.duration, 3),
        "language": info.language,
        "probability": round(info.language_probability, 4),
        "elapsed_ms": int((time.time() - started) * 1000),
    }


def chat(text, history=None, timeout=30):
    """Return (reply_text, meta). Falls back to a canned line without a key."""
    cfg = load_config()
    key = load_key(cfg)
    if not key:
        return ("我在呢，不过我的脑子还没接上，先记住你刚才说的话了。",
                {"ok": False, "reason": "no_api_key", "model": None,
                 "provider": cfg["provider"]})

    messages = [{"role": "system", "content": cfg["system_prompt"]}]
    for item in (history or []):
        messages.append(item)
    messages.append({"role": "user", "content": text})

    payload = json.dumps({
        "model": cfg["model"],
        "messages": messages,
        "temperature": 0.7,
        "max_tokens": 200,
        "stream": False,
    }).encode("utf-8")

    url = cfg["base_url"].rstrip("/") + "/chat/completions"
    request = urllib.request.Request(
        url, data=payload,
        headers={
            "Content-Type": "application/json",
            "Authorization": "Bearer " + key,
        },
        method="POST",
    )
    started = time.time()
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            body = json.loads(response.read().decode("utf-8"))
    except urllib.error.HTTPError as exc:
        detail = exc.read().decode("utf-8", "replace")[:300]
        return ("网络那边出了点问题，等我缓一下再说。",
                {"ok": False, "reason": "http_%d" % exc.code, "detail": detail,
                 "provider": cfg["provider"], "model": cfg["model"]})
    except Exception as exc:  # noqa: BLE001 - report anything to the caller
        return ("网络那边出了点问题，等我缓一下再说。",
                {"ok": False, "reason": type(exc).__name__, "detail": str(exc)[:300],
                 "provider": cfg["provider"], "model": cfg["model"]})

    elapsed_ms = int((time.time() - started) * 1000)
    try:
        reply = body["choices"][0]["message"]["content"].strip()
    except (KeyError, IndexError):
        return ("我好像没听明白，你再说一次好不好？",
                {"ok": False, "reason": "bad_response", "detail": str(body)[:300]})

    usage = body.get("usage", {})
    return reply, {
        "ok": True,
        "provider": cfg["provider"],
        "model": body.get("model", cfg["model"]),
        "elapsed_ms": elapsed_ms,
        "prompt_tokens": usage.get("prompt_tokens"),
        "completion_tokens": usage.get("completion_tokens"),
    }


TTS_PS = r"""
param([string]$Text, [string]$Out)
Add-Type -AssemblyName System.Speech
$synth = New-Object System.Speech.Synthesis.SpeechSynthesizer
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(
    16000,
    [System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen,
    [System.Speech.AudioFormat.AudioChannel]::Mono)
$voice = $synth.GetInstalledVoices() | Where-Object { $_.VoiceInfo.Culture.Name -eq "zh-CN" } | Select-Object -First 1
if ($voice) { $synth.SelectVoice($voice.VoiceInfo.Name) }
$synth.Rate = 0
$synth.Volume = 100
$synth.SetOutputToWaveFile($Out, $fmt)
$synth.Speak($Text)
$synth.Dispose()
"""


def speak(text, out_path):
    """Synthesize text to a 16 kHz/mono/16-bit WAV with SAPI."""
    with tempfile.TemporaryDirectory(dir=r"F:\dsh-cache\tmp") as tmp:
        audio = os.path.join(tmp, "tts.wav")
        script = os.path.join(tmp, "tts.ps1")
        with open(script, "w", encoding="utf-8-sig") as fh:
            fh.write(TTS_PS)
        started = time.time()
        result = subprocess.run(
            ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
             "-File", script, "-Text", text, "-Out", audio],
            capture_output=True, text=True, timeout=60,
        )
        elapsed_ms = int((time.time() - started) * 1000)
        if result.returncode != 0 or not os.path.exists(audio):
            return None, {"ok": False, "reason": "sapi_failed",
                          "stderr": (result.stderr or "")[:300]}
        with open(audio, "rb") as fh:
            data = fh.read()
    with open(out_path, "wb") as fh:
        fh.write(data)
    return out_path, {"ok": True, "bytes": len(data), "elapsed_ms": elapsed_ms}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--wav", required=True)
    parser.add_argument("--out", default=os.path.join(WORK, "captures", "reply.wav"))
    parser.add_argument("--no-llm", action="store_true")
    args = parser.parse_args()

    text, info = transcribe(args.wav)
    print("ASR   : %r  (%s)" % (text, json.dumps(info, ensure_ascii=False)), flush=True)

    if args.no_llm:
        reply, meta = "(no-llm mode)", {"ok": False, "reason": "disabled"}
    else:
        reply, meta = chat(text) if text else ("我没听清，你再说一次好吗？", {"ok": False, "reason": "empty_asr"})
    print("LLM   : %r  (%s)" % (reply, json.dumps(meta, ensure_ascii=False)), flush=True)

    path, tts_meta = speak(reply, args.out)
    print("TTS   : %s  (%s)" % (path, json.dumps(tts_meta, ensure_ascii=False)), flush=True)
    return 0 if path else 1


if __name__ == "__main__":
    sys.exit(main())
