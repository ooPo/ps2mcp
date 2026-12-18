# A handler of the part's for the IOP's loading service, put in front of the service's own
# (docs/games.md). The part that stays puts these instructions in memory of the IOP's as
# soon as an IOP is up, fills the words they begin with, and has the service call them in
# place of its own handler. They do two things, and pass every other call on to the
# handler that was there, as if it had been called.
#
# A load by file name (call 0) of a file whose name has one of the listed names in it
# isn't done. For the first of the list, the game's own driver for the expansion bay,
# ps2mcp's is loaded in its place, from where the part has left its bytes in the IOP's
# memory: the game's other modules find the library they ask for, and the adapter is
# driven by the one driver. This is done here, on the service's own thread, since a call
# of the part's own to the service this early would fall across the game's. For the rest
# of the list, a game's own driver for the adapter's Ethernet, the load is answered as a
# module that started and left, with nothing loaded.
#
# A load from memory (call 6) is answered here when the part has set the word that says
# the service itself hasn't that call: an early game's image, where the module loader can
# do it and the service just doesn't offer it.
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
was:            .word 0     # 0: the handler that was there
load_buffer:    .word 0     # 4: the module loader's LoadModuleBuffer
start_module:   .word 0     # 8: and its StartModule
reached:        .word 0     # 12: how far the last call 6 got: 1 here, 2 loaded, 3 started, 4 answered
last:           .word 0     # 16: and what the last step gave
answers_six:    .word 0     # 20: set when call 6 is to be answered here
refused:        .space 48   # 24: four names of twelve bytes, each ended by a zero; an empty one ends them
refusals:       .word 0     # 72: how many loads have been answered as left
ours_at:        .word 0     # 76: where ps2mcp's driver for the bay is, for the first name: 0 once used or taken back
ours_is:        .word 0     # 80: the module's number it was given, once it's loaded
entry:                      # 84
    move    $t9, $ra
    bal     1f
    nop
1:  addiu   $t8, $ra, lmb_start - 1b
    move    $ra, $t9
    li      $t0, 6
    bne     $a0, $t0, by_name
    nop
    lw      $t0, 20($t8)
    nop
    bnez    $t0, ours
    nop
pass:
    lw      $t0, 0($t8)
    nop
    jr      $t0
    nop

by_name:
    bnez    $a0, pass
    nop
    addiu   $t1, $t8, 24            # A name of the list
    addiu   $t7, $t8, 72            # and the list's end
names:
    lbu     $t0, 0($t1)
    nop
    beqz    $t0, pass
    nop
    addiu   $t2, $a1, 8             # A place in the file's name, which is at 8 of what was sent
places:
    lbu     $t0, 0($t2)
    nop
    beqz    $t0, next_name
    nop
    move    $t3, $t1
    move    $t4, $t2
letters:
    lbu     $t5, 0($t3)
    lbu     $t6, 0($t4)
    beqz    $t5, listed             # The listed name's end: it's in the file's name
    nop
    bne     $t5, $t6, next_place
    nop
    addiu   $t3, $t3, 1
    b       letters
    addiu   $t4, $t4, 1
next_place:
    b       places
    addiu   $t2, $t2, 1
next_name:
    addiu   $t1, $t1, 12
    bne     $t1, $t7, names
    nop
    b       pass
    nop
listed:
    addiu   $t0, $t8, 24
    bne     $t1, $t0, refuse
    nop
    lw      $t0, 76($t8)            # The first name: ours in its place, once
    nop
    beqz    $t0, pass
    nop
    sw      $zero, 76($t8)
    sw      $t0, 0($a1)             # As a load from memory is asked for: where, and no arguments
    sw      $zero, 4($a1)
    li      $t0, 1
    b       ours
    sw      $t0, 80($t8)
refuse:
    lw      $t0, 72($t8)
    nop
    addiu   $t0, $t0, 1
    sw      $t0, 72($t8)
    li      $t0, 0x7F00             # A module's number, of no module
    sw      $t0, 0($a1)
    li      $t0, 1                  # What a module's start gives when it leaves
    sw      $t0, 4($a1)
    jr      $ra
    move    $v0, $a1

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
2:  lw      $t0, 80($s1)
    nop
    addiu   $t0, $t0, -1
    bnez    $t0, 3f             # Ours for the bay, just loaded: its number is kept
    nop
    sw      $s2, 80($s1)
3:  sw      $s2, 0($s0)         # The answer, where what was sent was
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
