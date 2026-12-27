// arm_pad.cpp -- the console's pads for Banjo-Kazooie: every pad SDL sees is read (all of them are player one),
// through buttons.txt (arm_padmap.h), and handed to OS_SiService as an N64 pad.
extern "C" volatile int gArmTestTick; // gameloop.c
#include <SDL2/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "arm_platform.h"

#define MAXSRC 8

typedef struct {
    SDL_JoystickID id;
    SDL_GameController* gc;
    SDL_Joystick* js;
    int stock;
    int kind; // K_CONSOLE, K_PS4 or K_PAD: the buttons.txt section
    int idx;  // SDL's device index (for the log)
    uint32_t prev;
} Src;

static Src sSrc[MAXSRC];
static int sSrcN;
static int sSeen = -1;

#include "arm_padmap.h"

static int IsStock(int idx) {
    const char* n = SDL_JoystickNameForIndex(idx);
    return (n && (strstr(n, "ShanWan") || strstr(n, "Shanwan") || strstr(n, "SHANWAN"))) ||
           SDL_JoystickGetDeviceVendor(idx) == 0x20bc;
}

static void CloseSources() {
    for (int i = 0; i < sSrcN; i++) {
        if (sSrc[i].gc) SDL_GameControllerClose(sSrc[i].gc);
        else if (sSrc[i].js) SDL_JoystickClose(sSrc[i].js);
    }
    sSrcN = 0;
}

static void Rescan() {
    int n = SDL_NumJoysticks();
    if (!sMapsLoaded) load_maps();
    CloseSources();
    for (int i = 0; i < n && sSrcN < MAXSRC; i++) {
        Src* s = &sSrc[sSrcN];
        memset(s, 0, sizeof(*s));
        s->stock = IsStock(i);
        s->idx = i;
        s->kind = s->stock ? K_CONSOLE : (SDL_JoystickGetDeviceVendor(i) == 0x054c ? K_PS4 : K_PAD);
        if (SDL_IsGameController(i)) s->gc = SDL_GameControllerOpen(i);
        s->js = s->gc ? SDL_GameControllerGetJoystick(s->gc) : SDL_JoystickOpen(i);
        if (!s->js) continue;
        s->id = SDL_JoystickInstanceID(s->js);
        sSrcN++;
    }
    if (sSeen != n) {
        ArmLog("pad: %d joystick(s) seen\n", n);
        for (int i = 0; i < n; i++) {
            ArmLog("pad: #%d \"%s\" %04x:%04x is a gamecontroller: %d (%s)\n", i,
                   SDL_JoystickNameForIndex(i) ? SDL_JoystickNameForIndex(i) : "?", SDL_JoystickGetDeviceVendor(i),
                   SDL_JoystickGetDeviceProduct(i), SDL_IsGameController(i) ? 1 : 0,
                   IsStock(i) ? "[console]" : (SDL_JoystickGetDeviceVendor(i) == 0x054c ? "[ps4]" : "[pad]"));
        }
        sSeen = n;
    }
}

static int Stick(int v, int dead) {
    int a = abs(v);
    if (a < dead) return 0;
    // 0..80 like the N64's stick, from the pad's range past its dead zone
    int out = (int)((long)(a - dead) * 80 / (32767 - dead));
    if (out > 80) out = 80;
    return v < 0 ? -out : out;
}

// N64 button bits (OSContPad.button)
extern "C" { volatile int gArmStartHint; }
enum { N_A = 0x8000, N_B = 0x4000, N_Z = 0x2000, N_START = 0x1000, N_DU = 0x0800, N_DD = 0x0400, N_DL = 0x0200,
       N_DR = 0x0100, N_L = 0x0020, N_R = 0x0010, N_CU = 0x0008, N_CD = 0x0004, N_CL = 0x0002, N_CR = 0x0001 };

extern "C" {
extern volatile int gArmFreeCam;
volatile float gArmCamStick[2]; // the free camera's stick, -1..1, Y up
volatile int gArmSelTap;        // counts taps of Select: the camera menu
volatile int gArmTrot, gArmBarge; // L1 and R1: Talon Trot while held, Beak Barge (core2/ba/bakey.c)
volatile int gArmBargeIsR = 1;    // the game: R1 is R now (flying, swimming)
int getGameMode(void);
int bs_getState(void);
int LusArm_OnJigsawPodium(void);
}
// the free camera has the right stick, but where the game needs C buttons: crouched (eggs, Wonderwing, Talon Trot), a jigsaw picture
static int CamStick() {
    if (!gArmFreeCam || getGameMode() != 3) return 0;
    const int st = bs_getState();
    return st != 7 && st != 9 && st != 0xA && !LusArm_OnJigsawPodium();
}

extern "C" void ArmPadRead(uint16_t* buttons, int8_t* sx, int8_t* sy) {
    static unsigned long long lastCheck;
    unsigned long long now = ArmNowMs();
    if (sSeen < 0 || (now - lastCheck > 1000 && SDL_NumJoysticks() != sSrcN && SDL_WasInit(SDL_INIT_JOYSTICK))) {
        lastCheck = now;
        if (SDL_WasInit(SDL_INIT_JOYSTICK)) Rescan();
    }
    unsigned act = 0;
    int bx = 0, by = 0;
    float cx = 0, cy = 0;
    int sel = 0, selWith = 0;
    sCamStick = CamStick();
    for (int k = 0; k < sSrcN; k++) {
        unsigned mine = 0;
        const Src* s = &sSrc[k];
        const Map* m = &sMap[s->kind];
        log_presses((Src*)s);
        for (int a = 0; a < NACT; a++) {
            if (list_down(s, &m->act[a])) mine |= sActs[a].mask;
        }
        int x, y;
        src_stick(s, m->stick, &x, &y);
        // the console's own pad has no list for Select by itself (Select + stick is its C buttons)
        const bool selDown = (mine & PM_SEL) || (s->kind == K_CONSOLE && m->act[ACT_SEL].n == 0 && tok_down(s, "j7"));
        const unsigned dirs = PM_DU | PM_DD | PM_DL | PM_DR;
        if (selDown) {
            sel = 1;
            if ((mine & ~PM_SEL) || abs(x) > 12000 || abs(y) > 12000) selWith = 1;
            if (sCamStick && (mine & dirs)) { // Select + the D-pad (or the console's stick) swings it too
                cx = (mine & PM_DR) ? 1.0f : (mine & PM_DL) ? -1.0f : 0.0f;
                cy = (mine & PM_DU) ? 1.0f : (mine & PM_DD) ? -1.0f : 0.0f;
                mine &= ~dirs;
                if (s->kind == K_CONSOLE) { mine &= ~(PM_CU | PM_CD | PM_CL | PM_CR); x = y = 0; }
            }
        }
        if (sCamStick && s->kind != K_CONSOLE) {
            int rx, ry;
            stick_xy(s, m->stick != ST_RIGHT, &rx, &ry);
            const float fx = rx / 32767.0f, fy = -ry / 32767.0f;
            if (fx * fx + fy * fy > cx * cx + cy * cy) { cx = fx; cy = fy; }
        }
        act |= mine;
        if (abs(x) > abs(bx)) bx = x;
        if (abs(y) > abs(by)) by = y;
    }
    gArmCamStick[0] = cx;
    gArmCamStick[1] = cy;
    {   // Select pressed and let go with nothing else: the camera menu
        static int was, with;
        static unsigned long long since;
        if (sel && !was) { since = now; with = 0; }
        if (sel) { with |= selWith; gArmStartHint = 45; } // (the picture behind the menu, as for Start)
        if (!sel && was && !with && now - since < 1000) { gArmSelTap = gArmSelTap + 1; ArmLog("pad: Select tapped\n"); }
        was = sel;
    }
    unsigned b = 0;
    if (act & PM_A) b |= N_A;
    if (act & PM_B) b |= N_B;
    if (act & PM_Z) b |= N_Z;
    if (act & PM_L) b |= N_L;
    if (act & PM_R) b |= N_R;
    gArmTrot = (act & PM_TROT) != 0;
    gArmBarge = (act & PM_BARGE) && !gArmBargeIsR;
    if ((act & PM_BARGE) && gArmBargeIsR) b |= N_R;
    if (act & PM_START) { b |= N_START; gArmStartHint = 45; }   // the picture behind the pause menu is kept while this counts down
    if (act & PM_CU) b |= N_CU;
    if (act & PM_CD) b |= N_CD;
    if (act & PM_CL) b |= N_CL;
    if (act & PM_CR) b |= N_CR;
    if (act & PM_DU) b |= N_DU;
    if (act & PM_DD) b |= N_DD;
    if (act & PM_DL) b |= N_DL;
    if (act & PM_DR) b |= N_DR;
    static const char* script = getenv("BK_SCRIPT");
    if (script) {   // for tests (tools/arm/test): lines "from to buttons(hex) stickx sticky", in game ticks
        struct Line { int a, b; unsigned btn; int x, y; };
        static Line line[256];
        static int lines = -1;
        if (lines < 0) {
            lines = 0;
            if (FILE* f = fopen(script, "r")) {
                while (lines < 256 && fscanf(f, "%d %d %x %d %d", &line[lines].a, &line[lines].b, &line[lines].btn, &line[lines].x, &line[lines].y) == 5) lines++;
                fclose(f);
            }
        }
        const int tick = gArmTestTick;
        for (int i = 0; i < lines; i++)
            if (tick >= line[i].a && tick < line[i].b) {
                static int tapped = -1; // 0x40: a tap of Select; 0x80: the stick is the free camera's
                if ((line[i].btn & 0x40) && tapped != i) { tapped = i; gArmSelTap = gArmSelTap + 1; }
                const bool cam = (line[i].btn & 0x80) != 0;
                if (cam) { gArmCamStick[0] = line[i].x / 80.0f; gArmCamStick[1] = line[i].y / 80.0f; *buttons = (uint16_t)(line[i].btn & ~0xC0u); *sx = *sy = 0; return; }
                *buttons = (uint16_t)(line[i].btn & ~0xC0u);
                *sx = (int8_t)line[i].x;
                *sy = (int8_t)line[i].y;
                return;
            }
    }
    {   // what the game is given (log=1): the N64 buttons held, whenever they change
        static unsigned last;
        if (b != last) {
            ArmLog("pad: N64 buttons now%s%s%s%s%s%s%s%s%s%s%s (0x%04x)\n", b & N_A ? " A" : "", b & N_B ? " B" : "", b & N_Z ? " Z" : "",
                   b & N_START ? " Start" : "", b & N_L ? " L" : "", b & N_R ? " R" : "", b & N_CU ? " C-up" : "",
                   b & N_CD ? " C-down" : "", b & N_CL ? " C-left" : "", b & N_CR ? " C-right" : "", b ? "" : " none", b);
            last = b;
        }
    }
    *buttons = (uint16_t)b;
    *sx = (int8_t)Stick(bx, 5000);
    *sy = (int8_t)-Stick(by, 5000);
}
