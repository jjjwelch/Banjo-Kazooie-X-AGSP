#include "libultraship/libultraship.h"

#ifdef LUS_ARM
// The console: a save is 64 or so writes of 8 bytes, each one opening, writing and closing the file on the flash (20-50 ms
// in all, at every map change that saves). The 512 bytes are kept in memory, the file written once, 150 ms after the last
// write (and at exit: LusArm_FlushSave).
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
static std::mutex sSaveMutex;
static std::condition_variable sSaveCv;
static uint8_t sSaveCache[512];
static bool sSaveLoaded, sSaveDirty, sSaveThread;
static std::chrono::steady_clock::time_point sSaveLast;

static bool SaveLoadLocked() {
    if (sSaveLoaded) return true;
    FILE* fp = fopen(Ship::Context::GetPathRelativeToAppDirectory("default.sav").c_str(), "rb");
    if (fp == NULL) return false;
    const bool ok = fread(sSaveCache, 1, 512, fp) == 512;
    fclose(fp);
    sSaveLoaded = ok;
    return ok;
}

static void SaveWriteLocked() {
    sSaveDirty = false;
    FILE* fp = fopen(Ship::Context::GetPathRelativeToAppDirectory("default.sav").c_str(), "wb");
    if (fp == NULL) return;
    fwrite(sSaveCache, 1, 512, fp);
    fclose(fp);
}

static void SaveThread() {
    std::unique_lock<std::mutex> lock(sSaveMutex);
    for (;;) {
        if (!sSaveDirty) {
            sSaveCv.wait(lock);
        } else if (std::chrono::steady_clock::now() - sSaveLast >= std::chrono::milliseconds(150)) {
            SaveWriteLocked();
        } else {
            sSaveCv.wait_for(lock, std::chrono::milliseconds(50));
        }
    }
}

extern "C" void LusArm_FlushSave(void) {
    std::lock_guard<std::mutex> lock(sSaveMutex);
    if (sSaveDirty) SaveWriteLocked();
}

extern "C" {
int32_t osEepromProbe(OSMesgQueue* mq) {
    return EEPROM_TYPE_4K;
}

int32_t osEepromLongRead(OSMesgQueue* mq, uint8_t address, uint8_t* buffer, int32_t length) {
    std::lock_guard<std::mutex> lock(sSaveMutex);
    if (!SaveLoadLocked()) return -1;
    memcpy(buffer, sSaveCache + address * 8, length);
    return 0;
}

int32_t osEepromRead(OSMesgQueue* mq, u8 address, u8* buffer) {
    return osEepromLongRead(mq, address, buffer, 8);
}

int32_t osEepromLongWrite(OSMesgQueue* mq, uint8_t address, uint8_t* buffer, int32_t length) {
    std::lock_guard<std::mutex> lock(sSaveMutex);
    if (!SaveLoadLocked()) {
        memset(sSaveCache, 0, sizeof sSaveCache); // (no file yet: a new one, as the first write made it)
        sSaveLoaded = true;
    }
    memcpy(sSaveCache + address * 8, buffer, length);
    sSaveDirty = true;
    sSaveLast = std::chrono::steady_clock::now();
    if (!sSaveThread) {
        sSaveThread = true;
        std::thread(SaveThread).detach();
    }
    sSaveCv.notify_all();
    return 0;
}

int32_t osEepromWrite(OSMesgQueue* mq, uint8_t address, uint8_t* buffer) {
    return osEepromLongWrite(mq, address, buffer, 8);
}
}
#else
extern "C" {

int32_t osEepromProbe(OSMesgQueue* mq) {
    return EEPROM_TYPE_4K;
}

int32_t osEepromLongRead(OSMesgQueue* mq, uint8_t address, uint8_t* buffer, int32_t length) {
    u8 content[512];
    s32 ret = -1;

    const std::string save_file = Ship::Context::GetPathRelativeToAppDirectory("default.sav");
    FILE* fp = fopen(save_file.c_str(), "rb");
    if (fp == NULL) {
        return -1;
    }
    if (fread(content, 1, 512, fp) == 512) {
        memcpy(buffer, content + address * 8, length);
        ret = 0;
    }
    fclose(fp);

    return ret;
}

int32_t osEepromRead(OSMesgQueue* mq, u8 address, u8* buffer) {
    return osEepromLongRead(mq, address, buffer, 8);
}

int32_t osEepromLongWrite(OSMesgQueue* mq, uint8_t address, uint8_t* buffer, int32_t length) {
    u8 content[512] = { 0 };
    if (address != 0 || length != 512) {
        osEepromLongRead(mq, 0, content, 512);
    }
    memcpy(content + address * 8, buffer, length);

    const std::string save_file = Ship::Context::GetPathRelativeToAppDirectory("default.sav");
    FILE* fp = fopen(save_file.c_str(), "wb");
    if (fp == NULL) {
        return -1;
    }
    s32 ret = fwrite(content, 1, 512, fp) == 512 ? 0 : -1;
    fclose(fp);
    return ret;
}

int32_t osEepromWrite(OSMesgQueue* mq, uint8_t address, uint8_t* buffer) {
    return osEepromLongWrite(mq, address, buffer, 8);
}
}
#endif
