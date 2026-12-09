#!/usr/bin/env python3
"""Restore the exact published Base/CMeta SDK graph for ClearTTY.

Adapted from qigao/stun@765950a .github/scripts/restore-flexui-tango-sdk.py.
The shared vcpkg-cache v0.1.9 URL restore supports ZIP/tar.xz, not these plain tar releases.

The publisher SHA256 digests below select immutable release bytes. Packages
remain separate prefixes consumed by Slate. All downloads use curl.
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
        "version": "0.1.17",
        "environment": "SALTS_BASE_ROOT",
        "sha256": {
            "linux-clang-x64": "423f31875b71daa7285ac18de85d9543dee1aa23961436bc96cafe31208fe437",
            "linux-clang-arm64": "515d51d53cf9379e0b630a5e2889c881bf70c73b894a3dbd6793cbb7b20589ed",
            "macos-clang-arm64": "dc1f0b11091c665907f1c92fe00f04473e5fce5f2e1b9196c289c2d777839cae",
            "windows-llvm-mingw-x64": "3ae8f64c08afc8367fc4da9b3da2d688796857264fe688387b5bf6ffcffc1d37",
            "android-x64": "bd360cafcb972518cd38554a1886298f48ea4030969d78c89d4c9f217553b4bf",
            "android-arm64": "2722d53e30c536b02fb4519481e584120423e4db19602442752729134401a658"
        }
    },
    "cmeta": {
        "repository": "qigao/cmeta",
        "version": "0.1.15",
        "environment": "CMETA_ROOT",
        "sha256": {
            "linux-clang-x64": "44bd9a82d5fe4b06ff7d2bc03585641ae9c40c24f29889653ad4eb6219a2dc36",
            "linux-clang-arm64": "0141bed5c861aaa8bf0a7d4f0a89851fe8505b3463bba244544dbd2d5381a014",
            "macos-clang-arm64": "4d9215b696d8d020bc45e5ff4bc1a30759001de0a8347212707716f99f1096df",
            "windows-llvm-mingw-x64": "8f69a6c676e1baaf7cc1aece17f0b377bb0f1a0e90a505905613f1b2da47fb3c",
            "android-x64": "f8bbbb8a43126ad7995b6883ed058611cf82c298d441e083f16224fe86307197",
            "android-arm64": "603d5eff2acc2352053115ca2be544798eac93e0ae22fb2df966e84dc26d8abf"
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
    # On macOS, Slate and ClearTTY each resolve their staged dylibs via rpath.
    # A job-wide DYLD_LIBRARY_PATH would also override Slate's own libsalts.
    if os.sys.platform.startswith("linux"):
        libraries = os.pathsep.join((root / "lib").as_posix() for root in roots.values())
        inherited = os.environ.get("LD_LIBRARY_PATH")
        environment["LD_LIBRARY_PATH"] = libraries + (os.pathsep + inherited if inherited else "")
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
