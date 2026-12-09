"""Wait for a USB unplug/replug and capture the cold boot log without resetting the chip.

Opening the port is done with DTR/RTS held low, which the USB-Serial-JTAG core does not
interpret as a reset request, so we see the firmware's own boot output rather than a
forced restart.
"""
import argparse
import time

import serial
from serial.tools import list_ports


def port_there(port):
    return any(p.device.upper() == port.upper() for p in list_ports.comports())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM25")
    ap.add_argument("--seconds", type=int, default=60)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()
    out = open(args.out, "wb", buffering=0)
    start = time.time()
    print("waiting for %s to disappear (unplug USB now)" % args.port, flush=True)

    while port_there(args.port) and time.time() - start < 120:
        time.sleep(0.1)
    if port_there(args.port):
        print("port never disappeared", flush=True)
        return 1
    print("port gone; waiting for power-up", flush=True)

    while not port_there(args.port) and time.time() - start < 240:
        time.sleep(0.05)
    if not port_there(args.port):
        print("port never came back", flush=True)
        return 1

    time.sleep(0.05)
    ser = serial.Serial()
    ser.port = args.port
    ser.baudrate = 115200
    ser.timeout = 0.2
    ser.dtr = False
    ser.rts = False
    ser.open()
    print("LISTENING %s" % args.port, flush=True)
    deadline = time.time() + args.seconds
    while time.time() < deadline:
        chunk = ser.read(4096)
        if chunk:
            out.write(chunk)
        else:
            try:
                if not port_there(args.port):
                    break
            except Exception:
                break
    ser.close()
    out.close()
    print("done", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
