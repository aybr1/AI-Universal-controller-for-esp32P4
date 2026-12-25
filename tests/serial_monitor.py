#!/usr/bin/env python3
import argparse
import time

import serial


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="/dev/ttyACM0")
    parser.add_argument("--seconds", type=float, default=900)
    args = parser.parse_args()
    port = serial.Serial()
    port.port = args.port
    port.baudrate = 115200
    port.timeout = 0.2
    port.dtr = False
    port.rts = False
    deadline = time.monotonic() + args.seconds
    with port:
        print("Serial monitor ready", flush=True)
        while time.monotonic() < deadline:
            data = port.read(port.in_waiting or 1)
            if data:
                print(data.decode("utf-8", errors="replace"), end="", flush=True)
    print("\nSERIAL_MONITOR_DONE", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
