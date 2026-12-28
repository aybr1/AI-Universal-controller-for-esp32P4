#!/usr/bin/env python3
import argparse
import time

import serial


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="/dev/ttyACM0")
    parser.add_argument("--seconds", type=int, default=20)
    args = parser.parse_args()

    required = [
        b"AI universal controller hardware baseline",
        b"MPY_READY",
        b"THREAD_LIMIT",
        b"MPY_DEMO_DONE",
        b"Infinite-loop stop result: ESP_OK",
        b"MPY_RESTART_OK",
        b"RESERVED_PIN_BLOCKED",
        b"GPIO_CONFLICT_BLOCKED",
        b"GPIO_AUTHORIZED_OK",
        b"PATH_ESCAPE_BLOCKED",
        b"RAW_MACHINE_BLOCKED",
        b"UCTYPES_BLOCKED",
        b"TRACEBACK_OK",
        b"SECURITY_DONE",
        b"CAUTIOUS_ONCE_OK",
        b"CAUTIOUS_SECOND_BLOCKED",
        b"MODE_ESCALATION_BLOCKED",
        b"NORMAL_REPEAT_OK",
        b"REVOKE_ACTIVE_BLOCKED",
        b"REVOKE_BLOCKED",
        b"AUTONOMOUS_OK",
        b"AUTHORIZATION_DONE",
        b"Print-flood stop result: ESP_OK",
        b"MEMORY_LIMIT_OK",
        b"NORMAL_AFTER_MEMORY",
        b"M1_SELFTEST_DONE",
        b"WORKSPACE_FILE_TOOLS_OK",
        b"WORKSPACE_MANAGER_OK",
        b"WORKSPACE_SELFTEST_OK",
        b"OFFLINE_MAIN_OK 42",
        b"PANEL_API_OK",
        b"PROVISION_READY",
    ]
    received = bytearray()
    hold_until = None
    deadline = time.monotonic() + args.seconds
    port = serial.Serial()
    port.port = args.port
    port.baudrate = 115200
    port.timeout = 0.2
    port.dtr = False
    port.rts = False
    with port:
        while time.monotonic() < deadline:
            data = port.read(port.in_waiting or 1)
            if data:
                received.extend(data)
                print(data.decode("utf-8", errors="replace"), end="", flush=True)
            if all(token in received for token in required):
                if hold_until is None:
                    hold_until = time.monotonic() + 2
                elif time.monotonic() >= hold_until:
                    break

    missing = [token.decode() for token in required if token not in received]
    if missing:
        print("\nMissing markers: " + ", ".join(missing))
        return 1
    if b"Guru Meditation Error" in received:
        print("\nDevice crashed during smoke test")
        return 1
    print("\nSerial smoke test passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
