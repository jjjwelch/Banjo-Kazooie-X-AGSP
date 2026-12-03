// gfx_arm_window.cpp -- the console's window backend: SDL2 on KMS/DRM, the Mali's GLES2. The game's picture is
// RenderW x RenderH (bk.ini renderwidth/renderheight, default 640x480); the renderer stretches it to the screen.
#include "gfx_arm_window.h"

#include <SDL2/SDL.h>
#include <spdlog/spdlog.h>
#include <time.h>

#include "arm_platform.h"

namespace Fast {

void (*gArmPresentHook)(uint32_t, uint32_t) = nullptr;

static uint64_t NowNs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void GfxWindowBackendArm::Init(const char* gameName, const char* apiName, bool, uint32_t, uint32_t, int32_t, int32_t) {
    SDL_DisplayMode dm;
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_EVENTS) != 0) {
        ArmLog("video: SDL_Init failed: %s\n", SDL_GetError());
        ArmExitNow();
    }
    if (SDL_GL_LoadLibrary("libmali.so.1") != 0) {
        SDL_GL_LoadLibrary(nullptr);
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    if (SDL_GetDesktopDisplayMode(0, &dm) != 0) {
        dm.w = 640;
        dm.h = 480;
        dm.refresh_rate = 60;
    }
    ArmLog("video: display %dx%d @ %d Hz\n", dm.w, dm.h, dm.refresh_rate);
    SDL_Window* w = SDL_CreateWindow(gameName, 0, 0, dm.w, dm.h,
                                     SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_SHOWN);
    if (!w) {
        ArmLog("video: window failed: %s\n", SDL_GetError());
        ArmExitNow();
    }
    mWnd = w;
    mCtx = SDL_GL_CreateContext(w);
    if (!mCtx) {
        ArmLog("video: GL context failed: %s\n", SDL_GetError());
        ArmExitNow();
    }
    int dw, dh;
    SDL_GL_GetDrawableSize(w, &dw, &dh);
    mScreenW = dw;
    mScreenH = dh;
    mRefresh = dm.refresh_rate > 0 ? dm.refresh_rate : 60;
    mRenderW = (uint32_t)ArmCfgInt("renderwidth", 640);
    mRenderH = (uint32_t)ArmCfgInt("renderheight", 480);
    if (mRenderW < 160) mRenderW = 160;
    if (mRenderH < 120) mRenderH = 120;
    ArmLog("video: drawable %dx%d, game picture %ux%u\n", dw, dh, mRenderW, mRenderH);
    int vs = 1; // always on: this display driver rejects the page flips of vsync=0 (-22, every frame)
    if (SDL_GL_SetSwapInterval(vs) != 0) {
        ArmLog("video: swap interval %d refused: %s\n", vs, SDL_GetError());
    }
    ArmLog("video: vsync=%d\n", SDL_GL_GetSwapInterval());
    SDL_ShowCursor(SDL_DISABLE);
    mNextFrameNs = NowNs();
}

void GfxWindowBackendArm::Close() {
}

void GfxWindowBackendArm::Destroy() {
    if (mCtx) SDL_GL_DeleteContext((SDL_GLContext)mCtx);
    if (mWnd) SDL_DestroyWindow((SDL_Window*)mWnd);
    mCtx = mWnd = nullptr;
}

void GfxWindowBackendArm::GetDimensions(uint32_t* width, uint32_t* height, int32_t* posX, int32_t* posY) {
    *width = mRenderW;
    *height = mRenderH;
    *posX = *posY = 0;
}

void GfxWindowBackendArm::HandleEvents() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) {
            ArmExitNow();
        }
    }
    ArmHomePoll();
}

double GfxWindowBackendArm::GetTime() {
    return (double)NowNs() / 1e9;
}

void GfxWindowBackendArm::SwapBuffersBegin() {
    if (gArmPresentHook) {
        gArmPresentHook(mScreenW, mScreenH);
    }
    // hold the target rate even when the display swaps faster
    int fps = mTargetFps > 0 ? mTargetFps : 60;
    uint64_t period = 1000000000ull / (uint64_t)fps;
    uint64_t t = NowNs();
    if (t < mNextFrameNs) {
        uint64_t d = mNextFrameNs - t;
        struct timespec ts = { (time_t)(d / 1000000000ull), (long)(d % 1000000000ull) };
        nanosleep(&ts, nullptr);
        t = NowNs();
    }
    mNextFrameNs += period;
    if (t > mNextFrameNs + 100000000ull) mNextFrameNs = t; // far behind: don't try to catch up
    SDL_GL_SwapWindow((SDL_Window*)mWnd);
    ArmFramePresented();
}

} // namespace Fast
