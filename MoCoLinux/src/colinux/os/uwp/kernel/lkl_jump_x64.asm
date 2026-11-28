; SPDX-License-Identifier: GPL-2.0-or-later
; LKL's C scheduler jumps without unwinding foreign kernel frames.
; This boundary must never cross live C++ automatic objects.
.code
PUBLIC MocoLklJumpSet
PUBLIC MocoLklJumpBack
MocoLklJumpSet PROC
    mov [rcx], rbx
    mov [rcx+8], rbp
    mov [rcx+16], rdi
    mov [rcx+24], rsi
    mov [rcx+32], r12
    mov [rcx+40], r13
    mov [rcx+48], r14
    mov [rcx+56], r15
    lea rax, [rsp+8]
    mov [rcx+64], rax
    mov rax, [rsp]
    mov [rcx+72], rax
    movdqu [rcx+80], xmm6
    movdqu [rcx+96], xmm7
    movdqu [rcx+112], xmm8
    movdqu [rcx+128], xmm9
    movdqu [rcx+144], xmm10
    movdqu [rcx+160], xmm11
    movdqu [rcx+176], xmm12
    movdqu [rcx+192], xmm13
    movdqu [rcx+208], xmm14
    movdqu [rcx+224], xmm15
    stmxcsr [rcx+240]
    fnstcw [rcx+244]
    jmp rdx
MocoLklJumpSet ENDP
MocoLklJumpBack PROC
    mov r10, [rcx+64]
    mov r11, [rcx+72]
    mov rbx, [rcx]
    mov rbp, [rcx+8]
    mov rdi, [rcx+16]
    mov rsi, [rcx+24]
    mov r12, [rcx+32]
    mov r13, [rcx+40]
    mov r14, [rcx+48]
    mov r15, [rcx+56]
    movdqu xmm6, [rcx+80]
    movdqu xmm7, [rcx+96]
    movdqu xmm8, [rcx+112]
    movdqu xmm9, [rcx+128]
    movdqu xmm10, [rcx+144]
    movdqu xmm11, [rcx+160]
    movdqu xmm12, [rcx+176]
    movdqu xmm13, [rcx+192]
    movdqu xmm14, [rcx+208]
    movdqu xmm15, [rcx+224]
    ldmxcsr [rcx+240]
    fldcw [rcx+244]
    mov eax, edx
    cld
    mov rsp, r10
    jmp r11
MocoLklJumpBack ENDP
END

