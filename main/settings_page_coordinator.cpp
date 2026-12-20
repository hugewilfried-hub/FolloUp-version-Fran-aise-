#include "settings_page_coordinator.h"

#include "sleep_preferences.h"
#include "sound_preferences.h"

#include <cstdio>
#include <string>

namespace {

std::string FormatStorageBytes(uint64_t bytes)
{
    constexpr uint64_t kKilobyte = 1024ULL;
    constexpr uint64_t kMegabyte = 1024ULL * kKilobyte;
    constexpr uint64_t kGigabyte = 1024ULL * kMegabyte;

    char buffer[32] = {};
    if (bytes >= kGigabyte) {
        std::snprintf(buffer,
                      sizeof(buffer),
                      "%.1f Go libres",
                      static_cast<double>(bytes) / static_cast<double>(kGigabyte));
    } else if (bytes >= kMegabyte) {
        std::snprintf(buffer,
                      sizeof(buffer),
                      "%.1f Mo libres",
                      static_cast<double>(bytes) / static_cast<double>(kMegabyte));
    } else if (bytes >= kKilobyte) {
        std::snprintf(buffer,
                      sizeof(buffer),
                      "%.1f Ko libres",
                      static_cast<double>(bytes) / static_cast<double>(kKilobyte));
    } else {
        std::snprintf(buffer,
                      sizeof(buffer),
                      "%llu o libres",
                      static_cast<unsigned long long>(bytes));
    }
    // French decimal separator: 29.7 -> 29,7.
    std::string text(buffer);
    for (char& c : text) {
        if (c == '.') {
            c = ',';
        }
    }
    return text;
}

}  // namespace

SettingsPageCoordinator::SettingsPageCoordinator() = default;

void SettingsPageCoordinator::Show()
{
    focus_.Configure(navigation_model_.item_count, 0);
}

bool SettingsPageCoordinator::MoveFocus(int delta)
{
    return focus_.Move(delta);
}

bool SettingsPageCoordinator::SetFocusIndex(int index)
{
    return focus_.SetIndex(index);
}

bool SettingsPageCoordinator::IsRoleFocused(page_navigation::NavigationItemRole role) const
{
    return navigation_model_.IsRoleSelected(focus_.index(), role);
}

epaper_ui::SettingsPageState SettingsPageCoordinator::BuildState(
    const wifi_service::UiState& wifi_state,
    const storage_service::Snapshot& storage_snapshot) const
{
    storage_service::StorageStats storage_stats = {};
    const bool allow_live_storage_stats =
        !storage_service::IsWriteBusy() &&
        storage_snapshot.mode != storage_service::Mode::kFormatting;
    const bool has_storage_stats =
        allow_live_storage_stats && storage_service::GetStorageStats(&storage_stats);

    epaper_ui::SettingsPageState state = {};
    state.navigation_focus_index = focus_.index();
    state.title_text = "Réglages";
    state.wifi_toggle = {
        .label_text = "Wi-Fi",
        .toggle_state = BuildToggleState(
            wifi_state.wifi_enabled,
            IsRoleFocused(page_navigation::NavigationItemRole::kSettingsWifiToggle)),
    };
    state.access_point_toggle = {
        .label_text = "Point d'accès",
        .toggle_state = BuildToggleState(
            wifi_state.access_point_mode,
            IsRoleFocused(page_navigation::NavigationItemRole::kSettingsEnableApToggle)),
    };
    state.button_sound_toggle = {
        .label_text = "Son des touches",
        .toggle_state = BuildToggleState(
            sound_preferences::ButtonSoundsEnabled(),
            IsRoleFocused(page_navigation::NavigationItemRole::kSettingsButtonSoundToggle)),
    };
    state.clip_playback_toggle = {
        .label_text = "Relire les notes",
        .toggle_state = BuildToggleState(
            sound_preferences::ClipPlaybackEnabled(),
            IsRoleFocused(page_navigation::NavigationItemRole::kSettingsClipPlaybackToggle)),
    };
    state.signal_sound_toggle = {
        .label_text = "Signaux sonores",
        .toggle_state = BuildToggleState(
            sound_preferences::SignalSoundsEnabled(),
            IsRoleFocused(page_navigation::NavigationItemRole::kSettingsSignalSoundToggle)),
    };
    state.volume_row = {
        .label_text = "Volume",
        .level = sound_preferences::VolumeLevel(),
        .max_level = sound_preferences::kMaxVolumeLevel,
        .focused = IsRoleFocused(page_navigation::NavigationItemRole::kSettingsVolumeRow),
    };
    state.sleep_delay_row = {
        .label_text = "Mise en veille",
        .value_text = sleep_preferences::SleepDelayLabel(),
        .focused =
            IsRoleFocused(page_navigation::NavigationItemRole::kSettingsSleepDelayRow),
    };
    state.motion_wake_toggle = {
        .label_text = "Réveil mouvement",
        .toggle_state = BuildToggleState(
            sleep_preferences::MotionWakeEnabled(),
            IsRoleFocused(page_navigation::NavigationItemRole::kSettingsMotionWakeToggle)),
    };

    state.storage_status.has_sd_card =
        storage_snapshot.inserted && storage_snapshot.mounted && has_storage_stats;
    if (state.storage_status.has_sd_card) {
        state.storage_status.free_space_text = FormatStorageBytes(storage_stats.free_bytes);
        state.storage_status.used_percent = storage_stats.used_percent;
    }

    // Label tracks the mode so the button reads correctly if the page is revisited while
    // OTG is active or mid-transition.
    std::string_view otg_label = "Activer l'OTG";
    if (storage_snapshot.mode == storage_service::Mode::kUsbMounted) {
        otg_label = "Quitter l'OTG";
    } else if (storage_snapshot.mode == storage_service::Mode::kEnteringUsbMode) {
        otg_label = "Activation…";
    } else if (storage_snapshot.mode == storage_service::Mode::kExitingUsbMode) {
        otg_label = "Arrêt de l'OTG";
    }
    state.enable_otg_button = {
        .label_text = otg_label,
        .selected =
            IsRoleFocused(page_navigation::NavigationItemRole::kSettingsEnableOtgButton),
    };

    std::string_view format_label = "Formater la SD";
    if (storage_snapshot.mode == storage_service::Mode::kFormatting ||
        (storage_snapshot.operation == storage_service::Operation::kFormatSd &&
         storage_snapshot.phase == storage_service::OperationPhase::kStarted)) {
        format_label = "Formatage SD";
    }
    state.format_sd_button = {
        .label_text = format_label,
        .selected =
            IsRoleFocused(page_navigation::NavigationItemRole::kSettingsFormatSdButton),
    };
    state.manual_onboarding_button = {
        .label_text = "Guide",
        .selected = IsRoleFocused(
            page_navigation::NavigationItemRole::kSettingsManualOnboardingButton),
    };
    state.journal_code_button = {
        .label_text = "Code journal",
        .selected =
            IsRoleFocused(page_navigation::NavigationItemRole::kSettingsJournalCodeButton),
    };
    return state;
}

epaper_ui::ToggleVisualState SettingsPageCoordinator::BuildToggleState(bool enabled, bool focused)
{
    if (focused) {
        return enabled ? epaper_ui::ToggleVisualState::kFocusOn
                       : epaper_ui::ToggleVisualState::kFocusOff;
    }
    return enabled ? epaper_ui::ToggleVisualState::kOn
                   : epaper_ui::ToggleVisualState::kOff;
}
