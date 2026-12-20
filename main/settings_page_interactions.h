#ifndef SETTINGS_PAGE_INTERACTIONS_H_
#define SETTINGS_PAGE_INTERACTIONS_H_

#include <cstdint>
#include <functional>

#include "page_action_result.h"
#include "settings_page_coordinator.h"

namespace settings_page_interactions {

enum class ActivateIntent : uint8_t {
    kNone = 0,
    kShowHome,
    kShowWifi,
    kShowTime,
    kForceRefresh,
    kToggleWifi,
    kToggleAccessPoint,
    kToggleButtonSound,
    kToggleClipPlayback,
    kToggleSignalSound,
    kCycleVolume,
    kCycleSleepDelay,
    kToggleMotionWake,
    kEnableOtg,
    kShowFormatSdModal,
    kShowOnboarding,
    kChangeJournalCode,
};

struct ActivateResult {
    ActivateIntent intent = ActivateIntent::kNone;
    bool handled = false;
    bool play_activate_cue = false;
};

using FocusMoveResult = page_actions::FocusMoveOutcome;

struct ActivateCallbacks {
    std::function<void()> show_home;
    std::function<void()> show_wifi;
    std::function<void()> show_time;
    std::function<void()> force_refresh;
    std::function<void()> toggle_wifi;
    std::function<void()> toggle_access_point;
    std::function<void()> toggle_button_sound;
    std::function<void()> toggle_clip_playback;
    std::function<void()> toggle_signal_sound;
    std::function<void()> cycle_volume;
    std::function<void()> cycle_sleep_delay;
    std::function<void()> toggle_motion_wake;
    std::function<void()> enable_otg;
    std::function<void()> show_format_sd_modal;
    std::function<void()> show_onboarding;
    std::function<void()> change_journal_code;
};

ActivateResult HandlePrimaryActivate(const SettingsPageCoordinator& coordinator);
void ApplyPrimaryActivateResult(const ActivateResult& result,
                               const ActivateCallbacks& callbacks);
FocusMoveResult HandleMoveFocus(SettingsPageCoordinator& coordinator, int delta);

}  // namespace settings_page_interactions

#endif  // SETTINGS_PAGE_INTERACTIONS_H_
