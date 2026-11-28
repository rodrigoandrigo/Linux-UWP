/* SPDX-License-Identifier: GPL-2.0-or-later */
.text
.global _start
.global moco_write_site
.global moco_exit_site
.global moco_clock_site
_start:
    cmpq $1, (%rsp)
    jne failed
    mov %rsp, %rax
    and $15, %eax
    jne failed
    sub $32, %rsp
    mov $228, %eax
    mov $1, %edi
    mov %rsp, %rsi
moco_clock_site:
    syscall
    test %rax, %rax
    jne failed
    cmpq $1000000000, 8(%rsp)
    jae failed
    add $32, %rsp
    mov $1, %eax
    mov $1, %edi
    lea message(%rip), %rsi
    mov $message_end-message, %edx
moco_write_site:
    syscall
    cmp $message_end-message, %rax
    jne failed
    mov $37, %edi
    jmp finish
failed:
    mov $126, %edi
finish:
    mov $60, %eax
moco_exit_site:
    syscall
    ud2
.section .rodata
message:
    .ascii "Linux ELF x86-64: native write/exit OK\n"
message_end:
.section .note.GNU-stack,"",@progbits
