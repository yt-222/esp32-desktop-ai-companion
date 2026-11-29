#!/usr/bin/env python3
"""Find the upload condition under which the PCM payload arrives intact."""
import time

import serial

PORT = "COM25"


def checksum(data):
    total = 0
    for byte in data:
        total = (total * 31 + byte) & 0xFFFFFFFF
    return total


def run(label, payload, chunk=0, gap=0.0):
    crc = checksum(payload)
    port = serial.Serial(PORT, 115200, timeout=0.2)
    time.sleep(2.5)
    port.reset_input_buffer()
    port.write(("PCM_BEGIN:%d:%08x\n" % (len(payload), crc)).encode())
    port.flush()
    started = time.time()
    if chunk <= 0:
        port.write(payload)
        port.flush()
    else:
        for offset in range(0, len(payload), chunk):
            port.write(payload[offset:offset + chunk])
            port.flush()
            if gap:
                time.sleep(gap)
    elapsed = time.time() - started
    deadline = time.time() + 10
    buf = b""
    verdict = "NO_REPLY"
    while time.time() < deadline:
        data = port.read(4096)
        if not data:
            continue
        buf += data
        if b"PCM_PLAYED" in buf:
            verdict = "OK"
            break
        if b"PCM_CRC_MISMATCH" in buf:
            verdict = "MISMATCH"
            break
    port.close()
    got = ""
    for line in buf.decode("ascii", "replace").splitlines():
        if "checksum mismatch" in line:
            got = line.split("checksum mismatch:")[1].strip()
    print("%-28s size=%-5d chunk=%-5s gap=%-4s t=%.2fs -> %s %s"
          % (label, len(payload), chunk or "-", gap or "-", elapsed, verdict, got),
          flush=True)


ramp2048 = bytes((i * 7 + 3) & 0xFF for i in range(2048))
ramp256 = ramp2048[:256]
ramp64 = ramp2048[:64]

run("ramp64 fast", ramp64)
run("ramp256 fast", ramp256)
run("ramp2048 fast", ramp2048)
run("ramp2048 64B/2ms", ramp2048, chunk=64, gap=0.002)
run("ramp2048 512B/10ms", ramp2048, chunk=512, gap=0.010)
