// arm_stubs.cpp -- the Xbox build's port menu (xbox/src/lusx_menu.cpp), its log switch and its watchdog are not on the
// console: what the game calls of them does nothing here.
#include <stdint.h>
#include "arm_platform.h"

namespace Fast {
class GfxRenderingAPI;
}

extern "C" {
volatile int gLusxLogOn = 1;
double gLusxCyclesPerMs = 1000000.0; // (the clock counts nanoseconds)
void LusxLog_Send(const char* line) { ArmLog("%s", line); }
void LusxLog_Settle(int) {}
void LusxLog_Apply(void) {}
void LusXbox_Where(const char*) {}
void LusXbox_Presented(void) {}
int LusxMenu_Wanted(void) { return 0; }
int LusxMenu_IsOpen(void) { return 0; }
int LusxMenu_Update(void) { return 0; }
void LusxMenu_Close(void) {}
void LusxMenu_Pad(unsigned) {}
}
void LusxMenu_LogCheats(void) {}
bool LusxMenu_Open(Fast::GfxRenderingAPI*) { return false; }
void LusxMenu_Draw(Fast::GfxRenderingAPI*) {}
bool LusxMenu_DrawTestOverlay(Fast::GfxRenderingAPI*) { return false; }
