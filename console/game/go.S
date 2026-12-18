# The starter's last step, from a place under where programs are loaded: the starter itself
# is high in memory, where a large game's program reaches, so what would clear the starter
# away is left to these few instructions. They clear the pieces of memory the starter
# listed, and start the game by ExecPS2. The list is at 0xFC000: the address ExecPS2 is to
# start at, the arguments' address, a count, and then an address and a size for each piece.

    .set noreorder
    .section .text.start, "ax"
    .globl go
go:
    # No interrupts from here on: the starter's library has handlers, in memory that's
    # about to be cleared, and ExecPS2 takes them away and turns interrupts on again
0:  di
    sync.p
    mfc0    $t0, $12
    li      $t1, 0x10000
    and     $t0, $t0, $t1
    bnez    $t0, 0b
    nop
    lui     $sp, 0x0010             # A stack of its own, under where programs load
    lui     $s0, 0x000F
    ori     $s0, $s0, 0xC000        # The list
    lw      $s1, 8($s0)             # How many pieces
    addiu   $s2, $s0, 12
1:  beqz    $s1, 4f
    nop
    lw      $t0, 0($s2)             # A piece's address, and its size
    lw      $t1, 4($s2)
2:  beqz    $t1, 3f
    nop
    sb      $zero, 0($t0)
    addiu   $t0, $t0, 1
    b       2b
    addiu   $t1, $t1, -1
3:  addiu   $s2, $s2, 8
    b       1b
    addiu   $s1, $s1, -1
4:  li      $a0, 0
    li      $v1, 0x64               # FlushCache, the data's and then the instructions'
    syscall
    li      $a0, 2
    li      $v1, 0x64
    syscall
    lw      $a0, 0($s0)
    li      $a1, 0
    li      $a2, 1
    lw      $a3, 4($s0)
    li      $v1, 7                  # ExecPS2
    syscall
5:  b       5b
    nop
