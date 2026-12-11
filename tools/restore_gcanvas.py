#!/usr/bin/env python3
"""Restore the gView source release required by Slate."""

from pathlib import Path
import subprocess
import sys
import tempfile


REPOSITORY = "https://github.com/qigao/gView.git"
TAG = "v0.0.15"
COMMIT = "b5004885c288a8d396606eaaa7e674be5ff22042"


def git_output(source, *args):
    return subprocess.check_output(["git", "-C", source, *args], text=True).strip()


def verify_source(source):
    if not (source / ".git").is_dir() or git_output(source, "rev-parse", "HEAD") != COMMIT:
        raise SystemExit(f"Expected gView {TAG} at {COMMIT} in {source}")
    if git_output(source, "status", "--porcelain"):
        raise SystemExit(f"The restored gView checkout has local changes in {source}")


def main():
    destination = Path(sys.argv[1]).resolve()
    destination.parent.mkdir(parents=True, exist_ok=True)
    if not destination.exists():
        with tempfile.TemporaryDirectory(dir=destination.parent) as temporary:
            source = Path(temporary) / "source"
            subprocess.run(
                ["git", "clone", "--quiet", "--depth", "1", "--branch", TAG, REPOSITORY, source],
                check=True,
            )
            verify_source(source)
            try:
                source.rename(destination)
            except OSError:
                if not destination.is_dir():
                    raise
    verify_source(destination)
    print(f"gView {TAG} ({COMMIT}) is available in {destination}")


if __name__ == "__main__":
    main()
