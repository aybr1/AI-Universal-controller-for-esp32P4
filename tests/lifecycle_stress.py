#!/usr/bin/env python3
import argparse
import re
import time

import serial


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="/dev/ttyACM0")
    parser.add_argument("--cycles", type=int, default=100)
    parser.add_argument("--timeout", type=float, default=10)
    args = parser.parse_args()
    port = serial.Serial()
    port.port = args.port
    port.baudrate = 115200
    port.timeout = 0.2
    port.write_timeout = 2
    port.dtr = False
    port.rts = False
    received = bytearray()

    def wait_for(token, timeout):
        nonlocal received
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            data = port.read(port.in_waiting or 1)
            if data:
                received.extend(data)
            if token in received:
                return True
        print("Missing:", token.decode("utf-8", "replace"))
        print(received[-4000:].decode("utf-8", "replace"))
        return False

    with port:
        if not wait_for(b"PROVISION_READY", 45):
            return 1
        port.write(b"AUTOSTART_OFF\n")
        if not wait_for(b"AUTOSTART_OFF OK", args.timeout):
            return 1
        internal_samples = []
        psram_samples = []
        retries = 0
        started = time.monotonic()
        for cycle in range(1, args.cycles + 1):
            received.clear()
            port.write(b"RUN main.py\n")
            if not wait_for(b"OK 42", args.timeout):
                return 1
            received.clear()
            port.write(b"RESET\n")
            if not wait_for(b"RESET OK", args.timeout):
                return 1
            match = None
            for attempt in range(2):
                received.clear()
                port.write(b"MEM\n")
                if wait_for(b"MEM OK", args.timeout):
                    match = re.search(rb"MEM internal=(\d+) internal_min=(\d+) psram=(\d+) psram_min=(\d+)", received)
                    if match:
                        break
                if attempt == 0:
                    retries += 1
                    print(f"Retrying MEM at cycle={cycle}", flush=True)
            if not match:
                print("Unrecognized or missing MEM response:")
                print(received[-4000:].decode("utf-8", "replace"))
                return 1
            internal_samples.append(int(match.group(1)))
            psram_samples.append(int(match.group(3)))
            if cycle == 1 or cycle % 10 == 0:
                print(f"cycle={cycle} internal={internal_samples[-1]} psram={psram_samples[-1]}", flush=True)
        elapsed = time.monotonic() - started
        print(f"LIFECYCLE_STRESS_OK cycles={args.cycles} seconds={elapsed:.1f} mem_retries={retries}")
        print(f"INTERNAL first={internal_samples[0]} last={internal_samples[-1]} min={min(internal_samples)} max={max(internal_samples)}")
        print(f"PSRAM first={psram_samples[0]} last={psram_samples[-1]} min={min(psram_samples)} max={max(psram_samples)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
