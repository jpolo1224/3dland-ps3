#!/bin/bash
# tools-local/device holds S (ARMSX3's folder there) and ADB_AT (which device, for adb).
# install.sh [game|force]: puts the program (and with "game", the player's copy of the game) on the Odin, unless a game is open there.
R=$(cd "$(dirname "$0")/.." && pwd); . "$R/tools-local/device"; G=$S/config/dev_hdd0/game/SM3LPS301
A() { "$HOME/Library/Android/sdk/platform-tools/adb" $ADB_AT "$@"; }
A get-state >/dev/null || exit 1
last=$(A shell "tail -c 3000000 $S/cache/ARMSX3.log" | grep -aE "Quit with|Booting|SYS: Path: |Boot successful" | tail -1 | cut -c1-120); echo "last event: $last"
[ -z "$last" ] && [ "$(A shell "stat -c %s $S/cache/ARMSX3.log" | tr -d '\r')" -lt 3000000 ] && last="Quit with nothing started yet"
if [ -n "$(A shell pidof com.armsx3)" ] && ! grep -q "Quit with" <<<"$last" && [ "$1" != force ]; then echo "NOT INSTALLED: a game looks open"; exit 1; fi
A shell "mkdir -p $G/USRDIR/sysdata"
[ "$1" = game ] && A push "$(readlink "$R/disc/game.cci" || echo "$R/disc/game.cci")" "$G/USRDIR/game.cci" 2>&1 | tail -1
X=$R/ext/3DNewLand/externals/open_source_archives
[ "$(A shell "ls $G/USRDIR/sysdata/*.romfs 2>/dev/null | wc -l" | tr -d ' \r')" = 2 ] || A push "$X/mii.app.romfs" "$X/bad_word_list.app.romfs" "$G/USRDIR/sysdata/" 2>&1 | tail -1
python3 -I "$R/tools/sfo.py" "$R/out/PARAM.SFO" SM3LPS301 "Super Mario 3D Land"
A push "$R/out/PARAM.SFO" "$R/art/ICON0.PNG" "$R/art/PIC1.PNG" "$G/" 2>&1 | tail -1
A push "$R/out/EBOOT.BIN" "$G/USRDIR/EBOOT.BIN" 2>&1 | tail -1
a=$(A shell "md5sum $G/USRDIR/EBOOT.BIN" | cut -d' ' -f1); b=$(md5 -q "$R/out/EBOOT.BIN"); [ "$a" = "$b" ] && echo "installed $a" || echo "MISMATCH $a $b"
