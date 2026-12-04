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

extern "C" void ArmLog(const char* fmt, ...);
extern "C" int ArmCfgInt(const char* key, int def);
extern "C" int main(int, char**);

namespace {
const int kSlots = 1 << 16;
struct Slot { volatile uint32_t key; volatile uint32_t n; };
Slot sSlots[kSlots];
volatile uint32_t sTotal, sLost;

void OnProf(int, siginfo_t*, void* ctx) {
    uint32_t pc = (uint32_t)((ucontext_t*)ctx)->uc_mcontext.arm_pc;
    uint32_t key = (pc >> 4) | 1u << 31;
    uint32_t i = (key * 2654435761u) >> 16;
    for (int probe = 0; probe < 16; probe++, i = (i + 1) & (kSlots - 1)) {
        if (sSlots[i].key == key) { sSlots[i].n++; sTotal++; return; }
        if (sSlots[i].key == 0) { sSlots[i].key = key; sSlots[i].n = 1; sTotal++; return; }
    }
    sLost++;
}
}

extern "C" void ArmProfTick(void) {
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
}
