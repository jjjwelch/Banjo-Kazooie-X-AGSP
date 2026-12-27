// BanjoDecomp: core2/bakey.c
#include <ultra64.h>
#include "functions.h"
#include "variables.h"

#include "core1/joy.h"

#ifdef LUS_ARM
void ArmLog(const char* fmt, ...);
extern u32 bainput_enableMask;
#endif

/* .bss */
struct
{
    s32 pressed_count[BUTTON_max];
    s32 released_count[BUTTON_max];
    u8 state[BUTTON_max];
    u8 prev_state[BUTTON_max];
} bakey;


/* .code */
#ifdef LUS_ARM
/* The two move buttons (buttons.txt "trot" and "barge", L1 and R1): Talon Trot for as long as it is held, and Beak Barge. They count as the
 * game's own buttons do (1: pressed this tick), and are off where the game takes the buttons away. */
extern volatile int gArmTrot, gArmBarge, gArmBargeIsR; /* arm_pad.cpp */
int getGameMode(void);
static s32 sTrot, sBarge, sBargeWait;

static void armMoves_update(void) {
    const s32 st = bs_getState();
    const bool on = getGameMode() == 3 && player_getTransformation() == TRANSFORM_1_BANJO;
    sTrot = on && gArmTrot && !bakey.state[BUTTON_C_LEFT] && !bakey.state[BUTTON_Z] ? sTrot + 1 : 0;
    sBarge = on && gArmBarge && !bakey.state[BUTTON_B] && !bakey.state[BUTTON_Z] ? sBarge + 1 : 0;
    /* (a press in the middle of a move that can't be left yet, the end of a trot or a landing, waits a moment for it) */
    if (sBarge == 1) sBargeWait = 9;
    else if (sBargeWait > 0) sBargeWait--;
    if (!on || st == BS_13_BBARGE) sBargeWait = 0;
    /* in the air and in the water, and until the move is learned, the barge's button is R: the tight turn, the camera */
    gArmBargeIsR = !on || !can_beak_barge() || st == BS_18_FLY_KNOCKBACK || st == BS_23_FLY_ENTER || st == BS_24_FLY || st == BS_2A_BOMB ||
                   (st >= BS_2B_DIVE_IDLE && st <= BS_2E_SWIM) || st == BS_30_DIVE_ENTER || st == BS_39_DIVE_A || st == BS_4C_LANDING_IN_WATER;
}
bool armMoves_trotHeld(void) { return sTrot != 0 && can_trot(); }
bool armMoves_bargePressed(void) { return sBargeWait > 0 && can_beak_barge(); }
bool armMoves_bargeHeld(void) { return sBarge != 0; }
/* where the game looks for Z to crouch: the moves start from there at once */
s32 armMoves_next(s32 next) {
    if (player_shouldFall()) return next;
    if (armMoves_bargePressed()) return BS_13_BBARGE;
    if (armMoves_trotHeld()) return BS_14_BTROT_ENTER;
    return next;
}
#endif
void bakey_reset(void)
{
#ifdef LUS_ARM
    sTrot = sBarge = sBargeWait = 0;
#endif
    s32 i;

    for (i = 0; i < BUTTON_max; i++)
    {
        bakey.pressed_count[i] = bakey.released_count[i] = 0;
        bakey.state[i] = bakey.prev_state[i] = 0;
    }
}

void bakey_update(void)
{
    s32 i;

    bakey.pressed_count[0] = controller_getStartButton(0);
    controller_copySideButtons(0, &bakey.pressed_count[BUTTON_Z]);
    controller_copyDpadButtons(0, &bakey.pressed_count[BUTTON_D_UP]);
    controller_copyFaceButtons(0, &bakey.pressed_count[BUTTON_A]);

#ifdef LUS_ARM
    {   /* log=1: the C buttons as the game's key state sees them (a press = count 1) */
        static int ticks;
        if (ticks++ % 300 == 0) ArmLog("game: Banjo's key state is running (tick %d)\n", ticks);
        if (bakey.pressed_count[BUTTON_A] == 1) ArmLog("game: A pressed\n");
        if (bakey.pressed_count[BUTTON_Z] == 1) ArmLog("game: Z pressed\n");
        static const s32 cs[4] = { BUTTON_C_LEFT, BUTTON_C_RIGHT, BUTTON_C_UP, BUTTON_C_DOWN };
        static const char* const cn[4] = { "C-left", "C-right", "C-up", "C-down" };
        int k;
        for (k = 0; k < 4; k++)
            if (bakey.pressed_count[cs[k]] == 1) ArmLog("game: %s pressed (camera-turn mask 0x%x, first-person ok %d)\n", cn[k], (unsigned)bainput_enableMask, (int)can_view_first_person());
    }
#endif
#ifdef LUS_ARM
    armMoves_update();
#endif
    for (i = 0; i < BUTTON_max; i++)
    {
        bakey.prev_state[i] = bakey.state[i];

        if (bakey.state[i])
        {
            bakey.pressed_count[i] = 0;

            if (bakey.state[i] == 2)
                bakey.state[i] = 0;
        }

        bakey.released_count[i] = bakey.pressed_count[i]
            ? 0
            : bakey.released_count[i] + 1;
    }

    if (gctransition_8030BDC0())
        bakey_reset();
}


int bakey_heldCount(s32 button_indx){
    return bakey.pressed_count[button_indx];
}

int bakey_releaseCount(s32 button_indx){
    return bakey.released_count[button_indx];
}

int bakey_pressed(s32 button_indx){
    return bakey.pressed_count[button_indx] == 1;
}

int bakey_newlyReleased(s32 button_indx){
    return bakey.released_count[button_indx] == 1;
}

u32 bakey_held(s32 button_indx){
    return bakey.pressed_count[button_indx];
}

int bakey_released(s32 button_indx){
    return bakey.released_count[button_indx];
}

int bakey_getAndSetState(s32 button_indx, s32 val){
    bakey.state[button_indx] = val;
    return bakey.prev_state[button_indx];
}

void bakey_disableAll(s32 arg0)
{
    s32 i;

    for (i = 0; i < BUTTON_max; i++)
        bakey_getAndSetState(i, arg0);
}
