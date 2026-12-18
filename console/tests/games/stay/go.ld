/* The starter's last step, as one piece under where programs are loaded */
ENTRY(go)
SECTIONS {
    . = 0x000E0000;
    .all : { *(.text.start) *(.text*) }
    /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.comment) *(.pdr) *(.eh_frame) *(.gnu.attributes) *(.mdebug*) }
}
