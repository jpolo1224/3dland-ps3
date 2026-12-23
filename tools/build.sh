#!/bin/bash
# build.sh: our own code as PS3 objects (build/o). The game's code is not here: it is translated and added on the
# builder's own computer, from their own copy (tools/translate.sh, tools/link.sh).
set -o pipefail
R=$(cd "$(dirname "$0")/.." && pwd); export R O=$R/build/o; rm -rf "$O"; mkdir -p "$O"; cd "$R"
export CC="$(command -v ccache) $PS3DEV/ppu/bin/ppu-gcc"
export F="-mcpu=cell -mhard-float -maltivec -mabi=altivec -mminimal-toc -fno-strict-aliasing -fwrapv -ffp-contract=off -ffunction-sections -fdata-sections -g1 -Wall -Wno-misleading-indentation -Wno-unused-function -Ips3/src -I$PSL1GHT/ppu/include -I$PS3DEV/portlibs/ppu/include"
one() { o=$O/$(basename "$1").o
  case $1 in *.S) $CC -mcpu=cell -Wa,-mregnames -c "$1" -o "$o" 2> "$o.err";; *) $CC -std=gnu11 -O2 $F -c "$1" -o "$o" 2> "$o.err";; esac \
  && echo "OK $1" || echo "FAIL $1"; grep -E "error|Error|warning: (impl|unini|incomp|pass|assign)" "$o.err" | head -8; }
export -f one
ls ps3/src/*.c ps3/src/*.S | xargs -P "$(nproc)" -I{} bash -c 'one {}' | tee build/result
# the toolkit's system calls are inline functions: one left as a call would only show at the link
$PS3DEV/ppu/bin/ppu-nm -A "$O"/*.o | grep -E ' U sysLv2' && { echo "FAIL a system call was not inlined"; exit 1; }
! grep -q ^FAIL build/result
