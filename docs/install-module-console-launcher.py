#!/usr/bin/env python3
"""Add the local module console to a Linux desktop's app drawer."""

import os
from pathlib import Path
from shutil import which
import subprocess


def main():
    console = Path(__file__).resolve().with_name("module-map.html")
    if not console.is_file() or not which("xdg-open"):
        raise SystemExit("The module console and xdg-open are required.")

    data_home = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share")
    applications = data_home / "applications"
    applications.mkdir(parents=True, exist_ok=True)
    launcher = applications / "openfclw-module-console.desktop"
    server = console.with_name("module-console-server.py")
    command = str(server).replace("\\", "\\\\").replace('"', '\\"').replace("%", "%%")
    launcher.write_text(
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=OpenFCLW Module Console\n"
        "Comment=Compare OpenFCLW firmware modules and build evidence\n"
        f'Exec=python3 "{command}"\n'
        "Icon=applications-development\n"
        "Terminal=false\n"
        "Categories=Development;\n"
    )
    if which("desktop-file-validate"):
        subprocess.run(["desktop-file-validate", str(launcher)], check=True)
    print(launcher)


if __name__ == "__main__":
    main()
