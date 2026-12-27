// arm_main.cpp -- Banjo-Kazooie on the console: the entry point and what the Xbox build's glue gave the rest of the
// code (xbox/src/xbox_glue.cpp, xbox_main.cpp), on pthreads and the clock.
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/syscall.h>

#include <exception>

#include "arm_platform.h"

extern "C" int SDL_main(int argc, char* argv[]); // Lighthouse's main (src/port/Game.cpp)

extern "C" {
double LusXbox_Seconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}
void LusXbox_KeepAudioGoing(void) {
}
void LusXbox_LowerThisThread(void) {
}
unsigned LusXbox_ThreadId(void) {
    return (unsigned)(uintptr_t)pthread_self();
}

struct ThreadStart {
    void (*entry)(void*);
    void* arg;
};
static void* ThreadMain(void* p) {
    ThreadStart s = *(ThreadStart*)p;
    free(p);
    s.entry(s.arg);
    return nullptr;
}
void* LusXbox_ThreadStart(void (*entry)(void*), void* arg, unsigned stackBytes) {
    ThreadStart* s = (ThreadStart*)malloc(sizeof(ThreadStart));
    pthread_attr_t attr;
    pthread_t* th = (pthread_t*)malloc(sizeof(pthread_t));
    if (!s || !th) return nullptr;
    s->entry = entry;
    s->arg = arg;
    pthread_attr_init(&attr);
    if (stackBytes < 256 * 1024) stackBytes = 256 * 1024;
    pthread_attr_setstacksize(&attr, stackBytes);
    if (pthread_create(th, &attr, ThreadMain, s) != 0) {
        free(s);
        free(th);
        return nullptr;
    }
    return th;
}
void LusXbox_ThreadJoin(void* thread) {
    if (thread) pthread_join(*(pthread_t*)thread, nullptr);
}
void LusXbox_ThreadClose(void* thread) {
    if (thread) {
        pthread_detach(*(pthread_t*)thread); // (harmless after a join)
        free(thread);
    }
}
void LusXbox_StartThread(void (*entry)(void), unsigned stackBytes) {
    LusXbox_ThreadClose(LusXbox_ThreadStart([](void* f) { ((void (*)(void))f)(); }, (void*)entry, stackBytes));
}
}

static void Terminate() {
    std::exception_ptr e = std::current_exception();
    if (e) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& ex) {
            ArmLog("uncaught exception: %s\n", ex.what());
        } catch (...) {
            ArmLog("uncaught exception (not a std::exception)\n");
        }
    } else {
        ArmLog("std::terminate\n");
    }
    abort();
}

extern "C" int ArmCfgInt(const char* key, int def);

// bk.ini warmarchive=1 (the default): the game's archives (bk.o2r, lighthouse.o2r: 25 MB) read through once, in the
// background, so the system keeps them in memory. A scene's assets were read from the flash card as the game asked
// for them (about a millisecond a 16 KB piece: a sprite of a dozen small parts took 20 ms, and the map's whole load a
// hundred or more) and are in memory only after that first read; this does the first read while the title plays.
static long MemKb(const char* key) {
    long v = -1;
    if (FILE* f = fopen("/proc/meminfo", "r")) {
        char line[128];
        const size_t n = strlen(key);
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, key, n) == 0) {
                v = atol(line + n);
                break;
            }
        }
        fclose(f);
    }
    return v;
}
static void* WarmArchives(void*) {
    // (the lowest scheduling class, and the flash's idle class: the game's own reads and its threads come first)
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sched_setscheduler(0, SCHED_IDLE, &sp);
    syscall(SYS_ioprio_set, 1 /* IOPRIO_WHO_PROCESS */, 0, (3 << 13) /* IOPRIO_CLASS_IDLE */);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    const long availBefore = MemKb("MemAvailable:");
    const long cachedBefore = MemKb("Cached:");
    static char buf[256 * 1024];
    long long total = 0;
    if (DIR* d = opendir(".")) {
        while (struct dirent* e = readdir(d)) {
            const size_t n = strlen(e->d_name);
            if (n < 5 || strcmp(e->d_name + n - 4, ".o2r") != 0) continue;
            const int fd = open(e->d_name, O_RDONLY);
            if (fd < 0) continue;
            posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL);
            for (;;) {
                const ssize_t r = read(fd, buf, sizeof(buf));
                if (r <= 0) break;
                total += r;
            }
            close(fd);
        }
        closedir(d);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    ArmLog("memory: warmed %lld MB of archives in %.0f ms; memory available %ld MB -> %ld MB of %ld MB, cached %ld -> %ld MB\n",
           total >> 20, (double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) * 1e-6,
           availBefore >> 10, MemKb("MemAvailable:") >> 10, MemKb("MemTotal:") >> 10, cachedBefore >> 10,
           MemKb("Cached:") >> 10);
    return nullptr;
}

extern "C" void ArmPerfStart(void);
extern "C" void ArmPerfRestore(void);
extern "C" volatile int gArmFreeCam;
extern "C" int ArmHoldScreen(int argc, char** argv);
int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "--hold-screen") == 0) return ArmHoldScreen(argc, argv);
    ArmLogOpen();
    gArmFreeCam = ArmCfgInt("freelook", 0) != 0;
    ArmPerfStart();
    std::set_terminate(Terminate);
    static char arg0[] = "Banjo-Kazooie";
    static char* av[] = { arg0, nullptr };
    // Lighthouse keeps its files (config, saves, bk.o2r) in SHIP_HOME, else the working directory: the game's folder
    if (!getenv("SHIP_HOME")) {
        char cwd[1024];
        if (getcwd(cwd, sizeof(cwd))) setenv("SHIP_HOME", cwd, 0);
    }
    ArmLog("memory: %ld MB in all, %ld MB available, %ld MB cached at start\n", MemKb("MemTotal:") >> 10,
           MemKb("MemAvailable:") >> 10, MemKb("Cached:") >> 10);
    if (ArmCfgInt("warmarchive", 1)) {
        pthread_t th;
        if (pthread_create(&th, nullptr, WarmArchives, nullptr) == 0) pthread_detach(th);
    }
    int r = SDL_main(1, av);
    ArmPerfRestore();
    ArmExitNow();
    return r;
}
