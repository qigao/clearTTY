"""Compile a Windows executable resource using the same version as the portable ZIP."""

import json
from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[2]


def compile_resource(windres, output):
    version = json.loads((ROOT / "slate.json").read_text(encoding="utf-8"))["version"]
    numbers = [int(part) for part in version.split(".")]
    if len(numbers) not in (3, 4) or any(not 0 <= n <= 65535 for n in numbers):
        raise ValueError(f"Invalid Windows file version: {version}")
    numeric = ",".join(map(str, numbers + [0] * (4 - len(numbers))))
    defines = [f"-DCLEARTTY_VERSION={version}", f"-DCLEARTTY_VERSION_NUMBERS={numeric}"]
    if output.stem == "icat":
        defines.append("-DCLEARTTY_ICAT")
    elif output.stem != "cleartty":
        raise ValueError(f"Unknown resource: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([windres, *defines, "-I", ROOT / "assets/icons",
                    "-i", ROOT / "src/apprt/win32/application.rc", "-O", "res", "-o", output], check=True)


if __name__ == "__main__":
    compile_resource(sys.argv[1], Path(sys.argv[2]))
