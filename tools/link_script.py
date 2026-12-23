#!/usr/bin/env python3
"""link_script.py <the toolkit's lv2.ld> <out>: the toolkit's own layout, with the lists of the game's functions kept."""
import sys
s = open(sys.argv[1]).read()
def rep(a, b):
    global s
    if s.count(a) != 1: sys.exit('the toolkit has another layout: ' + a)
    s = s.replace(a, b)
rep('*(.rodata .rodata.* .gnu.linkonce.r.*)', 'KEEP (*(.rodata.game_functions)) game_cases = .; KEEP (*(.rodata.game_cases)) game_cases_end = .; *(.rodata .rodata.* .gnu.linkonce.r.*)')
open(sys.argv[2], 'w').write(s)
