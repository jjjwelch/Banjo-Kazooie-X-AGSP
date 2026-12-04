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
void bakey_reset(void)
{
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
