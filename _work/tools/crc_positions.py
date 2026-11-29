#!/usr/bin/env python3
"""Position-probe: which bytes does the device actually receive?"""
import time

import serial

PORT = "COM25"


def checksum(data):
    total = 0
    for byte in data:
        total = (total * 31 + byte) & 0xFFFFFFFF
    return total


def run(label, payload):
    crc = checksum(payload)
    port = serial.Serial(PORT, 115200, timeout=0.2)
    time.sleep(2.5)
    port.reset_input_buffer()
    port.write(("PCM_BEGIN:%d:%08x\n" % (len(payload), crc)).encode())
    port.flush()
    port.write(payload)
    port.flush()
    deadline = time.time() + 6
    buf = b""
    while time.time() < deadline:
        data = port.read(4096)
        if not data:
            continue
        buf += data
        if b"PCM_PLAYED" in buf or b"PCM_CRC_MISMATCH" in buf:
            break
    port.close()
    got = "OK"
    for line in buf.decode("ascii", "replace").splitlines():
        if "checksum mismatch" in line:
            got = line.split("checksum mismatch:")[1].strip()
    print("%-22s len=%-4d sent=%08x dev=%s" % (label, len(payload), crc, got),
          flush=True)


cases = []
cases.append(("one at 0 of 64", bytes([1]) + bytes(63)))
cases.append(("one at 63 of 64", bytes(63) + bytes([1])))
cases.append(("one at 0 of 8", bytes([1]) + bytes(7)))
cases.append(("two bytes 01 02", bytes([1, 2])))
cases.append(("eight bytes 01..08", bytes(range(1, 9))))
cases.append(("64x 0x03", bytes([3]) * 64))
cases.append(("ramp 0..15", bytes(range(16))))
for label, payload in cases:
    run(label, payload)
