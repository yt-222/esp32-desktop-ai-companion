import sys, time, re
import serial

port = sys.argv[1] if len(sys.argv) > 1 else "COM25"
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 25.0

ser = serial.Serial(port, 115200, timeout=0.2)
time.sleep(1.0)          # let the CDC link settle and drain stale bytes
ser.reset_input_buffer()
# hard reset: USB-Serial/JTAG resets on DTR/RTS sequence
ser.setDTR(False)
ser.setRTS(True)
time.sleep(0.15)
ser.setRTS(False)
time.sleep(0.05)
ser.setDTR(True)

start = time.time()
buf = bytearray()
while time.time() - start < secs:
    chunk = ser.read(4096)
    if chunk:
        buf.extend(chunk)
ser.close()

text = buf.decode("utf-8", "replace")
text = re.sub(r"\x1b\[[0-9;]*m", "", text)
with open(r"F:\dsh-cache\tmp\bootlog-wifi.txt", "w", encoding="utf-8") as f:
    f.write(text)
print("BYTES=%d" % len(buf))
print(text)
