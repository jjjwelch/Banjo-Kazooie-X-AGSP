#!/usr/bin/env python3
"""Banjo-Kazooie for the AGSP console (32-bit ARM Linux, Mali GLES2, SDL2 KMSDRM): the Xbox build's sources and flags
(tools/build.py), compiled with zig for arm-linux-gnueabihf (glibc 2.29), with the ARM backends in arm/src.

    python3 tools/arm/build_arm.py [-k] [-j N] [--only GROUP[,GROUP]] [--file REGEX] [--no-link] [--sdl DIR]
"""
import argparse, concurrent.futures, glob, os, re, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE)))
import build as B   # the Xbox build script: sources, defines and include lists

ROOT = B.ROOT
ARM = os.path.join(ROOT, "arm")
OUT = os.path.join(ROOT, "build-arm")
B.BUILD = OUT
# generated files stay in build/gen (the include lists name it)
B.LTO = False
SDL = "/home/claude/arm/sdl"
ZIG = [sys.executable, "-m", "ziglang"]
TARGET = ["-target", "arm-linux-gnueabihf.2.29", "-mcpu=cortex_a7", "-mfloat-abi=hard", "-mfpu=neon-vfpv4"]

def flags(lang):
    f = TARGET + ["-O2", "-fno-math-errno", "-fno-stack-protector", "-fms-extensions", "-ffunction-sections",
                  "-fdata-sections", "-fno-sanitize=undefined", "-g1", "-D__ASSERT_VERBOSE", "-U_DEBUG",
                  "-DLUS_ARM", "-Wno-c++11-narrowing", "-Wno-address-of-temporary", "-Wno-multichar",
                  "-Wno-unused-command-line-argument", "-Wno-deprecated-enum-enum-conversion", "-Wno-pragma-pack",
                  "-include", os.path.join(ARM, "include", "arm_prelude.h")]
    if lang == "c++":
        f += ["-std=c++20", "-fexceptions", "-frtti", "-D_GNU_SOURCE", "-D_LIBCPP_ENABLE_CXX17_REMOVED_AUTO_PTR"]
    else:
        f += ["-std=gnu11"]
    return f

def compile_cmd(g, src, obj):
    lang = B.lang_of(src)
    cmd = ZIG + ["c++" if lang == "c++" else "cc"] + flags(lang) + [d for d in g["extra"] if d not in ("-ffreestanding", "-fno-builtin", "-mno-ms-bitfields")]
    cmd += [d for d in g["defs"] if d != "-DNOMINMAX"]
    for inc in [os.path.join(ARM, "include"), SDL, os.path.join(SDL, "include")] + g["incs"]:
        cmd += ["-I", inc]
    if any(re.search(h, B.rel(src)) for h in g.get("hot", [])):
        cmd += [g.get("hot_opt", "-O2")]
    cmd += ["-x", lang, "-c", src, "-o", obj, "-MD", "-MF", obj + ".d"]
    return cmd
B.compile_cmd = compile_cmd
B.obj_path = lambda group, src: os.path.join(OUT, "obj", group, os.path.splitext(os.path.relpath(src, ROOT))[0].replace("..", "_") + ".obj")

# libultraship: the Xbox's backends out, the ARM ones (arm/src) in
B.LUS_EXCLUDE += [r"/fast/backends/gfx_(xbox|direct3d8)\.cpp$", r"/audio/XboxAudioPlayer\.cpp$"]

def gen_shader():
    src = open(os.path.join(ARM, "shaders", "gles2.shader.glsl")).read()
    out = os.path.join(B.GEN, "gles2_shader.cpp")
    B.write_if_changed(out, 'extern const char* kGles2ShaderSource;\nconst char* kGles2ShaderSource = R"PRISMSRC(' + src + ')PRISMSRC";\n')
    return out

def groups():
    gs = []
    for g in B.groups():
        if g["name"] == "xbox":
            g = dict(g, name="arm", srcs=sorted(glob.glob(os.path.join(ARM, "src", "**", "*.c*"), recursive=True)) +
                     [s for s in g["srcs"] if re.search(r"lusx_zip\.c$", s)],
                     incs=[os.path.join(ARM, "include"), os.path.join(ARM, "src"), os.path.join(B.DEPS, "prism", "src")] + g["incs"])
            g["srcs"].append(gen_shader())
        if g["name"] == "deps":
            g = dict(g, srcs=g["srcs"] + sorted(glob.glob(os.path.join(B.DEPS, "prism", "src", "prism", "*.cpp")) + glob.glob(os.path.join(B.DEPS, "prism", "src", "prism", "utils", "*.c*"))),
                     incs=g["incs"] + [os.path.join(B.DEPS, "prism", "src")])
        gs.append(g)
    return gs

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-k", action="store_true"); ap.add_argument("-j", type=int, default=2)
    ap.add_argument("--only"); ap.add_argument("--file"); ap.add_argument("--no-link", action="store_true")
    ap.add_argument("--sdl")
    a = ap.parse_args()
    global SDL
    if a.sdl: SDL = a.sdl
    B.generate()
    for inc in ("lus", "lh"):   # the Xbox's test tools (overlay, black box): not on the console
        B.write_if_changed(os.path.join(B.GEN, inc, "lusx_debug_config.h"), "#define LUSX_DEBUG_TOOLS 0\n")
    only = a.only.split(",") if a.only else None
    objs, libs, failed = [], [], []
    for g in groups():
        if only and g["name"] not in only: continue
        o, f = B.compile_group(g, a.j, a.k, a.file, None)
        if g["name"] in ("deps", "imgui", "lus") and not f:
            # as on the PC: libraries, an object is linked only when something needs it
            lib = os.path.join(OUT, "lib", g["name"] + ".a")
            os.makedirs(os.path.dirname(lib), exist_ok=True)
            if not os.path.isfile(lib) or any(os.path.getmtime(x) > os.path.getmtime(lib) for x in o):
                if os.path.isfile(lib): os.remove(lib)
                rsp = lib + ".rsp"
                open(rsp, "w").write("\n".join(o) + "\n")
                subprocess.check_call(ZIG + ["ar", "rcs", lib, "@" + rsp])
            libs.append(lib)
        else:
            objs += o
        failed += f
        if f and not a.k: break
    if failed:
        print("build: %d files failed (logs in build-arm/log)" % len(failed)); sys.exit(1)
    if not (a.no_link or only or a.file):
        subprocess.check_call([sys.executable, os.path.join(HERE, "link_arm.py"), os.path.join(OUT, "Banjo-Kazooie.arm"), SDL] + objs + ["--libs"] + libs)

if __name__ == "__main__":
    main()
