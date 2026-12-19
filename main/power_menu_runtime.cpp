#include "power_menu_runtime.h"

#include <atomic>

#include "epaper_ui/select_modal.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "overlay_runtime.h"

namespace power_menu_runtime {
namespace {

constexpr const char* kTag = "PowerMenu";
// Lets the button release (and the modal closing) settle before restarting.
constexpr uint64_t kRestartDelayUs = 400 * 1000;

enum Item : int {
    kRestart = 0,
    kShutdown = 1,
};

std::atomic<bool> s_pending{false};
esp_timer_handle_t s_timer = nullptr;

void OnRestartTimer(void*)
{
    ESP_LOGW(kTag, "Restarting");
    esp_restart();
}

void StartRestartTimer()
{
    if (s_timer == nullptr) {
        const esp_timer_create_args_t args = {
            .callback = &OnRestartTimer,
            .arg = nullptr,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "power_menu",
            .skip_unhandled_events = true,
        };
        if (esp_timer_create(&args, &s_timer) != ESP_OK) {
            s_timer = nullptr;
            esp_restart();
        }
    }
    (void)esp_timer_stop(s_timer);
    (void)esp_timer_start_once(s_timer, kRestartDelayUs);
}

}  // namespace

esp_err_t ShowMenu()
{
    // No "Annuler" row: BOOT (Back) or a short power press closes the menu.
    epaper_ui::SelectModalState modal = {};
    modal.title_text = "Alimentation";
    modal.items.push_back({"Redémarrer"});
    modal.items.push_back({"Éteindre"});
    modal.selected_index = kRestart;
    s_pending.store(true);
    const esp_err_t err = overlay_runtime::ShowSelectModal(modal);
    if (err != ESP_OK) {
        s_pending.store(false);
    }
    return err;
}

Selection HandleSelection(int selected_index)
{
    if (!s_pending.exchange(false)) {
        return Selection::kNotMine;
    }
    switch (selected_index) {
        case kRestart:
            StartRestartTimer();
            return Selection::kHandled;
        case kShutdown:
            return Selection::kShutdown;
        default:
            return Selection::kHandled;  // closed without a choice
    }
}

void ForgetMenu()
{
    s_pending.store(false);
}

}  // namespace power_menu_runtime
