#!/bin/zsh
# translate.sh: the game's code -> build/game/*.o (Mac only; nothing of it leaves this machine except inside the EBOOT)
cd "${0:h}/.."; AS=${PPC_AS:-$HOME/Downloads/nsmbw-ps3/tools-local/ppu/bin/powerpc64-ps3-elf-as}
python3 tools/arm2ppc.py ext/3DNewLand/tools/nl/recomp disc/out build/game 8 || exit 1
$AS -mcell -a64 -o build/game/tables.o build/game/tables.s || exit 1
for i in {0..7}; do $AS -mcell -a64 -o build/game/game$i.o build/game/game$i.s 2>build/game/as$i.txt & done; wait
cat build/game/as?.txt | grep Error | head -20; ! grep -q Error build/game/as?.txt
