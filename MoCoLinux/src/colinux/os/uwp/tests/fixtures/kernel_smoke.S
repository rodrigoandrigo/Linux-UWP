/* SPDX-License-Identifier: GPL-2.0-or-later */
.text
.global _start
.global moco_uname_site, moco_clock_site, moco_open_site, moco_filewrite_site
.global moco_seek_site, moco_read_site, moco_close_site, moco_stdout_site, moco_exit_site
.global moco_mmap_site, moco_protect_site, moco_readonly_site, moco_unmap_site
_start:
    mov $9, %eax
    xor %edi, %edi
    mov $8192, %esi
    mov $3, %edx
    mov $0x22, %r10d
    mov $-1, %r8
    xor %r9d, %r9d
moco_mmap_site:
    syscall
    test %rax, %rax
    js failed
    mov %rax, %r13
    cmpq $0, 4096(%r13)
    jne failed
    movq $123, 4096(%r13)
    mov $63, %eax
    mov %r13, %rdi
moco_uname_site:
    syscall
    test %rax, %rax
    jne failed
    cmpl $0x756e694c, (%r13)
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
    mov $257, %eax
    mov $-100, %edi
    lea path(%rip), %rsi
    mov $0x242, %edx
    mov $0600, %r10d
moco_open_site:
    syscall
    test %rax, %rax
    js failed
    mov %eax, %r12d
    mov $1, %eax
    mov %r12d, %edi
    lea message(%rip), %rsi
    mov $message_end-message, %edx
moco_filewrite_site:
    syscall
    cmp $message_end-message, %rax
    jne failed
    mov $8, %eax
    mov %r12d, %edi
    xor %esi, %esi
    xor %edx, %edx
moco_seek_site:
    syscall
    test %rax, %rax
    jne failed
    xor %eax, %eax
    mov %r12d, %edi
    lea readback(%rip), %rsi
    mov $message_end-message, %edx
moco_read_site:
    syscall
    cmp $message_end-message, %rax
    jne failed
    lea readback(%rip), %rsi
    lea message(%rip), %rdi
    mov $message_end-message, %ecx
    repe cmpsb
    jne failed
    mov $3, %eax
    mov %r12d, %edi
moco_close_site:
    syscall
    test %rax, %rax
    jne failed
    mov $10, %eax
    mov %r13, %rdi
    mov $8192, %esi
    mov $1, %edx
moco_protect_site:
    syscall
    test %rax, %rax
    jne failed
    cmpq $123, 4096(%r13)
    jne failed
    mov $63, %eax
    mov %r13, %rdi
moco_readonly_site:
    syscall
    cmp $-14, %rax
    jne failed
    mov $11, %eax
    mov %r13, %rdi
    mov $8192, %esi
moco_unmap_site:
    syscall
    test %rax, %rax
    jne failed
    mov $1, %eax
    mov $1, %edi
    lea message(%rip), %rsi
    mov $message_end-message, %edx
moco_stdout_site:
    syscall
    cmp $message_end-message, %rax
    jne failed
    mov $43, %edi
    jmp finish
failed:
    mov $125, %edi
finish:
    mov $60, %eax
moco_exit_site:
    syscall
    ud2
.section .rodata
path: .asciz "/native-user-probe.txt"
message: .ascii "Linux ELF using real Linux VFS\n"
message_end:
.bss
.balign 8
uts: .skip 390
readback: .skip 64
.section .note.GNU-stack,"",@progbits
