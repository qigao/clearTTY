#!/usr/bin/env python3
"""Stage a Windows runtime with Slate and build its portable ZIP."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parent.parent


def redist_files():
    vsdevcmd = Path(os.environ["VSDEVCMD_BAT"]).resolve(strict=True)
    env = os.environ | {"CLEARTTY_VSDEV_SCRIPT": str(vsdevcmd)}
    command = ('cmd.exe /d /s /c "call "%CLEARTTY_VSDEV_SCRIPT%" '
               '-arch=x64 -host_arch=x64 >nul && set VCToolsRedistDir"')
    output = subprocess.check_output(command, executable=os.environ["ComSpec"],
                                     env=env, text=True)
    prefix, _, redist = output.strip().partition("=")
    if prefix.lower() != "vctoolsredistdir" or not redist:
        raise RuntimeError("VsDevCmd did not identify the compiler redistributables")
    directories = list((Path(redist) / "x64").glob("Microsoft.*.CRT"))
    if len(directories) != 1:
        raise RuntimeError("Expected one x64 CRT directory in the selected compiler")
    files = sorted(directories[0].glob("*.dll"))
    if not {"vcruntime140.dll", "msvcp140.dll"} <= {file.name for file in files}:
        raise RuntimeError("The selected compiler CRT payload is incomplete")
    return files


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
            "--targets", "cleartty", "cleartty-icat", "cleartty-config",
            "--components", "runtime", "--prefix", prefix)
        if preset == "release-msvc":
            for file in redist_files():
                shutil.copy2(file, prefix / "bin" / file.name)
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
    parser.add_argument("--preset", default=os.environ.get("CLEARTTY_BUILD_PRESET"),
                        choices=["release-msvc", "release-mingw"])
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--verify", type=Path)
    args = parser.parse_args()
    if args.preset is None:
        parser.error("--preset is required")
    package(args.preset, args.build_dir.resolve())
    if args.verify:
        run(args.verify.resolve())


if __name__ == "__main__":
    main()
