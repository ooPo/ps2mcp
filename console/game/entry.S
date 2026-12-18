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
