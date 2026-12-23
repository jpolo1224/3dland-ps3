#!/bin/bash
# link.sh <folder with objs.tgz>: the program, with the game's code from your own copy. Stays on this computer.
set -e
R=$(cd "$(dirname "$0")/.." && pwd); B=$R/tools-local/ppu/bin/powerpc64-ps3-elf; O=$R/out/link; T=${TOOLKIT:-$R/out/toolkit}; L=$T/lib
rm -rf "$O"; mkdir -p "$O/o"; tar xzf "$1/objs.tgz" -C "$O/o"
python3 -I "$R/tools/link_script.py" "$L/lv2.ld" "$O/link.ld"
( cd "$O" && "$B-ar" x "$L/librt.a" globfile.o && "$B-objcopy" --rename-section .ctors.65430=.ctors.65000 globfile.o && mv globfile.o o/ )
SPRX=; [ -f "$L/lv2-sprx.o" ] && SPRX=$L/lv2-sprx.o
"$B-ld" --no-demangle --eh-frame-hdr --gc-sections -u game_functions --defsym game_code_size=game_code_end-game_code_start -T "$O/link.ld" -Map "$O/game.map" -o "$R/out/game.elf" \
  "$L/lv2-crti.o" "$L/crtbegin.o" "$L/lv2-crt0.o" "$R"/build/game/game?.o "$R/build/game/tables.o" "$O"/o/*.o -L"$L" \
  --start-group -lc -lm -lrt -lrsx -lgcm_sys -lio -laudio -lnet -lsysmodule -lsysutil -lz -llv2 -lsysbase -lsysfs -lgcc --end-group "$L/crtend.o" "$L/lv2-crtn.o" $SPRX > "$O/link.log" 2>&1 \
  || { grep -oE "undefined reference to .*|cannot find .*|relocation truncated.*|multiple definition.*|.*rror.*" "$O/link.log" | sort | uniq -c | head -30; tail -3 "$O/link.log"; exit 1; }
"$B-size" "$R/out/game.elf" | tail -1
"$B-objcopy" --strip-debug "$R/out/game.elf" "$O/small.elf"
python3 -I "$R/tools/finish.py" "$O/small.elf" "$R/out/EBOOT.BIN"
