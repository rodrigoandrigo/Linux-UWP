; SPDX-License-Identifier: GPL-2.0-or-later
; Win64 caller -> Linux x86-64 _start. See NativeState layout in native_elf.cpp.
.code
EXTERN RtlRestoreContext:PROC
PUBLIC MocoNativeEnter
PUBLIC MocoNativeLeave
MocoNativeEnter PROC FRAME
    push rbx
    .pushreg rbx
    push rbp
    .pushreg rbp
    push rdi
    .pushreg rdi
    push rsi
    .pushreg rsi
    push r12
    .pushreg r12
    push r13
    .pushreg r13
    push r14
    .pushreg r14
    push r15
    .pushreg r15
    sub rsp, 0a8h
    .allocstack 0a8h
    movaps [rsp], xmm6
    .savexmm128 xmm6, 0
    movaps [rsp+10h], xmm7
    .savexmm128 xmm7, 10h
    movaps [rsp+20h], xmm8
    .savexmm128 xmm8, 20h
    movaps [rsp+30h], xmm9
    .savexmm128 xmm9, 30h
    movaps [rsp+40h], xmm10
    .savexmm128 xmm10, 40h
    movaps [rsp+50h], xmm11
    .savexmm128 xmm11, 50h
    movaps [rsp+60h], xmm12
    .savexmm128 xmm12, 60h
    movaps [rsp+70h], xmm13
    .savexmm128 xmm13, 70h
    movaps [rsp+80h], xmm14
    .savexmm128 xmm14, 80h
    movaps [rsp+90h], xmm15
    .savexmm128 xmm15, 90h
    stmxcsr [rsp+0a0h]
    fnstcw [rsp+0a4h]
    .endprolog
    ; RCX=entry, RDX=NativeState; initial word pointer/count are at 18h/20h.
    cmp qword ptr [rdx+28h], 0
    je native_save_stack
    cmp [rdx], rsp
    je native_save_stack
    mov qword ptr [rdx+58h], 1
    jmp MocoNativeLeave
native_save_stack:
    mov [rdx], rsp
    cmp qword ptr [rdx+28h], 0
    jne native_resume
    mov r10, rsp
    ; Commit ordinary Windows stack pages; keep guest RSP inside TEB bounds.
    mov r9, [rdx+60h]
    shr r9, 12
native_initial_probe:
        sub rsp, 1000h
        mov byte ptr [rsp], 0
    dec r9
    jne native_initial_probe
    lea rsp, [r10-80h]
    mov r11, rcx
    mov rcx, [rdx+20h]
    lea rax, [rcx*8+0fh]
    and rax, -10h
    sub rsp, rax
    mov [rdx+10h], rsp
    mov rsi, [rdx+18h]
    mov rdi, rsp
    cld
    rep movsq
    mov rax, r11
    xor edx, edx
    cld
    jmp rax
native_resume:
    ; Commit scratch stack below the guest before restoring its saved bytes.
    ; The current host frames must not overlap the guest being reinstated.
    mov r10, rsp
    mov r9, [rdx+60h]
    add r9, 10000h
    shr r9, 12
native_resume_probe:
        sub rsp, 1000h
        mov byte ptr [rsp], 0
    dec r9
    jne native_resume_probe
    mov rsp, r10
    mov r8, [rdx+28h]
    mov rsi, [rdx+30h]
    mov rdi, [rdx+38h]
    mov r9, rdi
    mov rcx, [rdx+40h]
    cld
    rep movsb
    cmp qword ptr [rdx+50h], 0
    je native_resume_context
    mov rax, [rdx+48h]
    wrfsbase rax
native_resume_context:
    ; RtlRestoreContext must execute BELOW the reinstated guest stack. Calling
    ; it on the root stack would overwrite the guest's live return addresses.
    lea rsp, [r9-200h]
    and rsp, -10h
    sub rsp, 20h
    mov rcx, r8
    mov r12, rdx
    xor edx, edx
    call RtlRestoreContext
    ; A rejected CONTEXT returns an NTSTATUS. Keep the host recoverable.
    mov [r12+58h], rax
    mov rsp, [r12]
    jmp MocoNativeLeave
MocoNativeEnter ENDP

; Exception continuation sets RSP to savedStack, RAX to guest exit code.
MocoNativeLeave PROC
    cld
    ldmxcsr [rsp+0a0h]
    fldcw [rsp+0a4h]
    movaps xmm6, [rsp]
    movaps xmm7, [rsp+10h]
    movaps xmm8, [rsp+20h]
    movaps xmm9, [rsp+30h]
    movaps xmm10, [rsp+40h]
    movaps xmm11, [rsp+50h]
    movaps xmm12, [rsp+60h]
    movaps xmm13, [rsp+70h]
    movaps xmm14, [rsp+80h]
    movaps xmm15, [rsp+90h]
    add rsp, 0a8h
    pop r15
    pop r14
    pop r13
    pop r12
    pop rsi
    pop rdi
    pop rbp
    pop rbx
    ret
MocoNativeLeave ENDP
; Called only after PF_RDWRFSGSBASE_AVAILABLE was confirmed by Windows.
PUBLIC MocoNativeReadFsBase
MocoNativeReadFsBase PROC
    rdfsbase rax
    ret
MocoNativeReadFsBase ENDP
PUBLIC MocoNativeWriteFsBase
MocoNativeWriteFsBase PROC
    wrfsbase rcx
    ret
MocoNativeWriteFsBase ENDP
END
