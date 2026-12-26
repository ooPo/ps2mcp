# The loader's pieces that can't be C.
#
# crash_vector: where the EE's kernel sends an exception a program dies of, once the loader
# has asked it to (SetVCommonHandler, SetVTLBRefillHandler). It's entered in kernel mode with
# the exception level set and every register the program's but k0, which the kernel's own
# vector used to get here.
#
# It keeps the registers and what the exception was in crash_frame, calls on_crash on a stack
# of its own, and returns from the exception to wherever on_crash says, on the landing's
# stack: never to the program.
#
# crash_frame: the 32 general registers, 16 bytes each, then Status, Cause, EPC and BadVAddr,
# 4 bytes each, and HI and LO, 8 each.

    .set noreorder
    .set noat
    .text
    .align 4
# Every general register into crash_frame, whose address is left in k0.
    .macro save_registers
    lui   $k0, %hi(crash_frame)
    addiu $k0, $k0, %lo(crash_frame)
    sq    $0, 0x000($k0)
    sq    $1, 0x010($k0)
    sq    $2, 0x020($k0)
    sq    $3, 0x030($k0)
    sq    $4, 0x040($k0)
    sq    $5, 0x050($k0)
    sq    $6, 0x060($k0)
    sq    $7, 0x070($k0)
    sq    $8, 0x080($k0)
    sq    $9, 0x090($k0)
    sq    $10, 0x0a0($k0)
    sq    $11, 0x0b0($k0)
    sq    $12, 0x0c0($k0)
    sq    $13, 0x0d0($k0)
    sq    $14, 0x0e0($k0)
    sq    $15, 0x0f0($k0)
    sq    $16, 0x100($k0)
    sq    $17, 0x110($k0)
    sq    $18, 0x120($k0)
    sq    $19, 0x130($k0)
    sq    $20, 0x140($k0)
    sq    $21, 0x150($k0)
    sq    $22, 0x160($k0)
    sq    $23, 0x170($k0)
    sq    $24, 0x180($k0)
    sq    $25, 0x190($k0)
    sq    $26, 0x1a0($k0)
    sq    $27, 0x1b0($k0)
    sq    $28, 0x1c0($k0)
    sq    $29, 0x1d0($k0)
    sq    $30, 0x1e0($k0)
    sq    $31, 0x1f0($k0)
    .endm

    .globl crash_vector
    .ent crash_vector
crash_vector:
    nop
    nop
    save_registers
    mfc0  $t0, $12
    sw    $t0, 0x200($k0)
    mfc0  $t0, $13
    sw    $t0, 0x204($k0)
    mfc0  $t0, $14
    sw    $t0, 0x208($k0)
    mfc0  $t0, $8
    sw    $t0, 0x20c($k0)
    lui   $sp, %hi(crash_stack_top)
    addiu $sp, $sp, %lo(crash_stack_top)
    mfhi  $t0
    sd    $t0, 0x210($k0)
    mflo  $t0
    sd    $t0, 0x218($k0)
    jal   on_crash
    move  $a0, $k0
    beqz  $v0, resume
    nop
    mtc0  $v0, $14
    sync.p
    lui   $sp, %hi(landing_stack_top)
    addiu $sp, $sp, %lo(landing_stack_top)
    sync.p
    eret
    nop

# on_crash returned nothing: it wasn't a crash, and has been dealt with. Everything goes on
# from crash_frame as on_crash left it, its EPC included.
resume:
    lui   $k0, %hi(crash_frame)
    addiu $k0, $k0, %lo(crash_frame)
resume_from:
    ld    $t0, 0x210($k0)
    mthi  $t0
    ld    $t0, 0x218($k0)
    mtlo  $t0
    lw    $t0, 0x208($k0)
    mtc0  $t0, $14
    sync.p
    lq    $1, 0x010($k0)
    lq    $2, 0x020($k0)
    lq    $3, 0x030($k0)
    lq    $4, 0x040($k0)
    lq    $5, 0x050($k0)
    lq    $6, 0x060($k0)
    lq    $7, 0x070($k0)
    lq    $8, 0x080($k0)
    lq    $9, 0x090($k0)
    lq    $10, 0x0a0($k0)
    lq    $11, 0x0b0($k0)
    lq    $12, 0x0c0($k0)
    lq    $13, 0x0d0($k0)
    lq    $14, 0x0e0($k0)
    lq    $15, 0x0f0($k0)
    lq    $16, 0x100($k0)
    lq    $17, 0x110($k0)
    lq    $18, 0x120($k0)
    lq    $19, 0x130($k0)
    lq    $20, 0x140($k0)
    lq    $21, 0x150($k0)
    lq    $22, 0x160($k0)
    lq    $23, 0x170($k0)
    lq    $24, 0x180($k0)
    lq    $25, 0x190($k0)
    lq    $28, 0x1c0($k0)
    lq    $29, 0x1d0($k0)
    lq    $30, 0x1e0($k0)
    lq    $31, 0x1f0($k0)
    sync.p
    eret
    nop
    .end crash_vector

# halt_vector: where the EE's breakpoint exception comes, by way of the jump the loader puts
# at the kernel's vector for it, 0x80000100. The breakpoint is one the loader set on every
# instruction of a program, to stop a program that's running: on_halt says whether this is a
# place to hold it.
#
# It's an exception of the second level: ErrorEPC is where it was, and ERL is set. While ERL
# is set the low half of the address space is memory as it is, with no cache between: what's
# written there is hidden by whatever the cache already holds of it. So the first thing done
# is to make this an exception of the first level, with EXL set in ERL's place and EPC what
# ErrorEPC was, and from there it's crash_vector over again. k0 and k1 are free: the
# breakpoint is only for user mode.
#
# on_halt returns the landing to hold the program at, having kept its registers, or nothing
# to go on as if this hadn't happened.

    .globl halt_vector
    .ent halt_vector
halt_vector:
    mfc0  $k0, $12
    ori   $k0, $k0, 6
    xori  $k0, $k0, 4
    mtc0  $k0, $12
    sync.p
    mfc0  $k0, $30
    mtc0  $k0, $14
    sync.p
    save_registers
    mfc0  $t0, $12
    sw    $t0, 0x200($k0)
    mfc0  $t0, $13
    sw    $t0, 0x204($k0)
    mfc0  $t0, $14
    sw    $t0, 0x208($k0)
    sw    $0, 0x20c($k0)
    lui   $sp, %hi(crash_stack_top)
    addiu $sp, $sp, %lo(crash_stack_top)
    mfhi  $t0
    sd    $t0, 0x210($k0)
    mflo  $t0
    sd    $t0, 0x218($k0)
    jal   on_halt
    move  $a0, $k0
    beqz  $v0, resume
    nop
    mtc0  $v0, $14
    sync.p
    lui   $sp, %hi(landing_stack_top)
    addiu $sp, $sp, %lo(landing_stack_top)
    sync.p
    eret
    nop
    .end halt_vector

# frame_resume: goes on from a frame like crash_frame, given in a0, from outside an exception:
# what the debugger sends a held program on with. It's called in kernel mode with interrupts
# off. The Status kept in the frame is the exception's, with the exception level set, and
# putting it back is what makes this the inside of an exception again, to return from.

    .globl frame_resume
    .ent frame_resume
frame_resume:
    move  $k0, $a0
    lw    $t0, 0x200($k0)
    mtc0  $t0, $12
    sync.p
    b     resume_from
    nop
    .end frame_resume

# program_shim: what a program is started through. ExecPS2 starts it as the new main thread,
# with no stack; it calls resident_install on one of its own, and same_start for what the
# kernel leaves as the program before had it, and then goes to the program's entry, with the
# registers the kernel gave it.

    .globl program_shim
    .ent program_shim
program_shim:
    move  $s0, $a0
    move  $s1, $a1
    move  $s2, $a2
    move  $s3, $a3
    lui   $gp, %hi(_gp)
    addiu $gp, $gp, %lo(_gp)
    lui   $sp, %hi(landing_stack_top)
    addiu $sp, $sp, %lo(landing_stack_top)
    jal   resident_install
    nop
    jal   same_start
    nop
    move  $a0, $s0
    move  $a1, $s1
    move  $a2, $s2
    move  $a3, $s3
    lui   $t0, %hi(program_entry)
    lw    $t0, %lo(program_entry)($t0)
    lui   $gp, %hi(program_gp)
    lw    $gp, %lo(program_gp)($gp)
    jr    $t0
    nop
    .end program_shim

    .bss
    .align 6
    .globl crash_frame
crash_frame:
    .space 0x240
    .space 0x1000
crash_stack_top:
    .space 0x40
    .space 0x2000
    .globl landing_stack_top
landing_stack_top:
    .space 0x40
