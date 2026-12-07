#!/usr/bin/env python3
"""Capture the board's serial log across one cloud voice turn.

Opens COM25, resets the chip, timestamps every line relative to the reset,
and stops a few seconds after the turn finishes (or on timeout).

  python cloud_log.py --port COM25 --timeout 200 --exit-after-turn 1
"""
from __future__ import annotations

import argparse
import re
import sys
import time
from pathlib import Path

import serial

ANSI = re.compile(r"\x1b\[[0-9;]*m")
ROOT = Path(__file__).resolve().parents[1] / "_work"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM25")
    ap.add_argument("--timeout", type=float, default=200.0)
    ap.add_argument("--exit-after-turn", type=int, default=1)
    ap.add_argument("--out", default=None)
    args = ap.parse_args()

    stamp = time.strftime("%Y%m%d-%H%M%S")
    out_dir = ROOT / "captures" / f"{stamp}-cloud-turn"
    out_dir.mkdir(parents=True, exist_ok=True)
    log_path = Path(args.out) if args.out else out_dir / "serial.log"

    with serial.Serial(args.port, 115200, timeout=0.2) as port:
        port.setDTR(False)
        port.setRTS(True)
        time.sleep(0.15)
        port.setRTS(False)
        t0 = time.time()
        print(f"LISTENER_READY port={args.port} timeout={args.timeout:.0f}s "
              f"log={log_path}", flush=True)

        turns = 0
        booted = False
        buffer = b""
        last_activity = t0
        with open(log_path, "w", encoding="utf-8", errors="replace") as fh:
            while time.time() - t0 < args.timeout:
                chunk = port.read(4096)
                if not chunk:
                    if turns >= args.exit_after_turn and \
                            time.time() - last_activity > 4.0:
                        break
                    continue
                buffer += chunk
                last_activity = time.time()
                while b"\n" in buffer:
                    raw, buffer = buffer.split(b"\n", 1)
                    text = ANSI.sub("", raw.decode("utf-8", "replace")).strip()
                    if not text:
                        continue
                    ms = (time.time() - t0) * 1000
                    line = f"[{ms:8.0f} ms] {text}"
                    print(line, flush=True)
                    fh.write(line + "\n")
                    fh.flush()
                    # Output that was still in the USB CDC buffer before the
                    # reset can show up on the first read; only count turns once
                    # this boot's own banner has been seen.
                    if "Always-listen mode" in text or "Calling app_main" in text:
                        booted = True
                    if booted and ("Cloud TTS played" in text or
                    "Cloud TTS streamed" in text or
                                   "Cloud turn aborted" in text):
                        turns += 1
    print(f"RESULT=turns={turns} log={log_path}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
