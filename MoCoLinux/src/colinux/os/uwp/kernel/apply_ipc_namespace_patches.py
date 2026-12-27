# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import sys
source=Path(sys.argv[1])
ns=r'''
#ifdef CONFIG_LKL
/* MOCO_NATIVE_IPC_NS: referenced nsproxy handles, private to the host bridge. */
#include <linux/nsproxy.h>
#include <linux/proc_ns.h>
#include <linux/ipc_namespace.h>
#include <linux/namei.h>
#include <linux/file.h>
long moco_native_ipc_namespace(long op, long value);
long moco_native_ipc_namespace(long op, long value)
{
    struct nsproxy *ns = (struct nsproxy *)value, *created = NULL;
    struct path path;
    struct file *file;
    int error, fd;
    if (op == 0) { get_nsproxy(current->nsproxy); return (long)current->nsproxy; }
    if (op == 1) {
        error = unshare_nsproxy_namespaces(CLONE_NEWIPC, &created, NULL, NULL);
        return error ? error : (long)created;
    }
    if (op == 2) { get_nsproxy(ns); switch_task_namespaces(current, ns); return 0; }
    if (op == 3) { put_nsproxy(ns); return 0; }
    if (op == 5) return ns->ipc_ns->ns.inum;
    if (op != 4) return -EINVAL;
    error = ns_get_path(&path, current, &ipcns_operations);
    if (error) return error;
    file = dentry_open(&path, O_RDONLY, current_cred());
    path_put(&path);
    if (IS_ERR(file)) return PTR_ERR(file);
    fd = get_unused_fd_flags(O_CLOEXEC);
    if (fd < 0) { fput(file); return fd; }
    fd_install(fd, file);
    return fd;
}
#endif
'''
p=source/'ipc/namespace.c';s=p.read_text()
if 'MOCO_NATIVE_IPC_NS:' not in s:p.write_text(s+ns,newline='\n')
elif ns not in s:raise SystemExit('Pinned native IPC namespace bridge differs')
cookie=r'''
#ifdef CONFIG_LKL
/* MOCO_NATIVE_MQ_COOKIE: use Linux netlink ownership with native waiters. */
struct moco_mq_cookie { struct sock *sock; struct sk_buff *skb; };
long moco_native_mq_cookie(long op, long value, const void *bytes);
long moco_native_mq_cookie(long op, long value, const void *bytes)
{
    struct moco_mq_cookie *cookie;
    struct fd file;
    long timeout = 0;
    int error;
    if (op) {
        cookie = (struct moco_mq_cookie *)value;
        set_cookie(cookie->skb, op == 1 ? NOTIFY_WOKENUP : NOTIFY_REMOVED);
        netlink_sendskb(cookie->sock, cookie->skb);
        kfree(cookie);
        return 0;
    }
    cookie = kzalloc(sizeof(*cookie), GFP_KERNEL);
    if (!cookie) return -ENOMEM;
    cookie->skb = alloc_skb(NOTIFY_COOKIE_LEN, GFP_KERNEL);
    if (!cookie->skb) { kfree(cookie); return -ENOMEM; }
    skb_put_data(cookie->skb, bytes, NOTIFY_COOKIE_LEN);
retry:
    file = fdget(value);
    if (!fd_file(file)) { error = -EBADF; goto fail; }
    cookie->sock = netlink_getsockbyfilp(fd_file(file));
    fdput(file);
    if (IS_ERR(cookie->sock)) { error = PTR_ERR(cookie->sock); goto fail; }
    error = netlink_attachskb(cookie->sock, cookie->skb, &timeout, NULL);
    if (error == 1) goto retry;
    if (error) { kfree(cookie); return error; } /* attachskb consumed skb/sock */
    return (long)cookie;
fail:
    kfree_skb(cookie->skb); kfree(cookie); return error;
}
#endif
'''
p=source/'ipc/mqueue.c';s=p.read_text()
if 'MOCO_NATIVE_MQ_COOKIE:' not in s:p.write_text(s+cookie,newline='\n')
elif cookie not in s:raise SystemExit('Pinned native mqueue cookie bridge differs')
p=source/'arch/lkl/kernel/syscalls.c';s=p.read_text()
service='''
\t/* MOCO_NATIVE_M30: IPC namespace and mqueue netlink lifetime. */
\tif (no == -0x4d4f4356L) {
\t\textern long moco_native_ipc_namespace(long, long);
\t\treturn moco_native_ipc_namespace(params[0], params[1]);
\t}
\tif (no == -0x4d4f4357L) {
\t\textern long moco_native_mq_cookie(long, long, const void *);
\t\treturn moco_native_mq_cookie(params[0], params[1], (const void *)params[2]);
\t}
'''
if 'MOCO_NATIVE_M30:' not in s:
    anchor='\t/* MOCO_NATIVE_MAPPING_FILE: independent, positioned-I/O mapping anchor. */'
    assert s.count(anchor)==1
    p.write_text(s.replace('\n'+anchor,service+'\n'+anchor,1),newline='\n')
elif service not in s:raise SystemExit('Pinned M30 syscall service differs')
print('PASS: real IPC namespaces and native netlink notification lifetime')
