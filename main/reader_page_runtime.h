#ifndef READER_PAGE_RUNTIME_H_
#define READER_PAGE_RUNTIME_H_

#include <cstdint>

#include "display_service.h"
#include "esp_err.h"
#include "footer_runtime.h"
#include "page_action_result.h"

// The e-reader screen ("Livres"). Two modes on one screen:
//  - library: the books found in the SD card's "Livres" folder, focusable like a menu,
//    with the global footer;
//  - reading: a full-screen page of the open book. UP / DOWN turn pages, a click opens the
//    reading menu (text size, back to start, library), holding DOWN goes back to the library.
// Books are loaded and paginated on a short-lived worker; the reading position of each book
// and the text size are kept in NVS.
namespace reader_page_runtime {

enum class ActivateIntent : uint8_t {
    kNone = 0,
    kShowHome,
    kShowSettings,
    kShowWifi,
    kShowTime,
    kHandled,  // the page did the work itself
};

struct ActivateResult {
    ActivateIntent intent = ActivateIntent::kNone;
    bool handled = false;
    bool play_activate_cue = false;
};

esp_err_t UpdateDisplayState();
esp_err_t UpdateDisplayStateAndRequestRefresh(const display_service::RefreshRequest& refresh_request);

// Rescans the books folder and resets focus (called when the screen is shown).
void ResetFocus();
page_actions::FocusMoveOutcome MoveFocus(int delta);
ActivateResult ActivateFocusedItem();
footer_runtime::ProjectionState BuildFooterProjectionState();
// Reading -> library. Returns false when already in the library.
bool ExitActiveControl();
bool IsReading();
// Result of the reading menu (select modal). Returns false if the menu was not ours.
bool HandleMenuSelection(int selected_index);
// The reading menu was closed without a choice.
void ForgetMenu();
// Long FN press: book menu in the library (or selection menu), reading menu in a book.
bool ShowLongPressMenu();

}  // namespace reader_page_runtime

#endif  // READER_PAGE_RUNTIME_H_
