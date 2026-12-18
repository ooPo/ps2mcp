# The way into a game for the part that stays (docs/games.md): ExecPS2 is given this in
# place of the game's start. It adds the part's handler for the vertical blank, by the
# kernel's own calls, and goes on to the game's start with the registers ExecPS2 gave.
# The loader writes the game's start into the word at 8, and where in the EE's memory the
# module for the IOP is and its size into the two after.

    .set noreorder
    .section .text.start, "ax"
    .globl stay_entry
stay_entry:
    b       1f
    nop
game_start:
    .word   0
    .globl stay_module
stay_module:
    .word   0
    .word   0
    .word   0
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
    la      $t0, game_start
    lw      $t9, 0($t0)
    jr      $t9
    addiu   $sp, $sp, 64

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
