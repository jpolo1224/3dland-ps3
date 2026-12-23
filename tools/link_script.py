#!/usr/bin/env python3
"""link_script.py <the toolkit's lv2.ld> <out>: the program's layout, with the 3DS's memory at its own addresses."""
import sys
s = open(sys.argv[1]).read()
def rep(a, b):
    global s
    if s.count(a) != 1: sys.exit('the toolkit has another layout: ' + a)
    s = s.replace(a, b)
rep('PROVIDE (__executable_start = 0x10000); . = 0x10000 + SIZEOF_HEADERS;', 'PROVIDE (__executable_start = 0x500000); . = 0x500000 + SIZEOF_HEADERS;')
# our own data goes behind the blocks the game shares with the services
i = s.index('ALIGN(256M)'); s = s[:i] + '0x10100000' + s[i + 11:]
# name, address, size, may the graphics chip read it
G = [('image', 0x00100000, 0x340000, 0), ('stack', 0x0FFE0000, 0x20000, 0), ('shared', 0x10000000, 0x100000, 0), ('linear', 0x14000000, 0x3C00000, 1), ('vram', 0x1F000000, 0x600000, 1), ('system', 0x1FF00000, 0x90000, 0)]
rep('\thdr_tls\t', ''.join(f'\thdr_{n}\tPT_LOAD FLAGS({"0x06600006" if r else "0x00600006"});\n' for n, _, _, r in G) + '\thdr_tls\t')
rep('\t/* Stabs debugging sections.  */', ''.join(f'\t.ds_{n} {a:#x} (NOLOAD) : {{ . = {z:#x}; }} : hdr_{n}\n' for n, a, z, _ in G) + '\t/* Stabs debugging sections.  */')
rep('*(.rodata .rodata.* .gnu.linkonce.r.*)', 'KEEP (*(.rodata.game_functions)) game_cases = .; KEEP (*(.rodata.game_cases)) game_cases_end = .; *(.rodata .rodata.* .gnu.linkonce.r.*)')
open(sys.argv[2], 'w').write(s)
