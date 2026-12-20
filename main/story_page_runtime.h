#ifndef STORY_PAGE_RUNTIME_H_
#define STORY_PAGE_RUNTIME_H_

#include <cstdint>

#include "display_service.h"
#include "esp_err.h"
#include "footer_runtime.h"
#include "page_action_result.h"

// The story box screen ("Histoires"). Two modes on one screen:
//  - library: the story packs found in the SD card's "Histoires" folder (STUdio format,
//    .zip or unzipped), focusable like a menu, with the global footer;
//  - playing: the story's picture full screen while its sounds play. The controls follow
//    the pack: UP / DOWN turn the "wheel" (choose), FN is OK, BOOT is Home, holding FN
//    pauses, holding DOWN quits to the library.
// Unzipping, loading and playing run on short-lived workers owned by this runtime.
namespace story_page_runtime {

enum class ActivateIntent : uint8_t {
    kNone = 0,
    kShowHome,
    kShowSettings,
    kShowWifi,
    kShowTime,
    kHandled,
};

struct ActivateResult {
    ActivateIntent intent = ActivateIntent::kNone;
    bool handled = false;
    bool play_activate_cue = false;
};

esp_err_t UpdateDisplayState();
esp_err_t UpdateDisplayStateAndRequestRefresh(const display_service::RefreshRequest& refresh_request);

// Rescans the stories folder and resets focus (called when the screen is shown).
void ResetFocus();
page_actions::FocusMoveOutcome MoveFocus(int delta);
// Library: opens the focused story. Playing: the OK button.
ActivateResult ActivateFocusedItem();
footer_runtime::ProjectionState BuildFooterProjectionState();
// Playing -> library (stops the sound). Returns false when already in the library.
bool ExitActiveControl();
// True while a story is open (installing, loading or playing).
bool IsPlaying();
// The story's Home button (BOOT while playing).
void PressHome();
// Long FN press while playing: pause / resume. Returns false when not applicable.
bool TogglePause();
// UP / DOWN click while playing: the story's wheel (choose among the options).
void TurnWheel(int delta);
// Holding UP while playing: next volume level (1..5, wrapping), saved. False when not playing.
bool CycleVolume();

}  // namespace story_page_runtime

#endif  // STORY_PAGE_RUNTIME_H_
