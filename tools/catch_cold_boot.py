"""Wait for the board's USB port to disappear and come back, then log without resetting.

Usage: the user unplugs USB (board keeps running on its battery), waits a few
seconds, plugs it back. We attach as soon as it reappears and capture N seconds.
"""

import argparse
import os
import time
import serial

def port_present(name):
    return any(p == name for p in serial.tools.list_ports.comports()) if False else os.path.exists("\\\\.\\" + name)

def try_open(name):
    try:
        s = serial.Serial()
        s.port = name
        s.baudrate = 115200
        s.timeout = 0.1
        s.dtr = False
        s.rts = False
        s.open()
        s.dtr = False
        s.rts = False
        return s
    except Exception:
        return None

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM25")
    ap.add_argument("--seconds", type=int, default=35)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()

    print("WAITING_FOR_UNPLUG", flush=True)
    t0 = time.time()
    while time.time() - t0 < 180:
        s = try_open(a.port)
        if s is None:
            print("UNPLUGGED", flush=True)
            break
        s.close()
        time.sleep(0.5)
    else:
        print("NEVER_UNPLUGGED")
        return

    print("WAITING_FOR_REPLUG", flush=True)
    t0 = time.time()
    s = None
    while time.time() - t0 < 180:
        s = try_open(a.port)
        if s is not None:
            print("ATTACHED_AFTER_REPLUG", flush=True)
            break
        time.sleep(0.3)
    if s is None:
        print("NEVER_REPLUGGED")
        return

    t0 = time.time()
    with open(a.out, "wb") as fh:
        while time.time() - t0 < a.seconds:
            data = s.read(8192)
            if data:
                fh.write(data)
                fh.flush()
    s.close()
    print("DONE", a.out)

if __name__ == "__main__":
    main()
