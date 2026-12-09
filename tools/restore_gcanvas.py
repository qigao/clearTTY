#!/usr/bin/env python3
"""Restore the gCanvas source release required by Slate."""

from pathlib import Path
import subprocess
import sys
import tempfile


REPOSITORY = "https://github.com/qigao/gCanvas.git"
TAG = "v0.0.12"
COMMIT = "c145dbf16db28ac3b8c62640106d66fd51162656"


def git_output(source, *args):
    return subprocess.check_output(["git", "-C", source, *args], text=True).strip()


def verify_source(source):
    if not (source / ".git").is_dir() or git_output(source, "rev-parse", "HEAD") != COMMIT:
        raise SystemExit(f"Expected gCanvas {TAG} at {COMMIT} in {source}")
    if git_output(source, "status", "--porcelain"):
        raise SystemExit(f"The restored gCanvas checkout has local changes in {source}")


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
    print(f"gCanvas {TAG} ({COMMIT}) is available in {destination}")


if __name__ == "__main__":
    main()
