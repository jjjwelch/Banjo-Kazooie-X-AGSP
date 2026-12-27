#!/usr/bin/env python3
"""link_test.py OUT -- the console program with an off-screen Mesa context instead of SDL's video half (testsdl.c), from the objects of the last
build_arm.py run, for qemu-arm. The EGL headers come from /tmp/sdl2's khronos folder or a system's."""
import glob, os, re, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE))); OUT = os.path.join(ROOT, "build-arm"); SDL = "/home/claude/arm/sdl"
ZIG = [sys.executable, "-m", "ziglang"]; T = ["-target", "arm-linux-gnueabihf.2.29", "-mcpu=cortex_a7", "-mfloat-abi=hard", "-mfpu=neon-vfpv4"]
W = os.path.join(OUT, "test"); os.makedirs(W, exist_ok=True)
names = sorted(set(re.findall(r"\bTS_(\w+)\(", open(os.path.join(HERE, "testsdl.c")).read())))
subprocess.check_call(ZIG + ["cc"] + T + ["-O2", "-w", "-I", os.environ.get("KHR", "/tmp/sdl2/src/video/khronos"), "-I", SDL, "-I", os.path.join(SDL, "include"), "-c", os.path.join(HERE, "testsdl.c"), "-o", os.path.join(W, "testsdl.o")])
objs = []
libdir = os.path.join(OUT, "lib")
allobj = [l for l in open(os.path.join(OUT, "link", "objs.txt")).read().split("\n") if l]
for o in allobj + [os.path.join(OUT, "link", "gl_shim.o")]:
    if re.search(r"(gfx_arm_window|arm_pad)\.obj$|gl_shim\.o$", o):
        n = os.path.join(W, os.path.basename(o)); subprocess.check_call(["arm-linux-gnueabihf-objcopy"] + sum([["--redefine-sym", "SDL_%s=TS_%s" % (x, x)] for x in names], []) + [o, n]); o = n
    objs.append(o)
cmd = ZIG + ["c++"] + T + ["-o", sys.argv[1]] + objs + [os.path.join(W, "testsdl.o"), "-Wl,--start-group"] + sorted(glob.glob(os.path.join(libdir, "*.a"))) + ["-Wl,--end-group", os.path.join(SDL, "libSDL2.a"), "-L" + os.path.join(OUT, "link"),
       "-Wl,--no-as-needed", "-l:libmali.so.1", "-Wl,--gc-sections", "-lm", "-lpthread", "-ldl", "-lrt"]
r = subprocess.run(cmd, capture_output=True, text=True)
if r.returncode: print(r.stderr[-3000:]); sys.exit(1)
print("linked", sys.argv[1])
