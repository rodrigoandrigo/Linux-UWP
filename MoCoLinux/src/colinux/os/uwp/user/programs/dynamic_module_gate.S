/* SPDX-License-Identifier: GPL-2.0-or-later */
.text
.global linux_call,moco_module_site
.hidden linux_call
linux_call:
    mov %rdi,%rax
    mov %rsi,%rdi
    mov %rdx,%rsi
    mov %rcx,%rdx
    mov %r8,%r10
    mov %r9,%r8
    xor %r9d,%r9d
moco_module_site:
    syscall
    ret
.section .note.GNU-stack,"",@progbits
