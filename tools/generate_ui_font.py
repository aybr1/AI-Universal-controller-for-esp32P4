#!/usr/bin/env python3
import argparse
from pathlib import Path
import subprocess


def gb2312_characters():
    characters = set()
    for lead in range(0xA1, 0xFF):
        for trail in range(0xA1, 0xFF):
            try:
                characters.add(bytes((lead, trail)).decode("gb2312"))
            except UnicodeDecodeError:
                pass
    return characters


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--font", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--size", type=int, default=16)
    parser.add_argument("--font-name", default="controller_font_noto_16")
    parser.add_argument("--fallback", default="lv_font_source_han_sans_sc_16_cjk")
    coverage = parser.add_mutually_exclusive_group()
    coverage.add_argument("--ascii-only", action="store_true")
    coverage.add_argument("--gb2312", action="store_true")
    args = parser.parse_args()
    root = Path(__file__).resolve().parent.parent
    characters = set()
    for base, patterns in ((root / "components", ("*.c", "*.h")), (root / "resources" / "sdcard", ("*.py", "*.md", "*.json"))):
        for pattern in patterns:
            for path in base.rglob(pattern):
                characters.update(path.read_text(encoding="utf-8"))
    if args.gb2312:
        characters.update(gb2312_characters())
    symbols = "" if args.ascii_only else "".join(sorted(char for char in characters if ord(char) >= 0x7F))
    converter = root / "tools/font_converter/node_modules/lv_font_conv/lv_font_conv.js"
    node = root / "tools/node/bin/node"
    args.output.parent.mkdir(parents=True, exist_ok=True)
    command = [
        str(node), str(converter),
        "--font", str(args.font.resolve()),
        "-r", "0x20-0x7f",
        "--symbols", symbols,
        "--bpp", "4",
        "--size", str(args.size),
        "--no-compress",
        "--no-prefilter",
        "--format", "lvgl",
        "--force-fast-kern-format",
        "--lv-font-name", args.font_name,
        "--lv-include", "lvgl.h",
    ]
    if args.fallback:
        command.extend(["--lv-fallback", args.fallback])
    command.extend(["-o", str(args.output.resolve())])
    subprocess.run(command, check=True, cwd=root)


if __name__ == "__main__":
    main()
