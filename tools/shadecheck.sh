#!/bin/zsh
# shadecheck.sh: ps3/src/shade.c on every kept picture, see shadecheck.c
cd "${0:h}/.."; N=ext/3DNewLand/native/runtime; O=out/sc; mkdir -p $O; [ -f out/ref_/pica_sw_.c ] || { echo "run tools/ref.sh first"; exit 1; }
F=(-std=gnu11 -O2 -w -DTEX_CHECK -I$N -Iout/ref_ -Itools -Ips3/src)
clang $F -c -o $O/a.o tools/shadecheck.c && clang $F -c -o $O/s.o ps3/src/shade.c && clang $F -c -o $O/p.o ps3/src/pica.c && clang $F -c -o $O/r.o tools/ref_stubs.c && clang $F -c -o $O/n.o $N/pica.c && clang -o $O/shadecheck $O/a.o $O/s.o $O/p.o $O/r.o $O/n.o || exit 1
print -l out/cap/*.bin | xargs -P 6 -n 1 ./$O/shadecheck
