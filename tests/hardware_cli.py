#!/usr/bin/env python3
import argparse
import codecs
import os
import time

import serial


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="/dev/ttyACM0")
    parser.add_argument("--command", action="append")
    parser.add_argument("--credentials-env", action="store_true")
    parser.add_argument("--wifi-env", action="store_true")
    parser.add_argument("--expect")
    parser.add_argument("--seconds", type=float, default=20)
    args = parser.parse_args()
    commands = []
    if args.credentials_env:
        value = os.environ.get("CONTROLLER_CREDENTIALS_JSON")
        if not value:
            raise SystemExit("CONTROLLER_CREDENTIALS_JSON is not set")
        commands.append(("PROVISION_CREDENTIALS " + value, "PROVISION_CREDENTIALS OK"))
    if args.wifi_env:
        value = os.environ.get("CONTROLLER_WIFI_JSON")
        if not value:
            raise SystemExit("CONTROLLER_WIFI_JSON is not set")
        commands.append(("PROVISION_WIFI " + value, "PROVISION_WIFI OK"))
    for command in args.command or []:
        if command.startswith("DELAY:"):
            commands.append(("", command[6:]))
            continue
        if command.startswith("WAIT_ANY:"):
            commands.append((None, "ANY:" + command[9:]))
            continue
        if command.startswith("WAIT:"):
            commands.append((None, command[5:]))
            continue
        expected = args.expect or command.split(" ", 1)[0] + " OK"
        commands.append((command, expected))
    if not commands:
        raise SystemExit("No command requested")

    port = serial.Serial()
    port.port = args.port
    port.baudrate = 115200
    port.timeout = 0.2
    port.write_timeout = 1
    port.dtr = False
    port.rts = False
    print("Waiting for provisioning service", flush=True)
    with port:
        print("Serial port open", flush=True)
        decoder = codecs.getincrementaldecoder("utf-8")(errors="replace")
        received = bytearray()
        sync_deadline = time.monotonic() + 45
        while time.monotonic() < sync_deadline:
            data = port.read(port.in_waiting or 1)
            if data:
                received.extend(data)
                print(decoder.decode(data), end="", flush=True)
            if b"PROVISION_READY" in received or b"PING OK" in received:
                break
        else:
            print("\nProvisioning service did not respond")
            return 1
        if not any(command == "PING" for command, _ in commands):
            commands.insert(0, ("PING", "PING OK"))

        for command, expected in commands:
            if command == "PING" and expected == "PING OK":
                continue
            if command == "":
                time.sleep(float(expected))
                continue
            received.clear()
            if command is not None:
                port.write(command.encode("utf-8") + b"\n")
            deadline = time.monotonic() + args.seconds
            while time.monotonic() < deadline:
                data = port.read(port.in_waiting or 1)
                if data:
                    received.extend(data)
                    print(decoder.decode(data), end="", flush=True)
                if expected.startswith("ANY:"):
                    if any(token.encode() in received for token in expected[4:].split("|")):
                        break
                elif expected.encode() in received:
                    break
            else:
                print("\nMissing response: " + expected)
                return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
