#!/usr/bin/env python3
"""Rewrite arm/src/padmap_default.inc from the AGSP Game Tool's own idea of this game's built-in layout
(so the game and the tool's Controls tab never disagree).   gen_padmap_default.py PATH/TO/AGSPGameTool/app"""
import sys
sys.path.insert(0, sys.argv[1])
import controls
txt = controls.buttons_text('bk', controls.default_sections('bk'))
out = '/* the built-in layout, the same text the AGSP Game Tool writes as buttons.txt (see tools/arm/gen_padmap_default.py) */\nstatic const char *const sDefaultText =\n'
out += ''.join('    "%s\\n"\n' % l.replace('\\', '\\\\').replace('"', '\\"') for l in txt.splitlines()) + ';\n'
open('arm/src/padmap_default.inc', 'w').write(out)
