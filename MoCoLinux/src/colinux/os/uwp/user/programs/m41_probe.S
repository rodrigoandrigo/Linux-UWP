/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Exact, bounded M41 fixture. Fault entry runs only after a durable checkpoint. */
.text
.code32
.global m41_gs0,m41_fault,m41_return,m41_ud2
m41_gs0:
    movl $6,48(%ebx)
    xorl %eax,%eax
    movw %cs,%ax
    movl %eax,52(%ebx)
    movl %gs:0,%eax
    movl %eax,76(%ebx)
    cmpl 144(%ebx),%eax
    jne 1f
    movl %gs:0x40,%eax
    movl %eax,68(%ebx)
    incl %gs:0x44
    movl %gs:0x44,%eax
    movl %eax,72(%ebx)
    movl $7,48(%ebx)
1:  ljmpl *(%ebx)
m41_fault:
    movl $8,48(%ebx)
m41_ud2:
    ud2
.code64
m41_return:
    cmpq $0,144(%rbx)
    je 2f
    movq 136(%rbx),%rax
    wrgsbase %rax
2:  movq 8(%rbx),%rsp
    movq 16(%rbx),%rax
    jmp *%rax
.section .note.GNU-stack,"",@progbits
