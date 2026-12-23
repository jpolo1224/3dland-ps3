#!/bin/bash
# pkg.sh: makes out/3dland.pkg from the linked program. Runs only on the machine that has the game (see package.py).
# Needs PSL1GHT's tools/geohot/include/{keys,oddkeys}.h in tools-local/sign.
set -euo pipefail
R=$(cd "$(dirname "$0")/.." && pwd); B=$R/tools-local/ppu/bin/powerpc64-ps3-elf; X=$R/ext/3DNewLand; D=$R/build/pkg; ID=UP0001-SM3LPS301_00-0000000000000000
[ -d "$D" ] && mv "$D" "$(mktemp -d "${TMPDIR:-/tmp}/3dland-pkg-old.XXXXXX")/"
mkdir -p "$D/USRDIR/sysdata"
"$B-strip" -o "$R/build/stripped.elf" "$R/out/EBOOT.BIN"
printf '\x66' | dd of="$R/build/stripped.elf" bs=1 seek=7 conv=notrunc 2>/dev/null # strip forgets which system it is for
cp "$R/art/ICON0.PNG" "$R/art/PIC1.PNG" "$D/"
python3 -I "$R/tools/sfo.py" "$D/PARAM.SFO" SM3LPS301 "Super Mario 3D Land"
cp "$X/externals/open_source_archives/mii.app.romfs" "$X/externals/open_source_archives/bad_word_list.app.romfs" "$D/USRDIR/sysdata/"
part() { printf '\n\n======== %s ========\n\n' "$1"; cat "$2"; }
{ echo "Super Mario 3D Land for PS3. Source code: https://github.com/jpolo1224/3dland-ps3"
  part "This port and 3DNewLand (GPL-3.0-or-later, tools and game changes GPL-2.0-or-later)" "$R/LICENSE"
  part "The free system data 3DNewLand comes with" "$X/externals/open_source_archives/README.md"
  part "PSL1GHT and its RSX library" "$R/ps3/licenses/PSL1GHT.txt"; part "Roboto" "$R/ps3/licenses/Roboto.txt"; part "CityHash" "$R/ps3/licenses/CityHash.txt"; } > "$D/USRDIR/licenses.txt"
# nothing from the game may ever ship as a file
if find "$D" -type f | sed "s|^$D/||" | grep -vxE 'ICON0.PNG|PIC1.PNG|PARAM.SFO|USRDIR/(licenses.txt|sysdata/(mii|bad_word_list).app.romfs)'; then echo "a file that does not belong"; exit 1; fi
python3 -I "$R/tools/package.py" "$R/build/stripped.elf" "$D" "$ID" "$R/tools-local/sign" "$R/out/3dland.pkg"
python3 -I "$R/tools/package.py" read "$R/out/3dland.pkg" "$R/tools-local/sign"
md5 "$R/out/3dland.pkg"
