#!/usr/bin/env python3
"""Package a versioned OTA bundle from the assets directory.

Usage:
    python3 tools/package_bundle.py 1.0.0

Creates build/bundles/<version>/ with a manifest.json and the Lua + RML +
RCSS files. The host's `bmf.install_bundle(path)` installs it at runtime.
Signing is a roadmap item; the manifest currently carries SHA-256 digests.
"""

import argparse
import hashlib
import json
import shutil
from pathlib import Path

BUNDLED_FILES = ("app.lua", "app.rml", "app.rcss")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version", help="bundle version, e.g. 1.0.0")
    parser.add_argument("--assets", default="assets", help="source assets dir")
    parser.add_argument("--out", default=None, help="output bundle dir")
    args = parser.parse_args()

    assets = Path(args.assets)
    out = Path(args.out or f"build/bundles/{args.version}")
    out.mkdir(parents=True, exist_ok=True)

    files = {}
    for name in BUNDLED_FILES:
        source = assets / name
        if not source.is_file():
            raise SystemExit(f"missing asset: {source}")
        shutil.copy2(source, out / name)
        files[name] = hashlib.sha256(source.read_bytes()).hexdigest()

    manifest = {
        "format": 1,
        "version": args.version,
        "engine": "0.1.0",
        "files": files,
    }
    (out / "manifest.json").write_text(
        json.dumps(manifest, indent=2) + "\n", encoding="utf-8"
    )
    print(f"bundle written to {out}")


if __name__ == "__main__":
    main()
