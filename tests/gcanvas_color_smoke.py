import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import time


def run(desktop, fixture):
    desktop = Path(desktop).resolve()
    command = [sys.executable, str(Path(__file__).resolve()), "--child"]
    if os.name == "nt":
        command = [subprocess.list2cmdline(command)]
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        for kind, expected in (("sbix", 23), ("cbdt", 23), ("mono", 1)):
            font = root / f"{kind}.ttf"
            subprocess.run([fixture, kind, str(font)], check=True)
            result = subprocess.run(
                [desktop, "--smoke-color", str(font), *command],
                capture_output=True, text=True, timeout=15,
            )
            if result.returncode != expected or (
                kind == "mono" and "no requested rendered content" not in result.stderr
            ):
                raise RuntimeError(f"{kind}: expected exit {expected}, got {result.returncode}\n{result.stderr}")
        run_config(desktop, root)
        run_style_config(desktop, fixture, root)
        run_mtsdf_config(desktop, root)
        run_positional(desktop, root)


def run_positional(desktop, root):
    # Neither the child's options nor the launch directory's .env belong to ClearTTY.
    (root / ".env").write_text("CLEARTTY_TEST_DOTENV=unexpected\n", encoding="ascii")
    (root / "literal").write_text("unexpected\n", encoding="ascii")
    env = os.environ.copy()
    env.pop("CLEARTTY_TEST_DOTENV", None)
    child = [sys.executable, str(Path(__file__).resolve()), "--child", "argv", "--help", "@literal"]
    command = [subprocess.list2cmdline(child)] if os.name == "nt" else child
    font = Path(__file__).resolve().parent / "data" / "JetBrainsMonoNoNF-Regular.ttf"
    result = subprocess.run([desktop, "--smoke-mtsdf", f"--working-directory={root}", font, *command],
                            cwd=root, env=env, capture_output=True, timeout=15)
    if result.returncode != 23:
        raise RuntimeError(f"Positional launch failed with {result.returncode}: {result.stderr!r}")


def run_config(desktop, root):
    config = root / "launch \u914d\u7f6e.ini"
    included = root / "profiles"
    work = included / "working directory"
    work.mkdir(parents=True)
    (work / "expected.txt").touch()
    child = [sys.executable, str(Path(__file__).resolve()), "--child", "config"]
    command = subprocess.list2cmdline(child) if os.name == "nt" else shlex.join(["exec", *child])
    keys = included / "shortcuts.ini"
    fixture = Path(__file__).resolve().parent / "data" / "gcanvas-shortcuts.ini"
    keys.write_bytes(b"\xef\xbb\xbf" + fixture.read_bytes())
    (included / "shell.ini").write_text(
        '[app]\nkeybinds = "shortcuts.ini"\n'
        '[font]\nfile = "../cbdt.ttf"\nsize_pt = 12\n'
        '[profile.smoke]\ntitle = "Configured shell"\ndirectory = "working directory"\n'
        f'command = {json.dumps(command, ensure_ascii=False)}\n',
        encoding="utf-8",
    )
    config.write_text(
        '[app]\ninclude = "profiles/shell.ini"\ncommand = "unused"\ndefault_profile = SMOKE\n',
        encoding="utf-8",
    )
    launch = [desktop, "--smoke-color", "--config", str(config)]
    env = dict(os.environ, CLEARTTY_SMOKE_INHERITED="retained", CLEARTTY_SMOKE_DIRECTORY=str(work))
    env.pop("TERM", None)
    for parent_term in (None, "dumb", "screen-256color"):
        if parent_term is not None:
            env["TERM"] = parent_term
        result = subprocess.run(launch, env=env, capture_output=True, text=True, timeout=15)
        if result.returncode != 23:
            raise RuntimeError(f"INI startup with parent TERM={parent_term!r}: expected exit 23, "
                               f"got {result.returncode}\n{result.stderr}")
    # A competing response file must never redirect either literal path.
    (root / "@launch.ini").write_bytes(config.read_bytes())
    (root / "launch.ini").write_text("missing.ini\n", encoding="ascii")
    (root / "work").write_text("missing-directory\n", encoding="ascii")
    (root / "@work").mkdir()
    (root / "@work" / "expected.txt").touch()
    env["CLEARTTY_SMOKE_DIRECTORY"] = str(root / "@work")
    for args in (["--config", "@launch.ini", "--working-directory", "@work"],
                 ["--config=@launch.ini", "--working-directory=@work"]):
        result = subprocess.run([desktop, "--smoke-color", *args], cwd=root, env=env,
                                capture_output=True, text=True, timeout=15)
        if result.returncode != 23:
            raise RuntimeError(f"Literal paths {args} returned {result.returncode}\n{result.stderr}")
    selected = root / "selected \u4e2d\u6587 & %"
    selected.mkdir()
    (selected / "expected.txt").touch()
    env["CLEARTTY_SMOKE_DIRECTORY"] = str(selected)
    result = subprocess.run([*launch, "--working-directory", str(selected)], env=env,
                            capture_output=True, text=True, timeout=15)
    if result.returncode != 23:
        raise RuntimeError(f"Working directory override: expected exit 23, got {result.returncode}\n{result.stderr}")
    result = subprocess.run([*launch, "--working-directory", str(selected / "missing")],
                            capture_output=True, text=True, timeout=15)
    if result.returncode != 1 or "--working-directory" not in result.stderr:
        raise RuntimeError(f"Missing working directory: expected path diagnostic, got {result.returncode}\n{result.stderr}")
    keys.write_text("[keybindings]\nnew_tab=F6\nclose_tab=F6\n", encoding="utf-8")
    env["CLEARTTY_SMOKE_DIRECTORY"] = str(work)
    for kind in ("Invalid", "Missing"):
        result = subprocess.run(launch, env=env, capture_output=True, text=True, timeout=15)
        if result.returncode != 23 or "built-in shortcuts" not in result.stderr or "shortcuts.ini" not in result.stderr:
            raise RuntimeError(f"{kind} shortcuts: expected fallback and diagnostic, "
                               f"got {result.returncode}\n{result.stderr}")
        if keys.exists():
            keys.unlink()


def run_style_config(desktop, fixture, root):
    executable = Path(desktop).resolve()
    config_dir = root
    env = os.environ.copy()
    if os.name == "nt":
        config_dir = root / "portable" / "bin"
        config_dir.mkdir(parents=True)
        shutil.copy2(executable, config_dir)
        env["PATH"] = str(executable.parent) + os.pathsep + env.get("PATH", "")
        executable = config_dir / executable.name
        shutil.copy2(root / "mono.ttf", config_dir)
        (root / "cleartty.ini").write_text('[app]\ncommand = "unused"\n', encoding="utf-8")
    launch = [str(executable), "--smoke-color"]
    config = config_dir / "cleartty.ini"
    result = subprocess.run(launch, cwd=root, env=env, capture_output=True, text=True, timeout=15)
    expected_path = str(config) if os.name == "nt" else config.name
    if result.returncode != 1 or expected_path not in result.stderr:
        raise RuntimeError(f"Missing default INI: expected diagnostic for {expected_path}, "
                           f"got {result.returncode}\n{result.stderr}")

    subprocess.run([fixture, "bold-cbdt", str(config_dir / "bold.ttf")], check=True)
    child = [sys.executable, str(Path(__file__).resolve()), "--child", "bold"]
    command = subprocess.list2cmdline(child) if os.name == "nt" else shlex.join(["exec", *child])
    config.write_text(
        f'[app]\ncommand = {json.dumps(command, ensure_ascii=False)}\n'
        '[font]\nfile = "mono.ttf"\nbold_file = "bold.ttf"\nsize_pt = 12\n'
        '[renderer]\natlas_size = 256\n',
        encoding="utf-8",
    )
    # Only the configured bold atlas can satisfy the color check.
    result = subprocess.run(launch, cwd=root, env=env, capture_output=True, text=True, timeout=15)
    if result.returncode != 23:
        raise RuntimeError(f"Default INI bold atlas: expected exit 23, got {result.returncode}\n{result.stderr}")

    result = subprocess.run([*launch, "--config", "other.ini"], cwd=root, env=env,
                            capture_output=True, text=True, timeout=15)
    if result.returncode != 1 or "other.ini" not in result.stderr:
        raise RuntimeError(f"Explicit INI precedence: expected path diagnostic, got {result.returncode}\n{result.stderr}")


def run_mtsdf_config(desktop, root):
    child = [sys.executable, str(Path(__file__).resolve()), "--child"]
    command = subprocess.list2cmdline(child) if os.name == "nt" else shlex.join(["exec", *child])
    config = root / "mtsdf.ini"
    font = (Path(__file__).resolve().parent / "data" / "JetBrainsMonoNoNF-Regular.ttf").as_posix()
    contents = (f'[app]\ncommand = {json.dumps(command, ensure_ascii=False)}\n'
                f'[font]\nfile = {json.dumps(font, ensure_ascii=False)}\n')
    config.write_text(contents, encoding="utf-8")
    launch = [desktop, "--smoke-mtsdf", "--config", str(config)]
    result = subprocess.run(launch, capture_output=True, text=True, timeout=15)
    if result.returncode != 23:
        raise RuntimeError(f"MTSDF default: expected exit 23, got {result.returncode}\n{result.stderr}")

    config.write_text(contents + "mtsdf = false\n", encoding="utf-8")
    result = subprocess.run(launch, capture_output=True, text=True, timeout=15)
    if result.returncode != 1 or "no requested rendered content" not in result.stderr:
        raise RuntimeError(f"MTSDF opt-out: expected bitmap rendering, got {result.returncode}\n{result.stderr}")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--child"]:
        status = 23
        if sys.argv[2:3] == ["argv"]:
            if sys.argv[3:] != ["--help", "@literal"] or "CLEARTTY_TEST_DOTENV" in os.environ:
                status = 28
        if sys.argv[2:] == ["config"]:
            if not Path("expected.txt").is_file():
                status = 24
            elif os.environ.get("TERM") != "xterm-256color":
                status = 25
            elif os.environ.get("CLEARTTY_SMOKE_INHERITED") != "retained":
                status = 26
            elif not Path.cwd().samefile(os.environ["CLEARTTY_SMOKE_DIRECTORY"]):
                status = 27
        if sys.argv[2:] == ["bold"]:
            sys.stdout.buffer.write(b"\x1b[1mA\x1b[0m")
            sys.stdout.buffer.flush()
        elif sys.argv[2:3] == ["argv"]:
            # Exercise an overfull glyph row and a nominal MTSDF glyph in the same launch.
            sys.stdout.buffer.write(("x\u0301" * 200 + "A").encode("utf-8"))
            sys.stdout.buffer.flush()
        else:
            print("A", flush=True)
        time.sleep(1)
        sys.exit(status)
    run(*sys.argv[1:])
