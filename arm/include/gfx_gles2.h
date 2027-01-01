#pragma once
// The console's renderer: Fast3D on OpenGL ES 2.0 (the Mali-400): arm/src/gfx_gles2.cpp. The game's screen
// (framebuffer 0) is an off-screen RenderW x RenderH picture, stretched to the display when presented.
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <map>
#include <vector>
#include <string>
#include <string.h>

#include "fast/backends/gfx_rendering_api.h"
#include "fast/interpreter.h"
#include "native_draw.h"

namespace Fast {
struct ShaderProgram {
    GLuint program;
    uint8_t numInputs;
    uint8_t firstInput;   // index of the first colour input among the attributes
    bool inputAlpha;
    bool usedTextures[2];
    uint8_t numFloats;
    GLint attribLocations[16];
    uint8_t attribSizes[16];
    uint8_t numAttribs;
    GLint frameCountLocation, noiseScaleLocation, texWidthLocation, texHeightLocation, texFilteringLocation;
    // what the program's uniforms last held (they stay in the program): a draw sends only what changed
    bool uniValid, texKnown;
    unsigned lastFrame;
    float lastNoise;
    GLint lastTexF[2], lastTexW[2], lastTexH[2];
    CCFeatures cc;
    bool nativeOk;                  // the native path can draw it
    struct { uint32_t kinds; NativeProgram* prg; } native[24]; // (two can be the same program)
    uint8_t numNative;
};

// a combiner's program for the native path (native_draw.h): the vertices as they are, the rest constants
struct NativeProgram {
    GLuint program;
    uint32_t kinds;
    GLint uY, uSt[2], uCl[2], uIn[4], uFog, uGray;
    // what the uniforms hold (they stay in the program): only what changed is sent
    float hY, hSt[2][4], hCl[2][4], hIn[4][4], hFog[4], hGray[4];
    bool known;
};

struct FramebufferGl {
    uint32_t width = 0, height = 0;
    bool hasDepth = false;
    bool invertY = false;
    GLuint fbo = 0, clrbuf = 0, rbo = 0;
};

struct TextureInfoGl {
    uint16_t width = 0, height = 0;
    uint16_t filtering = 0;
    uint8_t want = 0xFF, have = 0xFE; // filter and wrap modes (as NativeState::texMode): asked for, and set in the texture object
    uint8_t fine = 0;                 // a finer picture: always smoothed; 2: with its smaller copies
    uint32_t usedGen = 0;             // the last of gNat's buffers with a draw that reads it
};

class GfxRenderingAPIGles2 final : public GfxRenderingAPI {
  public:
    ~GfxRenderingAPIGles2() override = default;
    const char* GetName() override { return "OpenGL ES 2"; }
    int GetMaxTextureSize() override;
    GfxClipParameters GetClipParameters() override { return { false, mFb[mCurFb].invertY }; }
    void UnloadShader(ShaderProgram* oldPrg) override;
    void LoadShader(ShaderProgram* newPrg) override;
    void UseShader(ShaderProgram* prg);
    ShaderProgram* CreateAndLoadNewShader(uint64_t id0, uint64_t id1) override;
    ShaderProgram* LookupShader(uint64_t id0, uint64_t id1) override;
    void ShaderGetInfo(ShaderProgram* prg, uint8_t* numInputs, bool usedTextures[2]) override;
    void ClearShaderCache() override;
    uint32_t NewTexture() override;
    void SelectTexture(int tile, uint32_t textureId) override;
    void UploadTexture(const uint8_t* rgba32Buf, uint32_t width, uint32_t height) override;
    void UploadTextureFine(const ::HdPic& pic) override;
    void SetSamplerParameters(int sampler, bool linear_filter, uint32_t cms, uint32_t cmt) override;
    void SetDepthTestAndMask(bool depth_test, bool z_upd) override;
    void SetCurrentPrimDepth(float depth) override {}
    void SetZmodeDecal(bool decal) override { mDecal = decal; }
    void SetViewport(int x, int y, int width, int height) override;
    void SetScissor(int x, int y, int width, int height) override;
    void SetUseAlpha(bool useAlpha) override;
    void DrawTriangles(float buf_vbo[], size_t buf_vbo_len, size_t buf_vbo_num_tris) override;
    void Init() override;
    void OnResize() override {}
    void StartFrame() override { mFrameCount++; }
    void EndFrame() override { NativeSubmit(); glFlush(); }
    void FinishRender() override {}
    int CreateFramebuffer() override;
    void UpdateFramebufferParameters(int fb_id, uint32_t width, uint32_t height, uint32_t msaa_level,
                                     bool opengl_invertY, bool render_target, bool has_depth_buffer,
                                     bool can_extract_depth) override;
    void StartDrawToFramebuffer(int fbId, float noiseScale) override;
    void CopyFramebuffer(int fbDstId, int fbSrcId, int srcX0, int srcY0, int srcX1, int srcY1, int dstX0, int dstY0,
                         int dstX1, int dstY1) override;
    void ClearFramebuffer(bool color, bool depth) override;
    void ClearDepthRegion(int x, int y, int w, int h) override;
    void ReadFramebufferToCPU(int fbId, uint32_t width, uint32_t height, uint16_t* rgba16Buf) override;
    void ResolveMSAAColorBuffer(int, int) override {}
    std::unordered_map<std::pair<float, float>, uint16_t, hash_pair_ff>
    GetPixelDepth(int fb_id, const std::set<std::pair<float, float>>& coordinates) override;
    void* GetFramebufferTextureId(int fbId) override { return (void*)(uintptr_t)mFb[fbId].clrbuf; }
    void SelectTextureFb(int fbId) override;
    void DeleteTexture(uint32_t texId) override {
        if (texId < mTextures.size() && mTextures[texId].usedGen == gNat.gen) NativeSubmit();
        // the driver unbinds a deleted texture; the records of what is bound must follow, or the id (handed out again by
        // glGenTextures) is taken for still bound, the new picture is uploaded to whatever is bound, and the draws
        // sample another texture or none: wrong, magnified and black textures after a level's textures were cleared
        glDeleteTextures(1, &texId);
        for (GLuint& b : mBoundTex) if (b == texId) b = 0;
        for (GLuint& c : mCurTexIds) if (c == texId) c = 0;
        if (texId < mTextures.size()) mTextures[texId] = TextureInfoGl();
    }
    void SetTextureFilter(FilteringMode mode) override;
    FilteringMode GetTextureFilter() override { return mFilter; }
    void SetSrgbMode() override {}
    ImTextureID GetTextureById(int id) override { return reinterpret_cast<ImTextureID>(id); }

    void PresentToScreen(uint32_t screenW, uint32_t screenH);
    NativeProgram* BuildNative(ShaderProgram* prg, unsigned kinds);
    void DrawNative();
    bool ReadsTex(const NativeProgram* p, int unit) const { return p->uSt[unit] >= 0; }
    uint32_t CurTex(int unit) const { return mCurTexIds[unit]; }
    float TexW(uint32_t id) const { return id < mTextures.size() ? mTextures[id].width : 0; }
    float TexH(uint32_t id) const { return id < mTextures.size() ? mTextures[id].height : 0; }
    void WantedArea(int16_t vp[4], int16_t sc[4]) const { memcpy(vp, mWantVp, 8); memcpy(sc, mWantSc, 8); }
    uint8_t TexMode(uint32_t id) const { return id < mTextures.size() ? mTextures[id].want : 0; }

  private:
    std::string BuildShader(const CCFeatures& cc, bool vertex);
    void BindTex(int unit, GLuint id);
    void TexParams(int unit, GLuint id, uint8_t mode);
    void ApplyViewport(const int16_t vp[4], const int16_t sc[4]);
    void ApplyDepth(bool test, bool mask, bool decal);
    void ApplyBlend(bool blend);
    void SetAttribs(uint32_t need);
    friend void NativeSubmit();
    friend void NativeSetState(const NativeState& s);
    friend NativeProgram* NativeProgramFor(ShaderProgram* prg, unsigned& kinds);
    void SetPerDrawUniforms();
    void DrawTexturedQuad(GLuint tex, float u0, float v0, float u1, float v1);
    void BindPlain();

    std::vector<TextureInfoGl> mTextures;
    GLuint mCurTexIds[2] = {};
    GLuint mBoundTex[8] = {};
    uint8_t mCurTile = 0;
    int8_t mActiveUnit = -1;
    int8_t mBlend = -1;
    std::map<std::pair<uint64_t, uint64_t>, ShaderProgram> mPool;
    ShaderProgram* mCur = nullptr;
    ShaderProgram* mLast = nullptr;
    uint32_t mAttribMask = 0;   // the vertex attribute arrays now enabled
    void DisableAllAttribs();
    uint32_t mFrameCount = 0;
    std::vector<FramebufferGl> mFb;
    size_t mCurFb = 0;
    float mNoiseScale = 0.0f;
    FilteringMode mFilter = FILTER_LINEAR;
    bool mDepthTest = false, mDepthMask = false, mDecal = false;
    int8_t mLastDepthTest = -1, mLastDepthMask = -1, mLastDecal = -1;
    int16_t mWantVp[4] = {}, mWantSc[4] = {}, mHaveVp[4] = {}, mHaveSc[4] = {};
    bool mVpKnown = false, mScKnown = false;
    int8_t mHaveBlend = -1;
    GLuint mBlitProg = 0;
    GLint mBlitPos = -1, mBlitUv = -1, mBlitTex = -1;
};
} // namespace Fast
