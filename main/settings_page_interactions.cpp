#include "settings_page_interactions.h"

#include "shared_page_interactions.h"

namespace settings_page_interactions {

ActivateResult HandlePrimaryActivate(const SettingsPageCoordinator& coordinator)
{
    const ActivateResult footer_result =
        shared_page_interactions::HandleFooterPrimaryActivate<ActivateResult>(
            coordinator,
            ActivateIntent::kShowHome,
            ActivateIntent::kForceRefresh,
            ActivateIntent::kShowWifi,
            ActivateIntent::kShowTime);
    if (footer_result.handled) {
        return footer_result;
    }

    if (coordinator.IsRoleFocused(page_navigation::NavigationItemRole::kSettingsWifiToggle)) {
        return {
            .intent = ActivateIntent::kToggleWifi,
            .handled = true,
            .play_activate_cue = true,
        };
    }
    if (coordinator.IsRoleFocused(
            page_navigation::NavigationItemRole::kSettingsEnableApToggle)) {
        return {
            .intent = ActivateIntent::kToggleAccessPoint,
            .handled = true,
            .play_activate_cue = true,
        };
    }
    if (coordinator.IsRoleFocused(
            page_navigation::NavigationItemRole::kSettingsButtonSoundToggle)) {
        return {
            .intent = ActivateIntent::kToggleButtonSound,
            .handled = true,
            .play_activate_cue = true,
        };
    }
    if (coordinator.IsRoleFocused(
            page_navigation::NavigationItemRole::kSettingsClipPlaybackToggle)) {
        return {
            .intent = ActivateIntent::kToggleClipPlayback,
            .handled = true,
            .play_activate_cue = true,
        };
    }
    if (coordinator.IsRoleFocused(
            page_navigation::NavigationItemRole::kSettingsSignalSoundToggle)) {
        return {
            .intent = ActivateIntent::kToggleSignalSound,
            .handled = true,
            .play_activate_cue = true,
        };
    }
    if (coordinator.IsRoleFocused(page_navigation::NavigationItemRole::kSettingsVolumeRow)) {
        // No click cue: the volume change plays its own sample at the new level.
        return {
            .intent = ActivateIntent::kCycleVolume,
            .handled = true,
            .play_activate_cue = false,
        };
    }
    if (coordinator.IsRoleFocused(
            page_navigation::NavigationItemRole::kSettingsSleepDelayRow)) {
        return {
            .intent = ActivateIntent::kCycleSleepDelay,
            .handled = true,
            .play_activate_cue = true,
        };
    }
    if (coordinator.IsRoleFocused(
            page_navigation::NavigationItemRole::kSettingsMotionWakeToggle)) {
        return {
            .intent = ActivateIntent::kToggleMotionWake,
            .handled = true,
            .play_activate_cue = true,
        };
    }
    if (coordinator.IsRoleFocused(
            page_navigation::NavigationItemRole::kSettingsEnableOtgButton)) {
        return {
            .intent = ActivateIntent::kEnableOtg,
            .handled = true,
            .play_activate_cue = true,
        };
    }
    if (coordinator.IsRoleFocused(
            page_navigation::NavigationItemRole::kSettingsFormatSdButton)) {
        return {
            .intent = ActivateIntent::kShowFormatSdModal,
            .handled = true,
            .play_activate_cue = true,
        };
    }
    if (coordinator.IsRoleFocused(
            page_navigation::NavigationItemRole::kSettingsManualOnboardingButton)) {
        return {
            .intent = ActivateIntent::kShowOnboarding,
            .handled = true,
            .play_activate_cue = true,
        };
    }
    if (coordinator.IsRoleFocused(
            page_navigation::NavigationItemRole::kSettingsJournalCodeButton)) {
        return {
            .intent = ActivateIntent::kChangeJournalCode,
            .handled = true,
            .play_activate_cue = true,
        };
    }

    return {};
}

void ApplyPrimaryActivateResult(const ActivateResult& result,
                                const ActivateCallbacks& callbacks)
{
    if (!result.handled) {
        return;
    }

    switch (result.intent) {
        case ActivateIntent::kShowHome:
            if (callbacks.show_home) {
                callbacks.show_home();
            }
            return;
        case ActivateIntent::kShowWifi:
            if (callbacks.show_wifi) {
                callbacks.show_wifi();
            }
            return;
        case ActivateIntent::kShowTime:
            if (callbacks.show_time) {
                callbacks.show_time();
            }
            return;
        case ActivateIntent::kForceRefresh:
            if (callbacks.force_refresh) {
                callbacks.force_refresh();
            }
            return;
        case ActivateIntent::kToggleWifi:
            if (callbacks.toggle_wifi) {
                callbacks.toggle_wifi();
            }
            return;
        case ActivateIntent::kToggleAccessPoint:
            if (callbacks.toggle_access_point) {
                callbacks.toggle_access_point();
            }
            return;
        case ActivateIntent::kToggleButtonSound:
            if (callbacks.toggle_button_sound) {
                callbacks.toggle_button_sound();
            }
            return;
        case ActivateIntent::kToggleClipPlayback:
            if (callbacks.toggle_clip_playback) {
                callbacks.toggle_clip_playback();
            }
            return;
        case ActivateIntent::kToggleSignalSound:
            if (callbacks.toggle_signal_sound) {
                callbacks.toggle_signal_sound();
            }
            return;
        case ActivateIntent::kCycleVolume:
            if (callbacks.cycle_volume) {
                callbacks.cycle_volume();
            }
            return;
        case ActivateIntent::kCycleSleepDelay:
            if (callbacks.cycle_sleep_delay) {
                callbacks.cycle_sleep_delay();
            }
            return;
        case ActivateIntent::kToggleMotionWake:
            if (callbacks.toggle_motion_wake) {
                callbacks.toggle_motion_wake();
            }
            return;
        case ActivateIntent::kEnableOtg:
            if (callbacks.enable_otg) {
                callbacks.enable_otg();
            }
            return;
        case ActivateIntent::kShowFormatSdModal:
            if (callbacks.show_format_sd_modal) {
                callbacks.show_format_sd_modal();
            }
            return;
        case ActivateIntent::kShowOnboarding:
            if (callbacks.show_onboarding) {
                callbacks.show_onboarding();
            }
            return;
        case ActivateIntent::kChangeJournalCode:
            if (callbacks.change_journal_code) {
                callbacks.change_journal_code();
            }
            return;
        case ActivateIntent::kNone:
        default:
            return;
    }
}

FocusMoveResult HandleMoveFocus(SettingsPageCoordinator& coordinator, int delta)
{
    return shared_page_interactions::HandleMoveFocus(coordinator, delta);
}

}  // namespace settings_page_interactions
