#!/usr/bin/env python3
"""Generate diagnostic 16 kHz/mono/16-bit WAVs for the speaker path."""
import math
import struct
import wave

RATE = 16000
OUT = r"F:\基于ESP32的桌面语音陪伴机器人\_work\captures"


def write_wav(name, samples):
    path = OUT + "\\" + name
    with wave.open(path, "wb") as handle:
        handle.setnchannels(1)
        handle.setsampwidth(2)
        handle.setframerate(RATE)
        handle.writeframes(b"".join(
            struct.pack("<h", max(-32768, min(32767, int(s)))) for s in samples))
    print("wrote %s (%d samples, %.2f s)" % (path, len(samples),
                                             len(samples) / RATE))


def tone(freq, seconds, dbfs):
    amplitude = 32767.0 * (10.0 ** (dbfs / 20.0))
    total = int(RATE * seconds)
    ramp = int(RATE * 0.008)
    out = []
    for i in range(total):
        value = amplitude * math.sin(2 * math.pi * freq * i / RATE)
        if i < ramp:
            value *= i / ramp
        elif total - i < ramp:
            value *= (total - i) / ramp
        out.append(value)
    return out


write_wav("diag-silence-3s.wav", [0] * (RATE * 3))
write_wav("diag-sine1k-20dbfs.wav", tone(1000.0, 3.0, -20.0))
write_wav("diag-sine1k-6dbfs.wav", tone(1000.0, 3.0, -6.0))
