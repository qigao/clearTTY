"""Exercise desktop argument handling before any window or PTY is created."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile


def check_windows_layout(executable):
    # With no arguments the desktop looks beside the EXE, even when launched
    # elsewhere. Check the shipped defaults without executing a user's shell.
    config = executable.with_name("cleartty.ini")
    shared = executable.parent.parent / "share/cleartty"
    for path in (config, shared / "themes/solarized-light.ini", shared / "themes/dark.ini",
                 shared / "keybindings/gcanvas.ini"):
        if not path.is_file() or not path.stat().st_size:
            raise RuntimeError(f"Missing desktop startup file: {path}")


def run(desktop):
    executable = Path(desktop).resolve()
    if os.name == "nt":
        check_windows_layout(executable)
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)

        def expect(args, status, diagnostic):
            result = subprocess.run([executable, *args], cwd=root, capture_output=True, timeout=10)
            if result.returncode != status or diagnostic not in result.stderr:
                raise RuntimeError(f"{args} returned {result.returncode} with {result.stderr!r}")
            return result

        for args in (["--help"], ["-h"], ["--shaped"], ["--config"], ["--working-directory"],
                     ["--smoke", "--smoke-image"], ["--smoke", "--config", "file", "font", "program"]):
            result = expect(args, 2, b"Usage: cleartty")
            if b"--shaped" in result.stdout + result.stderr:
                raise RuntimeError("Usage still advertises the removed --shaped option")

        # Stop on a missing INI. The diagnostic identifies which path was opened.
        (root / "launch.ini").write_text("alternate.ini\n", encoding="ascii")
        (root / "work").write_text("missing-directory\n", encoding="ascii")
        (root / "@work").mkdir()
        for args in (["--config", "@launch.ini", "--working-directory", "@work"],
                     ["--config=@launch.ini", "--working-directory=@work"]):
            expect(["--smoke", *args], 1, b"@launch.ini")

        # A valid positional form reaches directory validation. Child options
        # must not trigger desktop help or cause a usage error.
        prefix = ["--smoke", "--working-directory", "missing", "--", "-font.ttf"]
        child = ["program --help @literal"] if os.name == "nt" else ["/bin/sh", "-c", "--help", "@literal"]
        expect([*prefix, *child], 1, b"--working-directory requires an existing directory")
        expect(prefix, 2, b"Usage: cleartty")
        if os.name == "nt":
            expect([*prefix, "program", "extra"], 2, b"Usage: cleartty")


if __name__ == "__main__":
    run(sys.argv[1])
