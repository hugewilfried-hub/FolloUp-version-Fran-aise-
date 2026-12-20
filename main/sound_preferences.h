#ifndef SOUND_PREFERENCES_H_
#define SOUND_PREFERENCES_H_

// User sound preferences shown on the Settings page: button click sounds, other sound
// signals (recording start/stop, menus, alerts), the replay of a take after recording,
// and the speaker volume. Stored in NVS and pushed to the services that own the
// behaviour (system_sound_service, recording_session_service, the audio codec).
namespace sound_preferences {

inline constexpr int kMinVolumeLevel = 1;
inline constexpr int kMaxVolumeLevel = 5;

// Reads the saved choices (everything on, full volume by default) and applies them.
// Call once at startup, after nvs_flash_init() and once the audio codec exists.
void Load();

bool ButtonSoundsEnabled();
bool SignalSoundsEnabled();
bool ClipPlaybackEnabled();
int VolumeLevel();

void SetButtonSoundsEnabled(bool enabled);
void SetSignalSoundsEnabled(bool enabled);
void SetClipPlaybackEnabled(bool enabled);
// Steps the volume up one level, wrapping from the loudest back to the quietest, and
// plays a short sample at the new level.
void CycleVolumeLevel();

// Story box: while a story is open the speaker runs at full codec volume (the story has its
// own volume, applied as a software gain); off restores the volume chosen in Settings.
void SetFullOutputVolume(bool full);

}  // namespace sound_preferences

#endif  // SOUND_PREFERENCES_H_
