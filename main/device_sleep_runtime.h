#ifndef DEVICE_SLEEP_RUNTIME_H_
#define DEVICE_SLEEP_RUNTIME_H_

#include <cstdint>

#include "button_service.h"
#include "esp_err.h"

namespace device_sleep_runtime {

using ShutdownPendingProvider = bool (*)(void* context);

struct AutoSleepSettings {
    bool enabled = true;
    uint32_t display_sleep_timeout_seconds = 30;
    uint32_t light_sleep_timeout_seconds = 90;
    bool motion_wake_enabled = true;
    bool interaction_wake_enabled = true;
};

void SetShutdownPendingProvider(ShutdownPendingProvider provider, void* context);
// Called just before the display goes to sleep (and before the screen is redrawn with the
// sleep indicator), e.g. so the private journal locks and shows its code screen instead.
void SetBeforeDisplaySleepListener(void (*listener)());
esp_err_t StartAutoSleep(const AutoSleepSettings& settings);
// Light-sleep delay matching an idle delay chosen in Settings (0 = never sleeps).
uint32_t LightSleepDelayFor(uint32_t sleep_delay_seconds);
// Applies a new idle delay chosen in Settings, keeping the other auto-sleep settings.
esp_err_t SetSleepDelay(uint32_t sleep_delay_seconds);
// Turns waking on movement on or off, keeping the other auto-sleep settings.
esp_err_t SetMotionWakeEnabled(bool enabled);
esp_err_t StartMotionPolling();
void NotifyUserActivity();
// Diagnostic: logs the last light-sleep step reached before a crash / watchdog reset.
void LogLastSleepStep();
// Draws the full-screen "Éteint" picture; it stays on the e-paper once power is cut.
esp_err_t ShowPowerOffScreen();

// Marks the POWER_OK press that is waking the device so it only wakes.
//
// Every event that press produces is swallowed by ConsumeWakeOnlyPowerButtonEvent
// until the gesture resolves, with one deliberate exception: DOUBLE_CLICK is let
// through, so waking and toggling the lock screen stays a single gesture. Armed by
// the light-sleep exit path and by the display-sleep wake in app_shell.
void ArmPowerButtonWakeGesture(const char* reason);
bool ConsumeWakeOnlyPowerButtonEvent(const button_service::ButtonEventInfo& event);

}  // namespace device_sleep_runtime

#endif  // DEVICE_SLEEP_RUNTIME_H_
