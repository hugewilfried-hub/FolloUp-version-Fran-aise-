#ifndef JOURNAL_PAGE_RUNTIME_H_
#define JOURNAL_PAGE_RUNTIME_H_

#include <cstdint>

#include "display_service.h"
#include "esp_err.h"
#include "footer_runtime.h"
#include "page_action_result.h"

// The private journal screen ("Journal intime"), behind a 4-digit code:
//  - code: choose a code the first time (typed twice), then type it to enter. UP / DOWN
//    change the digit, FN goes to the next one, BOOT erases the last one. Holding FN offers
//    "forgotten code": erase the whole journal and choose a new code;
//  - list: the journal's notes, newest first (holding BOOT records a new one: it is kept
//    in the journal, encrypted, never in Notes);
//  - reading: one note, UP / DOWN turn pages, FN opens its menu (listen, delete).
// The journal locks itself whenever the screen is left or goes to sleep.
namespace journal_page_runtime {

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

// Hooks the journal into the recording flow (call once at startup).
void Init();

esp_err_t UpdateDisplayState();
esp_err_t UpdateDisplayStateAndRequestRefresh(const display_service::RefreshRequest& refresh_request);

// Locks the journal and shows the code screen (called when the screen is shown).
void ResetFocus();
page_actions::FocusMoveOutcome MoveFocus(int delta);
ActivateResult ActivateFocusedItem();
footer_runtime::ProjectionState BuildFooterProjectionState();
// Reading -> list; code entry: erases the last digit. False when there is nothing to undo.
bool ExitActiveControl();
// Long FN press: the note menu, or "forgotten code" on the code screen.
bool ShowLongPressMenu();
bool HandleMenuSelection(int selected_index);
void ForgetMenu();

// Settings "Code journal": the journal screen opens on "type the current code, then the
// new one twice" (or on choosing a first code). Deferred out of input dispatch: app_shell
// polls ConsumePendingChangeCode() and then shows the journal screen.
void RequestChangeCode();
bool ConsumePendingChangeCode();

// Locks now (screen sleep, lock screen): the page state switches to the code screen.
void LockNow();
// True when a take recorded now belongs to the journal (journal screen, unlocked).
bool WantsRecordings();

}  // namespace journal_page_runtime

#endif  // JOURNAL_PAGE_RUNTIME_H_
