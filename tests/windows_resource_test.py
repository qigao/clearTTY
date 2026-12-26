"""Check the resources Windows sees in the linked desktop and image viewer."""

import ctypes
import json
from pathlib import Path
import sys


def check(executable, description, version):
    # Asking for index -1 counts icon groups, independent of the current display DPI.
    if ctypes.windll.shell32.ExtractIconExW(executable, -1, None, None, 0) != 1:
        raise RuntimeError(f"{executable}: expected one application icon")

    api = ctypes.windll.version
    size = api.GetFileVersionInfoSizeW(executable, None)
    data = ctypes.create_string_buffer(size)
    if not size or not api.GetFileVersionInfoW(executable, 0, size, data):
        raise RuntimeError(f"{executable}: missing version resource")
    expected = {"OriginalFilename": Path(executable).name, "FileDescription": description,
                "ProductName": "ClearTTY", "FileVersion": version, "ProductVersion": version}
    for key, value in expected.items():
        actual = ctypes.c_wchar_p()
        length = ctypes.c_uint()
        field = rf"\StringFileInfo\040904B0\{key}"
        if not api.VerQueryValueW(data, field, ctypes.byref(actual), ctypes.byref(length)) or actual.value != value:
            raise RuntimeError(f"{executable}: expected {key}={value!r}, got {actual.value!r}")


if __name__ == "__main__":
    manifest = Path(__file__).resolve().parents[1] / "slate.json"
    version = json.loads(manifest.read_text(encoding="utf-8"))["version"]
    check(sys.argv[1], "ClearTTY Terminal", version)
    check(sys.argv[2], "ClearTTY Image Viewer", version)
