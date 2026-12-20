#ifndef EPAPER_UI_SETTINGS_PAGE_H_
#define EPAPER_UI_SETTINGS_PAGE_H_

#include <cstdint>
#include <string_view>

#include "epaper_ui/button.h"
#include "epaper_ui/global_footer.h"
#include "epaper_ui/menu_toggle.h"
#include "epaper_ui/sd_status.h"
#include "epaper_ui/status_bar.h"

namespace epaper_ui {

enum class SettingsPageItemId : uint8_t {
    kNone = 0,
    kWifiToggle,
    kAccessPointToggle,
    kEnableOtgButton,
    kFormatSdButton,
    kManualOnboardingButton,
    kButtonSoundToggle,
    kClipPlaybackToggle,
    kSignalSoundToggle,
    kVolumeRow,
    kSleepDelayRow,
    kMotionWakeToggle,
    kJournalCodeButton,
};

// A settings row showing a level as a row of bars (e.g. speaker volume).
struct SettingsLevelRowState {
    std::string_view label_text = {};
    int level = 0;
    int max_level = 5;
    bool focused = false;
};

// A settings row showing a short value in a pill (e.g. the sleep delay "3 min").
struct SettingsValueRowState {
    std::string_view label_text = {};
    std::string_view value_text = {};
    bool focused = false;
};

struct SettingsPageState {
    int navigation_focus_index = -1;
    std::string_view title_text = "Settings";
    MenuToggleState wifi_toggle = {};
    MenuToggleState access_point_toggle = {};
    MenuToggleState button_sound_toggle = {};
    MenuToggleState clip_playback_toggle = {};
    MenuToggleState signal_sound_toggle = {};
    SettingsLevelRowState volume_row = {};
    SettingsValueRowState sleep_delay_row = {};
    MenuToggleState motion_wake_toggle = {};
    SdStatusState storage_status = {};
    ButtonState enable_otg_button = {};
    ButtonState format_sd_button = {};
    ButtonState manual_onboarding_button = {};
    ButtonState journal_code_button = {};
};

UiRect SettingsPageItemBounds(int portrait_width,
                              int portrait_height,
                              const SettingsPageState& state,
                              SettingsPageItemId item);
UiRect SettingsPageItemVisualBounds(int portrait_width,
                                    int portrait_height,
                                    const SettingsPageState& state,
                                    SettingsPageItemId item);
bool HitTestSettingsPageItem(int portrait_width,
                             int portrait_height,
                             const SettingsPageState& state,
                             int x,
                             int y,
                             SettingsPageItemId* item);
void DrawSettingsPage(uint8_t* framebuffer,
                      int raw_width,
                      int raw_height,
                      int portrait_width,
                      int portrait_height,
                      const SettingsPageState& state,
                      const StatusBarState& status_bar_state,
                      const GlobalFooterState& footer_state);

}  // namespace epaper_ui

#endif  // EPAPER_UI_SETTINGS_PAGE_H_
