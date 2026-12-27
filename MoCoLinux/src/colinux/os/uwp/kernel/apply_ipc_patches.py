# SPDX-License-Identifier: GPL-2.0-or-later
"""Pin native SHM attachments without mapping an LKL host task's absent mm."""
from pathlib import Path
import sys
source=Path(sys.argv[1])
target=source/'ipc/shm.c'
text=target.read_text()
marker='/* MOCO_NATIVE_SHM_FILE: real SysV permissions, attachment count and lifetime. */'
addition=r'''
#ifdef CONFIG_LKL
/* MOCO_NATIVE_SHM_FILE: real SysV permissions, attachment count and lifetime. */
long moco_native_shm_file(int id, int flags, int detach);
long moco_native_shm_file(int id, int flags, int detach)
{
    struct ipc_namespace *ns = current->nsproxy->ipc_ns;
    struct shmid_kernel *shp;
    struct file *file;
    struct shm_file_data data = { .id = id, .ns = ns };
    int fd, error;
    if (detach) { __shm_close(&data); return 0; }
    if (flags & ~SHM_RDONLY) return -EOPNOTSUPP;
    fd = get_unused_fd_flags(O_CLOEXEC);
    if (fd < 0) return fd;
    rcu_read_lock();
    shp = shm_obtain_object_check(ns, id);
    if (IS_ERR(shp)) { error = PTR_ERR(shp); goto fail; }
    error = -EACCES;
    if (ipcperms(ns, &shp->shm_perm,
                 (flags & SHM_RDONLY) ? S_IRUGO : S_IRUGO | S_IWUGO)) goto fail;
    error = security_shm_shmat(&shp->shm_perm, NULL, flags);
    if (error) goto fail;
    ipc_lock_object(&shp->shm_perm);
    if (!ipc_valid_object(&shp->shm_perm)) {
        ipc_unlock_object(&shp->shm_perm); error = -EIDRM; goto fail;
    }
    file = get_file(shp->shm_file);
    shp->shm_nattch++;
    shp->shm_atim = ktime_get_real_seconds();
    ipc_update_pid(&shp->shm_lprid, task_tgid(current));
    ipc_unlock_object(&shp->shm_perm);
    rcu_read_unlock();
    fd_install(fd, file);
    return fd;
fail:
    rcu_read_unlock();
    put_unused_fd(fd);
    return error;
}
#endif
'''
if marker not in text:
    anchor='static void shm_close(struct vm_area_struct *vma)\n'
    assert text.count(anchor)==1
    text=text.replace(anchor,addition+'\n'+anchor,1);target.write_text(text,newline='\n')
elif addition not in text:raise SystemExit('Pinned native SHM bridge differs')
target=source/'arch/lkl/kernel/syscalls.c';text=target.read_text()
service='''
\t/* MOCO_NATIVE_SHM: host-only fd pin/unpin, no guest pointers. */
\tif (no == -0x4d4f4355L) {
\t\textern long moco_native_shm_file(int, int, int);
\t\treturn moco_native_shm_file(params[0], params[1], params[2]);
\t}
'''
if 'MOCO_NATIVE_SHM:' not in text:
    anchor='\t/* MOCO_NATIVE_MAPPING_FILE: independent, positioned-I/O mapping anchor. */'
    assert text.count(anchor)==1
    text=text.replace('\n'+anchor,service+'\n'+anchor,1);target.write_text(text,newline='\n')
elif service not in text:raise SystemExit('Pinned native SHM service differs')
print('PASS: native SysV SHM uses existing LKL object and file lifetime')
