#!/usr/bin/env python3
"""Stage a Windows runtime with Slate and build its portable ZIP."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parent.parent


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def package(preset, build_dir):
    version = json.loads((ROOT / "slate.json").read_text(encoding="utf-8"))["version"]
    stem = f"ClearTTY-{version}-Windows-AMD64"
    packages = build_dir / "packages"
    packages.mkdir(parents=True, exist_ok=True)
    archive = packages / f"{stem}.zip"

    with tempfile.TemporaryDirectory(prefix="stage-", dir=packages) as scratch:
        staging = Path(scratch)
        prefix = staging / stem
        run("slate", "install", "--preset", preset, "--build-dir", build_dir,
            "--targets", "cleartty", "cleartty-icat", "cleartty-open",
            "--components", "runtime", "--prefix", prefix)
        staged_archive = staging / archive.name
        run("slate", "fs", "pack", "-C", staging, staged_archive, stem)
        with staged_archive.open("rb") as source:
            digest = hashlib.file_digest(source, "sha256").hexdigest()
        checksum = staging / f"{archive.name}.sha256"
        checksum.write_text(f"{digest}  {archive.name}\n", encoding="ascii")
        staged_archive.replace(archive)
        checksum.replace(packages / checksum.name)
    print(f"Packaged {archive}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--preset", default="gcanvas-mingw",
                        choices=["gcanvas-mingw"])
    parser.add_argument("--build-dir", type=Path, required=True)
    args = parser.parse_args()
    package(args.preset, args.build_dir.resolve())


if __name__ == "__main__":
    main()
