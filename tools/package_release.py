#!/usr/bin/env python3
import argparse
import hashlib
import json
from pathlib import Path
import shutil


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--version", default="0.1.0-dev")
    args = parser.parse_args()
    root = Path(__file__).resolve().parent.parent
    output = root / "release" / args.version
    output.mkdir(parents=True, exist_ok=True)
    p4 = output / "p4"
    c6 = output / "c6"
    p4.mkdir(exist_ok=True)
    c6.mkdir(exist_ok=True)
    shutil.copy2(root / "build/ai_universal_controller.bin", p4 / "ai_universal_controller.bin")
    shutil.copy2(root / "build/bootloader/bootloader.bin", p4 / "bootloader.bin")
    shutil.copy2(root / "build/partition_table/partition-table.bin", p4 / "partition-table.bin")
    shutil.copy2(root / "c6/build/network_adapter.bin", c6 / "network_adapter.bin")
    resources = output / "sdcard"
    if resources.exists():
        shutil.rmtree(resources)
    shutil.copytree(root / "resources/sdcard", resources)
    forbidden = {"credentials.json", "wifi.json"}
    for path in resources.rglob("*"):
        if path.is_file() and path.name in forbidden and "example" not in path.name:
            raise SystemExit(f"Real configuration must not be packaged: {path}")
    manifest = {
        "version": args.version,
        "board": "JC4880P443C_I_W-V3",
        "p4_flash": {
            "0x2000": "p4/bootloader.bin",
            "0x9000": "p4/partition-table.bin",
            "0x20000": "p4/ai_universal_controller.bin"
        },
        "c6_firmware": "c6/network_adapter.bin",
        "resource_install_preserves_existing_files": True
    }
    (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    files = sorted(path for path in output.rglob("*") if path.is_file() and path.name != "SHA256SUMS")
    checksums = "".join(f"{digest(path)}  {path.relative_to(output).as_posix()}\n" for path in files)
    (output / "SHA256SUMS").write_text(checksums)
    print(output)
    print(digest(p4 / "ai_universal_controller.bin"))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
