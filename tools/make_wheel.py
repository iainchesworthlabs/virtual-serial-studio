#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes the wheel of the Python client that the installers and packages hold.

    python3 tools/make_wheel.py --source adapters/python --version 1.0.0 --out build/python

The client is plain Python with no dependencies, so its wheel is a zip of the package with three
small text files. This script writes it with the standard library alone. A build therefore needs
no setuptools and no network. The name, the description and the oldest Python come from
pyproject.toml; the version is that of the project. The same input gives the same bytes.
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import re
import sys
import zipfile
from pathlib import Path

# The oldest date a zip can hold. A real one would change the file with each build.
ZIP_DATE = (1980, 1, 1, 0, 0, 0)


def project_field(text: str, name: str) -> str:
    """A text value of the [project] table. Only the simple form that the file uses is read."""
    table = text.split("[project]", 1)[-1].split("\n[", 1)[0]
    found = re.search(rf'^{re.escape(name)} = "([^"]*)"$', table, re.MULTILINE)
    if not found:
        raise SystemExit(f"make_wheel: pyproject.toml has no text value {name} in [project]")
    return found.group(1)


def record_line(name: str, data: bytes) -> str:
    digest = base64.urlsafe_b64encode(hashlib.sha256(data).digest()).rstrip(b"=").decode("ascii")
    return f"{name},sha256={digest},{len(data)}\n"


def make_wheel(source: Path, version: str, out: Path) -> Path:
    if not re.fullmatch(r"\d+(\.\d+)*((a|b|rc)\d+)?", version):
        raise SystemExit(f"make_wheel: {version} is not a version that a wheel can have")
    project = (source / "pyproject.toml").read_text(encoding="utf-8")
    package = project_field(project, "name").replace("-", "_")
    files = {f"{package}/{path.name}": path.read_bytes() for path in sorted((source / package).glob("*.py"))}
    if f"{package}/__init__.py" not in files:
        raise SystemExit(f"make_wheel: {source / package} is not a package")

    info = f"{package}-{version}.dist-info"
    readme = (source / "README.md").read_text(encoding="utf-8")
    metadata = (
        "Metadata-Version: 2.1\n"
        f"Name: {project_field(project, 'name')}\n"
        f"Version: {version}\n"
        f"Summary: {project_field(project, 'description')}\n"
        "License: GPL-3.0-or-later\n"
        f"Requires-Python: {project_field(project, 'requires-python')}\n"
        "Description-Content-Type: text/markdown\n"
        f"\n{readme}"
    )
    files[f"{info}/METADATA"] = metadata.encode("utf-8")
    files[f"{info}/WHEEL"] = (
        b"Wheel-Version: 1.0\nGenerator: vss-make-wheel\nRoot-Is-Purelib: true\nTag: py3-none-any\n"
    )
    record = "".join(record_line(name, data) for name, data in files.items())
    files[f"{info}/RECORD"] = f"{record}{info}/RECORD,,\n".encode("ascii")

    out.mkdir(parents=True, exist_ok=True)
    wheel = out / f"{package}-{version}-py3-none-any.whl"
    with zipfile.ZipFile(wheel, "w") as archive:
        for name, data in files.items():
            entry = zipfile.ZipInfo(name, ZIP_DATE)
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.external_attr = 0o644 << 16
            archive.writestr(entry, data)
    return wheel


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--out", type=Path, required=True)
    arguments = parser.parse_args()
    print(make_wheel(arguments.source, arguments.version, arguments.out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
