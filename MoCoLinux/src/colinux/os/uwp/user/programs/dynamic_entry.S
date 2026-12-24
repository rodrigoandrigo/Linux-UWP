/* SPDX-License-Identifier: GPL-2.0-or-later */
.text
.global _start,linux_call,moco_dynamic_site
_start:
    mov %rdx,%r13
    mov (%rsp),%rdi
    lea 8(%rsp),%rsi
    lea 16(%rsp,%rdi,8),%rdx
    call dynamic_main
    mov %eax,%ebx
    call *%r13
    mov %ebx,%edi
    mov $60,%eax
    jmp moco_dynamic_site
linux_call:
    mov %rdi,%rax
    mov %rsi,%rdi
    mov %rdx,%rsi
    mov %rcx,%rdx
    mov %r8,%r10
    mov %r9,%r8
    xor %r9d,%r9d
moco_dynamic_site:
    syscall
    ret
.section .note.GNU-stack,"",@progbits
