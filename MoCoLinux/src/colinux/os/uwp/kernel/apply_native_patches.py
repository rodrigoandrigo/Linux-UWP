# SPDX-License-Identifier: GPL-2.0-or-later
"""Apply pinned native-host, mapping, device and process-identity adaptations."""
from pathlib import Path
import shutil
import sys

source = Path(sys.argv[1])
path = source / "arch/lkl/kernel/stacktrace.c"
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

mapping_service = """
\t/* MOCO_NATIVE_MAPPING_FILE: independent, positioned-I/O mapping anchor. */
\tif (no == -0x4d4f4350L) {
\t\tstruct file *file = fget((unsigned int)params[0]), *copy;
\t\tint fd;
\t\tif (!file) return -EBADF;
\t\tcopy = file_clone_open(file);
\t\tfput(file);
\t\tif (IS_ERR(copy)) return PTR_ERR(copy);
\t\tcopy->f_flags &= ~O_APPEND;
\t\tfd = get_unused_fd_flags(O_CLOEXEC);
\t\tif (fd < 0) { fput(copy); return fd; }
\t\tfd_install(fd, copy);
\t\ttask_work_run();
\t\treturn fd;
\t}
"""

# Private host-only service: inspect a live descriptor inside LKL's task context.
# No guest syscall is mapped to this negative number. fget pins the file for
# inspection; the reported count excludes that temporary reference.
# Calls from native tasks are serialized by the existing cooperative scheduler.
# Snapshot its process ID at the same places Linux snapshots its own peer PID;
# uid/gid and the lifetime of the credential remain the real kernel mechanisms.
credential_service = """
\t/* MOCO_NATIVE_PEERCRED: PID snapshot follows the real Unix peer lifetime. */
\tif (no == -0x4d4f4351L) {
\t\tstruct file *file;
\t\tstruct socket *sock;
\t\tlong pid;
\t\tif (params[0] == -1) { moco_native_pid = params[1]; return 0; }
\t\tfile = fget((unsigned int)params[0]);
\t\tif (!file) return -EBADF;
\t\tsock = sock_from_file(file);
\t\tif (!sock || sock->sk->sk_family != AF_UNIX) { fput(file); return -ENOTSOCK; }
\t\tspin_lock(&sock->sk->sk_peer_lock);
\t\tpid = unix_sk(sock->sk)->moco_peer_pid;
\t\tspin_unlock(&sock->sk->sk_peer_lock);
\t\tfput(file);
\t\treturn pid;
\t}
"""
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
elif replacement not in text.replace(mapping_service, "", 1).replace(credential_service,"",1):
    raise SystemExit("Pinned syscall dispatcher differs; refusing speculative file-identity patch")

# An independent description pins the inode without inheriting changes to the
# guest description's O_APPEND or file position. Reuse the existing host ABI.

if 'MOCO_NATIVE_MAPPING_FILE' not in text:
    anchor = "\tif (no < 0 || no >= __NR_syscalls)\n\t\treturn -ENOSYS;\n\tsyscall_handler_t handler = (syscall_handler_t)syscall_table[no];"
    if text.count(anchor) != 1:
        raise SystemExit('Pinned syscall range guard differs')
    text = text.replace(anchor, mapping_service + anchor, 1)
    syscalls.write_text(text, newline="\n")
    print('Applied independent mapping-file anchor service')
elif mapping_service not in text:
    raise SystemExit('Pinned mapping-file service differs')

if 'MOCO_NATIVE_PEERCRED' not in text:
    text=text.replace('#include <linux/file.h>','#include <linux/file.h>\n#include <net/af_unix.h>\nunsigned long moco_native_pid;',1)
    anchor='\t/* MOCO_NATIVE_MAPPING_FILE: independent, positioned-I/O mapping anchor. */'
    assert text.count(anchor)==1
    # Keep each private service removable for the dispatcher fingerprint above.
    text=text.replace('\n'+anchor,credential_service+'\n'+anchor,1)
    syscalls.write_text(text,newline='\n')
elif credential_service not in text:
    raise SystemExit('Pinned peer credential service differs')

path=source/'include/net/af_unix.h'
text=path.read_text()
if 'moco_peer_pid' not in text:
    anchor='struct unix_sock {\n'
    assert text.count(anchor)==1
    # sk must remain first: append immediately after the first sock member.
    anchor='\tstruct sock\t\tsk;'
    assert text.count(anchor)==1
    text=text.replace(anchor,anchor+'\n#ifdef CONFIG_LKL\n\tunsigned long moco_peer_pid;\n#endif',1)
    path.write_text(text,newline='\n')
path=source/'net/unix/af_unix.c'
text=path.read_text()
if 'MOCO_NATIVE_PEER_PID' not in text:
    anchor='static void init_peercred(struct sock *sk)\n{'
    assert text.count(anchor)==1
    text=text.replace(anchor,'''#ifdef CONFIG_LKL
extern unsigned long moco_native_pid;
#endif
/* MOCO_NATIVE_PEER_PID: capture at socketpair/connect/listen, like sk_peer_pid. */
'''+anchor+'''\n#ifdef CONFIG_LKL
\tunix_sk(sk)->moco_peer_pid = moco_native_pid;
#endif''',1)
    anchor='\tsk->sk_peer_pid = get_pid(peersk->sk_peer_pid);'
    assert text.count(anchor)==1
    text=text.replace(anchor,anchor+'''\n#ifdef CONFIG_LKL
\tunix_sk(sk)->moco_peer_pid = unix_sk(peersk)->moco_peer_pid;
#endif''',1)
    path.write_text(text,newline='\n')

# memfd_create starts with an empty tiny-shmem file. get_order(0) is not a
# valid allocation order; an empty file needs no contiguous pages at all.
ramfs = kernel_dir.parents[2] / 'fs/ramfs/file-nommu.c'
text = ramfs.read_text()
needle = '\t/* make various checks */\n\torder = get_order(newsize);'
replacement = '\t/* MOCO_NATIVE_EMPTY_SHMEM: memfd starts empty. */\n\tif (!newsize)\n\t\treturn 0;\n\n' + needle
if replacement in text:
    pass
elif text.count(needle) == 1:
    ramfs.write_text(text.replace(needle, replacement, 1), newline='\n')
    print('Applied empty NOMMU shmem allocation fix')
else:
    raise SystemExit('Pinned ramfs allocation checks differ')


# Host syscall threads carry PF_KTHREAD in LKL but already execute task_work_run
# at every native syscall boundary. Use that existing path for final fput/mntput
# as real user tasks do, so clean umount completes before the host halts LKL.
for relative, before, after in (
    ('fs/file_table.c',
     '\t\tif (likely(!in_interrupt() && !(task->flags & PF_KTHREAD))) {',
     '\t\t/* MOCO_NATIVE_TASK_WORK: drain at the host syscall boundary. */\n'
     '\t\tif (likely(!in_interrupt() && ( !(task->flags & PF_KTHREAD)\n'
     '#ifdef CONFIG_LKL\n\t\t    || test_thread_flag(TIF_HOST_THREAD)\n#endif\n\t\t))) {'),
    ('fs/namespace.c',
     '\t\tif (likely(!(task->flags & PF_KTHREAD))) {',
     '\t\t/* MOCO_NATIVE_TASK_WORK: synchronous host mount cleanup. */\n'
     '\t\tif (likely(!(task->flags & PF_KTHREAD)\n'
     '#ifdef CONFIG_LKL\n\t\t    || test_thread_flag(TIF_HOST_THREAD)\n#endif\n\t\t)) {'),
):
    target=source/relative
    text=target.read_text()
    if 'MOCO_NATIVE_TASK_WORK' in text:
        continue
    if text.count(before)!=1:
        raise SystemExit('Pinned task work boundary differs: '+relative)
    target.write_text(text.replace(before,after,1),newline='\n')
    print('Applied host task cleanup boundary: '+relative)
