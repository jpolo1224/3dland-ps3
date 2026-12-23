#!/bin/zsh
# ref.sh <capture> <folder>: see ref.c
cd "${0:h}/.."; N=ext/3DNewLand/native/runtime; O=out/ref_; mkdir -p $O "$2"
{ sed -n '/^static const int bpp_of/,/^\/\* Command lists are copied/p' $N/gsp.c | sed '$d'; } > $O/gsp.inc
{ cat $N/pica_sw.c; echo 'void ref_fixed(const float (*f)[4]) { memcpy(fixed_attr, f, sizeof fixed_attr); }'; } > $O/pica_sw_.c
clang -std=gnu11 -O2 -w -I$N -I$O -Itools -o $O/ref tools/ref.c tools/ref_stubs.c $O/pica_sw_.c $N/pica.c || exit 1
exec $O/ref "$1" "$2"
