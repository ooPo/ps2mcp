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

# The kernel's calls the part makes from its handler: each by its number made negative,
# which is the form a handler makes one in.
    .globl stay_set_dma
stay_set_dma:
    li      $v1, -0x77              # SifSetDma
    syscall
    jr      $ra
    nop
    .globl stay_get_reg
stay_get_reg:
    li      $v1, -0x7A              # SifGetReg
    syscall
    jr      $ra
    nop
