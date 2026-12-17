#ifndef SLEEP_PREFERENCES_H_
#define SLEEP_PREFERENCES_H_

#include <cstdint>

// Settings-page sleep choices: how long the device stays idle before it sleeps, and
// whether moving it wakes it.
// Stored in NVS; pushed to device_sleep_runtime when it changes.
namespace sleep_preferences {

// Reads the saved delay (3 minutes by default). Call after nvs_flash_init().
void Load();

// Idle delay before sleep, in seconds. 0 means the device never sleeps on its own.
uint32_t SleepDelaySeconds();
// Short label for the Settings row: "1 min", "30 min" or "Jamais".
const char* SleepDelayLabel();
// Steps to the next delay (wrapping round), saves it and applies it right away.
void CycleSleepDelay();

// Whether moving the device wakes it from the first sleep stage (off by default: only
// the buttons wake it).
bool MotionWakeEnabled();
void SetMotionWakeEnabled(bool enabled);

}  // namespace sleep_preferences

#endif  // SLEEP_PREFERENCES_H_
