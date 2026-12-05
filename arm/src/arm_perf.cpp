// Clock speeds on the console: logs what the CPU and the GPU are running at, and (bk.ini perf=1) asks both to stay at
// their top speed while the game runs, then puts the old settings back on exit.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glob.h>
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
}
