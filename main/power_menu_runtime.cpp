#include "power_menu_runtime.h"

#include <atomic>

#include "device_sleep_service.h"
#include "epaper_ui/select_modal.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "overlay_runtime.h"

namespace power_menu_runtime {
namespace {

constexpr const char* kTag = "PowerMenu";
// Lets the button release (and the modal closing) settle before acting, so the release
// itself does not count as activity that wakes the device again.
constexpr uint64_t kSleepDelayUs = 700 * 1000;
constexpr uint64_t kRestartDelayUs = 400 * 1000;
// Sleep is refused while the screen is still repainting (the menu closing): retry a while.
constexpr uint64_t kSleepRetryUs = 300 * 1000;
constexpr int kSleepMaxAttempts = 20;

enum Item : int {
    kSleep = 0,
    kRestart = 1,
    kShutdown = 2,
    kCancel = 3,
};

std::atomic<bool> s_pending{false};
esp_timer_handle_t s_timer = nullptr;
std::atomic<bool> s_restart{false};
std::atomic<int> s_sleep_attempts{0};

void OnTimer(void*)
{
    if (s_restart.load()) {
        ESP_LOGW(kTag, "Restarting");
        esp_restart();
    }
    const esp_err_t err = device_sleep_service::RequestSleepNow();
    if (err == ESP_OK) {
        return;
    }
    if (err == ESP_ERR_INVALID_STATE && ++s_sleep_attempts < kSleepMaxAttempts) {
        (void)esp_timer_start_once(s_timer, kSleepRetryUs);
        return;
    }
    ESP_LOGW(kTag, "Sleep now failed: %s", esp_err_to_name(err));
}

void StartTimer(bool restart, uint64_t delay_us)
{
    if (s_timer == nullptr) {
        const esp_timer_create_args_t args = {
            .callback = &OnTimer,
            .arg = nullptr,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "power_menu",
            .skip_unhandled_events = true,
        };
        if (esp_timer_create(&args, &s_timer) != ESP_OK) {
            s_timer = nullptr;
            if (restart) {
                esp_restart();
            }
            return;
        }
    }
    s_restart.store(restart);
    s_sleep_attempts.store(0);
    (void)esp_timer_stop(s_timer);
    (void)esp_timer_start_once(s_timer, delay_us);
}

}  // namespace

esp_err_t ShowMenu()
{
    epaper_ui::SelectModalState modal = {};
    modal.title_text = "Alimentation";
    modal.items.push_back({"Mettre en veille"});
    modal.items.push_back({"Redémarrer"});
    modal.items.push_back({"Éteindre"});
    modal.items.push_back({"Annuler"});
    modal.selected_index = kSleep;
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
        case kSleep:
            StartTimer(false, kSleepDelayUs);
            return Selection::kHandled;
        case kRestart:
            StartTimer(true, kRestartDelayUs);
            return Selection::kHandled;
        case kShutdown:
            return Selection::kShutdown;
        default:
            return Selection::kHandled;
    }
}

void ForgetMenu()
{
    s_pending.store(false);
}

}  // namespace power_menu_runtime
