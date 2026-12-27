#!/usr/bin/env python3
"""gen_native_shaders.py nshaders.txt... : writes arm/include/native_shaders.h, the pixel shaders the native path builds at start.
The files are what the game writes next to itself for each one it met in play that wasn't built (id0 id1 kinds). For every combiner the
one that takes any colour as a constant is added too, so a set of colours never met is drawn with that and nothing is built in play."""
import os, re, sys
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../arm/include/native_shaders.h")
have = set()
if os.path.exists(OUT):
    have = {(int(a, 16), int(b, 16), int(c, 16)) for a, b, c in re.findall(r"\{ 0x(\w+)ull, 0x(\w+)ull, 0x(\w+) \}", open(OUT).read())}
for p in sys.argv[1:]:
    for l in open(p):
        w = l.split()
        if len(w) >= 3: have.add(tuple(int(x, 16) for x in w[:3]))
def constant(k):
    for f in range(0, 16, 2):
        if (k >> f & 3) >= 2: k &= ~(3 << f)
    return k
have |= {(a, b, constant(k)) for a, b, k in have}
with open(OUT, "w") as f:
    f.write("// written by tools/arm/gen_native_shaders.py: combiner id, its options, what its inputs are (NK_*, native_draw.h)\n")
    f.write("static const struct { uint64_t id0, id1; unsigned kinds; } kNativeShaders[] = {\n")
    for a, b, k in sorted(have): f.write("    { 0x%016xull, 0x%016xull, 0x%x },\n" % (a, b, k))
    f.write("};\n")
print(len(have), "shaders")
