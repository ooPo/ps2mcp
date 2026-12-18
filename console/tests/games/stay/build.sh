set -eu
out=build/gamestay; src=console/tests/games/stay; game=console/game; mkdir -p $out
flags="-O2 -G0 -Wall -ffreestanding -fno-builtin -fno-pic -mno-abicalls -DSETTLE=${settle:-120}"
mipsel-none-elf-gcc -c $game/lmb.S -o $out/lmb.o
mipsel-none-elf-objcopy -O binary -j .text $out/lmb.o $out/lmb.bin
bin2c $out/lmb.bin $out/lmb_bin.c lmb_bin
mips64r5900el-ps2-elf-gcc $flags -nostdlib -T $game/stay.ld $game/entry.S $game/stay.c $game/load.c $out/lmb_bin.c -o $out/stay.elf
mips64r5900el-ps2-elf-objcopy -O binary $out/stay.elf $out/stay.bin
bin2c $out/stay.bin $out/stay_bin.c stay_bin
mips64r5900el-ps2-elf-nm $out/stay.elf | grep stay_fixed_end | cut -c1-8 > $out/stay.fixed
sed "s/0x00100000/0x01F00000/" $PS2SDK/ee/startup/linkfile > $out/linkfile
iop="-D_IOP -fno-builtin -G0 -Os -Wall -msoft-float -mno-explicit-relocs -I$PS2SDK/iop/include -I$PS2SDK/common/include -I$src"
mipsel-none-elf-gcc $iop -c $src/answer.c -o $out/answer.o
{ echo "#include \"irx_imports.h\""; cat $src/answer.lst; } > $out/answer-imports.c
mipsel-none-elf-gcc $iop -fno-toplevel-reorder -c $out/answer-imports.c -o $out/answer-imports.o
mipsel-none-elf-gcc -T$PS2SDK/iop/startup/linkfile -Os -o $out/answer.elf $out/answer.o $out/answer-imports.o -nostdlib -dc -r
mipsel-none-elf-strip --strip-unneeded --remove-section=.pdr --remove-section=.comment -o $out/answer.stripped.elf $out/answer.elf
iopfixup -o $out/answer.irx $out/answer.stripped.elf
bin2c $out/answer.irx $out/answer_irx.c answer_irx
mips64r5900el-ps2-elf-gcc $flags -nostdlib -T $game/go.ld $game/go.S -o $out/go.elf
mips64r5900el-ps2-elf-objcopy -O binary $out/go.elf $out/go.bin
bin2c $out/go.bin $out/go_bin.c go_bin
six=""; for each in dev9 netman smap mcpnet ioptrap ps2mcp_game; do test -f build/console/${each}_irx.c; six="$six build/console/${each}_irx.c"; done
mipsel-none-elf-size $out/answer.elf
for kind in "" -DPLAIN -DHOST; do mips64r5900el-ps2-elf-gcc -O2 -G0 -Wall -D_EE $kind ${measure:+-DMEASURE} -I$PS2SDK/ee/include -I$PS2SDK/common/include -T$out/linkfile -L$PS2SDK/ee/lib -Wl,-zmax-page-size=128 $src/starter.c $out/stay_bin.c $out/answer_irx.c $out/go_bin.c $six -o $out/starter${kind#-D}.elf; done
