#ifndef SYSTEM_SOUND_SERVICE_H_
#define SYSTEM_SOUND_SERVICE_H_

#include "audio_codec.h"

#include <cstdint>
#include <functional>

enum class SoundCue : uint8_t {
    kNavigationMove = 0,
    kButtonActivate,
    kCharging,
    kComplete,
    kInterrupt,
    kLock,
    kLowBattery,
    kModalNotification,
    kOnline,
    kSpeaking,
    kStartup,
    kToggleOff,
    kToggleOn,
    kUnlock,
    kVolume,
};

enum class SoundCuePlaybackResult : uint8_t {
    kCompleted = 0,
    kDebounced,
    kSuperseded,
    kInterrupted,
    kFailed,
};

class SystemSoundService {
public:
    static SystemSoundService& GetInstance();

    void Initialize(AudioCodec* codec);
    void PlayCue(SoundCue cue);
    void PlayCue(SoundCue cue, std::function<void(SoundCuePlaybackResult)> on_complete);

    // Silences cues without changing their timing contract: a muted cue still reports
    // kCompleted to its callback (immediately), so flows that wait on a cue -- such as
    // recording start -- carry on. Bit n of the mask mutes SoundCue value n.
    void SetMutedCues(uint32_t mask);
    static constexpr uint32_t CueBit(SoundCue cue)
    {
        return 1U << static_cast<uint32_t>(cue);
    }

private:
    SystemSoundService() = default;
};

#endif  // SYSTEM_SOUND_SERVICE_H_
