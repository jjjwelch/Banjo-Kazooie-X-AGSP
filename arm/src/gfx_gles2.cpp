#include <time.h>
#include <vector>
extern "C" volatile int gArmStartHint;
extern "C" { volatile int gArmShaderWarm; }
#include <map>
static std::map<const void*, std::pair<unsigned long long, unsigned long long>> sPrgIds;
struct GpuProfRow { double ms; unsigned draws; unsigned long long tris; };
static std::map<std::string, GpuProfRow> sGpuProf;
static double sGpuProfLast;
// gfx_gles2.cpp -- Fast3D's renderer on OpenGL ES 2.0 for the console's Mali-400. The shader source is
// arm/shaders/gles2.shader.glsl (prism, as the PC's), embedded at build time (build/gen/gles2_shader.cpp).
#include "gfx_gles2.h"
extern "C" {
#include "tex_hd.h"
}

#include <algorithm>
#include <stdio.h>
#include <string.h>

#include <prism/processor.h>
#include <spdlog/spdlog.h>

#include "arm_platform.h"
#include "gfx_arm_window.h"
#include <math.h>
#include <stddef.h>

extern const char* kGles2ShaderSource;
#ifndef GL_DEPTH_COMPONENT24_OES
#define GL_DEPTH_COMPONENT24_OES 0x81A6
#endif

namespace Fast {
void NativeSetApi(GfxRenderingAPIGles2* api);

#define RAND_NOISE "((random(vec3(floor(gl_FragCoord.xy * noise_scale), float(frame_count))) + 1.0) / 2.0)"

static const char* shader_item_to_str(uint32_t item, bool with_alpha, bool only_alpha, bool inputs_have_alpha,
                                      bool first_cycle, bool hint_single_element) {
    if (!only_alpha) {
        switch (item) {
            case SHADER_0:
                return with_alpha ? "vec4(0.0, 0.0, 0.0, 0.0)" : "vec3(0.0, 0.0, 0.0)";
            case SHADER_1:
                return with_alpha ? "vec4(1.0, 1.0, 1.0, 1.0)" : "vec3(1.0, 1.0, 1.0)";
            case SHADER_INPUT_1:
                return with_alpha || !inputs_have_alpha ? "vInput1" : "vInput1.rgb";
            case SHADER_INPUT_2:
                return with_alpha || !inputs_have_alpha ? "vInput2" : "vInput2.rgb";
            case SHADER_INPUT_3:
                return with_alpha || !inputs_have_alpha ? "vInput3" : "vInput3.rgb";
            case SHADER_INPUT_4:
                return with_alpha || !inputs_have_alpha ? "vInput4" : "vInput4.rgb";
            case SHADER_TEXEL0:
                return first_cycle ? (with_alpha ? "texVal0" : "texVal0.rgb")
                                   : (with_alpha ? "texVal1" : "texVal1.rgb");
            case SHADER_TEXEL0A:
                return first_cycle
                           ? (hint_single_element ? "texVal0.a"
                                                  : (with_alpha ? "vec4(texVal0.a, texVal0.a, texVal0.a, texVal0.a)"
                                                                : "vec3(texVal0.a, texVal0.a, texVal0.a)"))
                           : (hint_single_element ? "texVal1.a"
                                                  : (with_alpha ? "vec4(texVal1.a, texVal1.a, texVal1.a, texVal1.a)"
                                                                : "vec3(texVal1.a, texVal1.a, texVal1.a)"));
            case SHADER_TEXEL1A:
                return first_cycle
                           ? (hint_single_element ? "texVal1.a"
                                                  : (with_alpha ? "vec4(texVal1.a, texVal1.a, texVal1.a, texVal1.a)"
                                                                : "vec3(texVal1.a, texVal1.a, texVal1.a)"))
                           : (hint_single_element ? "texVal0.a"
                                                  : (with_alpha ? "vec4(texVal0.a, texVal0.a, texVal0.a, texVal0.a)"
                                                                : "vec3(texVal0.a, texVal0.a, texVal0.a)"));
            case SHADER_TEXEL1:
                return first_cycle ? (with_alpha ? "texVal1" : "texVal1.rgb")
                                   : (with_alpha ? "texVal0" : "texVal0.rgb");
            case SHADER_COMBINED:
                return with_alpha ? "texel" : "texel.rgb";
            case SHADER_NOISE:
                return with_alpha ? "vec4(" RAND_NOISE ", " RAND_NOISE ", " RAND_NOISE ", " RAND_NOISE ")"
                                  : "vec3(" RAND_NOISE ", " RAND_NOISE ", " RAND_NOISE ")";
            case SHADER_LOD_FRAC:
                return hint_single_element ? "lodFrac"
                                           : (with_alpha ? "vec4(lodFrac, lodFrac, lodFrac, lodFrac)"
                                                         : "vec3(lodFrac, lodFrac, lodFrac)");
        }
    } else {
        switch (item) {
            case SHADER_0:
                return "0.0";
            case SHADER_1:
                return "1.0";
            case SHADER_INPUT_1:
                return "vInput1.a";
            case SHADER_INPUT_2:
                return "vInput2.a";
            case SHADER_INPUT_3:
                return "vInput3.a";
            case SHADER_INPUT_4:
                return "vInput4.a";
            case SHADER_TEXEL0:
                return first_cycle ? "texVal0.a" : "texVal1.a";
            case SHADER_TEXEL0A:
                return first_cycle ? "texVal0.a" : "texVal1.a";
            case SHADER_TEXEL1A:
                return first_cycle ? "texVal1.a" : "texVal0.a";
            case SHADER_TEXEL1:
                return first_cycle ? "texVal1.a" : "texVal0.a";
            case SHADER_COMBINED:
                return "texel.a";
            case SHADER_NOISE:
                return RAND_NOISE;
            case SHADER_LOD_FRAC:
                return "lodFrac";
        }
    }
    return "";
}

static bool get_bool(prism::ContextTypes* value) {
    if (std::holds_alternative<int>(*value)) {
        return std::get<int>(*value) == 1;
    }
    return false;
}

static prism::ContextTypes* append_formula(prism::ContextTypes* _, prism::ContextTypes* a_arg, prism::ContextTypes* a_single,
                                    prism::ContextTypes* a_mult, prism::ContextTypes* a_mix,
                                    prism::ContextTypes* a_with_alpha, prism::ContextTypes* a_only_alpha,
                                    prism::ContextTypes* a_alpha, prism::ContextTypes* a_first_cycle) {
    auto c = std::get<prism::MTDArray<int>>(*a_arg);
    bool do_single = get_bool(a_single);
    bool do_multiply = get_bool(a_mult);
    bool do_mix = get_bool(a_mix);
    bool with_alpha = get_bool(a_with_alpha);
    bool only_alpha = get_bool(a_only_alpha);
    bool opt_alpha = get_bool(a_alpha);
    bool first_cycle = get_bool(a_first_cycle);
    std::string out = "";
    if (do_single) {
        out += shader_item_to_str(c.at(only_alpha, 3), with_alpha, only_alpha, opt_alpha, first_cycle, false);
    } else if (do_multiply) {
        out += shader_item_to_str(c.at(only_alpha, 0), with_alpha, only_alpha, opt_alpha, first_cycle, false);
        out += " * ";
        out += shader_item_to_str(c.at(only_alpha, 2), with_alpha, only_alpha, opt_alpha, first_cycle, true);
    } else if (do_mix) {
        out += "mix(";
        out += shader_item_to_str(c.at(only_alpha, 1), with_alpha, only_alpha, opt_alpha, first_cycle, false);
        out += ", ";
        out += shader_item_to_str(c.at(only_alpha, 0), with_alpha, only_alpha, opt_alpha, first_cycle, false);
        out += ", ";
        out += shader_item_to_str(c.at(only_alpha, 2), with_alpha, only_alpha, opt_alpha, first_cycle, true);
        out += ")";
    } else {
        out += "(";
        out += shader_item_to_str(c.at(only_alpha, 0), with_alpha, only_alpha, opt_alpha, first_cycle, false);
        out += " - ";
        out += shader_item_to_str(c.at(only_alpha, 1), with_alpha, only_alpha, opt_alpha, first_cycle, false);
        out += ") * ";
        out += shader_item_to_str(c.at(only_alpha, 2), with_alpha, only_alpha, opt_alpha, first_cycle, true);
        out += " + ";
        out += shader_item_to_str(c.at(only_alpha, 3), with_alpha, only_alpha, opt_alpha, first_cycle, false);
    }
    return new prism::ContextTypes{ out };
}


static size_t sNumFloats = 0;
static prism::ContextTypes* UpdateFloats(prism::ContextTypes*, prism::ContextTypes* num) {
    sNumFloats += std::get<int>(*num);
    return nullptr;
}

std::string GfxRenderingAPIGles2::BuildShader(const CCFeatures& cc, bool vertex) {
    prism::Processor processor;
    prism::ContextItems ctx = {
        { "VERTEX_SHADER", vertex },
        { "o_c", M_ARRAY(cc.c, int, 2, 2, 4) },
        { "o_alpha", cc.opt_alpha },
        { "o_fog", cc.opt_fog },
        { "o_texture_edge", cc.opt_texture_edge },
        { "o_noise", cc.opt_noise && ArmCfgInt("noise", 0) != 0 },
        { "o_nowrap", ArmCfgInt("wrap", 0) == 0 },
        { "o_noclampfs", ArmCfgInt("noclamp", 0) != 0 },          // bk.ini noclamp=1: no clamping of texture coordinates in the pixel shader
        { "o_test_const", ArmCfgInt("shadertest", 0) == 2 },     // bk.ini shadertest=2: every pixel one flat colour (a speed test only)
        { "o_2cyc", cc.opt_2cyc },
        { "o_alpha_threshold", cc.opt_alpha_threshold },
        { "o_invisible", cc.opt_invisible },
        { "o_grayscale", cc.opt_grayscale },
        { "o_textures", M_ARRAY(cc.usedTextures, bool, 2) },
        { "o_clamp", M_ARRAY(cc.clamp, bool, 2, 2) },
        { "o_inputs", cc.numInputs },
        { "o_do_mix", M_ARRAY(cc.do_mix, bool, 2, 2) },
        { "o_do_single", M_ARRAY(cc.do_single, bool, 2, 2) },
        { "o_do_multiply", M_ARRAY(cc.do_multiply, bool, 2, 2) },
        { "o_color_alpha_same", M_ARRAY(cc.color_alpha_same, bool, 2) },
        { "FILTER_THREE_POINT", FILTER_THREE_POINT },
        { "SHADER_0", SHADER_0 },
        { "SHADER_INPUT_1", SHADER_INPUT_1 },
        { "SHADER_INPUT_2", SHADER_INPUT_2 },
        { "SHADER_INPUT_3", SHADER_INPUT_3 },
        { "SHADER_INPUT_4", SHADER_INPUT_4 },
        { "SHADER_INPUT_5", SHADER_INPUT_5 },
        { "SHADER_INPUT_6", SHADER_INPUT_6 },
        { "SHADER_INPUT_7", SHADER_INPUT_7 },
        { "SHADER_TEXEL0", SHADER_TEXEL0 },
        { "SHADER_TEXEL0A", SHADER_TEXEL0A },
        { "SHADER_TEXEL1", SHADER_TEXEL1 },
        { "SHADER_TEXEL1A", SHADER_TEXEL1A },
        { "SHADER_1", SHADER_1 },
        { "SHADER_COMBINED", SHADER_COMBINED },
        { "SHADER_NOISE", SHADER_NOISE },
        { "SHADER_LOD_FRAC", SHADER_LOD_FRAC },
        { "o_three_point_filtering", mFilter == FILTER_THREE_POINT },
        { "append_formula", (InvokeFunc)append_formula },
        { "update_floats", (InvokeFunc)UpdateFloats },
        { "opengles", true },
        { "texture", ArmCfgInt("shadertest", 0) == 1 ? "NOTEX" : "texture2D" },   // shadertest=1: no texture reads (a speed test only)
        { "vOutColor", "gl_FragColor" },
    };
    if (vertex) {
        ctx["GLSL_VERSION"] = std::string("#version 100\nprecision highp float;");
        ctx["attr"] = std::string("attribute");
        ctx["out"] = std::string("varying");
    } else {
        ctx["GLSL_VERSION"] = std::string("#version 100\n#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\nprecision mediump int;\n#define NOTEX(s, c) vec4(0.5)");
        ctx["attr"] = std::string("varying");
        ctx["out"] = std::string("varying");
    }
    processor.populate(ctx);
    processor.load(std::string(kGles2ShaderSource));
    return processor.process();
}

int GfxRenderingAPIGles2::GetMaxTextureSize() {
    GLint v = 2048;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &v);
    return v;
}

void GfxRenderingAPIGles2::DisableAllAttribs() {
    for (unsigned b = 0; b < 32; b++) {
        if (mAttribMask & (1u << b)) glDisableVertexAttribArray(b);
    }
    mAttribMask = 0;
}

void GfxRenderingAPIGles2::SetAttribs(uint32_t need) {
    const uint32_t off = mAttribMask & ~need, on = need & ~mAttribMask;
    for (unsigned b = 0; (off | on) >> b; b++) {
        if (off & (1u << b)) glDisableVertexAttribArray(b);
        else if (on & (1u << b)) glEnableVertexAttribArray(b);
    }
    mAttribMask = need;
}

void GfxRenderingAPIGles2::UnloadShader(ShaderProgram* old) {
    // no GL calls: the next LoadShader turns on only the arrays it needs that are off, and off those it doesn't use
    // (the interpreter unloads and loads at every shader change, and most of the arrays are the same)
    if (old != nullptr && old == mLast) mLast = nullptr;
}

void GfxRenderingAPIGles2::LoadShader(ShaderProgram* prg) {
    mCur = prg;
    if (gNat.on > 0 && prg->uniValid) return; // (made current when Fast3D's path draws with it: DrawTriangles)
    UseShader(prg);
}

void GfxRenderingAPIGles2::UseShader(ShaderProgram* prg) {
    if (prg != mLast) {
        glUseProgram(prg->program);
        uint32_t need = 0;
        for (unsigned i = 0; i < prg->numAttribs; i++) {
            if (prg->attribLocations[i] >= 0 && prg->attribLocations[i] < 32) need |= 1u << prg->attribLocations[i];
        }
        SetAttribs(need);
        mLast = prg;
    }
    if (!prg->uniValid || prg->lastFrame != mFrameCount) {
        if (prg->frameCountLocation >= 0) glUniform1i(prg->frameCountLocation, (GLint)mFrameCount);
        prg->lastFrame = mFrameCount;
    }
    if (!prg->uniValid || prg->lastNoise != mNoiseScale) {
        if (prg->noiseScaleLocation >= 0) glUniform1f(prg->noiseScaleLocation, mNoiseScale);
        prg->lastNoise = mNoiseScale;
    }
    prg->uniValid = true;
}

static GLuint Compile(GLenum type, const std::string& src, const char* what) {
    GLuint sh = glCreateShader(type);
    const GLchar* p = src.data();
    GLint len = (GLint)src.size();
    glShaderSource(sh, 1, &p, &len);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        glGetShaderInfoLog(sh, sizeof(log) - 1, nullptr, log);
        ArmLog("shader: %s failed to compile: %s\n--- source ---\n%s\n", what, log, src.c_str());
        ArmExitNow();
    }
    return sh;
}

ShaderProgram* GfxRenderingAPIGles2::CreateAndLoadNewShader(uint64_t id0, uint64_t id1) {
    CCFeatures cc;
    gfx_cc_get_features(id0, id1, &cc);
    uint64_t t0 = ArmNowMs();
    sNumFloats = 4;
    std::string vs = BuildShader(cc, true);
    std::string fs = BuildShader(cc, false);
    GLuint v = Compile(GL_VERTEX_SHADER, vs, "vertex");
    GLuint f = Compile(GL_FRAGMENT_SHADER, fs, "fragment");
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        glGetProgramInfoLog(p, sizeof(log) - 1, nullptr, log);
        ArmLog("shader: link failed: %s\n", log);
        ArmExitNow();
    }
    glDeleteShader(v);
    glDeleteShader(f);

    ShaderProgram* prg = &mPool[std::make_pair(id0, id1)];
    size_t cnt = 0;
    auto attr = [&](const char* name, int size) {
        prg->attribLocations[cnt] = glGetAttribLocation(p, name);
        prg->attribSizes[cnt] = size;
        ++cnt;
    };
    attr("aVtxPos", 4);
    for (int i = 0; i < 2; i++) {
        if (cc.usedTextures[i]) {
            char name[32];
            snprintf(name, sizeof(name), "aTexCoord%d", i);
            attr(name, 2);
            for (int j = 0; j < 2; j++) {
                if (cc.clamp[i][j]) {
                    snprintf(name, sizeof(name), "aTexClamp%s%d", j == 0 ? "S" : "T", i);
                    attr(name, 1);
                }
            }
        }
    }
    if (cc.opt_fog) attr("aFog", 4);
    if (cc.opt_grayscale) attr("aGrayscaleColor", 4);
    prg->firstInput = (uint8_t)cnt;
    prg->inputAlpha = cc.opt_alpha;
    prg->numInputs = (uint8_t)cc.numInputs;
    for (int i = 0; i < cc.numInputs; i++) {
        char name[16];
        snprintf(name, sizeof(name), "aInput%d", i + 1);
        attr(name, cc.opt_alpha ? 4 : 3);
    }
    prg->program = p;
    prg->cc = cc;
    prg->numNative = 0;
    bool plain = cc.numInputs <= 4 && mFilter != FILTER_THREE_POINT && !(cc.opt_noise && ArmCfgInt("noise", 0) != 0);
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++)
            for (int k = 0; k < 4; k++)
                if (cc.c[i][j][k] == SHADER_NOISE || cc.c[i][j][k] == SHADER_LOD_FRAC) plain = false;
    prg->nativeOk = plain;
    prg->numInputs = cc.numInputs;
    prg->usedTextures[0] = cc.usedTextures[0];
    prg->usedTextures[1] = cc.usedTextures[1];
    prg->numFloats = (uint8_t)sNumFloats;
    prg->numAttribs = (uint8_t)cnt;
    prg->frameCountLocation = glGetUniformLocation(p, "frame_count");
    prg->noiseScaleLocation = glGetUniformLocation(p, "noise_scale");
    prg->texWidthLocation = glGetUniformLocation(p, "texture_width");
    prg->texHeightLocation = glGetUniformLocation(p, "texture_height");
    prg->texFilteringLocation = glGetUniformLocation(p, "texture_filtering");
    LoadShader(prg);
    if (cc.usedTextures[0]) glUniform1i(glGetUniformLocation(p, "uTex0"), 0);
    if (cc.usedTextures[1]) glUniform1i(glGetUniformLocation(p, "uTex1"), 1);
    sPrgIds[prg] = { (unsigned long long)id0, (unsigned long long)id1 };
    uint64_t dt = ArmNowMs() - t0;
    if (!gArmShaderWarm) {   // met in the middle of play: saved, so the next start builds it up front
        if (FILE* sf = fopen("shaders.txt", "a")) { fprintf(sf, "%016llx %016llx\n", (unsigned long long)id0, (unsigned long long)id1); fclose(sf); }
    }
    ArmLog("shader: %016llx %016llx built in %llu ms (%zu floats)\n", (unsigned long long)id0, (unsigned long long)id1,
           (unsigned long long)dt, sNumFloats);
    return prg;
}

ShaderProgram* GfxRenderingAPIGles2::LookupShader(uint64_t id0, uint64_t id1) {
    auto it = mPool.find(std::make_pair(id0, id1));
    return it == mPool.end() ? nullptr : &it->second;
}

void GfxRenderingAPIGles2::ShaderGetInfo(ShaderProgram* prg, uint8_t* numInputs, bool usedTextures[2]) {
    *numInputs = prg->numInputs;
    usedTextures[0] = prg->usedTextures[0];
    usedTextures[1] = prg->usedTextures[1];
}

void GfxRenderingAPIGles2::ClearShaderCache() {
    NativeSubmit();
    for (auto& [key, prg] : mPool)
        for (int i = 0; i < prg.numNative; i++) {
            NativeProgram* n = prg.native[i].prg;
            for (int j = i + 1; j < prg.numNative; j++) if (prg.native[j].prg == n) n = nullptr;
            if (n) { glDeleteProgram(n->program); delete n; }
        }
    DisableAllAttribs();
    for (auto& [key, prg] : mPool) glDeleteProgram(prg.program);
    mPool.clear();
    mCur = mLast = nullptr;
}

uint32_t GfxRenderingAPIGles2::NewTexture() {
    GLuint t;
    glGenTextures(1, &t);
    if (mTextures.size() < (size_t)t + 1) mTextures.resize((size_t)t + 1);
    return t;
}

void GfxRenderingAPIGles2::SelectTexture(int tile, uint32_t id) {
    // (bound when something is uploaded to it or drawn with it)
    mCurTexIds[tile] = id;
    mCurTile = (uint8_t)tile;
}

void GfxRenderingAPIGles2::BindTex(int unit, GLuint id) {
    if (mBoundTex[unit] == id) return;
    if (mActiveUnit != unit) {
        mActiveUnit = (int8_t)unit;
        glActiveTexture(GL_TEXTURE0 + unit);
    }
    mBoundTex[unit] = id;
    glBindTexture(GL_TEXTURE_2D, id);
}

// what the video log line reports: time spent inside the GL driver for texture uploads and draws
unsigned long long gArmGlTexNs, gArmGlDrawNs, gArmGlTexBytes;
unsigned gArmGlTexN, gArmGlDrawN;
unsigned long long gArmGlVertIn, gArmGlVertOut;
static inline unsigned long long GlNowNs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

void GfxRenderingAPIGles2::UploadTexture(const uint8_t* rgba, uint32_t w, uint32_t h) {
    if (!w || !h) return;
    const GLuint into = mCurTexIds[mCurTile];
    if (into < mTextures.size() && mTextures[into].usedGen == gNat.gen) NativeSubmit(); // a noted draw still reads what is there now
    BindTex(mCurTile, into);
    if (mActiveUnit != (int8_t)mCurTile) { mActiveUnit = (int8_t)mCurTile; glActiveTexture(GL_TEXTURE0 + mCurTile); }
    static const int texfmt = ArmCfgInt("texfmt", 0);   // 1: half-size uploads where nothing is lost visibly
    unsigned long long t0 = GlNowNs();
    gArmGlTexN++;
    bool done = false;
    if (texfmt) {
        static std::vector<uint16_t> tmp;
        const size_t n = (size_t)w * h;
        bool opaque = true, cutout = true;
        for (size_t i = 0; i < n && cutout; i++) {
            const uint8_t a = rgba[i * 4 + 3];
            if (a != 255) opaque = false;
            if (a != 255 && a != 0) cutout = false;
        }
        if (cutout) {
            if (tmp.size() < n) tmp.resize(n);
            if (opaque) {
                for (size_t i = 0; i < n; i++)
                    tmp[i] = (uint16_t)(((rgba[i * 4] >> 3) << 11) | ((rgba[i * 4 + 1] >> 2) << 5) | (rgba[i * 4 + 2] >> 3));
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, tmp.data());
            } else {
                for (size_t i = 0; i < n; i++)
                    tmp[i] = (uint16_t)(((rgba[i * 4] >> 3) << 11) | ((rgba[i * 4 + 1] >> 3) << 6) | ((rgba[i * 4 + 2] >> 3) << 1) | (rgba[i * 4 + 3] >> 7));
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, tmp.data());
            }
            gArmGlTexBytes += n * 2;
            done = true;
        }
    }
    if (!done) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        gArmGlTexBytes += (unsigned long long)w * h * 4;
    }
    gArmGlTexNs += GlNowNs() - t0;
    if (mTextures.size() <= mCurTexIds[mCurTile]) mTextures.resize(mCurTexIds[mCurTile] + 1);
    mTextures[mCurTexIds[mCurTile]].width = (uint16_t)w;
    mTextures[mCurTexIds[mCurTile]].height = (uint16_t)h;
    if (mTextures[into].fine) { mTextures[into].fine = 0; mTextures[into].have = 0xFE; }
}

// a finer picture (tex_hd.h) with its smaller copies: as the chip reads it, straight from its file
void GfxRenderingAPIGles2::UploadTextureFine(const HdPic& pic) {
    const GLuint into = mCurTexIds[mCurTile];
    if (into < mTextures.size() && mTextures[into].usedGen == gNat.gen) NativeSubmit();
    BindTex(mCurTile, into);
    if (mActiveUnit != (int8_t)mCurTile) { mActiveUnit = (int8_t)mCurTile; glActiveTexture(GL_TEXTURE0 + mCurTile); }
    unsigned long long t0 = GlNowNs();
    const uint8_t* p = (const uint8_t*)pic.data;
    for (int i = 0, w = pic.w, h = pic.h; i < pic.levels; i++) {
        const int n = pic.kind == HD_ETC1 ? (w + 3) / 4 * ((h + 3) / 4) * 8 : w * h * 2;
        if (pic.kind == HD_ETC1) glCompressedTexImage2D(GL_TEXTURE_2D, i, pic.format, w, h, 0, n, p);
        else glTexImage2D(GL_TEXTURE_2D, i, pic.format, w, h, 0, pic.format, pic.type, p);
        p += n;
        w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1;
    }
    gArmGlTexN++;
    gArmGlTexBytes += pic.bytes;
    gArmGlTexNs += GlNowNs() - t0;
    if (mTextures.size() <= into) mTextures.resize(into + 1);
    TextureInfoGl& t = mTextures[into];
    t.width = pic.w; t.height = pic.h;
    t.fine = pic.levels > 1 ? 2 : 1;
    t.have = 0xFE;
}

static GLint WrapMode(uint32_t v) {
    switch (v) {
        case G_TX_NOMIRROR | G_TX_CLAMP: return GL_CLAMP_TO_EDGE;
        case G_TX_MIRROR | G_TX_WRAP: return GL_MIRRORED_REPEAT;
        case G_TX_MIRROR | G_TX_CLAMP: return GL_CLAMP_TO_EDGE; // (no mirror-clamp in ES2)
        default: return GL_REPEAT;
    }
}

void GfxRenderingAPIGles2::SetSamplerParameters(int tile, bool linear, uint32_t cms, uint32_t cmt) {
    // (set in the texture object by the next draw that reads it)
    TextureInfoGl& t = mTextures[mCurTexIds[tile]];
    t.filtering = !linear ? FILTER_LINEAR : FILTER_THREE_POINT;
    t.want = (uint8_t)((linear && mFilter == FILTER_LINEAR ? 16 : 0) | (cms & 3) | (cmt & 3) << 2);
}

// a texture's filter and wrap modes; it is bound to `unit`
void GfxRenderingAPIGles2::TexParams(int unit, GLuint id, uint8_t mode) {
    TextureInfoGl& t = mTextures[id];
    if (t.have == mode || mode == 0xFF) return;
    if (mActiveUnit != unit) {
        mActiveUnit = (int8_t)unit;
        glActiveTexture(GL_TEXTURE0 + unit);
    }
    const unsigned d = t.have >= 32 ? 0xFF : t.have ^ mode;
    if (d & 16) {
        const GLint filter = mode & 16 || t.fine ? GL_LINEAR : GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, t.fine == 2 ? GL_LINEAR_MIPMAP_NEAREST : filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    }
    if (d & 3) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, WrapMode(mode & 3));
    if (d & 12) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, WrapMode(mode >> 2 & 3));
    t.have = mode;
}

void GfxRenderingAPIGles2::ApplyViewport(const int16_t vp[4], const int16_t sc[4]) {
    if (!mVpKnown || memcmp(vp, mHaveVp, sizeof(mHaveVp)) != 0) {
        memcpy(mHaveVp, vp, sizeof(mHaveVp));
        mVpKnown = true;
        glViewport(vp[0], vp[1], vp[2], vp[3]);
    }
    if (!mScKnown || memcmp(sc, mHaveSc, sizeof(mHaveSc)) != 0) {
        memcpy(mHaveSc, sc, sizeof(mHaveSc));
        mScKnown = true;
        glScissor(sc[0], sc[1], sc[2], sc[3]);
    }
}

void GfxRenderingAPIGles2::ApplyDepth(bool test, bool mask, bool decal) {
    if (mLastDepthTest < 0 || test != (bool)mLastDepthTest || mask != (bool)mLastDepthMask || (decal != (bool)mLastDecal && test)) {
        if (test || mask) {
            glEnable(GL_DEPTH_TEST);
            glDepthMask(mask ? GL_TRUE : GL_FALSE);
            glDepthFunc(test ? (decal ? GL_LEQUAL : GL_LESS) : GL_ALWAYS);
        } else {
            glDisable(GL_DEPTH_TEST);
        }
        mLastDepthTest = test;
        mLastDepthMask = mask;
    }
    if (decal != (bool)mLastDecal || mLastDecal < 0) {
        mLastDecal = decal;
        if (decal) {
            // bk.ini decalunits: how far a decal is pulled toward the camera (the 24-bit depth steps are tiny)
            static const int units = ArmCfgInt("decalunits", 8);
            glPolygonOffset(-2, (GLfloat)-units);
            glEnable(GL_POLYGON_OFFSET_FILL);
        } else {
            glPolygonOffset(0, 0);
            glDisable(GL_POLYGON_OFFSET_FILL);
        }
    }
}

void GfxRenderingAPIGles2::ApplyBlend(bool use) {
    if (mHaveBlend == (int8_t)use) return;
    mHaveBlend = use;
    if (use) glEnable(GL_BLEND); else glDisable(GL_BLEND);
}

void GfxRenderingAPIGles2::SetDepthTestAndMask(bool test, bool mask) {
    mDepthTest = test;
    mDepthMask = mask;
}

void GfxRenderingAPIGles2::SetViewport(int x, int y, int w, int h) {
    mWantVp[0] = (int16_t)x; mWantVp[1] = (int16_t)y; mWantVp[2] = (int16_t)w; mWantVp[3] = (int16_t)h; // (set by the next draw)
}

void GfxRenderingAPIGles2::SetScissor(int x, int y, int w, int h) {
    mWantSc[0] = (int16_t)x; mWantSc[1] = (int16_t)y; mWantSc[2] = (int16_t)w; mWantSc[3] = (int16_t)h;
}

void GfxRenderingAPIGles2::SetUseAlpha(bool use) {
    mBlend = use ? 1 : 0;
}

void GfxRenderingAPIGles2::SetPerDrawUniforms() {
    if (mCur->usedTextures[0] || mCur->usedTextures[1]) {
        const TextureInfoGl& t0 = mTextures[mCurTexIds[0]];
        const TextureInfoGl& t1 = mTextures[mCurTexIds[1]];
        ShaderProgram* p = mCur;
        if (p->texFilteringLocation >= 0) {
            GLint f[2] = { t0.filtering, t1.filtering };
            if (p->lastTexF[0] != f[0] || p->lastTexF[1] != f[1] || !p->texKnown) {
                glUniform1iv(p->texFilteringLocation, 2, f);
                p->lastTexF[0] = f[0]; p->lastTexF[1] = f[1];
            }
        }
        if (p->texWidthLocation >= 0) {
            GLint w[2] = { t0.width, t1.width };
            if (p->lastTexW[0] != w[0] || p->lastTexW[1] != w[1] || !p->texKnown) {
                glUniform1iv(p->texWidthLocation, 2, w);
                p->lastTexW[0] = w[0]; p->lastTexW[1] = w[1];
            }
        }
        if (p->texHeightLocation >= 0) {
            GLint h[2] = { t0.height, t1.height };
            if (p->lastTexH[0] != h[0] || p->lastTexH[1] != h[1] || !p->texKnown) {
                glUniform1iv(p->texHeightLocation, 2, h);
                p->lastTexH[0] = h[0]; p->lastTexH[1] = h[1];
            }
        }
        p->texKnown = true;
    }
}

static unsigned ArmFbSample(int w, int h) { // colour sum of a pixel left of the menu in the bound framebuffer
    unsigned char px[4] = {0,0,0,0};
    glReadPixels(w / 10, h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    return px[0] + px[1] + px[2];
}
static const uint16_t* sIdx; static size_t sIdxCount;
static int sTraceDraws = 0; // >0: log the draws made after a pause copy back
// the fill meter (the video log line "fill"): the screen's area, in triangles, drawn a frame (an overdraw of 2.0 is every pixel
// drawn twice), the triangles that cover a quarter of the screen or more, and the biggest one. A mesh or a rectangle drawn far
// larger than it needs to be shows here, as the GPU's fill is what it costs (the Mali-400 has little of it)
double gArmFillArea, gArmFillMaxTri, gArmFillBigArea;
unsigned gArmFillBig, gArmFillTris, gArmFillOtherFb;
double gArmFillFar, gArmFillNoDepth;   // of the area: the far third of the depth range (backdrops, skies), and draws with no depth test
static void MeterFill(const float* buf, size_t tris, size_t fl, bool noDepth) {
    for (size_t t = 0; t < tris; t++) {
        const float* a = buf + (t * 3) * fl;
        const float* b = a + fl;
        const float* c = b + fl;
        if (a[3] <= 0.f || b[3] <= 0.f || c[3] <= 0.f) continue;   // (behind the eye: the clipper's, not worth the meter)
        const float ax = a[0] / a[3], ay = a[1] / a[3], bx = b[0] / b[3], by = b[1] / b[3], cx = c[0] / c[3], cy = c[1] / c[3];
        double area = 0.5 * std::fabs((double)(bx - ax) * (cy - ay) - (double)(cx - ax) * (by - ay));   // of the 4.0 of the screen
        // only what lies on the screen: the triangle's box clipped to it, against the box
        const float mnx = std::min(ax, std::min(bx, cx)), mxx = std::max(ax, std::max(bx, cx));
        const float mny = std::min(ay, std::min(by, cy)), mxy = std::max(ay, std::max(by, cy));
        const float bw = mxx - mnx, bh = mxy - mny;
        if (bw <= 0.f || bh <= 0.f) continue;
        const float cw = std::max(0.f, std::min(mxx, 1.f) - std::max(mnx, -1.f));
        const float ch = std::max(0.f, std::min(mxy, 1.f) - std::max(mny, -1.f));
        area *= (double)(cw * ch) / ((double)bw * bh);
        const double frac = area / 4.0;
        gArmFillArea += frac;
        if (noDepth) gArmFillNoDepth += frac;
        if ((a[2] / a[3] + b[2] / b[3] + c[2] / c[3]) / 3.f > 0.9f) gArmFillFar += frac;
        gArmFillTris++;
        if (frac >= 0.25) { gArmFillBig++; gArmFillBigArea += frac; }
        if (frac > gArmFillMaxTri) gArmFillMaxTri = frac;
    }
}

void GfxRenderingAPIGles2::DrawTriangles(float buf[], size_t len, size_t tris) {
    NativeSubmit(); // the order
    UseShader(mCur);
    for (int u = 0; u < 2; u++) {
        if (!mCur->usedTextures[u]) continue;
        BindTex(u, mCurTexIds[u]);
        if (mCurTexIds[u] < mTextures.size()) TexParams(u, mCurTexIds[u], mTextures[mCurTexIds[u]].want);
    }
    ApplyViewport(mWantVp, mWantSc);
    ApplyBlend(mBlend > 0);
    // the interpreter's CPU triangle path (tricache) writes the colour inputs already as bytes (packcolor): a vertex is
    // its floats before the inputs, then 4 bytes for each input
    static const int emitPacked = ArmCfgInt("packcolor", 1) && ArmCfgInt("tricache", 1);
    size_t vfloats = mCur->numFloats;
    if (emitPacked && mCur->numInputs > 0) {
        size_t f0 = 0;
        for (unsigned i = 0; i < mCur->firstInput; i++) f0 += mCur->attribSizes[i];
        vfloats = f0 + mCur->numInputs;
    }
    if (mCurFb == 0) MeterFill(buf, tris, vfloats, !mDepthTest); else gArmFillOtherFb++;
    if (sTraceDraws > 0 && sTraceDraws <= 90) {
        float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f;
        const size_t fl = vfloats;
        for (size_t v = 0; v < tris * 3; v++) {
            const float* f = buf + v * fl;
            mnx = std::min(mnx, f[0] / (f[3] != 0 ? f[3] : 1)); mxx = std::max(mxx, f[0] / (f[3] != 0 ? f[3] : 1));
            mny = std::min(mny, f[1] / (f[3] != 0 ? f[3] : 1)); mxy = std::max(mxy, f[1] / (f[3] != 0 ? f[3] : 1));
        }
        ArmLog("video: trace draw %d (picture left of the menu before it: %u): %zu tris, target %d, depth test %d mask %d blend %d, textures %d%d, x %.2f..%.2f y %.2f..%.2f\n",
               sTraceDraws, ArmFbSample(mFb[mCurFb].width, mFb[mCurFb].height), tris, mCurFb, (int)mDepthTest, (int)mDepthMask, (int)mBlend, (int)mCur->usedTextures[0], (int)mCur->usedTextures[1], mnx, mxx, mny, mxy);
        sTraceDraws++;
    }
    ApplyDepth(mDepthTest, mDepthMask, mDecal);
    SetPerDrawUniforms();
    // client arrays: no buffer object to reallocate for each draw
    static const int packColor = ArmCfgInt("packcolor", 1);
    // bk.ini vbo=1: a draw's vertices go to the driver once, into a buffer object (client arrays may be copied once per attribute)
    static const int useVbo = ArmCfgInt("vbo", 0);
    auto UploadVbo = [&](const void* data, size_t bytes) {
        static GLuint bufs[16]; static unsigned next;
        unsigned long long u0 = GlNowNs();
        if (!bufs[0]) glGenBuffers(16, bufs);
        glBindBuffer(GL_ARRAY_BUFFER, bufs[next++ & 15]);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)bytes, data, GL_STREAM_DRAW);
        gArmGlDrawNs += GlNowNs() - u0;
    };
    if (packColor && mCur->numInputs > 0) {
        // the colour inputs (0..1) go to the driver as bytes: a vertex of 80 bytes becomes 44 (the driver copies it all, into memory
        // the CPU writes slowly)
        static std::vector<uint8_t> pk;
        const unsigned nf = mCur->numFloats;
        unsigned fl = 0;                                   // floats before the colour inputs
        for (unsigned i = 0; i < mCur->firstInput; i++) fl += mCur->attribSizes[i];
        const unsigned ni = mCur->numInputs, isz = mCur->inputAlpha ? 4 : 3;
        const size_t pstride = fl * 4 + ni * 4;
        const size_t nv = 3 * tris;
        if (!emitPacked && pk.size() < pstride * nv) pk.resize(pstride * nv);
        for (size_t v = 0; !emitPacked && v < nv; v++) {
            const float* s = buf + v * nf;
            uint8_t* d = pk.data() + v * pstride;
            memcpy(d, s, fl * 4);
            d += fl * 4; s += fl;
            for (unsigned k = 0; k < ni; k++) {
                for (unsigned j = 0; j < 4; j++) {
                    float x = j < isz ? s[j] : 1.0f;
                    x = x < 0.f ? 0.f : (x > 1.f ? 1.f : x);
                    d[j] = (uint8_t)(x * 255.0f + 0.5f);
                }
                d += 4; s += isz;
            }
        }
        const uint8_t* pkd = emitPacked ? (const uint8_t*)buf : pk.data();
        uintptr_t pbase = (uintptr_t)pkd;
        // bk.ini dedupe=1: a vertex shared by several triangles goes to the driver once (it copies every byte it is given,
        // into slow memory: that copy is a fifth of the CPU's samples), and the triangles name it by index
        static const int dedupe = ArmCfgInt("dedupe", 1);
        static std::vector<uint8_t> uq;
        static std::vector<uint16_t> idx;
        static uint16_t table[4096];
        static uint32_t stamp[4096], gen;
        bool indexed = false;
        size_t nu = nv;
        if (dedupe && nv <= 2048 && (pstride & 3) == 0) {
            if (uq.size() < pstride * nv) uq.resize(pstride * nv);
            if (idx.size() < nv) idx.resize(nv);
            if (++gen == 0) { memset(stamp, 0, sizeof stamp); gen = 1; }
            const size_t w = pstride / 4;
            nu = 0;
            for (size_t v = 0; v < nv; v++) {
                const uint32_t* src = (const uint32_t*)(pkd + v * pstride);
                uint32_t h = 2166136261u;
                for (size_t k = 0; k < w; k++) h = (h ^ src[k]) * 16777619u;
                h ^= h >> 15;
                unsigned slot = h & 4095;
                for (;;) {
                    if (stamp[slot] != gen) {
                        stamp[slot] = gen; table[slot] = (uint16_t)nu;
                        memcpy(uq.data() + nu * pstride, src, pstride);
                        idx[v] = (uint16_t)nu++;
                        break;
                    }
                    if (memcmp(uq.data() + (size_t)table[slot] * pstride, src, pstride) == 0) { idx[v] = table[slot]; break; }
                    slot = (slot + 1) & 4095;
                }
            }
            indexed = true;
            pbase = (uintptr_t)uq.data();
        }
        gArmGlVertIn += nv; gArmGlVertOut += nu;
        sIdx = indexed ? idx.data() : nullptr;
        sIdxCount = indexed ? nv : 0;
        if (useVbo) { UploadVbo((const void*)pbase, pstride * nu); pbase = 0; }
        size_t fpos = 0;
        for (unsigned i = 0; i < mCur->numAttribs; i++) {
            if (i < mCur->firstInput) {
                if (mCur->attribLocations[i] >= 0)
                    glVertexAttribPointer(mCur->attribLocations[i], mCur->attribSizes[i], GL_FLOAT, GL_FALSE, pstride, (const void*)(pbase + fpos * 4));
                fpos += mCur->attribSizes[i];
            } else {
                if (mCur->attribLocations[i] >= 0)
                    glVertexAttribPointer(mCur->attribLocations[i], mCur->attribSizes[i], GL_UNSIGNED_BYTE, GL_TRUE, pstride, (const void*)(pbase + fl * 4 + (i - mCur->firstInput) * 4));
            }
        }
    } else {
    sIdx = nullptr;
    const size_t stride = mCur->numFloats * sizeof(float);
    uintptr_t pbase = (uintptr_t)buf;
    if (useVbo) { UploadVbo(buf, stride * 3 * tris); pbase = 0; }
    size_t pos = 0;
    for (unsigned i = 0; i < mCur->numAttribs; i++) {
        if (mCur->attribLocations[i] >= 0) {
            glVertexAttribPointer(mCur->attribLocations[i], mCur->attribSizes[i], GL_FLOAT, GL_FALSE, stride, (const void*)(pbase + pos * 4));
        }
        pos += mCur->attribSizes[i];
    }
    }
    {
        unsigned long long t0 = GlNowNs();
        if (sIdx) glDrawElements(GL_TRIANGLES, (GLsizei)sIdxCount, GL_UNSIGNED_SHORT, sIdx);
        else glDrawArrays(GL_TRIANGLES, 0, 3 * tris);
        if (useVbo) glBindBuffer(GL_ARRAY_BUFFER, 0);
        static const int gpuprof = ArmCfgInt("gpuprof", 0);
        if (gpuprof) {   // each draw run to the end on the GPU and timed, by shader and state (slow: a diagnostic)
            glFinish();
            double ms = (GlNowNs() - t0) / 1e6;
            char key[160];
            auto it = sPrgIds.find(mCur);
            snprintf(key, sizeof key, "%016llx %016llx blend %d depth %d/%d decal %d fb %d",
                     it != sPrgIds.end() ? it->second.first : 0, it != sPrgIds.end() ? it->second.second : 0,
                     (int)mBlend, (int)mDepthTest, (int)mDepthMask, (int)mDecal, mCurFb);
            GpuProfRow& r = sGpuProf[key]; r.ms += ms; r.draws++; r.tris += tris;
            if (t0 / 1e6 - sGpuProfLast > 10000) {
                if (sGpuProfLast) {
                    std::vector<std::pair<double, std::string>> v;
                    double tot = 0;
                    for (auto& kv : sGpuProf) { v.push_back({kv.second.ms, kv.first}); tot += kv.second.ms; }
                    std::sort(v.rbegin(), v.rend());
                    ArmLog("gpuprof: 10 s, %.0f ms in all in draws:\n", tot);
                    for (size_t i = 0; i < v.size() && i < 12; i++) { auto& r2 = sGpuProf[v[i].second];
                        ArmLog("gpuprof: %6.0f ms %5u draws %7llu tris  %s\n", r2.ms, r2.draws, r2.tris, v[i].second.c_str()); }
                    sGpuProf.clear();
                }
                sGpuProfLast = t0 / 1e6;
            }
        }
        gArmGlDrawNs += GlNowNs() - t0;
        gArmGlDrawN++;
    }
    {   // bk.ini flushtris=N: hand the GPU what is queued every N triangles, so it works while the CPU builds the rest
        static int every = ArmCfgInt("flushtris", 0);
        static int sinceFlush;
        sinceFlush += (int)tris;
        if (every > 0 && sinceFlush >= every) { glFlush(); sinceFlush = 0; }
    }
}

static const char* kBlitVs = "attribute vec2 aPos; attribute vec2 aUv; varying vec2 vUv;\n"
                             "void main() { vUv = aUv; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
static const char* kBlitFs = "precision mediump float; varying vec2 vUv; uniform sampler2D uTex;\n"
                             "void main() { gl_FragColor = vec4(texture2D(uTex, vUv).rgb, 1.0); }\n";

void GfxRenderingAPIGles2::Init() {
    mFb.resize(1);
    glDepthFunc(GL_LEQUAL);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_SCISSOR_TEST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    GLuint v = Compile(GL_VERTEX_SHADER, kBlitVs, "blit vertex");
    GLuint f = Compile(GL_FRAGMENT_SHADER, kBlitFs, "blit fragment");
    mBlitProg = glCreateProgram();
    glAttachShader(mBlitProg, v);
    glAttachShader(mBlitProg, f);
    glLinkProgram(mBlitProg);
    mBlitPos = glGetAttribLocation(mBlitProg, "aPos");
    mBlitUv = glGetAttribLocation(mBlitProg, "aUv");
    mBlitTex = glGetUniformLocation(mBlitProg, "uTex");
    ArmLog("video: GL_VENDOR=%s RENDERER=%s VERSION=%s\n", (const char*)glGetString(GL_VENDOR),
           (const char*)glGetString(GL_RENDERER), (const char*)glGetString(GL_VERSION));
    static GfxRenderingAPIGles2* self;
    self = this;
    NativeSetApi(this);
    NativeInit();
    Fast::gArmPresentHook = [](uint32_t w, uint32_t h) { self->PresentToScreen(w, h); };
}

int GfxRenderingAPIGles2::CreateFramebuffer() {
    FramebufferGl fb;
    glGenTextures(1, &fb.clrbuf);
    glBindTexture(GL_TEXTURE_2D, fb.clrbuf);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    mBoundTex[mActiveUnit < 0 ? 0 : mActiveUnit] = 0;
    glGenRenderbuffers(1, &fb.rbo);
    glGenFramebuffers(1, &fb.fbo);
    mFb.push_back(fb);
    if (mTextures.size() <= fb.clrbuf) mTextures.resize(fb.clrbuf + 1);
    return (int)mFb.size() - 1;
}

static GLenum sDepthFmt = GL_DEPTH_COMPONENT24_OES;
static GLenum DepthFmt() { static int d16 = ArmCfgInt("depth16", 0); return d16 ? GL_DEPTH_COMPONENT16 : sDepthFmt; }

void GfxRenderingAPIGles2::UpdateFramebufferParameters(int id, uint32_t w, uint32_t h, uint32_t, bool invertY, bool,
                                                       bool hasDepth, bool) {
    NativeSubmit();
    FramebufferGl& fb = mFb[id];
    w = std::max(w, 1U);
    h = std::max(h, 1U);
    if (id == 0 && fb.fbo == 0) {
        // the game's screen: an off-screen picture, stretched to the display when presented (CreateFramebuffer's parts)
        glGenTextures(1, &fb.clrbuf);
        glGenRenderbuffers(1, &fb.rbo);
        glGenFramebuffers(1, &fb.fbo);
        glBindTexture(GL_TEXTURE_2D, fb.clrbuf);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (mTextures.size() <= fb.clrbuf) mTextures.resize(fb.clrbuf + 1);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fb.fbo);
    if (fb.width != w || fb.height != h) {
        // (the textures bound when the picture's size changes stay bound: the interpreter doesn't bind a texture it
        // already holds, and an unbound unit samples black: the ground went black after a resize)
        const GLuint keep[2] = { mBoundTex[0], mBoundTex[1] };
        const int8_t keepUnit = mActiveUnit;
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, fb.clrbuf);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fb.clrbuf, 0);
        glBindTexture(GL_TEXTURE_2D, keep[0]);
        for (int u = 1; u >= 0; u--) {
            glActiveTexture(GL_TEXTURE0 + u);
            glBindTexture(GL_TEXTURE_2D, keep[u]);
        }
        if (keepUnit >= 0) glActiveTexture(GL_TEXTURE0 + keepUnit);
        mActiveUnit = keepUnit;
        if (hasDepth) {
            glBindRenderbuffer(GL_RENDERBUFFER, fb.rbo);
            glRenderbufferStorage(GL_RENDERBUFFER, DepthFmt(), w, h);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
        }
    } else if (hasDepth && !fb.hasDepth) {
        glBindRenderbuffer(GL_RENDERBUFFER, fb.rbo);
        glRenderbufferStorage(GL_RENDERBUFFER, DepthFmt(), w, h);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
    }
    if (hasDepth && !fb.hasDepth) {
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, fb.rbo);
    } else if (!hasDepth && fb.hasDepth) {
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);
    }
    fb.width = w;
    fb.height = h;
    fb.hasDepth = hasDepth;
    fb.invertY = invertY;
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) {
        ArmLog("video: framebuffer %d (%ux%u) incomplete: 0x%x\n", id, w, h, st);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, mFb[mCurFb].fbo);
}

void GfxRenderingAPIGles2::StartDrawToFramebuffer(int id, float noise) {
    NativeSubmit();
    if (id >= 3 && ArmCfgInt("pausedump", 0) == 2) {
        static int n; if (n++ < 60) ArmLog("video: draw to framebuffer %d\n", id);
    }
    if (noise != 0.0f) mNoiseScale = 1.0f / noise;
    glBindFramebuffer(GL_FRAMEBUFFER, mFb[id].fbo);
    mCurFb = id;
}

void GfxRenderingAPIGles2::ClearFramebuffer(bool color, bool depth) {
    NativeSubmit();
    if (color && mCurFb >= 3 && ArmCfgInt("pausedump", 0) == 2) {
        static int n; if (n++ < 60) ArmLog("video: CLEAR COLOUR of framebuffer %d\n", mCurFb);
    }
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear((color ? GL_COLOR_BUFFER_BIT : 0) | (depth ? GL_DEPTH_BUFFER_BIT : 0));
    mLastDepthTest = -1;
    glEnable(GL_SCISSOR_TEST);
}

void GfxRenderingAPIGles2::ClearDepthRegion(int x, int y, int w, int h) {
    NativeSubmit();
    glScissor(x, y, w, h);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    // (the next draw sets its own again: everything drawn after it, the digits of the jiggy counter and other HUD text, was once
    // cut to this small region)
    mLastDepthTest = -1;
    mScKnown = false;
}

void GfxRenderingAPIGles2::SelectTextureFb(int id) {
    SelectTexture(0, mFb[id].clrbuf);
}

void GfxRenderingAPIGles2::SetTextureFilter(FilteringMode mode) {
    NativeSubmit();
    gfx_texture_cache_clear();
    // the GPU's own bilinear filter unless bk.ini filter3=1 asks for the N64's 3-point one (three texture reads a
    // texel done in the shader: far too much for the Mali-400)
    static int keep3 = ArmCfgInt("filter3", 0);
    mFilter = (mode == FILTER_THREE_POINT && !keep3) ? FILTER_LINEAR : mode;
}

// a textured rectangle with the plain shader (copies and the presentation); the caller sets the viewport
void GfxRenderingAPIGles2::DrawTexturedQuad(GLuint tex, float u0, float v0, float u1, float v1) {
    const float q[] = { -1, -1, u0, v0, 1, -1, u1, v0, -1, 1, u0, v1, 1, 1, u1, v1 };
    DisableAllAttribs();
    mLast = nullptr;
    glUseProgram(mBlitProg);
    glActiveTexture(GL_TEXTURE0);
    mActiveUnit = 0;
    glBindTexture(GL_TEXTURE_2D, tex);
    mBoundTex[0] = tex;
    glUniform1i(mBlitTex, 0);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    mLastDepthTest = -1;
    mHaveBlend = -1;
    mVpKnown = false; // (the caller's)
    glEnableVertexAttribArray(mBlitPos);
    glEnableVertexAttribArray(mBlitUv);
    glVertexAttribPointer(mBlitPos, 2, GL_FLOAT, GL_FALSE, 16, q);
    glVertexAttribPointer(mBlitUv, 2, GL_FLOAT, GL_FALSE, 16, q + 2);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(mBlitPos);
    glDisableVertexAttribArray(mBlitUv);
    // give unit 0 back to what the game's draws think is selected there (a sprite drawn next, whose texture the
    // interpreter believes is still bound, came out as this quad's picture: the egg in the pause menu)
    glBindTexture(GL_TEXTURE_2D, mCurTexIds[0]);
    mBoundTex[0] = mCurTexIds[0];
}

// bk.ini pausedump=2: save a framebuffer's picture as a ppm (for finding the pause menu glitch)
static void ArmDumpFb(const FramebufferGl& fb, const char* name) {
    GLint prev = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
    glBindFramebuffer(GL_FRAMEBUFFER, fb.fbo);
    const int w = (int)fb.width, h = (int)fb.height;
    std::vector<unsigned char> px((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    if (FILE* f = fopen(name, "wb")) {
        fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (int y = h - 1; y >= 0; y--)
            for (int x = 0; x < w; x++) fwrite(&px[((size_t)y * w + x) * 4], 1, 3, f);
        fclose(f);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
}

static unsigned ArmFbBrightest(GLuint fbo, int w, int h) {
    GLint prev = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    std::vector<unsigned char> px((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    unsigned mx = 0; for (size_t q = 0; q < px.size(); q += 4) mx = std::max<unsigned>(mx, px[q] + px[q+1] + px[q+2]);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
    return mx;
}
static int sPauseBackFrames = -1;
static int sCapFrames = -1, sCapFb = 0;
// The pause menu's frozen picture. Sampling the pause framebuffer's own texture emptied it on the Mali (it read black
// from the first copy back), so the capture also keeps a plain copy of the picture in a texture of its own
static int sPauseShadowFb = -1;
static GLuint sPauseTex = 0;
static bool sPauseTexValid = false;
static GLuint sLastScene = 0;          // the last finished frame, kept every frame while the pause picture is on
static bool sLastSceneValid = false;
static bool sPauseFrame = false;        // this frame shows the pause menu: it must not become the next frozen picture
static bool sPauseTexUnflipped = false; // rows as the game framebuffer has them (not as the pause framebuffer does)
extern "C" void ArmGlesSetPauseFb(int id) { sPauseShadowFb = id; }
static int sPauseBackSrc = 0;

void GfxRenderingAPIGles2::CopyFramebuffer(int dstId, int srcId, int sx0, int sy0, int sx1, int sy1, int dx0, int dy0,
                                           int dx1, int dy1) {
    if (dstId >= (int)mFb.size() || srcId >= (int)mFb.size()) return;
    NativeSubmit();
    const FramebufferGl& src = mFb[srcId];
    const FramebufferGl& dst = mFb[dstId];
    if (!src.width || !src.height) return;
    if (!src.invertY) {
        int temp = sy1 - sy0;
        sy1 = src.height - sy0;
        sy0 = sy1 - temp;
    }
    if (src.invertY != dst.invertY) std::swap(sy0, sy1);
    // a copy to itself can't be sampled: only the other framebuffers' pictures are copied this way
    if (srcId == dstId) return;
    if ((dstId == 0 && srcId == sPauseShadowFb) || (dstId == sPauseShadowFb && srcId == 0)) sPauseFrame = true;
    if (sCapFrames >= 0 && sCapFrames < 12 && ArmCfgInt("pausedump", 0) == 2) ArmLog("video: (frame %d after the capture) copy %d -> %d\n", sCapFrames, srcId, dstId);
    if (dstId == 0 && srcId != 0 && ArmCfgInt("pausedump", 0) == 2 && sPauseBackFrames == -1) {
        sPauseBackFrames = 0;
        sPauseBackSrc = srcId;
        ArmLog("video: pause copy back: %d -> 0 (%dx%d)\n", srcId, (int)src.width, (int)src.height);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo);
    glDisable(GL_SCISSOR_TEST);
    int vx = std::min(dx0, dx1), vy = std::min(dy0, dy1);
    glViewport(vx, vy, std::abs(dx1 - dx0), std::abs(dy1 - dy0));
    float u0 = (float)sx0 / src.width, u1 = (float)sx1 / src.width;
    float v0 = (float)sy0 / src.height, v1 = (float)sy1 / src.height;
    if (dx1 < dx0) std::swap(u0, u1);
    if (dy1 < dy0) std::swap(v0, v1);
    glDepthMask(GL_FALSE);
    static int sBackLogged = 0;
    const bool backLog = dstId == 0 && srcId == sPauseShadowFb && ArmCfgInt("pausedump", 0) == 2 && sBackLogged < 8;
    unsigned preSrc = 0, preDst = 0;
    if (backLog) { preSrc = ArmFbBrightest(src.fbo, src.width, src.height); preDst = ArmFbBrightest(dst.fbo, dst.width, dst.height); glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo); }
    if (dstId == 0 && srcId == sPauseShadowFb && sPauseTexValid && sPauseTexUnflipped) std::swap(v0, v1);
    DrawTexturedQuad((dstId == 0 && srcId == sPauseShadowFb && sPauseTexValid) ? sPauseTex : src.clrbuf, u0, v0, u1, v1);
    if (backLog) {
        unsigned postDst = ArmFbBrightest(dst.fbo, dst.width, dst.height);
        unsigned postSrc = ArmFbBrightest(src.fbo, src.width, src.height);
        ArmLog("video: copy back %d: shadow texture %s (valid %d); before: picture %u, saved %u; after: picture %u, saved %u; uv %.2f %.2f %.2f %.2f\n", sBackLogged, (sPauseTexValid ? "used" : "NOT used"), (int)sPauseTexValid, preDst, preSrc, postDst, postSrc, u0, v0, u1, v1);
        if (sBackLogged == 3 || sBackLogged == 6) { char nm[48]; snprintf(nm, sizeof nm, "pause_after_copyback%d.ppm", sBackLogged); ArmDumpFb(dst, nm); glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo); }
        sBackLogged++;
        if (sBackLogged == 5 || sBackLogged == 8) sTraceDraws = 1;
        glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo);
    }
    mLastDepthTest = -1;
    {   // bk.ini pausedump=1: say what each copy was and save the copy's picture (for finding the pause menu glitch)
        static int dump = ArmCfgInt("pausedump", 0);
        static int n;
        if (dump && dstId != 0 && n < 6) {
            ArmLog("video: copy %d: framebuffer %d (%dx%d, invertY %d) -> %d (%dx%d, invertY %d); source rect %d,%d-%d,%d; dest rect %d,%d-%d,%d\n",
                   n, srcId, src.width, src.height, (int)src.invertY, dstId, dst.width, dst.height, (int)dst.invertY,
                   sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1);
            const int w = (int)dst.width, h = (int)dst.height;
            std::vector<unsigned char> px((size_t)w * h * 4);
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            char name[64];
            snprintf(name, sizeof name, "pause_copy%d.ppm", n);
            if (FILE* f = fopen(name, "wb")) {
                fprintf(f, "P6\n%d %d\n255\n", w, h);
                for (int y = h - 1; y >= 0; y--)
                    for (int x = 0; x < w; x++) fwrite(&px[((size_t)y * w + x) * 4], 1, 3, f);
                fclose(f);
            }
            n++;
        }
    }
    if (dstId == sPauseShadowFb && srcId == 0 && dst.width && dst.height) {
        std::vector<unsigned char> px((size_t)dst.width * dst.height * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        // The picture to freeze is the last finished frame (the N64 copies the frame already in its framebuffer):
        // this frame's own drawing has just been cleared and holds only part of the screen
        if (sLastSceneValid && sLastScene) {
            std::swap(sPauseTex, sLastScene);
            sLastSceneValid = false;
            sPauseTexUnflipped = true;
        } else {
            glBindFramebuffer(GL_FRAMEBUFFER, src.fbo);
            glReadPixels(0, 0, src.width, src.height, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo);
            if (!sPauseTex) glGenTextures(1, &sPauseTex);
            glActiveTexture(GL_TEXTURE0); mActiveUnit = 0;
            glBindTexture(GL_TEXTURE_2D, sPauseTex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, dst.width, dst.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            glBindTexture(GL_TEXTURE_2D, mCurTexIds[0]);
            sPauseTexUnflipped = true;
        }
        mBoundTex[0] = mBoundTex[1] = 0;
        sPauseTexValid = true;
    }
    if (dstId >= 4 && srcId == 0 && ArmCfgInt("pausedump", 0) == 2) { sCapFrames = 0; sCapFb = dstId; }
    glBindFramebuffer(GL_FRAMEBUFFER, mFb[mCurFb].fbo);
    glEnable(GL_SCISSOR_TEST);
}

void GfxRenderingAPIGles2::PresentToScreen(uint32_t sw, uint32_t sh) {
    const FramebufferGl& fb = mFb[0];
    if (!fb.fbo) return;
    NativeSubmit();
    {   // the speed experiment (see gfx_arm_window.cpp): 16-bit depth for a while, a nearest-filter blit for a while
        static int applied = 0;
        if (applied != Fast::gArmExpPhase) {
            applied = Fast::gArmExpPhase;
            sDepthFmt = applied == 1 ? GL_DEPTH_COMPONENT16 : GL_DEPTH_COMPONENT24_OES;
            if (fb.hasDepth) {
                glBindRenderbuffer(GL_RENDERBUFFER, fb.rbo);
                glRenderbufferStorage(GL_RENDERBUFFER, sDepthFmt, fb.width, fb.height);
                glBindRenderbuffer(GL_RENDERBUFFER, 0);
            }
            glBindTexture(GL_TEXTURE_2D, fb.clrbuf);
            GLint f = applied == 2 ? GL_NEAREST : GL_LINEAR;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
            glBindTexture(GL_TEXTURE_2D, 0);
            mBoundTex[0] = mBoundTex[1] = 0;
        }
    }
    if (sTraceDraws > 0) { static int tn; char nm[48]; snprintf(nm, sizeof nm, "pause_end_of_frame%d.ppm", tn++); ArmDumpFb(mFb[0], nm); ArmLog("video: trace ends (%d draws)\n", sTraceDraws - 1); sTraceDraws = 0; }
    if (sCapFrames >= 0) {
        if (sCapFrames < 12) {
            GLint prev = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
            const FramebufferGl& cf = mFb[sCapFb];
            glBindFramebuffer(GL_FRAMEBUFFER, cf.fbo);
            std::vector<unsigned char> px((size_t)cf.width * cf.height * 4);
            glReadPixels(0, 0, cf.width, cf.height, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            unsigned mx = 0; for (size_t q = 0; q < px.size(); q += 4) mx = std::max<unsigned>(mx, px[q] + px[q+1] + px[q+2]);
            glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
            ArmLog("video: after the capture, frame %d: framebuffer %d brightest %u, game picture %u (current target %d)\n", sCapFrames, sCapFb, mx, ArmFbBrightest(mFb[0].fbo, mFb[0].width, mFb[0].height), mCurFb);
        }
        sCapFrames++;
    }
    if (sPauseBackFrames >= 0) {
        if (++sPauseBackFrames >= 100) sPauseBackFrames = -1;
        if (sPauseBackFrames == 1 || sPauseBackFrames == 3 || sPauseBackFrames == 40) {
            for (size_t k = 3; k < mFb.size(); k++) {
                if (!mFb[k].fbo || !mFb[k].width) continue;
                GLint prev = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
                glBindFramebuffer(GL_FRAMEBUFFER, mFb[k].fbo);
                std::vector<unsigned char> px((size_t)mFb[k].width * mFb[k].height * 4);
                glReadPixels(0, 0, mFb[k].width, mFb[k].height, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
                unsigned mx = 0; for (size_t q = 0; q < px.size(); q += 4) mx = std::max<unsigned>(mx, px[q] + px[q+1] + px[q+2]);
                glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
                ArmLog("video: pause frame %d: framebuffer %zu (%ux%u) brightest pixel sum %u\n", sPauseBackFrames, k, mFb[k].width, mFb[k].height, mx);
            }
        }
        if (sPauseBackFrames == 3 || sPauseBackFrames == 40) {
            char nm[64];
            snprintf(nm, sizeof nm, "pause_screen%d.ppm", sPauseBackFrames);
            ArmDumpFb(mFb[0], nm);
            snprintf(nm, sizeof nm, "pause_saved%d.ppm", sPauseBackFrames);
            ArmDumpFb(mFb[sPauseBackSrc], nm);
        }
    }
    static const int keepScene = ArmCfgInt("pausebg", 1);
    // the copy of the finished picture makes the GPU draw the frame out early (a few ms), so it is only taken
    // around a press of Start (pausebg=2 takes it every frame)
    bool wantCopy = keepScene == 2 || gArmStartHint > 0;
    if (gArmStartHint > 0) gArmStartHint = gArmStartHint - 1;
    if (keepScene && wantCopy && fb.width && fb.height && !sPauseFrame) {
        if (!sLastScene) {
            glGenTextures(1, &sLastScene);
            glActiveTexture(GL_TEXTURE0); mActiveUnit = 0;
            glBindTexture(GL_TEXTURE_2D, sLastScene);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, fb.width, fb.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, fb.fbo);
        glActiveTexture(GL_TEXTURE0); mActiveUnit = 0;
        glBindTexture(GL_TEXTURE_2D, sLastScene);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, fb.width, fb.height);
        glBindTexture(GL_TEXTURE_2D, mCurTexIds[0]);
        mBoundTex[0] = mCurTexIds[0];
        sLastSceneValid = true;
    }
    sPauseFrame = false;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, sw, sh);
    glDepthMask(GL_FALSE);
    DrawTexturedQuad(fb.clrbuf, 0, 0, 1, 1);
    mLastDepthTest = -1;
    glEnable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, mFb[mCurFb].fbo);
}

void GfxRenderingAPIGles2::ReadFramebufferToCPU(int id, uint32_t w, uint32_t h, uint16_t* out) {
    if (id >= (int)mFb.size()) return;
    NativeSubmit();
    glBindFramebuffer(GL_FRAMEBUFFER, mFb[id].fbo);
    std::vector<uint8_t> px((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    for (uint32_t i = 0; i < w * h; i++) {
        uint8_t r = (px[i * 4 + 0] >> 3) & 0x1F, g = (px[i * 4 + 1] >> 3) & 0x1F, b = (px[i * 4 + 2] >> 3) & 0x1F;
        out[i] = (r << 11) | (g << 6) | (b << 1) | (px[i * 4 + 3] ? 1 : 0);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, mFb[mCurFb].fbo);
}

// ES2 can't read the depth buffer back: every point reads as the far plane
std::unordered_map<std::pair<float, float>, uint16_t, hash_pair_ff>
GfxRenderingAPIGles2::GetPixelDepth(int, const std::set<std::pair<float, float>>& coordinates) {
    std::unordered_map<std::pair<float, float>, uint16_t, hash_pair_ff> res;
    for (const auto& c : coordinates) res.emplace(c, 0xFFFC);
    return res;
}


// ------------------------------------------------------------------------------------------------ the native path (native_draw.h)
NativeDraw gNat = { nullptr, nullptr, 0, 0, 1, -1, 0, 0 };
static GfxRenderingAPIGles2* sNatApi;
struct NativeRecord {
    NativeState s;
    uint32_t hash, count; // (count: its indices, once a later run went to it)
    bool any;             // solid, tested against the depth and written to it: where it comes among the like doesn't show
};
// a run of triangles as the list gave them, and the draw they go to
struct NativeRun {
    uint32_t first, rec;
};
static std::vector<NativeRun> sNatRun;
static std::vector<uint16_t> sNatOrder;
static bool sNatMerged;
static std::vector<NativeRecord> sNatRec;
unsigned gArmNatSubmits, gArmNatDraws, gArmNatTris, gArmNatVerts;
unsigned long long gArmNatNs;
unsigned gArmNatCut[6];

void NativeInit() {
    if (gNat.on >= 0) return;
    gNat.on = ArmCfgInt("native", 1) != 0;
    if (!gNat.on) return;
    gNat.verts = (NativeVtx*)malloc(sizeof(NativeVtx) * NativeDraw::kMaxVerts);
    gNat.idx = (uint16_t*)malloc(sizeof(uint16_t) * NativeDraw::kMaxIndices);
    sNatRec.reserve(512);
    ArmLog("video: the native drawing path is on (bk.ini native=0 for Fast3D's)\n");
}

void NativeSetState(const NativeState& s) {
    auto used = [&s] {
        for (int u = 0; u < 2; u++) if (s.tex[u] < sNatApi->mTextures.size()) sNatApi->mTextures[s.tex[u]].usedGen = gNat.gen;
    };
    uint32_t h = 2166136261u;
    const uint32_t* w = (const uint32_t*)&s;
    for (size_t i = 0; i < sizeof(s) / 4; i++) h = (h ^ w[i]) * 16777619u;
    if (!sNatRun.empty()) {
        const NativeRecord& l = sNatRec[sNatRun.back().rec];
        if (l.hash == h && memcmp(&l.s, &s, sizeof(s)) == 0) return;
        if (sNatRun.back().first == gNat.ni) { // nothing drawn in it (every triangle culled)
            if (sNatRun.back().rec == sNatRec.size() - 1 && l.count == 0) sNatRec.pop_back();
            sNatRun.pop_back();
        }
    }
    static const int sort = ArmCfgInt("sortdraws", 1);
    const bool any = sort && (s.depth & 7) == 3 && !(s.blend & 1);
    if (any) {
        // the same draw earlier, with only draws of this kind since: its triangles go to it
        for (size_t i = sNatRec.size(); i-- > 0 && sNatRec[i].any;) {
            NativeRecord& r = sNatRec[i];
            if (r.hash == h && memcmp(&r.s, &s, sizeof(s)) == 0) {
                r.count = 1;
                sNatRun.push_back({ gNat.ni, (uint32_t)i });
                sNatMerged = true;
                return;
            }
        }
    }
    if (!sNatRec.empty()) { // what cut the draw, for the log
        const NativeState& l = sNatRec.back().s;
        gArmNatCut[l.tex[0] != s.tex[0] || l.tex[1] != s.tex[1] ? 0 : l.prg != s.prg ? 1 : l.depth != s.depth || l.blend != s.blend ? 2
                   : memcmp(l.vp, s.vp, 16) != 0 ? 3 : memcmp(l.st, s.st, 64) != 0 || memcmp(l.texMode, s.texMode, 2) != 0 ? 4 : 5]++;
    }
    sNatRun.push_back({ gNat.ni, (uint32_t)sNatRec.size() });
    sNatRec.push_back({ s, h, 0, any });
    used();
}

void NativeSubmit() {
    if (gNat.ni != 0) sNatApi->DrawNative();
    if (gNat.nv != 0 || !sNatRec.empty()) {
        sNatRec.clear();
        sNatRun.clear();
        sNatMerged = false;
        gNat.nv = gNat.ni = 0;
        gNat.gen++;
    }
}

void NativeRoom() {
    const NativeState s = sNatRec[sNatRun.back().rec].s;
    NativeSubmit();
    NativeSetState(s);
}

NativeProgram* NativeProgramFor(ShaderProgram* prg, unsigned& kinds) {
    if (!prg->nativeOk) return nullptr;
    for (int i = 0; i < prg->numNative; i++)
        if (prg->native[i].kinds == kinds) { kinds = prg->native[i].prg->kinds; return prg->native[i].prg; }
    if (prg->numNative >= 24) return nullptr;
    auto add = [prg](unsigned k, NativeProgram* n) {
        prg->native[prg->numNative].kinds = k;
        prg->native[prg->numNative++].prg = n;
        return n;
    };
    if (gArmShaderWarm) return add(kinds, sNatApi->BuildNative(prg, kinds));
    // met in the middle of play: saved, so the next start builds it up front
    auto it = sPrgIds.find(prg);
    if (it != sPrgIds.end())
        if (FILE* sf = fopen("nshaders.txt", "a")) { fprintf(sf, "%016llx %016llx %x\n", it->second.first, it->second.second, kinds); fclose(sf); }
    unsigned any = kinds; // 0 and 1 as constants
    for (int f = 0; f < 16; f += 2) if ((kinds >> f & 3) >= NK_ZERO) any &= ~(3u << f);
    const unsigned asked = kinds;
    kinds = any;
    for (int i = 0; i < prg->numNative; i++)
        if (prg->native[i].kinds == any) return add(asked, prg->native[i].prg);
    NativeProgram* n = add(any, sNatApi->BuildNative(prg, any));
    return asked == any || prg->numNative >= 24 ? n : add(asked, n);
}

// The native path's pixel shader, written out from the combiner's own formula, (a - b) * c + d a cycle, with what is known to be 0 or 1 folded
// away: the game's usual material, two cycles that mix a constant into the texture by a constant 1 and multiply by the shade, comes to
// texture * colour, which the Mali does in one instruction. Fast3D's shader did all of it for every pixel.
namespace {
struct Val {
    std::string s;
    int k; // 0 or 1: that, whatever the pixel; -1: s
};
Val Mul(const Val& a, const Val& b) {
    if (a.k == 0 || b.k == 0) return { "", 0 };
    if (a.k == 1) return b;
    if (b.k == 1) return a;
    return { a.s + " * " + b.s, -1 };
}
std::string Text(const Val& v, bool rgb) { return v.k >= 0 ? (rgb ? (v.k ? "vec3(1.0)" : "vec3(0.0)") : (v.k ? "1.0" : "0.0")) : v.s; }
bool Same(const Val& a, const Val& b) { return a.k == b.k && (a.k >= 0 || a.s == b.s); }
// `over`: it can leave 0..1
Val Cycle(const Val& a, const Val& b, const Val& c, const Val& d, bool rgb, bool& over) {
    if (c.k == 0 || Same(a, b)) return d;
    if (Same(b, d)) { // from b to a, by c
        if (c.k == 1) return a;
        if (b.k == 0) return Mul(a, c);
        return { "mix(" + Text(b, rgb) + ", " + Text(a, rgb) + ", " + Text(c, false) + ")", -1 };
    }
    if (b.k == 0) {
        const Val m = Mul(a, c);
        if (d.k == 0 || m.k == 0) return d.k == 0 ? m : d;
        over = true;
        return { "(" + Text(m, rgb) + " + " + Text(d, rgb) + ")", -1 };
    }
    over = true;
    std::string t = "(" + Text(a, rgb) + " - " + Text(b, rgb) + ")";
    if (c.k != 1) t += " * " + Text(c, false);
    if (d.k != 0) t += " + " + Text(d, rgb);
    return { "(" + t + ")", -1 };
}
} // namespace

NativeProgram* GfxRenderingAPIGles2::BuildNative(ShaderProgram* sp, unsigned kinds) {
    const CCFeatures& cc = sp->cc;
    const uint64_t t0 = ArmNowMs();
    auto kind = [kinds](int input, bool alpha) { return kinds >> (4 * input + (alpha ? 2 : 0)) & 3; };
    // an operand. `mul`: it is the multiplier, where a single number will do for the three colours
    auto item = [&](int it, bool alpha, bool first, bool mul) -> Val {
        const char *t = first ? "t0" : "t1", *o = first ? "t1" : "t0"; // (the second cycle sees them the other way round)
        auto one = [&](const std::string& x) -> Val { return { alpha || mul ? x : "vec3(" + x + ")", -1 }; };
        switch (it) {
            case SHADER_1: return { "", 1 };
            case SHADER_INPUT_1: case SHADER_INPUT_2: case SHADER_INPUT_3: case SHADER_INPUT_4: {
                const int j = it - SHADER_INPUT_1;
                const unsigned k = kind(j, alpha);
                if (k == NK_ZERO) return { "", 0 };
                if (k == NK_ONE) return { "", 1 };
                if (k == NK_SHADE) return { alpha ? "vCol.a" : "vCol.rgb", -1 };
                return { "uIn" + std::to_string(j + 1) + (alpha ? ".a" : ".rgb"), -1 };
            }
            case SHADER_TEXEL0: return { std::string(t) + (alpha ? ".a" : ".rgb"), -1 };
            case SHADER_TEXEL1: return { std::string(o) + (alpha ? ".a" : ".rgb"), -1 };
            case SHADER_TEXEL0A: return one(std::string(t) + ".a");
            case SHADER_TEXEL1A: return one(std::string(o) + ".a");
            case SHADER_COMBINED: return { alpha ? "a" : "r", -1 };
            default: return { "", 0 };
        }
    };
    bool overC = false, overA = false;
    std::string body;
    Val r = { "", 0 }, a = { "", 1 };
    for (int c = 0; c < (cc.opt_2cyc ? 2 : 1); c++) {
        const Val lastR = r, lastA = a;
        auto get = [&](bool alpha, int i) -> Val {
            const int it = cc.c[c][alpha][i];
            if (it == SHADER_COMBINED) return alpha ? lastA : lastR;
            return item(it, alpha, c == 0, i == 2);
        };
        const Val nr = Cycle(get(false, 0), get(false, 1), get(false, 2), get(false, 3), true, overC);
        const Val na = cc.opt_alpha ? Cycle(get(true, 0), get(true, 1), get(true, 2), get(true, 3), false, overA) : Val{ "", 1 };
        r = nr;
        a = na;
        if (c == 0 && cc.opt_2cyc) { // (named, when the second cycle has more than one use for it)
            if (r.k < 0 && r.s.size() > 12) { body += " vec3 r1 = " + r.s + ";\n"; r.s = "r1"; }
            if (a.k < 0 && a.s.size() > 12) { body += " float a1 = " + a.s + ";\n"; a.s = "a1"; }
        }
    }
    body += " vec3 r = " + Text(r, true) + ";\n float a = " + Text(a, false) + ";\n";
    if (overC) body += " r = clamp(r, 0.0, 1.0);\n";
    if (overA) body += " a = clamp(a, 0.0, 1.0);\n";
    if (cc.opt_fog) body += kinds & NK_FOG ? " r = mix(r, uFog.rgb, vCol.a);\n" : " r = mix(r, uFog.rgb, uFog.a);\n";
    if (cc.opt_alpha && cc.opt_texture_edge) body += " if (a > 0.19) a = 1.0; else discard;\n";
    if (cc.opt_grayscale) body += " r = mix(r, uGray.rgb * ((r.r + r.g + r.b) / 3.0), uGray.a);\n";
    if (cc.opt_alpha && cc.opt_alpha_threshold) body += " if (a < 8.0 / 256.0) discard;\n";
    if (cc.opt_alpha && cc.opt_invisible) body += " a = 0.0;\n";
    body += cc.opt_alpha ? " gl_FragColor = vec4(r, a);\n" : " gl_FragColor = vec4(r, 1.0);\n";

    std::string vs = "#version 100\nprecision highp float;\nattribute vec4 aPos;\nattribute vec2 aUv;\nattribute vec4 aCol;\nuniform float uY;\n";
    std::string vm = "void main() {\n gl_Position = vec4(aPos.x, aPos.y * uY, aPos.zw);\n";
    std::string fs = "#version 100\n#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n";
    std::string reads;
    auto has = [&body](const char* w) { return body.find(w) != std::string::npos; };
    for (int t = 0; t < 2; t++) {
        const std::string n = std::to_string(t);
        if (!has(("t" + n + ".").c_str())) continue; // (Fast3D's shader reads a texture whose colour then goes nowhere)
        vs += "uniform vec4 uSt" + n + ";\nvarying vec2 vUv" + n + ";\n";
        vm += " vUv" + n + " = aUv * uSt" + n + ".xy + uSt" + n + ".zw;\n";
        fs += "uniform sampler2D uTex" + n + ";\nvarying vec2 vUv" + n + ";\n";
        if (cc.clamp[t][0] || cc.clamp[t][1]) {
            fs += "uniform vec4 uCl" + n + ";\n";
            reads += " vec4 t" + n + " = texture2D(uTex" + n + ", clamp(vUv" + n + ", uCl" + n + ".xy, uCl" + n + ".zw));\n";
        } else {
            reads += " vec4 t" + n + " = texture2D(uTex" + n + ", vUv" + n + ");\n";
        }
    }
    for (int j = 1; j <= 4; j++) {
        const std::string n = "uIn" + std::to_string(j);
        if (has((n + ".").c_str())) fs += "uniform vec4 " + n + ";\n";
    }
    if (cc.opt_fog) fs += "uniform vec4 uFog;\n";
    if (cc.opt_grayscale) fs += "uniform vec4 uGray;\n";
    if (has("vCol")) {
        vs += "varying vec4 vCol;\n";
        vm += " vCol = aCol;\n";
        fs += "varying vec4 vCol;\n";
    }
    vs += vm + "}\n";
    fs += "void main() {\n" + reads + body + "}\n";
    const GLuint v = Compile(GL_VERTEX_SHADER, vs, "native vertex"), f = Compile(GL_FRAGMENT_SHADER, fs, "native fragment");
    const GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glBindAttribLocation(p, 0, "aPos");
    glBindAttribLocation(p, 1, "aUv");
    glBindAttribLocation(p, 2, "aCol");
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        glGetProgramInfoLog(p, sizeof(log) - 1, nullptr, log);
        ArmLog("shader: native link failed: %s\n", log);
        ArmExitNow();
    }
    glDeleteShader(v);
    glDeleteShader(f);
    NativeProgram* n = new NativeProgram{};
    n->program = p;
    n->kinds = kinds;
    n->uY = glGetUniformLocation(p, "uY");
    n->uFog = glGetUniformLocation(p, "uFog");
    n->uGray = glGetUniformLocation(p, "uGray");
    for (int t = 0; t < 2; t++) {
        const std::string i = std::to_string(t);
        n->uSt[t] = glGetUniformLocation(p, ("uSt" + i).c_str());
        n->uCl[t] = glGetUniformLocation(p, ("uCl" + i).c_str());
    }
    for (int j = 0; j < 4; j++) n->uIn[j] = glGetUniformLocation(p, ("uIn" + std::to_string(j + 1)).c_str());
    glUseProgram(p);
    mLast = nullptr;
    for (int t = 0; t < 2; t++) {
        const GLint l = glGetUniformLocation(p, t ? "uTex1" : "uTex0");
        if (l >= 0) glUniform1i(l, t);
    }
    unsigned long long id0 = 0, id1 = 0;
    auto it = sPrgIds.find(sp);
    if (it != sPrgIds.end()) { id0 = it->second.first; id1 = it->second.second; }
    if (getenv("BK_SHADERDUMP")) fprintf(stderr, "=== %llx %llx %x\n%s\n---\n%s\n", id0, id1, kinds, vs.c_str(), fs.c_str());
    ArmLog("shader: native %016llx %016llx %03x built in %llu ms\n", id0, id1, kinds, (unsigned long long)(ArmNowMs() - t0));
    return n;
}

void GfxRenderingAPIGles2::DrawNative() {
    const unsigned long long t0 = GlNowNs();
    static GLuint vb[8], ib[8];
    static unsigned next;
    if (!vb[0]) { glGenBuffers(8, vb); glGenBuffers(8, ib); }
    const unsigned k = next++ & 7;
    // each draw's indices, its runs one after the other (as they are when no run went to an earlier draw)
    const uint16_t* idx = gNat.idx;
    const size_t runs = sNatRun.size();
    auto runEnd = [&](size_t i) { return i + 1 < runs ? sNatRun[i + 1].first : gNat.ni; };
    for (NativeRecord& r : sNatRec) r.count = 0;
    for (size_t i = 0; i < runs; i++) sNatRec[sNatRun[i].rec].count += runEnd(i) - sNatRun[i].first;
    if (sNatMerged) {
        static std::vector<uint32_t> at;
        at.resize(sNatRec.size());
        uint32_t n = 0;
        for (size_t i = 0; i < sNatRec.size(); i++) { at[i] = n; n += sNatRec[i].count; }
        if (sNatOrder.size() < gNat.ni) sNatOrder.resize(gNat.ni);
        for (size_t i = 0; i < runs; i++) {
            const uint32_t c = runEnd(i) - sNatRun[i].first;
            memcpy(&sNatOrder[at[sNatRun[i].rec]], &gNat.idx[sNatRun[i].first], c * 2);
            at[sNatRun[i].rec] += c;
        }
        idx = sNatOrder.data();
    }
    glBindBuffer(GL_ARRAY_BUFFER, vb[k]);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(gNat.nv * sizeof(NativeVtx)), gNat.verts, GL_STREAM_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib[k]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(gNat.ni * 2), idx, GL_STREAM_DRAW);
    SetAttribs(7);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(NativeVtx), (const void*)offsetof(NativeVtx, x));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(NativeVtx), (const void*)offsetof(NativeVtx, u));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(NativeVtx), (const void*)offsetof(NativeVtx, c));
    const NativeProgram* cur = nullptr;
    auto vec4 = [](GLint loc, float* have, const float* want) {
        if (loc >= 0 && memcmp(have, want, 16) != 0) {
            memcpy(have, want, 16);
            glUniform4fv(loc, 1, want);
        }
    };
    static const char* dump = getenv("BK_DRAWDUMP"); // for tests: this submit's draws, listed
    static int submits;
    if (dump && ++submits == atoi(dump))
        for (const NativeRecord& r : sNatRec)
            ArmLog("draw: %3u tris prg %p tex %u(%dx%d mode %x) %u depth %x blend %x any %d st %.4f %.4f %.4f %.4f in %.2f %.2f %.2f %.2f / %.2f %.2f %.2f %.2f\n", r.count / 3, (void*)r.s.prg, r.s.tex[0], mTextures[r.s.tex[0]].width,
                   mTextures[r.s.tex[0]].height, r.s.texMode[0], r.s.tex[1], r.s.depth, r.s.blend, r.any, r.s.st[0][0], r.s.st[0][1], r.s.st[0][2], r.s.st[0][3], r.s.in[0][0], r.s.in[0][1], r.s.in[0][2], r.s.in[0][3], r.s.in[1][0], r.s.in[1][1], r.s.in[1][2], r.s.in[1][3]);
    uint32_t first = 0;
    for (const NativeRecord& r : sNatRec) {
        if (r.count == 0) continue;
        const NativeState& s = r.s;
        NativeProgram* p = s.prg;
        if (p != cur) {
            cur = p;
            glUseProgram(p->program);
        }
        if (!p->known) {
            p->known = true;
            memset(&p->hY, 0x7F, sizeof(NativeProgram) - offsetof(NativeProgram, hY) - sizeof(p->known) - 3);
            p->hY = 0.0f;
        }
        const float y = s.blend & 2 ? -1.0f : 1.0f;
        if (p->hY != y) { p->hY = y; glUniform1f(p->uY, y); }
        for (int t = 0; t < 2; t++) {
            if (p->uSt[t] < 0) continue;
            BindTex(t, s.tex[t]);
            if (s.tex[t] < mTextures.size()) TexParams(t, s.tex[t], s.texMode[t]);
            vec4(p->uSt[t], p->hSt[t], s.st[t]);
            vec4(p->uCl[t], p->hCl[t], s.cl[t]);
        }
        for (int j = 0; j < 4; j++) vec4(p->uIn[j], p->hIn[j], s.in[j]);
        vec4(p->uFog, p->hFog, s.fog);
        vec4(p->uGray, p->hGray, s.gray);
        ApplyViewport(s.vp, s.sc);
        ApplyBlend(s.blend & 1);
        ApplyDepth(s.depth & 1, s.depth & 2, s.depth & 4);
        glDrawElements(GL_TRIANGLES, (GLsizei)r.count, GL_UNSIGNED_SHORT, (const void*)(uintptr_t)(first * 2));
        first += r.count;
        gArmNatDraws++;
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    mLast = nullptr; // (Fast3D's path makes its program current again)
    gArmNatSubmits++;
    gArmNatTris += gNat.ni / 3;
    gArmNatVerts += gNat.nv;
    gArmNatNs += GlNowNs() - t0;
}

void NativeSetApi(GfxRenderingAPIGles2* api) { sNatApi = api; }

} // namespace Fast
