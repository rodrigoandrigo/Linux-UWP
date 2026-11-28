# SPDX-License-Identifier: GPL-2.0-or-later
"""Apply the bounded frame walk needed when Linux reaches MSVC host frames."""
from pathlib import Path
import shutil
import sys

path = Path(sys.argv[1]) / "arch/lkl/kernel/stacktrace.c"
kernel_dir = path.parent
block_source = Path(__file__).with_name("native_block.c")
block_destination = kernel_dir / "moco_disk.c"
if not block_destination.exists() or block_destination.read_bytes() != block_source.read_bytes():
    shutil.copyfile(block_source, block_destination)
makefile = kernel_dir / "Makefile"
make_text = makefile.read_text()
if "obj-y += moco_disk.o" not in make_text:
    makefile.write_text(make_text + "\nobj-y += moco_disk.o\n")
text = path.read_text()
before = """\twhile (stack && stack - frame <= THREAD_SIZE) {
\t\taddr = stack->return_address;"""
after = """\t/* Native Windows host frames need not continue a GCC frame chain. */
\tunsigned long first = (unsigned long)frame, upper = first + THREAD_SIZE;
\tif (lkl_ops->thread_stack) {
\t\tunsigned long size = 0;
\t\tunsigned long base = (unsigned long)lkl_ops->thread_stack(&size);
\t\tif (base <= first && size <= (unsigned long)-1 - base && base + size > first)
\t\t\tupper = base + size;
\t}
\twhile (stack && cnt < 64) {
\t\tunsigned long frame_addr = (unsigned long)stack;
\t\tif (frame_addr < first || frame_addr >= upper || upper - frame_addr < sizeof(*stack) ||
\t\t    frame_addr % sizeof(unsigned long))
\t\t\tbreak;
\t\taddr = stack->return_address;"""
if before in text:
    text = text.replace("#include <linux/kernel.h>", "#include <linux/kernel.h>\n#include <asm/host_ops.h>", 1)
    text = text.replace(before, after, 1)
    text = text.replace("if (stack == stack->next_frame)", "if ((unsigned long)stack->next_frame <= (unsigned long)stack)", 1)
    path.write_text(text, newline="\n")
    print("Applied native host frame-walk bounds patch")
elif after.replace("frame_addr", "current") in text:
    text = text.replace(after.replace("frame_addr", "current"), after)
    path.write_text(text, newline="\n")
elif after not in text:
    raise SystemExit("Pinned frame walker differs; refusing a speculative source patch")

# Private host-only service: inspect a live descriptor inside LKL's task context.
# No guest syscall is mapped to this negative number. fget pins the file for
# inspection; the reported count excludes that temporary reference.
syscalls = kernel_dir / "syscalls.c"
text = syscalls.read_text()
needle = "\tlong ret;\n\tsyscall_handler_t handler = (syscall_handler_t)syscall_table[no];"
replacement = """\tlong ret;

\t/* MOCO_NATIVE_FILE_INFO: host-only open-description identity/lifetime. */
\tif (no == -0x4d4f434fL) {
\t\tstruct file *file = fget((unsigned int)params[0]);
\t\tlong *info = (long *)params[1];
\t\tif (!file)
\t\t\treturn -EBADF;
\t\tif (!info) { fput(file); return -EFAULT; }
\t\tinfo[0] = (long)file;
\t\tinfo[1] = file_count(file) - 1;
\t\tfput(file);
\t\ttask_work_run();
\t\treturn 0;
\t}
\tif (no < 0 || no >= __NR_syscalls)
\t\treturn -ENOSYS;
\tsyscall_handler_t handler = (syscall_handler_t)syscall_table[no];"""
if needle in text:
    text = text.replace("#include <linux/stat.h>", "#include <linux/stat.h>\n#include <linux/file.h>", 1)
    text = text.replace(needle, replacement, 1)
    syscalls.write_text(text, newline="\n")
    print("Applied native file identity/lifetime inspection service")
elif replacement not in text:
    raise SystemExit("Pinned syscall dispatcher differs; refusing speculative file-identity patch")

