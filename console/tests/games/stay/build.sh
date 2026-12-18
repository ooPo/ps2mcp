set -eu
out=build/gamestay; src=console/tests/games/stay; mkdir -p $out/host; rm -f $out/host/answer.irx
flags="-O2 -G0 -Wall -ffreestanding -fno-builtin -fno-pic -mno-abicalls"
mips64r5900el-ps2-elf-gcc $flags -nostdlib -T $src/stay.ld $src/entry.S $src/stay.c -o $out/stay.elf
mips64r5900el-ps2-elf-objcopy -O binary $out/stay.elf $out/stay.bin
bin2c $out/stay.bin $out/stay_bin.c stay_bin
sed "s/0x00100000/0x01E00000/" $PS2SDK/ee/startup/linkfile > $out/linkfile
iop="-D_IOP -fno-builtin -G0 -Os -Wall -msoft-float -mno-explicit-relocs -I$PS2SDK/iop/include -I$PS2SDK/common/include -I$src"
mipsel-none-elf-gcc $iop -c $src/answer.c -o $out/answer.o
{ echo "#include \"irx_imports.h\""; cat $src/answer.lst; } > $out/answer-imports.c
mipsel-none-elf-gcc $iop -fno-toplevel-reorder -c $out/answer-imports.c -o $out/answer-imports.o
mipsel-none-elf-gcc -T$PS2SDK/iop/startup/linkfile -Os -o $out/answer.elf $out/answer.o $out/answer-imports.o -nostdlib -dc -r
mipsel-none-elf-strip --strip-unneeded --remove-section=.pdr --remove-section=.comment -o $out/answer.stripped.elf $out/answer.elf
iopfixup -o $out/answer.irx $out/answer.stripped.elf
bin2c $out/answer.irx $out/answer_irx.c answer_irx
for kind in "" -DPLAIN; do mips64r5900el-ps2-elf-gcc -O2 -G0 -Wall -D_EE $kind -I$PS2SDK/ee/include -I$PS2SDK/common/include -T$out/linkfile -L$PS2SDK/ee/lib -Wl,-zmax-page-size=128 $src/starter.c $out/stay_bin.c $out/answer_irx.c -o $out/starter${kind#-D}.elf; done
