; SPDX-License-Identifier: GPL-2.0-or-later
.code
EXTERN Moco32ProbeException:PROC
PUBLIC Moco32Selector
; Accessible descriptor rights and effective limit, zero on failed LAR/LSL.
Moco32Selector PROC
    xor eax,eax
    lar r8d,ecx
    jnz selector_done
    lsl edx,ecx
    jnz selector_done
    mov eax,r8d
    shl rdx,32
    or rax,rdx
selector_done:
    ret
Moco32Selector ENDP
PUBLIC Moco32Segments
Moco32Segments PROC
    xor eax,eax
    mov ax,gs
    shl rax,16
    mov ax,fs
    shl rax,16
    mov ax,ss
    shl rax,16
    mov ax,cs
    ret
Moco32Segments ENDP
PUBLIC Moco32Enter
PUBLIC Moco32EnterEnd
PUBLIC Moco32GsSameBase
PUBLIC Moco32GsSameBaseEnd
Moco32GsSameBase PROC
    rdgsbase rax
    mov [rcx],rax
    wrgsbase rax
    ret
Moco32GsSameBase ENDP
Moco32GsSameBaseEnd LABEL BYTE
Moco32Enter PROC FRAME:Moco32ProbeException
    push rbx
    .pushreg rbx
    .endprolog
    mov rbx,rcx
    mov [rbx+8],rsp
    lea rax,host_return
    mov [rbx+16],rax
    mov ax,cs
    mov [rbx+4],ax
    mov ax,ss
    mov [rbx+6],ax
    pushfq
    pop rax
    mov [rbx+88],rax
    mov rax,gs:[08h]
    mov [rbx+24],rax
    mov rax,gs:[10h]
    mov [rbx+32],rax
    mov rax,[rbx+40]
    mov gs:[08h],rax
    mov rax,[rbx+128]
    mov gs:[10h],rax
    ; M41 only: caller must establish RDGSBASE/WRGSBASE availability first.
    ; The M41 low-address x64 return bridge restores GS before host code.
    cmp qword ptr [rbx+144],0
    je unchanged_gs
    rdgsbase rax
    mov [rbx+136],rax
    mov rax,[rbx+144]
    wrgsbase rax
unchanged_gs:
    mov rsp,[rbx+40]
    movzx eax,word ptr [rbx+80]
    push rax
    push rdx
    db 048h,0cbh ; RETFQ, same CPL, verified compatibility descriptor.
host_return:
    mov rax,[rbx+24]
    mov gs:[08h],rax
    mov rax,[rbx+32]
    mov gs:[10h],rax
    push qword ptr [rbx+88]
    popfq
    pop rbx
    ret
Moco32Enter ENDP
Moco32EnterEnd LABEL BYTE
END
