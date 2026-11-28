#!/usr/bin/env python3
"""Restore the exact published Base/CMeta SDK graph for ClearTTY.

Adapted from qigao/stun@765950a .github/scripts/restore-flexui-tango-sdk.py.
The shared vcpkg-cache v0.1.9 URL restore supports ZIP/tar.xz, not these plain tar releases.

The publisher SHA256 digests below select immutable release bytes. Packages
remain separate prefixes; CMake and the real product build consume their
canonical exported targets. All downloads use curl.
"""

import argparse
import hashlib
import json
import os
import pathlib
import subprocess
import tarfile
import tempfile


PROFILES = {
    "linux-clang-x64": "linux-x64",
    "linux-clang-arm64": "linux-arm64",
    "macos-clang-arm64": "macos-arm64",
    "windows-llvm-mingw-x64": "windows-x64",
    "android-x64": "android-x64",
    "android-arm64": "android-arm64",
}

PACKAGES = {
    "salts-base": {
        "repository": "qigao/salts-base",
        "version": "0.1.8",
        "environment": "SALTS_BASE_ROOT",
        "sha256": {
            "linux-clang-x64": "0414ecf3e6dfcefc61073c09b6ad5a41423eb1654572d8d6cfb9792d2212a585",
            "linux-clang-arm64": "0f8139280ca73b6e4e9837f8682d1c393f3b975c242e05017f543c802fc662f7",
            "macos-clang-arm64": "9c189b94732cfec35231d1ba262efdbb7414013b181a531fa1bae2caf2959dbe",
            "windows-llvm-mingw-x64": "2e787586e418ed1943d680b56a90cd725e545e77bdd3203fcc5f81a6799c7a28",
            "android-x64": "5ed83fe01f1add4b585d17a0b9b089a656131086bdaf8121483ee73d1df1e68f",
            "android-arm64": "e754e5999543a3fd3080574777925414137add6499bd5c92155b4346aa87fe47"
        }
    },
    "cmeta": {
        "repository": "qigao/cmeta",
        "version": "0.1.7",
        "environment": "CMETA_ROOT",
        "sha256": {
            "linux-clang-x64": "87c8cafc020b38f674f56055a22684a1446af9f943cfaefab7f865f78088f92a",
            "linux-clang-arm64": "3d2e52d3dd9dea2cfe7d2543f8cc22d3b3e0721930325279887f7a32a60cc870",
            "macos-clang-arm64": "9368f32607b4fe085db0229693c004dd6debcf22108f9038be914c8a8e6d28ae",
            "windows-llvm-mingw-x64": "9a6432e909e0f8e305bf1e7870a2448794285ff216d7a78a0ef69d8b7434d274",
            "android-x64": "e1d1e6b6d908f69e3e7d9bb141c04c0b5746e582256f7b17f92b5871e805c908",
            "android-arm64": "3ea18285ab7f6959fd12692bfa22a030100807fdda6a2ab3bede46fbee49e15b"
        }
    },
}


def acquire_archive(archives, name, package, profile):
    filename = f"{name}-{package['version']}-{profile}.tar"
    url = (f"https://github.com/{package['repository']}/releases/download/"
           f"v{package['version']}/{filename}")
    archive = archives / filename
    if not archive.exists():
        partial = archive.with_name(filename + ".part")
        subprocess.run(
            ["curl", "--fail", "--silent", "--show-error", "--location",
             "--proto", "=https", "--proto-redir", "=https",
             "--connect-timeout", "15", "--max-time", "300",
             url, "--output", str(partial)], check=True)
        partial.rename(archive)
    with archive.open("rb") as stream:
        actual = hashlib.file_digest(stream, "sha256").hexdigest()
    if actual != package["sha256"][profile]:
        raise RuntimeError(f"Published SDK SHA256 mismatch: {archive}")
    return archive, {"repository": package["repository"],
                     "version": package["version"], "url": url,
                     "sha256": actual}


def export_environment(roots):
    environment = {name: root.as_posix() for name, root in roots.items()}
    environment["CMAKE_PREFIX_PATH"] = os.pathsep.join(environment.values())
    libraries = os.pathsep.join((root / "lib").as_posix() for root in roots.values())
    loader = "DYLD_LIBRARY_PATH" if os.sys.platform == "darwin" else "LD_LIBRARY_PATH"
    environment[loader] = libraries + (
        os.pathsep + os.environ[loader] if os.environ.get(loader) else "")
    with open(os.environ["GITHUB_ENV"], "a", encoding="utf-8") as output:
        for name, value in environment.items():
            output.write(f"{name}={value}\n")
    if os.name == "nt":
        with open(os.environ["GITHUB_PATH"], "a", encoding="utf-8") as output:
            for root in roots.values():
                output.write(str(root / "bin") + "\n")
                output.write(str(root / "lib") + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", required=True, type=pathlib.Path)
    parser.add_argument("--archives", required=True, type=pathlib.Path)
    parser.add_argument("--profile", required=True, choices=PROFILES)
    parser.add_argument("--export-env", action="store_true")
    args = parser.parse_args()
    for name in PACKAGES:
        if args.profile not in PACKAGES[name]["sha256"]:
            parser.error(f"{name} has no pinned published SDK for {args.profile}")
    args.sdk = args.sdk.resolve()
    args.archives = args.archives.resolve()
    if args.sdk.exists():
        raise RuntimeError(f"SDK destination already exists: {args.sdk}")
    args.sdk.parent.mkdir(parents=True, exist_ok=True)
    args.archives.mkdir(parents=True, exist_ok=True)
    receipt = {"schema": 1, "profile": args.profile, "packages": {}}
    roots = {}
    with tempfile.TemporaryDirectory(prefix="cleartty-native-", dir=args.sdk.parent) as temporary:
        stage = pathlib.Path(temporary)
        for name in PACKAGES:
            package = PACKAGES[name]
            archive, receipt["packages"][name] = acquire_archive(
                args.archives, name, package, args.profile)
            destination = stage / name
            destination.mkdir()
            with tarfile.open(archive) as bundle:
                bundle.extractall(destination, filter="data")
            relative = pathlib.Path(name)
            roots[package["environment"]] = args.sdk / relative
        (stage / "sdk-provenance.json").write_text(
            json.dumps(receipt, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        stage.rename(args.sdk)
    if args.export_env:
        export_environment(roots)
    print(json.dumps({"roots": {key: value.as_posix() for key, value in roots.items()},
                      **receipt}, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
