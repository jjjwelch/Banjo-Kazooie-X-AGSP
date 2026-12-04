#pragma once
// The console's "window": SDL2 on KMS/DRM with the Mali GLES2 driver (see arm/src/gfx_arm_window.cpp)
#include "fast/backends/gfx_window_manager_api.h"

namespace Fast {
class GfxWindowBackendArm final : public GfxWindowBackend {
  public:
    GfxWindowBackendArm() = default;
    ~GfxWindowBackendArm() override = default;
    void Init(const char* gameName, const char* apiName, bool startFullScreen, uint32_t width, uint32_t height,
              int32_t posX, int32_t posY) override;
    void Close() override;
    void SetKeyboardCallbacks(bool (*onKeyDown)(int), bool (*onKeyUp)(int), void (*onAllKeysUp)()) override {}
    void SetMouseCallbacks(bool (*onDown)(int), bool (*onUp)(int)) override {}
    void SetFullscreenChangedCallback(void (*cb)(bool)) override {}
    void SetFullscreen(bool) override {}
    void GetActiveWindowRefreshRate(uint32_t* refreshRate) override { *refreshRate = mRefresh; }
    void SetCursorVisibility(bool) override {}
    void SetMousePos(int32_t, int32_t) override {}
    void GetMousePos(int32_t* x, int32_t* y) override { *x = *y = 0; }
    void GetMouseDelta(int32_t* x, int32_t* y) override { *x = *y = 0; }
    void GetMouseWheel(float* x, float* y) override { *x = *y = 0.0f; }
    bool GetMouseState(uint32_t) override { return false; }
    void SetMouseCapture(bool) override {}
    bool IsMouseCaptured() override { return false; }
    void GetDimensions(uint32_t* width, uint32_t* height, int32_t* posX, int32_t* posY) override;
    void SetDimensions(uint32_t, uint32_t, int32_t, int32_t) override {}
    Ship::WindowRect GetPrimaryMonitorRect() override { return { 0, 0, (int32_t)mScreenW, (int32_t)mScreenH }; }
    void HandleEvents() override;
    bool IsFrameReady() override { return true; }
    void SwapBuffersBegin() override;
    void SwapBuffersEnd() override {}
    double GetTime() override;
    int GetTargetFps() override { return mTargetFps; }
    void SetTargetFps(int fps) override { mTargetFps = fps; }
    void SetMaxFrameLatency(int) override {}
    const char* GetKeyName(int) override { return ""; }
    bool CanDisableVsync() override { return true; }
    bool IsRunning() override { return mIsRunning; }
    void Destroy() override;
    bool IsFullscreen() override { return true; }

    uint32_t ScreenW() const { return mScreenW; }
    uint32_t ScreenH() const { return mScreenH; }
    uint32_t RenderW() const { return mRenderW; }
    uint32_t RenderH() const { return mRenderH; }

  private:
    void* mWnd = nullptr;
    void* mCtx = nullptr;
    uint32_t mScreenW = 640, mScreenH = 480, mRenderW = 640, mRenderH = 480, mRefresh = 60;
    uint64_t mNextFrameNs = 0;
};

// set by the renderer: draws the off-screen picture to the screen (called just before the swap)
extern void (*gArmPresentHook)(uint32_t screenW, uint32_t screenH);
extern int gArmExpPhase;   // the speed experiment: 0 as is, 1 16-bit depth, 2 nearest-filter blit, 3 as is again
} // namespace Fast
