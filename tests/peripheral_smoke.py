#!/usr/bin/env python3
import pathlib
import subprocess
import sys


def main():
    cli = pathlib.Path(__file__).with_name("hardware_cli.py")
    commands = [
        "AUTH_LEVEL 2",
        "GRANT 20",
        "GRANT 28",
        "HARDWARE_TEST",
        "WAIT:HARDWARE_API_OK",
        "REVOKE 20",
        "HARDWARE_REVOKE_TEST",
        "WAIT:REVOKE_PWM_BLOCKED",
        "GRANT 20",
        "HARDWARE_TEST",
        "WAIT:HARDWARE_API_OK",
        "RESET",
        "GRANT 20",
        "HARDWARE_TEST",
        "WAIT:HARDWARE_API_OK",
        "REVOKE 20",
        "AUTH_LEVEL 1",
        "MEM",
    ]
    args = [sys.executable, str(cli), "--seconds", "35"]
    for command in commands:
        args.extend(["--command", command])
    return subprocess.run(args).returncode


if __name__ == "__main__":
    raise SystemExit(main())
