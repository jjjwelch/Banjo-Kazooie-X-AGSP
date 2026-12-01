#pragma once
#ifdef LUS_ARM
#include "ship/audio/AudioPlayer.h"

namespace Ship {
// The console's sound: ALSA, opened by dlopen (the static SDL has no audio driver). "default" first, then plughw:0,0
// and hw:0,0; retried while the game runs, as the frontend that launched it can hold the device a moment longer.
class AlsaAudioPlayer : public AudioPlayer {
  public:
    AlsaAudioPlayer(AudioSettings settings) : AudioPlayer(settings) {}
    ~AlsaAudioPlayer() {}
    int32_t Buffered() override;

  protected:
    bool DoInit() override;
    void DoClose() override {}
    void DoPlay(const uint8_t* buf, size_t len) override;
};
} // namespace Ship
#endif
