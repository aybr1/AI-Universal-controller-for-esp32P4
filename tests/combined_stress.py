#!/usr/bin/env python3
import argparse
import re
import time

import serial


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="/dev/ttyACM0")
    parser.add_argument("--minutes", type=float, default=120)
    parser.add_argument("--agent-interval", type=float, default=300)
    parser.add_argument("--mem-interval", type=float, default=60)
    parser.add_argument("--asr", action="store_true")
    args = parser.parse_args()
    port = serial.Serial()
    port.port = args.port
    port.baudrate = 115200
    port.timeout = 0.2
    port.write_timeout = 2
    port.dtr = False
    port.rts = False
    received = bytearray()

    def wait_for(token, timeout=30):
        received.clear()
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            data = port.read(port.in_waiting or 1)
            if data:
                received.extend(data)
            if token in received:
                return True
        print(f"Missing {token!r}: {received[-2000:]!r}", flush=True)
        return False

    def command(text, expected=None, timeout=30):
        port.write(text.encode() + b"\n")
        return wait_for((expected or text + " OK").encode(), timeout)

    with port:
        if not wait_for(b"PROVISION_READY", 45):
            return 1
        if not command("COMBO_LOAD_START") or not wait_for(b"COMBO_PANEL_READY", 10):
            return 1
        if args.asr:
            if not command("ASR"):
                return 1
            print("ASR recording for 4 seconds", flush=True)
            time.sleep(4)
            if not command("ASR") or not wait_for(b"ASR:", 90):
                return 1
            print(received.decode("utf-8", "replace"), flush=True)

        started = time.monotonic()
        deadline = started + args.minutes * 60
        next_mem = started
        next_agent = started
        internal_low = None
        psram_low = None
        agent_times = []
        mem_retries = 0
        agent_rounds = 0
        while time.monotonic() < deadline:
            now = time.monotonic()
            if now >= next_agent:
                agent_started = time.monotonic()
                if not command("AGENT Read main.py with read_file and briefly report its actual output. Do not modify files.", "AGENT OK", timeout=10):
                    return 1
                if not wait_for(b"Agent state", 150) or b"Agent state 2" not in received:
                    return 1
                elapsed = time.monotonic() - agent_started
                agent_times.append(elapsed)
                agent_rounds += 1
                print(f"COMBO_AGENT_OK round={agent_rounds} seconds={elapsed:.2f}", flush=True)
                next_agent = time.monotonic() + args.agent_interval
                continue
            if now >= next_mem:
                matched = False
                for attempt in range(2):
                    if not command("MEM", timeout=10):
                        continue
                    match = re.search(rb"internal_min=(\d+).*psram_min=(\d+)", received)
                    if match:
                        internal = int(match.group(1))
                        psram = int(match.group(2))
                        internal_low = internal if internal_low is None else min(internal_low, internal)
                        psram_low = psram if psram_low is None else min(psram_low, psram)
                        print(f"COMBO_MEM internal_min={internal} psram_min={psram}", flush=True)
                        matched = True
                        break
                if not matched:
                    return 1
                mem_retries += attempt
                next_mem = time.monotonic() + args.mem_interval
                continue
            time.sleep(min(0.2, max(0, deadline - time.monotonic())))

        stop_started = time.monotonic()
        if not command("STOP", timeout=10):
            return 1
        stop_ms = (time.monotonic() - stop_started) * 1000
        if not command("RESET", timeout=10) or not command("RUN main.py", "RUN OK", timeout=10) or not wait_for(b"OK 42", 10):
            return 1
        elapsed = time.monotonic() - started
        print(f"COMBO_STRESS_OK seconds={elapsed:.1f} agent_rounds={agent_rounds} mem_retries={mem_retries}")
        print(f"COMBO_MEMORY_LOW internal={internal_low} psram={psram_low}")
        print(f"COMBO_TIMING agent_max={max(agent_times, default=0):.2f} stop_ms={stop_ms:.1f}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
