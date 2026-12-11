#!/usr/bin/env python3
"""Restore the checksum-pinned gView SDK used by the desktop."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tarfile
import tempfile

VERSION = "0.0.15"
REVISION = "b5004885c288"
DIGESTS = {
    "windows-llvm-mingw-x64": "221a1ff77507e172b5a998eb48ce170e43d87de7a4b58297027f5170b554712b",
    "linux-clang-x64": "e0e8cb6548ef0dafb4a3ca4639cecc31a33cbcc3c302d10004b055ade0ee331a",
    "linux-clang-arm64": "8b5db14c5e8e0dd7e111914d625481d105ed22e765a750f841baf7e1e7782d6c",
    "macos-clang-arm64": "0460ce9177a98395d2bfd8aaa320237895c93ccb12a52f12583cf3dbac705d1c",
}


def write_consumer_packages(sdk, destination, profile):
    slate = sdk / "share" / "slate"
    desktop = slate / "gcanvas"
    codecs = slate / "gcanvas_freetype"
    windows = profile.startswith("windows-")
    archives = ("libfreetype.dll.a", "libpng16.dll.a", "libz.dll.a") if windows else (
        "libfreetype.a", "libpng16.a", "libz.a")
    shared_libraries = {"freetype", "png16", "z", "libcmeta_cmeta.a", "libsalts.dll.a",
                        "libsalts.so", "libsalts.dylib"}
    shared_runtime = {"libfreetype.dll", "libpng16.dll", "libz.dll", "libsalts.dll",
                      "libsalts.so", "libsalts.dylib"}
    if windows:
        # The Windows gCanvas libraries use native threads and import no
        # pthread symbols. The producer carries this generic link flag.
        shared_libraries.add("pthread")

    # Keep the producer's link order and flags. ClearTTY supplies the shared
    # Salts SDKs and uses the exact codec libraries from this release archive.
    graphics = json.loads((desktop / "pkg.json").read_text(encoding="utf-8"))
    graphics["public"]["libs"] = [entry for entry in graphics["public"]["libs"]
                                  if Path(entry).name not in shared_libraries]
    if windows:
        graphics["public"]["libs"].append("c++")
    graphics["runtimeBins"] = [entry for entry in graphics["runtimeBins"]
                               if Path(entry).name not in shared_runtime]
    codec = json.loads((codecs / "pkg.json").read_text(encoding="utf-8"))
    codec["public"]["libs"] = [f"../../../lib/{entry}" for entry in archives]
    for directory, package in ((desktop, graphics), (codecs, codec)):
        usage = package["public"]
        # The SDK also contains CMeta headers. Treat the SDK's include paths
        # as system headers just like the separately restored Salts headers.
        for entry in dict.fromkeys(usage.pop("includeDirs")):
            include = (destination / (directory / entry).resolve().relative_to(sdk)).as_posix()
            usage["flags"].append(f"-isystem{include}")
        target = directory / "cleartty-pkg.json"
        payload = json.dumps(package, indent=2) + "\n"
        if target.is_file() and target.read_text(encoding="utf-8") == payload:
            continue
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=directory,
                                         delete=False) as output:
            output.write(payload)
        Path(output.name).replace(target)


def restore(profile, directory):
    directory.mkdir(parents=True, exist_ok=True)
    filename = f"gView-{VERSION}-slate-{profile}-{REVISION}.tar"
    archive = directory / filename
    destination = directory / profile
    digest = DIGESTS[profile]
    marker = ".archive-sha256"
    if destination.is_dir():
        if (destination / marker).is_file() and (destination / marker).read_text().strip() == digest:
            write_consumer_packages(destination, destination, profile)
            print(destination)
            return
        raise ValueError(f"Existing SDK directory does not match the pinned archive: {destination}")

    with tempfile.TemporaryDirectory(dir=directory) as work:
        work = Path(work)
        source = archive if archive.is_file() else work / filename
        if source != archive:
            url = f"https://github.com/qigao/gView/releases/download/v{VERSION}/{filename}"
            subprocess.run(["curl", "--fail", "--location", "--retry", "3",
                            "--proto", "=https", "--proto-redir", "=https",
                            "--output", str(source), url], check=True)
        with source.open("rb") as stream:
            if hashlib.file_digest(stream, "sha256").hexdigest() != digest:
                raise ValueError(f"Unexpected SHA-256 for {source}")
        extracted = work / "sdk"
        with tarfile.open(source) as bundle:
            bundle.extractall(extracted, filter="data")
        write_consumer_packages(extracted, destination, profile)
        (extracted / marker).write_text(digest + "\n", encoding="ascii")
        if source != archive:
            source.replace(archive)
        extracted.rename(destination)
    print(destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", choices=DIGESTS)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    restore(args.profile, args.directory.resolve())


if __name__ == "__main__":
    main()
