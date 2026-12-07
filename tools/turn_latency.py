import io, re, sys

path = sys.argv[1]
lines = io.open(path, encoding="utf-8", errors="replace").read().splitlines()

def ts(line):
    m = re.match(r"\[\s*(\d+) ms\]", line)
    return int(m.group(1)) if m else None

turns = []
cur = None
crashes = 0
for line in lines:
    t = ts(line)
    if t is None:
        continue
    if "stack overflow" in line or "Guru Meditation" in line or "Rebooting" in line:
        crashes += 1
    if "Capture complete" in line:
        cur = {"end": t, "asr": None, "llm": None, "first": None, "ka": None}
        turns.append(cur)
    elif cur is not None:
        m = re.search(r"Cloud ASR upload: (\d+) ms for (\d+) bytes", line)
        if m:
            cur["asr"] = int(m.group(1))
        m = re.search(r"LLM first token in (\d+) ms", line)
        if m:
            cur["llm"] = int(m.group(1))
        m = re.search(r"ka: response 200 after (\d+) ms \(/v1/audio/speech\)", line)
        if m and cur["ka"] is None:
            cur["ka"] = int(m.group(1))
        if "Cloud TTS first audio" in line and cur["first"] is None:
            cur["first"] = t

ok = [c for c in turns if c["first"] is not None]
print(f"turns captured: {len(turns)}, with audio: {len(ok)}, crash markers: {crashes}")
if ok:
    gaps = sorted(c["first"] - c["end"] for c in ok)
    print("\n#  speech_end  ASR  LLM  TTS_ttfb  first_sound  end->sound")
    for i, c in enumerate(ok, 1):
        print(f"{i:>2} {c['end']:>9} {c['asr'] or 0:>5} {c['llm'] or 0:>4} "
              f"{c['ka'] or 0:>7} {c['first']:>10} {c['first'] - c['end']:>9}")
    print(f"\nmedian end->sound: {gaps[len(gaps)//2]} ms   min {gaps[0]}   max {gaps[-1]}")
