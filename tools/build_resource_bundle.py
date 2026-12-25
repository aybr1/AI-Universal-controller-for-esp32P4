#!/usr/bin/env python3
import argparse
import struct
from pathlib import Path


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    files = sorted(path for path in args.source.rglob("*") if path.is_file())
    with args.output.open("wb") as output:
        output.write(b"UCRES1\0")
        output.write(struct.pack("<H", len(files)))
        for path in files:
            relative = path.relative_to(args.source).as_posix().encode("utf-8")
            data = path.read_bytes()
            output.write(struct.pack("<HI", len(relative), len(data)))
            output.write(relative)
            output.write(data)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
