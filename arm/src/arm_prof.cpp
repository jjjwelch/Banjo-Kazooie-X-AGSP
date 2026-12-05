// A tiny sampling profiler for finding where the CPU time goes on the console (bk.ini profile=1).
// A 5 ms CPU-time timer interrupts whichever thread is running; the program counter is binned by
// 16-byte block. Every 30 s the busiest blocks go to the log as "prof: <address in the file> <share>";
// the addresses are looked up in Banjo-Kazooie.arm.unstripped afterwards.
#include <stdio.h>
#include <signal.h>
#include <sys/time.h>
#include <ucontext.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <algorithm>
#include <vector>
#include <pthread.h>
#include <time.h>

extern "C" void ArmLog(const char* fmt, ...);
extern "C" int ArmCfgInt(const char* key, int def);
extern "C" int main(int, char**);

namespace {
const int kSlots = 1 << 16;
struct Slot { volatile uint32_t key; volatile uint32_t n; };
Slot sSlots[kSlots];
Slot sCallers[kSlots];   // for samples inside a library: where the program called it from (the link register)
volatile uint32_t sTotal, sLost;

void OnProf(int, siginfo_t*, void* ctx) {
    uint32_t pc = (uint32_t)((ucontext_t*)ctx)->uc_mcontext.arm_pc;
    if (pc >= 0x700000u) {   // not in the program itself
        uint32_t lr = (uint32_t)((ucontext_t*)ctx)->uc_mcontext.arm_lr;
        uint32_t k = ((lr >> 2) & 0x3fffffffu) | 1u << 31 | ((pc >> 20) & 1u) << 30;
        uint32_t j = (k * 2654435761u) >> 16;
        for (int probe = 0; probe < 16; probe++, j = (j + 1) & (kSlots - 1)) {
            if (sCallers[j].key == k) { sCallers[j].n++; break; }
            if (sCallers[j].key == 0) { sCallers[j].key = k; sCallers[j].n = 1; break; }
        }
    }
    uint32_t key = (pc >> 4) | 1u << 31;
    uint32_t i = (key * 2654435761u) >> 16;
    for (int probe = 0; probe < 16; probe++, i = (i + 1) & (kSlots - 1)) {
        if (sSlots[i].key == key) { sSlots[i].n++; sTotal++; return; }
        if (sSlots[i].key == 0) { sSlots[i].key = key; sSlots[i].n = 1; sTotal++; return; }
    }
    sLost++;
}
}

// Wall-clock stack sampling of two threads (bk.ini wallprof=1): every 5 ms a helper thread pokes the game thread and the
// main thread; the one poked reads its own stack for the first few return addresses inside the program, which is where
// it is when it sits blocked. Time spent waiting shows up here, which the CPU-time sampler above cannot see.
namespace {
struct WSlot { volatile uint32_t k0, k1, k2; volatile uint32_t n; };
const int kW = 1 << 12;
WSlot sWall[2][kW];
volatile uint32_t sWallTotal[2];
pthread_t sWallThread[2];
volatile int sWallHave[2];

void OnWall(int, siginfo_t*, void* ctx) {
    int w = pthread_equal(pthread_self(), sWallThread[0]) ? 0 : 1;
    ucontext_t* uc = (ucontext_t*)ctx;
    uint32_t* sp = (uint32_t*)uc->uc_mcontext.arm_sp;
    uint32_t found[3] = { 0, 0, 0 };
    int nf = 0;
    uint32_t lr = (uint32_t)uc->uc_mcontext.arm_lr, pc = (uint32_t)uc->uc_mcontext.arm_pc;
    if (pc >= 0x100000u && pc < 0x700000u) found[nf++] = pc;
    if (nf < 3 && lr >= 0x100000u && lr < 0x700000u) found[nf++] = lr;
    for (int i = 0; i < 600 && nf < 3; i++) {
        uint32_t v = sp[i];
        if (v >= 0x100000u && v < 0x700000u && (v & 1) == 0) found[nf++] = v;
    }
    uint32_t h = (found[0] * 2654435761u ^ found[1] * 40503u ^ found[2] * 97u) >> 20;
    for (int probe = 0; probe < 16; probe++, h = (h + 1) & (kW - 1)) {
        WSlot& s = sWall[w][h];
        if (s.n && s.k0 == found[0] && s.k1 == found[1] && s.k2 == found[2]) { s.n++; break; }
        if (s.n == 0) { s.k0 = found[0]; s.k1 = found[1]; s.k2 = found[2]; s.n = 1; break; }
    }
    sWallTotal[w]++;
}

void* WallSampler(void*) {
    for (;;) {
        struct timespec ts = { 0, 5000000 };
        nanosleep(&ts, nullptr);
        for (int w = 0; w < 2; w++)
            if (sWallHave[w]) pthread_kill(sWallThread[w], SIGUSR2);
    }
    return nullptr;
}

void WallReport() {
    static uint64_t last = 0;
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    uint64_t now = (uint64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
    if (!last) last = now;
    if (now - last < 10000) return;
    last = now;
    for (int w = 0; w < 2; w++) {
        std::vector<std::pair<uint32_t, int>> v;
        for (int i = 0; i < kW; i++) if (sWall[w][i].n) v.push_back({ sWall[w][i].n, i });
        std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first > b.first; });
        ArmLog("wall: %s thread, %u samples of 5 ms; the most common places follow (innermost program addresses on the stack)\n",
               w == 0 ? "game" : "main", sWallTotal[w]);
        for (size_t i = 0; i < v.size() && i < 14; i++) {
            WSlot& s = sWall[w][v[i].second];
            ArmLog("wall: %c %u 0x%x 0x%x 0x%x\n", w == 0 ? 'g' : 'm', s.n, s.k0, s.k1, s.k2);
        }
        memset((void*)sWall[w], 0, sizeof sWall[w]);
        sWallTotal[w] = 0;
    }
}
}

void ArmProfTickCpu();
extern "C" void ArmProfGameThread(void) {
    if (!ArmCfgInt("wallprof", 0)) return;
    sWallThread[0] = pthread_self();
    sWallHave[0] = 1;
}

extern "C" void ArmProfTick(void) {
    static int wall = -1;
    if (wall < 0) {
        wall = ArmCfgInt("wallprof", 0);
        if (wall) {
            struct sigaction sa;
            memset(&sa, 0, sizeof sa);
            sa.sa_sigaction = OnWall;
            sa.sa_flags = SA_SIGINFO | SA_RESTART;
            sigaction(SIGUSR2, &sa, nullptr);
            sWallThread[1] = pthread_self();
            sWallHave[1] = 1;
            pthread_t t;
            pthread_create(&t, nullptr, WallSampler, nullptr);
            ArmLog("wall: sampling on\n");
        }
    }
    if (wall > 0) WallReport();
    ArmProfTickCpu();
}

void ArmProfTickCpu() {
    static int on = -1;
    static uint64_t last = 0;
    if (on < 0) {
        on = ArmCfgInt("profile", 0);
        if (on) {
            struct sigaction sa;
            memset(&sa, 0, sizeof sa);
            sa.sa_sigaction = OnProf;
            sa.sa_flags = SA_SIGINFO | SA_RESTART;
            sigaction(SIGPROF, &sa, nullptr);
            struct itimerval t = { { 0, 5000 }, { 0, 5000 } };
            setitimer(ITIMER_PROF, &t, nullptr);
            ArmLog("prof: sampling on; main is at %p\n", (void*)&main);
        }
    }
    if (!on) return;
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    uint64_t now = (uint64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
    if (!last) last = now;
    if (now - last < 30000) return;
    last = now;
    std::vector<std::pair<uint32_t, uint32_t>> v;
    for (int i = 0; i < kSlots; i++)
        if (sSlots[i].key) v.push_back({ sSlots[i].n, sSlots[i].key << 4 });
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first > b.first; });
    static bool mapsDone = false;
    if (!mapsDone) {   // which library each address belongs to
        mapsDone = true;
        FILE* f = fopen("/proc/self/maps", "r");
        char line[512];
        while (f && fgets(line, sizeof line, f))
            if (strstr(line, " r-xp ")) ArmLog("prof: map %s", line);
        if (f) fclose(f);
    }
    ArmLog("prof: %u samples in all (%u not counted); the busiest 16-byte blocks follow\n", sTotal, sLost);
    for (size_t i = 0; i < v.size() && i < 60; i++)
        ArmLog("prof: 0x%08x %u\n", v[i].second, v[i].first);
    std::vector<std::pair<uint32_t, uint32_t>> c;
    for (int i = 0; i < kSlots; i++)
        if (sCallers[i].key) c.push_back({ sCallers[i].n, (sCallers[i].key & 0x3fffffffu) << 2 });
    std::sort(c.begin(), c.end(), [](auto& a, auto& b) { return a.first > b.first; });
    for (size_t i = 0; i < c.size() && i < 50; i++)
        ArmLog("prof: from 0x%08x %u\n", c[i].second, c[i].first);
}
