#ifdef LUS_ARM
#include "AlsaAudioPlayer.h"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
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
int sRate = 22000;

int TryOpen() {
    static const char* names[] = { "default", "plughw:0,0", "hw:0,0" };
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
        if (p_set_params(h, 2, 3, 2, sRate, 1, sLatencyUs) < 0) {
            ArmLog("audio: \"%s\" refused %d Hz stereo\n", names[i], sRate);
            continue;
        }
        sPcm = h;
        static short silence[1600 * 2];
        for (int n = 0; n < 3 && p_writei(sPcm, silence, 1600) > 0; n++) {}
        ArmLog("audio: opened \"%s\" at %d Hz\n", names[i], sRate);
        return 0;
    }
    return -1;
}
} // namespace

bool AlsaAudioPlayer::DoInit() {
    sRate = GetSampleRate();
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
    return (int32_t)d;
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
    long r = p_writei(sPcm, buf, frames);
    if (r < 0) {
        p_recover(sPcm, (int)r, 1);
        r = p_writei(sPcm, buf, frames);
        if (r < 0) p_recover(sPcm, (int)r, 1);
    }
}
} // namespace Ship
#endif
