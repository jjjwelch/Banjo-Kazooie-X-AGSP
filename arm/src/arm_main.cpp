// arm_main.cpp -- Banjo-Kazooie on the console: the entry point and what the Xbox build's glue gave the rest of the
// code (xbox/src/xbox_glue.cpp, xbox_main.cpp), on pthreads and the clock.
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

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

extern "C" void ArmPerfStart(void);
extern "C" void ArmPerfRestore(void);
int main(int argc, char** argv) {
    ArmLogOpen();
    ArmPerfStart();
    std::set_terminate(Terminate);
    static char arg0[] = "Banjo-Kazooie";
    static char* av[] = { arg0, nullptr };
    (void)argc;
    (void)argv;
    // Lighthouse keeps its files (config, saves, bk.o2r) in SHIP_HOME, else the working directory: the game's folder
    if (!getenv("SHIP_HOME")) {
        char cwd[1024];
        if (getcwd(cwd, sizeof(cwd))) setenv("SHIP_HOME", cwd, 0);
    }
    int r = SDL_main(1, av);
    ArmPerfRestore();
    ArmExitNow();
    return r;
}
