/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Bounded, PIC fixture. No interrupts, syscalls, libraries or emulation. */
.text
.code32
.global probe32_entry,probe32_tls,probe64_return
probe32_entry:
    movl $1,48(%ebx)
    xorl %eax,%eax
    movw %cs,%ax
    movl %eax,52(%ebx)
    movl $0x12340000,%eax
    .byte 0x40 /* INC EAX in i386; REX in long mode. */
    nop
    movl %eax,56(%ebx)
    movl $2,48(%ebx)
    ljmpl *(%ebx)
probe32_tls:
    movl $3,48(%ebx)
    /* Compatibility mode uses the low 32 GS base bits. The host computes
       the offset to our private canary. GS itself is never reconfigured. */
    movl 60(%ebx),%ecx
    movl %gs:(%ecx),%eax
    movl %eax,68(%ebx)
    incl %gs:8(%ecx)
    xorl %edx,%edx
    movw %gs,%dx
    movl %edx,84(%ebx)
    movl $4,48(%ebx)
    ljmpl *(%ebx)
.code64
probe64_return:
    movq 8(%rbx),%rsp
    movq 16(%rbx),%rax
    jmp *%rax
.section .note.GNU-stack,"",@progbits
