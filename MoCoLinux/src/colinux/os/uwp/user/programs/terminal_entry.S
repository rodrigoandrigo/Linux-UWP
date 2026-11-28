/* SPDX-License-Identifier: GPL-2.0-or-later */
.text
.global _start, linux_call, moco_terminal_site
_start:
    mov (%rsp), %rdi
    lea 8(%rsp), %rsi
    lea 16(%rsp,%rdi,8), %rdx
    call terminal_main
    mov %eax, %edi
    mov $60, %eax
    jmp terminal_exit
linux_call:
    mov %rdi, %rax
    mov %rsi, %rdi
    mov %rdx, %rsi
    mov %rcx, %rdx
    mov %r8, %r10
    mov %r9, %r8
    xor %r9d, %r9d
terminal_exit:
moco_terminal_site:
    syscall
    ret
.section .note.GNU-stack,"",@progbits
