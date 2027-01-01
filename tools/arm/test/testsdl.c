/* testsdl.c -- stands in for SDL's video half in the test build (tools/arm/test/link_test.py): an off-screen Mesa context, run under
 * qemu-arm. BK_SHOT="every:from:to" saves frames as /…/BK_SHOTDIR/fNNNNN.ppm (what is on the "screen" at the swap). BK_SW, BK_SH: its size.
 * BK_FRAMES=n leaves after n swaps. BK_MAP="swap:map:exit ...": at those swaps the game goes there (map: the decomp's number, hex). */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#define E(n) ((__typeof__(n)*)eglsym(#n))
static void* eglsym(const char* n) { static void* h; if (!h) h = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL); void* f = h ? dlsym(h, n) : 0; if (!f) { fprintf(stderr, "no %s: %s\n", n, dlerror()); abort(); } return f; }
static EGLDisplay d; static EGLSurface s; static EGLContext c; static int W = 640, H = 480;
int gTestSwaps;
int TS_Init(Uint32 f) { return SDL_Init(f & ~(SDL_INIT_VIDEO)); }
int TS_GL_LoadLibrary(const char* p) { return 0; }
int TS_GL_SetAttribute(SDL_GLattr a, int v) { return 0; }
int TS_GetDesktopDisplayMode(int i, SDL_DisplayMode* m) { if (getenv("BK_SW")) W = atoi(getenv("BK_SW")); if (getenv("BK_SH")) H = atoi(getenv("BK_SH")); memset(m, 0, sizeof *m); m->w = W; m->h = H; m->refresh_rate = 60; return 0; }
int TS_GetNumDisplayModes(int i) { return 0; }
SDL_Window* TS_CreateWindow(const char* t, int x, int y, int w, int h, Uint32 f) {
    PFNEGLGETPLATFORMDISPLAYEXTPROC gp = (PFNEGLGETPLATFORMDISPLAYEXTPROC)E(eglGetProcAddress)("eglGetPlatformDisplayEXT");
    d = gp(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, 0);
    if (!E(eglInitialize)(d, 0, 0)) { fprintf(stderr, "egl init %x\n", E(eglGetError)()); return 0; }
    E(eglBindAPI)(EGL_OPENGL_ES_API); return (SDL_Window*)1; }
SDL_GLContext TS_GL_CreateContext(SDL_Window* w) {
    EGLint n, ca[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE }, a[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_NONE }, pa[] = { EGL_WIDTH, W, EGL_HEIGHT, H, EGL_NONE };
    EGLConfig g; if (!E(eglChooseConfig)(d, a, &g, 1, &n) || !n) { fprintf(stderr, "no config\n"); return 0; }
    s = E(eglCreatePbufferSurface)(d, g, pa); c = E(eglCreateContext)(d, g, 0, ca);
    if (!E(eglMakeCurrent)(d, s, s, c)) { fprintf(stderr, "make current %x\n", E(eglGetError)()); return 0; } return c; }
void TS_GL_DeleteContext(SDL_GLContext x) {} void TS_DestroyWindow(SDL_Window* w) {}
void TS_GL_GetDrawableSize(SDL_Window* w, int* a, int* b) { *a = W; *b = H; }
int TS_GL_SetSwapInterval(int i) { return 0; } int TS_GL_GetSwapInterval(void) { return 1; } int TS_ShowCursor(int i) { return 0; }
/* BK_VPAD=file: a made-up pad, for what BK_SCRIPT goes past (buttons.txt, Select): lines "from to buttons(hex) leftx lefty rightx righty",
 * in game ticks, sticks -100..100 (Y down). BK_VPADID: pad (the default; buttons are 1 << SDL_CONTROLLER_BUTTON_x), ps4 or console (1 << the
 * number in buttons.txt's j0..; the console's left stick is its hat) */
extern volatile int gArmTestTick;
static struct { int a, b; unsigned m; int x[4]; } vl[128]; static int vn = -1, vkind; static unsigned vm; static int vx[4];
static int vpad(void) {
    if (vn < 0) { const char *p = getenv("BK_VPAD"), *k = getenv("BK_VPADID"); FILE* f = p ? fopen(p, "r") : 0; vn = 0; vkind = !k ? 0 : *k == 'p' && k[1] == 's' ? 1 : *k == 'c' ? 2 : 0;
        while (f && vn < 128 && fscanf(f, "%d %d %x %d %d %d %d", &vl[vn].a, &vl[vn].b, &vl[vn].m, &vl[vn].x[0], &vl[vn].x[1], &vl[vn].x[2], &vl[vn].x[3]) == 7) vn++;
        if (f) fclose(f); }
    vm = 0; memset(vx, 0, sizeof vx);
    for (int i = 0; i < vn; i++) if (gArmTestTick >= vl[i].a && gArmTestTick < vl[i].b) { vm |= vl[i].m; for (int k = 0; k < 4; k++) if (vl[i].x[k]) vx[k] = vl[i].x[k]; }
    return vn; }
Uint32 TS_WasInit(Uint32 f) { return f; }
int TS_NumJoysticks(void) { return vpad() > 0; }
const char* TS_JoystickNameForIndex(int i) { vpad(); return vkind == 2 ? "ShanWan test" : "test pad"; }
Uint16 TS_JoystickGetDeviceVendor(int i) { vpad(); return vkind == 1 ? 0x054c : vkind == 2 ? 0x20bc : 1; }
Uint16 TS_JoystickGetDeviceProduct(int i) { return 1; }
SDL_bool TS_IsGameController(int i) { return SDL_TRUE; }
SDL_GameController* TS_GameControllerOpen(int i) { return (SDL_GameController*)1; }
void TS_GameControllerClose(SDL_GameController* g) {} void TS_JoystickClose(SDL_Joystick* g) {}
SDL_Joystick* TS_GameControllerGetJoystick(SDL_GameController* g) { return (SDL_Joystick*)1; }
SDL_Joystick* TS_JoystickOpen(int i) { return (SDL_Joystick*)1; }
SDL_JoystickID TS_JoystickInstanceID(SDL_Joystick* j) { return 0; }
int TS_JoystickNumButtons(SDL_Joystick* j) { return 32; } int TS_JoystickNumHats(SDL_Joystick* j) { return 1; } int TS_JoystickNumAxes(SDL_Joystick* j) { return 6; }
Uint8 TS_JoystickGetButton(SDL_Joystick* j, int b) { vpad(); return vm >> b & 1; }
Uint8 TS_JoystickGetHat(SDL_Joystick* j, int h) { vpad(); return (vx[0] > 50 ? SDL_HAT_RIGHT : vx[0] < -50 ? SDL_HAT_LEFT : 0) | (vx[1] > 50 ? SDL_HAT_DOWN : vx[1] < -50 ? SDL_HAT_UP : 0); }
Sint16 TS_GameControllerGetAxis(SDL_GameController* g, SDL_GameControllerAxis a) { vpad(); return a < 4 ? vx[a] * 327 : a == 4 && (vm >> 31) ? 32767 : 0; }
Sint16 TS_JoystickGetAxis(SDL_Joystick* j, int a) { vpad(); return a < 4 ? vx[a] * 327 : a == 4 && (vm >> 31) ? 32767 : 0; }
Uint8 TS_GameControllerGetButton(SDL_GameController* g, SDL_GameControllerButton b) { vpad(); return vm >> b & 1; }
extern int gTestSwaps;
/* BK_QUIT=n: the window is closed after n swaps, as holding Home does */
int TS_PollEvent(SDL_Event* e) { static int q = -1; if (q < 0) { const char* p = getenv("BK_QUIT"); q = p ? atoi(p) : 0; } if (q && gTestSwaps >= q) { q = 0; e->type = SDL_QUIT; return 1; } return 0; }
SDL_bool TS_GetWindowWMInfo(SDL_Window* w, void* i) { return SDL_FALSE; } SDL_GLContext TS_GL_GetCurrentContext(void) { return (SDL_GLContext)1; }
int TS_GetDisplayMode(int a, int b, SDL_DisplayMode* m) { return -1; }
/* frames that are not saved are not drawn (the draw calls return at once), unless BK_DRAWALL=1 */
static int every, from, to = 1 << 30, init, last; static const char* dir;
static void setup(void) { if (init) return; init = 1; const char* e = getenv("BK_SHOT"); if (e) sscanf(e, "%d:%d:%d", &every, &from, &to); dir = getenv("BK_SHOTDIR"); if (!dir) dir = "."; last = getenv("BK_FRAMES") ? atoi(getenv("BK_FRAMES")) : 0; }
int gTestDraw(void) { static int all = -1; if (all < 0) { setup(); all = getenv("BK_DRAWALL") != 0; } return all || (every && gTestSwaps >= from && gTestSwaps <= to && (gTestSwaps - from) % every == 0); }
static void (*rDA)(GLenum, GLint, GLsizei); static void (*rDE)(GLenum, GLsizei, GLenum, const void*); static void (*rCl)(GLbitfield);
static void wDA(GLenum a, GLint b, GLsizei n) { if (gTestDraw()) rDA(a, b, n); }
static void wDE(GLenum a, GLsizei n, GLenum t, const void* p) { if (gTestDraw()) rDE(a, n, t, p); }
static void wCl(GLbitfield m) { if (gTestDraw()) rCl(m); }
void* TS_GL_GetProcAddress(const char* n) { void* f = (void*)E(eglGetProcAddress)(n);
    if (!strcmp(n, "glDrawArrays")) { rDA = f; return wDA; } if (!strcmp(n, "glDrawElements")) { rDE = f; return wDE; } if (!strcmp(n, "glClear")) { rCl = f; return wCl; } return f; }
extern void transitionToMap(int map, int exit, int transition);
static void maps(void) { static const char* p; static int in; int f, m, e; if (!in) { in = 1; p = getenv("BK_MAP"); }
    if (p && sscanf(p, "%d:%x:%d", &f, &m, &e) == 3 && gTestSwaps >= f) { printf("to map %x at %d\n", m, gTestSwaps); fflush(stdout); transitionToMap(m, e, 1); p = strchr(p, ' '); if (p) p++; } }
void TS_GL_SwapWindow(SDL_Window* w) {
    setup(); maps();
    if (every && gTestSwaps >= from && gTestSwaps <= to && (gTestSwaps - from) % every == 0) {
        void (*rp)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*) = (void*)TS_GL_GetProcAddress("glReadPixels");
        void (*bf)(GLenum, GLuint) = (void*)TS_GL_GetProcAddress("glBindFramebuffer"); void (*gi)(GLenum, GLint*) = (void*)TS_GL_GetProcAddress("glGetIntegerv");
        GLint was = 0; gi(GL_FRAMEBUFFER_BINDING, &was); bf(GL_FRAMEBUFFER, 0); /* the screen, not the game's own picture */
        unsigned char* b = malloc(W * H * 4); rp(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, b); bf(GL_FRAMEBUFFER, was); char n[300]; snprintf(n, sizeof n, "%s/f%05d.ppm", dir, gTestSwaps); FILE* f = fopen(n, "wb");
        if (f) { fprintf(f, "P6 %d %d 255\n", W, H); for (int y = H - 1; y >= 0; y--) for (int x = 0; x < W; x++) fwrite(b + (y * W + x) * 4, 1, 3, f); fclose(f); } free(b); }
    gTestSwaps++; if (last && gTestSwaps >= last) { usleep(300000); _exit(0); } }
