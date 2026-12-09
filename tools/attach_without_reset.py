"""Attach to a running board without resetting it.

Waits for the port to appear (the board is already running on its battery),
opens it with DTR/RTS deasserted so the USB-Serial-JTAG does not reset the chip,
then logs for N seconds.
"""

import argparse
import time
import serial

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM25")
    ap.add_argument("--wait", type=int, default=90)
    ap.add_argument("--seconds", type=int, default=40)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()

    deadline = time.time() + a.wait
    while time.time() < deadline:
        try:
            s = serial.Serial()
            s.port = a.port
            s.baudrate = 115200
            s.timeout = 0.1
            s.dtr = False
            s.rts = False
            s.open()
            break
        except Exception:
            time.sleep(0.5)
    else:
        print("PORT_NEVER_APPEARED")
        return

    s.dtr = False
    s.rts = False
    print("ATTACHED", flush=True)
    t0 = time.time()
    with open(a.out, "wb") as fh:
        while time.time() - t0 < a.seconds:
            data = s.read(8192)
            if data:
                fh.write(data)
                fh.flush()
    s.close()
    print("DONE", int(time.time() - t0), "s")

if __name__ == "__main__":
    main()
