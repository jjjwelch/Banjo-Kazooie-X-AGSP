// [port] Audio engine synchronization: a single recursive lock serializing the free-running
// audio worker (GameEngine::HandleAudioThread, advancing the synth in n_alAudioFrame) against the
// game thread's SFX/music writes.
//
// osSetIntMask lives here, not with the libultra OS stubs, because in this port it's no longer an
// interrupt primitive — its only callers are the N64 audio files, which bracket every
// thread-shared section with osSetIntMask(OS_IM_NONE)/restore. Routing those brackets to this
// lock protects all of them with no edits to the audio code.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>

extern "C" {
#include <libultra/exception.h> // OSIntMask, OS_IM_NONE
}

namespace {
std::recursive_mutex gAudioLock;
thread_local int gAudioMaskDepth = 0;
} // namespace

// Window-freeze audio hold
namespace {
constexpr int64_t kCushionMs = 100;
std::atomic<int64_t> sAllowedUntilMs{ 0 };

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
} // namespace

extern "C" void port_noteMainLoopAlive(void) {
    sAllowedUntilMs.store(NowMs() + kCushionMs, std::memory_order_relaxed);
}

extern "C" int AudioSync_IsStallHeld(void) {
    const int64_t allowedUntil = sAllowedUntilMs.load(std::memory_order_relaxed);
    return allowedUntil != 0 && NowMs() > allowedUntil;
}

extern "C" void AudioSync_Lock(void) {
    gAudioLock.lock();
}

extern "C" void AudioSync_Unlock(void) {
    gAudioLock.unlock();
}

#ifdef LUS_ARM
extern "C" void ArmLog(const char*, ...);
extern "C" long long OS_SteadyNs(void);
namespace {
std::atomic<long long> sBlockedNs{ 0 }, sMaxBlockedNs{ 0 };
std::atomic<int> sBlocks{ 0 }, sTakes{ 0 };
long long sFirstLog = 0;
void LogLockStats() {
    long long now = OS_SteadyNs();
    if (!sFirstLog) sFirstLog = now;
    if (now - sFirstLog < 10000000000ll) return;
    sFirstLog = now;
    ArmLog("audiolock: other threads waited for the audio lock %d times of %d takes, %.1f ms in all, the longest %.1f ms\n",
           sBlocks.load(), sTakes.load(), sBlockedNs.load() / 1e6, sMaxBlockedNs.load() / 1e6);
    sBlockedNs = 0; sMaxBlockedNs = 0; sBlocks = 0; sTakes = 0;
}
} // namespace
extern "C" void ArmAudioFrameStat(long long lockedNs, long long synthNs, long long sendNs) {
    static long long l, sy, se, mx, smx; static int n; static long long first;
    l += lockedNs; sy += synthNs; se += sendNs; n++; if (lockedNs > mx) mx = lockedNs; if (synthNs > smx) smx = synthNs;
    long long now = OS_SteadyNs();
    if (!first) first = now;
    if (now - first >= 10000000000ll && n) {
        ArmLog("audio frames: %d in 10 s; holding the lock %.2f ms each (longest %.1f), synthesis %.2f ms each (longest %.1f), handing the task over %.2f ms each\n",
               n, l / 1e6 / n, mx / 1e6, sy / 1e6 / n, smx / 1e6, se / 1e6 / n);
        l = sy = se = mx = smx = 0; n = 0; first = now;
    }
}
extern "C" void port_audioIntMaskEnter(void) {
    sTakes++;
    if (!gAudioLock.try_lock()) {
        long long t0 = OS_SteadyNs();
        gAudioLock.lock();
        long long d = OS_SteadyNs() - t0;
        sBlocks++; sBlockedNs += d;
        if (d > sMaxBlockedNs.load()) sMaxBlockedNs = d;
    }
    gAudioMaskDepth++;
    LogLockStats();
}
#else
extern "C" void port_audioIntMaskEnter(void) {
    gAudioLock.lock();
    gAudioMaskDepth++;
}
#endif

extern "C" void port_audioIntMaskExit(void) {
    if (gAudioMaskDepth > 0) {
        gAudioMaskDepth--;
        gAudioLock.unlock();
    }
}

// OS_IM_NONE enters a critical section, a restored mask exits it. Returns 0 so the saved value
// the caller passes to the paired restore is non-OS_IM_NONE.
extern "C" OSIntMask osSetIntMask(OSIntMask mask) {
    if (mask == OS_IM_NONE) {
        port_audioIntMaskEnter();
    } else {
        port_audioIntMaskExit();
    }
    return 0;
}
