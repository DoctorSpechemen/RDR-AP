"""Set the template YAML's "requires: version" to the world's own minimum Archipelago version.

Archipelago writes the version of the install that GENERATED the template into that line. A template made from a development
checkout then demands a version that is not released yet, and nobody can generate with it (Beta 3.1 - 4.1 shipped "0.6.9").

Usage: python tools/fix_template.py <template.yaml> [source_dir]
"""
import json
import os
import re
import sys


def fix(template: str, src: str = "rdr1") -> None:
    with open(os.path.join(src, "archipelago.json"), encoding="utf-8") as f:
        minimum = json.load(f)["minimum_ap_version"]
    with open(template, encoding="utf-8") as f:
        text = f.read()
    text, count = re.subn(r"(?m)^(requires:\n  version: )\S+", r"\g<1>" + minimum, text)
    if count != 1:
        raise SystemExit(f"{template}: no 'requires: version' line found")
    with open(template, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(f"{template}: requires Archipelago {minimum}")


if __name__ == "__main__":
    fix(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else "rdr1")
