@ The program's data is linked above the PS2's addresses (port/3ds_hi.ld) but
@ loaded right after the code.  Move it up before anything reads it.
    .arm
    .section .text.hi_copy,"ax",%progbits
    .global hi_copy
hi_copy:
    ldr r0, =__hi_load_start
    ldr r1, =__hi_start
    ldr r2, =__hi_end
1:  cmp r1, r2
    ldrlo r3, [r0], #4
    strlo r3, [r1], #4
    blo 1b
    bx lr
    .ltorg
