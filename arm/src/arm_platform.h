#pragma once
// the console's platform glue (arm/src/arm_platform.cpp): log, config, exit, the Home button
#ifdef __cplusplus
extern "C" {
#endif
void ArmLog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
int ArmCfgInt(const char* key, int def);
void ArmExitNow(void);
void ArmHomePoll(void);
void ArmFramePresented(void);
void ArmLogOpen(void);
unsigned long long ArmNowMs(void);
extern volatile unsigned long long ArmPadGuideMs;
#ifdef __cplusplus
}
#endif
