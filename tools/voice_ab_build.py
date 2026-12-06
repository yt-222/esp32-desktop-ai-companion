"""Build one audition wav: "第 N 号" label (SAPI) + each candidate voice + gap.

Usage: python tools/voice_ab_build.py <out.wav>
"""

import pathlib
import subprocess
import wave

ROOT = pathlib.Path(__file__).resolve().parents[1]
AUD = ROOT / "_work" / "captures" / "voice-audition"
VOICES = ["anna", "bella", "claire", "diana", "alex", "david"]
RATE = 16000


def sapi(text, out):
    ps = (
        "Add-Type -AssemblyName System.Speech; "
        "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer; "
        "$f = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(16000, "
        "[System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen, "
        "[System.Speech.AudioFormat.AudioChannel]::Mono); "
        f"$s.SetOutputToWaveFile('{out}', $f); $s.Speak('{text}'); $s.Dispose()"
    )
    subprocess.run(["powershell", "-NoProfile", "-Command", ps], check=True)


def read(path):
    with wave.open(str(path), "rb") as w:
        assert w.getframerate() == RATE
        return w.readframes(w.getnframes())


def main():
    out = pathlib.Path(__import__("sys").argv[1] if len(__import__("sys").argv) > 1
                       else r"F:\dsh-cache\tmp\voice-ab.wav")
    gap = b"\x00\x00" * int(RATE * 0.5)
    chunks = []
    for i, v in enumerate(VOICES, start=1):
        label = pathlib.Path(r"F:\dsh-cache\tmp") / f"label-{i}.wav"
        sapi(f"{i}号", label)
        chunks += [read(label), read(AUD / f"tts-{v}.wav"), gap]
    with wave.open(str(out), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        for c in chunks:
            w.writeframes(c)
    print("wrote", out, "voices:", ", ".join(f"{i}={v}" for i, v in enumerate(VOICES, 1)))


if __name__ == "__main__":
    main()
