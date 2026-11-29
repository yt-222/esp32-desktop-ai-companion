#!/usr/bin/env python3
"""Push a 16 kHz/mono/16-bit WAV to the ESP32 speaker over USB serial.

The firmware (main/main.c, host_audio_task) accepts this framing on stdin:

    PCM_BEGIN:<byte_count>\\n  <byte_count bytes of raw PCM>

Bytes are paced at real-time speed (512 B = 16 ms of audio at 16 kHz) so the
USB Serial/JTAG receive path is never overrun. The device answers with
"PCM_PLAYED:<byte_count>" when the last sample has been written to I2S.
"""
import argparse
import struct
import sys
import time

import serial


def parse_wav(path):
    with open(path, "rb") as handle:
        blob = handle.read()
    if len(blob) < 44 or blob[0:4] != b"RIFF" or blob[8:12] != b"WAVE":
        raise SystemExit("not a RIFF/WAVE file: %s" % path)
    pos = 12
    fmt = None
    pcm = None
    while pos + 8 <= len(blob):
        chunk_id = blob[pos:pos + 4]
        size = struct.unpack("<I", blob[pos + 4:pos + 8])[0]
        body = blob[pos + 8:pos + 8 + size]
        if chunk_id == b"fmt ":
            fmt = body
        elif chunk_id == b"data":
            pcm = body
        pos += 8 + size + (size & 1)
    if fmt is None or pcm is None:
        raise SystemExit("missing fmt or data chunk: %s" % path)
    audio_format, channels, rate, _, block_align, bits = struct.unpack(
        "<HHIIHH", fmt[:16])
    if audio_format != 1 or channels != 1 or bits != 16 or rate != 16000:
        raise SystemExit(
            "need PCM 16 kHz mono 16-bit, got format=%d ch=%d rate=%d bits=%d"
            % (audio_format, channels, rate, bits))
    return pcm


def pcm_checksum(data):
    """Must match host_pcm_checksum() in main/main.c."""
    total = 0
    for byte in data:
        total = (total * 31 + byte) & 0xFFFFFFFF
    return total


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("wav")
    parser.add_argument("--port", default="COM25")
    parser.add_argument("--boot-wait", type=float, default=3.0)
    parser.add_argument("--timeout", type=float, default=90.0)
    parser.add_argument("--rate", type=float, default=96000.0,
                        help="upload bytes per second (default 3x real time)")
    args = parser.parse_args()

    pcm = parse_wav(args.wav)
    frames = len(pcm) // 2
    print("wav=%s pcm_bytes=%d frames=%d (%.2f s)"
          % (args.wav, len(pcm), frames, frames / 16000.0), flush=True)
    crc = pcm_checksum(pcm)
    print("checksum=%08x" % crc, flush=True)

    port = serial.Serial(args.port, 115200, timeout=0.2)
    time.sleep(args.boot_wait)
    port.reset_input_buffer()

    # The firmware buffers the whole clip in PSRAM first, so the upload can run
    # faster than real time; 3x keeps the USB CDC ring from overflowing.
    port.write(("PCM_BEGIN:%d:%08x\n" % (len(pcm), crc)).encode("ascii"))
    port.flush()

    sent = 0
    chunk_bytes = 4096
    started = time.time()
    while sent < len(pcm):
        chunk = pcm[sent:sent + chunk_bytes]
        port.write(chunk)
        sent += len(chunk)
        due = started + sent / args.rate
        delay = due - time.time()
        if delay > 0:
            time.sleep(delay)
    print("uploaded=%d bytes in %.2f s (audio %.2f s, rate %.0f B/s)"
          % (sent, time.time() - started, len(pcm) / 32000.0, args.rate),
          flush=True)

    deadline = time.time() + args.timeout
    buffer = b""
    result = "PLAY_TIMEOUT"
    while time.time() < deadline:
        data = port.read(4096)
        if not data:
            continue
        buffer += data
        if b"PCM_PLAYED" in buffer:
            result = "PLAY_OK"
            break
        if b"PCM_CRC_MISMATCH" in buffer:
            result = "PLAY_CRC_MISMATCH"
            break
        if b"PCM_REJECTED" in buffer:
            result = "PLAY_REJECTED"
            break
        while b"\n" in buffer:
            line, buffer = buffer.split(b"\n", 1)
            text = line.decode("ascii", "replace").strip()
            if text:
                print("LOG " + text, flush=True)

    port.close()
    print("RESULT=%s" % result, flush=True)
    return 0 if result == "PLAY_OK" else 1


if __name__ == "__main__":
    sys.exit(main())
