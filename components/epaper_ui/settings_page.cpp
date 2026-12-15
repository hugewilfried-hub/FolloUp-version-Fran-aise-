#include "epaper_ui/settings_page.h"

#include <algorithm>
#include <utility>

#include "render_utils.h"

namespace epaper_ui {
namespace {

constexpr auto kTitleRole = design::TypographyRole::kHeadingH1;
constexpr int kSideInset = design::spacing::k16;
constexpr int kTopGap = design::spacing::k16;
constexpr int kTitleBottomGap = design::spacing::k16;
constexpr int kSectionGap = design::spacing::k16;
// Six rows share the top list. A focused toggle is 44 px plus its focus ring on each
// side; the settings rows use a 2 px ring gap (instead of 4) so the ring (60 px) fits
// inside a 62 px row and never covers the divider lines of its neighbours.
constexpr int kToggleFocusGap = 2;
constexpr int kToggleHeight = 62;
constexpr int kStorageButtonTopGap = design::spacing::k12;
// Volume row: five bars drawn where a toggle would sit, same footprint as the toggle.
constexpr int kLevelBarCount = 5;
// Sized to stay clear of the focus ring's rounded ends (the pill is 88x44, radius 22).
constexpr int kLevelBarWidth = 8;
constexpr int kLevelBarGap = 5;
constexpr int kLevelBarMinHeight = 8;
constexpr int kLevelBarStep = 6;
constexpr int kLevelBarOutline = 2;
constexpr int kButtonStackGap = design::spacing::k12;

struct Layout {
    UiRect wifi_toggle = {};
    UiRect access_point_toggle = {};
    UiRect button_sound_toggle = {};
    UiRect clip_playback_toggle = {};
    UiRect signal_sound_toggle = {};
    UiRect volume_row = {};
    UiRect storage_status = {};
    UiRect enable_otg_button = {};
    UiRect format_sd_button = {};
    UiRect manual_onboarding_button = {};
};

Layout BuildLayout(int portrait_width, int portrait_height, const SettingsPageState& state)
{
    (void)portrait_height;
    const int page_x = kSideInset;
    const int page_width = std::max(0, portrait_width - (2 * kSideInset));
    const int title_y = StatusBarHeight() + kTopGap;
    const int title_height = LineHeight(kTitleRole);

    const int rows_y = title_y + title_height + kTitleBottomGap;

    MenuToggleStyle row_style = {};
    row_style.width = page_width;
    row_style.height = kToggleHeight;
    const UiRect wifi_toggle = MenuToggleBounds(page_x, rows_y, row_style);
    const UiRect access_point_toggle = MenuToggleBounds(page_x, wifi_toggle.bottom(), row_style);
    const UiRect button_sound_toggle =
        MenuToggleBounds(page_x, access_point_toggle.bottom(), row_style);
    const UiRect signal_sound_toggle =
        MenuToggleBounds(page_x, button_sound_toggle.bottom(), row_style);
    const UiRect clip_playback_toggle =
        MenuToggleBounds(page_x, signal_sound_toggle.bottom(), row_style);
    const UiRect volume_row = MenuToggleBounds(page_x, clip_playback_toggle.bottom(), row_style);

    // No "Stockage" heading: the SD status line already reads "Stockage ext.".
    SdStatusStyle storage_style = {};
    storage_style.max_width = page_width;
    const UiRect storage_status = SdStatusBounds(
        page_x, volume_row.bottom() + kSectionGap, state.storage_status, storage_style);

    // OTG and Format SD share one line; the guide button gets the full width below.
    const int half_width = std::max(0, (page_width - kButtonStackGap) / 2);
    ButtonStyle otg_button_style = {};
    otg_button_style.width = half_width;
    const int button_y = storage_status.bottom() + kStorageButtonTopGap;
    const UiRect enable_otg_button =
        ButtonBounds(page_x, button_y, state.enable_otg_button, otg_button_style);

    ButtonStyle format_button_style = {};
    format_button_style.width = half_width;
    const UiRect format_sd_button = ButtonBounds(page_x + page_width - half_width,
                                                 button_y,
                                                 state.format_sd_button,
                                                 format_button_style);

    ButtonStyle manual_button_style = {};
    manual_button_style.width = page_width;
    const UiRect manual_onboarding_button =
        ButtonBounds(page_x,
                     std::max(enable_otg_button.bottom(), format_sd_button.bottom()) +
                         kButtonStackGap,
                     state.manual_onboarding_button,
                     manual_button_style);

    return {
        .wifi_toggle = wifi_toggle,
        .access_point_toggle = access_point_toggle,
        .button_sound_toggle = button_sound_toggle,
        .clip_playback_toggle = clip_playback_toggle,
        .signal_sound_toggle = signal_sound_toggle,
        .volume_row = volume_row,
        .storage_status = storage_status,
        .enable_otg_button = enable_otg_button,
        .format_sd_button = format_sd_button,
        .manual_onboarding_button = manual_onboarding_button,
    };
}

// Label on the left, a bar meter where a toggle would be on the right. The focus ring
// matches the toggle's (same thickness and gap) so focus reads the same on every row.
void DrawLevelRow(uint8_t* framebuffer,
                  int raw_width,
                  int raw_height,
                  int portrait_width,
                  int portrait_height,
                  const UiRect& row,
                  const SettingsLevelRowState& state)
{
    ToggleStyle toggle_style = {};
    toggle_style.focus_gap = kToggleFocusGap;
    const int focus_padding = toggle_style.focus_ring_thickness + toggle_style.focus_gap;
    const int meter_width = toggle_style.width;
    const int meter_height = toggle_style.height;
    const int meter_x =
        row.right() - design::menu_toggle::kHorizontalPadding - focus_padding - meter_width;
    const int meter_y = row.y + ((row.height - meter_height) / 2);

    if (state.focused) {
        DrawRoundedPortraitBorder(framebuffer,
                                  raw_width,
                                  raw_height,
                                  portrait_width,
                                  portrait_height,
                                  {meter_x - focus_padding,
                                   meter_y - focus_padding,
                                   meter_width + (2 * focus_padding),
                                   meter_height + (2 * focus_padding)},
                                  (meter_height / 2) + focus_padding,
                                  toggle_style.focus_ring_thickness,
                                  design::color::kBlack);
    }

    const int bars_width = (kLevelBarCount * kLevelBarWidth) + ((kLevelBarCount - 1) * kLevelBarGap);
    const int bars_x = meter_x + ((meter_width - bars_width) / 2);
    const int tallest_bar = kLevelBarMinHeight + ((kLevelBarCount - 1) * kLevelBarStep);
    const int bars_bottom = meter_y + ((meter_height + tallest_bar) / 2);
    for (int index = 0; index < kLevelBarCount; ++index) {
        const int bar_height = kLevelBarMinHeight + (index * kLevelBarStep);
        const UiRect bar = {bars_x + (index * (kLevelBarWidth + kLevelBarGap)),
                            bars_bottom - bar_height,
                            kLevelBarWidth,
                            bar_height};
        if (index < state.level) {
            FillPortraitRect(framebuffer, raw_width, raw_height, portrait_width,
                             portrait_height, bar, design::color::kBlack);
        } else {
            DrawPortraitBorder(framebuffer, raw_width, raw_height, portrait_width,
                               portrait_height, bar, kLevelBarOutline, design::color::kBlack);
        }
    }

    DrawTypographyText(framebuffer,
                       raw_width,
                       raw_height,
                       portrait_width,
                       portrait_height,
                       row.x + design::menu_toggle::kHorizontalPadding,
                       row.y + ((row.height - LineHeight(design::TypographyRole::kLabelLargeBlack)) / 2),
                       state.label_text,
                       design::TypographyRole::kLabelLargeBlack,
                       design::color::kBlack);
}

}  // namespace

UiRect SettingsPageItemBounds(int portrait_width,
                              int portrait_height,
                              const SettingsPageState& state,
                              SettingsPageItemId item)
{
    const Layout layout = BuildLayout(portrait_width, portrait_height, state);
    switch (item) {
        case SettingsPageItemId::kWifiToggle:
            return layout.wifi_toggle;
        case SettingsPageItemId::kAccessPointToggle:
            return layout.access_point_toggle;
        case SettingsPageItemId::kButtonSoundToggle:
            return layout.button_sound_toggle;
        case SettingsPageItemId::kClipPlaybackToggle:
            return layout.clip_playback_toggle;
        case SettingsPageItemId::kSignalSoundToggle:
            return layout.signal_sound_toggle;
        case SettingsPageItemId::kVolumeRow:
            return layout.volume_row;
        case SettingsPageItemId::kEnableOtgButton:
            return layout.enable_otg_button;
        case SettingsPageItemId::kFormatSdButton:
            return layout.format_sd_button;
        case SettingsPageItemId::kManualOnboardingButton:
            return layout.manual_onboarding_button;
        case SettingsPageItemId::kNone:
        default:
            return {};
    }
}

UiRect SettingsPageItemVisualBounds(int portrait_width,
                                    int portrait_height,
                                    const SettingsPageState& state,
                                    SettingsPageItemId item)
{
    return SettingsPageItemBounds(portrait_width, portrait_height, state, item);
}

bool HitTestSettingsPageItem(int portrait_width,
                             int portrait_height,
                             const SettingsPageState& state,
                             int x,
                             int y,
                             SettingsPageItemId* item)
{
    if (item != nullptr) {
        *item = SettingsPageItemId::kNone;
    }

    constexpr SettingsPageItemId kItems[] = {
        SettingsPageItemId::kWifiToggle,
        SettingsPageItemId::kAccessPointToggle,
        SettingsPageItemId::kButtonSoundToggle,
        SettingsPageItemId::kSignalSoundToggle,
        SettingsPageItemId::kClipPlaybackToggle,
        SettingsPageItemId::kVolumeRow,
        SettingsPageItemId::kEnableOtgButton,
        SettingsPageItemId::kFormatSdButton,
        SettingsPageItemId::kManualOnboardingButton,
    };
    for (SettingsPageItemId candidate : kItems) {
        const UiRect bounds =
            SettingsPageItemBounds(portrait_width, portrait_height, state, candidate);
        if (!bounds.IsEmpty() && bounds.Contains(x, y)) {
            if (item != nullptr) {
                *item = candidate;
            }
            return true;
        }
    }

    return false;
}

void DrawSettingsPage(uint8_t* framebuffer,
                      int raw_width,
                      int raw_height,
                      int portrait_width,
                      int portrait_height,
                      const SettingsPageState& state,
                      const StatusBarState& status_bar_state,
                      const GlobalFooterState& footer_state)
{
    if (framebuffer == nullptr) {
        return;
    }

    FillPortraitRect(framebuffer,
                     raw_width,
                     raw_height,
                     portrait_width,
                     portrait_height,
                     {0, 0, portrait_width, portrait_height},
                     design::color::kWhite);
    DrawStatusBar(framebuffer,
                  raw_width,
                  raw_height,
                  portrait_width,
                  portrait_height,
                  status_bar_state);

    const Layout layout = BuildLayout(portrait_width, portrait_height, state);
    const int title_x = kSideInset;
    const int title_y = StatusBarHeight() + kTopGap;
    DrawTypographyText(framebuffer,
                       raw_width,
                       raw_height,
                       portrait_width,
                       portrait_height,
                       title_x,
                       title_y,
                       state.title_text,
                       kTitleRole,
                       design::color::kBlack);

    MenuToggleStyle row_style = {};
    row_style.width = layout.wifi_toggle.width;
    row_style.height = layout.wifi_toggle.height;
    row_style.toggle.focus_gap = kToggleFocusGap;
    const std::pair<UiRect, const MenuToggleState*> toggles[] = {
        {layout.wifi_toggle, &state.wifi_toggle},
        {layout.access_point_toggle, &state.access_point_toggle},
        {layout.button_sound_toggle, &state.button_sound_toggle},
        {layout.signal_sound_toggle, &state.signal_sound_toggle},
        {layout.clip_playback_toggle, &state.clip_playback_toggle},
    };
    for (const auto& [bounds, toggle_state] : toggles) {
        DrawMenuToggle(framebuffer,
                       raw_width,
                       raw_height,
                       portrait_width,
                       portrait_height,
                       bounds.x,
                       bounds.y,
                       *toggle_state,
                       row_style);
    }
    DrawLevelRow(framebuffer,
                 raw_width,
                 raw_height,
                 portrait_width,
                 portrait_height,
                 layout.volume_row,
                 state.volume_row);

    SdStatusStyle storage_style = {};
    storage_style.max_width = layout.storage_status.width;
    DrawSdStatus(framebuffer,
                 raw_width,
                 raw_height,
                 portrait_width,
                 portrait_height,
                 layout.storage_status.x,
                 layout.storage_status.y,
                 state.storage_status,
                 storage_style);

    // Outlined, like Manual onboarding: OTG is a mode toggle, not a destructive action, so
    // it should not compete with Format SD for emphasis.
    ButtonStyle otg_button_style = {};
    otg_button_style.width = layout.enable_otg_button.width;
    DrawButton(framebuffer,
               raw_width,
               raw_height,
               portrait_width,
               portrait_height,
               layout.enable_otg_button.x,
               layout.enable_otg_button.y,
               state.enable_otg_button,
               otg_button_style);

    ButtonStyle format_button_style = {};
    format_button_style.width = layout.format_sd_button.width;
    // Primary action on the page -> primary (darker) variant.
    format_button_style.variant = ButtonVariant::kPrimary;
    DrawButton(framebuffer,
               raw_width,
               raw_height,
               portrait_width,
               portrait_height,
               layout.format_sd_button.x,
               layout.format_sd_button.y,
               state.format_sd_button,
               format_button_style);

    // Secondary utility action -> default (outlined) variant so it reads below Format SD.
    ButtonStyle manual_button_style = {};
    manual_button_style.width = layout.manual_onboarding_button.width;
    DrawButton(framebuffer,
               raw_width,
               raw_height,
               portrait_width,
               portrait_height,
               layout.manual_onboarding_button.x,
               layout.manual_onboarding_button.y,
               state.manual_onboarding_button,
               manual_button_style);

    DrawGlobalFooter(framebuffer,
                     raw_width,
                     raw_height,
                     portrait_width,
                     portrait_height,
                     footer_state);
}

}  // namespace epaper_ui
