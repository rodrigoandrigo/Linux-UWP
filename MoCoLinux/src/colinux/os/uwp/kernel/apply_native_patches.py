# SPDX-License-Identifier: GPL-2.0-or-later
"""Apply pinned native-host, mapping, device and process-identity adaptations."""
from pathlib import Path
import shutil
import sys
import re

source = Path(sys.argv[1])
# M25: N_TTY still decides ISIG, VLNEXT, raw mode and flushing semantics.
tty_header=source/'include/linux/tty.h';tty_text=tty_header.read_text()
if 'MOCO_NATIVE_TTY_SIGNALS' not in tty_text:
    tty_text+='\n/* MOCO_NATIVE_TTY_SIGNALS: native groups are not LKL tasks. */\n#ifdef CONFIG_LKL\nextern void moco_uwp_tty_signal(unsigned int major, unsigned int minor, unsigned int signal);\n#define moco_native_tty_signal(tty, sig) moco_uwp_tty_signal(MAJOR(tty_devnum(tty)), MINOR(tty_devnum(tty)), sig)\n#else\n#define moco_native_tty_signal(tty, sig) do {} while (0)\n#endif\n'
    tty_header.write_text(tty_text,newline='\n')
for file,anchor,addition in [
    ('drivers/tty/n_tty.c','static void __isig(int sig, struct tty_struct *tty)\n{','\n\tmoco_native_tty_signal(tty, sig);'),
    ('drivers/tty/tty_io.c','\t/* Signal the foreground process group */','\tmoco_native_tty_signal(tty, SIGWINCH);\n'),
    ('drivers/tty/tty_io.c','\tf = tty_release_redirect(tty);','\tmoco_native_tty_signal(tty, SIGHUP);\n\tmoco_native_tty_signal(tty, SIGCONT);\n')]:
    p=source/file;text=p.read_text();replacement=anchor+addition if file.endswith('n_tty.c') else addition+anchor
    if replacement not in text:
        assert text.count(anchor)==1, file
        p.write_text(text.replace(anchor,replacement,1),newline='\n')
# Keep the scheduler invariant diagnostic actionable under parallel host load.
cpu_path=source/'arch/lkl/kernel/cpu.c'
cpu_text=cpu_path.read_text()
old='\tif (cpu.count > 1)\n\t\tlkl_bug("bad count while changing owner\\n");'
new='''\tif (cpu.count > 1) {
        lkl_printf("LKL CPU owner transition: count=%u self=%llu owner=%llu next=%llu task=%s preempt=%u irq=%lu pending=%u\\n",
                   cpu.count, (unsigned long long)lkl_ops->thread_self(),
                   (unsigned long long)cpu.owner, (unsigned long long)owner,
                   current->comm, preempt_count(), arch_local_save_flags(), cpu.irqs_pending);
        dump_stack();
        lkl_bug("bad count while changing owner\\n");
    }'''
if old in cpu_text:
    cpu_text=cpu_text.replace(old,new,1);cpu_path.write_text(cpu_text,newline='\n')
elif new not in cpu_text:raise SystemExit('Pinned CPU invariant differs')
old='''\t\tthread_sched_jb();
\t\treturn;
\t}

\tif (--cpu.count > 0)'''
new='''\t\tthread_sched_jb();
        /* MOCO_CPU_NO_HANDOFF: schedule may select the same, reawoken host
         * task. Only a real __switch_to transfers ownership. In that case
         * the jump returns without this CPU reference; otherwise drop it
         * below, exactly once, before returning to host/TLS destructors. */
        lkl_ops->mutex_lock(cpu.lock);
        if (!cpu.owner || !lkl_ops->thread_equal(cpu.owner, lkl_ops->thread_self())) {
            lkl_ops->mutex_unlock(cpu.lock);
            return;
        }
        moco_cpu_no_handoff_releases++;
\t}

\tif (--cpu.count > 0)'''
if 'MOCO_CPU_NO_HANDOFF' not in cpu_text:
    if cpu_text.count(old)!=1:raise SystemExit('Pinned CPU release branch differs')
    cpu_text=cpu_text.replace('} cpu;','} cpu;\nunsigned long moco_cpu_no_handoff_releases;',1).replace(old,new,1)
    cpu_path.write_text(cpu_text,newline='\n')
    print('Applied conditional CPU release after a scheduler no-handoff return')
# Guard the post-handoff inspection against shutdown freeing cpu.lock.
old='''        lkl_ops->mutex_lock(cpu.lock);
        if (!cpu.owner || !lkl_ops->thread_equal(cpu.owner, lkl_ops->thread_self())) {
            lkl_ops->mutex_unlock(cpu.lock);
            return;
        }
        moco_cpu_no_handoff_releases++;'''
new='''        /* Pair with shutdown_gate before touching a possibly retired lock. */
        if (__sync_fetch_and_add(&cpu.shutdown_gate, 1) >= MAX_THREADS) {
            __sync_fetch_and_sub(&cpu.shutdown_gate, 1);
            return;
        }
        lkl_ops->mutex_lock(cpu.lock);
        if (!cpu.owner || !lkl_ops->thread_equal(cpu.owner, lkl_ops->thread_self())) {
            lkl_ops->mutex_unlock(cpu.lock);
            __sync_fetch_and_sub(&cpu.shutdown_gate, 1);
            return;
        }
        __sync_fetch_and_sub(&cpu.shutdown_gate, 1);
        moco_cpu_no_handoff_releases++;'''
if old in cpu_text:cpu_text=cpu_text.replace(old,new,1)
elif new not in cpu_text.replace('handoff_sequence != moco_cpu_switch_sequence || ','',1).replace('        moco_cpu_record(5, __builtin_return_address(0));\n','',1):raise SystemExit('CPU handoff lifetime guard differs')
if 'moco_cpu_force_no_handoff' not in cpu_text:
    cpu_text=cpu_text.replace('unsigned long moco_cpu_no_handoff_releases;','''unsigned long moco_cpu_no_handoff_releases;
static bool moco_cpu_force_no_handoff;
/* Host-only regression hook; never mapped to a guest syscall. */
long moco_cpu_test_handoff(long arm)
{
    if (cpu.count != 1 || !cpu.owner ||
        !lkl_ops->thread_equal(cpu.owner, lkl_ops->thread_self())) return -EUCLEAN;
    if (arm) moco_cpu_force_no_handoff = true;
    return moco_cpu_no_handoff_releases;
}''',1)
    cpu_text=cpu_text.replace('!single_task_running() && cpu.count == 1','(!single_task_running() || moco_cpu_force_no_handoff) && cpu.count == 1',1)
    cpu_text=cpu_text.replace('\t\tthread_sched_jb();\n        /* MOCO_CPU_NO_HANDOFF','\t\tif (moco_cpu_force_no_handoff) moco_cpu_force_no_handoff = false;\n        else thread_sched_jb();\n        /* MOCO_CPU_NO_HANDOFF',1)
cpu_path.write_text(cpu_text,newline='\n')
if 'moco_cpu_switch_sequence' not in cpu_text:
    cpu_text=cpu_text.replace('unsigned long moco_cpu_no_handoff_releases;','unsigned long moco_cpu_no_handoff_releases;\nstatic unsigned long moco_cpu_switch_sequence;',1)
    cpu_text=cpu_text.replace('\tcpu.owner = owner;','\t++moco_cpu_switch_sequence;\n\tcpu.owner = owner;',1)
    cpu_text=cpu_text.replace('void lkl_cpu_put(void)\n{','void lkl_cpu_put(void)\n{\n    unsigned long handoff_sequence;',1)
    anchor='\t\tlkl_ops->mutex_unlock(cpu.lock);\n\t\tif (moco_cpu_force_no_handoff)'
    if cpu_text.count(anchor)!=1:raise SystemExit('CPU handoff sequence anchor differs')
    cpu_text=cpu_text.replace(anchor,'        handoff_sequence = moco_cpu_switch_sequence;\n'+anchor,1)
    cpu_text=cpu_text.replace('if (!cpu.owner || !lkl_ops->thread_equal(cpu.owner, lkl_ops->thread_self())) {','if (handoff_sequence != moco_cpu_switch_sequence || !cpu.owner || !lkl_ops->thread_equal(cpu.owner, lkl_ops->thread_self())) {',1)
    cpu_path.write_text(cpu_text,newline='\n')
cpu_syscalls=source/'arch/lkl/kernel/syscalls.c'
if 'MOCO_CPU_REF_TRACE' not in cpu_text:
    anchor='static int __cpu_try_get_lock(int n)'
    trace='''/* MOCO_CPU_REF_TRACE: bounded diagnostics, no Linux locks/callbacks on record. */
struct moco_cpu_trace { unsigned kind, count; unsigned long self, owner, sequence; void *caller; char comm[16]; };
static struct moco_cpu_trace moco_cpu_traces[64];
static unsigned moco_cpu_trace_at;
static void moco_cpu_record(unsigned kind, void *caller)
{
    struct moco_cpu_trace *t = &moco_cpu_traces[moco_cpu_trace_at++ % 64];
    unsigned i;
    t->kind=kind; t->count=cpu.count; t->self=lkl_ops->thread_self();
    t->owner=cpu.owner; t->sequence=moco_cpu_switch_sequence; t->caller=caller;
    for(i=0;i<15;i++) t->comm[i]=current->comm[i]; t->comm[15]=0;
}
static void moco_cpu_trace_dump(void)
{
    unsigned start=moco_cpu_trace_at>64?moco_cpu_trace_at-64:0, i;
    for(i=start;i<moco_cpu_trace_at;i++) {
        struct moco_cpu_trace *t=&moco_cpu_traces[i%64];
        lkl_printf("CPU_REF kind=%u count=%u self=%lu owner=%lu seq=%lu task=%s caller=%p\\n",t->kind,t->count,t->self,t->owner,t->sequence,t->comm,t->caller);
    }
}

'''
    if cpu_text.count(anchor)!=1:raise SystemExit('CPU trace anchor differs')
    cpu_text=cpu_text.replace(anchor,trace+anchor,1)
    cpu_text=cpu_text.replace('\tcpu.count++;','\tcpu.count++;\n    moco_cpu_record(1, __builtin_return_address(0));',1)
    anchor='void lkl_cpu_change_owner(lkl_thread_t owner)\n{\n\tlkl_ops->mutex_lock(cpu.lock);'
    cpu_text=cpu_text.replace(anchor,anchor+'\n    moco_cpu_record(6, __builtin_return_address(0));\n    if (cpu.count>1) moco_cpu_trace_dump();',1)
    anchor='\tif (!cpu.count || !cpu.owner ||'
    cpu_text=cpu_text.replace(anchor,'    moco_cpu_record(2, __builtin_return_address(0));\n    if (!cpu.count || !cpu.owner || !lkl_ops->thread_equal(cpu.owner,lkl_ops->thread_self())) moco_cpu_trace_dump();\n'+anchor,1)
    cpu_text=cpu_text.replace('        handoff_sequence = moco_cpu_switch_sequence;','        moco_cpu_record(3, __builtin_return_address(0));\n        handoff_sequence = moco_cpu_switch_sequence;',1)
    anchor='        if (handoff_sequence != moco_cpu_switch_sequence || !cpu.owner'
    cpu_text=cpu_text.replace(anchor,'        moco_cpu_record(5, __builtin_return_address(0));\n'+anchor,1)
    cpu_path.write_text(cpu_text,newline='\n')
cpu_sys_text=cpu_syscalls.read_text()
if 'MOCO_CPU_CALL_TRACE' not in cpu_sys_text:
    anchor='\tret = run_syscall(no, params);'
    if cpu_sys_text.count(anchor)!=1:raise SystemExit('CPU syscall trace anchor differs')
    cpu_sys_text=cpu_sys_text.replace(anchor,'    /* MOCO_CPU_CALL_TRACE: correlate host destructor recursion. */\n    { extern void moco_cpu_note_syscall(long no); moco_cpu_note_syscall(no); }\n'+anchor,1)
    cpu_syscalls.write_text(cpu_sys_text,newline='\n')
if 'void moco_cpu_note_syscall' not in cpu_text:
    anchor='static int __cpu_try_get_lock(int n)'
    cpu_text=cpu_text.replace(anchor,'void moco_cpu_note_syscall(long no) { moco_cpu_record(10, (void *)no); }\n\n'+anchor,1)
    anchor='\t__cpu_try_get_unlock(ret, 1);\n\n\treturn ret;'
    if cpu_text.count(anchor)!=2:raise SystemExit('CPU get trace anchors differ')
    cpu_text=cpu_text.replace(anchor,'\tif (ret>0) moco_cpu_record(11, __builtin_return_address(0));\n'+anchor,1)
    cpu_text=cpu_text.replace('task=%s caller=%p\\n','task=%s caller=%llx\\n').replace('t->comm,t->caller);','t->comm,(unsigned long long)t->caller);')
    cpu_path.write_text(cpu_text,newline='\n')
if 'MOCO_CPU_HANDOFF_PROBE' not in cpu_sys_text:
    anchor='\tlong ret;\n\n\t/* MOCO_NATIVE_FILE_INFO'
    if cpu_sys_text.count(anchor)!=1:raise SystemExit('CPU host-only probe dispatcher differs')
    cpu_sys_text=cpu_sys_text.replace(anchor,'''\tlong ret;
    /* MOCO_CPU_HANDOFF_PROBE: validate scheduler no-switch returns. */
    if (no == -0x4d4f4353L) {
        extern long moco_cpu_test_handoff(long arm);
        return moco_cpu_test_handoff(params[0]);
    }

\t/* MOCO_NATIVE_FILE_INFO''',1)
    cpu_syscalls.write_text(cpu_sys_text,newline='\n')
# LKL host pointers have no Linux struct page backing. Keep FUSE's normal
# request locking and iterator copies, without pinning Windows host pages.
fuse_path = source / "fs/fuse/dev.c"
fuse_text = fuse_path.read_text()
fuse_helper = """
#ifdef CONFIG_LKL
static int moco_fuse_copy_iter(struct fuse_copy_state *cs, void *buffer, unsigned size)
{
    size_t copied;
    int err = unlock_request(cs->req);
    if (err) return err;
    if (cs->write)
        copied = buffer ? copy_to_iter(buffer, size, cs->iter) : iov_iter_zero(size, cs->iter);
    else if (buffer)
        copied = copy_from_iter(buffer, size, cs->iter);
    else {
        copied = min_t(size_t, size, iov_iter_count(cs->iter));
        iov_iter_advance(cs->iter, copied);
    }
    err = lock_request(cs->req);
    return err ? err : (copied == size ? 0 : -EFAULT);
}
#endif

"""
if "static int moco_fuse_copy_iter" not in fuse_text:
    anchor = "static int fuse_copy_page(struct fuse_copy_state *cs, struct page **pagep,"
    if anchor not in fuse_text: raise SystemExit("Pinned FUSE page copy differs")
    fuse_text = fuse_text.replace(anchor, fuse_helper + anchor, 1)
    anchor = "\tstruct page *page = *pagep;\n"
    replacement = anchor + """
#ifdef CONFIG_LKL
    if (!cs->pipebufs) {
        void *address = page ? kmap_local_page(page) : NULL;
        if (page && zeroing && count < PAGE_SIZE) clear_highpage(page);
        err = moco_fuse_copy_iter(cs, address ? address + offset : NULL, count);
        if (address) kunmap_local(address);
        if (page && !cs->write) flush_dcache_page(page);
        return err;
    }
#endif
"""
    if anchor not in fuse_text: raise SystemExit("Pinned FUSE page declaration differs")
    fuse_text = fuse_text.replace(anchor, replacement, 1)
    anchor = "static int fuse_copy_one(struct fuse_copy_state *cs, void *val, unsigned size)\n{\n"
    if anchor not in fuse_text: raise SystemExit("Pinned FUSE argument copy differs")
    fuse_text = fuse_text.replace(anchor, anchor + "#ifdef CONFIG_LKL\n    if (!cs->pipebufs) return moco_fuse_copy_iter(cs, val, size);\n#endif\n", 1)
    fuse_path.write_text(fuse_text, newline="\n")
    print("Applied LKL FUSE host iterator copies")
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
old_proc_service = """
\t/* MOCO_NATIVE_PROC: VFS paths/identity; host pointers, never a guest ABI. */
\tif (no == -0x4d4f4354L) {
\t\tstruct file *file = fget((unsigned int)params[0]);
\t\tchar *out = (char *)params[1], *name;
\t\tunsigned long length = params[2];
\t\tunsigned long long *info = (unsigned long long *)params[3];
\t\tif (!file) return -EBADF;
\t\tif (!out || length < 2 || length > 4096 || !info) { fput(file); return -EINVAL; }
\t\tname = d_path(&file->f_path, out, length);
\t\tif (IS_ERR(name)) { long error=PTR_ERR(name);fput(file);return error; }
\t\tmemmove(out, name, strlen(name)+1);
\t\tinfo[0]=file->f_flags;info[1]=file->f_pos;
\t\tinfo[2]=file_inode(file)->i_ino;info[3]=new_encode_dev(file_inode(file)->i_sb->s_dev);
\t\tfput(file);task_work_run();return 0;
\t}
"""
proc_service = """
\t/* MOCO_NATIVE_PROC: VFS paths/identity; host pointers, never a guest ABI. */
\tif (no == -0x4d4f4354L) {
\t\tstruct file *file = fget_raw((unsigned int)params[0]);
\t\tchar *out = (char *)params[1], *name;
\t\tunsigned long length = params[2];
\t\tunsigned long long *info = (unsigned long long *)params[3];
\t\tif (!file) return -EBADF;
\t\tif (params[4]) {
\t\t\tstruct file *copy;int fd;unsigned flags=params[4]-1;
\t\t\tif (flags & (O_CREAT|O_EXCL|O_TRUNC) || file->f_path.dentry->d_sb->s_magic == ANON_INODE_FS_MAGIC) {fput(file);return -EOPNOTSUPP;}
\t\t\tcopy=dentry_open(&file->f_path,flags,current_cred());fput(file);
\t\t\tif (IS_ERR(copy))return PTR_ERR(copy);
\t\t\tfd=get_unused_fd_flags(O_CLOEXEC);if(fd<0){fput(copy);return fd;}fd_install(fd,copy);task_work_run();return fd;
\t\t}
\t\tif (!out || length < 2 || length > 4096 || !info) { fput(file); return -EINVAL; }
\t\tname = d_path(&file->f_path, out, length);
\t\tif (IS_ERR(name)) { long error=PTR_ERR(name);fput(file);return error; }
\t\tmemmove(out, name, strlen(name)+1);
\t\tinfo[0]=file->f_flags;info[1]=file->f_pos;
\t\tinfo[2]=file_inode(file)->i_ino;info[3]=new_encode_dev(file_inode(file)->i_sb->s_dev);
\t\tfput(file);task_work_run();return 0;
\t}
"""
previous_proc_service = proc_service.replace("fget_raw((unsigned int)params[0])","fget((unsigned int)params[0])")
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
elif replacement not in re.sub(r'    /\* MOCO_CPU_HANDOFF_PROBE:.*?\n    }\n','',re.sub(r'\n\t/\* MOCO_NATIVE_SHM:.*?\n\t}\n', '', re.sub(r'\n\t/\* MOCO_NATIVE_M30:.*?\n\t}\n\tif \(no == -0x4d4f4357L\) \{.*?\n\t}\n', '', text, flags=re.S), flags=re.S).replace(mapping_service, "", 1).replace(credential_service,"",1).replace(proc_service,"",1).replace(old_proc_service,"",1).replace(previous_proc_service,"",1),count=1,flags=re.S):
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

# Native /proc metadata pins the actual VFS path, including rename/unlink.
if '#include <linux/magic.h>' not in text:
    text=text.replace('#include <linux/file.h>','#include <linux/file.h>\n#include <linux/magic.h>',1)
    syscalls.write_text(text,newline='\n')
if previous_proc_service in text:
    text=text.replace(previous_proc_service,proc_service,1);syscalls.write_text(text,newline='\n')
if old_proc_service in text:
    text=text.replace(old_proc_service,proc_service,1);syscalls.write_text(text,newline='\n')
if 'MOCO_NATIVE_PROC:' not in text:
    text=text.replace('#include <linux/file.h>','#include <linux/file.h>\n#include <linux/dcache.h>\n#include <linux/kdev_t.h>',1)
    anchor='\t/* MOCO_NATIVE_MAPPING_FILE: independent, positioned-I/O mapping anchor. */'
    assert text.count(anchor)==1
    text=text.replace('\n'+anchor,proc_service+'\n'+anchor,1)
    syscalls.write_text(text,newline='\n')
elif proc_service not in text:
    raise SystemExit('Pinned native proc inspection service differs')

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

# M29 shares the pinned SHM file without using an LKL host-task mm.
import runpy
runpy.run_path(str(Path(__file__).with_name("apply_ipc_patches.py")),run_name="__main__")

runpy.run_path(str(Path(__file__).with_name("apply_ipc_namespace_patches.py")),run_name="__main__")
