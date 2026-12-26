"""Emit inline RGB images and replace a visible image in the native PTY."""

import base64
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
import zlib


def image(image_id, z, color, size=8):
    raw = bytes(color) * (size * size)
    payload = base64.b64encode(zlib.compress(raw))
    control = f"a=T,i={image_id},C=1,q=2,z={z},c=2,r=1,f=24,o=z,s={size},v={size}".encode("ascii")
    sys.stdout.buffer.write(b"\x1b_G" + control + b";" + payload + b"\x1b\\")
    sys.stdout.buffer.flush()


def emit_apc_images():
    # Start with black so the smoke must read an updated atlas texture.
    image(1, 1, (0, 0, 0))
    time.sleep(0.5)
    sys.stdout.buffer.write(b"\x1b[2;1H")
    image(1, -1, (0, 255, 0))
    time.sleep(0.5)
    image(2, -2147483647, (0, 0, 255))
    time.sleep(0.5)
    image(1, 1, (255, 0, 0), size=280)
    time.sleep(0.5)
    image(1, 1, (255, 255, 0))
    time.sleep(0.5)
    sys.exit(23)


def png_chunk(name, data):
    return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))


def run_windows_smoke(desktop, icat):
    usage = subprocess.run([icat, "--help"], capture_output=True, check=True, timeout=10).stdout
    if Path(icat).name != "icat.exe" or not usage.startswith(b"Usage: icat ") or b"icat --clear" not in usage:
        raise RuntimeError("Expected icat.exe and matching command examples in --help")
    font = Path(os.environ["SystemRoot"]) / "Fonts" / "consola.ttf"
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "image 中文.png"
        # RGBA expands to 6400 bytes, exercising multiple Kitty packets.
        size = 40
        pixels = (b"\0" + b"\xff\x40\x20" * size) * size
        path.write_bytes(b"\x89PNG\r\n\x1a\n"
                         + png_chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0))
                         + png_chunk(b"IDAT", zlib.compress(pixels)) + png_chunk(b"IEND", b""))
        sender = [str(Path(icat).resolve()), "--no-reserve", "--columns", "8", "--rows", "4", str(path)]
        redirected = subprocess.run(sender, env=dict(os.environ, CLEARTTY_KITTY_OSC="1"),
                                    capture_output=True, check=True, timeout=10).stdout
        if not redirected.startswith(b"\x1b_G") or redirected.count(b"\x1b_G") < 2:
            raise RuntimeError("Redirected icat output lost its standard Kitty APC framing")
        clear = subprocess.run([sender[0], "--clear"], env=dict(os.environ, CLEARTTY_KITTY_OSC="1"),
                               capture_output=True, check=True, timeout=10).stdout
        if clear != b"\x1b_Ga=d,d=A,q=2\x1b\\":
            raise RuntimeError("Redirected icat --clear must emit only a Kitty delete command")
        config = Path(directory) / "image.ini"
        env = dict(os.environ)
        env.pop("CLEARTTY_KITTY_OSC", None)
        for args in ([sender[0], str(path)], sender):
            command = subprocess.list2cmdline([sys.executable, str(Path(__file__).resolve()), "--icat-child", *args])
            config.write_text(f"[font]\nfile = {json.dumps(font.as_posix(), ensure_ascii=False)}\n"
                              f"[app]\ncommand = {json.dumps(command, ensure_ascii=False)}\n",
                              encoding="utf-8")
            result = subprocess.run([str(Path(desktop).resolve()), "--smoke-image", "--config", config.name],
                                    cwd=directory, env=env, capture_output=True, text=True, timeout=15)
            if result.returncode != 23:
                raise RuntimeError(f"ConPTY image smoke {args} returned {result.returncode}\n{result.stderr}")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--icat-child"]:
        subprocess.run(sys.argv[2:], check=True)
        time.sleep(1)
        sys.exit(23)
    if len(sys.argv) == 1:
        emit_apc_images()
    run_windows_smoke(*sys.argv[1:])
