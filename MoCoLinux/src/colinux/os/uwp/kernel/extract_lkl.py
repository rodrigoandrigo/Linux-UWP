# SPDX-License-Identifier: GPL-2.0-or-later
"""Extract the LKL build subset from the pinned archive; no source deletion."""
import hashlib
import json
from pathlib import Path, PurePosixPath
import sys
import tarfile

registry = json.loads(Path(__file__).with_name("source.lock.json").read_text())
archive, destination = map(Path, sys.argv[1:3])
missing_only = "--missing-only" in sys.argv[3:]
if hashlib.file_digest(archive.open("rb"), "sha256").hexdigest() != registry["archive_sha256"]:
    raise SystemExit("LKL archive SHA256 mismatch")
prefix = "linux-" + registry["revision"]
subtrees = (
    "arch/lkl/", "arch/x86/entry/syscalls/", "tools/lkl/", "tools/include/", "tools/build/", "tools/scripts/",
    "include/", "scripts/", "kernel/", "mm/", "init/", "lib/", "ipc/", "io_uring/", "security/",
    "block/", "crypto/", "fs/", "net/", "certs/",
    "drivers/base/", "drivers/char/", "drivers/tty/", "drivers/irqchip/",
    "drivers/clocksource/", "drivers/of/", "drivers/virtio/", "drivers/block/",
    "drivers/acpi/", "drivers/firmware/", "drivers/net/loopback.c",
)
destination.mkdir(parents=True, exist_ok=True)
count = 0
with tarfile.open(archive, "r|gz") as source:
    for member in source:
        parts = PurePosixPath(member.name).parts
        if not parts or parts[0] != prefix or len(parts) < 2:
            continue
        relative = "/".join(parts[1:])
        basename = parts[-1]
        selected = len(parts) == 2 or relative.startswith(subtrees) or basename.startswith(("Kconfig", "Makefile"))
        if not selected or member.isdir():
            continue
        if missing_only and (destination / relative).exists():
            continue
        member.name = relative
        # Python's data filter enforces extraction within destination.
        source.extract(member, destination, filter="data")
        count += 1
        if count % 5000 == 0:
            print(f"Extracted {count} LKL build files", flush=True)
(destination / ".lkl-source-revision").write_text(registry["revision"] + "\n")
print(f"Prepared {count} build files at {destination}")
