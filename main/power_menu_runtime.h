#ifndef POWER_MENU_RUNTIME_H_
#define POWER_MENU_RUNTIME_H_

#include "esp_err.h"

// Menu opened by a long press on the power key: sleep now, restart, or shut down.
namespace power_menu_runtime {

enum class Selection {
    kNotMine,   // the submitted select modal was not the power menu
    kHandled,   // sleep, restart or cancel: nothing more to do
    kShutdown,  // the caller runs its deferred shutdown sequence
};

esp_err_t ShowMenu();
Selection HandleSelection(int selected_index);
// The menu was closed without a choice (e.g. dismissed by a short power press).
void ForgetMenu();

}  // namespace power_menu_runtime

#endif  // POWER_MENU_RUNTIME_H_
