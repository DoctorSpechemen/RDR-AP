"""Build rdr1.apworld from the rdr1 source folder.

Archipelago's own builder adds "version" / "compatible_version" (the apworld container version) to archipelago.json when it
packs an apworld; the source copy must not have them (Archipelago's test_world_manifest checks that). Without them an
installed apworld is read as world version 0.0.0 and the template YAML refuses to generate. So they are added here, in the
built file only.

Usage: python tools/build_apworld.py [source_dir] [output.apworld]
"""
import json
import os
import sys
import zipfile

CONTAINER_VERSION = 7


def build(src: str, out: str) -> None:
    name = os.path.basename(os.path.normpath(src))
    with open(os.path.join(src, "archipelago.json"), encoding="utf-8") as f:
        manifest = json.load(f)
    manifest.setdefault("version", CONTAINER_VERSION)
    manifest.setdefault("compatible_version", CONTAINER_VERSION)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for root, dirs, files in os.walk(src):
            dirs[:] = sorted(d for d in dirs if d != "__pycache__")
            for file in sorted(files):
                path = os.path.join(root, file)
                arc = os.path.join(name, os.path.relpath(path, src)).replace(os.sep, "/")
                if arc == f"{name}/archipelago.json":
                    z.writestr(arc, json.dumps(manifest, indent=2) + "\n")
                else:
                    z.write(path, arc)
    print(f"built {out}: world_version {manifest.get('world_version')}, container {manifest['version']}")


if __name__ == "__main__":
    build(sys.argv[1] if len(sys.argv) > 1 else "rdr1", sys.argv[2] if len(sys.argv) > 2 else "rdr1.apworld")
