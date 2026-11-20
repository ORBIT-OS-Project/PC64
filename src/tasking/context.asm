bits 64
section .text
extern hal_context_entry
global hal_context_bootstrap
hal_context_bootstrap:
    mov rdi, r12
    sub rsp, 8
    call hal_context_entry
.halt:
    cli
    hlt
    jmp .halt
section .note.GNU-stack noalloc noexec nowrite progbits
