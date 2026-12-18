/* The part that stays, as one piece at a place under where programs are loaded */
ENTRY(stay_entry)
SECTIONS {
    . = 0x000D0000;
    .all : {
        *(.text.start) *(.text*) *(.rodata*)
        stay_fixed_end = .;
        *(.data*) *(.sdata*) *(.bss*) *(.sbss*) *(COMMON)
        stay_end = .;
    }
    ASSERT(stay_end <= 0x000E0000, "the part is too large")
    /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.comment) *(.pdr) *(.eh_frame) *(.gnu.attributes) *(.mdebug*) }
}
