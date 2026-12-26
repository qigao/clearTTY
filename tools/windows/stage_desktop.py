"""Make the Windows build tree runnable with the portable desktop layout."""

from pathlib import Path
import shutil
import sys


ROOT = Path(__file__).resolve().parents[2]


def stage(build_dir):
    shared = build_dir / "share/cleartty"
    for source in (ROOT / "themes", ROOT / "assets/fonts"):
        shutil.copytree(source, shared / source.name, dirs_exist_ok=True)
    (shared / "keybindings").mkdir(exist_ok=True)
    shutil.copyfile(ROOT / "keybindings/gcanvas.ini", shared / "keybindings/gcanvas.ini")

    # Settings saves directly to this file. Only seed it on a fresh build.
    config = build_dir / "bin/cleartty.ini"
    config.parent.mkdir(parents=True, exist_ok=True)
    if not config.exists():
        shutil.copyfile(ROOT / "examples/portable-windows/cleartty.ini", config)


if __name__ == "__main__":
    stage(Path(sys.argv[1]))
