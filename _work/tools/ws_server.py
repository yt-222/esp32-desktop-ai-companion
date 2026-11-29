"""Streaming companion server (xiaozhi-style WebSocket link).

The robot pushes 20 ms PCM frames while the user is still talking; this server
answers with JSON events interleaved with raw 16 kHz/mono/16-bit PCM frames, so
the speaker starts talking while the rest of the reply is still being
synthesized.

Protocol (v1, PCM instead of Opus):

    robot -> {"type":"hello","version":1,"audio_params":{...}}
    server-> {"type":"hello","ok":true,"server":"companion-pc"}

    robot -> {"type":"listen","state":"start"}     # wake word accepted
    robot -> <binary> 640-byte PCM frames          # 20 ms each, while speaking
    robot -> {"type":"listen","state":"stop"}      # VAD closed the utterance

    server-> {"type":"stt","text":"..."}
    server-> {"type":"llm","text":"..."}
    server-> {"type":"tts","state":"start","sample_rate":16000}
    server-> <binary> PCM frames                   # play as they arrive
    server-> {"type":"tts","state":"stop"}

Run:
    F:\\dsh-cache\\venvs\\asr\\Scripts\\python.exe ws_server.py [--port 8001]
"""
import argparse
import asyncio
import json
import os
import re
import struct
import sys
import time
import traceback

import websockets

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.abspath(os.path.join(HERE, ".."))
CAPTURES = os.path.join(WORK, "captures")
SESSIONS = os.path.join(CAPTURES, "ws-sessions")

sys.path.insert(0, HERE)
import pipeline  # noqa: E402  (same folder)

FRAME_BYTES = 640          # 320 frames * 2 bytes = 20 ms at 16 kHz
PACE_SECONDS = 0.018       # slightly ahead of real time; device buffers 256 ms
SAMPLE_RATE = 16000


def log(message):
    stamp = time.strftime("%H:%M:%S")
    print("[%s] %s" % (stamp, message), flush=True)


def wav_bytes(pcm):
    """Wrap raw mono PCM in a canonical 44-byte WAV header."""
    data_size = len(pcm)
    header = struct.pack(
        "<4sI4s4sIHHIIHH4sI",
        b"RIFF", 36 + data_size, b"WAVE", b"fmt ", 16, 1, 1, SAMPLE_RATE,
        SAMPLE_RATE * 2, 2, 16, b"data", data_size,
    )
    return header + pcm


def pcm_from_wav(data):
    """Return the PCM payload of a WAV file (skips arbitrary chunk headers)."""
    if len(data) < 44 or data[:4] != b"RIFF":
        return b""
    offset = 12
    while offset + 8 <= len(data):
        chunk_id = data[offset:offset + 4]
        chunk_size = struct.unpack("<I", data[offset + 4:offset + 8])[0]
        body = offset + 8
        if chunk_id == b"data":
            return data[body:body + chunk_size]
        offset = body + chunk_size + (chunk_size & 1)
    return b""


def split_sentences(text, max_len=36):
    """Split a reply into speakable pieces so TTS can start early."""
    pieces = re.split(r"(?<=[。！？!?；;\n])", text or "")
    out = []
    for piece in pieces:
        piece = piece.strip()
        while len(piece) > max_len:
            out.append(piece[:max_len])
            piece = piece[max_len:]
        if piece:
            out.append(piece)
    return out


class Session:
    def __init__(self, ws):
        self.ws = ws
        self.audio = bytearray()
        self.history = []
        self.cancel = asyncio.Event()
        self.busy = False

    async def send_json(self, payload):
        await self.ws.send(json.dumps(payload, ensure_ascii=False))

    async def handle(self):
        async for message in self.ws:
            if isinstance(message, (bytes, bytearray)):
                self.audio.extend(message)
                continue
            try:
                event = json.loads(message)
            except json.JSONDecodeError:
                log("bad text frame: %r" % message[:80])
                continue
            kind = event.get("type")
            if kind == "hello":
                log("hello from %s: %s" % (
                    self.ws.remote_address[0],
                    json.dumps(event.get("audio_params"), ensure_ascii=False)))
                await self.send_json({"type": "hello", "ok": True,
                                      "server": "companion-pc",
                                      "audio_params": {"format": "pcm",
                                                       "sample_rate": SAMPLE_RATE,
                                                       "channels": 1,
                                                       "bits": 16}})
            elif kind == "listen":
                state = event.get("state")
                if state == "start":
                    self.audio.clear()
                    if self.busy:
                        log("barge-in: new utterance, stopping playback")
                        self.cancel.set()
                elif state == "stop":
                    pcm = bytes(self.audio)
                    self.audio.clear()
                    log("utterance closed: %d bytes (%.2f s)" % (
                        len(pcm), len(pcm) / (SAMPLE_RATE * 2)))
                    asyncio.create_task(self.answer(pcm))
            elif kind == "ping":
                await self.send_json({"type": "pong"})

    async def answer(self, pcm):
        if not pcm:
            return
        self.busy = True
        self.cancel.clear()
        started = time.time()
        os.makedirs(SESSIONS, exist_ok=True)
        stamp = time.strftime("%Y%m%d-%H%M%S")
        wav_path = os.path.join(SESSIONS, "utt-%s.wav" % stamp)
        with open(wav_path, "wb") as fh:
            fh.write(wav_bytes(pcm))
        try:
            text, info = await asyncio.to_thread(pipeline.transcribe, wav_path)
            log("ASR %d ms: %r" % (info.get("elapsed_ms", -1), text))
            await self.send_json({"type": "stt", "text": text})

            if not text:
                reply, meta = "我没听清，你再说一次好吗？", {"reason": "empty_asr"}
            else:
                reply, meta = await asyncio.to_thread(
                    pipeline.chat, text, self.history)
            log("LLM %s ms: %r" % (meta.get("elapsed_ms"), reply))
            await self.send_json({"type": "llm", "text": reply,
                                  "ok": bool(meta.get("ok"))})

            self.history.append({"role": "user", "content": text})
            self.history.append({"role": "assistant", "content": reply})
            del self.history[:-8]

            first_audio_ms = None
            for index, sentence in enumerate(split_sentences(reply)):
                if self.cancel.is_set():
                    break
                out_path = os.path.join(SESSIONS, "tts-%s-%02d.wav" % (stamp, index))
                path, tts_meta = await asyncio.to_thread(
                    pipeline.speak, sentence, out_path)
                if not path:
                    log("TTS failed: %s" % tts_meta)
                    continue
                with open(path, "rb") as fh:
                    chunk_pcm = pcm_from_wav(fh.read())
                await self.send_json({"type": "tts", "state": "start",
                                      "sample_rate": SAMPLE_RATE,
                                      "text": sentence})
                for offset in range(0, len(chunk_pcm), FRAME_BYTES):
                    if self.cancel.is_set():
                        break
                    frame = chunk_pcm[offset:offset + FRAME_BYTES]
                    await self.ws.send(frame)
                    if first_audio_ms is None:
                        first_audio_ms = int((time.time() - started) * 1000)
                        log("first audio frame after %d ms" % first_audio_ms)
                    await asyncio.sleep(PACE_SECONDS)
                await self.send_json({"type": "tts", "state": "stop"})
            log("turn done in %d ms (first audio %s ms)" % (
                (time.time() - started) * 1000,
                first_audio_ms if first_audio_ms is not None else "-"))
        except Exception:  # noqa: BLE001 - keep the session alive
            traceback.print_exc()
        finally:
            self.busy = False


async def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8001)
    args = parser.parse_args()
    os.makedirs(SESSIONS, exist_ok=True)

    async def on_connect(ws):
        peer = ws.remote_address[0] if ws.remote_address else "?"
        log("connection from %s" % peer)
        session = Session(ws)
        try:
            await session.handle()
        finally:
            log("connection closed: %s" % peer)

    async with websockets.serve(on_connect, args.host, args.port,
                                max_size=4 * 1024 * 1024, ping_interval=20):
        log("streaming voice server on ws://%s:%d/ws" % (args.host, args.port))
        await asyncio.Future()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
