// Clock speeds on the console: logs what the CPU and the GPU are running at, and (bk.ini perf=1) asks both to stay at
// their top speed while the game runs, then puts the old settings back on exit.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glob.h>
#include <unistd.h>
#include <map>
#include <dirent.h>
#include <time.h>
#include <string>
#include <vector>

extern "C" void ArmLog(const char* fmt, ...);
extern "C" int ArmCfgInt(const char* key, int def);

namespace {
struct Saved { std::string path, value; };
std::vector<Saved> sSaved;

std::string ReadFile(const std::string& p) {
    std::string s;
    if (FILE* f = fopen(p.c_str(), "r")) {
        char b[512];
        size_t n = fread(b, 1, sizeof b - 1, f);
        b[n] = 0;
        fclose(f);
        s = b;
        while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    }
    return s;
}
bool WriteFile(const std::string& p, const std::string& v) {
    FILE* f = fopen(p.c_str(), "w");
    if (!f) return false;
    bool ok = fputs(v.c_str(), f) >= 0;
    ok = (fclose(f) == 0) && ok;
    return ok;
}
std::vector<std::string> Glob(const char* pat) {
    std::vector<std::string> v;
    glob_t g;
    if (glob(pat, 0, nullptr, &g) == 0)
        for (size_t i = 0; i < g.gl_pathc; i++) v.push_back(g.gl_pathv[i]);
    globfree(&g);
    return v;
}
void Describe(const char* what) {
    for (const std::string& d : Glob("/sys/devices/system/cpu/cpu[0-9]*/cpufreq")) {
        ArmLog("perf: %s %s: governor %s, now %s kHz (limits %s..%s)\n", what, d.c_str(), ReadFile(d + "/scaling_governor").c_str(),
               ReadFile(d + "/scaling_cur_freq").c_str(), ReadFile(d + "/scaling_min_freq").c_str(), ReadFile(d + "/scaling_max_freq").c_str());
    }
    for (const std::string& d : Glob("/sys/class/devfreq/*")) {
        ArmLog("perf: %s %s: governor %s, now %s Hz (limits %s..%s)\n", what, d.c_str(), ReadFile(d + "/governor").c_str(),
               ReadFile(d + "/cur_freq").c_str(), ReadFile(d + "/min_freq").c_str(), ReadFile(d + "/max_freq").c_str());
    }
}
void Force(const std::string& dir, const char* governorFile) {
    std::string gov = dir + "/" + governorFile;
    std::string avail = ReadFile(dir + "/" + (strstr(governorFile, "scaling") ? "scaling_available_governors" : "available_governors"));
    std::string old = ReadFile(gov);
    if (old.empty()) return;
    if (avail.find("performance") != std::string::npos) {
        if (WriteFile(gov, "performance")) {
            sSaved.push_back({ gov, old });
            ArmLog("perf: %s set to performance (was %s)\n", gov.c_str(), old.c_str());
        } else {
            ArmLog("perf: could not write %s\n", gov.c_str());
        }
    } else {
        ArmLog("perf: %s has no performance governor (available: %s)\n", dir.c_str(), avail.c_str());
    }
}
}

extern "C" void ArmPerfRestore(void) {
    for (const Saved& s : sSaved) WriteFile(s.path, s.value);
    sSaved.clear();
}

extern "C" void ArmPerfStart(void) {
    Describe("at start");
    if (!ArmCfgInt("perf", 0)) return;
    for (const std::string& d : Glob("/sys/devices/system/cpu/cpu[0-9]*/cpufreq")) Force(d, "scaling_governor");
    for (const std::string& d : Glob("/sys/class/devfreq/*")) Force(d, "governor");
    Describe("after");
    atexit(ArmPerfRestore);
}

// Called from the display swap; logs the speeds the chips are really running at every 10 s
extern "C" void ArmPerfTick(void) {
    static long long last;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    long long now = ts.tv_sec * 1000ll + ts.tv_nsec / 1000000;
    if (!last) last = now;
    if (now - last < 10000) return;
    last = now;
    std::string s;
    for (const std::string& d : Glob("/sys/devices/system/cpu/cpu[0-9]*/cpufreq")) s += " cpu " + ReadFile(d + "/scaling_cur_freq") + "kHz";
    for (const std::string& d : Glob("/sys/class/devfreq/*")) s += " gpu/bus " + ReadFile(d + "/cur_freq") + "Hz";
    ArmLog("perf: speeds now:%s\n", s.c_str());
    // where the CPU goes: each thread's share of one core over these 10 s (user and kernel time), and the machine's idle time
    {
        static std::map<int, std::pair<long, long>> prev;
        static long long prevNow;
        static long prevIdle, prevAll;
        const double secs = prevNow ? (now - prevNow) / 1000.0 : 0;
        const long hz = sysconf(_SC_CLK_TCK);
        std::string line;
        if (DIR* d = opendir("/proc/self/task")) {
            while (dirent* e = readdir(d)) {
                int tid = atoi(e->d_name);
                if (tid <= 0) continue;
                char path[64], buf[512];
                snprintf(path, sizeof path, "/proc/self/task/%d/stat", tid);
                FILE* f = fopen(path, "r");
                if (!f) continue;
                size_t n = fread(buf, 1, sizeof buf - 1, f);
                buf[n] = 0;
                fclose(f);
                char* rp = strrchr(buf, ')');
                if (!rp) continue;
                long ut = 0, st = 0;
                // fields after "(comm) ": state ppid pgrp session tty tpgid flags minflt cminflt majflt cmajflt utime stime
                if (sscanf(rp + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %ld %ld", &ut, &st) != 2) continue;
                auto it = prev.find(tid);
                if (secs > 0 && it != prev.end()) {
                    double u = (ut - it->second.first) * 100.0 / hz / secs, k = (st - it->second.second) * 100.0 / hz / secs;
                    if (u + k >= 1.0) {
                        char t[64];
                        snprintf(t, sizeof t, " [%d: %.0f%% user %.0f%% kernel]", tid, u, k);
                        line += t;
                    }
                }
                prev[tid] = { ut, st };
            }
            closedir(d);
        }
        long idle = 0, all = 0;
        if (FILE* f = fopen("/proc/stat", "r")) {
            long v[8] = {0};
            if (fscanf(f, "cpu %ld %ld %ld %ld %ld %ld %ld %ld", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) >= 4) {
                idle = v[3] + v[4];
                for (int i = 0; i < 8; i++) all += v[i];
            }
            fclose(f);
        }
        if (secs > 0 && all > prevAll)
            ArmLog("perf: threads (of one core each; main thread is %d):%s; machine idle %.0f%%\n", (int)getpid(), line.c_str(), (idle - prevIdle) * 100.0 / (all - prevAll));
        prevNow = now; prevIdle = idle; prevAll = all;
    }
}
