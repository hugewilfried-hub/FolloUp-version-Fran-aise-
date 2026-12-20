#include "sound_preferences.h"

#include <algorithm>
#include <atomic>
#include <cstdint>

#include "audio_codec.h"
#include "esp_log.h"
#include "nvs.h"
#include "recording_session_service.h"
#include "system_sound_service.h"
#include "waveshare_board.h"

namespace sound_preferences {
namespace {

constexpr const char* kTag = "SoundPrefs";
constexpr const char* kNvsNamespace = "sound_prefs";
constexpr const char* kButtonSoundsKey = "btn_sounds";
constexpr const char* kSignalSoundsKey = "signal_snd";
constexpr const char* kClipPlaybackKey = "clip_replay";
constexpr const char* kVolumeKey = "volume_lvl";

// Codec volume per level. esp_codec_dev maps 0..100 linearly onto -50..0 dB, so these
// steps are roughly 6 dB apart; level 5 is the board's previous fixed volume.
constexpr int kCodecVolumeForLevel[kMaxVolumeLevel + 1] = {0, 50, 62, 75, 88, 100};

std::atomic<bool> s_button_sounds{true};
std::atomic<bool> s_signal_sounds{true};
std::atomic<int> s_volume_level{kMaxVolumeLevel};

uint32_t ButtonCueMask()
{
    return SystemSoundService::CueBit(SoundCue::kButtonActivate) |
           SystemSoundService::CueBit(SoundCue::kNavigationMove);
}

uint32_t SignalCueMask()
{
    uint32_t mask = 0;
    for (uint32_t cue = 0; cue <= static_cast<uint32_t>(SoundCue::kVolume); ++cue) {
        mask |= 1U << cue;
    }
    // The volume sample stays audible so a volume change can always be heard.
    return mask & ~ButtonCueMask() & ~SystemSoundService::CueBit(SoundCue::kVolume);
}

void ApplyMutedCues()
{
    uint32_t mask = 0;
    if (!s_button_sounds.load()) {
        mask |= ButtonCueMask();
    }
    if (!s_signal_sounds.load()) {
        mask |= SignalCueMask();
    }
    SystemSoundService::GetInstance().SetMutedCues(mask);
}

void ApplyVolume()
{
    AudioCodec* codec = waveshare_board::GetAudioCodec();
    if (codec == nullptr) {
        return;
    }
    const int level = std::clamp(s_volume_level.load(), kMinVolumeLevel, kMaxVolumeLevel);
    codec->SetOutputVolume(kCodecVolumeForLevel[level]);
}

uint8_t ReadU8(nvs_handle_t handle, const char* key, uint8_t fallback)
{
    uint8_t value = 0;
    return nvs_get_u8(handle, key, &value) == ESP_OK ? value : fallback;
}

void WriteU8(const char* key, uint8_t value)
{
    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_u8(handle, key, value);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
    }
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "Failed to save %s: %s", key, esp_err_to_name(err));
    }
}

}  // namespace

void Load()
{
    bool clip_playback = true;
    nvs_handle_t handle = 0;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) == ESP_OK) {
        s_button_sounds = ReadU8(handle, kButtonSoundsKey, 1) != 0;
        s_signal_sounds = ReadU8(handle, kSignalSoundsKey, 1) != 0;
        clip_playback = ReadU8(handle, kClipPlaybackKey, 1) != 0;
        s_volume_level = std::clamp(static_cast<int>(ReadU8(handle, kVolumeKey, kMaxVolumeLevel)),
                                    kMinVolumeLevel,
                                    kMaxVolumeLevel);
        nvs_close(handle);
    }
    ApplyMutedCues();
    ApplyVolume();
    recording_session_service::SetClipPlaybackEnabled(clip_playback);
    ESP_LOGI(kTag, "Loaded: button sounds %d, signals %d, replay %d, volume %d/%d",
             s_button_sounds.load(), s_signal_sounds.load(), clip_playback,
             s_volume_level.load(), kMaxVolumeLevel);
}

bool ButtonSoundsEnabled()
{
    return s_button_sounds.load();
}

bool SignalSoundsEnabled()
{
    return s_signal_sounds.load();
}

bool ClipPlaybackEnabled()
{
    return recording_session_service::ClipPlaybackEnabled();
}

int VolumeLevel()
{
    return s_volume_level.load();
}

void SetButtonSoundsEnabled(bool enabled)
{
    s_button_sounds = enabled;
    ApplyMutedCues();
    WriteU8(kButtonSoundsKey, enabled ? 1 : 0);
    ESP_LOGI(kTag, "Button sounds %s", enabled ? "on" : "off");
}

void SetSignalSoundsEnabled(bool enabled)
{
    s_signal_sounds = enabled;
    ApplyMutedCues();
    WriteU8(kSignalSoundsKey, enabled ? 1 : 0);
    ESP_LOGI(kTag, "Signal sounds %s", enabled ? "on" : "off");
}

void SetClipPlaybackEnabled(bool enabled)
{
    recording_session_service::SetClipPlaybackEnabled(enabled);
    WriteU8(kClipPlaybackKey, enabled ? 1 : 0);
}

void SetFullOutputVolume(bool full)
{
    if (!full) {
        ApplyVolume();
        return;
    }
    AudioCodec* codec = waveshare_board::GetAudioCodec();
    if (codec != nullptr) {
        codec->SetOutputVolume(100);
    }
}

void CycleVolumeLevel()
{
    int level = s_volume_level.load() + 1;
    if (level > kMaxVolumeLevel) {
        level = kMinVolumeLevel;
    }
    s_volume_level = level;
    ApplyVolume();
    WriteU8(kVolumeKey, static_cast<uint8_t>(level));
    ESP_LOGI(kTag, "Volume level %d/%d", level, kMaxVolumeLevel);
    SystemSoundService::GetInstance().PlayCue(SoundCue::kVolume);
}

}  // namespace sound_preferences
