# A loading service's handler for an IOP whose own hasn't the call that loads a module from
# memory (docs/games.md): an early game's image, where the module loader itself can do it
# and the service just doesn't offer it. The part that stays puts these instructions in
# memory of the IOP's, fills the three words they begin with, and has the service call them
# in place of its own handler. Call 6 is answered here, as a later service answers it; any
# other goes on to the handler that was there, as if it had been called.
#
# The IOP's processor has a value loaded from memory only an instruction later than the
# load, so no load here is followed by a use of what it loaded.
#
# They run wherever they're put. Called as a service's handler is: the call's number, what
# was sent, its size; what's given back is where the answer is.

    .set noreorder
    .set noat
    .text
    .globl lmb_start
lmb_start:
was:            .word 0     # The handler that was there
load_buffer:    .word 0     # The module loader's LoadModuleBuffer
start_module:   .word 0     # and its StartModule
reached:        .word 0     # How far the last call 6 got: 1 here, 2 loaded, 3 started, 4 answered
last:           .word 0     # and what the last step gave
entry:
    move    $t9, $ra
    bal     1f
    nop
1:  addiu   $t8, $ra, lmb_start - 1b
    move    $ra, $t9
    li      $t0, 6
    beq     $a0, $t0, ours
    nop
    lw      $t0, 0($t8)
    nop
    jr      $t0
    nop
ours:                           # What was sent: where the module is, its arguments' size, 252 bytes unused, the arguments
    addiu   $sp, $sp, -48
    sw      $ra, 44($sp)
    sw      $s0, 40($sp)
    sw      $s1, 36($sp)
    sw      $s2, 32($sp)
    move    $s0, $a1
    move    $s1, $t8
    li      $t0, 1
    sw      $t0, 12($s1)
    sw      $zero, 24($sp)      # What the module's start gives back
    lw      $t0, 4($s1)
    nop
    jalr    $t0
    lw      $a0, 0($s0)
    sw      $v0, 16($s1)
    li      $t0, 2
    sw      $t0, 12($s1)
    bltz    $v0, 2f
    move    $s2, $v0            # The module's number, or what went wrong
    move    $a0, $v0
    addiu   $a1, $s0, 8         # A name: none
    lw      $a2, 4($s0)
    addiu   $a3, $s0, 260
    addiu   $t0, $sp, 24
    sw      $t0, 16($sp)
    lw      $t0, 8($s1)
    nop
    jalr    $t0
    nop
    sw      $v0, 16($s1)
    li      $t0, 3
    sw      $t0, 12($s1)
    bgez    $v0, 2f
    nop
    move    $s2, $v0
2:  sw      $s2, 0($s0)         # The answer, where what was sent was
    lw      $t0, 24($sp)
    nop
    sw      $t0, 4($s0)
    li      $t0, 4
    sw      $t0, 12($s1)
    move    $v0, $s0
    lw      $ra, 44($sp)
    lw      $s0, 40($sp)
    lw      $s1, 36($sp)
    lw      $s2, 32($sp)
    jr      $ra
    addiu   $sp, $sp, 48
