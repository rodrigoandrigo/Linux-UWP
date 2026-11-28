# SPDX-License-Identifier: GPL-2.0-or-later
"""Adapt the pinned LP64 kernel host-ops interface to the MSVC LLP64 host."""
from pathlib import Path
import re
import sys

source, destination = map(Path, sys.argv[1:3])
header = (source / "arch/lkl/include/uapi/asm/host_ops.h").read_text()
for pattern, replacement in (
    (r"\bunsigned\s+long\s+long\b", "uint64_t"),
    (r"\blong\s+long\b", "int64_t"),
    (r"\bunsigned\s+long\b", "uint64_t"),
    (r"\blong\b", "int64_t"),
):
    header = re.sub(pattern, replacement, header)
destination.parent.mkdir(parents=True, exist_ok=True)
content = (
    "// Generated from pinned LKL arch/lkl/include/uapi/asm/host_ops.h.\n"
    "#include <stdint.h>\n" + "\n".join(
        f"#define {name} moco_kernel_{name}" for name in (
            "lkl_init", "lkl_start_kernel", "lkl_syscall", "lkl_sys_halt", "lkl_cleanup", "lkl_is_running", "lkl_printf", "lkl_bug"
        )
    ) + "\nextern \"C\" {\n" + header + "\n}\n"
)
if not destination.exists() or destination.read_text() != content:
    destination.write_text(content)
