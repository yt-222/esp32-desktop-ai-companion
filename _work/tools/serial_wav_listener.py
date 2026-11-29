#!/usr/bin/env python3
"""Short-window USB serial listener for the companion robot WAV stream.

Waits for the firmware's "\nWAV_BEGIN:<total_bytes>\n" marker, reads exactly
<total_bytes> bytes (44-byte RIFF header + PCM) and saves them untouched to
<outdir>/capture-N.wav.  Everything else on the wire goes to serial.log.

Exit codes:
  0  at least one complete WAV captured and its header is self-consistent
  2  a WAV started but was truncated (byte count mismatch)
  3  no WAV marker seen in the window
  4  serial port could not be opened

Usage:
  python serial_wav_listener.py --port COM25 --seconds 90
"""

import argparse
import datetime
import os
import re
import struct
import sys
import time

import serial

try:  # keep console output from dying on raw PCM bytes decoded as text
    sys.stdout.reconfigure(encoding="utf-8", errors="backslashreplace")
except Exception:  # noqa: BLE001
    pass

WAV_MARK = b"WAV_BEGIN:"
ANSI = re.compile(r"\x1b\[[0-9;]*m")


def now_stamp():
    return datetime.datetime.now().strftime("%Y%m%d-%H%M%S")


def block_stats(pcm, block_samples=320, nblocks=4):
    out = []
    total = len(pcm) // 2
    nblocks_total = total // block_samples
    for i in range(max(0, nblocks_total - nblocks), nblocks_total):
        blk = struct.unpack("<%dh" % block_samples,
                            pcm[i * block_samples * 2:(i + 1) * block_samples * 2])
        energy = sum(s * s for s in blk)
        out.append((i, energy, round((energy / block_samples) ** 0.5, 1)))
    return out


def analyze(path):
    data = open(path, "rb").read()
    print("WAV_FILE %s size=%d" % (os.path.basename(path), len(data)), flush=True)
    if len(data) < 44:
        print("  HEADER short file", flush=True)
        return False
    riff, wave, fmt, tag = data[0:4], data[8:12], data[12:16], data[36:40]
    riff_size = struct.unpack("<I", data[4:8])[0]
    data_size = struct.unpack("<I", data[40:44])[0]
    rate = struct.unpack("<I", data[24:28])[0]
    bits = struct.unpack("<H", data[34:36])[0]
    body = data[44:]
    print("  HEADER riff=%r wave=%r fmt=%r data_tag=%r rate=%d bits=%d"
          % (riff, wave, fmt, tag, rate, bits), flush=True)
    print("  SIZES file=%d riff_size+8=%d data_size+44=%d pcm_bytes=%d"
          % (len(data), riff_size + 8, data_size + 44, len(body)), flush=True)
    print("  BYTES cr_0x0D=%d lf_0x0A=%d (a CRLF-inflated stream has cr>=lf)"
          % (body.count(0x0D), body.count(0x0A)), flush=True)
    ok = (riff == b"RIFF" and wave == b"WAVE" and tag == b"data"
          and riff_size + 8 == len(data) and data_size == len(body))
    n = len(body) // 2
    if n:
        smp = struct.unpack("<%dh" % n, body[:n * 2])
        energy = sum(s * s for s in smp)
        print("  ENERGY frames=%d energy=%d rms=%.1f"
              % (n, energy, (energy / n) ** 0.5), flush=True)
        for blk, en, rms in block_stats(body):
            print("  TAIL block=%d energy=%d rms=%.1f" % (blk, en, rms), flush=True)
    print("  HEADER_CONSISTENT=%d" % (1 if ok else 0), flush=True)
    return ok


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM25")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--seconds", type=float, default=60.0)
    ap.add_argument("--outdir", default=r"F:\基于ESP32的桌面语音陪伴机器人\_work\captures")
    ap.add_argument("--label", default="")
    ap.add_argument("--exit-after-wav", type=int, default=0,
                    help="stop as soon as N complete WAVs are captured (0 = run full window)")
    args = ap.parse_args()

    stamp = now_stamp()
    tag = stamp + (("-" + args.label) if args.label else "")
    outdir = os.path.join(args.outdir, tag)
    os.makedirs(outdir, exist_ok=True)
    logpath = os.path.join(outdir, "serial.log")

    logf = open(logpath, "wb")
    print("LISTENER_READY port=%s baud=%d window=%.0fs out=%s"
          % (args.port, args.baud, args.seconds, outdir), flush=True)

    try:
        ser = serial.Serial(args.port, args.baud, timeout=0.2, exclusive=True)
    except Exception as exc:  # noqa: BLE001
        print("PORT_OPEN_FAILED %r" % (exc,), flush=True)
        logf.close()
        return 4

    # Keep DTR/RTS in the idle state; opening the port still triggers the
    # USB-Serial-JTAG chip reset, which is expected and harmless.
    try:
        ser.dtr = False
        ser.rts = False
    except Exception:  # noqa: BLE001
        pass

    deadline = time.time() + args.seconds
    pending = bytearray()
    payload = bytearray()
    expected = -1
    state = "text"
    wav_index = 0
    complete_count = 0
    results = []
    wav_paths = []

    def emit_text(raw):
        if not raw:
            return
        for line in ANSI.sub("", raw.decode("latin-1", "replace")).splitlines():
            line = line.rstrip()
            if line:
                print("LOG " + "".join(c if 32 <= ord(c) < 127 else "." for c in line),
                      flush=True)

    def flush_payload(complete):
        nonlocal payload, expected, wav_index, state, complete_count
        if complete:
            complete_count += 1
        wav_index += 1
        path = os.path.join(outdir, "capture-%d.wav" % wav_index)
        with open(path, "wb") as fh:
            fh.write(bytes(payload))
        print("WAV_SAVED index=%d expected=%d received=%d complete=%d path=%s"
              % (wav_index, expected, len(payload), 1 if complete else 0, path), flush=True)
        wav_paths.append(path)
        results.append((path, expected, len(payload), complete))
        payload = bytearray()
        expected = -1
        state = "text"

    try:
        while time.time() < deadline:
            if args.exit_after_wav and complete_count >= args.exit_after_wav:
                drain_until = time.time() + 0.8
                while time.time() < drain_until:
                    tail = ser.read(8192)
                    if tail:
                        logf.write(tail)
                        logf.flush()
                print("EXIT_AFTER_WAV complete=%d" % complete_count, flush=True)
                break
            chunk = ser.read(8192)
            if not chunk:
                continue
            logf.write(chunk)
            logf.flush()
            pending += chunk
            while True:
                if state == "payload":
                    if not pending:
                        break
                    need = expected - len(payload)
                    if need <= 0:
                        flush_payload(len(payload) >= expected)
                        continue
                    take = min(need, len(pending))
                    payload += pending[:take]
                    del pending[:take]
                    if len(payload) >= expected:
                        flush_payload(True)
                    continue
                # text state
                idx = pending.find(WAV_MARK)
                if idx < 0:
                    if len(pending) > 64:
                        emit_text(bytes(pending[:-64]))
                        del pending[:-64]
                    break
                if idx:
                    emit_text(bytes(pending[:idx]))
                    del pending[:idx]
                after = bytes(pending[len(WAV_MARK):])
                nl = after.find(b"\n")
                if nl < 0:
                    if len(after) > 32:
                        emit_text(bytes(pending))
                        pending.clear()
                    break
                try:
                    expected = int(after[:nl].strip())
                except ValueError:
                    emit_text(bytes(pending[:len(WAV_MARK) + nl + 1]))
                    del pending[:len(WAV_MARK) + nl + 1]
                    continue
                del pending[:len(WAV_MARK) + nl + 1]
                print("WAV_EXPECTED=%d" % expected, flush=True)
                payload = bytearray()
                state = "payload"
    finally:
        ser.close()
        logf.close()

    if state == "payload" and expected > 0:
        flush_payload(len(payload) >= expected)

    text = ""
    if os.path.exists(logpath):
        text = open(logpath, "rb").read().decode("latin-1", "replace")

    print("--- summary ---", flush=True)
    print("WAKE_COUNT=%d" % len(re.findall(r"ASR wake event accepted", text)), flush=True)
    print("SPEECH_DETECTED=%d" % len(re.findall(r"Speech detected", text)), flush=True)
    print("SILENCE_STOP_LINES=%d" % len(re.findall(r"Silence detected; stopping", text)), flush=True)
    print("MAX_DURATION_LINES=%d" % len(re.findall(r"Maximum recording duration", text)), flush=True)
    print("VAD_LINES=%d" % len(re.findall(r"VAD block=", text)), flush=True)
    print("WAV_END_LINES=%d" % len(re.findall(r"WAV_END", text)), flush=True)

    if not results:
        print("RESULT=NO_WAV_MARKER log=%s" % logpath, flush=True)
        return 3

    all_ok = True
    for path, exp, got, complete in results:
        ok = analyze(path) if got else False
        all_ok = all_ok and ok and complete
    print("RESULT=%s wavs=%d log=%s"
          % ("WAV_COMPLETE" if all_ok else "WAV_INCOMPLETE", len(results), logpath), flush=True)
    return 0 if all_ok else 2


if __name__ == "__main__":
    sys.exit(main())
