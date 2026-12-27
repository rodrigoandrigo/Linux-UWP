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
    cmp qword ptr [rdx],0
    je native_save_stack
    cmp [rdx], rsp
    je native_save_stack
    mov qword ptr [rdx+58h], 1
    jmp MocoNativeLeave
native_save_stack:
    mov [rdx], rsp
    cmp qword ptr [rdx+28h], 0
    jne native_resume
    mov rax, gs:[08h]
    mov [rdx+68h], rax
    mov rax, gs:[10h]
    mov [rdx+70h], rax
    mov rax, [rdx+78h]
    mov gs:[08h], rax
    mov rax, [rdx+80h]
    mov gs:[10h], rax
    mov rsp, [rdx+78h]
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
    mov rax, gs:[08h]
    mov [rdx+68h], rax
    mov rax, gs:[10h]
    mov [rdx+70h], rax
    mov r8, [rdx+28h]
    mov r9, [rdx+38h]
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
    mov rax, [rdx+78h]
    mov gs:[08h], rax
    mov rax, [rdx+80h]
    mov gs:[10h], rax
    xor edx, edx
    call RtlRestoreContext
    ; A rejected CONTEXT returns an NTSTATUS. Keep the host recoverable.
    mov [r12+58h], rax
    mov rsp, [r12]
    mov rdx, r12
    jmp MocoNativeLeave
MocoNativeEnter ENDP

; Exception continuation sets RSP to savedStack, RAX to guest exit code.
MocoNativeLeave PROC
    mov rcx, [rdx+68h]
    mov gs:[08h], rcx
    mov rcx, [rdx+70h]
    mov gs:[10h], rcx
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
; Runtime callers require the guarded effective FS probe to pass.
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
PUBLIC MocoNativeProbeFs
MocoNativeProbeFs PROC
    cmp edx, 1
    je probe_fault
    rdfsbase r10
    mov [rcx], r10
    mov qword ptr [rcx+40], 1
    lea r11, [rcx+32]
    wrfsbase r11
    mov qword ptr [rcx+40], 2
    cmp edx, 2
    je probe_fault
    rdfsbase rax
    mov [rcx+8], rax
    mov rax, fs:[0]
    mov [rcx+16], rax
    wrfsbase r10
    rdfsbase rax
    mov [rcx+24], rax
    mov qword ptr [rcx+40], 3
    ret
probe_fault:
    ud2
    ret
MocoNativeProbeFs ENDP
PUBLIC MocoNativeProbeFsEnd
MocoNativeProbeFsEnd LABEL BYTE
; Scalar reference used only by component tests (no segment accesses).
PUBLIC MocoSoftwareFsReference
MocoSoftwareFsReference PROC
    mov rax,rcx
    cmp r9d,0
    je fs_reference_0
    cmp r9d,1
    je fs_reference_1
    cmp r9d,2
    je fs_reference_2
    cmp r9d,3
    je fs_reference_3
    cmp r9d,4
    je fs_reference_4
    cmp r9d,5
    je fs_reference_5
    cmp r9d,6
    je fs_reference_6
    cmp r9d,7
    je fs_reference_7
    ret
fs_reference_0:
    sub al,dl
    mov [r8],rax
    pushfq
    pop rax
    ret
fs_reference_1:
    add al,dl
    mov [r8],rax
    pushfq
    pop rax
    ret
fs_reference_2:
    sub ax,dx
    mov [r8],rax
    pushfq
    pop rax
    ret
fs_reference_3:
    add ax,dx
    mov [r8],rax
    pushfq
    pop rax
    ret
fs_reference_4:
    sub eax,edx
    mov [r8],rax
    pushfq
    pop rax
    ret
fs_reference_5:
    add eax,edx
    mov [r8],rax
    pushfq
    pop rax
    ret
fs_reference_6:
    sub rax,rdx
    mov [r8],rax
    pushfq
    pop rax
    ret
fs_reference_7:
    add rax,rdx
    mov [r8],rax
    pushfq
    pop rax
    ret
MocoSoftwareFsReference ENDP

; A Linux alternate stack need not accommodate the Windows/C++ syscall bridge.
; HandlerData holds a router with two {thread-id, worker-context} slots.
PUBLIC MocoNativeDispatchEntry
MocoNativeDispatchEntry PROC
    mov r10,rsp
    mov r11,[r9+38h]
    mov r11,[r11]
    mov rax,gs:[48h]
    cmp [r11],rax
    je dispatch_slot_zero
    cmp [r11+10h],rax
    jne dispatch_unbound
    add r11,10h
dispatch_slot_zero:
    mov r11,[r11+8]
    test r11,r11
    jz dispatch_unbound
    mov rax,[r11+0a0h]
    mov r11,[r11+98h]
    test r11,r11
    jz dispatch_direct
    mov rsp,r11
    sub rsp,40h
    mov [rsp+20h],r10
    mov r10,gs:[08h]
    mov [rsp+28h],r10
    mov r10,gs:[10h]
    mov [rsp+30h],r10
    mov gs:[08h],r11
    sub r11,40000h
    mov gs:[10h],r11
    call rax
    mov r11,rax
    mov r10,[rsp+28h]
    mov gs:[08h],r10
    mov r10,[rsp+30h]
    mov gs:[10h],r10
    mov rax,r11
    mov rsp,[rsp+20h]
    ret
dispatch_unbound:
    mov eax,1
    ret
dispatch_direct:
    jmp rax
MocoNativeDispatchEntry ENDP

END
