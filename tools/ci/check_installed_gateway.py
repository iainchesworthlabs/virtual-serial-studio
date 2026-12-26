#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Drives an installed vss_agent and vss_gate with the installed Python client.

    python3 tools/ci/check_installed_gateway.py --bin stage/bin --client <folder pip installed to>

It starts both programs under a name of their own, so that programs of this user that run already
are not touched, makes two ports, links them, sends bytes and waits for them, and stops both. The
exit status is not 0 when any of that fails.
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def start(program: Path, *options: str) -> subprocess.Popen[bytes]:
    if not program.is_file():
        raise SystemExit(f"{program} is not there")
    return subprocess.Popen([str(program), *options])


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bin", type=Path, required=True)
    parser.add_argument("--client", type=Path, required=True)
    arguments = parser.parse_args()
    sys.path.insert(0, str(arguments.client.resolve()))
    from vss_control import Client, ControlError

    suffix = ".exe" if os.name == "nt" else ""
    folder = arguments.bin.resolve()
    instance = f"check{os.getpid()}"
    started: list[subprocess.Popen[bytes]] = []
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as audit:
        try:
            started.append(start(folder / f"vss_agent{suffix}", f"--instance={instance}"))
            started.append(
                start(
                    folder / f"vss_gate{suffix}",
                    f"--instance={instance}",
                    f"--agent-instance={instance}",
                    f"--audit-dir={audit}",
                    "--local-role=control",
                )
            )
            deadline = time.monotonic() + 30
            while True:
                try:
                    client = Client.connect(instance=instance)
                    if client.status()["agent"]["running"]:
                        break
                    client.close()
                except ControlError:
                    # The gateway is still starting. Try again until the deadline.
                    pass
                if time.monotonic() > deadline:
                    raise SystemExit("the installed gateway did not answer in 30 seconds")
                time.sleep(0.2)
            with client:
                left, right = client.create_port("left"), client.create_port("right")
                client.connect_ports(left, right, one_way=True)
                found = client.expect_bytes(
                    port=right, pattern=b"OK", timeout_ms=5000, send_port=left, send=b"AT OK"
                )
                if found["offset"] != 3:
                    raise SystemExit(f"the bytes were found at {found['offset']} and not at 3")
        finally:
            for process in reversed(started):
                process.terminate()
                process.wait(30)
    print("The installed gateway carried bytes for the installed Python client.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
