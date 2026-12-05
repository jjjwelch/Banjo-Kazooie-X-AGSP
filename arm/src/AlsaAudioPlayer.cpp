#ifdef LUS_ARM
#include "AlsaAudioPlayer.h"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "arm_platform.h"

namespace Ship {
namespace {
typedef struct snd_pcm snd_pcm_t;
int (*p_open)(snd_pcm_t**, const char*, int, int);
int (*p_set_params)(snd_pcm_t*, int fmt, int access, unsigned ch, unsigned rate, int resample, unsigned latency);
long (*p_writei)(snd_pcm_t*, const void*, unsigned long);
int (*p_recover)(snd_pcm_t*, int err, int silent);
int (*p_delay)(snd_pcm_t*, long*);
snd_pcm_t* sPcm;
unsigned sLatencyUs = 160000;
int sFails;
unsigned long long sNextTry;
int sRate = 22000;     // what the game makes
int sDevRate = 48000;  // what the device is opened at (the sound system's own resampler took 18% of the CPU at 22 kHz)
double sPhase;         // upsampling position between the previous input frame and the next
short sPrev[2];


int TryOpen() {
    // bk.ini audiodev: 0 = the sound system's "default" first (it mixes through dmix), 1 = "plughw:0,0" first, 2 = "hw:0,0" first
    static const int dev = ArmCfgInt("audiodev", 0);
    static const char* const orders[3][3] = { { "default", "plughw:0,0", "hw:0,0" },
                                              { "plughw:0,0", "default", "hw:0,0" },
                                              { "hw:0,0", "plughw:0,0", "default" } };
    const char* const* names = orders[dev < 0 || dev > 2 ? 0 : dev];
    static void* lib;
    if (!lib) {
        lib = dlopen("libasound.so.2", RTLD_NOW);
        if (!lib) lib = dlopen("libasound.so", RTLD_NOW);
        if (!lib) {
            ArmLog("audio: libasound not found\n");
            return -1;
        }
        *(void**)&p_open = dlsym(lib, "snd_pcm_open");
        *(void**)&p_set_params = dlsym(lib, "snd_pcm_set_params");
        *(void**)&p_writei = dlsym(lib, "snd_pcm_writei");
        *(void**)&p_recover = dlsym(lib, "snd_pcm_recover");
        *(void**)&p_delay = dlsym(lib, "snd_pcm_delay");
    }
    if (!p_open || !p_set_params || !p_writei || !p_recover) return -1;
    for (int i = 0; i < 3; i++) {
        snd_pcm_t* h = nullptr;
        if (p_open(&h, names[i], 0, 0) < 0 || h == nullptr) {
            if (sFails < 3) ArmLog("audio: cannot open \"%s\"\n", names[i]);
            sFails++;
            continue;
        }
        // S16_LE 2, RW_INTERLEAVED 3
        if (p_set_params(h, 2, 3, 2, sDevRate, 1, sLatencyUs) < 0) {
            ArmLog("audio: \"%s\" refused %d Hz stereo\n", names[i], sDevRate);
            continue;
        }
        sPcm = h;
        static short silence[1600 * 2];
        for (int n = 0; n < 3 && p_writei(sPcm, silence, 1600) > 0; n++) {}
        ArmLog("audio: opened \"%s\" at %d Hz (the game makes %d Hz)\n", names[i], sDevRate, sRate);
        if (FILE* f = fopen("/proc/asound/card0/pcm0p/sub0/hw_params", "r")) {   // what the hardware itself runs at
            char l[200];
            while (fgets(l, sizeof l, f)) if (!strncmp(l, "rate", 4)) ArmLog("audio: hardware %s", l);
            fclose(f);
        }
        return 0;
    }
    return -1;
}
} // namespace

bool AlsaAudioPlayer::DoInit() {
    sRate = GetSampleRate();
    sDevRate = ArmCfgInt("audiorate", 48000);
    if (sDevRate < sRate) sDevRate = sRate;
    sLatencyUs = (unsigned)ArmCfgInt("audiolatency", 160000);
    for (int tries = 0; tries < 4; tries++) {
        if (TryOpen() == 0) return true;
        usleep(250000);
    }
    ArmLog("audio: no ALSA device, trying again while the game runs\n");
    return true; // keep going silently; DoPlay keeps trying
}

int32_t AlsaAudioPlayer::Buffered() {
    long d = 0;
    if (!sPcm || !p_delay || p_delay(sPcm, &d) < 0 || d < 0) return 0;
    return (int32_t)((long long)d * sRate / sDevRate);
}

void AlsaAudioPlayer::DoPlay(const uint8_t* buf, size_t len) {
    long frames = (long)(len / 4);
    if (!sPcm) {
        unsigned long long now = ArmNowMs();
        if (now >= sNextTry) {
            sNextTry = now + 1000;
            TryOpen();
        }
        if (!sPcm) {
            usleep((useconds_t)(frames * 1000000LL / sRate)); // no device: keep the game's pace
            return;
        }
    }
    // linear upsampling from the game's rate to the device's
    static short* up;
    static long upCap;
    long need = (long)((double)frames * sDevRate / sRate) + 4;
    if (need > upCap) { upCap = need + 1024; up = (short*)realloc(up, upCap * 4); }
    const short* in = (const short*)buf;
    long n = 0, i = 0;
    const double step = (double)sRate / sDevRate;
    while (i < frames && n < upCap) {
        const short* a = i == 0 ? sPrev : in + (i - 1) * 2;
        const short* b = in + i * 2;
        float t = (float)sPhase;
        up[n * 2] = (short)(a[0] + (b[0] - a[0]) * t);
        up[n * 2 + 1] = (short)(a[1] + (b[1] - a[1]) * t);
        n++;
        sPhase += step;
        if (sPhase >= 1.0) { sPhase -= 1.0; i++; }
    }
    if (frames > 0) { sPrev[0] = in[(frames - 1) * 2]; sPrev[1] = in[(frames - 1) * 2 + 1]; }
    frames = n;
    buf = (const uint8_t*)up;
    long r = p_writei(sPcm, buf, frames);
    if (r < 0) {
        p_recover(sPcm, (int)r, 1);
        r = p_writei(sPcm, buf, frames);
        if (r < 0) p_recover(sPcm, (int)r, 1);
    }
}
} // namespace Ship
#endif
