#!/usr/bin/env python3
import json
from pathlib import Path
import re


def main():
    source = (Path(__file__).resolve().parent.parent / "components/cloud/agent.c").read_text()
    block = source.split("static const char TOOL_DEFINITIONS[] =", 1)[1].split(";", 1)[0]
    text = "".join(json.loads('"' + part + '"') for part in re.findall(r'"((?:[^"\\]|\\.)*)"', block))
    tools = json.loads(text)
    names = {tool["function"]["name"] for tool in tools}
    required = {"read_file", "write_file", "list_files", "delete_file", "move_file",
                "run_file", "wait_output", "repl", "stop_program", "resources", "web_search", "web_fetch"}
    missing = required - names
    if missing:
        raise SystemExit("Missing tools: " + ", ".join(sorted(missing)))
    print(f"TOOL_JSON_OK {len(tools)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
