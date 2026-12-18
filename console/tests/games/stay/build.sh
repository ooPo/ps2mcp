set -eu
out=build/gamestay; src=console/tests/games/stay; mkdir -p $out
flags="-O2 -G0 -Wall -ffreestanding -fno-builtin -fno-pic -mno-abicalls"
mips64r5900el-ps2-elf-gcc $flags -nostdlib -T $src/stay.ld $src/entry.S $src/stay.c -o $out/stay.elf
mips64r5900el-ps2-elf-objcopy -O binary $out/stay.elf $out/stay.bin
bin2c $out/stay.bin $out/stay_bin.c stay_bin
sed "s/0x00100000/0x01E00000/" $PS2SDK/ee/startup/linkfile > $out/linkfile
for kind in "" -DPLAIN; do mips64r5900el-ps2-elf-gcc -O2 -G0 -Wall -D_EE $kind -I$PS2SDK/ee/include -I$PS2SDK/common/include -T$out/linkfile -L$PS2SDK/ee/lib -Wl,-zmax-page-size=128 $src/starter.c $out/stay_bin.c -o $out/starter${kind#-D}.elf; done
