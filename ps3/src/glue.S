// Between the translated code and ours. The game's r0-r14 are r14-r28, its s0-s21 are f0-f21; r29 is the thread's
// Cpu, r30 where the 3DS's memory starts, r31 its stack pointer + r30, r3-r6 the translation's own; r2 and r13 stay the PS3's own. No game code is in this file.
    .machine "cell"
.macro FUNC name
    .section ".opd","aw"
    .align 3
    .globl \name
\name:
    .quad .\name, .TOC.@tocbase, 0
    .text
    .align 4
    .globl .\name
    .type .\name, @function
.\name:
.endm
#define FRAME 144
.macro REGS op, at
    .irp i,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14
    \op 14+\i, 4*\i(\at)
    .endr
.endm
.macro FLOATS op, at
    .irp i,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21
    \op \i, 96+4*\i(\at)
    .endr
.endm
// what the translated code calls for an instruction or a hook: every register goes to the Cpu and comes back
.macro AWAY to
    mflr 0
    std 0, 16(1)
    stdu 1, -FRAME(1)
    mfcr 0
    stw 0, 120(1)
    REGS stw, 29
    FLOATS stfs, 29
    stw 12, 60(29)
    mr 3, 29
    mr 4, 12
    mr 5, 11
    bl .\to
    nop
    REGS lwz, 29
    oris 31, 27, 0x8000
    FLOATS lfs, 29
    lwz 0, 120(1)
    mtcrf 0xff, 0
    ld 0, FRAME+16(1)
    addi 1, 1, FRAME
    mtlr 0
    blr
.endm
    .text
    .align 4
    .globl arm_svc
arm_svc:
    AWAY k_svc
    .align 4
    .globl arm_step
arm_step:
    AWAY k_step
    .align 4
    .globl arm_hook
arm_hook:
    AWAY k_hook
// To an address in r12: the game's memory holds, where a function starts, the address of its translation, and the word
// before a translation is the address it is the translation of. Both have to agree.
.macro FIND no
    addis 9, 12, -0x10
    lis 0, 0x2a
    ori 0, 0, 0x177c                /* the size of the game's code */
    cmplw 0, 9, 0
    bge- 0, \no
    rlwinm 11, 12, 0, 0, 29
    lwzx 9, 11, 30
    lis 10, game_code_start@ha
    addi 10, 10, game_code_start@l
    subf 10, 10, 9
    lis 0, game_code_size@h
    ori 0, 0, game_code_size@l
    cmplw 0, 10, 0
    bge- 0, \no
    andi. 0, 9, 3
    bne- 0, \no
    lwz 10, -4(9)
    cmplw 0, 10, 11
    bne- 0, \no
    mtctr 9
    bctr
.endm
    .align 4
    .globl arm_call_r12
    .globl arm_call_any
arm_call_r12:
arm_call_any:
    FIND 1f
1:  li 11, 0
    AWAY k_lost
// a jump to what is no function's start is a return: the callers' frames are the PS3's own
    .align 4
    .globl arm_jump_r12
    .globl arm_jump_any
arm_jump_r12:
arm_jump_any:
    FIND 1f
1:  blr
    .align 4
    .globl arm_bad_case
arm_bad_case:
    li 11, 1
    AWAY k_lost

// void guest_enter(Cpu*, u32 host)
FUNC guest_enter
    mflr 0
    std 0, 16(1)
    stdu 1, -432(1)
    mfcr 0
    std 0, 424(1)
    .irp i,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    std \i, 112+8*(\i-14)(1)
    stfd \i, 256+8*(\i-14)(1)
    .endr
    mr 29, 3
    mr 12, 4
    li 30, 0
    oris 30, 30, 0x8000
    REGS lwz, 29
    oris 31, 27, 0x8000
    FLOATS lfs, 29
    mtctr 12
    bctrl
    REGS stw, 29
    FLOATS stfs, 29
    .irp i,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    ld \i, 112+8*(\i-14)(1)
    lfd \i, 256+8*(\i-14)(1)
    .endr
    ld 0, 424(1)
    mtcrf 0xff, 0
    addi 1, 1, 432
    ld 0, 16(1)
    mtlr 0
    blr

// Loads and stores at addresses that are not a multiple of their size (r10 the address, r9 what to store; a load comes
// back in r10). Only r7-r10 are used here: the translated code calls this in the middle of anything.
.globl arm_odd_ld4
arm_odd_ld4:
    rlwinm 9,10,3,27,28
    rlwinm 8,10,0,0,29
    lwzx 10,8,30
    addi 8,8,4
    lwzx 8,8,30
    subfic 7,9,32
    srw 10,10,9
    slw 8,8,7
    or 10,10,8
    blr
.globl arm_odd_ld2
arm_odd_ld2:
    xori 8,10,3
    lbzx 9,8,30
    addi 10,10,1
    xori 8,10,3
    lbzx 10,8,30
    slwi 10,10,8
    or 10,10,9
    blr
.globl arm_odd_st4
arm_odd_st4:
    xori 8,10,3
    stbx 9,8,30
    addi 10,10,1
    srwi 9,9,8
    xori 8,10,3
    stbx 9,8,30
    addi 10,10,1
    srwi 9,9,8
.globl arm_odd_st2
arm_odd_st2:
    xori 8,10,3
    stbx 9,8,30
    addi 10,10,1
    srwi 9,9,8
    xori 8,10,3
    stbx 9,8,30
    blr
