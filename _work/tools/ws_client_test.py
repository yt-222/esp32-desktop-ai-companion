"""Headless client for ws_server.py - proves the streaming loop without hardware.

Streams a WAV to the server exactly like the robot does (640-byte PCM frames,
listen start/stop), then writes every audio frame the server sends back into a
reply WAV so it can be listened to / re-transcribed.

    python ws_client_test.py --wav ..\\captures\\tts-test-16k.wav --out ..\\captures\\ws-reply.wav
"""
import argparse
import asyncio
import json
import os
import struct
import time

import websockets

FRAME_BYTES = 640
SAMPLE_RATE = 16000


def pcm_from_wav(path):
    with open(path, "rb") as fh:
        data = fh.read()
    offset = 12
    while offset + 8 <= len(data):
        chunk_id = data[offset:offset + 4]
        size = struct.unpack("<I", data[offset + 4:offset + 8])[0]
        if chunk_id == b"data":
            return data[offset + 8:offset + 8 + size]
        offset += 8 + size + (size & 1)
    return b""


def wav_bytes(pcm):
    return struct.pack(
        "<4sI4s4sIHHIIHH4sI", b"RIFF", 36 + len(pcm), b"WAVE", b"fmt ", 16, 1, 1,
        SAMPLE_RATE, SAMPLE_RATE * 2, 2, 16, b"data", len(pcm)) + pcm


async def run(args):
    pcm = pcm_from_wav(args.wav)
    print("input: %d bytes (%.2f s)" % (len(pcm), len(pcm) / (SAMPLE_RATE * 2)))
    reply = bytearray()
    started = time.time()
    async with websockets.connect(args.url, max_size=8 * 1024 * 1024) as ws:
        await ws.send(json.dumps({"type": "hello", "version": 1, "audio_params": {
            "format": "pcm", "sample_rate": SAMPLE_RATE, "channels": 1,
            "bits": 16, "frame_duration": 20}}))
        print("hello ack:", await ws.recv())
        await ws.send(json.dumps({"type": "listen", "state": "start"}))
        # Stream in real time, like the microphone would.
        for offset in range(0, len(pcm), FRAME_BYTES):
            await ws.send(pcm[offset:offset + FRAME_BYTES])
            await asyncio.sleep(0.02)
        sent_ms = int((time.time() - started) * 1000)
        await ws.send(json.dumps({"type": "listen", "state": "stop"}))
        print("sent %d bytes in %d ms; waiting for the answer" % (len(pcm), sent_ms))

        while True:
            try:
                message = await asyncio.wait_for(ws.recv(), timeout=args.timeout)
            except asyncio.TimeoutError:
                print("timeout waiting for server")
                break
            if isinstance(message, (bytes, bytearray)):
                reply.extend(message)
                continue
            event = json.loads(message)
            print("[%5d ms] %s" % (int((time.time() - started) * 1000),
                                   json.dumps(event, ensure_ascii=False)))
            if event.get("type") == "tts" and event.get("state") == "stop":
                break

    with open(args.out, "wb") as fh:
        fh.write(wav_bytes(bytes(reply)))
    print("reply: %d bytes (%.2f s) -> %s" % (
        len(reply), len(reply) / (SAMPLE_RATE * 2), args.out))
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--wav", default=os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "captures", "tts-test-16k.wav"))
    parser.add_argument("--out", default=os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "captures", "ws-reply.wav"))
    parser.add_argument("--url", default="ws://127.0.0.1:8001/ws")
    parser.add_argument("--timeout", type=float, default=60.0)
    raise SystemExit(asyncio.run(run(parser.parse_args())))
