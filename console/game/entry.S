# The way into a game for the part that stays (docs/games.md): ExecPS2 is given this in
# place of the game's start. It adds the part's handler for the vertical blank, by the
# kernel's own calls, and goes on to the game's start with the registers ExecPS2 gave.
# The starter writes the game's start into the word at 8.
#
# A game that starts another program by ExecPS2 keeps its memory and loses its handlers,
# the part's with them. So the starter, as it starts a game and at no other time, gives
# the kernel stay_exec in place of its own ExecPS2 (SetSyscall), and writes the kernel's
# own, which it finds in the kernel's memory, into the word at 12. stay_exec is called as
# the kernel's is, in kernel mode: it keeps the start the game asked for, and has the
# kernel's own start the program at the way in here instead, which adds the handler again
# and goes on to that start. The word at 16 is where stay_exec is, for the starter.
#
# LoadExecPS2 clears programs' memory, these instructions with it, and the kernel would
# then be left calling nothing for ExecPS2. So it's given stay_load in place of its own
# LoadExecPS2 too. That keeps the file's name and arguments and has the kernel's own
# ExecPS2, which clears nothing, start the part's own loading of the file (load.c),
# through the way in. Should that loading fail it sets the word at 36 and asks again:
# stay_load then gives the kernel back its own two calls and goes on to its LoadExecPS2,
# so the game starts its program as if nothing had been here, and the part is gone. The
# words from 20: the kernel's own LoadExecPS2, where stay_load is, and where in the
# kernel's memory its words for the two calls are.

    .set noreorder
    .section .text.start, "ax"
    .globl stay_entry
stay_entry:
    b       1f
    nop
game_start:
    .word   0
kernels_exec:
    .word   0
    .word   stay_exec
kernels_load:
    .word   0
    .word   stay_load
    .word   0                       # 28: where the kernel's word for ExecPS2 is
    .word   0                       # 32: and for LoadExecPS2
    .word   0                       # 36: set once the part's own loading has failed
    .word   stay_halt               # 40: where the processor's breakpoint is to come, for the starter
1:  addiu   $sp, $sp, -64
    sd      $a0, 0($sp)
    sd      $a1, 8($sp)
    sd      $a2, 16($sp)
    sd      $a3, 24($sp)
    sd      $ra, 32($sp)
    li      $a0, 2                  # The vertical blank's start
    la      $a1, stay_tick
    li      $a2, 0
    li      $v1, 0x10               # AddIntcHandler
    syscall
    li      $a0, 2
    li      $v1, 0x14               # EnableIntc
    syscall
    jal     stay_hooks              # The exceptions a program dies of, asked of the kernel
    nop
    ld      $a0, 0($sp)
    ld      $a1, 8($sp)
    ld      $a2, 16($sp)
    ld      $a3, 24($sp)
    ld      $ra, 32($sp)
    la      $t0, stay_starts        # A program more started through here, for the handler to see
    lw      $t1, 0($t0)
    addiu   $t1, $t1, 1
    sw      $t1, 0($t0)
    la      $t0, game_start
    lw      $t9, 0($t0)
    jr      $t9
    addiu   $sp, $sp, 64

    .globl stay_exec
stay_exec:
    la      $t0, stay_entry
    beq     $a0, $t0, 1f            # The starter's own start of the game is through the way in already
    nop
    sw      $a0, 8($t0)
    move    $a0, $t0
1:  lw      $t1, 12($t0)
    jr      $t1
    nop

    .globl stay_load
stay_load:
    la      $t0, stay_entry
    lw      $t1, 36($t0)
    bnez    $t1, 2f
    nop
    addiu   $sp, $sp, -32
    sd      $ra, 0($sp)
    jal     stay_keep               # The name and the arguments, kept for stay_stage
    nop
    ld      $ra, 0($sp)
    addiu   $sp, $sp, 32
    la      $t0, stay_entry
    la      $t1, stay_stage
    sw      $t1, 8($t0)
    move    $a0, $t0
    li      $a1, 0
    li      $a2, 0
    li      $a3, 0
    lw      $t1, 12($t0)
    jr      $t1
    nop
2:  lw      $t1, 12($t0)
    lw      $t2, 28($t0)
    sw      $t1, 0($t2)
    lw      $t1, 20($t0)
    lw      $t2, 32($t0)
    sw      $t1, 0($t2)
    jr      $t1
    nop

# The part's own loading of a program, as the only program there is: a stack of its own
    .globl stay_stage
stay_stage:
    la      $sp, stay_stage_stack
    addiu   $sp, $sp, 0x1000
    jal     stay_stage_main
    nop
1:  b       1b
    nop
    .comm   stay_stage_stack, 0x1000, 16

# Holding the game (stay.c, "Holding the game"). stay_halt is where the processor's
# breakpoint exception comes, by the jump the starter puts at the kernel's vector for it,
# 0x80000100. It's an exception of the second level, with ErrorEPC where it was and ERL
# set, under which the low half of the address space is memory as it is with no cache
# between; so it's made one of the first level first, EXL in ERL's place and EPC what
# ErrorEPC was. k0 is free: the breakpoint is for user mode alone. Every register is kept
# in stay_now, and stay_on_halt says where to go: nowhere, and everything is put back as
# stay_on_halt left it and gone on with, or to stay_landing, out of the exception, in the
# game's own thread, with the registers kept apart in stay_frame.
#
# A frame: the 32 general registers, 16 bytes each, then Status, Cause, EPC and a word
# of nothing, 4 bytes each, and HI and LO, 8 each: the protocol's frame.
    .set push
    .set noat
    .globl stay_halt
stay_halt:
    mfc0    $k0, $12
    ori     $k0, $k0, 6
    xori    $k0, $k0, 4
    mtc0    $k0, $12
    sync.p
    mfc0    $k0, $30
    mtc0    $k0, $14
    sync.p
    lui     $k0, %hi(stay_now)
    addiu   $k0, $k0, %lo(stay_now)
    sq      $0, 0x000($k0)
    sq      $1, 0x010($k0)
    sq      $2, 0x020($k0)
    sq      $3, 0x030($k0)
    sq      $4, 0x040($k0)
    sq      $5, 0x050($k0)
    sq      $6, 0x060($k0)
    sq      $7, 0x070($k0)
    sq      $8, 0x080($k0)
    sq      $9, 0x090($k0)
    sq      $10, 0x0a0($k0)
    sq      $11, 0x0b0($k0)
    sq      $12, 0x0c0($k0)
    sq      $13, 0x0d0($k0)
    sq      $14, 0x0e0($k0)
    sq      $15, 0x0f0($k0)
    sq      $16, 0x100($k0)
    sq      $17, 0x110($k0)
    sq      $18, 0x120($k0)
    sq      $19, 0x130($k0)
    sq      $20, 0x140($k0)
    sq      $21, 0x150($k0)
    sq      $22, 0x160($k0)
    sq      $23, 0x170($k0)
    sq      $24, 0x180($k0)
    sq      $25, 0x190($k0)
    sq      $26, 0x1a0($k0)
    sq      $27, 0x1b0($k0)
    sq      $28, 0x1c0($k0)
    sq      $29, 0x1d0($k0)
    sq      $30, 0x1e0($k0)
    sq      $31, 0x1f0($k0)
    sw      $zero, 0x20c($k0)
    mfc0    $t0, $12
    sw      $t0, 0x200($k0)
    mfc0    $t0, $13
    sw      $t0, 0x204($k0)
    mfc0    $t0, $14
    sw      $t0, 0x208($k0)
    mfhi    $t0
    sd      $t0, 0x210($k0)
    mflo    $t0
    sd      $t0, 0x218($k0)
    lui     $sp, %hi(stay_halt_stack + 0x800)
    addiu   $sp, $sp, %lo(stay_halt_stack + 0x800)
    jal     stay_on_halt
    move    $a0, $k0
    beqz    $v0, stay_resume
    nop
    mtc0    $v0, $14
    sync.p
    mfc0    $t0, $12                # The landing begins with interrupts off, by EIE
    lui     $t1, 0xFFFE
    ori     $t1, $t1, 0xFFFF
    and     $t0, $t0, $t1
    mtc0    $t0, $12
    sync.p
    lui     $sp, %hi(stay_landing_stack + 0x800)
    addiu   $sp, $sp, %lo(stay_landing_stack + 0x800)
    eret
    nop

# stay_crash: where the kernel sends an exception a program dies of, once it's been asked
# to (stay_hooks). It's entered in kernel mode with the exception level set and every
# register the program's but k0, which the kernel's own vector used to get here.
    .globl stay_crash
stay_crash:
    lui     $k0, %hi(stay_now)
    addiu   $k0, $k0, %lo(stay_now)
    sq      $0, 0x000($k0)
    sq      $1, 0x010($k0)
    sq      $2, 0x020($k0)
    sq      $3, 0x030($k0)
    sq      $4, 0x040($k0)
    sq      $5, 0x050($k0)
    sq      $6, 0x060($k0)
    sq      $7, 0x070($k0)
    sq      $8, 0x080($k0)
    sq      $9, 0x090($k0)
    sq      $10, 0x0a0($k0)
    sq      $11, 0x0b0($k0)
    sq      $12, 0x0c0($k0)
    sq      $13, 0x0d0($k0)
    sq      $14, 0x0e0($k0)
    sq      $15, 0x0f0($k0)
    sq      $16, 0x100($k0)
    sq      $17, 0x110($k0)
    sq      $18, 0x120($k0)
    sq      $19, 0x130($k0)
    sq      $20, 0x140($k0)
    sq      $21, 0x150($k0)
    sq      $22, 0x160($k0)
    sq      $23, 0x170($k0)
    sq      $24, 0x180($k0)
    sq      $25, 0x190($k0)
    sq      $26, 0x1a0($k0)
    sq      $27, 0x1b0($k0)
    sq      $28, 0x1c0($k0)
    sq      $29, 0x1d0($k0)
    sq      $30, 0x1e0($k0)
    sq      $31, 0x1f0($k0)
    mfc0    $t0, $8
    sw      $t0, 0x20c($k0)
    mfc0    $t0, $12
    sw      $t0, 0x200($k0)
    mfc0    $t0, $13
    sw      $t0, 0x204($k0)
    mfc0    $t0, $14
    sw      $t0, 0x208($k0)
    mfhi    $t0
    sd      $t0, 0x210($k0)
    mflo    $t0
    sd      $t0, 0x218($k0)
    lui     $sp, %hi(stay_halt_stack + 0x800)
    addiu   $sp, $sp, %lo(stay_halt_stack + 0x800)
    jal     stay_on_crash
    move    $a0, $k0
    mtc0    $v0, $14
    sync.p
    mfc0    $t0, $12                # The landing begins with interrupts off, by EIE
    lui     $t1, 0xFFFE
    ori     $t1, $t1, 0xFFFF
    and     $t0, $t0, $t1
    mtc0    $t0, $12
    sync.p
    lui     $sp, %hi(stay_landing_stack + 0x800)
    addiu   $sp, $sp, %lo(stay_landing_stack + 0x800)
    eret
    nop

# Everything as a frame has it, its Status and EPC too, and on from there: stay_now for
# what wasn't held, and stay_frame, by stay_resume_from with k0 given, for what was.
# Entered in kernel mode with interrupts off; the frame's Status has the exception level
# set, which makes this the inside of an exception to return from.
stay_resume:
    lui     $k0, %hi(stay_now)
    addiu   $k0, $k0, %lo(stay_now)
stay_resume_from:
    lw      $t0, 0x200($k0)
    mtc0    $t0, $12
    sync.p
    ld      $t0, 0x210($k0)
    mthi    $t0
    ld      $t0, 0x218($k0)
    mtlo    $t0
    lw      $t0, 0x208($k0)
    mtc0    $t0, $14
    sync.p
    lq      $1, 0x010($k0)
    lq      $2, 0x020($k0)
    lq      $3, 0x030($k0)
    lq      $4, 0x040($k0)
    lq      $5, 0x050($k0)
    lq      $6, 0x060($k0)
    lq      $7, 0x070($k0)
    lq      $8, 0x080($k0)
    lq      $9, 0x090($k0)
    lq      $10, 0x0a0($k0)
    lq      $11, 0x0b0($k0)
    lq      $12, 0x0c0($k0)
    lq      $13, 0x0d0($k0)
    lq      $14, 0x0e0($k0)
    lq      $15, 0x0f0($k0)
    lq      $16, 0x100($k0)
    lq      $17, 0x110($k0)
    lq      $18, 0x120($k0)
    lq      $19, 0x130($k0)
    lq      $20, 0x140($k0)
    lq      $21, 0x150($k0)
    lq      $22, 0x160($k0)
    lq      $23, 0x170($k0)
    lq      $24, 0x180($k0)
    lq      $25, 0x190($k0)
    lq      $28, 0x1c0($k0)
    lq      $29, 0x1d0($k0)
    lq      $30, 0x1e0($k0)
    lq      $31, 0x1f0($k0)
    sync.p
    eret
    nop
    .set pop

# Where a game's thread that's held waits: its priority is raised over every other
# thread's, so that none of the game's runs, and it turns in stay_held until it's sent on,
# with interrupts on, so that the part's handler goes on being called and answers the host
# as it does while the game runs. Then its priority is put back, and everything else from
# the frame. The kernel's calls are made by number: GetThreadId, ReferThreadStatus (the
# priority is the seventh word of what it fills) and ChangeThreadPriority.
#
# No other thread is to run from the exception until the game is sent on, since there's
# one frame and one stack here, and a second thread that came to a breakpoint meanwhile
# would have nowhere to wait. So interrupts are off until the priority is raised, and off
# again before it's put back; and it's put back in the form a handler uses, which changes
# nothing until the next interrupt ends. (The form a thread uses gives the processor to a
# thread above at once: in Final Fantasy X one ran on, to the host's breakpoint, while
# this one was still leaving.)
    .globl stay_landing
stay_landing:
    jal     stay_landed
    nop
    li      $v1, 0x2F
    syscall
    move    $s0, $v0
    move    $a0, $s0
    la      $a1, stay_thread
    li      $v1, 0x30
    syscall
    la      $t0, stay_thread
    lw      $s1, 24($t0)
    move    $a0, $s0
    li      $a1, 0
    li      $v1, 0x29
    syscall
    mfc0    $t0, $12                # Interrupts on, by both of Status's bits for them: a
    lui     $t1, 1                  # thread may have been held with either off, and the
    ori     $t1, $t1, 1             # part's handler is what answers the host
    or      $t0, $t0, $t1
    mtc0    $t0, $12
    sync.p
    jal     stay_held
    nop
    jal     stay_leaving
    nop
1:  di                              # Off again, and seen to be
    sync.p
    mfc0    $t0, $12
    lui     $t1, 1
    and     $t0, $t0, $t1
    bnez    $t0, 1b
    nop
    move    $a0, $s0
    move    $a1, $s1
    li      $v1, -0x2A              # iChangeThreadPriority
    syscall
    mfc0    $t0, $12                # Kernel mode, with interrupts off, in the one write
    li      $t1, -0x1A
    and     $t0, $t0, $t1
    mtc0    $t0, $12
    sync.p
    la      $t0, stay_is_held
    sw      $zero, 0($t0)
    .set push
    .set noat
    lui     $k0, %hi(stay_frame)
    b       stay_resume_from
    addiu   $k0, $k0, %lo(stay_frame)
    .set pop
    .comm   stay_now, 0x220, 16
    .comm   stay_frame, 0x220, 16
    .comm   stay_thread, 0x40, 16
    .comm   stay_halt_stack, 0x800, 16
    .comm   stay_landing_stack, 0x800, 16

# The kernel's calls the part makes from its handler: each by its number made negative,
# which is the form a handler makes one in.
    .globl stay_set_dma
stay_set_dma:
    li      $v1, -0x77              # SifSetDma
    syscall
    jr      $ra
    nop
    .globl stay_flush_handler
stay_flush_handler:
    li      $v1, -0x68              # iFlushCache
    syscall
    jr      $ra
    nop
# And those a thread makes: FlushCache, SetVCommonHandler, SetVTLBRefillHandler
    .globl stay_flush
stay_flush:
    li      $v1, 0x64
    syscall
    jr      $ra
    nop
    .globl stay_common
stay_common:
    li      $v1, 0x0E
    syscall
    jr      $ra
    nop
    .globl stay_refill
stay_refill:
    li      $v1, 0x0D
    syscall
    jr      $ra
    nop
    .globl stay_get_reg
stay_get_reg:
    li      $v1, -0x7A              # SifGetReg
    syscall
    jr      $ra
    nop
