"""Compare a reference voice clip with our own TTS output.

Reports: duration, speech/pause split, RMS, F0 stats (mean/std/range) and, if
faster-whisper is importable, the transcription with per-character timing so the
speaking rate (characters per second of speech) comes out.

Usage: python tools/voice_compare.py <wav> [<wav> ...]
"""

import sys
import wave

import numpy as np


def load(path):
    with wave.open(path, "rb") as w:
        assert w.getnchannels() == 1 and w.getsampwidth() == 2
        rate = w.getframerate()
        data = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16)
    return rate, data.astype(np.float32)


def f0_track(x, rate, frame=640, hop=320):
    """Autocorrelation pitch per frame; returns voiced F0 values."""
    out = []
    for start in range(0, len(x) - frame, hop):
        seg = x[start:start + frame]
        if np.sqrt(np.mean(seg ** 2)) < 300:
            continue
        seg = seg - seg.mean()
        corr = np.correlate(seg, seg, mode="full")[frame - 1:]
        lo, hi = int(rate / 400), int(rate / 70)   # 70..400 Hz
        if hi >= len(corr):
            continue
        peak = lo + int(np.argmax(corr[lo:hi]))
        if corr[0] <= 0 or corr[peak] / corr[0] < 0.3:
            continue
        out.append(rate / peak)
    return np.array(out)


def segments(x, rate, thresh=250, min_gap=0.12):
    frame = int(rate * 0.02)
    rms = np.array([np.sqrt(np.mean(x[i:i + frame] ** 2))
                    for i in range(0, len(x) - frame, frame)])
    voiced = rms > thresh
    segs, start = [], None
    for i, v in enumerate(voiced):
        if v and start is None:
            start = i
        elif not v and start is not None:
            if (i - start) * 0.02 >= 0.05:
                segs.append((start * 0.02, i * 0.02))
            start = None
    if start is not None:
        segs.append((start * 0.02, len(voiced) * 0.02))
    merged = []
    for s in segs:
        if merged and s[0] - merged[-1][1] < min_gap:
            merged[-1] = (merged[-1][0], s[1])
        else:
            merged.append(list(s))
    return [tuple(m) for m in merged]


def report(path):
    rate, x = load(path)
    dur = len(x) / rate
    segs = segments(x, rate)
    speech = sum(b - a for a, b in segs)
    f0 = f0_track(x, rate)
    rms = np.sqrt(np.mean(x ** 2))
    print(f"\n=== {path}")
    print(f"duration {dur:.2f} s | speech {speech:.2f} s | pauses {dur - speech:.2f} s "
          f"({len(segs)} segments)")
    print(f"overall RMS {rms:.0f} ({20 * np.log10(max(rms, 1) / 32768):.1f} dBFS)")
    if len(f0):
        print(f"F0 mean {f0.mean():.1f} Hz | std {f0.std():.1f} Hz | "
              f"range {np.percentile(f0, 5):.0f}-{np.percentile(f0, 95):.0f} Hz")
    try:
        from faster_whisper import WhisperModel
    except ImportError:
        print("(faster-whisper not installed in this interpreter)")
        return
    model = WhisperModel(r"F:\dsh-cache\models\faster-whisper-small", device="cpu",
                         compute_type="int8")
    segs_t, info = model.transcribe(path, language="zh", beam_size=5,
                                    word_timestamps=True, vad_filter=True)
    text, chars = "", 0
    for s in segs_t:
        text += s.text
        for w in s.words:
            chars += len(w.word.strip())
    speak = max(speech, 0.1)
    print(f"text[{chars} chars]: {text.strip()}")
    print(f"rate: {chars / speak:.1f} chars per speech-second")


if __name__ == "__main__":
    for p in sys.argv[1:]:
        report(p)
