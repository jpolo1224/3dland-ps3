#!/bin/zsh
# check.sh [runs] [function]: is the translated code the same as the game's?
cd "${0:h}/.."; B=${PPC_BIN:-$HOME/Downloads/nsmbw-ps3/tools-local/ppu/bin}/powerpc64-ps3-elf-; mkdir -p out/check
[ -x out/check/check ] && [ ! tools/check.cpp -nt out/check/check ] || { sed 's/#include "cpu.h"//' ext/3DNewLand/native/runtime/interp_full.c > out/check/interp_full.inc; clang++ -std=c++17 -O2 -ffp-contract=off -w -fpermissive -Iout/check -o out/check/check tools/check.cpp || exit 1 }
if [ ! -f out/check/game.sym ] || [ build/game/game0.o -nt out/check/game.bin ]; then
  printf '.text\n' > out/check/stubs.s; for s in arm_odd_ld4 arm_odd_ld2 arm_odd_st4 arm_odd_st2 arm_step arm_hook arm_svc arm_call_r12 arm_jump_r12 arm_call_any arm_jump_any arm_bad_case; do printf ".globl $s\n$s: blr\n" >> out/check/stubs.s; done
  ${B}as -mcell -a64 -o out/check/stubs.o out/check/stubs.s && ${B}ld -Ttext=0x40000000 -e 0 -o out/check/game.elf build/game/game?.o out/check/stubs.o && ${B}objcopy -O binary out/check/game.elf out/check/game.bin && ${B}nm out/check/game.elf | grep -E " (F_|arm_)" > out/check/game.sym || exit 1
fi
exec out/check/check disc/out/code.bin build/game out/check/game ${1:-20} $2
