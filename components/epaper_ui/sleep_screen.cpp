#include "epaper_ui/sleep_screen.h"

#include <string_view>

#include "design_tokens.h"
#include "epaper_ui/font_renderer.h"
#include "project_assets.h"
#include "render_utils.h"

namespace epaper_ui {
namespace {

constexpr int kIconSize = 144;
constexpr int kGap = design::spacing::k16;
constexpr int kHintBottomInset = 56;

void DrawCentered(uint8_t* framebuffer,
                  int raw_width,
                  int raw_height,
                  int portrait_width,
                  int portrait_height,
                  int y,
                  std::string_view text,
                  design::TypographyRole role)
{
    if (text.empty()) {
        return;
    }
    const int x = CenterOffset(portrait_width, MeasureText(role, text));
    DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height, x, y,
                       text, role, design::color::kWhite);
}

}  // namespace

void DrawSleepScreen(uint8_t* framebuffer,
                     int raw_width,
                     int raw_height,
                     int portrait_width,
                     int portrait_height,
                     const SleepScreenState& state)
{
    if (framebuffer == nullptr) {
        return;
    }
    FillPortraitRect(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                     {0, 0, portrait_width, portrait_height}, design::color::kBlack);

    const bool power_off = state.kind == SleepScreenKind::kPowerOff;
    constexpr auto kTitleRole = design::TypographyRole::kDisplay;
    constexpr auto kInfoRole = design::TypographyRole::kLabelLarge;
    constexpr auto kHintRole = design::TypographyRole::kLabelMedium;

    const int block_height = kIconSize + kGap + LineHeight(kTitleRole) + kGap +
                             LineHeight(kInfoRole) + design::spacing::k8 + LineHeight(kInfoRole);
    int y = CenterOffset(portrait_height, block_height) - design::spacing::k32;

    const UiRect icon = {CenterOffset(portrait_width, kIconSize), y, kIconSize, kIconSize};
    DrawScaledPortraitMonoAsset(framebuffer, raw_width, raw_height, portrait_width,
                                portrait_height, icon,
                                project_assets::GetIcon(power_off ? EmbeddedIconId::kPower
                                                                  : EmbeddedIconId::kSleep),
                                design::color::kWhite);
    y += kIconSize + kGap;

    DrawCentered(framebuffer, raw_width, raw_height, portrait_width, portrait_height, y,
                 power_off ? "Éteint" : "En veille", kTitleRole);
    y += LineHeight(kTitleRole) + kGap;
    DrawCentered(framebuffer, raw_width, raw_height, portrait_width, portrait_height, y,
                 state.since_text, kInfoRole);
    y += LineHeight(kInfoRole) + design::spacing::k8;
    DrawCentered(framebuffer, raw_width, raw_height, portrait_width, portrait_height, y,
                 state.date_text, kInfoRole);

    const int hint_y = portrait_height - kHintBottomInset - 2 * LineHeight(kHintRole);
    DrawCentered(framebuffer, raw_width, raw_height, portrait_width, portrait_height, hint_y,
                 power_off ? "Maintenez Power" : "Appuyez sur BOOT ou Power", kHintRole);
    DrawCentered(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                 hint_y + LineHeight(kHintRole),
                 power_off ? "pour rallumer l'appareil" : "pour réveiller l'appareil",
                 kHintRole);
}

}  // namespace epaper_ui
