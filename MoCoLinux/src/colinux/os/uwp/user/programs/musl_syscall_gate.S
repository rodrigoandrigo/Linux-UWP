/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Private source-port syscall gate; all registers retain Linux syscall ABI. */
.text
.global moco_libc_syscall_gate
.hidden moco_libc_syscall_gate
.type moco_libc_syscall_gate,@function
moco_libc_syscall_gate:
.global moco_libc_site
moco_libc_site:
    syscall
    ret
.size moco_libc_syscall_gate,.-moco_libc_syscall_gate
.section .note.GNU-stack,"",@progbits
