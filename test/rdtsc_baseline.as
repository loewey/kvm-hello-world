.code64
.org 0x0000

.globl _start
_start:
    movq $0x10000, %rdi    
    movq $1000, %rcx       

.loop:
    rdtsc                   
    shlq $32, %rdx         
    orq %rdx, %rax         
    movq %rax, (%rdi)      
    addq $8, %rdi          
    
    
    rdtsc                  
    shlq $32, %rdx         
    orq %rdx, %rax         
    movq %rax, (%rdi)      
    addq $8, %rdi          
    
    loop .loop              

    hlt                     