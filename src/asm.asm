bits 64
section .text

global asm_hlt
asm_hlt:
    hlt
    ret

global asm_outb
asm_outb:
    mov eax, edi
    mov edx, esi
    out dx, al
    ret

global asm_inb
asm_inb:
    mov edx, edi
    xor eax, eax
    in al, dx
    ret

global asm_outw
asm_outw:
    mov eax, edi
    mov edx, esi
    out dx, ax
    ret

global asm_inw
asm_inw:
    mov edx, edi
    xor eax, eax
    in ax, dx
    ret

global asm_outl
asm_outl:
    mov eax, edi
    mov edx, esi
    out dx, eax
    ret

global asm_inl
asm_inl:
    mov edx, edi
    in eax, dx
    ret

global asm_sti
asm_sti:
    sti
    ret

global asm_cli
asm_cli:
    cli
    ret

global asm_read_cr2
asm_read_cr2:
    mov rax, cr2
    ret

global asm_write_cr3
asm_write_cr3:
    mov cr3, rdi
    ret

global asm_read_rflags
asm_read_rflags:
    pushfq
    pop rax
    ret

global asm_write_rflags
asm_write_rflags:
    push rdi
    popfq
    ret

global asm_pause
asm_pause:
    pause
    ret
