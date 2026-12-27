// gfx_arm_window.cpp -- the console's window backend: SDL2 on KMS/DRM, the Mali's GLES2. The game's picture is
// RenderW x RenderH (bk.ini renderwidth/renderheight, default 640x480); the renderer stretches it to the screen.
#include "gfx_arm_window.h"

#include <SDL2/SDL.h>
#ifndef SDL_VIDEO_DRIVER_KMSDRM
#define SDL_VIDEO_DRIVER_KMSDRM 1 // the console's SDL has it; SDL_syswm.h only shows the part when this is set
#endif
#include <SDL2/SDL_syswm.h>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <spdlog/spdlog.h>
#include <time.h>
#include <GLES2/gl2.h>

#include "arm_platform.h"
extern "C" void ArmPerfTick(void);
extern char** environ;

namespace Fast {

void (*gArmPresentHook)(uint32_t, uint32_t) = nullptr;
int gArmExpPhase = 0;

static uint64_t NowNs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

// ---- the picture while the game starts: the television loses its signal when nothing is shown for a few seconds
static SDL_Window* sWin;
static int sWinW, sWinH;
static void ShowLoading() {
    static const unsigned char font[7][7] = { // 5x7 letters, one byte a row
        { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F }, { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E }, { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 },
        { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E }, { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E }, { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 },
        { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F },
    };
    const int px = sWinH / 90 > 0 ? sWinH / 90 : 1, x0 = (sWinW - (7 * 6 - 1) * px) / 2, y0 = (sWinH + 7 * px) / 2;
    for (int k = 0; k < 2; k++) { // both buffers, so that whichever is shown is right
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_SCISSOR_TEST);
        glClearColor(0.75f, 0.75f, 0.75f, 1);
        for (int n = 0; n < 7; n++)
            for (int r = 0; r < 7; r++)
                for (int c = 0; c < 5; c++)
                    if (font[n][r] >> (4 - c) & 1) {
                        glScissor(x0 + (n * 6 + c) * px, y0 - (r + 1) * px, px, px);
                        glClear(GL_COLOR_BUFFER_BIT);
                    }
        glDisable(GL_SCISSOR_TEST);
        SDL_GL_SwapWindow(sWin);
    }
    glScissor(0, 0, sWinW, sWinH);
    glClearColor(0, 0, 0, 1);
}

// ---- the way out.
// The process has to be between two pictures when it goes: a page flip or a GPU job that is under way leaves the display driver
// waiting for it. And when the last user of the frame buffer goes, the kernel switches the display off, so the television loses its
// signal until RetroArch shows something. So: black, the last flip waited for, and a small helper process (this program again,
// "--hold-screen") that keeps the frame buffer until another program shows its own, and writes down in exit.log what became of it.
static int GetCrtc(int fd, unsigned crtc, struct drm_mode_crtc* c) {
    memset(c, 0, sizeof(*c));
    c->crtc_id = crtc;
    return ioctl(fd, DRM_IOCTL_MODE_GETCRTC, c);
}

static int sExitLog = -1;
static void ExitLog(uint64_t t0, const char* fmt, ...) {
    char b[300];
    int n = snprintf(b, sizeof(b), "%6.2f s: ", (double)(NowNs() - t0) / 1e9);
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(b + n, sizeof(b) - n, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(b) - 1) n = sizeof(b) - 1;
    if (sExitLog >= 0) { ssize_t w = write(sExitLog, b, n); (void)w; }
}

// the RetroArch processes there are, with their state (R running, S sleeping, D in the kernel, Z gone); the first one's number
static int Frontends(char* out, size_t size) {
    size_t n = 0;
    int first = 0;
    out[0] = 0;
    if (DIR* d = opendir("/proc")) {
        while (struct dirent* e = readdir(d)) {
            char p[64], line[256];
            if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
            snprintf(p, sizeof(p), "/proc/%.12s/stat", e->d_name);
            if (FILE* f = fopen(p, "r")) {
                if (fgets(line, sizeof(line), f) && strstr(line, "(retroarch)")) {
                    const char* st = strrchr(line, ')');
                    const char state = st && st[1] ? st[2] : '?';
                    if (n < size) n += snprintf(out + n, size - n, " %.12s(%c)", e->d_name, state);
                    if (!first && state != 'Z') first = atoi(e->d_name);
                }
                fclose(f);
            }
        }
        closedir(d);
    }
    if (n == 0) snprintf(out, size, " none");
    return first;
}

static void HoldScreen() {
    SDL_SysWMinfo info;
    struct drm_mode_card_res res;
    struct drm_mode_crtc c;
    unsigned crtcs[8], k;
    if (!ArmCfgInt("holdscreen", 1)) return;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(sWin, &info) || info.subsystem != SDL_SYSWM_KMSDRM) return;
    const int fd = info.info.kmsdrm.drm_fd;
    memset(&res, 0, sizeof(res));
    res.crtc_id_ptr = (uintptr_t)crtcs;
    res.count_crtcs = 8;
    if (fd < 0 || ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) != 0) {
        ArmLog("exit: no display resources, the screen is not held\n");
        return;
    }
    for (k = 0; k < res.count_crtcs && k < 8; k++)
        if (GetCrtc(fd, crtcs[k], &c) == 0 && c.fb_id != 0 && c.mode_valid) break;
    if (k >= res.count_crtcs || k >= 8) {
        ArmLog("exit: no active display, the screen is not held\n");
        return;
    }
    // RetroArch must be able to take the display while the helper still has it open
    if (ioctl(fd, DRM_IOCTL_DROP_MASTER, 0) != 0) {
        ArmLog("exit: the display cannot be handed over, the screen is not held\n");
        return;
    }
    char a[3][16];
    char* av[6] = { (char*)"bk-hold", (char*)"--hold-screen", a[0], a[1], a[2], nullptr };
    pid_t pid;
    snprintf(a[0], sizeof(a[0]), "%d", fd);
    snprintf(a[1], sizeof(a[1]), "%u", c.crtc_id);
    snprintf(a[2], sizeof(a[2]), "%u", c.fb_id);
    fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) & ~FD_CLOEXEC);
    const int rc = posix_spawn(&pid, "/proc/self/exe", nullptr, nullptr, av, environ);
    ArmLog("exit: screen held for the next program (crtc %u, buffer %u): %s\n", c.crtc_id, c.fb_id, rc ? strerror(rc) : "ok");
}
} // namespace Fast

extern "C" int ArmHoldScreen(int argc, char** argv) {
    using namespace Fast;
    if (argc < 5) return 1;
    const uint64_t t0 = NowNs();
    const int fd = atoi(argv[2]);
    const unsigned crtc = (unsigned)strtoul(argv[3], nullptr, 10), fb = (unsigned)strtoul(argv[4], nullptr, 10);
    char who[200], last[200] = "";
    for (int i = 0; i < 1024; i++)
        if (i != fd) close(i);
    sExitLog = open("exit.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (chdir("/") != 0) return 1;
    setsid();
    ExitLog(t0, "holding the screen: crtc %u, buffer %u\n", crtc, fb);
    // The console's launcher starts RetroArch as soon as the game is gone. It has the screen once a buffer that isn't ours is shown; if it
    // runs for 15 s without that, it hangs in its start, and is stopped: the launcher starts it again.
    int good = 0, waited = 0, stopped = 0;
    unsigned shown = fb;
    int mode = 1;
    for (int i = 0; i < 1200 && good < 60; i++) { // (50 ms each: a minute at most, 3 s once all is well)
        struct drm_mode_crtc c;
        if (GetCrtc(fd, crtc, &c) != 0) {
            ExitLog(t0, "the display can't be asked\n");
            break;
        }
        const bool taken = c.mode_valid && c.fb_id != 0 && c.fb_id != fb;
        if ((c.fb_id != fb) != (shown != fb) || (c.fb_id != 0) != (shown != 0) || (c.mode_valid != 0) != mode)
            ExitLog(t0, "screen: buffer %u%s, mode %s %ux%u\n", c.fb_id, c.fb_id == fb ? " (the game's)" : "", c.mode_valid ? "on" : "OFF", c.mode.hdisplay, c.mode.vdisplay);
        shown = c.fb_id;
        mode = c.mode_valid != 0;
        good = taken ? good + 1 : 0;
        if (i % 10 == 0) {
            const int ra = Frontends(who, sizeof(who));
            if (strcmp(who, last) != 0) {
                ExitLog(t0, "RetroArch:%s\n", who);
                strcpy(last, who);
                waited = 0;
            }
            waited = ra && !taken ? waited + 1 : 0;
            if (waited >= 30 && stopped < 2) {
                stopped++;
                waited = 0;
                ExitLog(t0, "RetroArch %d shows nothing after 15 s: stopped, the launcher starts it again\n", ra);
                kill(ra, SIGKILL);
            }
        }
        usleep(50000);
    }
    ExitLog(t0, good >= 60 ? "RetroArch has the screen\n" : "gave up waiting\n");
    return 0;
}

extern "C" void ArmWindowQuit(void) { // (the thread that draws: everything that quits is called from it)
    using namespace Fast;
    if (!sWin || !SDL_GL_GetCurrentContext()) return;
    glFinish();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0, 0, 0, 1);
    for (int k = 0; k < 3; k++) {
        glClear(GL_COLOR_BUFFER_BIT);
        SDL_GL_SwapWindow(sWin);
    }
    glFinish();
    usleep(40000); // the last flip
    HoldScreen();
}

namespace Fast {
void GfxWindowBackendArm::Init(const char* gameName, const char* apiName, bool, uint32_t, uint32_t, int32_t, int32_t) {
    SDL_DisplayMode dm;
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_VIDEO_DOUBLE_BUFFER, ArmCfgInt("dblbuf", 0) ? "1" : "0"); // 1: SDL waits for the flip right after issuing it (the other scheme queues one frame deeper)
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
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, ArmCfgInt("windepth", 24)); // the game draws into its own buffer; the window itself needs no depth
    if (SDL_GetDesktopDisplayMode(0, &dm) != 0) {
        dm.w = 640;
        dm.h = 480;
        dm.refresh_rate = 60;
    }
    ArmLog("video: display %dx%d @ %d Hz\n", dm.w, dm.h, dm.refresh_rate);
    {   // every screen mode the display offers (the swap copies the whole picture, so a smaller mode would be quicker)
        int nm = SDL_GetNumDisplayModes(0);
        for (int i = 0; i < nm && i < 40; i++) {
            SDL_DisplayMode m;
            if (SDL_GetDisplayMode(0, i, &m) == 0) ArmLog("video: mode %d: %dx%d @ %d Hz\n", i, m.w, m.h, m.refresh_rate);
        }
    }
    int winW = ArmCfgInt("screenwidth", 0), winH = ArmCfgInt("screenheight", 0);
    if (winW <= 0 || winH <= 0) { winW = dm.w; winH = dm.h; }
    else ArmLog("video: asking for a %dx%d screen mode\n", winW, winH);
    SDL_Window* w = SDL_CreateWindow(gameName, 0, 0, winW, winH,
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
    sWin = w;
    sWinW = dw;
    sWinH = dh;
    ShowLoading();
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

// where a frame's wall time goes, logged every 10 s with the frame rate (bk.ini finish=1 also times the GPU alone)
static double sWork, sBlit, sGpu, sPre, sSleep, sSwap, sCpu;
static int sN;
static uint64_t sLastEnd, sRep;
static double CpuMs() {
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}
static double sCpuLast;

extern "C" void ArmProfTick(void);
extern unsigned long long gArmGlTexNs, gArmGlDrawNs, gArmGlTexBytes;
extern unsigned gArmGlTexN, gArmGlDrawN;
extern unsigned long long gArmGlVertIn, gArmGlVertOut;
extern unsigned gArmNatSubmits, gArmNatDraws, gArmNatTris, gArmNatVerts, gArmNatCut[6];
extern unsigned long long gArmNatNs;
void GfxWindowBackendArm::SwapBuffersBegin() {
    ArmProfTick();
    ArmPerfTick();
    static int finish = ArmCfgInt("finish", 0);
    static int experiment = ArmCfgInt("experiment", 0);
    uint64_t t0 = NowNs(), t1, t2, t3, t4, tp;
    if (sLastEnd) sWork += (t0 - sLastEnd) / 1e6;
    if (finish) glFinish();                       // the game's own picture done on the GPU
    tp = NowNs();
    if (gArmPresentHook) {
        gArmPresentHook(mScreenW, mScreenH);
    }
    t1 = NowNs();
    if (finish) glFinish();
    t2 = NowNs();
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
    t3 = t;
    mNextFrameNs += period;
    if (t > mNextFrameNs + 100000000ull) mNextFrameNs = t; // far behind: don't try to catch up
    SDL_GL_SwapWindow((SDL_Window*)mWnd);
    t4 = NowNs();
    {   // bk.ini dynres=1: the game's picture gets smaller (never below dynmin wide) while frames run late, and grows back
        // when they have been on time for a while; the screen always shows it stretched to fill
        static const int dyn = ArmCfgInt("dynres", 0);
        static const int dynMin = ArmCfgInt("dynmin", 512);
        static const int maxW = (int)mRenderW, maxH = (int)mRenderH;
        static int level, frames, late, holdOff = 150, lastChange, lastUp = -100000, total, upBackoff = 1;
        static uint64_t prevEnd;
        if (dyn && prevEnd) {
            double per = (t4 - prevEnd) / 1e6;
            total++; frames++;
            if (per > 36.0) late++;
            if (frames >= 45) {
                int curW = (int)mRenderW;
                int minW = dynMin < 160 ? 160 : dynMin;
                if (late * 4 > frames && curW > minW && total > holdOff) {          // over a quarter of the frames late
                    level++;
                    int w = maxW - 32 * level; if (w < minW) { w = minW; level = (maxW - minW + 31) / 32; }
                    mRenderW = (uint32_t)w; mRenderH = (uint32_t)(w * maxH / maxW);
                    ArmLog("video: dynres: %d of %d frames late, picture now %ux%u\n", late, frames, mRenderW, mRenderH);
                    if (total - lastUp < 900) upBackoff = upBackoff < 8 ? upBackoff * 2 : 8; // grew back and got late again: wait longer
                    lastChange = total;
                } else if (late <= 1 && curW < maxW && total - lastChange > 450 * upBackoff) { // 15 s on time, a stray late frame allowed (more after a failed try)
                    level--;
                    int w = maxW - 32 * level; if (w > maxW) w = maxW;
                    mRenderW = (uint32_t)w; mRenderH = (uint32_t)(w * maxH / maxW);
                    ArmLog("video: dynres: on time, picture now %ux%u\n", mRenderW, mRenderH);
                    lastChange = lastUp = total;
                }
                frames = late = 0;
            }
        }
        prevEnd = t4;
    }
    sLastEnd = t4;
    sPre += (tp - t0) / 1e6; sBlit += (t1 - tp) / 1e6; sGpu += (t2 - t1) / 1e6; sSleep += (t3 - t2) / 1e6; sSwap += (t4 - t3) / 1e6;
    { double c = CpuMs(); if (sCpuLast) sCpu += c - sCpuLast; sCpuLast = c; }
    sN++;
    if (!sRep) sRep = t4;
    if (t4 - sRep >= 10000000000ull) {
        ArmLog("video: [experiment %d%s] per frame (wall): game+draw %.1f ms (this thread's CPU %.1f), GPU: picture %.1f, blit %.1f, finish %.1f (finish=%d), sleep %.1f, swap %.1f\n",
               gArmExpPhase, gArmExpPhase == 0 ? " as is" : gArmExpPhase == 1 ? " 16-bit depth" : gArmExpPhase == 2 ? " nearest blit" : " as is again",
               sWork / sN, sCpu / sN, sPre / sN, sBlit / sN, sGpu / sN, finish, sSleep / sN, sSwap / sN);
        ArmLog("video: GL driver per frame: %.1f texture uploads taking %.2f ms (%.0f KB), %.1f draws taking %.2f ms\n",
               (double)gArmGlTexN / sN, gArmGlTexNs / 1e6 / sN, gArmGlTexBytes / 1024.0 / sN, (double)gArmGlDrawN / sN, gArmGlDrawNs / 1e6 / sN);
        ArmLog("video: vertices to the driver per frame: %.0f of %.0f (shared ones sent once)\n", (double)gArmGlVertOut / sN, (double)gArmGlVertIn / sN);
        {
            extern double gArmFillArea, gArmFillMaxTri, gArmFillBigArea;
            extern unsigned gArmFillBig, gArmFillTris, gArmFillOtherFb;
            extern double gArmFillFar, gArmFillNoDepth;
            ArmLog("video: fill per frame: %.2f screens of triangles drawn (overdraw), %.1f triangles, %.2f of them a quarter of the screen or more (%.2f screens of the %.2f); the biggest triangle %.0f%% of the screen; %.1f draws to other buffers\n",
                   gArmFillArea / sN, (double)gArmFillTris / sN, (double)gArmFillBig / sN, gArmFillBigArea / sN, gArmFillArea / sN,
                   gArmFillMaxTri * 100.0, (double)gArmFillOtherFb / sN);
            ArmLog("video: fill of background: %.2f screens from triangles in the far depth (z/w over 0.9), %.2f screens from draws without a depth test\n", gArmFillFar / sN, gArmFillNoDepth / sN);
            gArmFillFar = gArmFillNoDepth = 0;
            gArmFillArea = gArmFillMaxTri = gArmFillBigArea = 0; gArmFillBig = gArmFillTris = gArmFillOtherFb = 0;
        }
        ArmLog("video: native path per frame: %.1f draws (%.1f times), %.0f triangles, %.0f vertices, %.2f ms in the driver; a new draw for: texture %.1f, program %.1f, depth or blend %.1f, area %.1f, coordinates %.1f, colours %.1f\n",
               (double)gArmNatDraws / sN, (double)gArmNatSubmits / sN, (double)gArmNatTris / sN, (double)gArmNatVerts / sN, gArmNatNs / 1e6 / sN,
               (double)gArmNatCut[0] / sN, (double)gArmNatCut[1] / sN, (double)gArmNatCut[2] / sN, (double)gArmNatCut[3] / sN, (double)gArmNatCut[4] / sN, (double)gArmNatCut[5] / sN);
        gArmNatSubmits = gArmNatDraws = gArmNatTris = gArmNatVerts = 0; gArmNatNs = 0;
        for (unsigned& c : gArmNatCut) c = 0;
        gArmGlVertIn = gArmGlVertOut = 0;
        gArmGlTexNs = gArmGlDrawNs = gArmGlTexBytes = 0; gArmGlTexN = gArmGlDrawN = 0;
        if (experiment && gArmExpPhase < 3) gArmExpPhase++;
        sWork = sBlit = sPre = sGpu = sSleep = sSwap = sCpu = 0; sN = 0; sRep = t4;
    }
    ArmFramePresented();
}

} // namespace Fast
